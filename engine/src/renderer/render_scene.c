#include "render_scene.h"

#include <string.h>

#include "renderer/camera_texture.h"
#include "renderer/views/render_view_pick.h"

#include "core/frame_data.h"
#include "core/identifier.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/transform.h"
#include "math/ymath.h"
#include "memory/linear_allocator.h"
#include "renderer/camera.h"
#include "renderer/render_objects.h"
#include "renderer/renderer_frontend.h"
#include "renderer/renderer_types.inl"
#include "renderer/skinning.h"
#include "resources/resource_types.h"
#include "resources/skybox.h"
#include "resources/text_model.h"

#include <stdint.h>
#include "ui/ui_host.h"
#include "systems/animation_system.h"
#include "systems/asset_system.h"
#include "systems/geometry_system.h"
#include "systems/light_system.h"
#include "systems/material_system.h"
#include "systems/model_system.h"
#include "systems/render_view_system.h"

#define RENDER_SCENE_MAX_INSTANCES 4096
#define RENDER_SCENE_MAX_POINT_LIGHTS MAX_POINT_LIGHTS
#define RENDER_SCENE_MAX_UI_QUADS 64
#define RENDER_SCENE_NAME_MAX_LENGTH 256
#define RENDER_SCENE_MAX_ACTIVE_GPU_SCENES 16

static struct RENDER_SCENE* active_gpu_scenes[RENDER_SCENE_MAX_ACTIVE_GPU_SCENES];

static void register_active_gpu_scene(struct RENDER_SCENE* scene) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (!active_gpu_scenes[i]) {
            active_gpu_scenes[i] = scene;
            return;
        }
    }
    PRINT_WARNING("render_scene: active GPU scene registry full (%u).", RENDER_SCENE_MAX_ACTIVE_GPU_SCENES);
}

static void unregister_active_gpu_scene(struct RENDER_SCENE* scene) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i] == scene) {
            active_gpu_scenes[i] = 0;
            return;
        }
    }
}

typedef enum E_ANIMATION_REQUEST {
    ANIMATION_REQUEST_NONE,
    ANIMATION_REQUEST_PLAY,
    ANIMATION_REQUEST_STOP,
} E_ANIMATION_REQUEST;

/** @brief How an instance is animated. Survives a renderer rebuild, except for the arrays. */
typedef struct RENDER_SCENE_ANIMATION {
    ANIMATION_PLAYER player;
    // What was asked for while the mesh was still loading.
    E_ANIMATION_REQUEST request;
    char request_name[SKELETON_NAME_MAX_LENGTH];  // empty: the first one
    b8 request_loop;
    f32 request_time;
    // Of the current clip. The model can come back with its clips in another order.
    char clip_name[SKELETON_NAME_MAX_LENGTH];
    // One element per joint. Only there while the mesh is loaded and has a skeleton.
    Matrice4* skin_matrices;
    Matrice4* joint_matrices;  // Mesh-space joint transforms for rigid parts hanging on a joint.
    b8 is_posed;  // skin_matrices are from outside, and the player stands still.
    b8 pose_changed;
    u64 batch;  // of skinning, that the last pose went into
} RENDER_SCENE_ANIMATION;

typedef struct INSTANCE_MATERIAL {
    yname slot;
    MATERIAL_HANDLE material;
} INSTANCE_MATERIAL;

typedef struct RENDER_SCENE_INSTANCE_SLOT {
    u32 generation;
    b8 active;
    b8 visible;
    b8 is_box;  // Its model is still loading, and a box of the same size stands there.
    u32 unique_id;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    char resource_name[TEXT_MODEL_NAME_MAX];
    char parent_name[RENDER_SCENE_NAME_MAX_LENGTH];
    char material_override[MATERIAL_NAME_MAX_LENGTH];
    Transform transform;
    MODEL_HANDLE model;
    MATERIAL_HANDLE override_material;
    // Go before that one. 0 if there are none.
    INSTANCE_MATERIAL* materials;
    u32 material_count;
    // MODEL.number of what the rest is for, or 0.
    u64 shown_model;
    // One per part of the model, 0 for those that no skeleton moves. The array is 0 if there are none.
    GEOMETRY** posed;
    u32 posed_count;
    // This instance's range in the scene's object list.
    u32 first_object;
    u32 object_count;
    b8 moved;
    RENDER_SCENE_ANIMATION animation;
} RENDER_SCENE_INSTANCE_SLOT;

typedef struct RENDER_SCENE_SKYBOX_SLOT {
    u32 generation;
    b8 active;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    SKY_HANDLE sky;
    f32 brightness;
} RENDER_SCENE_SKYBOX_SLOT;

typedef struct RENDER_SCENE_DIR_LIGHT_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_registered;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    DIRECTIONAL_LIGHT_DATA data;
    DIRECTIONAL_LIGHT gpu_light;
} RENDER_SCENE_DIR_LIGHT_SLOT;

typedef struct RENDER_SCENE_POINT_LIGHT_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_registered;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    RENDER_POINT_LIGHT_DESC desc;
    POINT_LIGHT gpu_light;
} RENDER_SCENE_POINT_LIGHT_SLOT;

typedef struct RENDER_SCENE_UI_QUAD_SLOT {
    u32 generation;
    b8 active;
    u32 unique_id;
    char name[GEOMETRY_NAME_MAX_LENGTH];
    char material_name[MATERIAL_NAME_MAX_LENGTH];
    f32 width;
    f32 height;
    Transform transform;
    MATERIAL_HANDLE material;
    GEOMETRY* geometry;
} RENDER_SCENE_UI_QUAD_SLOT;

typedef struct RENDER_SCENE {
    b8 attach_gpu;
    b8 world_loaded;
    b8 deferred_world_unload;
    RENDER_SCENE_SKYBOX_SLOT skybox;
    MATERIAL_HANDLE picture_effects[PICTURE_EFFECTS_MAX];
    u32 picture_effect_count;
    u32 picture_effects_generation;
    u32 wrong_picture_effects;  // by bit: those whose material isn't for that. Told once
    RENDER_SCENE_DIR_LIGHT_SLOT dir_light;
    RENDER_SCENE_INSTANCE_SLOT* instances;
    RENDER_SCENE_POINT_LIGHT_SLOT* point_lights;
    RENDER_SCENE_UI_QUAD_SLOT* ui_quads;

    //START World objects, kept between frames and only touched when something changes
    RENDER_OBJECT_LIST objects;
    SCENE_ANALYSIS analysis;
    b8 objects_dirty;       // objects were added, removed or hidden
    u64 resources_revision; // renderer_resources_revision_get() when the list was filled
    u64 assets_revision;    // asset_system_revision_get() then
    u64 moves_revision;     // material_system_moves_revision_get() then
    u32* moved_instances;   // slot indices
    u32 moved_count;
    u32* parented_instances;  // slot indices. Their parent can move without telling us, so these are checked every frame
    u32 parented_count;
    u32* skinned_instances;  // slot indices of what is visible and has a skeleton
    u32 skinned_count;
    ANIMATION_BATCH_ITEM* animation_batch;
    u32* animation_batch_slots;
    u32 animation_batch_capacity;
    f32 animation_delta;     // seconds to move the animations by with the next frame
    u64 picture_revision;    // counts what the list's revision doesn't
    //END World objects
} RENDER_SCENE;

static u32 bump_generation(u32 gen) {
    gen++;
    if (gen == 0) {
        gen = 1;
    }
    return gen;
}

static RENDER_SCENE_INSTANCE_SLOT* instance_slot_get(RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    if (!scene || !render_instance_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_INSTANCES) {
        return 0;
    }
    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static const RENDER_SCENE_INSTANCE_SLOT* instance_slot_get_const(const RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    if (!scene || !render_instance_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_INSTANCES) {
        return 0;
    }
    const RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static RENDER_SCENE_POINT_LIGHT_SLOT* point_light_slot_get(RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    if (!scene || !render_light_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_POINT_LIGHTS) {
        return 0;
    }
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static const RENDER_SCENE_POINT_LIGHT_SLOT* point_light_slot_get_const(const RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    if (!scene || !render_light_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_POINT_LIGHTS) {
        return 0;
    }
    const RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static RENDER_SCENE_UI_QUAD_SLOT* ui_quad_slot_get(RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle) {
    if (!scene || !render_ui_quad_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_UI_QUADS) {
        return 0;
    }
    RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static b8 are_loading_boxes_shown = true;

void render_scene_loading_boxes_set(b8 are_shown) {
    are_loading_boxes_shown = are_shown;
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i]) active_gpu_scenes[i]->objects_dirty = true;
    }
}

// Index of an animation, or -1 if the skeleton has none with that name. Without a name, the first one.
static i32 skeleton_clip_find(const SKELETON* skeleton, const char* name) {
    if (!name || !name[0]) {
        return skeleton->clip_count > 0 ? 0 : -1;
    }
    for (u32 i = 0; i < skeleton->clip_count; ++i) {
        if (strings_equal(skeleton->clips[i].name, name)) {
            return (i32)i;
        }
    }
    return -1;
}

// What the instance made of its model for itself.
static void instance_parts_free(RENDER_SCENE_INSTANCE_SLOT* slot) {
    for (u32 i = 0; i < slot->posed_count; ++i) geometry_system_destroy(slot->posed[i]);
    if (slot->posed) yfree(slot->posed);
    if (slot->animation.skin_matrices) yfree(slot->animation.skin_matrices);
    if (slot->animation.joint_matrices) yfree(slot->animation.joint_matrices);
    slot->posed = 0;
    slot->posed_count = 0;
    slot->animation.skin_matrices = 0;
    slot->animation.joint_matrices = 0;
    slot->shown_model = 0;
}

static void pose_rest_set(const SKELETON* skeleton, Matrice4* out_joint_matrices, Matrice4* out_skin_matrices) {
    JOINT_POSE* pose = yallocate_aligned(sizeof(JOINT_POSE) * skeleton->joint_count, 16, MEMORY_TAG_SCENE);
    animation_pose_rest(skeleton, pose);
    animation_pose_matrices(skeleton, pose, out_joint_matrices, out_skin_matrices);
    yfree(pose);
}

// The model of an instance, or 0 while it is loading. It may be another one than the last time.
static const MODEL* instance_model_get(RENDER_SCENE_INSTANCE_SLOT* slot) {
    const MODEL* model = model_get(slot->model);
    if (!model || model->number == slot->shown_model) return model;
    instance_parts_free(slot);
    slot->shown_model = model->number;
    const SKELETON* skeleton = model->skeleton;
    if (!skeleton) return model;

    slot->posed_count = model->part_count;
    slot->posed = yallocate_aligned(sizeof(GEOMETRY*) * model->part_count, 8, MEMORY_TAG_SCENE);
    for (u32 i = 0; i < model->part_count; ++i) slot->posed[i] = model->parts[i].config.skin_vertices ? geometry_system_create(&model->parts[i].config) : 0;
    slot->animation.skin_matrices = yallocate_aligned(sizeof(Matrice4) * skeleton->joint_count, 16, MEMORY_TAG_SCENE);
    slot->animation.joint_matrices = yallocate_aligned(sizeof(Matrice4) * skeleton->joint_count, 16, MEMORY_TAG_SCENE);
    pose_rest_set(skeleton, slot->animation.joint_matrices, slot->animation.skin_matrices);  // until there is a new pose for it
    slot->animation.pose_changed = true;
    // It goes on with the same animation, if that is still there.
    ANIMATION_PLAYER* player = &slot->animation.player;
    const ANIMATION_LAYER current = player->current;
    const f32 speed = player->speed;
    animation_player_init(player);
    player->speed = speed;
    const i32 clip = current.clip >= 0 && slot->animation.clip_name[0] ? skeleton_clip_find(skeleton, slot->animation.clip_name) : -1;
    if (clip >= 0) player->current = (ANIMATION_LAYER){.clip = clip, .time = current.time, .loop = current.loop};
    return model;
}

static void instance_override_set(RENDER_SCENE_INSTANCE_SLOT* slot, b8 has_gpu) {
    const MATERIAL_HANDLE old = slot->override_material;
    slot->override_material = has_gpu && slot->material_override[0] ? material_acquire(slot->material_override) : (MATERIAL_HANDLE){0};
    material_release(old);
}

static void instance_materials_free(INSTANCE_MATERIAL* materials, u32 count) {
    for (u32 i = 0; i < count; ++i) material_release(materials[i].material);
    if (materials) yfree(materials);
}

static MATERIAL* part_material_get(const RENDER_SCENE_INSTANCE_SLOT* slot, const MODEL_PART* part) {
    MATERIAL_HANDLE other = slot->override_material;
    for (u32 i = 0; i < slot->material_count; ++i) {
        if (slot->materials[i].slot == part->material_slot) other = slot->materials[i].material;
    }
    if (asset_handle_is_set(other.asset)) {
        // Until it is loaded, the part keeps its own.
        MATERIAL* material = material_get(other);
        if (material || asset_system_state_get(other.asset) == ASSET_STATE_FAILED) return material;
    }
    return material_get(part->material);
}

static void instance_free(RENDER_SCENE_INSTANCE_SLOT* slot) {
    instance_parts_free(slot);
    model_release(slot->model);
    material_release(slot->override_material);
    instance_materials_free(slot->materials, slot->material_count);
    slot->materials = 0;
    slot->material_count = 0;
    slot->model = (MODEL_HANDLE){0};
    slot->override_material = (MATERIAL_HANDLE){0};
    slot->active = false;
    slot->visible = false;
    slot->name[0] = 0;
    slot->resource_name[0] = 0;
    slot->parent_name[0] = 0;
    slot->material_override[0] = 0;
    slot->generation = bump_generation(slot->generation);
}

static Skybox* scene_sky_get(const RENDER_SCENE* scene) {
    return scene->world_loaded && scene->skybox.active ? sky_get(scene->skybox.sky) : 0;
}

static void dir_light_gpu_release(RENDER_SCENE_DIR_LIGHT_SLOT* slot) {
    if (!slot->gpu_registered) {
        return;
    }
    light_system_directional_remove(&slot->gpu_light);
    slot->gpu_registered = false;
}

static b8 dir_light_gpu_hydrate(RENDER_SCENE_DIR_LIGHT_SLOT* slot) {
    if (slot->gpu_registered || !slot->active) {
        return true;
    }
    slot->gpu_light.name = slot->name;
    slot->gpu_light.data = slot->data;
    if (!light_system_directional_add(&slot->gpu_light)) {
        PRINT_WARNING("render_scene: failed to register directional light '%s'.", slot->name);
        return false;
    }
    slot->gpu_registered = true;
    return true;
}

static void point_light_sync_gpu_data(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    slot->gpu_light.name = slot->name;
    slot->gpu_light.data.color = slot->desc.color;
    slot->gpu_light.data.position = slot->desc.position;
    slot->gpu_light.data.constant_f = slot->desc.constant_f;
    slot->gpu_light.data.linear = slot->desc.linear;
    slot->gpu_light.data.quadratic = slot->desc.quadratic;
    slot->gpu_light.data.range = slot->desc.range;
}

static void point_light_gpu_release(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    if (!slot->gpu_registered) {
        return;
    }
    light_system_point_remove(&slot->gpu_light);
    slot->gpu_registered = false;
}

static b8 point_light_gpu_hydrate(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    if (slot->gpu_registered || !slot->active) {
        return true;
    }
    point_light_sync_gpu_data(slot);
    if (!light_system_point_add(&slot->gpu_light)) {
        PRINT_WARNING("render_scene: failed to register point light '%s'.", slot->name);
        return false;
    }
    slot->gpu_registered = true;
    return true;
}

static void ui_quad_gpu_release(RENDER_SCENE_UI_QUAD_SLOT* slot) {
    geometry_system_destroy(slot->geometry);
    slot->geometry = 0;
}

static b8 ui_quad_gpu_hydrate(RENDER_SCENE_UI_QUAD_SLOT* slot) {
    if (slot->geometry || !slot->active) return true;
    const f32 w = slot->width, h = slot->height;
    const Vertex2D vertices[4] = {
        {.position = {{{0.0f, 0.0f}}}, .texcoord = {{{0.0f, 0.0f}}}},
        {.position = {{{w, h}}}, .texcoord = {{{1.0f, 1.0f}}}},
        {.position = {{{0.0f, h}}}, .texcoord = {{{0.0f, 1.0f}}}},
        {.position = {{{w, 0.0f}}}, .texcoord = {{{1.0f, 0.0f}}}}};
    const u32 indices[6] = {2, 1, 0, 3, 0, 1};
    GEOMETRY_CONFIG config = {.vertex_size = sizeof(Vertex2D), .vertex_count = 4, .index_size = sizeof(u32), .index_count = 6};
    config.vertices = yallocate(sizeof(vertices), MEMORY_TAG_ARRAY);
    config.indices = yallocate(sizeof(indices), MEMORY_TAG_ARRAY);
    ycopy_memory(config.vertices, vertices, sizeof(vertices));
    ycopy_memory(config.indices, indices, sizeof(indices));
    string_ncopy(config.name, slot->name, GEOMETRY_NAME_MAX_LENGTH - 1);
    slot->geometry = geometry_system_create(&config);
    geometry_system_config_dispose_later(&config);
    return slot->geometry != 0;
}

static void scene_link_instance_parents(RENDER_SCENE* scene) {
    scene->objects_dirty = true;
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        if (!slot->active || slot->parent_name[0] == 0) {
            continue;
        }
        RENDER_INSTANCE_HANDLE parent_h = render_scene_instance_find(scene, slot->parent_name);
        if (render_instance_handle_is_valid(parent_h)) {
            transform_parent_set(&slot->transform, &scene->instances[parent_h.index].transform);
        } else {
            PRINT_WARNING("render_scene: instance '%s' references missing parent '%s'.", slot->name, slot->parent_name);
        }
    }
}

//START Lifecycle
struct RENDER_SCENE* render_scene_create(b8 attach_gpu) {
    RENDER_SCENE* scene = yallocate_aligned(sizeof(RENDER_SCENE), 8, MEMORY_TAG_SCENE);
    yzero_memory(scene, sizeof(RENDER_SCENE));
    scene->attach_gpu = attach_gpu;
    scene->world_loaded = false;
    scene->deferred_world_unload = false;
    scene->skybox.generation = 1;
    scene->dir_light.generation = 1;

    scene->instances = yallocate_aligned(sizeof(RENDER_SCENE_INSTANCE_SLOT) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->instances, sizeof(RENDER_SCENE_INSTANCE_SLOT) * RENDER_SCENE_MAX_INSTANCES);
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        scene->instances[i].generation = 1;
    }

    scene->moved_instances = yallocate_aligned(sizeof(u32) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    scene->parented_instances = yallocate_aligned(sizeof(u32) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    scene->skinned_instances = yallocate_aligned(sizeof(u32) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    scene->objects_dirty = true;

    scene->point_lights = yallocate_aligned(sizeof(RENDER_SCENE_POINT_LIGHT_SLOT) * RENDER_SCENE_MAX_POINT_LIGHTS, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->point_lights, sizeof(RENDER_SCENE_POINT_LIGHT_SLOT) * RENDER_SCENE_MAX_POINT_LIGHTS);
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        scene->point_lights[i].generation = 1;
    }

    scene->ui_quads = yallocate_aligned(sizeof(RENDER_SCENE_UI_QUAD_SLOT) * RENDER_SCENE_MAX_UI_QUADS, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->ui_quads, sizeof(RENDER_SCENE_UI_QUAD_SLOT) * RENDER_SCENE_MAX_UI_QUADS);
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        scene->ui_quads[i].generation = 1;
    }

    if (attach_gpu) {
        register_active_gpu_scene(scene);
    }

    return scene;
}

void render_scene_destroy(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    if (scene->attach_gpu) {
        unregister_active_gpu_scene(scene);
    }
    render_scene_unload_world(scene);
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        ui_quad_gpu_release(&scene->ui_quads[i]);
        material_release(scene->ui_quads[i].material);
    }
    render_object_list_destroy(&scene->objects);
    yfree(scene->moved_instances);
    yfree(scene->parented_instances);
    yfree(scene->skinned_instances);
    if (scene->animation_batch) {
        yfree(scene->animation_batch);
        scene->animation_batch = 0;
    }
    if (scene->animation_batch_slots) {
        yfree(scene->animation_batch_slots);
        scene->animation_batch_slots = 0;
    }
    scene->animation_batch_capacity = 0;
    if (scene->instances) {
        yfree(scene->instances);
        scene->instances = 0;
    }
    if (scene->point_lights) {
        yfree(scene->point_lights);
        scene->point_lights = 0;
    }
    if (scene->ui_quads) {
        yfree(scene->ui_quads);
        scene->ui_quads = 0;
    }
    yfree(scene);
}

void render_scene_update(struct RENDER_SCENE* scene, f32 delta_seconds) {
    if (!scene) {
        return;
    }
    scene->animation_delta += delta_seconds;
    if (scene->deferred_world_unload) {
        scene->deferred_world_unload = false;
        render_scene_unload_world(scene);
    }
}

void render_scene_unload_world(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    render_scene_skybox_clear(scene);
    render_scene_picture_effects_remove(scene, scene->picture_effects_generation);

    if (scene->dir_light.active) {
        dir_light_gpu_release(&scene->dir_light);
        scene->dir_light.active = false;
        scene->dir_light.name[0] = 0;
        scene->dir_light.generation = bump_generation(scene->dir_light.generation);
    }

    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[i];
        if (slot->active) {
            point_light_gpu_release(slot);
            slot->active = false;
            slot->name[0] = 0;
            slot->generation = bump_generation(slot->generation);
        }
    }

    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        if (slot->active) instance_free(slot);
    }

    scene->world_loaded = false;
    scene->deferred_world_unload = false;
    scene->objects_dirty = true;
}

void render_scene_unload_world_deferred(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    scene->deferred_world_unload = true;
}

b8 render_scene_is_world_loaded(const struct RENDER_SCENE* scene) {
    return scene ? scene->world_loaded : false;
}

void render_scene_world_loaded_set(struct RENDER_SCENE* scene) {
    scene->world_loaded = true;
    scene->deferred_world_unload = false;
}

b8 render_scene_has_gpu(const struct RENDER_SCENE* scene) {
    return scene && scene->attach_gpu;
}
//END Lifecycle

//START World instances
RENDER_INSTANCE_HANDLE render_scene_instance_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* resource_name,
    const char* parent_name,
    Transform transform) {
    if (!scene || !name || !resource_name) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }

    u32 idx = RENDER_SCENE_MAX_INSTANCES;
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (!scene->instances[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_INSTANCES) {
        PRINT_ERROR("render_scene_instance_add: max instance capacity (%u) reached.", RENDER_SCENE_MAX_INSTANCES);
        return RENDER_INSTANCE_HANDLE_INVALID;
    }

    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[idx];
    scene->objects_dirty = true;
    slot->active = true;
    slot->visible = true;
    slot->unique_id = identifier_aquire_new_id(slot);
    string_ncopy(slot->name, name, RENDER_SCENE_NAME_MAX_LENGTH);
    string_ncopy(slot->resource_name, resource_name, TEXT_MODEL_NAME_MAX);
    if (parent_name && parent_name[0] != 0) {
        string_ncopy(slot->parent_name, parent_name, RENDER_SCENE_NAME_MAX_LENGTH);
    } else {
        slot->parent_name[0] = 0;
    }
    slot->material_override[0] = 0;
    slot->transform = transform;
    yzero_memory(&slot->animation, sizeof(slot->animation));
    animation_player_init(&slot->animation.player);

    if (scene->attach_gpu) slot->model = model_acquire(slot->resource_name);

    RENDER_INSTANCE_HANDLE handle = {idx, slot->generation};
    return handle;
}

b8 render_scene_instance_remove(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    scene->objects_dirty = true;
    instance_free(slot);
    return true;
}

b8 render_scene_instance_transform_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform transform) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (slot->transform.parent != transform.parent) {
        scene->objects_dirty = true;
    }
    slot->transform = transform;
    if (!slot->moved) {
        slot->moved = true;
        scene->moved_instances[scene->moved_count++] = handle.index;
    }
    return true;
}

b8 render_scene_instance_matrix_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* matrix) {
    return render_scene_instance_transform_set(scene, handle, transform_from_matrix(matrix));
}

b8 render_scene_instance_transform_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform* out_transform) {
    const RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get_const(scene, handle);
    if (!slot || !out_transform) {
        return false;
    }
    *out_transform = slot->transform;
    return true;
}

b8 render_scene_instance_visible_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, b8 visible) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (slot->visible != visible) {
        slot->visible = visible;
        scene->objects_dirty = true;
    }
    return true;
}

b8 render_scene_instance_material_override_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* material_name) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (material_name && material_name[0] != 0) {
        string_ncopy(slot->material_override, material_name, MATERIAL_NAME_MAX_LENGTH);
    } else {
        slot->material_override[0] = 0;
    }
    scene->objects_dirty = true;
    instance_override_set(slot, scene->attach_gpu);
    return true;
}

b8 render_scene_instance_materials_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const RENDER_MATERIAL_SLOT* slots, u32 count) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) return false;
    if (!count && !slot->material_count) return true;
    INSTANCE_MATERIAL* materials = count ? yallocate_aligned(sizeof(INSTANCE_MATERIAL) * count, 8, MEMORY_TAG_SCENE) : 0;
    for (u32 i = 0; i < count; ++i) {
        const b8 has_any = scene->attach_gpu && slots[i].material_name && slots[i].material_name[0];
        materials[i] = (INSTANCE_MATERIAL){slots[i].slot, has_any ? material_acquire(slots[i].material_name) : (MATERIAL_HANDLE){0}};
    }
    // Last, so that those in both stay loaded.
    instance_materials_free(slot->materials, slot->material_count);
    slot->materials = materials;
    slot->material_count = count;
    scene->objects_dirty = true;
    return true;
}

RENDER_INSTANCE_HANDLE render_scene_instance_find(const struct RENDER_SCENE* scene, const char* name) {
    if (!scene || !name) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (scene->instances[i].active && strings_nequal(scene->instances[i].name, name, RENDER_SCENE_NAME_MAX_LENGTH)) {
            RENDER_INSTANCE_HANDLE h = {i, scene->instances[i].generation};
            return h;
        }
    }
    return RENDER_INSTANCE_HANDLE_INVALID;
}

RENDER_INSTANCE_HANDLE render_scene_instance_first(const struct RENDER_SCENE* scene) {
    if (!scene) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (scene->instances[i].active) {
            RENDER_INSTANCE_HANDLE h = {i, scene->instances[i].generation};
            return h;
        }
    }
    return RENDER_INSTANCE_HANDLE_INVALID;
}
//END World instances

//START Skeletal animation
static void instance_clip_play(RENDER_SCENE_ANIMATION* animation, const SKELETON* skeleton, i32 clip, b8 loop, f32 fade_seconds) {
    animation->clip_name[0] = 0;
    if (clip >= 0) string_ncopy(animation->clip_name, skeleton->clips[clip].name, SKELETON_NAME_MAX_LENGTH - 1);
    animation_player_play(&animation->player, skeleton, clip, loop, fade_seconds);
}

b8 render_scene_instance_animation_play(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* animation_name, b8 loop, f32 fade_seconds) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    RENDER_SCENE_ANIMATION* animation = &slot->animation;
    const MODEL* model = instance_model_get(slot);
    if (model) {
        const SKELETON* skeleton = model->skeleton;
        i32 clip = skeleton ? skeleton_clip_find(skeleton, animation_name) : -1;
        if (clip < 0) {
            return false;
        }
        animation->request = ANIMATION_REQUEST_NONE;
        animation->pose_changed = true;
        instance_clip_play(animation, skeleton, clip, loop, fade_seconds);
        return true;
    }
    animation->request = ANIMATION_REQUEST_PLAY;
    animation->request_name[0] = 0;
    if (animation_name) {
        string_ncopy(animation->request_name, animation_name, SKELETON_NAME_MAX_LENGTH - 1);
        animation->request_name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
    }
    animation->request_loop = loop;
    animation->request_time = 0.0f;
    return true;
}

b8 render_scene_instance_animation_stop(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 fade_seconds) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    const MODEL* model = instance_model_get(slot);
    if (!model) {
        slot->animation.request = ANIMATION_REQUEST_STOP;
        return true;
    }
    if (!model->skeleton) {
        return false;
    }
    slot->animation.request = ANIMATION_REQUEST_NONE;
    slot->animation.pose_changed = true;
    instance_clip_play(&slot->animation, model->skeleton, -1, false, fade_seconds);
    return true;
}

b8 render_scene_instance_animation_speed_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 speed) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    slot->animation.player.speed = speed;
    return true;
}

b8 render_scene_instance_animation_time_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 seconds) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (slot->animation.request == ANIMATION_REQUEST_PLAY) {
        slot->animation.request_time = seconds;
    } else {
        slot->animation.player.current.time = seconds;
        slot->animation.pose_changed = true;
    }
    return true;
}

u32 render_scene_instance_animation_count_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    const RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get_const(scene, handle);
    const MODEL* model = slot ? model_get(slot->model) : 0;
    return model && model->skeleton ? model->skeleton->clip_count : 0;
}

const char* render_scene_instance_animation_name_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, u32 index) {
    return index < render_scene_instance_animation_count_get(scene, handle)
        ? model_get(instance_slot_get_const(scene, handle)->model)->skeleton->clips[index].name
        : 0;
}

b8 render_scene_instance_pose_matrices_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* joint_matrices, const Matrice4* skin_matrices, u32 joint_count) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) return false;
    RENDER_SCENE_ANIMATION* animation = &slot->animation;
    if (!skin_matrices && !joint_matrices) {
        if (!animation->is_posed) return true;
        animation->is_posed = false;
        animation->pose_changed = true;
        ++scene->picture_revision;
        return true;
    }
    const MODEL* model = instance_model_get(slot);
    if (!model || !model->skeleton || model->skeleton->joint_count != joint_count) return false;
    const u64 size = sizeof(Matrice4) * joint_count;
    const b8 same_skin = !skin_matrices || memcmp(animation->skin_matrices, skin_matrices, size) == 0;
    const b8 same_joints = !joint_matrices || memcmp(animation->joint_matrices, joint_matrices, size) == 0;
    if (animation->is_posed && same_skin && same_joints) return true;
    if (skin_matrices) memcpy(animation->skin_matrices, skin_matrices, size);
    if (joint_matrices) memcpy(animation->joint_matrices, joint_matrices, size);
    animation->is_posed = true;
    animation->pose_changed = true;
    ++scene->picture_revision;
    return true;
}

b8 render_scene_instance_skin_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* skin_matrices, u32 joint_count) {
    return render_scene_instance_pose_matrices_set(scene, handle, 0, skin_matrices, joint_count);
}

b8 render_scene_instance_pose_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const JOINT_POSE* pose, u32 joint_count) {
    if (!pose) return render_scene_instance_pose_matrices_set(scene, handle, 0, 0, 0);
    const SKELETON* skeleton = render_scene_instance_skeleton_get(scene, handle);
    if (!skeleton || skeleton->joint_count != joint_count) return false;
    Matrice4* matrices = yallocate_aligned(sizeof(Matrice4) * 2 * joint_count, 16, MEMORY_TAG_SCENE);
    if (!matrices) return false;
    animation_pose_matrices(skeleton, pose, matrices, matrices + joint_count);
    const b8 is_set = render_scene_instance_pose_matrices_set(scene, handle, matrices, matrices + joint_count, joint_count);
    yfree(matrices);
    return is_set;
}

const SKELETON* render_scene_instance_skeleton_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    const RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get_const(scene, handle);
    const MODEL* model = slot ? model_get(slot->model) : 0;
    return model ? model->skeleton : 0;
}

// Starts what was asked for while the mesh was loading.
static void instance_animation_request_apply(RENDER_SCENE_INSTANCE_SLOT* slot, const SKELETON* skeleton) {
    RENDER_SCENE_ANIMATION* animation = &slot->animation;
    E_ANIMATION_REQUEST request = animation->request;
    animation->request = ANIMATION_REQUEST_NONE;
    if (request == ANIMATION_REQUEST_NONE) {
        return;
    }
    i32 clip = -1;
    if (request == ANIMATION_REQUEST_PLAY) {
        clip = skeleton ? skeleton_clip_find(skeleton, animation->request_name) : -1;
        if (clip < 0) {
            PRINT_WARNING("render_scene: mesh '%s' has no animation '%s'.", slot->resource_name, animation->request_name);
            return;
        }
    }
    if (skeleton) {
        instance_clip_play(animation, skeleton, clip, animation->request_loop, 0.0f);
        animation->player.current.time = animation->request_time;
    }
}

// Called for every visible, loaded instance when the object list is filled.
static void instance_animation_prepare(RENDER_SCENE* scene, u32 index, const SKELETON* skeleton) {
    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[index];
    instance_animation_request_apply(slot, skeleton);
    if (!skeleton) {
        return;
    }
    slot->animation.pose_changed = true;
    scene->skinned_instances[scene->skinned_count++] = index;
}

static void scene_animation_batch_reserve(RENDER_SCENE* scene, u32 needed) {
    if (needed <= scene->animation_batch_capacity) {
        return;
    }
    u32 new_capacity = scene->animation_batch_capacity ? scene->animation_batch_capacity : 16U;
    while (new_capacity < needed) {
        new_capacity *= 2U;
    }
    ANIMATION_BATCH_ITEM* new_batch = yallocate_aligned(sizeof(ANIMATION_BATCH_ITEM) * new_capacity, 16, MEMORY_TAG_SCENE);
    u32* new_slots = yallocate_aligned(sizeof(u32) * new_capacity, 16, MEMORY_TAG_SCENE);
    if (!new_batch || !new_slots) {
        if (new_batch) {
            yfree(new_batch);
        }
        if (new_slots) {
            yfree(new_slots);
        }
        return;
    }
    if (scene->animation_batch) {
        yfree(scene->animation_batch);
    }
    if (scene->animation_batch_slots) {
        yfree(scene->animation_batch_slots);
    }
    scene->animation_batch = new_batch;
    scene->animation_batch_slots = new_slots;
    scene->animation_batch_capacity = new_capacity;
}

static Matrice4 instance_matrix_get(RENDER_SCENE_INSTANCE_SLOT* slot);

static Matrice4 part_world_matrix_get(const RENDER_SCENE_INSTANCE_SLOT* slot, const MODEL* model, const MODEL_PART* part, const Matrice4* instance_world) {
    if (part && part->attached_joint >= 0 && model && model->skeleton && slot->animation.joint_matrices && (u32)part->attached_joint < model->skeleton->joint_count) {
        return Matrice4_multiply(slot->animation.joint_matrices[part->attached_joint], *instance_world);
    }
    return *instance_world;
}

// Hands the pose of an instance to skinning and updates rigid joint-attached parts.
static void instance_pose_push(RENDER_SCENE* scene, RENDER_SCENE_INSTANCE_SLOT* slot, const SKELETON* skeleton) {
    RENDER_SCENE_ANIMATION* animation = &slot->animation;
    const MODEL* model = model_get(slot->model);
    const Matrice4 instance_world = instance_matrix_get(slot);
    u32 joint_first = skinning_joints_push(animation->skin_matrices, skeleton->joint_count);
    u32 obj = slot->first_object;
    for (u32 p = 0; model && p < model->part_count && obj < slot->first_object + slot->object_count; ++p) {
        const MODEL_PART* part = &model->parts[p];
        GEOMETRY* geom = slot->posed && slot->posed[p] ? slot->posed[p] : part->geometry;
        if (!geom) continue;
        if (geom->skin) {
            skinning_geometry_push(geom, joint_first, animation->skin_matrices);
            render_object_list_shape_changed(&scene->objects, obj);
        } else if (part->attached_joint >= 0) {
            const Matrice4 part_world = part_world_matrix_get(slot, model, part, &instance_world);
            render_object_list_model_set(&scene->objects, obj, &part_world);
        }
        ++obj;
    }
    animation->pose_changed = false;
    animation->batch = skinning_batch_get();
}

// Moves the animations on in parallel across job_system v2's Frame-Compute pool,
// then hands every pose that is new to skinning serially on the calling thread.
static void scene_animations_update(RENDER_SCENE* scene) {
    f32 delta = scene->animation_delta;
    scene->animation_delta = 0.0f;
    skinning_begin();
    if (scene->skinned_count == 0) {
        return;
    }

    // Pass 1 (Main thread): filter active/dirty skinned instances into the reusable batch buffer.
    u32 batch_count = 0;
    for (u32 i = 0; i < scene->skinned_count && batch_count < scene->animation_batch_capacity; ++i) {
        u32 slot_index = scene->skinned_instances[i];
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[slot_index];
        RENDER_SCENE_ANIMATION* animation = &slot->animation;
        const SKELETON* skeleton = model_get(slot->model)->skeleton;
        ANIMATION_PLAYER* player = &animation->player;

        if (animation->is_posed) {
            if (animation->pose_changed || !skinning_is_done(animation->batch)) instance_pose_push(scene, slot, skeleton);
            continue;
        }
        b8 might_move = delta != 0.0f &&
                        ((player->current.clip >= 0 && player->speed != 0.0f) || player->fade_time < player->fade_duration);
        b8 force_eval = animation->pose_changed || !skinning_is_done(animation->batch);
        if (!might_move && !force_eval) {
            continue;
        }

        scene->animation_batch_slots[batch_count] = slot_index;
        scene->animation_batch[batch_count] = (ANIMATION_BATCH_ITEM){
            .skeleton = skeleton,
            .player = player,
            .out_joint_matrices = animation->joint_matrices,
            .out_skin_matrices = animation->skin_matrices,
            .out_pose = 0,
            .force_evaluate = force_eval,
            .evaluated = false,
        };
        batch_count++;
    }

    if (batch_count == 0) {
        return;
    }

    // Parallel Pass (Frame-Compute pool): CPU sampling & pose-to-skin-matrix evaluation only.
    animation_batch_evaluate(scene->animation_batch, batch_count, delta, ANIMATION_BATCH_DEFAULT_GRAIN, ANIMATION_JOB_OWNER_TAG);

    // Pass 2 (Main thread, post-barrier, canonical instance order): GPU skinning uploads & object list updates.
    for (u32 i = 0; i < batch_count; ++i) {
        if (!scene->animation_batch[i].evaluated) {
            continue;
        }
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[scene->animation_batch_slots[i]];
        instance_pose_push(scene, slot, scene->animation_batch[i].skeleton);
    }
}
//END Skeletal animation

//START Skybox
RENDER_SKYBOX_HANDLE render_scene_skybox_set(struct RENDER_SCENE* scene, const char* name, const char* sky_name) {
    if (!scene || !sky_name) {
        return RENDER_SKYBOX_HANDLE_INVALID;
    }
    // The old one last, so that the same one isn't loaded again.
    const SKY_HANDLE old = scene->skybox.sky;
    scene->skybox.sky = scene->attach_gpu ? sky_acquire(sky_name) : (SKY_HANDLE){0};
    sky_release(old);
    scene->skybox.active = true;
    scene->skybox.brightness = 1.0f;
    scene->skybox.generation = bump_generation(scene->skybox.generation);
    string_ncopy(scene->skybox.name, name ? name : "skybox", RENDER_SCENE_NAME_MAX_LENGTH);

    RENDER_SKYBOX_HANDLE h = {0, scene->skybox.generation};
    return h;
}

void render_scene_skybox_clear(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    sky_release(scene->skybox.sky);
    scene->skybox.sky = (SKY_HANDLE){0};
    scene->skybox.active = false;
    scene->skybox.name[0] = 0;
    scene->skybox.generation = bump_generation(scene->skybox.generation);
}

b8 render_scene_skybox_brightness_set(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle, f32 brightness) {
    if (!scene || !scene->skybox.active || scene->skybox.generation != handle.generation) return false;
    if (scene->skybox.brightness != brightness) ++scene->picture_revision;
    scene->skybox.brightness = brightness;
    return true;
}

b8 render_scene_skybox_remove(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle) {
    if (!scene || !scene->skybox.active || scene->skybox.generation != handle.generation) {
        return false;
    }
    render_scene_skybox_clear(scene);
    return true;
}
//END Skybox

//START Effects over the whole picture
u32 render_scene_picture_effects_set(struct RENDER_SCENE* scene, const char* const* material_names, u32 count) {
    if (!scene) return 0;
    // The old ones last, so that the same one isn't loaded again.
    MATERIAL_HANDLE old[PICTURE_EFFECTS_MAX];
    const u32 old_count = scene->picture_effect_count;
    ycopy_memory(old, scene->picture_effects, sizeof(old));
    scene->picture_effect_count = scene->attach_gpu ? YMIN(count, PICTURE_EFFECTS_MAX) : 0;
    for (u32 i = 0; i < scene->picture_effect_count; ++i) scene->picture_effects[i] = material_acquire(material_names[i]);
    for (u32 i = 0; i < old_count; ++i) material_release(old[i]);
    scene->wrong_picture_effects = 0;
    ++scene->picture_revision;
    scene->picture_effects_generation = YMAX(scene->picture_effects_generation + 1, 1);
    return scene->picture_effects_generation;
}

void render_scene_picture_effects_remove(struct RENDER_SCENE* scene, u32 effects) {
    if (scene && effects == scene->picture_effects_generation && scene->picture_effect_count) render_scene_picture_effects_set(scene, 0, 0);
}

// Those that can be drawn by now.
static u32 picture_effects_get(RENDER_SCENE* scene, MATERIAL* out_effects[PICTURE_EFFECTS_MAX]) {
    u32 count = 0;
    for (u32 i = 0; i < scene->picture_effect_count; ++i) {
        MATERIAL* material = material_get(scene->picture_effects[i]);
        if (!material || !material->is_ready) continue;
        if (material->is_picture) {
            out_effects[count++] = material;
            scene->wrong_picture_effects &= ~(1u << i);
        } else if (!(scene->wrong_picture_effects & (1u << i))) {
            PRINT_WARNING("Material '%s' can't be used for the whole picture: its shader has no picture().", material->name);
            scene->wrong_picture_effects |= 1u << i;
        }
    }
    return count;
}
//END Effects over the whole picture

//START Lights
RENDER_LIGHT_HANDLE render_scene_directional_light_set(struct RENDER_SCENE* scene, const char* name, Vector4 color, Vector4 direction) {
    if (!scene) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    dir_light_gpu_release(&scene->dir_light);
    scene->dir_light.active = true;
    scene->dir_light.generation = bump_generation(scene->dir_light.generation);
    string_ncopy(scene->dir_light.name, name ? name : "dir_light", RENDER_SCENE_NAME_MAX_LENGTH);
    scene->dir_light.data.color = color;
    scene->dir_light.data.direction = direction;

    if (scene->attach_gpu) {
        dir_light_gpu_hydrate(&scene->dir_light);
    }

    RENDER_LIGHT_HANDLE h = {0, scene->dir_light.generation};
    return h;
}

b8 render_scene_directional_light_direction_set(struct RENDER_SCENE* scene, Vector4 direction) {
    if (!scene || !scene->dir_light.active) {
        return false;
    }
    scene->dir_light.data.direction = direction;
    scene->dir_light.gpu_light.data.direction = direction;
    return true;
}

b8 render_scene_directional_light_color_set(struct RENDER_SCENE* scene, Vector4 color) {
    if (!scene || !scene->dir_light.active) {
        return false;
    }
    scene->dir_light.data.color = color;
    scene->dir_light.gpu_light.data.color = color;
    return true;
}

b8 render_scene_directional_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    if (!scene || !scene->dir_light.active || scene->dir_light.generation != handle.generation) {
        return false;
    }
    dir_light_gpu_release(&scene->dir_light);
    scene->dir_light.active = false;
    scene->dir_light.name[0] = 0;
    scene->dir_light.generation = bump_generation(scene->dir_light.generation);
    return true;
}

RENDER_LIGHT_HANDLE render_scene_point_light_add(struct RENDER_SCENE* scene, const char* name, RENDER_POINT_LIGHT_DESC desc) {
    if (!scene || !name) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    u32 idx = RENDER_SCENE_MAX_POINT_LIGHTS;
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (!scene->point_lights[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_POINT_LIGHTS) {
        PRINT_ERROR("render_scene_point_light_add: max point light capacity (%u) reached.", RENDER_SCENE_MAX_POINT_LIGHTS);
        return RENDER_LIGHT_HANDLE_INVALID;
    }

    RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[idx];
    slot->active = true;
    slot->gpu_registered = false;
    string_ncopy(slot->name, name, RENDER_SCENE_NAME_MAX_LENGTH);
    slot->desc = desc;
    point_light_sync_gpu_data(slot);

    if (scene->attach_gpu) {
        point_light_gpu_hydrate(slot);
    }

    RENDER_LIGHT_HANDLE h = {idx, slot->generation};
    return h;
}

b8 render_scene_point_light_update(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC desc) {
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    slot->desc = desc;
    point_light_sync_gpu_data(slot);
    return true;
}

b8 render_scene_point_light_get(const struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC* out_desc) {
    const RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get_const(scene, handle);
    if (!slot || !out_desc) {
        return false;
    }
    *out_desc = slot->desc;
    return true;
}

b8 render_scene_point_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    point_light_gpu_release(slot);
    slot->active = false;
    slot->name[0] = 0;
    slot->generation = bump_generation(slot->generation);
    return true;
}

RENDER_LIGHT_HANDLE render_scene_point_light_find(const struct RENDER_SCENE* scene, const char* name) {
    if (!scene || !name) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (scene->point_lights[i].active && strings_nequal(scene->point_lights[i].name, name, RENDER_SCENE_NAME_MAX_LENGTH)) {
            RENDER_LIGHT_HANDLE h = {i, scene->point_lights[i].generation};
            return h;
        }
    }
    return RENDER_LIGHT_HANDLE_INVALID;
}
//END Lights

//START UI quads
RENDER_UI_QUAD_HANDLE render_scene_ui_quad_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* material_name,
    f32 width,
    f32 height,
    Transform transform) {
    if (!scene || !name || !material_name) {
        return RENDER_UI_QUAD_HANDLE_INVALID;
    }
    u32 idx = RENDER_SCENE_MAX_UI_QUADS;
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        if (!scene->ui_quads[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_UI_QUADS) {
        PRINT_ERROR("render_scene_ui_quad_add: max UI quad capacity (%u) reached.", RENDER_SCENE_MAX_UI_QUADS);
        return RENDER_UI_QUAD_HANDLE_INVALID;
    }

    RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[idx];
    slot->active = true;
    slot->unique_id = identifier_aquire_new_id(slot);
    string_ncopy(slot->name, name, GEOMETRY_NAME_MAX_LENGTH);
    string_ncopy(slot->material_name, material_name, MATERIAL_NAME_MAX_LENGTH);
    slot->width = width;
    slot->height = height;
    slot->transform = transform;

    if (scene->attach_gpu) {
        slot->material = material_acquire(material_name);
        if (!ui_quad_gpu_hydrate(slot)) {
            material_release(slot->material);
            slot->material = (MATERIAL_HANDLE){0};
            slot->active = false;
            slot->generation = bump_generation(slot->generation);
            return RENDER_UI_QUAD_HANDLE_INVALID;
        }
    }

    RENDER_UI_QUAD_HANDLE h = {idx, slot->generation};
    return h;
}

b8 render_scene_ui_quad_transform_set(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle, Transform transform) {
    RENDER_SCENE_UI_QUAD_SLOT* slot = ui_quad_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    slot->transform = transform;
    return true;
}

b8 render_scene_ui_quad_remove(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle) {
    RENDER_SCENE_UI_QUAD_SLOT* slot = ui_quad_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    ui_quad_gpu_release(slot);
    material_release(slot->material);
    slot->material = (MATERIAL_HANDLE){0};
    slot->active = false;
    slot->name[0] = 0;
    slot->material_name[0] = 0;
    slot->generation = bump_generation(slot->generation);
    return true;
}
//END UI quads

//START GPU teardown / re-hydration
void render_scene_gpu_release(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    scene->objects_dirty = true;
    dir_light_gpu_release(&scene->dir_light);

    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        point_light_gpu_release(&scene->point_lights[i]);
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        instance_parts_free(&scene->instances[i]);
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        ui_quad_gpu_release(&scene->ui_quads[i]);
    }
}

b8 render_scene_gpu_rebuild(struct RENDER_SCENE* scene) {
    if (!scene) {
        return false;
    }
    if (!scene->attach_gpu) {
        return true;
    }

    b8 ok = true;
    if (scene->dir_light.active) {
        if (!dir_light_gpu_hydrate(&scene->dir_light)) {
            ok = false;
        }
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (scene->point_lights[i].active) {
            if (!point_light_gpu_hydrate(&scene->point_lights[i])) {
                ok = false;
            }
        }
    }
    scene_link_instance_parents(scene);
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        if (scene->ui_quads[i].active) {
            if (!ui_quad_gpu_hydrate(&scene->ui_quads[i])) {
                ok = false;
            }
        }
    }
    return ok;
}

void render_scene_gpu_release_all(void) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i]) {
            render_scene_gpu_release(active_gpu_scenes[i]);
        }
    }
}

b8 render_scene_gpu_rebuild_all(void) {
    b8 ok = true;
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i]) {
            if (!render_scene_gpu_rebuild(active_gpu_scenes[i])) {
                ok = false;
            }
        }
    }
    return ok;
}
//END GPU teardown / re-hydration

//START World object list
// Where the objects of an instance are. The box that stands there for a model has sides of length 1.
static Matrice4 instance_matrix_get(RENDER_SCENE_INSTANCE_SLOT* slot) {
    const Matrice4 world = transform_world_get(&slot->transform);
    Extents3D box;
    if (!slot->is_box || !model_box_get(slot->model, &box)) return world;
    Vector3 size, center;
    for (u32 i = 0; i < 3; ++i) {
        size.elements[i] = YMAX(box.max.elements[i] - box.min.elements[i], 1e-4f);
        center.elements[i] = (box.max.elements[i] + box.min.elements[i]) * 0.5f;
    }
    return Matrice4_multiply(Matrice4_multiply(Matrice4_scale(size), Matrice4_translation(center)), world);
}

static void object_push(RENDER_SCENE* scene, const GEOMETRY_RENDER_DATA* draw) {
    if (scene->objects.count >= RENDER_OBJECT_MAX_COUNT) {
        static b8 has_warned = false;
        if (!has_warned) PRINT_ERROR("A scene can show %u parts of models, not more. The others are missing.", RENDER_OBJECT_MAX_COUNT);
        has_warned = true;
        return;
    }
    scene_analysis_add_geometry(&scene->analysis, &draw->geometry->analysis);
    // TODO: Add something to material to check for transparency.
    render_object_list_push(&scene->objects, draw, draw->material && draw->material->alpha == MATERIAL_ALPHA_BLEND);
}

static void scene_objects_rebuild(RENDER_SCENE* scene, b8 mark_all) {
    yzero_memory(&scene->analysis, sizeof(SCENE_ANALYSIS));
    scene->parented_count = 0;
    scene->skinned_count = 0;
    render_object_list_begin(&scene->objects, mark_all);
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        slot->moved = false;
        slot->first_object = scene->objects.count;
        slot->object_count = 0;
        slot->is_box = false;
        if (!slot->active || !slot->visible) continue;
        const MODEL* model = instance_model_get(slot);
        Extents3D box;
        slot->is_box = !model && are_loading_boxes_shown && geometry_system_is_running() && asset_system_state_get(slot->model.asset) == ASSET_STATE_LOADING && model_box_get(slot->model, &box);
        if (!model && !slot->is_box) continue;
        if (slot->transform.parent) {
            scene->parented_instances[scene->parented_count++] = i;
        }
        if (model) instance_animation_prepare(scene, i, model->skeleton);

        const Matrice4 instance_world = instance_matrix_get(slot);
        GEOMETRY_RENDER_DATA draw = {.model = instance_world, .unique_id = slot->unique_id};
        scene->analysis.mesh_count++;
        if (slot->is_box) {
            draw.geometry = geometry_system_get_box();
            draw.material = material_system_get_placeholder();
            object_push(scene, &draw);
        }
        for (u32 j = 0; model && j < model->part_count; ++j) {
            const MODEL_PART* part = &model->parts[j];
            draw.geometry = slot->posed && slot->posed[j] ? slot->posed[j] : part->geometry;
            if (!draw.geometry) continue;
            draw.model = part_world_matrix_get(slot, model, part, &instance_world);
            draw.material = part_material_get(slot, part);
            object_push(scene, &draw);
        }
        slot->object_count = scene->objects.count - slot->first_object;
    }
    render_object_list_end(&scene->objects);
    if (scene->skinned_count > scene->animation_batch_capacity) {
        scene_animation_batch_reserve(scene, scene->skinned_count);
    }
}

static void scene_instance_move_objects(RENDER_SCENE* scene, u32 index) {
    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[index];
    slot->moved = false;
    if (slot->object_count == 0) {
        return;
    }
    const Matrice4 instance_world = instance_matrix_get(slot);
    const MODEL* model = slot->is_box ? 0 : model_get(slot->model);
    if (!model || !model->skeleton || !slot->animation.joint_matrices) {
        for (u32 i = 0; i < slot->object_count; ++i) {
            render_object_list_model_set(&scene->objects, slot->first_object + i, &instance_world);
        }
        return;
    }
    u32 obj = slot->first_object;
    for (u32 p = 0; p < model->part_count && obj < slot->first_object + slot->object_count; ++p) {
        const MODEL_PART* part = &model->parts[p];
        GEOMETRY* geom = slot->posed && slot->posed[p] ? slot->posed[p] : part->geometry;
        if (!geom) continue;
        const Matrice4 part_world = part_world_matrix_get(slot, model, part, &instance_world);
        render_object_list_model_set(&scene->objects, obj++, &part_world);
    }
}

// Brings the object list up to date. Costs next to nothing when the scene hasn't changed.
static void scene_objects_refresh(RENDER_SCENE* scene) {
    // Meshes and textures finish loading at any time, and all of them create something in the renderer.
    // Read first: an instance can create more, which the next frame then picks up.
    u64 resources_revision = renderer_resources_revision_get();
    const u64 assets_revision = asset_system_revision_get();
    b8 resources_changed = scene->resources_revision != resources_revision;
    if (scene->objects_dirty || resources_changed || scene->assets_revision != assets_revision) {
        scene_objects_rebuild(scene, resources_changed);
        scene->resources_revision = resources_revision;
        scene->assets_revision = assets_revision;
        scene->objects_dirty = false;
    } else {
        for (u32 i = 0; i < scene->moved_count; ++i) {
            scene_instance_move_objects(scene, scene->moved_instances[i]);
        }
        for (u32 i = 0; i < scene->parented_count; ++i) {
            scene_instance_move_objects(scene, scene->parented_instances[i]);
        }
    }
    scene->moved_count = 0;
    const u64 moves_revision = material_system_moves_revision_get();
    if (scene->moves_revision != moves_revision) {
        render_object_list_moves_refresh(&scene->objects);
        scene->moves_revision = moves_revision;
    }
}
//END World object list

//START Asking about instances
b8 render_scene_instance_box_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Extents3D* out_box, Matrice4* out_transform) {
    const RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get_const(scene, handle);
    if (!slot || !model_box_get(slot->model, out_box)) return false;
    Transform transform = slot->transform;
    *out_transform = transform_world_get(&transform);
    // A skeleton moves it.
    const MODEL* model = model_get(slot->model);
    b8 has_posed = false;
    for (u32 i = 0; model && slot->posed && model->number == slot->shown_model && i < model->part_count; ++i) {
        const GEOMETRY* geometry = slot->posed[i] ? slot->posed[i] : model->parts[i].geometry;
        if (!geometry) continue;
        if (!has_posed) *out_box = geometry->extents;
        for (u32 axis = 0; axis < 3; ++axis) {
            out_box->min.elements[axis] = YMIN(out_box->min.elements[axis], geometry->extents.min.elements[axis]);
            out_box->max.elements[axis] = YMAX(out_box->max.elements[axis], geometry->extents.max.elements[axis]);
        }
        has_posed = true;
    }
    return true;
}

RENDER_INSTANCE_HANDLE render_scene_instance_from_pick(const struct RENDER_SCENE* scene, u32 pick_id) {
    for (u32 i = 0; scene && pick_id != INVALID_ID && i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        const RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        // Pick pictures have 24 bits.
        if (slot->active && (slot->unique_id & 0xFFFFFFu) == pick_id) return (RENDER_INSTANCE_HANDLE){i, slot->generation};
    }
    return RENDER_INSTANCE_HANDLE_INVALID;
}

u32 render_scene_box_hit_by_ray(const struct RENDER_SCENE* scene, Vector3 origin, Vector3 direction) {
    u32 found = INVALID_ID;
    f32 nearest = Y_INFINITY;
    for (u32 i = 0; scene && i < scene->objects.count; ++i) {
        const RENDER_OBJECT* object = &scene->objects.objects[i];
        f32 enter = 0.0f, leave = nearest;
        for (u32 axis = 0; axis < 3 && enter <= leave; ++axis) {
            const f32 distance = object->center.elements[axis] - origin.elements[axis], half = object->half_extents.elements[axis];
            if (yabs(direction.elements[axis]) < 1e-9f) {
                if (yabs(distance) > half) leave = -1.0f;
                continue;
            }
            const f32 a = (distance - half) / direction.elements[axis], b = (distance + half) / direction.elements[axis];
            enter = YMAX(enter, YMIN(a, b));
            leave = YMIN(leave, YMAX(a, b));
        }
        if (enter > leave) continue;
        nearest = enter;
        found = object->draw.unique_id;
    }
    return found;
}
//END Asking about instances

//START One-way frame packet submission
static b8 sky_packet_build(RENDER_SCENE* scene, struct Camera* camera, f32 aspect, FRAME_DATA* frame_data, RENDER_VIEW_PACKET* out_packet) {
    Skybox* sky = scene_sky_get(scene);
    if (!sky) return true;
    SKYBOX_PACKET_DATA data = {.sb = sky, .brightness = scene->skybox.brightness, .camera = camera, .aspect = aspect};
    if (render_view_system_packet_build(out_packet->view, frame_data->frame_allocator, &data, out_packet)) return true;
    PRINT_ERROR("Failed to build the packet for view 'skybox'.");
    return false;
}

static b8 world_packet_build(RENDER_SCENE* scene, struct Camera* camera, f32 aspect, b8 is_exact, FRAME_DATA* frame_data, RENDER_VIEW_PACKET* out_packet) {
    scene_objects_refresh(scene);
    scene_animations_update(scene);
    // Automatic culling uses this from the next frame on.
    renderer_scene_analysis_set(&scene->analysis);
    MATERIAL* effects[PICTURE_EFFECTS_MAX];
    const u32 effect_count = picture_effects_get(scene, effects);
    WORLD_PACKET_DATA data = {.objects = &scene->objects, .camera = camera, .aspect = aspect, .is_exact = is_exact, .picture_effects = effects, .picture_effect_count = effect_count};
    const b8 is_built = render_view_system_packet_build(out_packet->view, frame_data->frame_allocator, &data, out_packet);
    frame_data->drawn_mesh_count = out_packet->opaque_indices ? out_packet->opaque_count + out_packet->transparent_count : scene->objects.count;
    if (!is_built) PRINT_ERROR("Failed to build the packet for view 'world'.");
    return is_built;
}

u64 render_scene_picture_revision_get(struct RENDER_SCENE* scene) {
    scene_objects_refresh(scene);
    if (scene->animation_delta != 0.0f) {
        for (u32 i = 0; i < scene->skinned_count; ++i) {
            if (scene->instances[scene->skinned_instances[i]].animation.is_posed) continue;
            const ANIMATION_PLAYER* player = &scene->instances[scene->skinned_instances[i]].animation.player;
            if ((player->current.clip >= 0 && player->speed != 0.0f) || player->fade_time < player->fade_duration) {
                ++scene->picture_revision;
                break;
            }
        }
    }
    const Skybox* sky = scene_sky_get(scene);
    return scene->objects.revision + scene->picture_revision * 0x9E3779B97F4A7C15ull + (u64)(uintptr_t)sky * 31u + (sky && sky->ibl_baked ? 1u : 0u);
}

b8 render_scene_camera_packets_build(struct RENDER_SCENE* scene, struct Camera* camera, f32 aspect, b8 is_exact, struct FRAME_DATA* frame_data, struct RENDER_VIEW_PACKET* out_packets) {
    yzero_memory(out_packets, sizeof(RENDER_VIEW_PACKET) * 2);
    out_packets[0].view = render_view_system_get("skybox");
    out_packets[1].view = render_view_system_get("world");
    return sky_packet_build(scene, camera, aspect, frame_data, &out_packets[0]) &&
           world_packet_build(scene, camera, aspect, is_exact, frame_data, &out_packets[1]);
}

b8 render_scene_build_packet(
    struct RENDER_SCENE* scene,
    struct Camera* camera,
    f32 aspect,
    const struct UI_DRAW_LAYERS* ui_layers,
    struct FRAME_DATA* p_frame_data,
    struct RENDER_PACKET* out_packet) {
    (void)aspect;  // The world view culls with its own.
    if (!p_frame_data || !out_packet) {
        return false;
    }
    if (!scene && !camera_textures_packet_add(out_packet, p_frame_data)) return false;
    out_packet->has_no_world = !scene;
    // Sky and world first, if there is one.
    const u32 first = scene ? 2 : 0;
    out_packet->view_count = (u16)(first + 2);
    out_packet->views = linear_allocator_allocate(p_frame_data->frame_allocator, sizeof(RENDER_VIEW_PACKET) * out_packet->view_count);
    yzero_memory(out_packet->views, sizeof(RENDER_VIEW_PACKET) * out_packet->view_count);
    RENDER_VIEW_PACKET* ui_view = &out_packet->views[first];
    RENDER_VIEW_PACKET* pick_view = &out_packet->views[first + 1];
    ui_view->view = render_view_system_get("ui");
    pick_view->view = render_view_system_get("pick");
    if (scene) {
        out_packet->views[0].view = render_view_system_get("skybox");
        out_packet->views[1].view = render_view_system_get("world");
        if (!sky_packet_build(scene, 0, 0.0f, p_frame_data, &out_packet->views[0])) return false;
        // The world is also active without a loaded world file for the 1M-cube stress scene and for UI panels.
        const UI_HOST* ui_host = ui_host_get_current();
        const b8 has_panels = ui_host && ui_host->panel_count > 0;
        if ((scene->world_loaded || renderer_graphics_settings_get().cube_stress_count > 0 || has_panels) && camera) {
            if (!world_packet_build(scene, 0, 0.0f, false, p_frame_data, &out_packet->views[1])) return false;
        } else {
            SCENE_ANALYSIS empty = {0};
            renderer_scene_analysis_set(&empty);
        }
    }

    // UI view
    UI_PACKET_DATA ui_packet = {0};
    ui_packet.quads.draws = linear_allocator_allocate_aligned(p_frame_data->frame_allocator, sizeof(GEOMETRY_RENDER_DATA) * RENDER_SCENE_MAX_UI_QUADS, 16);
    for (u32 i = 0; scene && i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[i];
        MATERIAL* material = slot->active && slot->geometry ? material_get(slot->material) : 0;
        if (!material) continue;
        ui_packet.quads.draws[ui_packet.quads.count++] = (GEOMETRY_RENDER_DATA){.model = transform_world_get(&slot->transform), .geometry = slot->geometry, .material = material, .unique_id = slot->unique_id};
    }
    ui_packet.ui_layers = ui_layers;
    if (!render_view_system_packet_build(ui_view->view, p_frame_data->frame_allocator, &ui_packet, ui_view)) {
        PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'ui'.");
        return false;
    }

    // Pick view (uses both world and UI data)
    PICK_PACKET_DATA pick_packet = {0};
    pick_packet.ui_quads = ui_packet.quads;
    pick_packet.objects = scene ? out_packet->views[1].objects : 0;
    // Someone asked about a picture. A frame has the objects of one scene only, so another scene has to wait.
    RENDER_SCENE* picked = render_view_pick_requested_scene_get();
    const RENDER_OBJECT_LIST* drawn = out_packet->camera.texture ? out_packet->camera.views[1].objects : pick_packet.objects;
    if (picked && !drawn) {
        scene_objects_refresh(picked);
        pick_packet.objects = &picked->objects;
        pick_packet.request_number = 1;
    } else if (picked && drawn == &picked->objects) {
        pick_packet.objects = drawn;
        pick_packet.request_number = 1;
    }
    if (!render_view_system_packet_build(pick_view->view, p_frame_data->frame_allocator, &pick_packet, pick_view)) {
        PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'pick'.");
        return false;
    }

    return true;
}
//END One-way frame packet submission
