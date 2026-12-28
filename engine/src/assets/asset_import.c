#include "asset_import.h"

#include "assets/asset_model.h"
#include "assets/asset_types.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "io/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

b8 asset_import_path(const char* asset_path, char* out_path) {
    const i32 length = snprintf(out_path, VFS_PATH_MAX, "%s%s", asset_path, ASSET_IMPORT_EXTENSION);
    if (length > 0 && length < VFS_PATH_MAX) return true;
    PRINT_ERROR("The path '%s' is too long.", asset_path);
    return false;
}

// Sets a new ID, or leaves the table as it is if the system has none.
static b8 id_generate(YTEXT* text, YTEXT_TABLE* table, const char* key) {
    const ASSET_ID id = asset_id_generate();
    if (!asset_id_is_valid(id)) return false;
    ytext_set_id(text, table, key, id);
    return true;
}

//START Settings
const ASSET_SETTING* asset_import_settings(E_ASSET_TYPE type, u32* out_count) {
    static const char* const usages[] = {"material", "picture", 0};
    static const ASSET_SETTING model[] = {
        {"scale", ASSET_SETTING_NUMBER, 1.0, 0, "Scale", "Makes the whole model larger or smaller. For models that weren't made in meters."},
        {"import_animations", ASSET_SETTING_BOOL, 1.0, 0, "Import Animations", "Only glTF files have some. Without them the model takes less memory."},
        {"separate_parts", ASSET_SETTING_BOOL, 0.0, 0, "Separate Parts", "Each mesh, skeleton and animation gets a cooked file of its own, for using only some of them."},
    };
    static const ASSET_SETTING texture[] = {
        {"usage", ASSET_SETTING_CHOICE, 0.0, usages, "Usage", "Material: compressed for the GPU, with mipmaps. Picture: as it is, for the UI and fonts. The pictures of a sky are that by themselves."},
    };
    *out_count = type == ASSET_TYPE_MODEL ? 3 : type == ASSET_TYPE_TEXTURE ? 1 : 0;
    return type == ASSET_TYPE_MODEL ? model : type == ASSET_TYPE_TEXTURE ? texture : 0;
}

b8 asset_import_material_get(YTEXT* import, const char* key, YTEXT_ASSET* out_asset) {
    const YTEXT_SECTION* overrides = import ? ytext_section(import, "sub_asset_overrides") : 0;
    char name[512];
    if (!overrides || snprintf(name, sizeof(name), "%s%s", key, ASSET_OVERRIDE_MATERIAL) >= (i32)sizeof(name)) return false;
    const YTEXT_VALUE* value = ytext_get(&overrides->values, name);
    if (!value) return false;
    if (ytext_value_asset(import, value, out_asset)) return true;
    // Written by hand, only the path.
    *out_asset = (YTEXT_ASSET){.path = value->type == YTEXT_TYPE_STRING ? value->string : ""};
    return out_asset->path[0] != 0;
}
static b8 events_key(const char* key, char out_key[512]) {
    const i32 length = snprintf(out_key, 512, "%s%s", key, ASSET_OVERRIDE_EVENTS);
    return length > 0 && length < 512;
}

static int events_compare(const void* a, const void* b) {
    const f32 first = ((const ANIMATION_EVENT*)a)->time, second = ((const ANIMATION_EVENT*)b)->time;
    return first < second ? -1 : first > second;
}

u32 asset_import_events_get(YTEXT* import, const char* key, ANIMATION_EVENT out_events[ASSET_EVENTS_MAX]) {
    const YTEXT_SECTION* overrides = import ? ytext_section(import, "sub_asset_overrides") : 0;
    char name[512];
    const YTEXT_VALUE* list = overrides && events_key(key, name) ? ytext_get(&overrides->values, name) : 0;
    if (!list) return 0;
    if (list->type != YTEXT_TYPE_ARRAY) {
        PRINT_WARNING("'%s' has to be a list, such as [{ name = \"step\", time = 0.2 }].", name);
        return 0;
    }
    u32 count = 0;
    for (u32 i = 0; i < list->count; ++i) {
        const YTEXT_TABLE* table = list->items[i].type == YTEXT_TYPE_TABLE ? list->items[i].table : 0;
        const f64 time = ytext_get_f64(table, "time", -1.0), volume = ytext_get_f64(table, "volume", 1.0);
        if (!table || !(time >= 0.0 && time < 1000000.0) || !(volume >= 0.0 && volume < 1000000.0) || count == ASSET_EVENTS_MAX) {
            PRINT_WARNING("Event %u of '%s' can't be used. It needs a time in seconds, and there can be %u.", i + 1, name, ASSET_EVENTS_MAX);
            continue;
        }
        ANIMATION_EVENT* event = &out_events[count++];
        *event = (ANIMATION_EVENT){.time = (f32)time, .volume = (f32)volume};
        snprintf(event->name, sizeof(event->name), "%s", ytext_get_string(table, "name", ""));
        const YTEXT_VALUE* sound = ytext_get(table, "sound");
        YTEXT_ASSET asset;
        if (sound && ytext_value_asset(import, sound, &asset)) event->sound = asset.id;
        if (sound && !asset_id_is_valid(event->sound)) PRINT_WARNING("The sound of event %u of '%s' has no ID.", i + 1, name);
    }
    qsort(out_events, count, sizeof(ANIMATION_EVENT), events_compare);
    return count;
}

b8 asset_import_events_set(YTEXT* import, const char* key, const ANIMATION_EVENT* events, u32 count, PFN_ASSET_PATH_GET path_get, void* user) {
    char name[512];
    if (!events_key(key, name) || count > ASSET_EVENTS_MAX) return false;
    YTEXT_SECTION* section = ytext_section_ensure(import, "sub_asset_overrides");
    if (!count) {
        ytext_remove(&section->values, name);
        if (!section->values.count) ytext_section_remove(import, section);
        return true;
    }
    YTEXT_VALUE* list = ytext_set_array(import, &section->values, name, count);
    // Adding the tables moves the list, so they are made first.
    YTEXT_TABLE* tables[ASSET_EVENTS_MAX];
    static const char* const place = "~";
    for (u32 i = 0; i < count; ++i) {
        tables[i] = ytext_set_table(import, &section->values, place);
        ytext_remove(&section->values, place);
        if (events[i].name[0]) ytext_set_string(import, tables[i], "name", events[i].name);
        if (asset_id_is_valid(events[i].sound)) ytext_set_asset(import, tables[i], "sound", events[i].sound, path_get(events[i].sound, user));
        ytext_set_f32(import, tables[i], "time", events[i].time);
        if (events[i].volume != 1.0f) ytext_set_f32(import, tables[i], "volume", events[i].volume);
    }
    for (u32 i = 0; i < count; ++i) list[i] = (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = tables[i]};
    return true;
}

static b8 sockets_key(const char* key, char out_key[512]) {
    const i32 length = snprintf(out_key, 512, "%s%s", key, ASSET_OVERRIDE_SOCKETS);
    return length > 0 && length < 512;
}

static b8 read_vec_floats(const YTEXT_TABLE* table, const char* key, f32* out, u32 count) {
    const YTEXT_VALUE* v = ytext_get(table, key);
    if (!v || v->type != YTEXT_TYPE_ARRAY || v->count < count) return false;
    for (u32 i = 0; i < count; ++i) {
        if (v->items[i].type == YTEXT_TYPE_FLOAT) out[i] = (f32)v->items[i].real;
        else if (v->items[i].type == YTEXT_TYPE_INT) out[i] = (f32)v->items[i].integer;
        else return false;
    }
    return true;
}

u32 asset_import_sockets_get(YTEXT* import, const char* key, ASSET_IMPORT_SOCKET out_sockets[ASSET_SOCKETS_MAX]) {
    const YTEXT_SECTION* overrides = import ? ytext_section(import, "sub_asset_overrides") : 0;
    char name[512];
    const YTEXT_VALUE* list = overrides && sockets_key(key, name) ? ytext_get(&overrides->values, name) : 0;
    if (!list) return 0U;
    if (list->type != YTEXT_TYPE_ARRAY) {
        PRINT_WARNING("'%s' has to be a list, such as [{ joint = \"hand_r\", name = \"weapon\" }].", name);
        return 0U;
    }
    u32 count = 0U;
    for (u32 i = 0; i < list->count; ++i) {
        const YTEXT_TABLE* table = list->items[i].type == YTEXT_TYPE_TABLE ? list->items[i].table : 0;
        const char* sname = ytext_get_string(table, "name", "");
        const char* jname = ytext_get_string(table, "joint", "");
        if (!table || !sname[0] || !jname[0] || count == ASSET_SOCKETS_MAX) {
            PRINT_WARNING("Socket %u of '%s' needs both 'name' and 'joint', max %u.", i + 1U, name, ASSET_SOCKETS_MAX);
            continue;
        }
        ASSET_IMPORT_SOCKET s = {
            .position = {{{0.0f, 0.0f, 0.0f}}},
            .rotation = {{{0.0f, 0.0f, 0.0f, 1.0f}}},
            .scale = {{{1.0f, 1.0f, 1.0f}}},
        };
        snprintf(s.name, sizeof(s.name), "%s", sname);
        snprintf(s.joint, sizeof(s.joint), "%s", jname);
        read_vec_floats(table, "position", s.position.elements, 3U);
        read_vec_floats(table, "rotation", s.rotation.elements, 4U);
        read_vec_floats(table, "scale", s.scale.elements, 3U);
        out_sockets[count++] = s;
    }
    return count;
}

b8 asset_import_sockets_set(YTEXT* import, const char* key, const ASSET_IMPORT_SOCKET* sockets, u32 count) {
    char name[512];
    if (!sockets_key(key, name) || count > ASSET_SOCKETS_MAX) return false;
    YTEXT_SECTION* section = ytext_section_ensure(import, "sub_asset_overrides");
    if (!count) {
        ytext_remove(&section->values, name);
        if (!section->values.count) ytext_section_remove(import, section);
        return true;
    }
    YTEXT_VALUE* list = ytext_set_array(import, &section->values, name, count);
    YTEXT_TABLE* tables[ASSET_SOCKETS_MAX];
    static const char* const place = "~";
    for (u32 i = 0; i < count; ++i) {
        const ASSET_IMPORT_SOCKET* s = &sockets[i];
        tables[i] = ytext_set_table(import, &section->values, place);
        ytext_remove(&section->values, place);
        ytext_set_string(import, tables[i], "joint", s->joint);
        ytext_set_string(import, tables[i], "name", s->name);
        if (s->position.x != 0.0f || s->position.y != 0.0f || s->position.z != 0.0f) {
            ytext_set_f32s(import, tables[i], "position", s->position.elements, 3U);
        }
        if (s->rotation.x != 0.0f || s->rotation.y != 0.0f || s->rotation.z != 0.0f || s->rotation.w != 1.0f) {
            ytext_set_f32s(import, tables[i], "rotation", s->rotation.elements, 4U);
        }
        if (s->scale.x != 1.0f || s->scale.y != 1.0f || s->scale.z != 1.0f) {
            ytext_set_f32s(import, tables[i], "scale", s->scale.elements, 3U);
        }
    }
    for (u32 i = 0; i < count; ++i) list[i] = (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = tables[i]};
    return true;
}
//END Settings

//START Files with a .import file
static b8 parts_ensure(const char* asset_path, YTEXT* text, b8* out_changed) {
    YTEXT* scratch = ytext_create();
    YTEXT_TABLE* keys = ytext_root(scratch);
#ifdef YASSETS_COOKED_ONLY
    b8 result = false;
    PRINT_ERROR("'%s' can't be read, as this program was built without importers.", asset_path);
#else
    b8 result = asset_model_keys(asset_path, scratch, keys);
#endif
    YTEXT_SECTION* parts = ytext_section(text, "sub_assets");
    if (result && keys->count && !parts) parts = ytext_section_add(text, "sub_assets");
    for (u32 i = 0; result && i < keys->count; ++i) {
        const char* key = keys->entries[i].key;
        if (!ytext_get(&parts->values, key)) {
            result = id_generate(text, &parts->values, key);
            *out_changed = true;
        } else if (!asset_id_is_valid(ytext_get_id(&parts->values, key))) {
            PRINT_ERROR("'%s%s': the ID of '%s' isn't a UUID.", asset_path, ASSET_IMPORT_EXTENSION, key);
            result = false;
        }
    }
    for (u32 i = 0; result && parts && i < parts->values.count; ++i) {
        const char* key = parts->values.entries[i].key;
        if (!ytext_get(keys, key)) PRINT_INFO("'%s' has no '%s' anymore. Its ID is kept.", asset_path, key);
    }
    ytext_destroy(scratch);
    return result;
}

static b8 import_ensure(const char* asset_path, const ASSET_FILE_TYPE* type, b8* out_changed) {
    char path[VFS_PATH_MAX];
    if (!asset_import_path(asset_path, path)) return false;
    const b8 is_there = filesystem_exists(path);
    YTEXT* text = is_there ? ytext_load(path, false) : ytext_create();
    if (!text) return false;

    YTEXT_TABLE* root = ytext_root(text);
    b8 result = true;
    b8 is_changed = !is_there || !ytext_get(root, "id") || !ytext_get(root, "importer") || !ytext_get(root, "type");
    if (!ytext_get(root, "id")) {
        result = id_generate(text, root, "id");
    } else if (!asset_id_is_valid(ytext_get_id(root, "id"))) {
        PRINT_ERROR("'%s': the ID isn't a UUID.", path);
        result = false;
    }
    if (!ytext_get(root, "importer")) ytext_set_string(text, root, "importer", type->importer);
    if (!ytext_get(root, "type")) ytext_set_string(text, root, "type", asset_type_name(type->type));
    if (result && type->type == ASSET_TYPE_MODEL) result = parts_ensure(asset_path, text, &is_changed);
    // Only then, as saving would take out the comments of an author.
    if (result && is_changed) result = ytext_save(text, path, out_changed);
    ytext_destroy(text);
    return result;
}

static b8 import_renew(const char* asset_path) {
    char path[VFS_PATH_MAX];
    if (!asset_import_path(asset_path, path)) return false;
    YTEXT* text = ytext_load(path, false);
    if (!text) return false;
    b8 result = id_generate(text, ytext_root(text), "id");
    YTEXT_SECTION* parts = ytext_section(text, "sub_assets");
    for (u32 i = 0; result && parts && i < parts->values.count; ++i) {
        result = id_generate(text, &parts->values, parts->values.entries[i].key);
    }
    result = result && ytext_save(text, path, 0);
    ytext_destroy(text);
    return result;
}
//END Files with a .import file

//START Files with their ID inside
// Changes only the ID in the text of the file, so that comments and the order of an author stay.
static b8 inside_id_write(const char* path, b8 is_renewed, b8* out_changed) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;
    YTEXT* text = ytext_parse(bytes, size, path, false);
    if (!text) {
        yfree(bytes);
        return false;
    }
    const char* old_id = ytext_get_string(ytext_root(text), "id", 0);
    const b8 has_id = ytext_get(ytext_root(text), "id") != 0;
    ASSET_ID id;
    b8 result = true;
    if (has_id && !asset_id_from_string(old_id, &id)) {
        PRINT_ERROR("'%s': the ID isn't a UUID.", path);
        result = false;
    } else if (!has_id || is_renewed) {
        char id_text[UUID_TEXT_SIZE];
        id = asset_id_generate();
        asset_id_to_string(id, id_text);
        char* new_bytes = yallocate(size + 64, MEMORY_TAG_RESOURCE);
        i32 length;
        if (has_id) {
            // In front of all sections, so the first one is it.
            const char* place = strstr(bytes, old_id);
            const i32 before = place ? (i32)(place - bytes) : 0;
            length = snprintf(new_bytes, size + 64, "%.*s%s%s", before, bytes, id_text, place ? place + UUID_TEXT_SIZE - 1 : "");
            result = place != 0;
        } else {
            // A line of its own behind the one with the version.
            const char* line = strstr(bytes, "!version");
            const char* line_end = strchr(line, '\n');
            const i32 before = line_end ? (i32)(line_end - bytes) + 1 : (i32)size;
            length = snprintf(new_bytes, size + 64, "%.*s%sid = \"%s\"\n%s", before, bytes, line_end ? "" : "\n", id_text, line_end ? line_end + 1 : "");
        }
        result = result && asset_id_is_valid(id) && filesystem_write_file(path, new_bytes, (u64)length);
        if (out_changed) *out_changed = result;
        yfree(new_bytes);
    }
    ytext_destroy(text);
    yfree(bytes);
    return result;
}
//END Files with their ID inside

b8 asset_id_ensure(const char* asset_path, b8* out_changed) {
    if (out_changed) *out_changed = false;
    const ASSET_FILE_TYPE* type = asset_file_type(asset_path);
    if (!type) {
        PRINT_ERROR("'%s' isn't an asset.", asset_path);
        return false;
    }
    return type->importer ? import_ensure(asset_path, type, out_changed) : inside_id_write(asset_path, false, out_changed);
}

b8 asset_id_renew(const char* asset_path) {
    const ASSET_FILE_TYPE* type = asset_file_type(asset_path);
    if (!type) {
        PRINT_ERROR("'%s' isn't an asset.", asset_path);
        return false;
    }
    return type->importer ? import_renew(asset_path) : inside_id_write(asset_path, true, 0);
}
