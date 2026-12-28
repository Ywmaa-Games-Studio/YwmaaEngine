#pragma once

#include "core/yname.h"
#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"
#include "systems/animation_system.h"

struct Camera;
struct UI_DRAW_LAYERS;
struct FRAME_DATA;
struct RENDER_PACKET;
struct RENDER_VIEW_PACKET;
struct RENDER_SCENE;

//START Opaque generational handles
typedef struct RENDER_INSTANCE_HANDLE {
    u32 index;
    u32 generation;
} RENDER_INSTANCE_HANDLE;

typedef struct RENDER_SKYBOX_HANDLE {
    u32 index;
    u32 generation;
} RENDER_SKYBOX_HANDLE;

typedef struct RENDER_LIGHT_HANDLE {
    u32 index;
    u32 generation;
} RENDER_LIGHT_HANDLE;

typedef struct RENDER_UI_QUAD_HANDLE {
    u32 index;
    u32 generation;
} RENDER_UI_QUAD_HANDLE;

#define RENDER_INSTANCE_HANDLE_INVALID ((RENDER_INSTANCE_HANDLE){0, 0})
#define RENDER_SKYBOX_HANDLE_INVALID ((RENDER_SKYBOX_HANDLE){0, 0})
#define RENDER_LIGHT_HANDLE_INVALID ((RENDER_LIGHT_HANDLE){0, 0})
#define RENDER_UI_QUAD_HANDLE_INVALID ((RENDER_UI_QUAD_HANDLE){0, 0})

static inline b8 render_instance_handle_is_valid(RENDER_INSTANCE_HANDLE handle) {
    return handle.generation != 0;
}

static inline b8 render_skybox_handle_is_valid(RENDER_SKYBOX_HANDLE handle) {
    return handle.generation != 0;
}

static inline b8 render_light_handle_is_valid(RENDER_LIGHT_HANDLE handle) {
    return handle.generation != 0;
}

static inline b8 render_ui_quad_handle_is_valid(RENDER_UI_QUAD_HANDLE handle) {
    return handle.generation != 0;
}
//END Opaque generational handles

typedef struct RENDER_POINT_LIGHT_DESC {
    Vector4 color;
    Vector4 position;
    f32 constant_f;
    f32 linear;
    f32 quadratic;
    /** @brief The light fades to nothing at this distance. A smaller range is faster to draw. 0: as far as it can be seen. */
    f32 range;
} RENDER_POINT_LIGHT_DESC;

//START Lifecycle
YAPI struct RENDER_SCENE* render_scene_create(b8 attach_gpu);
YAPI void render_scene_destroy(struct RENDER_SCENE* scene);
/** @param delta_seconds How far animations move on. */
YAPI void render_scene_update(struct RENDER_SCENE* scene, f32 delta_seconds);
YAPI void render_scene_unload_world(struct RENDER_SCENE* scene);
YAPI void render_scene_unload_world_deferred(struct RENDER_SCENE* scene);
YAPI b8 render_scene_is_world_loaded(const struct RENDER_SCENE* scene);
/** @brief Shows what was added. A scene tree does this for the scene it is drawn in. */
YAPI void render_scene_world_loaded_set(struct RENDER_SCENE* scene);
/** @brief Whether anything in it can be drawn. False for 0 too. */
YAPI b8 render_scene_has_gpu(const struct RENDER_SCENE* scene);
//END Lifecycle

//START World instances
// A resource name for a box with sides of length 1, which needs no file: MODEL_BOX_NAME.
#define RENDER_SCENE_BOX_RESOURCE_NAME "builtin.box"
/** @param resource_name What to load the model by, see model_acquire() in systems/model_system.h. */
YAPI RENDER_INSTANCE_HANDLE render_scene_instance_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* resource_name,
    const char* parent_name,
    Transform transform);
YAPI b8 render_scene_instance_remove(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle);
YAPI b8 render_scene_instance_transform_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform transform);
/** @brief Places it with a matrix, which can also be skewed. render_scene_instance_transform_get then only has the right position. */
YAPI b8 render_scene_instance_matrix_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* matrix);
YAPI b8 render_scene_instance_transform_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform* out_transform);
YAPI b8 render_scene_instance_visible_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, b8 visible);
/** @brief Another material for all of the model, apart from what render_scene_instance_materials_set() says. "" or 0: its own ones. @param material_name See material_acquire() in systems/material_system.h. */
YAPI b8 render_scene_instance_material_override_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* material_name);
/** @brief A material of the model, by what the model calls it (MODEL_PART.material_slot), and what loads the one that is used instead. */
typedef struct RENDER_MATERIAL_SLOT {
    yname slot;
    const char* material_name;
} RENDER_MATERIAL_SLOT;
/** @brief Other materials for single parts of the model, instead of those that were set before. What the model doesn't have is ignored. */
YAPI b8 render_scene_instance_materials_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const RENDER_MATERIAL_SLOT* slots, u32 count);
YAPI RENDER_INSTANCE_HANDLE render_scene_instance_find(const struct RENDER_SCENE* scene, const char* name);
YAPI RENDER_INSTANCE_HANDLE render_scene_instance_first(const struct RENDER_SCENE* scene);
/** @brief Whether a grey box stands where a model is still loading, as soon as its size is known. On at first. For all scenes. */
YAPI void render_scene_loading_boxes_set(b8 are_shown);
//END World instances

//START Asking about instances
/** @brief The box around an instance's mesh, before its transform. False until that is known, a bit before the mesh is loaded. */
YAPI b8 render_scene_instance_box_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Extents3D* out_box, Matrice4* out_transform);
/** @brief The instance of an ID from render_view_pick.h. */
YAPI RENDER_INSTANCE_HANDLE render_scene_instance_from_pick(const struct RENDER_SCENE* scene, u32 pick_id);
/** @brief The pick ID of the instance whose box in the world a ray meets first, or INVALID_ID. */
YAPI u32 render_scene_box_hit_by_ray(const struct RENDER_SCENE* scene, Vector3 origin, Vector3 direction);
//END Asking about instances

//START Skeletal animation
/**
 * @brief Plays an animation of an instance whose mesh has a skeleton. Works before the mesh has finished loading too.
 * Hidden instances stand still.
 *
 * @param animation_name As in the model file, or 0 for the first one.
 * @param fade_seconds How long to blend from what was playing.
 * @return False if there is no such instance, or its mesh is loaded and has no such animation.
 */
YAPI b8 render_scene_instance_animation_play(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* animation_name, b8 loop, f32 fade_seconds);
/** @brief Fades to the pose the skeleton has without an animation. */
YAPI b8 render_scene_instance_animation_stop(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 fade_seconds);
/** @param speed 1 is normal, 0 pauses, negative plays backwards. */
YAPI b8 render_scene_instance_animation_speed_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 speed);
/** @brief Goes to a time in the current animation, in seconds. */
YAPI b8 render_scene_instance_animation_time_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, f32 seconds);
/** @brief How many animations the mesh has. 0 while it is loading. */
YAPI u32 render_scene_instance_animation_count_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle);
/** @return 0 if there is no such animation. */
YAPI const char* render_scene_instance_animation_name_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, u32 index);
/**
 * @brief Shows an instance in a pose that somebody else works out, such as scene/scene_animation.h, or a program with movement of its
 * own. It stays until the next one. The animations above stand still meanwhile.
 *
 * @param pose Where each joint is, relative to its parent (systems/animation_system.h). 0: the animations above move it again.
 * @param joint_count As the model's skeleton has.
 * @return False if there is no such instance, or its mesh isn't loaded or has other joints. Try again with the next frame then.
 */
YAPI b8 render_scene_instance_pose_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const JOINT_POSE* pose, u32 joint_count);
/** @brief The same with the out_skin_matrices of animation_pose_matrices. Costs next to nothing if they are the same as before. */
YAPI b8 render_scene_instance_skin_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* skin_matrices, u32 joint_count);
/** @brief Updates both joint matrices (for rigid attached parts) and skin matrices (for GPU skinning) at once. */
YAPI b8 render_scene_instance_pose_matrices_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const Matrice4* joint_matrices, const Matrice4* skin_matrices, u32 joint_count);
/** @brief The joints and animations of the instance's mesh. 0 while it is loading, or if it has none. Ask again in each frame. */
YAPI const SKELETON* render_scene_instance_skeleton_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle);
//END Skeletal animation

//START Skybox
/** @brief Shows a sky, in place of the one before. @param sky_name As resource_system_load finds it: "clouds" for res://skies/clouds.y_sky. */
YAPI RENDER_SKYBOX_HANDLE render_scene_skybox_set(struct RENDER_SCENE* scene, const char* name, const char* sky_name);
/** @brief How bright it is seen, and how much light comes from it. A new one has 1. False if another one is shown by now. */
YAPI b8 render_scene_skybox_brightness_set(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle, f32 brightness);
/** @brief False if another one is shown by now. */
YAPI b8 render_scene_skybox_remove(struct RENDER_SCENE* scene, RENDER_SKYBOX_HANDLE handle);
YAPI void render_scene_skybox_clear(struct RENDER_SCENE* scene);
//END Skybox

//START Effects over the whole picture
/**
 * @brief The materials that change the whole picture, in their order, in place of those before (renderer/picture_effects.h).
 * @param material_names Up to PICTURE_EFFECTS_MAX. Their shaders need a picture(). Each works as soon as it is loaded.
 * @return For removing them. Never 0.
 */
YAPI u32 render_scene_picture_effects_set(struct RENDER_SCENE* scene, const char* const* material_names, u32 count);
/** @brief Does nothing if there are others by now. */
YAPI void render_scene_picture_effects_remove(struct RENDER_SCENE* scene, u32 effects);
//END Effects over the whole picture

//START Lights
YAPI RENDER_LIGHT_HANDLE render_scene_directional_light_set(struct RENDER_SCENE* scene, const char* name, Vector4 color, Vector4 direction);
YAPI b8 render_scene_directional_light_direction_set(struct RENDER_SCENE* scene, Vector4 direction);
YAPI b8 render_scene_directional_light_color_set(struct RENDER_SCENE* scene, Vector4 color);
/** @brief False if there is another one by now. */
YAPI b8 render_scene_directional_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle);
YAPI RENDER_LIGHT_HANDLE render_scene_point_light_add(struct RENDER_SCENE* scene, const char* name, RENDER_POINT_LIGHT_DESC desc);
YAPI b8 render_scene_point_light_update(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC desc);
YAPI b8 render_scene_point_light_get(const struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC* out_desc);
YAPI b8 render_scene_point_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle);
YAPI RENDER_LIGHT_HANDLE render_scene_point_light_find(const struct RENDER_SCENE* scene, const char* name);
//END Lights

//START UI quads
YAPI RENDER_UI_QUAD_HANDLE render_scene_ui_quad_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* material_name,
    f32 width,
    f32 height,
    Transform transform);
YAPI b8 render_scene_ui_quad_transform_set(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle, Transform transform);
YAPI b8 render_scene_ui_quad_remove(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle);
//END UI quads

//START GPU teardown / re-hydration
YAPI void render_scene_gpu_release(struct RENDER_SCENE* scene);
YAPI b8 render_scene_gpu_rebuild(struct RENDER_SCENE* scene);
YAPI void render_scene_gpu_release_all(void);
YAPI b8 render_scene_gpu_rebuild_all(void);
//END GPU teardown / re-hydration

//START One-way frame packet submission
/** @brief Changes when a picture of the scene would look different, apart from the camera, lights and materials. */
u64 render_scene_picture_revision_get(struct RENDER_SCENE* scene);
/** @brief The packets of the sky and the world for a camera texture. */
b8 render_scene_camera_packets_build(struct RENDER_SCENE* scene, struct Camera* camera, f32 aspect, b8 is_exact, struct FRAME_DATA* frame_data, struct RENDER_VIEW_PACKET* out_packets);
/**
 * @brief Everything a frame of the window shows.
 * @param scene 0: only UI, for a program that shows worlds in camera textures (renderer/camera_texture.h).
 */
YAPI b8 render_scene_build_packet(
    struct RENDER_SCENE* scene,
    struct Camera* camera,
    f32 aspect,
    const struct UI_DRAW_LAYERS* ui_layers,
    struct FRAME_DATA* p_frame_data,
    struct RENDER_PACKET* out_packet);
//END One-way frame packet submission
