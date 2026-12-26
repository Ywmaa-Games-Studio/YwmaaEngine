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
        .alpha_cutoff = 0.5f};
}

// Without these, a texture alone would change nothing.
static void map_defaults_set(MATERIAL_CONFIG* config) {
    if (config->map_names[MATERIAL_MAP_METALLIC_ROUGHNESS][0]) config->metallic = 1.0f;
    if (config->map_names[MATERIAL_MAP_EMISSIVE][0]) config->emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};
}

//START ytext files
static void shader_name_set(MATERIAL_CONFIG* config, const char* name) {
    if (config->shader_name) string_free(config->shader_name);
    config->shader_name = string_duplicate(name);
}

// "albedo_map = @ext(1)", or a text with the name or path of a texture.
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

    static const char* const known_keys[] = {"id", "shader", "albedo", "metallic", "roughness", "roughness_range", "normal_scale", "occlusion",
                                             "emissive", "emissive_strength", "alpha", "alpha_cutoff", "double_sided"};
    for (u32 i = 0; i < root->count; ++i) {
        b8 is_known = false;
        for (u32 k = 0; k < sizeof(known_keys) / sizeof(known_keys[0]); ++k) is_known = is_known || strcmp(root->entries[i].key, known_keys[k]) == 0;
        for (u32 k = 0; k < MATERIAL_MAP_COUNT; ++k) is_known = is_known || strcmp(root->entries[i].key, map_keys[k]) == 0;
        if (!is_known) PRINT_WARNING("'%s': materials have no '%s'.", path, root->entries[i].key);
    }

    shader_name_set(config, ytext_get_string(root, "shader", DEFAULT_SHADER_NAME));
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
    config->alpha_cutoff = (f32)ytext_get_f64(root, "alpha_cutoff", config->alpha_cutoff);
    config->double_sided = ytext_get_b8(root, "double_sided", config->double_sided);
    const char* alpha = ytext_get_string(root, "alpha", alpha_names[config->alpha]);
    b8 is_alpha_known = false;
    for (u32 i = 0; i < sizeof(alpha_names) / sizeof(alpha_names[0]); ++i) {
        if (strcmp(alpha, alpha_names[i]) != 0) continue;
        config->alpha = (E_MATERIAL_ALPHA)i;
        is_alpha_known = true;
    }
    if (!is_alpha_known) PRINT_WARNING("'%s': alpha can be opaque, cutout or blend, not '%s'.", path, alpha);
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
    if (config->alpha != defaults.alpha) ytext_set_string(text, root, "alpha", alpha_names[config->alpha]);
    if (config->double_sided) ytext_set_b8(text, root, "double_sided", true);
    for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) {
        if (config->map_names[i][0]) ytext_set_string(text, root, map_keys[i], config->map_names[i]);
    }
    if (config->shader_name && strcmp(config->shader_name, DEFAULT_SHADER_NAME) != 0) ytext_set_string(text, root, "shader", config->shader_name);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    return result;
}
//END ytext files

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
    *config = material_config_default();
    config->auto_release = true;
    snprintf(config->name, sizeof(config->name), "%s", name);
    shader_name_set(config, DEFAULT_SHADER_NAME);

    const b8 result = material_read(bytes, size, path, config);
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
