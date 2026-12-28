#include "model_system.h"

#include "assets/asset_cooked.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "math/ymath.h"
#include "renderer/render_commands.h"
#include "resources/loaders/loader_utils.h"
#include "resources/loaders/mesh_loader.h"
#include "resources/text_model.h"
#include "systems/animation_system.h"
#include "systems/asset_system.h"
#include "systems/material_system.h"

#include <string.h>

typedef struct MODEL_LOADED {
    GEOMETRY_CONFIG* geometries;  // darray
    SKELETON* skeleton;
} MODEL_LOADED;

static u32 kind = INVALID_ID;
static u64 last_number;

static b8 model_load(ASSET_LOAD* load) {
    MODEL_LOADED* loaded = load->data;
    if (strcmp(load->name, MODEL_BOX_NAME) == 0) {
        loaded->geometries = darray_create(GEOMETRY_CONFIG);
        const GEOMETRY_CONFIG box = geometry_system_generate_cube_config(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, MODEL_BOX_NAME, "cobblestone");
        darray_push(loaded->geometries, box);
        return true;
    }
    char path[VFS_PATH_MAX] = {0}, cooked_path[VFS_PATH_MAX];
    if (text_model_name_is(load->name)) {
        const b8 is_made = text_model_load(load->name, &loaded->geometries, path);
        if (path[0]) asset_load_source_add(load, path);
        return is_made;
    }
    const b8 is_found = mesh_loader_file_find(load->name, path, cooked_path);
    resource_sources_add(load, is_found ? path : load->name, is_found ? cooked_path : 0);
    if (!is_found) return false;

    COOKED_FILE cooked;
    if (asset_cooked_open(cooked_path, true, &cooked)) {
        memcpy(load->preview, cooked.header->box_min, sizeof(cooked.header->box_min));
        memcpy((f32*)load->preview + 3, cooked.header->box_max, sizeof(cooked.header->box_max));
        asset_cooked_close(&cooked);
        asset_load_preview_show(load);
    }
    return mesh_loader_file_load(cooked_path, &loaded->geometries, &loaded->skeleton);
}

static void model_discard(void* data) {
    MODEL_LOADED* loaded = data;
    const u32 count = loaded->geometries ? (u32)darray_length(loaded->geometries) : 0;
    for (u32 i = 0; i < count; ++i) geometry_system_config_dispose(&loaded->geometries[i]);
    if (loaded->geometries) darray_destroy(loaded->geometries);
    skeleton_destroy(loaded->skeleton);
}

static void* model_finish(ASSET_LOAD* load, void* old_value) {
    MODEL_LOADED* loaded = load->data;
    const MODEL* old = old_value;
    const b8 has_gpu = geometry_system_is_running();
    MODEL* model = yallocate_aligned(sizeof(MODEL), 8, MEMORY_TAG_RESOURCE);
    const u32 count = (u32)darray_length(loaded->geometries);
    *model = (MODEL){.number = ++last_number, .part_count = count, .skeleton = loaded->skeleton};
    loaded->skeleton = 0;
    model->parts = yallocate_aligned(sizeof(MODEL_PART) * (count + 1ULL), 8, MEMORY_TAG_RESOURCE);
    for (u32 i = 0; i < count; ++i) {
        MODEL_PART* part = &model->parts[i];
        *part = (MODEL_PART){.config = loaded->geometries[i]};
        loaded->geometries[i] = (GEOMETRY_CONFIG){0};
        for (u32 axis = 0; axis < 3; ++axis) {
            const f32 low = part->config.min_extents.elements[axis], high = part->config.max_extents.elements[axis];
            model->box.min.elements[axis] = i ? YMIN(model->box.min.elements[axis], low) : low;
            model->box.max.elements[axis] = i ? YMAX(model->box.max.elements[axis], high) : high;
        }
        part->material = material_acquire(part->config.material_name);
        part->material_slot = part->config.material_slot;
        part->attached_joint = part->config.attached_joint_plus1 > 0U ? (i32)(part->config.attached_joint_plus1 - 1U) : -1;
        if (part->config.skin_vertices && model->skeleton) continue;
        if (has_gpu) {
            part->geometry = geometry_system_create(&part->config);
            geometry_system_config_dispose_later(&part->config);
        } else {
            if (part->config.vertices) yfree(part->config.vertices);
            if (part->config.indices) yfree(part->config.indices);
            if (part->config.skin_vertices) yfree(part->config.skin_vertices);
            part->config.vertices = part->config.indices = 0;
            part->config.skin_vertices = 0;
        }
    }
    // Its own materials are written again together with it.
    for (u32 i = 0; old && i < old->part_count; ++i) asset_system_part_reload(old->parts[i].material.asset);
    return model;
}

static void model_memory_free(const void* data) {
    MODEL* model = *(MODEL* const*)data;
    for (u32 i = 0; i < model->part_count; ++i) geometry_system_config_dispose(&model->parts[i].config);
    yfree(model->parts);
    skeleton_destroy(model->skeleton);
    yfree(model);
}

static void model_destroy(void* value) {
    MODEL* model = value;
    for (u32 i = 0; i < model->part_count; ++i) {
        material_release(model->parts[i].material);
        geometry_system_destroy(model->parts[i].geometry);
    }
    // Vertices of instances may still have to go to the GPU.
    if (geometry_system_is_running()) {
        render_retire_add(model_memory_free, &model, sizeof(model));
    } else {
        model_memory_free(&model);
    }
}

void model_system_init(void) {
    static const char* const extensions[] = {".obj", ".glb", ".gltf", 0};
    kind = asset_system_kind_add(&(ASSET_KIND){
        .name = "model",
        .folder = "models",
        .extensions = extensions,
        .data_size = sizeof(MODEL_LOADED),
        .preview_size = sizeof(Extents3D),
        .uses_gpu = true,
        .load = model_load,
        .finish = model_finish,
        .discard = model_discard,
        .destroy = model_destroy});
}

MODEL_HANDLE model_acquire(const char* name) {
    return (MODEL_HANDLE){asset_system_acquire(kind, name)};
}

void model_release(MODEL_HANDLE handle) {
    asset_system_release(handle.asset);
}

const MODEL* model_get(MODEL_HANDLE handle) {
    return asset_system_value_get(handle.asset, kind);
}

b8 model_box_get(MODEL_HANDLE handle, Extents3D* out_box) {
    const MODEL* model = model_get(handle);
    const Extents3D* preview = model ? &model->box : asset_system_preview_get(handle.asset);
    if (preview) *out_box = *preview;
    return preview != 0;
}
