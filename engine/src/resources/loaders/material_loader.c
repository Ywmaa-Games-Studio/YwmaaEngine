#include "material_loader.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "core/ytext.h"
#include "resources/resource_types.h"
#include "systems/resource_system.h"
#include "math/ymath.h"
#include "loader_utils.h"

#include "io/filesystem.h"
#include "io/vfs.h"

#include <stdio.h>
#include <string.h>

#define DEFAULT_SHADER_NAME "shader.builtin.material"
#define DEFAULT_SHININESS 32.0f

//START ytext files
static void shader_name_set(MATERIAL_CONFIG* config, const char* name) {
    if (config->shader_name) string_free(config->shader_name);
    config->shader_name = string_duplicate(name);
}

// "diffuse_map = @ext(1)", or a text with the name or path of a texture.
static void map_read(YTEXT* text, const char* key, const char* path, char* out_name) {
    const YTEXT_VALUE* value = ytext_get(ytext_root(text), key);
    if (!value) return;
    YTEXT_ASSET asset;
    char texture_path[VFS_PATH_MAX];
    if (value->type == YTEXT_TYPE_STRING && !vfs_path_is(value->string)) {
        snprintf(out_name, TEXTURE_NAME_MAX_LENGTH, "%s", value->string);
    } else if (value->type == YTEXT_TYPE_STRING) {
        resource_name_from_path("textures", value->string, out_name, TEXTURE_NAME_MAX_LENGTH);
    } else if (ytext_value_asset(text, value, &asset) && asset_registry_resolve(resource_system_registry(), asset, texture_path)) {
        resource_name_from_path("textures", texture_path, out_name, TEXTURE_NAME_MAX_LENGTH);
    } else {
        PRINT_WARNING("'%s': the texture of '%s' is unknown.", path, key);
    }
}

static b8 material_read(const char* bytes, u64 size, const char* path, MATERIAL_CONFIG* config) {
    YTEXT* text = ytext_parse(bytes, size, path, false);
    if (!text) return false;
    const YTEXT_TABLE* root = ytext_root(text);

    static const char* const known_keys[] = {"id", "diffuse_color", "diffuse_map", "normal_map", "shader", "shininess", "specular_map"};
    for (u32 i = 0; i < root->count; ++i) {
        b8 is_known = false;
        for (u32 k = 0; k < sizeof(known_keys) / sizeof(known_keys[0]); ++k) is_known = is_known || strcmp(root->entries[i].key, known_keys[k]) == 0;
        if (!is_known) PRINT_WARNING("'%s': materials have no '%s'.", path, root->entries[i].key);
    }

    if (ytext_get(root, "diffuse_color") && !ytext_get_f32s(root, "diffuse_color", config->diffuse_color.elements, 4)) {
        PRINT_WARNING("'%s': diffuse_color has to be a list of four numbers.", path);
    }
    config->shiness = (f32)ytext_get_f64(root, "shininess", config->shiness);
    shader_name_set(config, ytext_get_string(root, "shader", DEFAULT_SHADER_NAME));
    map_read(text, "diffuse_map", path, config->diffuse_map_name);
    map_read(text, "specular_map", path, config->specular_map_name);
    map_read(text, "normal_map", path, config->normal_map_name);
    ytext_destroy(text);
    return true;
}

b8 material_config_save(const MATERIAL_CONFIG* config, const char* path) {
    YTEXT* text = ytext_create();
    YTEXT_TABLE* root = ytext_root(text);
    const Vector4 color = config->diffuse_color;
    if (color.r != 1.0f || color.g != 1.0f || color.b != 1.0f || color.a != 1.0f) ytext_set_f32s(text, root, "diffuse_color", color.elements, 4);
    if (config->shiness != DEFAULT_SHININESS) ytext_set_f32(text, root, "shininess", config->shiness);
    if (config->diffuse_map_name[0]) ytext_set_string(text, root, "diffuse_map", config->diffuse_map_name);
    if (config->specular_map_name[0]) ytext_set_string(text, root, "specular_map", config->specular_map_name);
    if (config->normal_map_name[0]) ytext_set_string(text, root, "normal_map", config->normal_map_name);
    if (config->shader_name && strcmp(config->shader_name, DEFAULT_SHADER_NAME) != 0) ytext_set_string(text, root, "shader", config->shader_name);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    return result;
}
//END ytext files


// The lines "name=value" from before ytext, which older imported materials still have. They are only read.
static void material_read_old(FILE_HANDLE* f, const char* path, MATERIAL_CONFIG* config) {
    char line_buf[512] = "";
    char* p = &line_buf[0];
    u64 line_length = 0;
    u32 line_number = 1;
    while (filesystem_read_line(f, 511, &p, &line_length)) {
        // Trim the string.
        char* trimmed = string_trim(line_buf);

        // Get the trimmed length.
        line_length = string_length(trimmed);

        // Skip blank lines and comments.
        if (line_length < 1 || trimmed[0] == '#') {
            line_number++;
            continue;
        }

        // Split into var/value
        i32 equal_index = string_index_of(trimmed, '=');
        if (equal_index == -1) {
            PRINT_WARNING("Potential formatting issue found in file '%s': '=' token not found. Skipping line %ui.", path, line_number);
            line_number++;
            continue;
        }

        // Assume a max of 64 characters for the variable name.
        char raw_var_name[64];
        yzero_memory(raw_var_name, sizeof(char) * 64);
        string_mid(raw_var_name, trimmed, 0, equal_index);
        char* trimmed_var_name = string_trim(raw_var_name);

        // Assume a max of 511-65 (446) for the max length of the value to account for the variable name and the '='.
        char raw_value[446];
        yzero_memory(raw_value, sizeof(char) * 446);
        string_mid(raw_value, trimmed, equal_index + 1, -1);  // Read the rest of the line
        char* trimmed_value = string_trim(raw_value);

        // Process the variable.
        if (strings_equali(trimmed_var_name, "version")) {
            // TODO: version
        } else if (strings_equali(trimmed_var_name, "name")) {
            string_ncopy(config->name, trimmed_value, MATERIAL_NAME_MAX_LENGTH);
        } else if (strings_equali(trimmed_var_name, "diffuse_map_name")) {
            string_ncopy(config->diffuse_map_name, trimmed_value, TEXTURE_NAME_MAX_LENGTH);
        } else if (strings_equali(trimmed_var_name, "specular_map_name")) {
            string_ncopy(config->specular_map_name, trimmed_value, TEXTURE_NAME_MAX_LENGTH);
        } else if (strings_equali(trimmed_var_name, "normal_map_name")) {
            string_ncopy(config->normal_map_name, trimmed_value, TEXTURE_NAME_MAX_LENGTH);
        } else if (strings_equali(trimmed_var_name, "diffuse_color")) {
            // Parse the color
            if (!string_to_vector4(trimmed_value, &config->diffuse_color)) {
                PRINT_WARNING("Error parsing diffuse_color in file '%s'. Using default of white instead.", path);
                // NOTE: already assigned above, no need to have it here.
            }
        } else if (strings_equali(trimmed_var_name, "shader")) {
            shader_name_set(config, trimmed_value);
        } else if (strings_equali(trimmed_var_name, "shiness")) {
            if(!string_to_f32(trimmed_value, &config->shiness)) {
                PRINT_WARNING("Error parsing shiness in file '%s'. Using default of 32.0 instead.", path);
                config->shiness = 32.0f;
            }
        }

        // TODO: more fields.

        // Clear the line buffer.
        yzero_memory(line_buf, sizeof(char) * 512);
        line_number++;
    }
}

static b8 material_loader_load(RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    char path[VFS_PATH_MAX];
    if (!resource_path_find(self, name, ".y_material", path)) return false;
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;

    // TODO: Should be using an allocator here.
    MATERIAL_CONFIG* config = yallocate_aligned(sizeof(MATERIAL_CONFIG), 8, MEMORY_TAG_MATERIAL_INSTANCE);
    yzero_memory(config, sizeof(MATERIAL_CONFIG));
    config->auto_release = true;
    config->diffuse_color = Vector4_one();  // white.
    config->shiness = DEFAULT_SHININESS;
    snprintf(config->name, sizeof(config->name), "%s", name);
    shader_name_set(config, DEFAULT_SHADER_NAME);

    b8 result = true;
    FILE_HANDLE f;
    if (ytext_is(bytes, size)) {
        result = material_read(bytes, size, path, config);
    } else if ((result = filesystem_open(path, FILE_MODE_READ, false, &f))) {
        material_read_old(&f, path, config);
        filesystem_close(&f);
    }
    yfree(bytes);
    if (!result) {
        string_free(config->shader_name);
        yfree(config);
        return false;
    }

    // TODO: Should be using an allocator here.
    out_resource->full_path = string_duplicate(path);
    out_resource->data = config;
    out_resource->data_size = sizeof(MATERIAL_CONFIG);
    out_resource->name = name;

    return true;
}

static void material_loader_unload(RESOURCE_LOADER* self, RESOURCE* resource) {
    if (resource && resource->data) string_free(((MATERIAL_CONFIG*)resource->data)->shader_name);
    if (!resource_unload(self, resource, MEMORY_TAG_MATERIAL_INSTANCE)) {
        PRINT_WARNING("material_loader_unload called with nullptr for self or resource.");
        return;
    }
}

RESOURCE_LOADER material_resource_loader_create(void) {
    RESOURCE_LOADER loader;
    loader.type = RESOURCE_TYPE_MATERIAL;
    loader.custom_type = 0;
    loader.load = material_loader_load;
    loader.unload = material_loader_unload;
    loader.type_path = "materials";

    return loader;
}
