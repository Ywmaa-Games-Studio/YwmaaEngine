#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "renderer/renderer_types.inl"

//START GPU-driven instance flags
#define GPU_INSTANCE_FLAG_ACTIVE  0x1u
#define GPU_INSTANCE_FLAG_VISIBLE 0x2u
//END GPU-driven instance flags

//START std430 / WGSL 16-byte-aligned structs
/** @brief Per-instance GPU record (112 bytes, 16-byte aligned for std430/WGSL storage buffers). */
typedef struct GPU_INSTANCE_DATA {
    Matrice4 model;
    Vector4 bounds_center_radius;  // xyz = world center, w = bounding sphere radius
    Vector4 bounds_extents_pad;    // xyz = world AABB half-extents, w = reserved
    u32 bucket_index;
    u32 unique_id;
    u32 flags;
    u32 pad;
} GPU_INSTANCE_DATA;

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

/** @brief Frustum + Hi-Z occlusion culling uniform payload (192 bytes, 16-byte aligned). */
typedef struct GPU_FRUSTUM_UNIFORM {
    Vector4 planes[6];  // xyz = inward unit normal, w = plane distance (dot(n, p) - w >= 0 inside)
    u32 instance_count;
    u32 bucket_count;
    u32 pad0;
    u32 pad1;
    Matrice4 prev_view_proj;
    u32 hiz_enabled;
    u32 hiz_slot_offset_floats;
    u32 hiz_width;
    u32 hiz_height;
} GPU_FRUSTUM_UNIFORM;

/** @brief CPU/GPU draw bucket description mapping a mesh/material group to its indirect slot. */
typedef struct GPU_DRAW_BUCKET {
    u32 index_count;
    u32 first_index;
    i32 vertex_offset;
    u32 first_instance;
    u32 max_instances;
} GPU_DRAW_BUCKET;
//END std430 / WGSL 16-byte-aligned structs

//START GPU-driven culling API
/** @brief Packs a CPU Frustum into a 16-byte-aligned GPU_FRUSTUM_UNIFORM. */
YAPI void gpu_driven_frustum_pack(
    const Frustum* frustum,
    u32 instance_count,
    u32 bucket_count,
    GPU_FRUSTUM_UNIFORM* out_uniform);

/** @brief Tests a world-space AABB against a packed GPU_FRUSTUM_UNIFORM (matches frustum_intersects_aabb). */
YAPI b8 gpu_driven_aabb_in_frustum(
    const GPU_FRUSTUM_UNIFORM* frustum,
    Vector3 center,
    Vector3 half_extents);

/**
 * @brief CPU reference implementation matching the future compute-culling shader.
 * Populates per-bucket RHI_DRAW_INDEXED_INDIRECT_COMMAND entries and writes visible
 * instance indices into out_visible_indices[bucket.first_instance + local_slot].
 *
 * @return Total number of visible instances written across all buckets.
 */
YAPI u32 gpu_driven_cull_cpu(
    const GPU_FRUSTUM_UNIFORM* frustum,
    const GPU_INSTANCE_DATA* instances,
    u32 instance_count,
    const GPU_DRAW_BUCKET* buckets,
    u32 bucket_count,
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* out_commands,
    u32* out_visible_indices,
    u32 max_visible_indices);

/** @brief GPU compute frustum culler holding the compiled backend compute pipeline. */
typedef struct GPU_DRIVEN_CULLER {
    RHI_COMPUTE_PIPELINE pipeline;
    b8 initialized;
} GPU_DRIVEN_CULLER;

/** @brief Creates the GPU-driven compute frustum culling pipeline for the active backend. */
YAPI b8 gpu_driven_culler_create(GPU_DRIVEN_CULLER* out_culler);

/** @brief Destroys the GPU-driven compute frustum culling pipeline. */
YAPI void gpu_driven_culler_destroy(GPU_DRIVEN_CULLER* culler);

/**
 * @brief Dispatches the compute frustum culling shader (workgroup size 64).
 * Caller must ensure indirect_buf command headers are reset (instance_count = 0) prior to dispatch.
 */
YAPI b8 gpu_driven_culler_dispatch(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* frustum_ubo,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* buckets_ssbo,
    RENDER_BUFFER* indirect_buf,
    RENDER_BUFFER* visible_indices_ssbo,
    u32 instance_count);

/**
 * @brief Dispatches the compute frustum culling shader using explicit byte offset/size slices per buffer.
 */
YAPI b8 gpu_driven_culler_dispatch_slice(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* frustum_ubo,
    u64 frustum_offset,
    u64 frustum_size,
    RENDER_BUFFER* instances_ssbo,
    u64 instances_offset,
    u64 instances_size,
    RENDER_BUFFER* buckets_ssbo,
    u64 buckets_offset,
    u64 buckets_size,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visible_indices_ssbo,
    u64 visible_offset,
    u64 visible_size,
    RENDER_BUFFER* hiz_ssbo,
    u32 instance_count);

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
