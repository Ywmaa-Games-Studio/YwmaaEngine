#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "engine_mock.h"
#include "math/ysim_math.h"

#include <assets/asset_registry.h>
#include <math.h>
#include <platform/platform.h>
#ifndef YMEMORY_NO_THREADS
#include <core/ythread.h>
#include <pthread.h>
#else
#include <core/ymutex.h>
#endif
#include <resources/loaders/loader_utils.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systems/resource_system.h>
#include <time.h>
#include <unistd.h>

// ---- What scene_tree.c, camera.c and the tests need of ymath.c, the rest of which needs the platform ----

// Math helpers (yabs, ysqrt, ysin, ycos, ytan, yacos, yrandom*) come from engine/src/math/ymath.c.

// ---- Assets ----

struct ASSET_REGISTRY* resource_system_registry(void) {
    static u32 any;
    return (struct ASSET_REGISTRY*)&any;
}

char mock_scene_path[64];

b8 asset_registry_get(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_INFO* out_info) {
    (void)registry;
    *out_info = (ASSET_INFO){.id = id, .key = "", .cooked_path = ""};
    if (asset_id_equal(id, MOCK_MODEL)) {
        out_info->type = ASSET_TYPE_MODEL;
        out_info->path = "res://models/fox.glb";
    } else if (asset_id_equal(id, MOCK_MODEL_PART)) {
        out_info->type = ASSET_TYPE_MESH;
        out_info->path = "res://models/fox.glb";
        out_info->file_id = MOCK_MODEL;
    } else if (asset_id_equal(id, MOCK_MATERIAL) || asset_id_equal(id, MOCK_MATERIAL_2)) {
        out_info->type = ASSET_TYPE_MATERIAL;
        out_info->path = asset_id_equal(id, MOCK_MATERIAL) ? "res://materials/fur.y_material" : "res://materials/gray.y_material";
    } else if (asset_id_equal(id, MOCK_SKY) || asset_id_equal(id, MOCK_SKY_2)) {
        out_info->type = ASSET_TYPE_SKY;
        out_info->path = asset_id_equal(id, MOCK_SKY) ? "res://skies/clouds.y_sky" : "res://skies/night.y_sky";
    } else if (asset_id_equal(id, MOCK_SCENE)) {
        out_info->type = ASSET_TYPE_SCENE;
        out_info->path = mock_scene_path;
    } else {
        return false;
    }
    return true;
}

b8 asset_registry_find(ASSET_REGISTRY* registry, const char* path, const char* key, ASSET_INFO* out_info) {
    return strcmp(path, "res://models/fox.glb") == 0 && !key[0] && asset_registry_get(registry, MOCK_MODEL, out_info);
}

b8 resource_name_from_asset(const char* type_path, YTEXT_ASSET asset, char* out_name, u64 size) {
    (void)type_path;
    const char* name = strrchr(asset.path, '/') + 1;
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

b8 render_scene_instance_materials_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const RENDER_MATERIAL_SLOT* slots, u32 count) {
    MOCK_INSTANCE* instance = instance_change(scene, handle);
    if (!instance) return false;
    instance->slots[0] = 0;
    for (u32 i = 0; i < count; ++i) {
        const size_t length = strlen(instance->slots);
        snprintf(instance->slots + length, sizeof(instance->slots) - length, "%s=%s;", yname_string(slots[i].slot), slots[i].material_name);
    }
    return true;
}

RENDER_SKYBOX_HANDLE render_scene_skybox_set(struct RENDER_SCENE* scene, const char* name, const char* sky_name) {
    (void)name;
    ++scene->calls;
    scene->sky[0] = 0;
    ++scene->sky_generation;
    if (scene->refuses) return RENDER_SKYBOX_HANDLE_INVALID;
    snprintf(scene->sky, sizeof(scene->sky), "%s", sky_name);
    scene->sky_brightness = 1.0f;
    return (RENDER_SKYBOX_HANDLE){0, scene->sky_generation};
}

b8 render_scene_skybox_brightness_set(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle, f32 brightness) {
    if (!scene->sky[0] || handle.generation != scene->sky_generation) return false;
    scene->calls += brightness != scene->sky_brightness;
    scene->sky_brightness = brightness;
    return true;
}

b8 render_scene_skybox_remove(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle) {
    ++scene->calls;
    if (!scene->sky[0] || handle.generation != scene->sky_generation) return false;
    scene->sky[0] = 0;
    ++scene->sky_generation;
    return true;
}

u32 render_scene_picture_effects_set(struct RENDER_SCENE* scene, const char* const* material_names, u32 count) {
    ++scene->calls;
    scene->effects[0] = 0;
    for (u32 i = 0; i < count; ++i) {
        const size_t length = strlen(scene->effects);
        snprintf(scene->effects + length, sizeof(scene->effects) - length, "%s;", material_names[i]);
    }
    return ++scene->effects_generation;
}

void render_scene_picture_effects_remove(struct RENDER_SCENE* scene, u32 effects) {
    if (effects == scene->effects_generation) render_scene_picture_effects_set(scene, 0, 0);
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

// ---- Minimal thread/time shims so standalone scene tests & benchmark can drive job_system v2 ----

f64 platform_get_absolute_time(void) {
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec + (f64)ts.tv_nsec * 1e-9;
}

void platform_sleep(u64 ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000ULL);
    ts.tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    nanosleep(&ts, 0);
}

i32 platform_get_processor_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (i32)n : 1;
}

#ifndef YMEMORY_NO_THREADS
b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr || !out_thread) return false;
    pthread_t tid;
    if (pthread_create(&tid, 0, (void* (*)(void*))start_function_ptr, params) != 0) return false;
    out_thread->thread_id = (u64)tid;
    if (!auto_detach) {
        pthread_t* h = malloc(sizeof(pthread_t));
        if (!h) {
            pthread_detach(tid);
            out_thread->internal_data = 0;
            return false;
        }
        *h = tid;
        out_thread->internal_data = h;
    } else {
        pthread_detach(tid);
        out_thread->internal_data = 0;
    }
    return true;
}

void ythread_destroy(YTHREAD* thread) {
    ythread_join(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) return false;
    pthread_t tid = *(pthread_t*)thread->internal_data;
    int rc = pthread_join(tid, 0);
    free(thread->internal_data);
    thread->internal_data = 0;
    thread->thread_id = 0;
    return rc == 0;
}

void ythread_detach(YTHREAD* thread) {
    if (thread && thread->internal_data) {
        pthread_detach(*(pthread_t*)thread->internal_data);
        free(thread->internal_data);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    ythread_detach(thread);
}

b8 ythread_is_active(YTHREAD* thread) {
    return thread && thread->internal_data != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    (void)thread;
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}
#else
b8 ymutex_create(YMUTEX* out_mutex) {
    if (out_mutex) out_mutex->internal_data = 0;
    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    (void)mutex;
}

b8 ymutex_lock(YMUTEX* mutex) {
    (void)mutex;
    return true;
}

b8 ymutex_unlock(YMUTEX* mutex) {
    (void)mutex;
    return true;
}
#endif
