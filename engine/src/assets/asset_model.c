#include "asset_model.h"

#include "assets/asset_types.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "vendor/cgltf.h"

#include <stdio.h>
#include <string.h>

//START glTF
static void key_write(char out_key[ASSET_KEY_MAX], const char* prefix, const char* name, u32 index, u32 same_before) {
    if (!name || !name[0]) {
        snprintf(out_key, ASSET_KEY_MAX, "%s#%u", prefix, index);
    } else if (same_before) {
        snprintf(out_key, ASSET_KEY_MAX, "%s%.255s#%u", prefix, name, same_before + 1);
    } else {
        snprintf(out_key, ASSET_KEY_MAX, "%s%.255s", prefix, name);
    }
}

// How many before this one have the same name.
#define SAME_BEFORE(array, index, out_count)                                                       \
    for (u32 same = 0; same < (index); ++same) {                                                   \
        if ((array)[same].name && (array)[index].name && strcmp((array)[same].name, (array)[index].name) == 0) ++(out_count); \
    }

#define KEYS_ADD(array, array_count, prefix)                                  \
    for (u32 index = 0; index < (u32)(array_count); ++index) {                \
        u32 same_before = 0;                                                  \
        SAME_BEFORE(array, index, same_before)                                \
        key_write(key, prefix, (array)[index].name, index, same_before);      \
        ytext_set_b8(text, out_keys, key, true);                              \
    }

static b8 image_is_inside(const cgltf_image* image) {
    return image->buffer_view || (image->uri && strncmp(image->uri, "data:", 5) == 0);
}

b8 asset_gltf_image_key(const cgltf_data* data, const cgltf_image* image, char out_key[ASSET_KEY_MAX]) {
    if (!image_is_inside(image)) return false;
    const u32 index = (u32)(image - data->images);
    u32 same_before = 0;
    for (u32 i = 0; i < index; ++i) {
        const cgltf_image* other = &data->images[i];
        if (image_is_inside(other) && other->name && image->name && strcmp(other->name, image->name) == 0) ++same_before;
    }
    key_write(out_key, "tex:", image->name, index, same_before);
    return true;
}

void asset_gltf_material_key(const cgltf_data* data, const cgltf_material* material, char out_key[ASSET_KEY_MAX]) {
    const u32 index = (u32)(material - data->materials);
    u32 same_before = 0;
    SAME_BEFORE(data->materials, index, same_before)
    key_write(out_key, "mat:", material->name, index, same_before);
}

static b8 gltf_keys(const char* path, YTEXT* text, YTEXT_TABLE* out_keys) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;
    cgltf_options options = {0};
    cgltf_data* data = 0;
    if (cgltf_parse(&options, bytes, size, &data) != cgltf_result_success) {
        PRINT_ERROR("'%s' isn't a valid glTF file.", path);
        yfree(bytes);
        return false;
    }
    char key[ASSET_KEY_MAX];
    KEYS_ADD(data->scenes, data->scenes_count, "scene:")
    KEYS_ADD(data->meshes, data->meshes_count, "mesh:")
    KEYS_ADD(data->materials, data->materials_count, "mat:")
    KEYS_ADD(data->skins, data->skins_count, "skel:")
    KEYS_ADD(data->animations, data->animations_count, "anim:")
    for (u32 i = 0; i < data->images_count; ++i) {
        if (asset_gltf_image_key(data, &data->images[i], key)) ytext_set_b8(text, out_keys, key, true);
    }
    cgltf_free(data);
    yfree(bytes);
    return true;
}
//END glTF

//START obj
// The word after the command at the start of a line: "Body" for "g Body".
static b8 line_word(const char* line, const char* command, char out_word[256]) {
    while (*line == ' ' || *line == '\t') ++line;
    const u64 length = strlen(command);
    if (strncmp(line, command, length) != 0 || (line[length] != ' ' && line[length] != '\t')) return false;
    return sscanf(line + length, "%255s", out_word) == 1;
}

static void obj_key_add(YTEXT* text, YTEXT_TABLE* keys, const char* prefix, const char* name) {
    char key[ASSET_KEY_MAX];
    u32 same_before = 0;
    do {
        key_write(key, prefix, name, 0, same_before++);
    } while (ytext_get(keys, key));
    ytext_set_b8(text, keys, key, true);
}

static b8 obj_keys(const char* path, YTEXT* text, YTEXT_TABLE* out_keys) {
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_READ, false, &file)) return false;
    ytext_set_b8(text, out_keys, "scene:#0", true);
    char line_buffer[512];
    char* line = line_buffer;
    char word[256], library[256] = "";
    u64 length = 0;
    // The mesh loader makes a mesh of each group ("g"). Files without groups may still have named objects ("o").
    YTEXT* scratch = ytext_create();
    YTEXT_TABLE* objects = ytext_root(scratch);
    b8 has_groups = false;
    while (filesystem_read_line(&file, sizeof(line_buffer) - 1, &line, &length)) {
        if (line_word(line, "g", word)) {
            obj_key_add(text, out_keys, "mesh:", word);
            has_groups = true;
        } else if (line_word(line, "o", word)) {
            obj_key_add(scratch, objects, "mesh:", word);
        } else if (line_word(line, "mtllib", word)) {
            memcpy(library, word, sizeof(library));
        }
    }
    for (u32 i = 0; !has_groups && i < objects->count; ++i) ytext_set_b8(text, out_keys, objects->entries[i].key, true);
    ytext_destroy(scratch);
    filesystem_close(&file);
    if (!library[0]) return true;

    // The library is beside the model.
    char library_path[VFS_PATH_MAX];
    const char* slash = strrchr(path, '/');
    const i32 folder_length = slash ? (i32)(slash - path) + 1 : 0;
    if (snprintf(library_path, sizeof(library_path), "%.*s%s", folder_length, path, library) >= (i32)sizeof(library_path)) return false;
    if (!filesystem_exists(library_path)) {
        PRINT_WARNING("'%s' needs '%s', which is missing.", path, library_path);
        return true;
    }
    if (!filesystem_open(library_path, FILE_MODE_READ, false, &file)) return false;
    while (filesystem_read_line(&file, sizeof(line_buffer) - 1, &line, &length)) {
        if (line_word(line, "newmtl", word)) obj_key_add(text, out_keys, "mat:", word);
    }
    filesystem_close(&file);
    return true;
}
//END obj

b8 asset_model_keys(const char* path, YTEXT* text, YTEXT_TABLE* out_keys) {
    const ASSET_FILE_TYPE* type = asset_file_type(path);
    if (!type || type->type != ASSET_TYPE_MODEL) return false;
    return strcmp(type->importer, "obj") == 0 ? obj_keys(path, text, out_keys) : gltf_keys(path, text, out_keys);
}

b8 asset_model_output_path(const char* model_path, const char* key, char* out_path) {
    const char* name = strrchr(model_path, '/');
    name = name ? name + 1 : model_path;
    const char* dot = strrchr(name, '.');
    const i32 name_length = dot ? (i32)(dot - name) : (i32)strlen(name);

    const E_ASSET_TYPE type = asset_key_type(key);
    const char* folder = type == ASSET_TYPE_TEXTURE ? "res://textures/" : type == ASSET_TYPE_MATERIAL ? "res://materials/" : 0;
    if (!folder) {
        const i32 length = snprintf(out_path, VFS_PATH_MAX, "%.*s.y_mesh", (i32)(name - model_path) + name_length, model_path);
        return length > 0 && length < VFS_PATH_MAX;
    }

    const b8 is_texture = type == ASSET_TYPE_TEXTURE;
    const char* part = strchr(key, ':') + 1;
    const char* extension = is_texture ? "" : ".y_material";
    const i32 length = part[0] == '#' ? snprintf(out_path, VFS_PATH_MAX, "%s%.*s_%s_%s%s", folder, name_length, name, is_texture ? "texture" : "material", part + 1, extension)
                                      : snprintf(out_path, VFS_PATH_MAX, "%s%s%s", folder, part, extension);
    if (length < 0 || length >= VFS_PATH_MAX) return false;
    // Names can be anything, also paths.
    for (char* c = out_path + strlen(folder); *c; ++c) {
        if ((u8)*c < 32 || strchr("/\\:*?\"<>|", *c)) *c = '_';
    }
    return true;
}
