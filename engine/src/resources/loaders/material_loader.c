#include "material_loader.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "core/ystring.h"
#include "core/ytext.h"
#include "resources/resource_types.h"
#include "systems/resource_system.h"
#include "math/ymath.h"
#include "renderer/material_shader.h"
#include "loader_utils.h"
#include "resources/text_model.h"

#include "io/filesystem.h"
#include "io/vfs.h"

#include <stdio.h>
#include <string.h>

#define DEFAULT_SHADER_NAME "shader.builtin.material"
#define UI_SHADER_NAME "shader.builtin.ui"

static const char* const map_keys[MATERIAL_MAP_COUNT] = {"albedo_map", "metallic_roughness_map", "normal_map", "occlusion_map", "emissive_map"};
static const char* const alpha_names[] = {"opaque", "cutout", "blend"};

MATERIAL_CONFIG material_config_default(void) {
    return (MATERIAL_CONFIG){
        .albedo = Vector4_one(),
        .roughness = 1.0f,
        .roughness_range = {{{0.0f, 1.0f}}},
        .emissive_strength = 1.0f,
        .normal_scale = 1.0f,
        .occlusion = 1.0f,
        .alpha_cutoff = 0.5f,
        .outline = -1.0f};
}

// Without these, a texture alone would change nothing.
static void map_defaults_set(MATERIAL_CONFIG* config) {
    if (config->map_names[MATERIAL_MAP_METALLIC_ROUGHNESS][0]) config->metallic = 1.0f;
    if (config->map_names[MATERIAL_MAP_EMISSIVE][0]) config->emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};
}

b8 material_config_is_custom(const MATERIAL_CONFIG* config) {
    return config->shader_name && strcmp(config->shader_name, DEFAULT_SHADER_NAME) != 0 && strcmp(config->shader_name, UI_SHADER_NAME) != 0;
}

MATERIAL_CONFIG* material_config_copy(const MATERIAL_CONFIG* config) {
    MATERIAL_CONFIG* copy = yallocate_aligned(sizeof(MATERIAL_CONFIG), 8, MEMORY_TAG_MATERIAL_INSTANCE);
    *copy = *config;
    if (config->shader_name) copy->shader_name = string_duplicate(config->shader_name);
    copy->custom_values = 0;
    copy->custom_value_count = 0;
    for (u32 i = 0; i < config->custom_value_count; ++i) {
        const MATERIAL_CUSTOM_VALUE* value = &config->custom_values[i];
        material_config_custom_value_set(copy, value->name, value->numbers, value->number_count);
        ycopy_memory(copy->custom_values[i].texture_name, value->texture_name, sizeof(value->texture_name));
    }
    return copy;
}

void material_config_custom_value_set(MATERIAL_CONFIG* config, const char* name, const f64* numbers, u32 count) {
    MATERIAL_CUSTOM_VALUE* value = 0;
    for (u32 i = 0; i < config->custom_value_count && !value; ++i) {
        if (strcmp(config->custom_values[i].name, name) == 0) value = &config->custom_values[i];
    }
    if (!value) {
        MATERIAL_CUSTOM_VALUE* values = yallocate_aligned((config->custom_value_count + 1) * sizeof(MATERIAL_CUSTOM_VALUE), 8, MEMORY_TAG_MATERIAL_INSTANCE);
        if (config->custom_values) {
            ycopy_memory(values, config->custom_values, config->custom_value_count * sizeof(MATERIAL_CUSTOM_VALUE));
            yfree(config->custom_values);
        }
        config->custom_values = values;
        value = &values[config->custom_value_count++];
        *value = (MATERIAL_CUSTOM_VALUE){0};
        snprintf(value->name, sizeof(value->name), "%s", name);
    }
    if (value->number_count != count) {
        if (value->numbers) yfree(value->numbers);
        value->numbers = count > 0 ? yallocate_aligned(count * sizeof(f64), 8, MEMORY_TAG_MATERIAL_INSTANCE) : 0;
        value->number_count = count;
    }
    if (count > 0) ycopy_memory(value->numbers, numbers, count * sizeof(f64));
}

void material_config_free(MATERIAL_CONFIG* config) {
    if (config->shader_name) string_free(config->shader_name);
    config->shader_name = 0;
    for (u32 i = 0; i < config->custom_value_count; ++i) {
        if (config->custom_values[i].numbers) yfree(config->custom_values[i].numbers);
    }
    if (config->custom_values) yfree(config->custom_values);
    config->custom_values = 0;
    config->custom_value_count = 0;
}

//START ytext files
static void shader_name_set(MATERIAL_CONFIG* config, const char* name) {
    if (config->shader_name) string_free(config->shader_name);
    config->shader_name = string_duplicate(name);
}

// "albedo_map = @ext(1)", or a text with the name or path of a texture.
static void map_value_read(YTEXT* text, const YTEXT_VALUE* value, const char* key, const char* path, char* out_name) {
    YTEXT_ASSET asset;
    if (value->type == YTEXT_TYPE_STRING && !vfs_path_is(value->string)) {
        snprintf(out_name, TEXTURE_NAME_MAX_LENGTH, "%s", value->string);
    } else if (value->type == YTEXT_TYPE_STRING) {
        resource_name_from_path("textures", value->string, out_name, TEXTURE_NAME_MAX_LENGTH);
    } else if (!ytext_value_asset(text, value, &asset) || !resource_name_from_asset("textures", asset, out_name, TEXTURE_NAME_MAX_LENGTH)) {
        PRINT_WARNING("'%s': the texture of '%s' is unknown.", path, key);
    }
}

static void map_read(YTEXT* text, const char* key, const char* path, char* out_name) {
    const YTEXT_VALUE* value = ytext_get(ytext_root(text), key);
    if (value) map_value_read(text, value, key, path, out_name);
}

// Its path as a text, or @ext(1).
static void shader_read(YTEXT* text, const char* path, MATERIAL_CONFIG* config) {
    const YTEXT_VALUE* value = ytext_get(ytext_root(text), "shader");
    YTEXT_ASSET asset;
    char shader_path[VFS_PATH_MAX];
    if (!value) {
        shader_name_set(config, DEFAULT_SHADER_NAME);
    } else if (value->type == YTEXT_TYPE_STRING) {
        shader_name_set(config, value->string);
    } else if (ytext_value_asset(text, value, &asset) && asset_registry_resolve(resource_system_registry(), asset, shader_path)) {
        shader_name_set(config, shader_path);
    } else {
        PRINT_WARNING("'%s': its shader is unknown.", path);
        shader_name_set(config, DEFAULT_SHADER_NAME);
    }
}

// The numbers of a list, also of lists in it, as for a matrix. Without an array they are only counted.
static b8 numbers_collect(const YTEXT_VALUE* value, f64* numbers, u32* count) {
    f64 number = 0.0;
    switch (value->type) {
        case YTEXT_TYPE_BOOL: number = value->boolean ? 1.0 : 0.0; break;
        case YTEXT_TYPE_INT: number = value->is_large ? (f64)(u64)value->integer : (f64)value->integer; break;
        case YTEXT_TYPE_FLOAT: number = value->real; break;
        case YTEXT_TYPE_ARRAY:
            for (u32 i = 0; i < value->count; ++i) {
                if (!numbers_collect(&value->items[i], numbers, count)) return false;
            }
            return true;
        default: return false;
    }
    if (numbers) numbers[*count] = number;
    (*count)++;
    return true;
}

// Everything that the engine doesn't know is for the material's own shader. That says whether it fits.
static void custom_values_read(YTEXT* text, const char* path, MATERIAL_CONFIG* config) {
    static const char* const engine_keys[] = {"id", "shader", "light", "alpha", "alpha_cutoff", "double_sided", "outline", "outline_color"};
    const YTEXT_TABLE* root = ytext_root(text);
    if (root->count == 0) return;
    config->custom_values = yallocate_aligned(root->count * sizeof(MATERIAL_CUSTOM_VALUE), 8, MEMORY_TAG_MATERIAL_INSTANCE);
    for (u32 i = 0; i < root->count; ++i) {
        const char* key = root->entries[i].key;
        const YTEXT_VALUE* value = &root->entries[i].value;
        b8 is_engine_key = false;
        for (u32 k = 0; k < sizeof(engine_keys) / sizeof(engine_keys[0]); ++k) is_engine_key = is_engine_key || strcmp(key, engine_keys[k]) == 0;
        if (is_engine_key) continue;

        MATERIAL_CUSTOM_VALUE custom = {0};
        if (strlen(key) >= sizeof(custom.name)) {
            PRINT_WARNING("'%s': the name '%s' is too long.", path, key);
            continue;
        }
        snprintf(custom.name, sizeof(custom.name), "%s", key);
        if (value->type == YTEXT_TYPE_STRING || value->type == YTEXT_TYPE_REFERENCE) {
            map_value_read(text, value, key, path, custom.texture_name);
        } else if (numbers_collect(value, 0, &custom.number_count) && custom.number_count > 0) {
            custom.numbers = yallocate_aligned(custom.number_count * sizeof(f64), 8, MEMORY_TAG_MATERIAL_INSTANCE);
            custom.number_count = 0;
            numbers_collect(value, custom.numbers, &custom.number_count);
        } else {
            PRINT_WARNING("'%s': '%s' has to be a number, a list of numbers or a texture.", path, key);
            continue;
        }
        config->custom_values[config->custom_value_count++] = custom;
    }
}

static void numbers_read(const YTEXT_TABLE* root, const char* key, const char* path, f32* numbers, u32 count) {
    f32 read[4];
    if (!ytext_get(root, key)) return;
    if (ytext_get_f32s(root, key, read, count)) {
        ycopy_memory(numbers, read, count * sizeof(f32));
    } else {
        PRINT_WARNING("'%s': %s has to be a list of %u numbers.", path, key, count);
    }
}

static b8 material_read(const char* bytes, u64 size, const char* path, MATERIAL_CONFIG* config) {
    YTEXT* text = ytext_parse(bytes, size, path, false);
    if (!text) return false;
    const YTEXT_TABLE* root = ytext_root(text);

    static const char* const known_keys[] = {"id", "shader", "light", "albedo", "metallic", "roughness", "roughness_range", "normal_scale", "occlusion",
                                             "emissive", "emissive_strength", "alpha", "alpha_cutoff", "double_sided", "outline", "outline_color"};
    shader_read(text, path, config);
    const b8 is_custom = material_config_is_custom(config);
    if (is_custom) custom_values_read(text, path, config);
    for (u32 i = 0; i < root->count && !is_custom; ++i) {
        b8 is_known = false;
        for (u32 k = 0; k < sizeof(known_keys) / sizeof(known_keys[0]); ++k) is_known = is_known || strcmp(root->entries[i].key, known_keys[k]) == 0;
        for (u32 k = 0; k < MATERIAL_MAP_COUNT; ++k) is_known = is_known || strcmp(root->entries[i].key, map_keys[k]) == 0;
        if (!is_known) PRINT_WARNING("'%s': materials have no '%s'.", path, root->entries[i].key);
    }

    if (!is_custom) {
        for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) map_read(text, map_keys[i], path, config->map_names[i]);
        map_defaults_set(config);

        numbers_read(root, "albedo", path, config->albedo.elements, 4);
        numbers_read(root, "roughness_range", path, config->roughness_range.elements, 2);
        numbers_read(root, "emissive", path, config->emissive.elements, 3);
        config->metallic = (f32)ytext_get_f64(root, "metallic", config->metallic);
        config->roughness = (f32)ytext_get_f64(root, "roughness", config->roughness);
        config->normal_scale = (f32)ytext_get_f64(root, "normal_scale", config->normal_scale);
        config->occlusion = (f32)ytext_get_f64(root, "occlusion", config->occlusion);
        config->emissive_strength = (f32)ytext_get_f64(root, "emissive_strength", config->emissive_strength);
    }
    config->alpha_cutoff = (f32)ytext_get_f64(root, "alpha_cutoff", config->alpha_cutoff);
    config->double_sided = ytext_get_b8(root, "double_sided", config->double_sided);
    if (ytext_get(root, "outline")) config->outline = YCLAMP((f32)ytext_get_f64(root, "outline", 0.0), 0.0f, 1e6f);
    // As the numbers of albedo, it may have an alpha, which means nothing.
    f32 outline_color[4];
    const YTEXT_VALUE* color = ytext_get(root, "outline_color");
    config->has_outline_color = color && (ytext_get_f32s(root, "outline_color", outline_color, 3) || ytext_get_f32s(root, "outline_color", outline_color, 4));
    if (config->has_outline_color) {
        ycopy_memory(config->outline_color.elements, outline_color, sizeof(config->outline_color));
    } else if (color) {
        PRINT_WARNING("'%s': outline_color has to be a list of 3 numbers.", path);
    }
    const char* look = ytext_get_string(root, "light", "");
    config->look = material_look_find(look);
    if (config->look == MATERIAL_LOOK_OF_SHADER && ytext_get(root, "light")) PRINT_WARNING("'%s': light can be pbr, toon, blinn_phong or unlit, not '%s'.", path, look);
    const char* alpha = ytext_get_string(root, "alpha", alpha_names[config->alpha]);
    b8 is_alpha_known = false;
    for (u32 i = 0; i < sizeof(alpha_names) / sizeof(alpha_names[0]); ++i) {
        if (strcmp(alpha, alpha_names[i]) != 0) continue;
        config->alpha = (E_MATERIAL_ALPHA)i;
        is_alpha_known = true;
    }
    if (!is_alpha_known) PRINT_WARNING("'%s': alpha can be opaque, cutout or blend, not '%s'.", path, alpha);
    if (config->alpha == MATERIAL_ALPHA_BLEND && config->outline > 0.0f) PRINT_WARNING("'%s': materials that are see-through (blend) have no outline.", path);
    ytext_destroy(text);
    return true;
}

static void numbers_write(YTEXT* text, const char* key, const f32* numbers, const f32* defaults, u32 count) {
    b8 is_default = true;
    for (u32 i = 0; i < count; ++i) is_default = is_default && numbers[i] == defaults[i];
    if (is_default) return;
    if (count == 1) {
        ytext_set_f32(text, ytext_root(text), key, numbers[0]);
    } else {
        ytext_set_f32s(text, ytext_root(text), key, numbers, count);
    }
}

b8 material_config_save(const MATERIAL_CONFIG* config, const char* path) {
    MATERIAL_CONFIG defaults = material_config_default();
    ycopy_memory(defaults.map_names, config->map_names, sizeof(defaults.map_names));
    map_defaults_set(&defaults);

    YTEXT* text = ytext_create();
    YTEXT_TABLE* root = ytext_root(text);
    numbers_write(text, "albedo", config->albedo.elements, defaults.albedo.elements, 4);
    numbers_write(text, "metallic", &config->metallic, &defaults.metallic, 1);
    numbers_write(text, "roughness", &config->roughness, &defaults.roughness, 1);
    numbers_write(text, "roughness_range", config->roughness_range.elements, defaults.roughness_range.elements, 2);
    numbers_write(text, "normal_scale", &config->normal_scale, &defaults.normal_scale, 1);
    numbers_write(text, "occlusion", &config->occlusion, &defaults.occlusion, 1);
    numbers_write(text, "emissive", config->emissive.elements, defaults.emissive.elements, 3);
    numbers_write(text, "emissive_strength", &config->emissive_strength, &defaults.emissive_strength, 1);
    numbers_write(text, "alpha_cutoff", &config->alpha_cutoff, &defaults.alpha_cutoff, 1);
    if (config->look != MATERIAL_LOOK_OF_SHADER) ytext_set_string(text, root, "light", material_look_name(config->look));
    if (config->alpha != defaults.alpha) ytext_set_string(text, root, "alpha", alpha_names[config->alpha]);
    if (config->double_sided) ytext_set_b8(text, root, "double_sided", true);
    if (config->outline >= 0.0f) ytext_set_f32(text, root, "outline", config->outline);
    if (config->has_outline_color) ytext_set_f32s(text, root, "outline_color", config->outline_color.elements, 3);
    for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) {
        if (config->map_names[i][0]) ytext_set_string(text, root, map_keys[i], config->map_names[i]);
    }
    for (u32 i = 0; i < config->custom_value_count; ++i) {
        const MATERIAL_CUSTOM_VALUE* value = &config->custom_values[i];
        if (value->number_count == 0) {
            ytext_set_string(text, root, value->name, value->texture_name);
        } else if (value->number_count == 1) {
            ytext_set_f64(text, root, value->name, value->numbers[0]);
        } else {
            YTEXT_VALUE* items = ytext_set_array(text, root, value->name, value->number_count);
            for (u32 n = 0; n < value->number_count; ++n) items[n] = (YTEXT_VALUE){.type = YTEXT_TYPE_FLOAT, .real = value->numbers[n]};
        }
    }
    if (config->shader_name && strcmp(config->shader_name, DEFAULT_SHADER_NAME) != 0) ytext_set_string(text, root, "shader", config->shader_name);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    return result;
}
//END ytext files

//START Texts in place of files
typedef struct FILE_TEXT {
    char* path;
    char* text;
    struct FILE_TEXT* next;
} FILE_TEXT;

// Materials are read on worker threads.
static FILE_TEXT* file_texts;
static YMUTEX file_texts_mutex;

void material_file_text_set(const char* path, const char* text) {
    if (!file_texts_mutex.internal_data && (!text || !ymutex_create(&file_texts_mutex))) return;
    ymutex_lock(&file_texts_mutex);
    FILE_TEXT** link = &file_texts;
    while (*link && strcmp((*link)->path, path) != 0) link = &(*link)->next;
    FILE_TEXT* found = *link;
    if (found) string_free(found->text);
    if (found && text) {
        found->text = string_duplicate(text);
    } else if (found) {
        *link = found->next;
        string_free(found->path);
        yfree(found);
    } else if (text) {
        *link = yallocate_aligned(sizeof(FILE_TEXT), 8, MEMORY_TAG_RESOURCE);
        **link = (FILE_TEXT){.path = string_duplicate(path), .text = string_duplicate(text)};
    }
    ymutex_unlock(&file_texts_mutex);
}

// To be freed with yfree(). 0 if the file counts.
static char* file_text_get(const char* path, u64* out_size) {
    if (!file_texts_mutex.internal_data) return 0;
    ymutex_lock(&file_texts_mutex);
    const FILE_TEXT* found = file_texts;
    while (found && strcmp(found->path, path) != 0) found = found->next;
    char* text = found ? string_duplicate(found->text) : 0;
    if (text) *out_size = strlen(text);
    ymutex_unlock(&file_texts_mutex);
    return text;
}
//END Texts in place of files

static b8 material_loader_load(RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    if (text_model_material_name_is(name)) {
        MATERIAL_CONFIG* config = yallocate_aligned(sizeof(MATERIAL_CONFIG), 8, MEMORY_TAG_MATERIAL_INSTANCE);
        *config = material_config_default();
        snprintf(config->name, sizeof(config->name), "%s", name);
        text_model_material_make(name, config);
        *out_resource = (RESOURCE){.loader_id = out_resource->loader_id, .name = name, .full_path = string_duplicate(name), .data = config, .data_size = sizeof(MATERIAL_CONFIG)};
        return true;
    }

    char path[VFS_PATH_MAX];
    if (!resource_path_find(self, name, ".y_material", path)) return false;
    u64 size = 0;
    char* bytes = file_text_get(path, &size);
    if (!bytes) bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;

    // TODO: Should be using an allocator here.
    MATERIAL_CONFIG* config = yallocate_aligned(sizeof(MATERIAL_CONFIG), 8, MEMORY_TAG_MATERIAL_INSTANCE);
    *config = material_config_default();
    snprintf(config->name, sizeof(config->name), "%s", name);
    shader_name_set(config, DEFAULT_SHADER_NAME);

    const b8 result = material_read(bytes, size, path, config);
    yfree(bytes);
    if (!result) {
        material_config_free(config);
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
    if (resource && resource->data) material_config_free(resource->data);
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
