// Working with the documents of scene files: IDs, the numbers of assets, and values that go from one document to another.

#include "scene_text.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/yname.h"
#include "systems/resource_system.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---- Maps ----

u64 mix(u64 value) {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

static u64* map_place(const MAP* map, u64 key) {
    u32 i = (u32)mix(key) & (map->capacity - 1);
    while (map->pairs[i * 2] && map->pairs[i * 2] != key) i = (i + 1) & (map->capacity - 1);
    return &map->pairs[i * 2];
}

u64 map_get(const MAP* map, u64 key) {
    return map->capacity && key ? map_place(map, key)[1] : 0;
}

void map_put(MAP* map, u64 key, u64 value) {
    if ((map->count + 1) * 2 > map->capacity) {
        const MAP old = *map;
        map->capacity = old.capacity ? old.capacity * 2 : 64;
        map->pairs = yallocate_aligned(sizeof(u64) * 2 * map->capacity, 8, MEMORY_TAG_SCENE);
        yzero_memory(map->pairs, sizeof(u64) * 2 * map->capacity);
        for (u32 i = 0; i < old.capacity; ++i) {
            if (old.pairs[i * 2]) memcpy(map_place(map, old.pairs[i * 2]), &old.pairs[i * 2], sizeof(u64) * 2);
        }
        if (old.pairs) yfree(old.pairs);
    }
    u64* place = map_place(map, key);
    if (!place[0]) ++map->count;
    place[0] = key;
    place[1] = value;
}

void map_destroy(MAP* map) {
    if (map->pairs) yfree(map->pairs);
}

// ---- IDs ----

// IDs are written as hexadecimal numbers. Another text, such as one that somebody wrote by hand, becomes a number too.
u32 id_from_text(const char* text) {
    if (!text || !text[0]) return 0;
    u64 id = 0;
    u32 length = 0;
    for (; text[length] && length < 9; ++length) {
        const char c = text[length];
        const i32 digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) break;
        id = id * 16 + (u64)digit;
    }
    if (!text[length] && length <= 8) return (u32)id;
    return (u32)yname_hash(text) | 0x10000000U;
}

void id_to_text(u32 id, char out_text[16]) {
    snprintf(out_text, 16, "%x", id);
}

// Tells everything only once: a plugin that isn't there can have thousands of components in a file.
b8 is_first_time(WARNINGS* warnings, const char* a, const char* b, const char* c) {
    const u64 hash = mix(yname_hash(a) + mix(yname_hash(b) + mix(yname_hash(c) + 1)));
    for (u32 i = 0; i < warnings->count; ++i) {
        if (warnings->told[i] == hash) return false;
    }
    if (warnings->count == WARNED_MAX) return false;
    warnings->told[warnings->count++] = hash;
    return true;
}

// ---- The assets of a document that is written ----
// Like ytext_set_asset, but as fast with thousands of them, and for values anywhere.

static void asset_line_add(ASSETS* assets, ASSET_LINE line) {
    if (assets->count == assets->capacity) {
        const u32 capacity = assets->capacity ? assets->capacity * 2 : 16;
        ASSET_LINE* larger = yallocate_aligned(sizeof(ASSET_LINE) * capacity, 8, MEMORY_TAG_SCENE);
        if (assets->lines) {
            memcpy(larger, assets->lines, sizeof(ASSET_LINE) * assets->count);
            yfree(assets->lines);
        }
        assets->lines = larger;
        assets->capacity = capacity;
    }
    assets->lines[assets->count++] = line;
}

static ASSET_LINE* asset_line_find(const ASSETS* assets, ASSET_ID id, const char* path, u64* out_key) {
    if (asset_id_is_valid(id)) {
        for (u64 key = asset_id_hash(id);; ++key) {
            if (!key) continue;
            *out_key = key;
            const u64 found = map_get(&assets->by_id, key);
            if (!found) return 0;
            if (asset_id_equal(assets->lines[found - 1].id, id)) return &assets->lines[found - 1];
        }
    }
    for (u32 i = 0; i < assets->count; ++i) {
        if (!asset_id_is_valid(assets->lines[i].id) && strcmp(assets->lines[i].path, path) == 0) return &assets->lines[i];
    }
    return 0;
}

// Starts with what the document has in [ext_resource].
ASSETS* assets_create(YTEXT* text) {
    ASSETS* assets = yallocate_aligned(sizeof(ASSETS), 8, MEMORY_TAG_SCENE);
    *assets = (ASSETS){.text = text, .next_number = 1};
    const YTEXT_SECTION* section = ytext_section(text, "ext_resource");
    for (u32 i = 0; section && i < section->values.count; ++i) {
        const YTEXT_ENTRY* entry = &section->values.entries[i];
        const YTEXT_TABLE* table = entry->value.type == YTEXT_TYPE_TABLE ? entry->value.table : 0;
        const ASSET_LINE line = {.id = ytext_get_id(table, "id"), .path = ytext_get_string(table, "path", ""), .key = entry->key};
        u64 key = 0;
        const b8 is_known = asset_line_find(assets, line.id, line.path, &key) != 0;
        asset_line_add(assets, line);
        if (!is_known && asset_id_is_valid(line.id)) map_put(&assets->by_id, key, assets->count);
        u64 number = 0;
        for (const char* c = entry->key; *c >= '0' && *c <= '9' && number < UINT32_MAX; ++c) number = number * 10 + (u64)(*c - '0');
        if (number >= assets->next_number && number < UINT32_MAX) assets->next_number = number + 1;
    }
    return assets;
}

// The number of an asset. `path` is only used if nobody knows where the asset is now.
const char* asset_number(ASSETS* assets, ASSET_ID id, const char* path) {
    u64 key = 0;
    ASSET_LINE* line = asset_line_find(assets, id, path, &key);
    if (line && line->is_used) return line->key;
    ASSET_INFO info;
    const b8 is_known = asset_id_is_valid(id) && resource_system_registry() && asset_registry_get(resource_system_registry(), id, &info);
    if (is_known) path = info.path;
    YTEXT_TABLE* lines = &ytext_section_ensure(assets->text, "ext_resource")->values;
    if (!line) {
        char number[24];
        snprintf(number, sizeof(number), "%llu", (unsigned long long)assets->next_number++);
        asset_line_add(assets, (ASSET_LINE){.id = id, .path = ytext_keep(assets->text, path), .key = ytext_keep(assets->text, number)});
        line = &assets->lines[assets->count - 1];
        if (asset_id_is_valid(id)) map_put(&assets->by_id, key, assets->count);
        YTEXT_TABLE* table = ytext_set_table(assets->text, lines, number);
        if (asset_id_is_valid(id)) ytext_set_id(assets->text, table, "id", id);
        if (path[0]) ytext_set_string(assets->text, table, "path", path);
    } else if (is_known && strcmp(line->path, path) != 0) {
        // It was moved.
        ytext_set_string(assets->text, (YTEXT_TABLE*)ytext_get_table(lines, line->key), "path", path);
    }
    line->is_used = true;
    return line->key;
}

const char* asset_file_number(ASSETS* assets, ASSET_ID id, const char* path) {
    const char* number = asset_number(assets, id, path);
    ASSET_INFO info;
    if (asset_id_is_valid(id) && resource_system_registry() && asset_registry_get(resource_system_registry(), id, &info)) return number;
    ASSET_LINE* line = asset_line_find(assets, id, path, &(u64){0});
    if (strcmp(line->path, path) == 0) return number;
    line->path = ytext_keep(assets->text, path);
    ytext_set_string(assets->text, (YTEXT_TABLE*)ytext_get_table(&ytext_section_ensure(assets->text, "ext_resource")->values, number), "path", path);
    return number;
}

void assets_mark_used(ASSETS* assets, const YTEXT_VALUE* value) {
    if (value->type == YTEXT_TYPE_REFERENCE && strcmp(value->reference.kind, "ext") == 0) {
        for (u32 i = 0; i < assets->count; ++i) assets->lines[i].is_used |= strcmp(assets->lines[i].key, value->reference.name) == 0;
    } else if (value->type == YTEXT_TYPE_ARRAY) {
        for (u32 i = 0; i < value->count; ++i) assets_mark_used(assets, &value->items[i]);
    } else if (value->type == YTEXT_TYPE_TABLE) {
        for (u32 i = 0; i < value->table->count; ++i) assets_mark_used(assets, &value->table->entries[i].value);
    }
}

void assets_destroy(ASSETS* assets, b8 remove_unused) {
    YTEXT_SECTION* section = ytext_section(assets->text, "ext_resource");
    for (u32 i = 0; remove_unused && section && i < assets->count; ++i) {
        if (!assets->lines[i].is_used) ytext_remove(&section->values, assets->lines[i].key);
    }
    if (assets->lines) yfree(assets->lines);
    map_destroy(&assets->by_id);
    yfree(assets);
}

// The ID of an entity of the file that is written, as it is written: only the first part of "e5/2" can be another one.
const char* assets_path(const ASSETS* assets, YTEXT* text, const char* path) {
    const u64 length = strcspn(path, "/");
    char first[128];
    if (!assets->own_ids || length >= sizeof(first)) return ytext_keep(text, path);
    memcpy(first, path, length);
    first[length] = 0;
    const u64 id = map_get(assets->own_ids, (u64)assets->level << 32 | id_from_text(first));
    if (!id) return ytext_keep(text, path);
    char written[SCENE_PATH_SIZE + 16];
    snprintf(written, sizeof(written), "%x%s", (u32)id, path + length);
    return ytext_keep(text, written);
}

// Into another document, where assets have other numbers.
void value_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_VALUE* value, YTEXT_VALUE* out_value) {
    *out_value = *value;
    switch (value->type) {
        case YTEXT_TYPE_STRING: out_value->string = ytext_keep(to, value->string); break;
        case YTEXT_TYPE_REFERENCE: {
            YTEXT_ASSET asset;
            out_value->reference.kind = ytext_keep(to, value->reference.kind);
            if (assets->own_ids && strcmp(value->reference.kind, "entity") == 0) {
                out_value->reference.name = assets_path(assets, to, value->reference.name);
                break;
            }
            out_value->reference.name = ytext_value_asset(from, value, &asset) ? asset_number(assets, asset.id, asset.path) : ytext_keep(to, value->reference.name);
            break;
        }
        case YTEXT_TYPE_ARRAY: {
            YTEXT_TABLE owner = {0};
            out_value->items = ytext_set_array(to, &owner, "items", value->count);
            for (u32 i = 0; i < value->count; ++i) value_copy(to, from, assets, &value->items[i], &out_value->items[i]);
            break;
        }
        case YTEXT_TYPE_TABLE: {
            YTEXT_TABLE owner = {0};
            out_value->table = ytext_set_table(to, &owner, "table");
            table_copy(to, from, assets, value->table, out_value->table);
            break;
        }
        default: break;
    }
}

void table_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_TABLE* table, YTEXT_TABLE* out_table) {
    for (u32 i = 0; i < table->count; ++i) {
        YTEXT_VALUE value;
        value_copy(to, from, assets, &table->entries[i].value, &value);
        ytext_set(to, out_table, table->entries[i].key, value);
    }
}
