#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"

//START Typed opaque generational handles.
#define RHI_HANDLE_INVALID_ID 0u
#define RHI_HANDLE_IS_VALID(h) ((h).id != RHI_HANDLE_INVALID_ID)

typedef struct RHI_BUFFER {
    u32 id;
} RHI_BUFFER;

typedef struct RHI_TEXTURE {
    u32 id;
} RHI_TEXTURE;

typedef struct RHI_SAMPLER {
    u32 id;
} RHI_SAMPLER;

typedef struct RHI_BIND_GROUP_LAYOUT {
    u32 id;
} RHI_BIND_GROUP_LAYOUT;

typedef struct RHI_BIND_GROUP {
    u32 id;
} RHI_BIND_GROUP;

typedef struct RHI_SHADER_MODULE {
    u32 id;
} RHI_SHADER_MODULE;

typedef struct RHI_PIPELINE {
    u32 id;
} RHI_PIPELINE;

typedef struct RHI_COMPUTE_PIPELINE {
    u32 id;
} RHI_COMPUTE_PIPELINE;
//END Typed opaque generational handles.

//START Portable GPU enums.
typedef enum E_RHI_FORMAT {
    RHI_FORMAT_UNDEFINED = 0,
    RHI_FORMAT_R8_UNORM,
    RHI_FORMAT_RG8_UNORM,
    RHI_FORMAT_RGBA8_UNORM,
    RHI_FORMAT_BGRA8_UNORM,
    RHI_FORMAT_RGBA8_SRGB,
    RHI_FORMAT_BGRA8_SRGB,
    RHI_FORMAT_D32_FLOAT,
    RHI_FORMAT_D24_UNORM_S8_UINT,
    RHI_FORMAT_D32_FLOAT_S8_UINT,
} E_RHI_FORMAT;

typedef enum E_RHI_RESOURCE_STATE {
    RHI_RESOURCE_STATE_UNDEFINED = 0,
    RHI_RESOURCE_STATE_COMMON,
    RHI_RESOURCE_STATE_SHADER_READ,
    RHI_RESOURCE_STATE_COLOR_ATTACHMENT,
    RHI_RESOURCE_STATE_DEPTH_ATTACHMENT,
    RHI_RESOURCE_STATE_COPY_SRC,
    RHI_RESOURCE_STATE_COPY_DST,
    RHI_RESOURCE_STATE_PRESENT,
} E_RHI_RESOURCE_STATE;

typedef enum E_RHI_LOAD_OP {
    RHI_LOAD_OP_DONT_CARE = 0,
    RHI_LOAD_OP_LOAD,
    RHI_LOAD_OP_CLEAR,
} E_RHI_LOAD_OP;

typedef enum E_RHI_STORE_OP {
    RHI_STORE_OP_DONT_CARE = 0,
    RHI_STORE_OP_STORE,
} E_RHI_STORE_OP;

typedef enum E_RHI_BUFFER_USAGE_BITS {
    RHI_BUFFER_USAGE_NONE = 0x0,
    RHI_BUFFER_USAGE_VERTEX_BIT = 0x1,
    RHI_BUFFER_USAGE_INDEX_BIT = 0x2,
    RHI_BUFFER_USAGE_UNIFORM_BIT = 0x4,
    RHI_BUFFER_USAGE_STORAGE_BIT = 0x8,
    RHI_BUFFER_USAGE_COPY_SRC_BIT = 0x10,
    RHI_BUFFER_USAGE_COPY_DST_BIT = 0x20,
    RHI_BUFFER_USAGE_MAP_READ_BIT = 0x40,
    RHI_BUFFER_USAGE_MAP_WRITE_BIT = 0x80,
} E_RHI_BUFFER_USAGE_BITS;

typedef u32 rhi_buffer_usage_flags;

typedef enum E_RHI_TEXTURE_USAGE_BITS {
    RHI_TEXTURE_USAGE_NONE = 0x0,
    RHI_TEXTURE_USAGE_SAMPLED_BIT = 0x1,
    RHI_TEXTURE_USAGE_COLOR_ATTACHMENT_BIT = 0x2,
    RHI_TEXTURE_USAGE_DEPTH_STENCIL_BIT = 0x4,
    RHI_TEXTURE_USAGE_COPY_SRC_BIT = 0x8,
    RHI_TEXTURE_USAGE_COPY_DST_BIT = 0x10,
    RHI_TEXTURE_USAGE_STORAGE_BIT = 0x20,
} E_RHI_TEXTURE_USAGE_BITS;

typedef u32 rhi_texture_usage_flags;

typedef enum E_RHI_BINDING_TYPE {
    RHI_BINDING_TYPE_UNIFORM_BUFFER = 0,
    RHI_BINDING_TYPE_UNIFORM_BUFFER_DYNAMIC,
    RHI_BINDING_TYPE_STORAGE_BUFFER,
    RHI_BINDING_TYPE_SAMPLER,
    RHI_BINDING_TYPE_TEXTURE_2D,
    RHI_BINDING_TYPE_TEXTURE_CUBE,
    RHI_BINDING_TYPE_COMBINED_IMAGE_SAMPLER,
} E_RHI_BINDING_TYPE;

#define RHI_COMPUTE_MAX_BINDINGS 8

typedef enum E_RHI_COMPUTE_BINDING_TYPE {
    RHI_COMPUTE_BINDING_UNIFORM_BUFFER = 0,
    RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ,
    RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE,
    RHI_COMPUTE_BINDING_SAMPLED_DEPTH_TEXTURE,
} E_RHI_COMPUTE_BINDING_TYPE;

typedef struct RHI_COMPUTE_BINDING_LAYOUT {
    u32 binding;
    E_RHI_COMPUTE_BINDING_TYPE type;
} RHI_COMPUTE_BINDING_LAYOUT;

typedef struct RHI_COMPUTE_PIPELINE_DESC {
    const char* name;
    const char* shader_path_base;
    const char* entry_point;
    u32 binding_count;
    RHI_COMPUTE_BINDING_LAYOUT bindings[RHI_COMPUTE_MAX_BINDINGS];
} RHI_COMPUTE_PIPELINE_DESC;

typedef enum E_RHI_GPU_TYPE {
    RHI_GPU_TYPE_UNKNOWN = 0,
    RHI_GPU_TYPE_INTEGRATED,
    RHI_GPU_TYPE_DISCRETE,
    RHI_GPU_TYPE_VIRTUAL,
    RHI_GPU_TYPE_CPU,
} E_RHI_GPU_TYPE;

typedef enum E_RHI_GPU_PREFERENCE {
    RHI_GPU_PREFERENCE_HIGH_PERFORMANCE = 0,
    RHI_GPU_PREFERENCE_LOW_POWER = 1,
} E_RHI_GPU_PREFERENCE;

typedef enum E_RHI_GPU_TIMING_SCOPE {
    RHI_GPU_TIMING_SCOPE_FRAME = 0,
    RHI_GPU_TIMING_SCOPE_SHADOW,
    RHI_GPU_TIMING_SCOPE_WORLD,
    RHI_GPU_TIMING_SCOPE_POST,
    RHI_GPU_TIMING_SCOPE_UI,
    RHI_GPU_TIMING_SCOPE_COUNT,
} E_RHI_GPU_TIMING_SCOPE;

typedef struct RHI_GPU_FRAME_TIMINGS {
    f64 frame_ms;
    f64 shadow_ms;
    f64 world_ms;
    f64 post_ms;
    f64 ui_ms;
    b8 valid;
} RHI_GPU_FRAME_TIMINGS;

/** @brief Where the read of a single pixel is. */
typedef enum E_RHI_PIXEL_READ {
    RHI_PIXEL_READ_NONE,     // nothing was asked for, or it was already handed out
    RHI_PIXEL_READ_WAITING,  // the GPU isn't done yet
    RHI_PIXEL_READ_READY,
} E_RHI_PIXEL_READ;

typedef struct RHI_VRAM_BUDGET {
    u64 usage_bytes;
    u64 budget_bytes;
    u64 total_local_bytes;
    b8 valid;
} RHI_VRAM_BUDGET;
//END Portable GPU enums.

//START Backend capabilities and descriptors.
typedef struct RHI_CAPABILITIES {
    u32 min_uniform_buffer_offset_alignment;
    u32 max_push_constant_size;
    u32 max_bind_groups;
    u64 max_storage_buffer_size;  // the largest buffer that a shader can read as a whole
    f32 max_sampler_anisotropy;
    b8 supports_push_constants;
    b8 supports_dynamic_rendering;
    b8 supports_sync2;
    b8 supports_anisotropy;
    b8 supports_bindless;
    b8 supports_multi_draw_indirect;
    b8 prefers_single_draws;  // multi-draw works, but its pixel shader is slower: headsets with an Adreno GPU, such as the Quest
    b8 supports_draw_indirect_count;
    b8 supports_xr_foveation;  // RENDERER_GRAPHICS_SETTINGS.xr_foveation has an effect
    b8 supports_timestamp_queries;
    b8 supports_bc7;   // TEXTURE_FORMAT_BC7: PCs
    b8 supports_astc;  // TEXTURE_FORMAT_ASTC_4X4: phones and headsets
    char device_name[128];
    E_RHI_GPU_TYPE device_type;
    u32 hardware_gpu_count;
} RHI_CAPABILITIES;

typedef struct RHI_SAMPLER_DESC {
    E_TEXTURE_FILTER min_filter;
    E_TEXTURE_FILTER mag_filter;
    E_TEXTURE_REPEAT repeat_u;
    E_TEXTURE_REPEAT repeat_v;
    E_TEXTURE_REPEAT repeat_w;
    f32 max_anisotropy;
} RHI_SAMPLER_DESC;

typedef struct RHI_BUFFER_DESC {
    u64 size;
    rhi_buffer_usage_flags usage;
    b8 host_visible;
    const char* debug_name;
} RHI_BUFFER_DESC;

typedef struct RHI_TEXTURE_DESC {
    E_TEXTURE_TYPE type;
    E_RHI_FORMAT format;
    u32 width;
    u32 height;
    u32 mip_levels;
    rhi_texture_usage_flags usage;
    const char* debug_name;
} RHI_TEXTURE_DESC;

typedef struct RHI_RENDER_PASS_COLOR_ATTACHMENT {
    RHI_TEXTURE texture;
    E_RHI_LOAD_OP load_op;
    E_RHI_STORE_OP store_op;
    Vector4 clear_color;
} RHI_RENDER_PASS_COLOR_ATTACHMENT;

typedef struct RHI_RENDER_PASS_DEPTH_ATTACHMENT {
    RHI_TEXTURE texture;
    E_RHI_LOAD_OP depth_load_op;
    E_RHI_STORE_OP depth_store_op;
    f32 depth_clear_value;
    E_RHI_LOAD_OP stencil_load_op;
    E_RHI_STORE_OP stencil_store_op;
    u32 stencil_clear_value;
    b8 read_only;
} RHI_RENDER_PASS_DEPTH_ATTACHMENT;

typedef struct RHI_RENDER_PASS_DESC {
    const RHI_RENDER_PASS_COLOR_ATTACHMENT* color_attachments;
    u32 color_attachment_count;
    const RHI_RENDER_PASS_DEPTH_ATTACHMENT* depth_attachment;
    Vector4 render_area;
    const char* debug_name;
} RHI_RENDER_PASS_DESC;

typedef struct RENDERER_FRAME_STATS {
    u32 render_passes;
    u32 draw_calls;
    u32 indexed_draw_calls;
    u64 triangles;
    u32 shader_binds;
    u32 shader_global_applies;
    u32 shader_instance_applies;
    u32 uniform_sets;
    u32 viewport_sets;
    u32 scissor_sets;
    u32 texture_transitions;
    u32 object_updates;  // world objects uploaded to the GPU, 0 when nothing in the scene changed
    u32 shadow_draws;    // how many shadow cascades were drawn, 0 when those from earlier frames still fit
    f64 cpu_frame_begin_ms;
    f64 cpu_render_views_ms;
    f64 cpu_frame_end_ms;
    f64 cpu_total_render_ms;
    f64 gpu_frame_ms;
    f64 gpu_shadow_ms;
    f64 gpu_world_ms;
    f64 gpu_post_ms;
    f64 gpu_ui_ms;
    b8 gpu_timing_valid;
} RENDERER_FRAME_STATS;
//END Backend capabilities and descriptors.
