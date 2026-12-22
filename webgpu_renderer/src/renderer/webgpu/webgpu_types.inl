#pragma once
#include "renderer/renderer_types.inl"
#include "defines.h"
#include "data_structures/hashtable.h"
#define WGPU_SHARED_LIBRARY
#ifdef YPLATFORM_WEB
#include "webgpu/webgpu.h"
#else
#include "../thirdparty/wgpu/include/wgpu.h"
#include "../thirdparty/wgpu/include/webgpu.h"
#endif
#include "memory/freelist.h"
#include "core/ystring.h"

// WGPUStringView isn't null-terminated: print it with "%.*s", WGPU_SV_ARGS(view).
static inline int wgpu_string_view_length(WGPUStringView view) {
    if (!view.data) return 0;
    return view.length == WGPU_STRLEN ? (int)string_length(view.data) : (int)view.length;
}
#define WGPU_SV_ARGS(view) wgpu_string_view_length(view), ((view).data ? (view).data : "")

typedef struct WEBGPU_BUFFER {
    WGPUBuffer handle;
    void* mapped_buffer_block;
    u8 map_state; // WGPUBufferMapState
} WEBGPU_BUFFER;
typedef struct WEBGPU_IMAGE {
    WGPUTexture handle;
    WGPUTextureView view;
    u32 width;
    u32 height;
} WEBGPU_IMAGE;

typedef struct WEBGPU_PIPELINE {
    WGPURenderPipeline handle;
    WGPUPipelineLayout layout;
} WEBGPU_PIPELINE;

typedef struct WEBGPU_RENDERPASS {
    WGPURenderPassEncoder handle;
    WGPURenderPassDescriptor descriptor;
    WGPUTextureFormat color_format;

    f32 depth;
    u32 stencil;
} WEBGPU_RENDERPASS;

#define WEBGPU_MATERIAL_SHADER_SAMPLER_COUNT 1
// Max number of material instances
// TODO: make configurable
#define WEBGPU_MAX_MATERIAL_COUNT 1024
// Max number of simultaneously uploaded geometries
// TODO: make configurable
#define WEBGPU_MAX_GEOMETRY_COUNT 4096

/**
 * @brief Internal buffer data for geometry.
 */
typedef struct WEBGPU_GEOMETRY_DATA {
    u32 id;
    u32 generation;
    u32 vertex_count;
    u32 vertex_element_size;
    u64 vertex_buffer_offset;
    u32 index_count;
    u32 index_element_size;
    u64 index_buffer_offset;
} WEBGPU_GEOMETRY_DATA;
// Max number of ui control instances
// TODO: make configurable
#define WEBGPU_MAX_UI_SHADER_COUNT 1024

#define WEBGPU_SHADER_BIND_GROUPS 3
/**
 * @brief Put some hard limits in place for the count of supported textures,
 * attributes, uniforms, etc. This is to maintain memory locality and avoid
 * dynamic allocations.
 */
/** @brief The maximum number of stages (such as vertex, fragment, compute) allowed. */
// Webgpu supports a maximum of 3 stages: vertex, fragment, and compute.
#define WEBGPU_SHADER_MAX_STAGES 3
/** @brief The maximum number of textures allowed at the global level. */
#define WEBGPU_SHADER_MAX_GLOBAL_TEXTURES 31
/** @brief The maximum number of textures allowed at the instance level. */
#define WEBGPU_SHADER_MAX_INSTANCE_TEXTURES 31

#define INSTANCE_BINDINGS_ENTRY_COUNT 1
/** @brief The maximum number of vertex input attributes allowed. */
#define WEBGPU_SHADER_MAX_ATTRIBUTES 16
/**
 * @brief The maximum number of uniforms and samplers allowed at the
 * global, instance and local levels combined. It's probably more than
 * will ever be needed.
 */
#define WEBGPU_SHADER_MAX_UNIFORMS 128

/** @brief The maximum number of bindings per bind set. */
#define WEBGPU_SHADER_MAX_BINDINGS 32


typedef struct WEBGPU_BIND_GROUP_STATE {
    // One per frame
    u8 generations;
    u32 ids;
} WEBGPU_BIND_GROUP_STATE;

#define WEBGPU_MAX_SHADERS 64
#define WEBGPU_INITIAL_GLOBAL_RING_CAPACITY 16
#define WEBGPU_INITIAL_INSTANCE_RING_CAPACITY 4096
#define WEBGPU_MAX_CACHED_SAMPLERS 64

typedef struct WEBGPU_SAMPLER_CACHE_ENTRY {
    WGPUSampler handle;
    WGPUFilterMode min_filter;
    WGPUFilterMode mag_filter;
    WGPUAddressMode repeat_u;
    WGPUAddressMode repeat_v;
    WGPUAddressMode repeat_w;
    u16 max_anisotropy;
} WEBGPU_SAMPLER_CACHE_ENTRY;

/**
 * @brief Represents the state for a descriptor set. This is used to track
 * generations and updates, potentially for optimization via skipping
 * sets which do not need updating.
 */
typedef struct WEBGPU_SHADER_BIND_GROUP_SET_STATE {
    /** @brief The textures bind group for this instance. */
    WGPUBindGroup textures_bind_group;

    /** @brief A bind state per binding, tracking texture id/generation. */
    WEBGPU_BIND_GROUP_STATE bind_group_states[WEBGPU_SHADER_MAX_BINDINGS];
} WEBGPU_SHADER_BIND_GROUP_SET_STATE;

typedef struct WEBGPU_SHADER_INSTANCE_STATE {

    /** @brief The instance id. INVALID_ID if not used. */
    u32 id;
    /** @brief The offset in bytes in the instance uniform buffer. */
    u64 offset;
    /** @brief  A state for the bind set. */
    WEBGPU_SHADER_BIND_GROUP_SET_STATE instance_bind_state;
    /**
     * @brief Instance texture map pointers, which are used during rendering. These
     * are set by calls to set_sampler.
     */
    TEXTURE_MAP** instance_texture_maps;
} WEBGPU_SHADER_INSTANCE_STATE;

/**
 * @brief Configuration for a shader stage, such as vertex or fragment.
 */
typedef struct WEBGPU_SHADER_STAGE_CONFIG {
    /** @brief The shader stage bit flag. */
    WGPUShaderStage stage;
    /** @brief The shader file name. */
    char file_name[255];

} WEBGPU_SHADER_STAGE_CONFIG;

/** @brief Internal shader configuration generated by webgpu_shader_create(). */
typedef struct WEBGPU_SHADER_CONFIG {
    /** @brief The number of shader stages in this shader. */
    u8 stage_count;
    /** @brief  The configuration for every stage of this shader. */
    WEBGPU_SHADER_STAGE_CONFIG stages[WEBGPU_SHADER_MAX_STAGES];
    /**
     * @brief The max number of bind sets that can be allocated from this shader.
     * Should typically be a decently high number.
     */
    u16 max_bind_group_count;

    /**
     * @brief The total number of bind sets configured for this shader.
     * Is 1 if only using global uniforms/samplers; otherwise 2.
     */
    u8 bind_group_count;
    /** @brief bind sets, max of 3. Index 0=global, 1=instance, 2=local */
    WGPUBindGroupLayoutEntry global_bind_group_entries[1];
    WGPUBindGroupLayoutEntry instance_bind_group_entries[INSTANCE_BINDINGS_ENTRY_COUNT];
    WGPUBindGroupLayoutEntry textures_bind_group_entries[WEBGPU_SHADER_MAX_INSTANCE_TEXTURES];
   
    WGPUBindGroupLayoutDescriptor bind_group_layout_desc[WEBGPU_SHADER_BIND_GROUPS];

    /** @brief An array of attribute descriptions for this shader. */
    WGPUVertexAttribute attributes[WEBGPU_SHADER_MAX_ATTRIBUTES];

    /** @brief Face culling mode, provided by the front end. */
    E_FACE_CULL_MODE cull_mode;
} WEBGPU_SHADER_CONFIG;

/**
 * @brief A configuration structure for WebGPU pipelines.
 */
typedef struct WEBGPU_PIPELINE_CONFIG {
    /** @brief The number of bind group. */
    u32 bind_group_layout_count;
    /** @brief An array of bind group. */
    WGPUBindGroupLayout* bind_group_layouts;
    WGPUVertexState* vertex_stage;
    WGPUFragmentState* fragment_stage;
    /** @brief The face cull mode. */
    E_FACE_CULL_MODE cull_mode;
    /** @brief Indicates if this pipeline should use wireframe mode. */
    b8 is_wireframe;
    /** @brief The shader flags used for creating the pipeline. */
    u32 shader_flags;
    /** @brief The number of push constant data ranges. */
    u32 push_constant_range_count;
    /** @brief An array of push constant data ranges. */
    range* push_constant_ranges;
} WEBGPU_PIPELINE_CONFIG;
typedef struct WEBGPU_SHADER {

    /** @brief The shader identifier. */
    u32 id;

    /** @brief Back-pointer to the frontend shader for UBO strides. */
    struct SHADER* frontend_shader;

    /** @brief The configuration of the shader generated by webgpu_create_shader(). */
    WEBGPU_SHADER_CONFIG config;
    WEBGPU_PIPELINE pipeline;
    // shader modules for each stage. (vertex, fragment, compute), or even pointing to the same module
    WGPUShaderModule shader_module[WEBGPU_SHADER_MAX_STAGES];
    /** @brief A pointer to the renderpass to be used with this shader. */
    WEBGPU_RENDERPASS* renderpass;

    // Global uniform ring buffer.
    RENDER_BUFFER global_ubo_buffer;
    WGPUBindGroup global_bind_group;
    u8* cpu_global_shadow;
    u8* cpu_global_ring;
    u32 global_ring_capacity;
    u32 global_ring_cursor;
    b8 global_ring_needs_grow;

    // Instance/local uniform ring buffer.
    RENDER_BUFFER instance_ubo_buffer;
    WGPUBindGroup instance_bind_group;
    u8* cpu_instance_shadow;
    u8* cpu_instance_ring;
    u32 instance_ring_capacity;
    u32 instance_ring_cursor;
    b8 instance_ring_needs_grow;
    b8 instance_draw_dirty;

    WGPUBindGroupLayout bind_group_layouts[WEBGPU_SHADER_BIND_GROUPS];

    /** @brief The instance states for all instances. @todo TODO: make dynamic */
    u32 instance_count;
    WEBGPU_SHADER_INSTANCE_STATE instance_states[WEBGPU_MAX_MATERIAL_COUNT];
    /** @brief The number of global non-sampler uniforms. */
    u8 global_uniform_count;
    /** @brief The number of global sampler uniforms. */
    u8 global_uniform_sampler_count;
    /** @brief The number of instance non-sampler uniforms. */
    u8 instance_uniform_count;
    /** @brief The number of instance sampler uniforms. */
    u8 instance_uniform_sampler_count;
    /** @brief The number of local non-sampler uniforms. */
    u8 local_uniform_count;
} WEBGPU_SHADER;

typedef struct WEBGPU_ADAPTER_REQUEST_DATA {
    WGPUAdapter adapter;
    b8 request_ended;
} WEBGPU_ADAPTER_REQUEST_DATA;

typedef struct WEBGPU_DEVICE_REQUEST_DATA {
    WGPUDevice device;
    b8 request_ended;
    b8 success;
} WEBGPU_DEVICE_REQUEST_DATA;

typedef struct WEBGPU_CONTEXT {
    RENDERER_PLUGIN* plugin;
    // The framebuffer's current width.
    u32 framebuffer_width;

    // The framebuffer's current height.
    u32 framebuffer_height;

    // Current generation of framebuffer size. If it does not match framebuffer_size_last_generation,
    // a new one should be generated.
    u64 framebuffer_size_generation;

    // The generation of the framebuffer when it was last created. Set to framebuffer_size_generation
    // when updated.
    u64 framebuffer_size_last_generation;

    b8 recreating_swapchain;

    b8 render_flag_changed;

    RENDERER_CONFIG_FLAGS flags;

    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WEBGPU_ADAPTER_REQUEST_DATA adapter_request;
    WEBGPU_DEVICE_REQUEST_DATA device_request;
    b8 tried_fallback_adapter;
    b8 supports_present_immediate;
    b8 supports_present_mailbox;
    WGPULimits device_supported_limits;
    WGPUTextureFormat depth_format;
    /** @brief The chosen depth format's number of channels.*/
    u8 depth_channel_count;
    WGPUSurface surface;
    WGPUQueue queue;
    WGPUCommandEncoder encoder;
    struct SHADER* current_shader;

    // The render pass currently being recorded, 0 outside of a pass. Scissor is set on it.
    WGPURenderPassEncoder current_renderpass;
    // Size of the current pass's attachments; scissor rects must stay inside them.
    u32 current_target_width;
    u32 current_target_height;

    WGPUSurfaceTexture current_surface_texture;
    TEXTURE* render_texture;
    TEXTURE* depth_texture;
    WGPUTextureFormat swapchain_format;

    RENDER_BUFFER object_vertex_buffer;
    RENDER_BUFFER object_index_buffer;
    RENDER_BUFFER pick_readback_buffer;

    // TODO: make dynamic
    WEBGPU_GEOMETRY_DATA geometries[WEBGPU_MAX_GEOMETRY_COUNT];

    WEBGPU_SHADER* registered_shaders[WEBGPU_MAX_SHADERS];
    u32 registered_shader_count;

    WEBGPU_SAMPLER_CACHE_ENTRY sampler_cache[WEBGPU_MAX_CACHED_SAMPLERS];
    u32 sampler_cache_count;

    // Per-renderpass state cache (reset at renderpass begin/end).
    WGPURenderPipeline bound_pipeline;
    WGPUBindGroup bound_bind_groups[WEBGPU_SHADER_BIND_GROUPS];
    u32 bound_dynamic_offsets[WEBGPU_SHADER_BIND_GROUPS];
    b8 bound_has_dynamic[WEBGPU_SHADER_BIND_GROUPS];
    WGPUBuffer bound_vertex_buffer;
    u64 bound_vertex_offset;
    WGPUBuffer bound_index_buffer;
    u64 bound_index_offset;
    u32 bound_scissor[4];
    b8 bound_scissor_valid;

    /** @brief Indicates if multi-threading is supported by this device. */
    b8 multithreading_enabled;
} WEBGPU_CONTEXT;
