#pragma once

#include "platform/platform_window.h"
#include "defines.h"
#include "core/asserts.h"
#include "core/logger.h"
#include "renderer/shader_cache.h"
#include "systems/job_system.h"
#include "renderer/renderer_types.inl"
#include "memory/freelist.h"
#include "data_structures/hashtable.h"

#include "../thirdparty/volk/volk.h"

// Checks the given expression's return value against VK_SUCCESS.
#define VK_CHECK(expr)                                                                        \
    {                                                                                         \
        VkResult vk_check_result = (expr);                                                    \
        if (vk_check_result != VK_SUCCESS) {                                                  \
            PRINT_ERROR("Vulkan call failed with result %d: %s", (int)vk_check_result, #expr); \
        }                                                                                     \
        YASSERT(vk_check_result == VK_SUCCESS);                                               \
    }

// Max number of swapchain images, sizes the per-image arrays below.
// Desktop drivers usually give 3, some Android drivers create 10 or more.
#define VULKAN_MAX_SWAPCHAIN_IMAGES 16
// Max number of frames recorded on the CPU while the GPU is still busy with previous ones.
#define VULKAN_MAX_FRAMES_IN_FLIGHT 2

typedef struct VULKAN_BUFFER {
    VkBuffer handle;
    VkBufferUsageFlagBits usage;
    b8 is_locked;
    VkDeviceMemory memory;
    /** @brief The memory requirements for this buffer. */
    VkMemoryRequirements memory_requirements;
    i32 memory_index;
    u32 memory_property_flags;
} VULKAN_BUFFER;
typedef struct VULKAN_SWAPCHAIN_SUPPORT_INFO {
    VkSurfaceCapabilitiesKHR capabilities;
    u32 format_count;
    VkSurfaceFormatKHR* formats;
    u32 present_mode_count;
    VkPresentModeKHR* present_modes;
} VULKAN_SWAPCHAIN_SUPPORT_INFO;

typedef struct VULKAN_DEVICE {
    VkPhysicalDevice physical_device;
    VkDevice logical_device;
    VULKAN_SWAPCHAIN_SUPPORT_INFO swapchain_support;
    i32 graphics_queue_index;
    i32 present_queue_index;
    i32 transfer_queue_index;

    VkQueue graphics_queue;
    VkQueue present_queue;
    VkQueue transfer_queue;

    VkCommandPool graphics_command_pool;

    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceFeatures features;
    VkPhysicalDeviceMemoryProperties memory;
    b8 supports_device_local_host_visible;
    b8 supports_dynamic_rendering;
    b8 supports_sync2;
    b8 supports_multi_draw_indirect;
    b8 supports_draw_indirect_count;
    b8 supports_bindless;
    b8 supports_timestamps;
    b8 supports_memory_budget;
    /** @brief A density map can lower the detail of a normal image at its edge. Only asked for in XR. */
    b8 supports_density_map;
    u32 hardware_gpu_count;

    VkFormat depth_format;
    /** @brief The chosen depth format's number of channels.*/
    u8 depth_channel_count;
} VULKAN_DEVICE;

typedef struct VULKAN_IMAGE {
    VkImage handle;
    VkDeviceMemory memory;
    VkImageView view;
    /** @brief One view per layer to draw to, for a TEXTURE_TYPE_2D_ARRAY. */
    VkImageView layer_views[TEXTURE_MAX_LAYERS];
    /** @brief The GPU memory requirements for this image. */
    VkMemoryRequirements memory_requirements;
    /** @brief Memory property flags */
    VkMemoryPropertyFlags memory_flags;
    u32 width;
    u32 height;
    /** @brief 0 means the same as 1, as for images that belong to a swapchain. */
    u32 mip_levels;
    /** @brief 0 means the same as 1, as for images that belong to a swapchain. */
    u32 layer_count;
    /** @brief No other image ever has the same. Handles, and the IDs and generations of textures, come again. */
    u32 serial;
} VULKAN_IMAGE;

typedef enum VULKAN_RENDER_PASS_STATE {
    READY,
    RECORDING,
    IN_RENDER_PASS,
    RECORDING_ENDED,
    SUBMITTED,
    NOT_ALLOCATED
} VULKAN_RENDER_PASS_STATE;

#define VULKAN_MAX_COLOR_ATTACHMENTS 8

typedef struct VULKAN_RENDERPASS {
    VkRenderPass handle;

    f32 depth;
    u32 stencil;

    VULKAN_RENDER_PASS_STATE state;

    // Multiview: a bit for each layer that every draw call goes to, 0b11 for both XR eyes. 0: just the attachment.
    u32 view_mask;
    // Less detail at the edge of view: the headset's density map can be used in it, see vulkan_xr_foveation_view_get.
    b8 is_foveated;

    //START Dynamic rendering metadata.
    u32 color_attachment_count;
    VkFormat color_attachment_formats[VULKAN_MAX_COLOR_ATTACHMENTS];
    b8 has_depth_attachment;
    VkFormat depth_attachment_format;
    b8 present_after;
    RENDER_TARGET* active_target;
    //END Dynamic rendering metadata.
} VULKAN_RENDERPASS;

typedef struct VULKAN_SWAPCHAIN {
    VkSurfaceFormatKHR image_format;
    u8 max_frames_in_flight;
    VkSwapchainKHR handle;
    /** @brief Indicates various flags used for swapchain instantiation. */
    RENDERER_CONFIG_FLAGS flags;
    u32 image_count;
    /** @brief An array of render targets, which contain swapchain images. */
    TEXTURE* render_textures;

    /** @brief An array of depth textures, one per frame. */
    TEXTURE* depth_textures;

    /** 
     * @brief Render targets used for on-screen rendering, one per frame. 
     * The images contained in these are created and owned by the swapchain.
     * */
    RENDER_TARGET render_targets[VULKAN_MAX_SWAPCHAIN_IMAGES];
} VULKAN_SWAPCHAIN;

typedef enum VULKAN_COMMAND_BUFFER_STATE {
    COMMAND_BUFFER_STATE_READY,
    COMMAND_BUFFER_STATE_RECORDING,
    COMMAND_BUFFER_STATE_IN_RENDER_PASS,
    COMMAND_BUFFER_STATE_RECORDING_ENDED,
    COMMAND_BUFFER_STATE_SUBMITTED,
    COMMAND_BUFFER_STATE_NOT_ALLOCATED
} VULKAN_COMMAND_BUFFER_STATE;

typedef struct VULKAN_COMMAND_BUFFER {
    VkCommandBuffer handle;

    // Command buffer state.
    VULKAN_COMMAND_BUFFER_STATE state;
} VULKAN_COMMAND_BUFFER;
typedef struct VULKAN_SHADER_STAGE {
    VkShaderModuleCreateInfo create_info;
    VkShaderModule handle;
    VkPipelineShaderStageCreateInfo shader_stage_create_info;
} VULKAN_SHADER_STAGE;

typedef struct VULKAN_PIPELINE {
    VkPipeline handle;
    VkPipelineLayout pipeline_layout;
} VULKAN_PIPELINE;
// Max number of material instances
// TODO: make configurable
#define VULKAN_MAX_MATERIAL_COUNT 1024
/*
 * @brief Max number of UI control instances
 * @todo TODO: make configurable
 */
#define VULKAN_MAX_UI_COUNT 1024
/**
 * @brief Put some hard limits in place for the count of supported textures,
 * attributes, uniforms, etc. This is to maintain memory locality and avoid
 * dynamic allocations.
 */
/** @brief The maximum number of stages (such as vertex, fragment, compute, etc.) allowed. */
#define VULKAN_SHADER_MAX_STAGES 8
/** @brief The maximum number of textures allowed at the global level. */
#define VULKAN_SHADER_MAX_GLOBAL_TEXTURES 31
/** @brief The maximum number of textures allowed at the instance level. */
#define VULKAN_SHADER_MAX_INSTANCE_TEXTURES 31
/** @brief The maximum number of vertex input attributes allowed. */
#define VULKAN_SHADER_MAX_ATTRIBUTES 16
/**
 * @brief The maximum number of uniforms and samplers allowed at the
 * global, instance and local levels combined. It's probably more than
 * will ever be needed.
 */
#define VULKAN_SHADER_MAX_UNIFORMS 128

/** @brief The maximum number of bindings per descriptor set. */
// The uniforms and 8 textures of a material.
#define VULKAN_SHADER_MAX_BINDINGS 10
/** @brief The maximum number of push constant ranges for a shader. */
#define VULKAN_SHADER_MAX_PUSH_CONST_RANGES 32

/**
 * @brief Configuration for a shader stage, such as vertex or fragment.
 */
typedef struct VULKAN_SHADER_STAGE_CONFIG {
    /** @brief The shader stage bit flag. */
    VkShaderStageFlagBits stage;
    /** @brief The shader file name. */
    char file_name[255];

} VULKAN_SHADER_STAGE_CONFIG;

/**
 * @brief The configuration for a descriptor set.
 */
typedef struct VULKAN_DESCRIPTOR_SET_CONFIG {
    /** @brief The number of bindings in this set. */
    u8 binding_count;
    /** @brief An array of binding layouts for this set. */
    VkDescriptorSetLayoutBinding bindings[VULKAN_SHADER_MAX_BINDINGS];
    /** @brief The index of the sampler binding. */
    u8 sampler_binding_index;
} VULKAN_DESCRIPTOR_SET_CONFIG;

/** @brief Internal shader configuration generated by vulkan_shader_create(). */
typedef struct VULKAN_SHADER_CONFIG {
    /** @brief The number of shader stages in this shader. */
    u8 stage_count;
    /** @brief  The configuration for every stage of this shader. */
    VULKAN_SHADER_STAGE_CONFIG stages[VULKAN_SHADER_MAX_STAGES];
    /** @brief An array of descriptor pool sizes. */
    VkDescriptorPoolSize pool_sizes[3];
    /** @brief Where light_grid is in the global set, or INVALID_ID. */
    u32 light_grid_binding;
    /**
     * @brief The max number of descriptor sets that can be allocated from this shader.
     * Should typically be a decently high number.
     */
    u16 max_descriptor_set_count;

    /**
     * @brief The total number of descriptor sets configured for this shader.
     * Is 1 if only using global uniforms/samplers; otherwise 2.
     */
    u8 descriptor_set_count;
    /** @brief Descriptor sets, max of 2. Index 0=global, 1=instance */
    VULKAN_DESCRIPTOR_SET_CONFIG descriptor_sets[2];

    /** @brief An array of attribute descriptions for this shader. */
    VkVertexInputAttributeDescription attributes[VULKAN_SHADER_MAX_ATTRIBUTES];

    /** @brief Face culling mode, provided by the front end. */
    E_FACE_CULL_MODE cull_mode;

    /** @brief SHADER_CONFIG.defines. */
    char defines[64];

} VULKAN_SHADER_CONFIG;

/**
 * @brief Represents a state for a given descriptor. This is used
 * to determine when a descriptor needs updating. There is a state
 * per swapchain image.
 */
typedef struct VULKAN_DESCRIPTOR_STATE {
    /** @brief The descriptor generation, per frame. */
    u8 generations[VULKAN_MAX_SWAPCHAIN_IMAGES];
    /** @brief The identifier, per frame. Typically used for texture ids. */
    u32 ids[VULKAN_MAX_SWAPCHAIN_IMAGES];
} VULKAN_DESCRIPTOR_STATE;

/**
 * @brief Represents the state for a descriptor set. This is used to track
 * generations and updates, potentially for optimization via skipping
 * sets which do not need updating.
 */
typedef struct VULKAN_SHADER_DESCRIPTOR_SET_STATE {
    /** @brief The descriptor sets for this instance, one per frame. */
    VkDescriptorSet descriptor_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];

    /** @brief A descriptor state per descriptor, which in turn handles frames. Count is managed in shader config. */
    VULKAN_DESCRIPTOR_STATE descriptor_states[VULKAN_SHADER_MAX_BINDINGS];
} VULKAN_SHADER_DESCRIPTOR_SET_STATE;

typedef struct VULKAN_SAMPLER_DESCRIPTOR_STATE {
    u32 image_serials[VULKAN_MAX_SWAPCHAIN_IMAGES];
    u32 sampler_ids[VULKAN_MAX_SWAPCHAIN_IMAGES];
} VULKAN_SAMPLER_DESCRIPTOR_STATE;

/**
 * @brief The instance-level state for a shader.
 */
typedef struct VULKAN_SHADER_INSTANCE_STATE {
    /** @brief The instance id. INVALID_ID if not used. */
    u32 id;
    /** @brief The offset in bytes in the instance uniform buffer. */
    u64 offset;
    /** @brief  A state for the descriptor set. */
    VULKAN_SHADER_DESCRIPTOR_SET_STATE descriptor_set_state;
    /**
     * @brief Instance texture map pointers, which are used during rendering. These
     * are set by calls to set_sampler.
     */
    TEXTURE_MAP** instance_texture_maps;
    /** @brief Per-sampler cached texture/sampler identities per swapchain image. */
    VULKAN_SAMPLER_DESCRIPTOR_STATE* sampler_states;
} VULKAN_SHADER_INSTANCE_STATE;

/**
 * @brief A configuration structure for Vulkan pipelines.
 */
typedef struct VULKAN_PIPELINE_CONFIG {
    /** @brief A pointer to the renderpass to associate with the pipeline. */
    VULKAN_RENDERPASS* renderpass;
    /** @brief The stride of the vertex data to be used (ex: sizeof(vertex_3d)) */
    u32 stride;
    /** @brief The number of attributes. */
    u32 attribute_count;
    /** @brief An array of attributes. */
    VkVertexInputAttributeDescription* attributes;
    /** @brief The number of descriptor set layouts. */
    u32 descriptor_set_layout_count;
    /** @brief An array of descriptor set layouts. */
    VkDescriptorSetLayout* descriptor_set_layouts;
    /** @brief The number of stages (vertex, fragment, etc). */
    u32 stage_count;
    /** @brief An VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BITarray of stages. */
    VkPipelineShaderStageCreateInfo* stages;
    /** @brief The initial viewport configuration. */
    VkViewport viewport;
    /** @brief The initial scissor configuration. */
    VkRect2D scissor;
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
} VULKAN_PIPELINE_CONFIG;

/**
 * @brief Represents a generic Vulkan shader. This uses a set of inputs
 * and parameters, as well as the shader programs contained in SPIR-V
 * files to construct a shader for use in rendering.
 */
typedef struct VULKAN_SHADER {
    /** @brief The block of memory mapped to the uniform buffer. */
    void* mapped_uniform_buffer_block;

    /** @brief The shader identifier. */
    u32 id;

    /** @brief The configuration of the shader generated by vulkan_create_shader(). */
    VULKAN_SHADER_CONFIG config;

    /** @brief A pointer to the renderpass to be used with this shader. */
    VULKAN_RENDERPASS* renderpass;

    /** @brief An array of stages (such as vertex and fragment) for this shader. Count is located in config.*/
    VULKAN_SHADER_STAGE stages[VULKAN_SHADER_MAX_STAGES];

    /** @brief The descriptor pool used for this shader. */
    VkDescriptorPool descriptor_pool;

    /** @brief Descriptor set layouts, max of 2. Index 0=global, 1=instance. */
    VkDescriptorSetLayout descriptor_set_layouts[2];
    /** @brief Global descriptor sets, one per frame. */
    VkDescriptorSet global_descriptor_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    /** @brief Per-sampler cached texture/sampler identities for global samplers, per swapchain image. */
    VULKAN_SAMPLER_DESCRIPTOR_STATE* global_sampler_states;
    /** @brief Offset of the global UBO in the uniform buffer, one per swapchain image. */
    u64 global_ubo_offsets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    /** @brief The uniform buffer used by this shader. */
    RENDER_BUFFER uniform_buffer;

    /** @brief The pipeline associated with this shader. */
    VULKAN_PIPELINE pipeline;
    /** @brief Those of its other variants, by E_SHADER_VARIANT bits. Made on first use. [0] is not used. */
    VULKAN_PIPELINE variants[SHADER_VARIANT_COUNT];
    b8 variant_failed[SHADER_VARIANT_COUNT];

    /** @brief The instance states for all instances. @todo TODO: make dynamic */
    u32 instance_count;
    VULKAN_SHADER_INSTANCE_STATE instance_states[VULKAN_MAX_MATERIAL_COUNT];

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

} VULKAN_SHADER;

#define VULKAN_MAX_SAMPLERS 64
#define VULKAN_MAX_COMPUTE_PIPELINES 16

typedef struct VULKAN_COMPUTE_PIPELINE {
    VkPipeline pipeline;
    VkPipelineLayout pipeline_layout;
    VkDescriptorSetLayout descriptor_set_layout;
    VkDescriptorPool descriptor_pool;
    VkDescriptorSet descriptor_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    u32 binding_count;
    RHI_COMPUTE_BINDING_LAYOUT bindings[RHI_COMPUTE_MAX_BINDINGS];
    b8 in_use;
} VULKAN_COMPUTE_PIPELINE;

#define VULKAN_TIMESTAMP_QUERIES_PER_FRAME (RHI_GPU_TIMING_SCOPE_COUNT * 2)

// One per frame in flight, plus the one being recorded.
#define VULKAN_UPLOAD_BATCH_COUNT (VULKAN_MAX_FRAMES_IN_FLIGHT + 1)
#define VULKAN_UPLOAD_MAX_REGIONS 32

/** @brief The bytes an upload writes. */
typedef struct VULKAN_UPLOAD_REGION {
    VkBuffer buffer;
    u64 start;
    u64 end;
} VULKAN_UPLOAD_REGION;

/** @brief Buffer copies that are submitted together, and the staging memory they read. */
typedef struct VULKAN_UPLOAD_BATCH {
    VkBuffer buffer;
    VkDeviceMemory memory;
    u64 memory_size;
    u8* mapped;
    u64 capacity;
    u64 used;
    VULKAN_COMMAND_BUFFER command_buffer;
    VkFence fence;
    b8 recording;
    b8 submitted;
    // Written since the last barrier.
    u32 region_count;
    VULKAN_UPLOAD_REGION regions[VULKAN_UPLOAD_MAX_REGIONS];
} VULKAN_UPLOAD_BATCH;

typedef struct VULKAN_UPLOADS {
    VULKAN_UPLOAD_BATCH batches[VULKAN_UPLOAD_BATCH_COUNT];
    u32 current;
} VULKAN_UPLOADS;

// Images and framebuffers that frames on their way may still use. A camera texture that changes its size retires a dozen.
typedef struct VULKAN_RETIRED {
    VULKAN_IMAGE image;         // or nothing
    VkFramebuffer framebuffer;  // or 0
    u64 submission;             // the last one that can use it
} VULKAN_RETIRED;

// What was made of shaders, now and in earlier starts. See vulkan_shader_cache.h.
typedef struct VULKAN_SHADER_CACHE {
    // For all pipelines. May be 0.
    VkPipelineCache pipelines;
    SHADER_CACHE_DEVICE device;
    // What is in the file.
    CONTENT_HASH kept;
    u64 loaded_size;
    // A job that writes the file.
    YJOB_COUNTER saving;
    f64 last_change;
    b8 has_changed;
    b8 has_new_spirv;
    // Since the start.
    u32 spirv_made, spirv_loaded, pipelines_made;
    f64 spirv_seconds, pipeline_seconds;
} VULKAN_SHADER_CACHE;

typedef struct VULKAN_CONTEXT {
    VULKAN_SHADER_CACHE shader_cache;

    // The framebuffer's current width.
    u32 framebuffer_width;

    // The framebuffer's current height.
    u32 framebuffer_height;

    // Whether the images of the window or headset can be copied, for renderer_picture_save().
    b8 can_copy_pictures;

    // Current generation of framebuffer size. If it does not match framebuffer_size_last_generation,
    // a new one should be generated.
    u64 framebuffer_size_generation;

    // The generation of the framebuffer when it was last created. Set to framebuffer_size_generation
    // when updated.
    u64 framebuffer_size_last_generation;
    // Counts created depth attachments, so that shaders that read them notice new ones.
    u32 depth_texture_generation;

    /** @brief The viewport rectangle. */
    Vector4 viewport_rect;

    /** @brief The scissor rectangle. */
    Vector4 scissor_rect;

    VkInstance instance;
    VkAllocationCallbacks* allocator;
    VkSurfaceKHR surface;
    VULKAN_DEVICE device;

    VULKAN_SWAPCHAIN swapchain;

    /** @brief Whether this frame draws into an image of the main window. */
    b8 has_window_image;
    /** @brief The other windows by their index (vulkan_window.h), 0: nothing was drawn into it yet. */
    struct VULKAN_WINDOW* windows[PLATFORM_WINDOWS_MAX];

    // darray
    VULKAN_COMMAND_BUFFER* graphics_command_buffers;

    // darray
    VkSemaphore* image_available_semaphores;

    // darray, one per swapchain image, because presenting an image waits for it
    VkSemaphore* queue_complete_semaphores;

    u32 in_flight_fence_count;
    VkFence in_flight_fences[VULKAN_MAX_FRAMES_IN_FLIGHT];

    // Holds pointers to fences which exist and are owned elsewhere, one per frame.
    VkFence images_in_flight[VULKAN_MAX_SWAPCHAIN_IMAGES];

    /** @brief The swapchain image (or XR eye image slot) being rendered to; also indexes per-image resources. */
    u32 image_index;
    u32 current_frame;
    /** @brief Frames given to the GPU so far. */
    u64 submission_count;
    VULKAN_RETIRED* retired;
    u32 retired_count, retired_capacity;
    /** @brief The command buffer recorded this frame: the image index, or the frame in flight in XR (where all eyes share one). */
    u32 command_buffer_index;
    /** @brief The Vulkan 1.x minor version in use (instance and device), shaders target it. */
    u32 api_version_minor;

    b8 recreating_swapchain;

    b8 render_flag_changed;

    /** @brief Render targets used for world rendering. @note One per frame. */
    RENDER_TARGET world_render_targets[VULKAN_MAX_SWAPCHAIN_IMAGES];

    /** @brief Indicates if multi-threading is supported by this device. */
    b8 multithreading_enabled;

    /** @brief Uploads to device memory that are submitted together with the frame. */
    VULKAN_UPLOADS uploads;

    /** @brief Pool of GPU samplers indexed by RHI_SAMPLER.id - 1. */
    VkSampler samplers[VULKAN_MAX_SAMPLERS];

    /** @brief Pool of compute pipelines indexed by RHI_COMPUTE_PIPELINE.id - 1. */
    VULKAN_COMPUTE_PIPELINE compute_pipelines[VULKAN_MAX_COMPUTE_PIPELINES];
    /** @brief Lazy nearest/clamp sampler used when compute shaders sample depth textures. */
    VkSampler compute_point_sampler;

    /** @brief Optional bindless Multi-Draw Indirect world rendering state (VULKAN_MDI_STATE*). */
    void* mdi_state;

    //START Per-pass bound state cache.
    VkPipeline bound_pipeline;
    VkPipelineLayout bound_pipeline_layout;
    VkDescriptorSet bound_descriptor_sets[2];
    VkBuffer bound_vertex_buffer;
    u64 bound_vertex_offset;
    VkBuffer bound_index_buffer;
    u64 bound_index_offset;
    //END Per-pass bound state cache.

    //START The pixel that is read without waiting (picking).
    /** @brief A RENDER_LIGHT_GRID for each swapchain image, see vulkan_light_grid.h. */
    RENDER_BUFFER light_grid_buffer;
    /** @brief The values of all materials for each swapchain image, see vulkan_materials.h, and how new each copy is. */
    RENDER_BUFFER materials_buffer;
    u64 materials_revisions[VULKAN_MAX_SWAPCHAIN_IMAGES];
    RENDER_BUFFER pick_readback_buffer;
    b8 pick_readback_buffer_created;
    b8 pixel_read_pending;
    u32 pixel_read_slot;    // the frame in flight that copies it
    u64 pixel_read_frame;   // the same as a frame number, which its slot's fence says nothing about until it was submitted
    //END The pixel that is read without waiting.

    //START GPU timestamps, see vulkan_timing.h.
    VkQueryPool timestamp_query_pool;
    u32 timestamp_started_mask[VULKAN_MAX_FRAMES_IN_FLIGHT];
    u32 timestamp_written_mask[VULKAN_MAX_FRAMES_IN_FLIGHT];
    RHI_GPU_FRAME_TIMINGS last_gpu_timings;
    //END GPU timestamps.

    i32 (*find_memory_index)(struct VULKAN_CONTEXT* context, u32 type_filter, u32 property_flags);

#if defined(_DEBUG)
    VkDebugUtilsMessengerEXT debug_messenger;
#endif
} VULKAN_CONTEXT;
