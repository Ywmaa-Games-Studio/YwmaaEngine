#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "renderer/renderer_types.inl"

//START GPU-driven object flags
#define GPU_CULL_OBJECT_FLAG_CAMERA 0x1u  // drawn in the camera view
#define GPU_CULL_OBJECT_FLAG_SHADOW 0x2u  // drawn in the shadow views
// Which list of the camera and which of each shadow view the object is in, see GPU_CULL_CAMERA_LISTS.
#define GPU_CULL_OBJECT_CAMERA_LIST_SHIFT 2u
#define GPU_CULL_OBJECT_SHADOW_LIST_SHIFT 6u
//END GPU-driven object flags

// View 0 is the camera, the rest are shadow cascades.
#define GPU_CULL_MAX_VIEWS 5u
// The shaders have this number written in them as well.
#define GPU_CULL_MAX_OBJECTS 4096u
// Packed commands are in lists of objects that need the same pipeline: one per shader and variant for the camera. Shadow
// casters that need nothing of their material all have the same one, and the others one per shader, with and without holes. These are the most there can be; all
// lists that are in use follow each other, those of the camera first, then those of each cascade.
#define GPU_CULL_CAMERA_LISTS 16u
#define GPU_CULL_SHADOW_LISTS 8u
#define GPU_CULL_MAX_LISTS (GPU_CULL_CAMERA_LISTS + (GPU_CULL_MAX_VIEWS - 1u) * GPU_CULL_SHADOW_LISTS)

/** @brief The first list of a view. */
YINLINE u32 gpu_cull_first_list(u32 view, u32 camera_list_count, u32 shadow_list_count) {
    return view == 0 ? 0 : camera_list_count + (view - 1u) * shadow_list_count;
}

/** @brief Which of the view's own lists an object with these flags is in. */
YINLINE u32 gpu_cull_view_list(u32 view, u32 flags) {
    return view == 0 ? (flags >> GPU_CULL_OBJECT_CAMERA_LIST_SHIFT) & (GPU_CULL_CAMERA_LISTS - 1u)
                     : (flags >> GPU_CULL_OBJECT_SHADOW_LIST_SHIFT) & (GPU_CULL_SHADOW_LISTS - 1u);
}

//START std430 / WGSL 16-byte-aligned structs
/** @brief What the culling shaders know about an object (48 bytes). */
typedef struct GPU_CULL_OBJECT {
    Vector3 center;  // world-space bounding box
    u32 flags;
    Vector3 half_extents;
    // Where the object's indices and vertices are in the shared buffers, for the commands the GPU writes.
    u32 index_count;
    u32 first_index;
    i32 vertex_offset;
    u32 pad0;
    u32 pad1;
} GPU_CULL_OBJECT;

/** @brief What the culling shader leaves for the packing shader, and how many commands that one wrote (24768 bytes). */
typedef struct GPU_CULL_VISIBILITY {
    u32 draw_counts[GPU_CULL_MAX_LISTS];                      // per list
    u32 bits[GPU_CULL_MAX_LISTS][GPU_CULL_MAX_OBJECTS / 32];  // one bit per object
} GPU_CULL_VISIBILITY;

/** @brief Hi-Z depth pyramid constants (256x128, 9 mips, 256-byte-aligned float slot). */
#define GPU_HIZ_BASE_WIDTH  256u
#define GPU_HIZ_BASE_HEIGHT 128u
#define GPU_HIZ_MIP_COUNT   9u
#define GPU_HIZ_SLOT_FLOATS 43712u  // of one eye. In XR, the right eye's pyramid is after the left one's.

/** @brief Uniform payload for Hi-Z build & reduce compute dispatches (16 bytes). */
typedef struct GPU_HIZ_BUILD_UNIFORM {
    u32 src_width;
    u32 src_height;
    u32 slot_offset_floats;
    u32 pad0;
} GPU_HIZ_BUILD_UNIFORM;

typedef struct GPU_CULL_LIST {
    u32 first;  // command of the list, from the start of all views
    u32 count;  // how many objects are in it, visible or not
    u32 unused[2];
} GPU_CULL_LIST;

/** @brief Input for culling all objects against all views in one dispatch (1424 bytes). */
typedef struct GPU_CULL_UNIFORM {
    u32 object_count;
    u32 view_count;
    u32 command_stride;  // commands from one view's range to the next
    u32 pack_commands;   // 1: write only the visible commands, one after another; 0: set instance_count of existing ones
    // Occlusion culling, only for the camera view.
    u32 hiz_enabled;
    u32 hiz_slot_offset_floats;
    u32 hiz_width;
    u32 hiz_height;
    u32 camera_list_count;
    u32 shadow_list_count;  // of each cascade
    u32 unused[2];
    GPU_CULL_LIST lists[GPU_CULL_MAX_LISTS];  // for pack_commands, see gpu_driven_lists_set()
    Matrice4 prev_view_proj;
    Vector4 planes[GPU_CULL_MAX_VIEWS * 6];  // xyz = inward normal, w = plane distance (dot(n, p) - w >= 0 inside)
    Matrice4 prev_view_proj_right;           // of the right eye in XR, where prev_view_proj is the left one's
} GPU_CULL_UNIFORM;
//END std430 / WGSL 16-byte-aligned structs

//START GPU-driven culling API
/** @brief Writes a frustum's planes in the layout the culling shaders use. */
YAPI void gpu_driven_frustum_planes(const Frustum* frustum, Vector4 out_planes[6]);

/**
 * @brief The same planes from a view matrix times a projection matrix. Works for any perspective, also the lopsided ones
 * of XR eyes. The planes' normals aren't unit length, which the box tests don't need.
 */
YAPI void gpu_driven_view_planes(const Matrice4* view_projection, Vector4 out_planes[6]);

/**
 * @brief Planes that have everything inside that at least one of the eyes sees, for culling once for both. They don't have
 * to look into the same direction. With one eye, these are the planes of gpu_driven_view_planes.
 */
YAPI void gpu_driven_eyes_planes(const Matrice4* view_projections, u32 count, Vector4 out_planes[6]);

/** @brief Tests a world-space AABB against six inward planes (matches frustum_intersects_aabb). */
YAPI b8 gpu_driven_aabb_in_planes(const Vector4 planes[6], Vector3 center, Vector3 half_extents);

/**
 * @brief Gives each list its room in the commands of its view, from the number of objects in it.
 * @param camera_counts Objects with GPU_CULL_OBJECT_FLAG_CAMERA in each list, at most GPU_CULL_CAMERA_LISTS.
 * @param shadow_counts Objects with GPU_CULL_OBJECT_FLAG_SHADOW in each list, at most GPU_CULL_SHADOW_LISTS.
 */
YAPI void gpu_driven_lists_set(GPU_CULL_UNIFORM* uniform, const u32* camera_counts, u32 camera_list_count, const u32* shadow_counts, u32 shadow_list_count);

/**
 * @brief CPU reference for the culling shader, without occlusion culling.
 * Each view's commands start at out_commands[view * command_stride].
 * With pack_commands, the commands of each list's visible objects come first in its room, in object order, and the rest
 * have no instances.
 * Otherwise there is one command per object, and only instance_count is written: 1 if the view sees the object, else 0.
 *
 * @param out_draw_counts Optional, how many objects are visible per list (GPU_CULL_MAX_LISTS values).
 * @return How many objects are visible in all views together.
 */
YAPI u32 gpu_driven_cull_cpu(const GPU_CULL_UNIFORM* uniform, const GPU_CULL_OBJECT* objects, RHI_DRAW_INDEXED_INDIRECT_COMMAND* out_commands, u32* out_draw_counts);

/** @brief GPU compute culler holding the compiled backend compute pipelines. */
typedef struct GPU_DRIVEN_CULLER {
    RHI_COMPUTE_PIPELINE pipeline;
    RHI_COMPUTE_PIPELINE pack_pipeline;
    b8 initialized;
} GPU_DRIVEN_CULLER;

YAPI b8 gpu_driven_culler_create(GPU_DRIVEN_CULLER* out_culler);
YAPI void gpu_driven_culler_destroy(GPU_DRIVEN_CULLER* culler);

/**
 * @brief Culls all objects for all views, and writes their draw commands (see pack_commands in GPU_CULL_UNIFORM).
 * With pack_commands, the number of commands per list is in GPU_CULL_VISIBILITY.draw_counts of visibility_buf.
 * Dispatch at most once per frame. hiz_ssbo must be a valid storage buffer even when occlusion culling is off.
 */
YAPI b8 gpu_driven_culler_dispatch(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* uniform_buf,
    u64 uniform_offset,
    RENDER_BUFFER* objects_ssbo,
    u64 objects_offset,
    u64 objects_size,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visibility_buf,
    u64 visibility_offset,
    RENDER_BUFFER* hiz_ssbo,
    u32 object_count,
    b8 pack_commands);

/** @brief Two-dispatch compute Hi-Z depth pyramid builder (Mips 0..4 then Mips 5..8). */
typedef struct GPU_HIZ_BUILDER {
    RHI_COMPUTE_PIPELINE build_pipeline;
    RHI_COMPUTE_PIPELINE reduce_pipeline;
    b8 initialized;
} GPU_HIZ_BUILDER;

YAPI b8 gpu_hiz_builder_create(GPU_HIZ_BUILDER* out_builder);
YAPI void gpu_hiz_builder_destroy(GPU_HIZ_BUILDER* builder);
YAPI b8 gpu_hiz_builder_dispatch(
    GPU_HIZ_BUILDER* builder,
    RENDER_BUFFER* build_ubo,
    u64 ubo_offset,
    u64 ubo_size,
    TEXTURE* depth_texture,
    u32 eye_count,  // 2: one pyramid per layer of the depth texture
    RENDER_BUFFER* hiz_ssbo);

//START 1M-cube GPU-driven stress test structs & culler
/** @brief Compact per-cube instance record (32 bytes, 16-byte aligned for std430/WGSL). */
typedef struct GPU_CUBE_INSTANCE {
    Vector4 pos_scale;    // xyz = world center, w = half-extent
    Vector4 color_phase;  // rgb = base color, w = seed/phase
} GPU_CUBE_INSTANCE;

/** @brief Frustum + Hi-Z occlusion culling uniform payload for instanced cubes (256 bytes, 16-byte aligned). */
typedef struct GPU_CUBE_CULL_UNIFORM {
    Vector4 planes[6];
    u32 cube_count;
    u32 pad0;
    u32 pad1;
    u32 pad2;
    Matrice4 prev_view_proj;
    u32 hiz_enabled;
    u32 hiz_slot_offset_floats;
    u32 hiz_width;
    u32 hiz_height;
    Matrice4 prev_view_proj_right;  // as in GPU_CULL_UNIFORM
} GPU_CUBE_CULL_UNIFORM;

/** @brief Per-frame draw uniform payload for instanced cubes (208 bytes, or 128 without the right eye, 16-byte aligned). */
typedef struct GPU_CUBE_DRAW_UNIFORM {
    Matrice4 view_proj;
    Vector4 light_dir;
    Vector4 light_color;
    Vector4 ambient_color;
    Vector4 camera_pos_time;
    // The right eye in XR, where the ones above are the left one's.
    Matrice4 view_proj_right;
    Vector4 camera_pos_right;
} GPU_CUBE_DRAW_UNIFORM;
#define GPU_CUBE_DRAW_UNIFORM_ONE_EYE_SIZE 128u

/** @brief GPU compute frustum culler for instanced cubes. */
typedef struct GPU_CUBE_CULLER {
    RHI_COMPUTE_PIPELINE pipeline;
    b8 initialized;
} GPU_CUBE_CULLER;

YAPI b8 gpu_cube_culler_create(GPU_CUBE_CULLER* out_culler);
YAPI void gpu_cube_culler_destroy(GPU_CUBE_CULLER* culler);
YAPI b8 gpu_cube_culler_dispatch_slice(
    GPU_CUBE_CULLER* culler,
    RENDER_BUFFER* cull_ubo,
    u64 cull_offset,
    u64 cull_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* hiz_ssbo,
    u32 cube_count);

/** @brief Returns static CCW unit cube vertices (24x vec3 pos + vec3 normal) and indices (36x u32). */
YAPI void gpu_cube_unit_mesh_get(
    const f32** out_vertices,
    u32* out_vertex_bytes,
    const u32** out_indices,
    u32* out_index_bytes);
//END 1M-cube GPU-driven stress test structs & culler
//END GPU-driven culling API
