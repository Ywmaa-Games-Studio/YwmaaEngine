#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "renderer/renderer_types.inl"

//START GPU-driven object flags
#define GPU_CULL_OBJECT_FLAG_CAMERA 0x1u  // drawn in the camera view
#define GPU_CULL_OBJECT_FLAG_SHADOW 0x2u  // drawn in the shadow views
//END GPU-driven object flags

// View 0 is the camera, the rest are shadow cascades.
#define GPU_CULL_MAX_VIEWS 5u

//START std430 / WGSL 16-byte-aligned structs
/** @brief What the culling shader knows about an object (32 bytes). */
typedef struct GPU_CULL_OBJECT {
    Vector3 center;  // world-space bounding box
    u32 flags;
    Vector3 half_extents;
    u32 pad;
} GPU_CULL_OBJECT;

/** @brief Hi-Z depth pyramid constants (256x128, 9 mips, 256-byte-aligned float slot). */
#define GPU_HIZ_BASE_WIDTH  256u
#define GPU_HIZ_BASE_HEIGHT 128u
#define GPU_HIZ_MIP_COUNT   9u
#define GPU_HIZ_SLOT_FLOATS 43712u

/** @brief Uniform payload for Hi-Z build & reduce compute dispatches (16 bytes). */
typedef struct GPU_HIZ_BUILD_UNIFORM {
    u32 src_width;
    u32 src_height;
    u32 slot_offset_floats;
    u32 pad0;
} GPU_HIZ_BUILD_UNIFORM;

/** @brief Input for culling all objects against all views in one dispatch (576 bytes). */
typedef struct GPU_CULL_UNIFORM {
    u32 object_count;
    u32 view_count;
    u32 command_stride;  // commands from one view's range to the next
    u32 pad0;
    // Occlusion culling, only for the camera view.
    u32 hiz_enabled;
    u32 hiz_slot_offset_floats;
    u32 hiz_width;
    u32 hiz_height;
    Matrice4 prev_view_proj;
    Vector4 planes[GPU_CULL_MAX_VIEWS * 6];  // xyz = inward normal, w = plane distance (dot(n, p) - w >= 0 inside)
} GPU_CULL_UNIFORM;
//END std430 / WGSL 16-byte-aligned structs

//START GPU-driven culling API
/** @brief Writes a frustum's planes in the layout the culling shaders use. */
YAPI void gpu_driven_frustum_planes(const Frustum* frustum, Vector4 out_planes[6]);

/** @brief Tests a world-space AABB against six inward planes (matches frustum_intersects_aabb). */
YAPI b8 gpu_driven_aabb_in_planes(const Vector4 planes[6], Vector3 center, Vector3 half_extents);

/**
 * @brief CPU reference for the culling shader, without occlusion culling.
 * Sets instance_count of out_commands[view * command_stride + object] to 1 if that view sees the object, otherwise 0.
 *
 * @return How many commands were switched on.
 */
YAPI u32 gpu_driven_cull_cpu(const GPU_CULL_UNIFORM* uniform, const GPU_CULL_OBJECT* objects, RHI_DRAW_INDEXED_INDIRECT_COMMAND* out_commands);

/** @brief GPU compute culler holding the compiled backend compute pipeline. */
typedef struct GPU_DRIVEN_CULLER {
    RHI_COMPUTE_PIPELINE pipeline;
    b8 initialized;
} GPU_DRIVEN_CULLER;

YAPI b8 gpu_driven_culler_create(GPU_DRIVEN_CULLER* out_culler);
YAPI void gpu_driven_culler_destroy(GPU_DRIVEN_CULLER* culler);

/**
 * @brief Culls all objects for all views. Only writes instance_count, so the rest of the commands must already be there.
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
    RENDER_BUFFER* hiz_ssbo,
    u32 object_count);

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
    RENDER_BUFFER* hiz_ssbo);

//START 1M-cube GPU-driven stress test structs & culler
/** @brief Compact per-cube instance record (32 bytes, 16-byte aligned for std430/WGSL). */
typedef struct GPU_CUBE_INSTANCE {
    Vector4 pos_scale;    // xyz = world center, w = half-extent
    Vector4 color_phase;  // rgb = base color, w = seed/phase
} GPU_CUBE_INSTANCE;

/** @brief Frustum + Hi-Z occlusion culling uniform payload for instanced cubes (192 bytes, 16-byte aligned). */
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
} GPU_CUBE_CULL_UNIFORM;

/** @brief Per-frame draw uniform payload for instanced cubes (144 bytes, 16-byte aligned). */
typedef struct GPU_CUBE_DRAW_UNIFORM {
    Matrice4 view_proj;
    Vector4 light_dir;
    Vector4 light_color;
    Vector4 ambient_color;
    Vector4 camera_pos_time;
} GPU_CUBE_DRAW_UNIFORM;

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
