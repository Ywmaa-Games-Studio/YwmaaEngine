#include "scene_file.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "systems/resource_system.h"
#include "yworld_internal.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---- What entities know of their file ----
// The texts are in the world's memory, so they also go when only that is given back.

// "SceneEntity"
typedef struct SCENE_ENTITY_COMP {
    char* kept;  // What wasn't understood: a small document with [entity] and [fields]. 0: nothing.
    u32 kept_size;
    u32 id;  // Unique in its file. 0: none yet.
} SCENE_ENTITY_COMP;

// "SceneFile", of a scene's root
typedef struct SCENE_FILE_COMP {
    ASSET_ID id;
    char* text;  // The document without its entities.
    u32 text_size;
    u32 number;  // Which one it is in the scene it was put into. 0: never saved there.
} SCENE_FILE_COMP;

static void scene_entity_drop(void* components, u32 count, void* user_data) {
    SCENE_ENTITY_COMP* entities = components;
    ECS_MEMORY* memory = &yworld_storage(((SCENE_TREE*)user_data)->world)->memory;
    for (u32 i = 0; i < count; ++i) {
        if (entities[i].kept) ecs_free(memory, entities[i].kept, entities[i].kept_size);
    }
}

static void scene_file_drop(void* components, u32 count, void* user_data) {
    SCENE_FILE_COMP* files = components;
    ECS_MEMORY* memory = &yworld_storage(((SCENE_TREE*)user_data)->world)->memory;
    for (u32 i = 0; i < count; ++i) {
        if (files[i].text) ecs_free(memory, files[i].text, files[i].text_size);
    }
}

b8 scene_file_components_register(SCENE_TREE* tree) {
    tree->scene_entity = yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "SceneEntity", .size = sizeof(SCENE_ENTITY_COMP),
        .alignment = _Alignof(SCENE_ENTITY_COMP), .drop = scene_entity_drop, .user_data = tree});
    tree->scene_file = yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "SceneFile", .size = sizeof(SCENE_FILE_COMP),
        .alignment = _Alignof(SCENE_FILE_COMP), .drop = scene_file_drop, .user_data = tree});
    return tree->scene_entity && tree->scene_file;
}

// A document as a text in the world's memory.
static b8 text_keep(SCENE_TREE* tree, const YTEXT* text, char** out_text, u32* out_size) {
    u64 length = 0;
    char* written = ytext_write(text, &length);
    *out_text = length < UINT32_MAX ? ecs_allocate(&yworld_storage(tree->world)->memory, length, 1) : 0;
    *out_size = (u32)length;
    if (*out_text) memcpy(*out_text, written, length);
    yfree(written);
    return *out_text != 0;
}

// ---- Tools ----

// From numbers above 0 to numbers above 0.
typedef struct MAP {
    u64* pairs;
    u32 capacity;  // A power of two.
    u32 count;
} MAP;

static u64 mix(u64 value) {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

static u64* map_place(const MAP* map, u64 key) {
    u32 i = (u32)mix(key) & (map->capacity - 1);
    while (map->pairs[i * 2] && map->pairs[i * 2] != key) i = (i + 1) & (map->capacity - 1);
    return &map->pairs[i * 2];
}

static u64 map_get(const MAP* map, u64 key) {
    return map->capacity && key ? map_place(map, key)[1] : 0;
}

static void map_put(MAP* map, u64 key, u64 value) {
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

static void map_destroy(MAP* map) {
    if (map->pairs) yfree(map->pairs);
}

static u64 handle_pack(ENTITY_HANDLE entity) {
    return (u64)entity.generation << 32 | entity.index;
}

static ENTITY_HANDLE handle_unpack(u64 bits) {
    return (ENTITY_HANDLE){(u32)bits, (u32)(bits >> 32)};
}

// IDs are written as hexadecimal numbers. Another text, such as one that somebody wrote by hand, becomes a number too.
static u32 id_from_text(const char* text) {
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

static void id_to_text(u32 id, char out_text[16]) {
    snprintf(out_text, 16, "%x", id);
}

// Tells everything only once: a plugin that isn't there can have thousands of components in a file.
#define WARNED_MAX 64
typedef struct WARNINGS {
    u64 told[WARNED_MAX];
    u32 count;
} WARNINGS;

static b8 is_first_time(WARNINGS* warnings, const char* a, const char* b, const char* c) {
    const u64 hash = mix(yname_hash(a) + mix(yname_hash(b) + mix(yname_hash(c) + 1)));
    for (u32 i = 0; i < warnings->count; ++i) {
        if (warnings->told[i] == hash) return false;
    }
    if (warnings->count == WARNED_MAX) return false;
    warnings->told[warnings->count++] = hash;
    return true;
}

static void* item_at(const YPROPERTY_DESC* property, void* value, u32 index) {
    return (void*)yproperty_item(property, value, index);
}

// ---- Reading ----

typedef struct READER {
    SCENE_TREE* tree;
    YTEXT* text;
    const char* source_name;
    MAP entities;  // From IDs to handles.
    b8 is_last_time;  // All entities are there.
    b8 has_missing_entity;
    const char* component;  // For messages.
    const char* entity;
    WARNINGS warnings;
} READER;

static void read_problem(READER* r, const char* field, const char* problem) {
    if (!is_first_time(&r->warnings, r->component, field, problem)) return;
    PRINT_WARNING("%s: %s%s%s of the entity '%s' %s", r->source_name, r->component, field[0] ? "." : "", field, r->entity, problem);
}

#define PROBLEM_KEPT "isn't understood. It stays in the file."
#define PROBLEM_LOST "isn't understood, and will be gone when the scene is saved."

static b8 number_read(const YTEXT_VALUE* value, f64* out_number) {
    if (value->type == YTEXT_TYPE_FLOAT) {
        *out_number = value->real;
    } else if (value->type == YTEXT_TYPE_INT) {
        *out_number = value->is_large ? (f64)(u64)value->integer : (f64)value->integer;
    } else {
        return false;
    }
    return true;
}

static b8 floats_read(const YTEXT_VALUE* values, u32 count, f32* out_values) {
    f32 numbers[4];
    for (u32 i = 0; i < count; ++i) {
        f64 number;
        if (!number_read(&values[i], &number)) return false;
        numbers[i] = (f32)number;
        if (!isfinite(numbers[i])) return false;
    }
    memcpy(out_values, numbers, sizeof(f32) * count);
    return true;
}

static b8 integer_read(const YTEXT_VALUE* value, i64 min, i64 max, i64* out_number) {
    if (value->type != YTEXT_TYPE_INT || value->is_large || value->integer < min || value->integer > max) return false;
    *out_number = value->integer;
    return true;
}

// A name, or the number of a value that had no name when it was written.
static b8 enum_read(const YPROPERTY_DESC* property, const YTEXT_VALUE* value, i64* out_number) {
    if (value->type == YTEXT_TYPE_STRING) {
        const YENUM_VALUE* known = yproperty_value_find(property, yname_hash(value->string));
        if (known) *out_number = known->value;
        return known != 0;
    }
    if (value->type != YTEXT_TYPE_INT) return false;
    *out_number = value->integer;
    return true;
}

static b8 is_empty_text(const YTEXT_VALUE* value) {
    return value->type == YTEXT_TYPE_STRING && !value->string[0];
}

static void struct_read(READER* r, const YSTRUCT_DESC* desc, const YTEXT_TABLE* table, void* out_struct, YTEXT_TABLE* kept);

static b8 items_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value);

// False, and nothing written, if the value isn't understood. What isn't understood inside of it goes to `kept`, or is lost
// without one.
static b8 value_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value, YTEXT_TABLE* kept) {
    void* structure = (u8*)out_value - property->offset;
    i64 integer;
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL:
            if (value->type != YTEXT_TYPE_BOOL) return false;
            *(b8*)out_value = value->boolean;
            return true;
        case YPROPERTY_TYPE_I32:
            if (!integer_read(value, INT32_MIN, INT32_MAX, &integer)) return false;
            *(i32*)out_value = (i32)integer;
            return true;
        case YPROPERTY_TYPE_U32:
            if (!integer_read(value, 0, UINT32_MAX, &integer)) return false;
            *(u32*)out_value = (u32)integer;
            return true;
        case YPROPERTY_TYPE_I64: return integer_read(value, INT64_MIN, INT64_MAX, out_value);
        case YPROPERTY_TYPE_U64:
            if (value->type != YTEXT_TYPE_INT || (!value->is_large && value->integer < 0)) return false;
            *(u64*)out_value = (u64)value->integer;
            return true;
        case YPROPERTY_TYPE_F32: return floats_read(value, 1, out_value);
        case YPROPERTY_TYPE_F64: return number_read(value, out_value);
        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            return value->type == YTEXT_TYPE_ARRAY && value->count == property->size / sizeof(f32) && floats_read(value->items, value->count, out_value);
        case YPROPERTY_TYPE_STRING:
            if (value->type != YTEXT_TYPE_STRING) return false;
            if (!yproperty_string_set(property, structure, value->string)) read_problem(r, property->name, "is too long. The rest is cut off.");
            return true;
        case YPROPERTY_TYPE_YNAME:
            if (value->type != YTEXT_TYPE_STRING) return false;
            *(yname*)out_value = yname_create(value->string);
            return true;
        case YPROPERTY_TYPE_ASSET_ID: {
            YTEXT_ASSET asset = {0};
            if (!is_empty_text(value)) {
                if (!ytext_value_asset(r->text, value, &asset)) return false;
                ASSET_INFO info;
                // Somebody wrote only the path.
                if (!asset_id_is_valid(asset.id)) {
                    if (!resource_system_registry() || !asset_registry_find(resource_system_registry(), asset.path, "", &info)) return false;
                    asset.id = info.id;
                }
            }
            *(ASSET_ID*)out_value = asset.id;
            return true;
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
            if (!is_empty_text(value)) {
                if (value->type != YTEXT_TYPE_REFERENCE || strcmp(value->reference.kind, "entity") != 0) return false;
                entity = handle_unpack(map_get(&r->entities, id_from_text(value->reference.name)));
                if (!entity_handle_is_valid(entity)) {
                    r->has_missing_entity = true;
                    if (r->is_last_time) read_problem(r, property->name, "refers to an entity that isn't in the file.");
                }
            }
            *(ENTITY_HANDLE*)out_value = entity;
            return true;
        }
        case YPROPERTY_TYPE_ENUM:
            if (!enum_read(property, value, &integer)) return false;
            yproperty_number_set(property, structure, integer);
            return true;
        case YPROPERTY_TYPE_FLAGS: {
            if (value->type != YTEXT_TYPE_ARRAY) return false;
            i64 bits = 0;
            for (u32 i = 0; i < value->count; ++i) {
                if (!enum_read(property, &value->items[i], &integer)) return false;
                bits |= integer;
            }
            yproperty_number_set(property, structure, bits);
            return true;
        }
        case YPROPERTY_TYPE_STRUCT:
            if (value->type != YTEXT_TYPE_TABLE) return false;
            struct_read(r, property->structure, value->table, out_value, kept);
            return true;
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: return value->type == YTEXT_TYPE_ARRAY && items_read(r, property, value, out_value);
        case YPROPERTY_TYPE_NONE:
        case YPROPERTY_TYPE_COUNT: break;
    }
    return false;
}

static b8 items_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value) {
    const YPROPERTY_DESC* element = property->element;
    const u32 capacity = yproperty_item_capacity(property);
    if (value->count > capacity) read_problem(r, property->name, "has too many items. The last ones are left out.");
    const u32 count = value->count < capacity ? value->count : capacity;
    if (property->type == YPROPERTY_TYPE_LIST) {
        memset(item_at(property, out_value, 0), 0, (size_t)capacity * element->size);
        *(u32*)((u8*)out_value + property->count_offset) = count;
    }
    for (u32 i = 0; i < count; ++i) {
        void* item = item_at(property, out_value, i);
        if (element->type == YPROPERTY_TYPE_STRUCT) memcpy(item, element->structure->default_value, element->structure->size);
        if (!value_read(r, element, &value->items[i], item, 0)) read_problem(r, property->name, "has an item that " PROBLEM_LOST);
    }
    return true;
}

// The struct has its defaults already.
static void struct_read(READER* r, const YSTRUCT_DESC* desc, const YTEXT_TABLE* table, void* out_struct, YTEXT_TABLE* kept) {
    for (u32 i = 0; i < table->count; ++i) {
        const YTEXT_ENTRY* entry = &table->entries[i];
        const YPROPERTY_DESC* property = ystruct_property_find(desc, yname_hash(entry->key));
        if (property && property->flags & YPROP_SERIALIZE) {
            // With the old and the new name in a file, the new one counts.
            if (strcmp(entry->key, property->name) != 0 && ytext_get(table, property->name)) continue;
            YTEXT_TABLE inner = {0};
            if (value_read(r, property, &entry->value, (u8*)out_struct + property->offset, kept ? &inner : 0)) {
                if (inner.count) *ytext_set_table(r->text, kept, property->name) = inner;
                continue;
            }
        }
        read_problem(r, entry->key, kept ? PROBLEM_KEPT : PROBLEM_LOST);
        if (kept) ytext_set(r->text, kept, entry->key, entry->value);
    }
}

// Whether files have this type. Everything of the engine that has no properties is made while the program runs.
static b8 is_in_files(const SCENE_TREE* tree, COMPONENT_ID component, const COMPONENT_DESC* desc) {
    if (!desc || desc->flags & COMP_FLAG_SPARSE_TAG) return false;
    return desc->properties || (desc->size == 0 && component > tree->engine_component_count);
}

typedef struct ASSETS ASSETS;
static void value_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_VALUE* value, YTEXT_VALUE* out_value);
static ASSETS* assets_create(YTEXT* text);
static void assets_destroy(ASSETS* assets, b8 remove_unused);

static void table_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_TABLE* table, YTEXT_TABLE* out_table) {
    for (u32 i = 0; i < table->count; ++i) {
        YTEXT_VALUE value;
        value_copy(to, from, assets, &table->entries[i].value, &value);
        ytext_set(to, out_table, table->entries[i].key, value);
    }
}

typedef struct KEPT {
    YTEXT_TABLE attributes;
    YTEXT_TABLE components;  // Whole ones.
    YTEXT_TABLE fields;      // Of components that are there: { Transform = { new_field = 1 } }
} KEPT;

static b8 kept_store(READER* r, const KEPT* kept, SCENE_ENTITY_COMP* out_entity) {
    if (!kept->attributes.count && !kept->components.count && !kept->fields.count) return true;
    YTEXT* text = ytext_create();
    ASSETS* assets = assets_create(text);
    YTEXT_SECTION* section = ytext_section_add(text, "entity");
    table_copy(text, r->text, assets, &kept->attributes, &section->attributes);
    table_copy(text, r->text, assets, &kept->components, &section->values);
    table_copy(text, r->text, assets, &kept->fields, &ytext_section_add(text, "fields")->values);
    assets_destroy(assets, false);
    const b8 ok = text_keep(r->tree, text, &out_entity->kept, &out_entity->kept_size);
    ytext_destroy(text);
    return ok;
}

// A component that refers to an entity further down in the file.
typedef struct LATER {
    ENTITY_HANDLE entity;
    COMPONENT_ID component;
    const YTEXT_TABLE* table;
    const char* entity_name;
} LATER;

typedef struct LOADING {
    READER reader;
    u32 entity_count;
    ENTITY_HANDLE* entities;
    // Room for one component of each type that can be read.
    u8* values;
    u64 values_size;
    u64 offsets[YWORLD_MAX_COMPONENTS + 1];
    LATER* later;
    u32 later_count;
    u32 later_capacity;
} LOADING;

static void later_add(LOADING* loading, LATER later) {
    if (loading->later_count == loading->later_capacity) {
        const u32 capacity = loading->later_capacity ? loading->later_capacity * 2 : 32;
        LATER* larger = yallocate_aligned(sizeof(LATER) * capacity, 8, MEMORY_TAG_SCENE);
        if (loading->later) {
            memcpy(larger, loading->later, sizeof(LATER) * loading->later_count);
            yfree(loading->later);
        }
        loading->later = larger;
        loading->later_capacity = capacity;
    }
    loading->later[loading->later_count++] = later;
}

static ENTITY_HANDLE entity_read(LOADING* loading, const YTEXT_SECTION* section, b8 is_in_tree) {
    READER* r = &loading->reader;
    SCENE_TREE* tree = r->tree;
    COMPONENT_VALUE values[YWORLD_MAX_COMPONENTS + 1];
    u32 value_count = 0;
    COMPONENT_SET has = {0};
    KEPT kept = {0};
    SCENE_ENTITY_COMP scene_entity = {0};
    NAME_COMP name = {0};
    const u32 first_later = loading->later_count;

    const char* id_text = ytext_get_string(&section->attributes, "id", "");
    r->entity = ytext_get_string(&section->attributes, "name", id_text);
    for (u32 i = 0; i < section->attributes.count; ++i) {
        const YTEXT_ENTRY* entry = &section->attributes.entries[i];
        if (strcmp(entry->key, "id") == 0 || strcmp(entry->key, "parent") == 0) continue;
        if (strcmp(entry->key, "name") == 0 && entry->value.type == YTEXT_TYPE_STRING) {
            name.name = yname_create(entry->value.string);
            component_set_add(&has, tree->name);
            values[value_count++] = (COMPONENT_VALUE){tree->name, &name};
        } else {
            ytext_set(r->text, &kept.attributes, entry->key, entry->value);
        }
    }
    scene_entity.id = id_from_text(id_text);
    if (!scene_entity.id || map_get(&r->entities, scene_entity.id)) {
        PRINT_WARNING("%s: the entity '%s' has %s. It gets a new one when the scene is saved.", r->source_name, r->entity, scene_entity.id ? "the ID of another one" : "no ID");
        scene_entity.id = 0;
    }

    for (u32 i = 0; i < section->values.count; ++i) {
        const YTEXT_ENTRY* entry = &section->values.entries[i];
        const COMPONENT_ID component = yworld_component_find(tree->world, yname_hash(entry->key));
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
        r->component = entry->key;
        if (desc && strcmp(entry->key, desc->name) != 0 && ytext_get(&section->values, desc->name)) continue;  // Also there with its new name.
        const b8 is_tag = desc && desc->size == 0;
        if (!is_in_files(tree, component, desc) || (is_tag ? entry->value.type != YTEXT_TYPE_BOOL || !entry->value.boolean : entry->value.type != YTEXT_TYPE_TABLE)) {
            read_problem(r, "", PROBLEM_KEPT);
            ytext_set(r->text, &kept.components, entry->key, entry->value);
            continue;
        }
        if (component_set_has(&has, component)) continue;
        component_set_add(&has, component);
        void* value = 0;
        if (!is_tag) {
            value = loading->values + loading->offsets[component];
            memcpy(value, desc->properties->default_value, desc->size);
            YTEXT_TABLE fields = {0};
            r->has_missing_entity = false;
            struct_read(r, desc->properties, entry->value.table, value, &fields);
            if (fields.count) *ytext_set_table(r->text, &kept.fields, desc->name) = fields;
            if (r->has_missing_entity) later_add(loading, (LATER){.component = component, .table = entry->value.table, .entity_name = r->entity});
        }
        values[value_count++] = (COMPONENT_VALUE){component, value};
    }
    // With these from the start, the entity doesn't have to move when they are needed.
    if (component_set_has(&has, tree->transform)) values[value_count++] = (COMPONENT_VALUE){tree->world_transform, 0};
    if (is_in_tree) values[value_count++] = (COMPONENT_VALUE){tree->hierarchy, 0};

    if (!kept_store(r, &kept, &scene_entity)) return ENTITY_HANDLE_INVALID;
    values[value_count++] = (COMPONENT_VALUE){tree->scene_entity, &scene_entity};
    const ENTITY_HANDLE entity = yworld_spawn(tree->world, values, value_count);
    if (!entity_handle_is_valid(entity)) {
        scene_entity_drop(&scene_entity, 1, tree);
        return entity;
    }
    if (scene_entity.id) map_put(&r->entities, scene_entity.id, handle_pack(entity));
    for (u32 i = first_later; i < loading->later_count; ++i) loading->later[i].entity = entity;
    return entity;
}

// Puts the entities under each other. Whatever is wrong with a parent, an entity stays in the scene.
static b8 parents_read(LOADING* loading, ENTITY_HANDLE* out_root) {
    READER* r = &loading->reader;
    SCENE_TREE* tree = r->tree;
    u32 root = loading->entity_count, i = 0;
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        if (root == loading->entity_count && !ytext_get(&section->attributes, "parent")) root = i;
        ++i;
    }
    if (root == loading->entity_count) root = 0;
    *out_root = loading->entities[root];

    i = 0;
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        const ENTITY_HANDLE entity = loading->entities[i++];
        if (entity_handle_equals(entity, *out_root)) continue;
        const ENTITY_HANDLE parent = handle_unpack(map_get(&r->entities, id_from_text(ytext_get_string(&section->attributes, "parent", ""))));
        if (entity_handle_is_valid(parent) && scene_tree_parent_set(tree, entity, parent)) continue;
        PRINT_WARNING("%s: the entity '%s' has no parent that it can be below. It is put below the scene's first one.", r->source_name,
            ytext_get_string(&section->attributes, "name", ytext_get_string(&section->attributes, "id", "")));
        if (!scene_tree_parent_set(tree, entity, *out_root)) return false;
    }
    return true;
}

static b8 file_component_add(READER* r, ENTITY_HANDLE root) {
    for (YTEXT_SECTION* section = ytext_sections(r->text); section;) {
        YTEXT_SECTION* next = section->next;
        if (strcmp(section->name, "entity") == 0) ytext_section_remove(r->text, section);
        section = next;
    }
    SCENE_FILE_COMP file = {.id = ytext_get_id(ytext_root(r->text), "id")};
    if (!text_keep(r->tree, r->text, &file.text, &file.text_size)) return false;
    if (yworld_add(r->tree->world, root, r->tree->scene_file, &file)) return true;
    scene_file_drop(&file, 1, r->tree);
    return false;
}

static b8 document_read(LOADING* loading, ENTITY_HANDLE parent, ENTITY_HANDLE* out_root) {
    READER* r = &loading->reader;
    SCENE_TREE* tree = r->tree;
    YWORLD* world = tree->world;
    u32 i = 0;
    for (const YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        loading->entities[i] = entity_read(loading, section, loading->entity_count > 1 || entity_handle_is_valid(parent));
        if (!entity_handle_is_valid(loading->entities[i++])) return false;
    }
    r->is_last_time = true;
    for (i = 0; i < loading->later_count; ++i) {
        const LATER* later = &loading->later[i];
        const COMPONENT_DESC* desc = yworld_component_desc(world, later->component);
        void* value = yworld_get(world, later->entity, later->component);
        r->component = desc->name;
        r->entity = later->entity_name;
        YTEXT_TABLE known = {0};
        memcpy(value, desc->properties->default_value, desc->size);
        struct_read(r, desc->properties, later->table, value, &known);
    }
    if (!parents_read(loading, out_root)) return false;
    if (entity_handle_is_valid(parent) && !scene_tree_parent_set(tree, *out_root, parent)) return false;
    return file_component_add(r, *out_root);
}

// Destroys the document.
static ENTITY_HANDLE scene_add(SCENE_TREE* tree, YTEXT* text, const char* source_name, ENTITY_HANDLE parent) {
    if (!text) return ENTITY_HANDLE_INVALID;
    LOADING loading = {.reader = {.tree = tree, .text = text, .source_name = source_name}};
    ENTITY_HANDLE root = ENTITY_HANDLE_INVALID;
    for (const YTEXT_SECTION* section = ytext_sections(text); section; section = section->next) loading.entity_count += strcmp(section->name, "entity") == 0;
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("%s: a scene can't be loaded while a query runs, or in a component's init or drop.", source_name);
    } else if (entity_handle_is_valid(parent) && !yworld_is_alive(tree->world, parent)) {
        PRINT_ERROR("%s: the entity to put the scene below is gone.", source_name);
    } else if (!loading.entity_count) {
        PRINT_ERROR("%s: there is no [entity] in this scene.", source_name);
    } else {
        for (COMPONENT_ID id = 1; id <= yworld_component_count(tree->world); ++id) {
            const COMPONENT_DESC* desc = yworld_component_desc(tree->world, id);
            loading.offsets[id] = loading.values_size;
            if (desc->properties) loading.values_size += (desc->size + YWORLD_MAX_COMPONENT_ALIGNMENT - 1ULL) & ~(YWORLD_MAX_COMPONENT_ALIGNMENT - 1ULL);
        }
        loading.values = yallocate_aligned(loading.values_size, YWORLD_MAX_COMPONENT_ALIGNMENT, MEMORY_TAG_SCENE);
        loading.entities = yallocate_aligned(sizeof(ENTITY_HANDLE) * loading.entity_count, 8, MEMORY_TAG_SCENE);
        yzero_memory(loading.entities, sizeof(ENTITY_HANDLE) * loading.entity_count);
        if (!document_read(&loading, parent, &root)) {
            PRINT_ERROR("%s: there is no memory for this scene.", source_name);
            for (u32 i = 0; i < loading.entity_count; ++i) yworld_despawn(tree->world, loading.entities[i]);
            root = ENTITY_HANDLE_INVALID;
        }
        yfree(loading.values);
        yfree(loading.entities);
        if (loading.later) yfree(loading.later);
        map_destroy(&loading.reader.entities);
    }
    ytext_destroy(text);
    return root;
}

ENTITY_HANDLE scene_file_load(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent) {
    return scene_add(tree, ytext_load(path, false), path, parent);
}

ENTITY_HANDLE scene_file_read(SCENE_TREE* tree, const char* text, u64 length, const char* source_name, ENTITY_HANDLE parent) {
    return scene_add(tree, ytext_parse(text, length, source_name, false), source_name, parent);
}

// ---- The assets of a document that is written ----
// Like ytext_set_asset, but as fast with thousands of them, and for values anywhere.

typedef struct ASSET_LINE {
    ASSET_ID id;
    const char* path;
    const char* key;  // Its number.
    b8 is_used;
} ASSET_LINE;

struct ASSETS {
    YTEXT* text;
    ASSET_LINE* lines;
    u32 count;
    u32 capacity;
    u64 next_number;
    MAP by_id;  // From hashes to indices + 1.
    // While an entity is written: the IDs in what it kept are those of its own file.
    const MAP* own_ids;
    u32 scene;
};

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
static ASSETS* assets_create(YTEXT* text) {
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
static const char* asset_number(ASSETS* assets, ASSET_ID id, const char* path) {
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

static void assets_mark_used(ASSETS* assets, const YTEXT_VALUE* value) {
    if (value->type == YTEXT_TYPE_REFERENCE && strcmp(value->reference.kind, "ext") == 0) {
        for (u32 i = 0; i < assets->count; ++i) assets->lines[i].is_used |= strcmp(assets->lines[i].key, value->reference.name) == 0;
    } else if (value->type == YTEXT_TYPE_ARRAY) {
        for (u32 i = 0; i < value->count; ++i) assets_mark_used(assets, &value->items[i]);
    } else if (value->type == YTEXT_TYPE_TABLE) {
        for (u32 i = 0; i < value->table->count; ++i) assets_mark_used(assets, &value->table->entries[i].value);
    }
}

static void assets_destroy(ASSETS* assets, b8 remove_unused) {
    YTEXT_SECTION* section = ytext_section(assets->text, "ext_resource");
    for (u32 i = 0; remove_unused && section && i < assets->count; ++i) {
        if (!assets->lines[i].is_used) ytext_remove(&section->values, assets->lines[i].key);
    }
    if (assets->lines) yfree(assets->lines);
    map_destroy(&assets->by_id);
    yfree(assets);
}

// Into another document, where assets have other numbers.
static void value_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_VALUE* value, YTEXT_VALUE* out_value) {
    *out_value = *value;
    switch (value->type) {
        case YTEXT_TYPE_STRING: out_value->string = ytext_keep(to, value->string); break;
        case YTEXT_TYPE_REFERENCE: {
            YTEXT_ASSET asset;
            out_value->reference.kind = ytext_keep(to, value->reference.kind);
            if (assets->own_ids && strcmp(value->reference.kind, "entity") == 0) {
                const u64 id = map_get(assets->own_ids, (u64)assets->scene << 32 | id_from_text(value->reference.name));
                char id_text[16];
                id_to_text((u32)id, id_text);
                if (id) {
                    out_value->reference.name = ytext_keep(to, id_text);
                    break;
                }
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

// ---- Writing ----

typedef struct WRITER {
    SCENE_TREE* tree;
    YTEXT* text;
    ASSETS* assets;
    ENTITY_HANDLE* entities;
    u32* ids;  // As they are written.
    u32* scenes;  // The place of the first entity of the scene that it came with. 0: this one.
    u32 count;
    MAP places;           // From an entity's index + 1 to its place in `entities` + 1.
    MAP own_ids;          // From a scene's place and an ID in its own file to the one that is written.
    YTEXT_TABLE scratch;  // For the functions that only write into tables.
    const char* component;
    const char* entity;
    WARNINGS warnings;
} WRITER;

static u32 parent_place(const WRITER* w, u32 place) {
    const HIERARCHY_COMP* links = yworld_get(w->tree->world, w->entities[place], w->tree->hierarchy);
    return (u32)map_get(&w->places, (u64)links->parent.index + 1) - 1;
}

static void write_problem(WRITER* w, const char* field, const char* problem) {
    if (!is_first_time(&w->warnings, w->component, field, problem)) return;
    PRINT_WARNING("Saving a scene: %s%s%s of the entity '%s' %s", w->component, field[0] ? "." : "", field, w->entity, problem);
}

static YTEXT_VALUE text_value(WRITER* w, const char* string) {
    return (YTEXT_VALUE){.type = YTEXT_TYPE_STRING, .string = ytext_keep(w->text, string)};
}

static YTEXT_VALUE integer_value(i64 number) {
    return (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .integer = number};
}

static YTEXT_VALUE floats_value(WRITER* w, const f32* values, u32 count) {
    ytext_set_f32s(w->text, &w->scratch, "v", values, count);
    return *ytext_get(&w->scratch, "v");
}

static YTEXT_VALUE flags_value(WRITER* w, const YPROPERTY_DESC* property, const void* value) {
    u64 left = (u64)yproperty_number_get(property, value);
    // Some values can have several bits.
    YTEXT_VALUE items[65];
    u32 count = 0;
    for (u32 i = 0; i < property->value_count && left; ++i) {
        const u64 bits = (u64)property->values[i].value;
        if (!bits || (left & bits) != bits) continue;
        items[count++] = text_value(w, property->values[i].name);
        left &= ~bits;
    }
    if (left) items[count++] = integer_value((i64)left);
    YTEXT_VALUE* out_items = ytext_set_array(w->text, &w->scratch, "v", count);
    memcpy(out_items, items, sizeof(YTEXT_VALUE) * count);
    return *ytext_get(&w->scratch, "v");
}

static void struct_write(WRITER* w, const YSTRUCT_DESC* desc, const void* structure, const void* defaults, YTEXT_TABLE* table);

// `defaults`: what a struct in it leaves out.
static YTEXT_VALUE value_write(WRITER* w, const YPROPERTY_DESC* property, const void* value, const void* defaults) {
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: return (YTEXT_VALUE){.type = YTEXT_TYPE_BOOL, .boolean = *(const b8*)value != 0};
        case YPROPERTY_TYPE_I32: return integer_value(*(const i32*)value);
        case YPROPERTY_TYPE_U32: return integer_value(*(const u32*)value);
        case YPROPERTY_TYPE_I64: return integer_value(*(const i64*)value);
        case YPROPERTY_TYPE_U64: return (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .is_large = *(const u64*)value > INT64_MAX, .integer = *(const i64*)value};
        case YPROPERTY_TYPE_F32: ytext_set_f32(w->text, &w->scratch, "v", *(const f32*)value); return *ytext_get(&w->scratch, "v");
        case YPROPERTY_TYPE_F64: ytext_set_f64(w->text, &w->scratch, "v", *(const f64*)value); return *ytext_get(&w->scratch, "v");
        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: return floats_value(w, value, property->size / sizeof(f32));
        case YPROPERTY_TYPE_STRING: return text_value(w, value);
        case YPROPERTY_TYPE_YNAME: {
            const yname name = *(const yname*)value;
            if (name != YNAME_NONE && !yname_string(name)[0]) write_problem(w, property->name, "is a name without a known text (see yname_create). It is left empty.");
            return text_value(w, yname_string(name));
        }
        case YPROPERTY_TYPE_ASSET_ID: {
            const ASSET_ID id = *(const ASSET_ID*)value;
            if (!asset_id_is_valid(id)) return text_value(w, "");
            return (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {"ext", asset_number(w->assets, id, "")}};
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            const ENTITY_HANDLE entity = *(const ENTITY_HANDLE*)value;
            const u64 place = entity_handle_is_valid(entity) ? map_get(&w->places, (u64)entity.index + 1) : 0;
            if (place && entity_handle_equals(w->entities[place - 1], entity)) {
                char id[16];
                id_to_text(w->ids[place - 1], id);
                return (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {"entity", ytext_keep(w->text, id)}};
            }
            if (yworld_is_alive(w->tree->world, entity)) write_problem(w, property->name, "refers to an entity outside of the scene, which can't be saved.");
            return text_value(w, "");
        }
        case YPROPERTY_TYPE_ENUM: {
            const i64 number = yproperty_number_get(property, value);
            const YENUM_VALUE* known = yproperty_value_of(property, number);
            return known ? text_value(w, known->name) : integer_value(number);
        }
        case YPROPERTY_TYPE_FLAGS: return flags_value(w, property, value);
        case YPROPERTY_TYPE_STRUCT: {
            YTEXT_TABLE owner = {0};
            YTEXT_TABLE* table = ytext_set_table(w->text, &owner, "table");
            struct_write(w, property->structure, value, defaults, table);
            return (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = table};
        }
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: {
            const YPROPERTY_DESC* element = property->element;
            const u32 count = yproperty_item_count(property, value);
            YTEXT_TABLE owner = {0};
            YTEXT_VALUE* items = ytext_set_array(w->text, &owner, "items", count);
            for (u32 i = 0; i < count; ++i) {
                items[i] = value_write(w, element, yproperty_item(property, value, i), element->type == YPROPERTY_TYPE_STRUCT ? element->structure->default_value : 0);
            }
            return (YTEXT_VALUE){.type = YTEXT_TYPE_ARRAY, .count = count, .items = items};
        }
        case YPROPERTY_TYPE_NONE:
        case YPROPERTY_TYPE_COUNT: break;
    }
    return text_value(w, "");
}

static void struct_write(WRITER* w, const YSTRUCT_DESC* desc, const void* structure, const void* defaults, YTEXT_TABLE* table) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        const void* value = yproperty_get(property, structure);
        const void* default_value = yproperty_get(property, defaults);
        if (!(property->flags & YPROP_SERIALIZE) || yproperty_equals(property, value, default_value)) continue;
        const YTEXT_VALUE written = value_write(w, property, value, default_value);
        // An entity that is gone is the same as none.
        if (property->type == YPROPERTY_TYPE_ENTITY_HANDLE && is_empty_text(&written) && !entity_handle_is_valid(*(const ENTITY_HANDLE*)default_value)) continue;
        // Only something in it that isn't saved is different.
        if (property->type == YPROPERTY_TYPE_STRUCT && !written.table->count) continue;
        ytext_set(w->text, table, property->name, written);
    }
}

// What wasn't understood when the entity was read.
static b8 kept_write(WRITER* w, const SCENE_ENTITY_COMP* scene_entity, YTEXT_SECTION* section) {
    if (!scene_entity->kept) return true;
    YTEXT* kept = ytext_parse(scene_entity->kept, scene_entity->kept_size, "an entity's unknown components", false);
    if (!kept) return false;
    const YTEXT_SECTION* whole = ytext_section(kept, "entity");
    for (u32 i = 0; whole && i < whole->attributes.count; ++i) {
        const YTEXT_ENTRY* entry = &whole->attributes.entries[i];
        if (ytext_get(&section->attributes, entry->key)) continue;
        YTEXT_VALUE value;
        value_copy(w->text, kept, w->assets, &entry->value, &value);
        ytext_set(w->text, &section->attributes, entry->key, value);
    }
    for (u32 i = 0; whole && i < whole->values.count; ++i) {
        const YTEXT_ENTRY* entry = &whole->values.entries[i];
        if (ytext_get(&section->values, entry->key)) continue;  // Its type is known by now, and the entity got one.
        YTEXT_VALUE value;
        value_copy(w->text, kept, w->assets, &entry->value, &value);
        ytext_set(w->text, &section->values, entry->key, value);
    }
    ytext_destroy(kept);
    return true;
}

// Adds what isn't there. Tables in both are gone through.
static void fields_add(WRITER* w, YTEXT* from, const YTEXT_TABLE* fields, YTEXT_TABLE* table, b8 only_tables) {
    for (u32 i = 0; i < fields->count; ++i) {
        const YTEXT_ENTRY* entry = &fields->entries[i];
        const YTEXT_VALUE* there = ytext_get(table, entry->key);
        if (there && there->type == YTEXT_TYPE_TABLE && entry->value.type == YTEXT_TYPE_TABLE) {
            fields_add(w, from, entry->value.table, there->table, false);
        } else if (!there && !only_tables) {
            YTEXT_VALUE value;
            value_copy(w->text, from, w->assets, &entry->value, &value);
            ytext_set(w->text, table, entry->key, value);
        }
    }
}

static b8 kept_fields_write(WRITER* w, const SCENE_ENTITY_COMP* scene_entity, YTEXT_SECTION* section) {
    if (!scene_entity->kept) return true;
    YTEXT* kept = ytext_parse(scene_entity->kept, scene_entity->kept_size, "an entity's unknown fields", false);
    if (!kept) return false;
    // Not of components that the entity doesn't have anymore.
    const YTEXT_SECTION* fields = ytext_section(kept, "fields");
    if (fields) fields_add(w, kept, &fields->values, &section->values, true);
    ytext_destroy(kept);
    return true;
}

static b8 entity_write(WRITER* w, u32 place) {
    SCENE_TREE* tree = w->tree;
    YWORLD* world = tree->world;
    const ENTITY_HANDLE entity = w->entities[place];
    YTEXT_SECTION* section = ytext_section_add(w->text, "entity");
    char id[16];
    id_to_text(w->ids[place], id);
    ytext_set_string(w->text, &section->attributes, "id", id);
    const NAME_COMP* name = yworld_get(world, entity, tree->name);
    w->entity = name ? yname_string(name->name) : id;
    if (name) ytext_set_string(w->text, &section->attributes, "name", w->entity);
    if (place) {
        id_to_text(w->ids[parent_place(w, place)], id);
        ytext_set_string(w->text, &section->attributes, "parent", id);
    }
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (component == tree->name || !yworld_has(world, entity, component)) continue;
        const COMPONENT_DESC* desc = yworld_component_desc(world, component);
        w->component = desc->name;
        if (!is_in_files(tree, component, desc)) {
            // Often on purpose, but it can also have been forgotten.
            if (component > tree->engine_component_count && desc->size) write_problem(w, "", "isn't saved, because its type has no properties.");
        } else if (desc->size == 0) {
            ytext_set_b8(w->text, &section->values, desc->name, true);
        } else {
            YTEXT_TABLE* table = ytext_set_table(w->text, &section->values, desc->name);
            struct_write(w, desc->properties, yworld_get(world, entity, component), desc->properties->default_value, table);
        }
    }
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(world, entity, tree->scene_entity);
    w->assets->own_ids = &w->own_ids;
    w->assets->scene = w->scenes[place];
    return kept_fields_write(w, scene_entity, section) && kept_write(w, scene_entity, section);
}

#define ID_STEP 0x9E3779B97F4A7C15ULL

static u32 id_make(u64* state, const MAP* used) {
    u32 id;
    do {
        id = (u32)mix(*state += ID_STEP) | 0x10000000U;  // Always 8 digits.
    } while (map_get(used, id));
    return id;
}

// Every entity gets an ID that nothing else in the file has. In a scene that is put into this one, entities keep the IDs of
// their own file, and get others here: made of those and the scene's number, so that they are the same each time, whatever
// else is there.
static b8 ids_write(WRITER* w) {
    SCENE_TREE* tree = w->tree;
    YWORLD* world = tree->world;
    MAP used = {0};
    const ASSET_ID random = asset_id_generate();
    u64 state = random.hi ^ random.lo;
    for (u32 i = 0; i < w->count; ++i) {
        const u32 parent = i ? parent_place(w, i) : 0;
        w->scenes[i] = i && yworld_has(world, w->entities[i], tree->scene_file) ? i : w->scenes[parent];
        const SCENE_ENTITY_COMP* scene_entity = yworld_get(world, w->entities[i], tree->scene_entity);
        if (w->scenes[i] || !scene_entity || !scene_entity->id || map_get(&used, scene_entity->id)) continue;
        w->ids[i] = scene_entity->id;
        map_put(&used, w->ids[i], 1);
    }
    b8 ok = true;
    for (u32 i = 0; i < w->count && ok; ++i) {
        SCENE_ENTITY_COMP* scene_entity = yworld_get(world, w->entities[i], tree->scene_entity);
        u32 own_id = scene_entity ? scene_entity->id : 0;
        if (!w->ids[i] && (!own_id || !w->scenes[i])) {
            own_id = id_make(&state, &used);
            if (scene_entity) {
                scene_entity->id = own_id;
            } else {
                ok = yworld_add(world, w->entities[i], tree->scene_entity, &(SCENE_ENTITY_COMP){.id = own_id});
            }
            if (!w->scenes[i]) w->ids[i] = own_id;
        }
        if (w->scenes[i]) {
            u32 above = w->ids[parent_place(w, i)];
            if (w->scenes[i] == i) {
                SCENE_FILE_COMP* file = yworld_get(world, w->entities[i], tree->scene_file);
                if (!file->number) file->number = (u32)mix(state += ID_STEP) | 1U;
                above = file->number;
            }
            u64 own_state = (u64)own_id << 32 | above;
            w->ids[i] = id_make(&own_state, &used);
        }
        map_put(&used, w->ids[i], 1);
        const u64 key = (u64)w->scenes[i] << 32 | own_id;
        if (!map_get(&w->own_ids, key)) map_put(&w->own_ids, key, w->ids[i]);
    }
    map_destroy(&used);
    return ok;
}

// The file's own part: its ID, its assets, and sections that only others know.
static b8 file_write(WRITER* w) {
    SCENE_TREE* tree = w->tree;
    SCENE_FILE_COMP* file = yworld_get(tree->world, w->entities[0], tree->scene_file);
    if (!file) {
        if (!yworld_add(tree->world, w->entities[0], tree->scene_file, &(SCENE_FILE_COMP){0})) return false;
        file = yworld_get(tree->world, w->entities[0], tree->scene_file);
    }
    if (!asset_id_is_valid(file->id)) file->id = asset_id_generate();
    w->text = file->text ? ytext_parse(file->text, file->text_size, "a scene's file", false) : ytext_create();
    if (!w->text) return false;
    YTEXT_TABLE* root = ytext_root(w->text);
    ytext_set_id(w->text, root, "id", file->id);
    w->assets = assets_create(w->text);
    for (u32 i = 0; i < root->count; ++i) assets_mark_used(w->assets, &root->entries[i].value);
    for (const YTEXT_SECTION* section = ytext_sections(w->text); section; section = section->next) {
        if (strcmp(section->name, "ext_resource") == 0) continue;
        for (u32 i = 0; i < section->attributes.count; ++i) assets_mark_used(w->assets, &section->attributes.entries[i].value);
        for (u32 i = 0; i < section->values.count; ++i) assets_mark_used(w->assets, &section->values.entries[i].value);
    }
    return true;
}

// The next save starts with these assets, so that they keep their numbers.
static b8 file_remember(WRITER* w) {
    YTEXT* text = ytext_create();
    // Everything that isn't an entity. The values stay in the other document, which is written before that goes.
    *ytext_root(text) = *ytext_root(w->text);
    for (const YTEXT_SECTION* section = ytext_sections(w->text); section; section = section->next) {
        if (strcmp(section->name, "entity") == 0) continue;
        YTEXT_SECTION* copy = ytext_section_add(text, section->name);
        copy->attributes = section->attributes;
        copy->values = section->values;
    }
    SCENE_TREE* tree = w->tree;
    char* kept;
    u32 kept_size;
    const b8 ok = text_keep(tree, text, &kept, &kept_size);
    if (ok) {
        SCENE_FILE_COMP* file = yworld_get(tree->world, w->entities[0], tree->scene_file);
        scene_file_drop(file, 1, tree);
        file->text = kept;
        file->text_size = kept_size;
    }
    ytext_destroy(text);
    return ok;
}

static YTEXT* scene_document(SCENE_TREE* tree, ENTITY_HANDLE root) {
    if (!yworld_is_alive(tree->world, root)) {
        PRINT_ERROR("A scene can't be saved, because its first entity is gone.");
        return 0;
    }
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("A scene can't be saved while a query runs, or in a component's init or drop.");
        return 0;
    }
    WRITER w = {.tree = tree};
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) ++w.count;
    w.entities = yallocate_aligned(sizeof(ENTITY_HANDLE) * w.count, 8, MEMORY_TAG_SCENE);
    w.ids = yallocate_aligned(sizeof(u32) * w.count, 8, MEMORY_TAG_SCENE);
    yzero_memory(w.ids, sizeof(u32) * w.count);
    w.scenes = yallocate_aligned(sizeof(u32) * w.count, 8, MEMORY_TAG_SCENE);
    yzero_memory(w.scenes, sizeof(u32) * w.count);
    u32 i = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        w.entities[i++] = entity;
        map_put(&w.places, (u64)entity.index + 1, i);
    }
    b8 ok = ids_write(&w) && file_write(&w);
    for (i = 0; i < w.count && ok; ++i) ok = entity_write(&w, i);
    if (w.assets) assets_destroy(w.assets, true);
    ok = ok && file_remember(&w);
    if (!ok) {
        PRINT_ERROR("A scene can't be saved, because there is no memory.");
        if (w.text) ytext_destroy(w.text);
        w.text = 0;
    }
    map_destroy(&w.places);
    map_destroy(&w.own_ids);
    yfree(w.scenes);
    yfree(w.entities);
    yfree(w.ids);
    return w.text;
}

char* scene_file_write(SCENE_TREE* tree, ENTITY_HANDLE root, u64* out_length) {
    YTEXT* text = scene_document(tree, root);
    if (!text) return 0;
    char* written = ytext_write(text, out_length);
    ytext_destroy(text);
    return written;
}

b8 scene_file_save(SCENE_TREE* tree, ENTITY_HANDLE root, const char* path, b8* out_changed) {
    if (out_changed) *out_changed = false;
    YTEXT* text = scene_document(tree, root);
    if (!text) return false;
    const b8 ok = ytext_save(text, path, out_changed);
    ytext_destroy(text);
    return ok;
}

ASSET_ID scene_file_id_get(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    const SCENE_FILE_COMP* file = yworld_get(tree->world, root, tree->scene_file);
    return file ? file->id : ASSET_ID_NONE;
}

b8 scene_file_id_set(SCENE_TREE* tree, ENTITY_HANDLE root, ASSET_ID id) {
    SCENE_FILE_COMP* file = yworld_get(tree->world, root, tree->scene_file);
    if (!file) return yworld_add(tree->world, root, tree->scene_file, &(SCENE_FILE_COMP){.id = id});
    file->id = id;
    return true;
}
