#include "engine_mock.h"

#include <assets/asset_registry.h>
#include <math.h>
#include <resources/loaders/loader_utils.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systems/resource_system.h>

// ---- What scene_tree.c, camera.c and the tests need of ymath.c, the rest of which needs the platform ----

f32 yabs(f32 x) { return fabsf(x); }
f32 ysqrt(f32 x) { return sqrtf(x); }
f32 ysin(f32 x) { return sinf(x); }
f32 ycos(f32 x) { return cosf(x); }
f32 ytan(f32 x) { return tanf(x); }
f32 yacos(f32 x) { return acosf(x); }

// ---- Assets ----

struct ASSET_REGISTRY* resource_system_registry(void) {
    static u32 any;
    return (struct ASSET_REGISTRY*)&any;
}

b8 asset_registry_get(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_INFO* out_info) {
    (void)registry;
    *out_info = (ASSET_INFO){.id = id, .file_id = id, .key = "", .cooked_path = ""};
    if (asset_id_equal(id, MOCK_MODEL)) {
        out_info->type = ASSET_TYPE_MODEL;
        out_info->path = "res://models/fox.glb";
    } else if (asset_id_equal(id, MOCK_MODEL_PART)) {
        out_info->type = ASSET_TYPE_MESH;
        out_info->path = "res://models/fox.glb";
        out_info->file_id = MOCK_MODEL;
    } else if (asset_id_equal(id, MOCK_MATERIAL)) {
        out_info->type = ASSET_TYPE_MATERIAL;
        out_info->path = "res://materials/fur.y_material";
    } else {
        return false;
    }
    return true;
}

b8 resource_name_from_path(const char* type_path, const char* path, char* out_name, u64 size) {
    (void)type_path;
    const char* name = strrchr(path, '/') + 1;
    snprintf(out_name, (size_t)size, "%.*s", (int)(strrchr(name, '.') - name), name);
    return true;
}

// ---- RENDER_SCENE ----

MOCK_RENDER_SCENE* mock_render_scene_create(b8 has_gpu) {
    MOCK_RENDER_SCENE* scene = calloc(1, sizeof(*scene));
    scene->has_gpu = has_gpu;
    scene->instances = calloc(MOCK_MAX_INSTANCES, sizeof(MOCK_INSTANCE));
    return scene;
}

void mock_render_scene_destroy(MOCK_RENDER_SCENE* scene) {
    free(scene->instances);
    free(scene);
}

static MOCK_INSTANCE* instance_get(const MOCK_RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    if (!handle.generation || handle.index >= MOCK_MAX_INSTANCES) return 0;
    MOCK_INSTANCE* instance = &scene->instances[handle.index];
    return instance->is_there && instance->generation == handle.generation ? instance : 0;
}

const MOCK_INSTANCE* mock_instance(const MOCK_RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    return instance_get(scene, handle);
}

static MOCK_INSTANCE* instance_change(MOCK_RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    ++scene->calls;
    MOCK_INSTANCE* instance = instance_get(scene, handle);
    if (!instance) ++scene->errors;
    return instance;
}

b8 render_scene_has_gpu(const struct RENDER_SCENE* scene) {
    return scene && scene->has_gpu;
}

void render_scene_world_loaded_set(struct RENDER_SCENE* scene) {
    scene->is_loaded = true;
}

RENDER_INSTANCE_HANDLE render_scene_instance_add(struct RENDER_SCENE* scene, const char* name, const char* resource_name, const char* parent_name, Transform transform) {
    ++scene->calls;
    if (parent_name || transform.parent || transform.is_dirty) ++scene->errors;
    if (scene->refuses) return RENDER_INSTANCE_HANDLE_INVALID;
    while (scene->instances[scene->next_instance % MOCK_MAX_INSTANCES].is_there) ++scene->next_instance;
    const u32 index = scene->next_instance++ % MOCK_MAX_INSTANCES;
    MOCK_INSTANCE* instance = &scene->instances[index];
    *instance = (MOCK_INSTANCE){.generation = instance->generation + 1, .is_there = true, .matrix = transform.local};
    snprintf(instance->resource, sizeof(instance->resource), "%s", resource_name);
    snprintf(instance->name, sizeof(instance->name), "%s", name);
    ++scene->instance_count;
    return (RENDER_INSTANCE_HANDLE){index, instance->generation};
}

b8 render_scene_instance_remove(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    MOCK_INSTANCE* instance = instance_change(scene, handle);
    if (!instance) return false;
    instance->is_there = false;
    --scene->instance_count;
    return true;
}

b8 render_scene_instance_matrix_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* matrix) {
    MOCK_INSTANCE* instance = instance_change(scene, handle);
    if (!instance) return false;
    instance->matrix = *matrix;
    return true;
}

b8 render_scene_instance_visible_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, b8 visible) {
    MOCK_INSTANCE* instance = instance_change(scene, handle);
    if (!instance) return false;
    instance->is_hidden = !visible;
    return true;
}

b8 render_scene_instance_material_override_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* material_name) {
    MOCK_INSTANCE* instance = instance_change(scene, handle);
    if (!instance) return false;
    snprintf(instance->material, sizeof(instance->material), "%s", material_name);
    return true;
}

static MOCK_LIGHT* light_change(MOCK_RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    ++scene->calls;
    MOCK_LIGHT* light = handle.generation && handle.index < MOCK_MAX_LIGHTS ? &scene->lights[handle.index] : 0;
    if (light && light->is_there && light->generation == handle.generation) return light;
    ++scene->errors;
    return 0;
}

RENDER_LIGHT_HANDLE render_scene_point_light_add(struct RENDER_SCENE* scene, const char* name, RENDER_POINT_LIGHT_DESC desc) {
    (void)name;
    ++scene->calls;
    for (u32 i = 0; i < MOCK_MAX_LIGHTS && !scene->refuses; ++i) {
        MOCK_LIGHT* light = &scene->lights[i];
        if (light->is_there) continue;
        *light = (MOCK_LIGHT){.generation = light->generation + 1, .is_there = true, .desc = desc};
        ++scene->light_count;
        return (RENDER_LIGHT_HANDLE){i, light->generation};
    }
    return RENDER_LIGHT_HANDLE_INVALID;
}

b8 render_scene_point_light_update(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC desc) {
    MOCK_LIGHT* light = light_change(scene, handle);
    if (!light) return false;
    light->desc = desc;
    return true;
}

b8 render_scene_point_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    MOCK_LIGHT* light = light_change(scene, handle);
    if (!light) return false;
    light->is_there = false;
    --scene->light_count;
    return true;
}

RENDER_LIGHT_HANDLE render_scene_directional_light_set(struct RENDER_SCENE* scene, const char* name, Vector4 color, Vector4 direction) {
    (void)name;
    ++scene->calls;
    if (scene->has_sun) ++scene->errors;
    scene->has_sun = true;
    scene->sun_color = color;
    scene->sun_direction = direction;
    return (RENDER_LIGHT_HANDLE){0, ++scene->sun_generation};
}

b8 render_scene_directional_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    ++scene->calls;
    if (!scene->has_sun || scene->sun_generation != handle.generation) {
        ++scene->errors;
        return false;
    }
    scene->has_sun = false;
    return true;
}

b8 render_scene_directional_light_direction_set(struct RENDER_SCENE* scene, Vector4 direction) {
    ++scene->calls;
    scene->sun_direction = direction;
    return scene->has_sun;
}

b8 render_scene_directional_light_color_set(struct RENDER_SCENE* scene, Vector4 color) {
    ++scene->calls;
    scene->sun_color = color;
    return scene->has_sun;
}
