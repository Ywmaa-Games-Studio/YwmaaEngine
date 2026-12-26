#include "vulkan_backend.h"
#include <stdint.h>
#include <stdio.h>
#include "vulkan_types.inl"
#include "platform/vulkan_platform.h"
#include "vulkan_device.h"
#include "vulkan_swapchain.h"
#include "vulkan_window.h"
#include "vulkan_command_buffer.h"
#include "vulkan_utils.h"
#include "vulkan_image.h"
#include "vulkan_pipeline.h"
#include "vulkan_mdi.h"
#include "vulkan_light_grid.h"
#include "vulkan_materials.h"
#include "vulkan_timing.h"
#include "vulkan_xr.h"
#include "vulkan_upload.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "core/ymemory.h"
#include "core/event.h"

#include "data_structures/darray.h"

#include "math/math_types.h"

#include "renderer/renderer_frontend.h"
#include "resources/image_mips.h"

#include "platform/platform.h"

#include "systems/shader_system.h"
#include "systems/material_system.h"
#include "systems/texture_system.h"
#include "systems/resource_system.h"

// NOTE: If wanting to trace allocations, uncomment this.
// #ifndef YVULKAN_ALLOCATOR_TRACE
// #define YVULKAN_ALLOCATOR_TRACE 1
// #endif

// NOTE: Set to 1 to route the driver's own allocations through the engine allocator (to track them in the
// memory stats). Off by default: Adreno drivers (e.g. Meta Quest) fail to create pipelines with it
// (VK_ERROR_UNKNOWN), and drivers are best at managing their own memory.
#ifndef YVULKAN_USE_CUSTOM_ALLOCATOR
#define YVULKAN_USE_CUSTOM_ALLOCATOR 0
#endif


// Since these are just for clean code, I put/declare them in .c file
b8 vulkan_setup_extensions(VkInstanceCreateInfo* create_info);
b8 vulkan_setup_validation_layers(VkInstanceCreateInfo* create_info);
void vulkan_setup_debugger(VULKAN_CONTEXT* context);

// Set by vulkan_setup_validation_layers. Debug utils are only enabled along with validation.
static b8 validation_enabled = false;

VKAPI_ATTR VkBool32 VKAPI_CALL vk_debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT message_severity,
    VkDebugUtilsMessageTypeFlagsEXT message_types,
    const VkDebugUtilsMessengerCallbackDataEXT* callback_data,
    void* user_data);

static b8 vulkan_use_dynamic_rendering(const VULKAN_CONTEXT* context) {
    return context && context->device.supports_dynamic_rendering && (vkCmdBeginRendering || vkCmdBeginRenderingKHR);
}

static void vulkan_pass_state_reset(VULKAN_CONTEXT* context) {
    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    context->bound_vertex_buffer = VK_NULL_HANDLE;
    context->bound_vertex_offset = 0;
    context->bound_index_buffer = VK_NULL_HANDLE;
    context->bound_index_offset = 0;
}

static VkSampler vulkan_sampler_get(VULKAN_CONTEXT* context, RHI_SAMPLER sampler) {
    if (!context || sampler.id == RHI_HANDLE_INVALID_ID || sampler.id > VULKAN_MAX_SAMPLERS) {
        return VK_NULL_HANDLE;
    }
    return context->samplers[sampler.id - 1];
}

static i32 find_memory_index(VULKAN_CONTEXT* context, u32 type_filter, u32 property_flags);

static void create_command_buffers(VULKAN_CONTEXT* context);
static b8 recreate_swapchain(VULKAN_CONTEXT* context);
static b8 vulkan_create_shader_module(VULKAN_CONTEXT* context, SHADER* shader, VULKAN_SHADER_STAGE_CONFIG config, u32 variant, VULKAN_SHADER_STAGE* shader_stage);
static b8 vulkan_buffer_copy_range_internal(VULKAN_CONTEXT* context, VkBuffer source, u64 source_offset, VkBuffer dest, u64 dest_offset, u64 size);

#if YVULKAN_USE_CUSTOM_ALLOCATOR == 1
/**
 * @brief Implementation of PFN_vkAllocationFunction.
 * @link https://www.khronos.org/registry/vulkan/specs/1.3-extensions/man/html/PFN_vkAllocationFunction.html
 *
 * @param user_data User data specified in the allocator by the application.
 * @param size The size in bytes of the requested allocation.
 * @param alignment The requested alignment of the allocation in bytes. Must be a power of two.
 * @param allocationScope The allocation scope and lifetime.
 * @return A memory block if successful; otherwise 0.
 */
void* vulkan_alloc_allocation(void* user_data, size_t size, size_t alignment, VkSystemAllocationScope allocation_scope) {
    // Null MUST be returned if this fails.
    if (size == 0) {
        return 0;
    }

    void* result = yallocate_aligned(size, (u16)alignment, MEMORY_TAG_VULKAN);
#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("Allocated block %p. Size=%llu, Alignment=%llu", result, size, alignment);
#endif
    return result;
}

/**
 * @brief Implementation of PFN_vkFreeFunction.
 * @link https://www.khronos.org/registry/vulkan/specs/1.3-extensions/man/html/PFN_vkFreeFunction.html
 *
 * @param user_data User data specified in the allocator by the application.
 * @param memory The allocation to be freed.
 */
void vulkan_alloc_free(void* user_data, void* memory) {
    if (!memory) {
#ifdef YVULKAN_ALLOCATOR_TRACE
        PRINT_TRACE("Block is null, nothing to free: %p", memory);
#endif
        return;
    }

#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("Attempting to free block %p...", memory);
#endif
#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("Block %p found with size/alignment: %llu/%u. Freeing aligned block...", memory, size, alignment);
#endif
    yfree(memory);
}

/**
 * @brief Implementation of PFN_vkReallocationFunction.
 * @link https://www.khronos.org/registry/vulkan/specs/1.3-extensions/man/html/PFN_vkReallocationFunction.html
 *
 * @param user_data User data specified in the allocator by the application.
 * @param original Either NULL or a pointer previously returned by vulkan_alloc_allocation.
 * @param size The size in bytes of the requested allocation.
 * @param alignment The requested alignment of the allocation in bytes. Must be a power of two.
 * @param allocation_scope The scope and lifetime of the allocation.
 * @return A memory block if successful; otherwise 0.
 */
void* vulkan_alloc_reallocation(void* user_data, void* original, size_t size, size_t alignment, VkSystemAllocationScope allocation_scope) {
    if (!original) {
        return vulkan_alloc_allocation(user_data, size, alignment, allocation_scope);
    }

    if (size == 0) {
        return 0;
    }

/*     // NOTE: if pOriginal is not null, the same alignment must be used for the new allocation as original.
    u64 alloc_size;
    u16 alloc_alignment;
    b8 is_aligned = ymemory_get_size_alignment(original, &alloc_size, &alloc_alignment);
    if (!is_aligned) {
        PRINT_ERROR("vulkan_alloc_reallocation of unaligned block %p", original);
        return 0;
    }

    if (alloc_alignment != alignment) {
        PRINT_ERROR("Attempted realloc using a different alignment of %llu than the original of %hu.", alignment, alloc_alignment);
        return 0;
    } */

#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("Attempting to realloc block %p...", original);
#endif

    void* result = vulkan_alloc_allocation(user_data, size, alignment, allocation_scope);
    if (result) {
#ifdef YVULKAN_ALLOCATOR_TRACE
        PRINT_TRACE("Block %p reallocated to %p, copying data...", original, result);
#endif

        // Copy over the original memory, no more than the original block holds.
        u64 original_size = size;
        u8 original_tag = 0;
        if (ymemory_get_size(original, &original_size, &original_tag)) {
            original_size = YMIN(original_size, (u64)size);
        }
        ycopy_memory(result, original, original_size);
#ifdef YVULKAN_ALLOCATOR_TRACE
        PRINT_TRACE("Freeing original aligned block %p...", original);
#endif
        // Free the original memory only if the new allocation was successful.
        yfree(original);
    } else {
#ifdef YVULKAN_ALLOCATOR_TRACE
        PRINT_ERROR("Failed to realloc %p.", original);
#endif
    }

    return result;
}

/**
 * @brief Implementation of PFN_vkInternalAllocationNotification.
 * Purely informational, nothing can really be done with this except to track it.
 * @link https://www.khronos.org/registry/vulkan/specs/1.3-extensions/man/html/PFN_vkInternalAllocationNotification.html
 *
 * @param pUserData User data specified in the allocator by the application.
 * @param size The size of the allocation in bytes.
 * @param allocationType The type of internal allocation.
 * @param allocationScope The scope and lifetime of the allocation.
 */
void vulkan_alloc_internal_alloc(void* pUserData, size_t size, VkInternalAllocationType allocationType, VkSystemAllocationScope allocationScope) {
#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("External allocation of size: %llu", size);
#endif
    yallocate_report((u64)size, MEMORY_TAG_VULKAN_EXT);
}

/**
 * @brief Implementation of PFN_vkInternalFreeNotification.
 * Purely informational, nothing can really be done with this except to track it.
 * @link https://www.khronos.org/registry/vulkan/specs/1.3-extensions/man/html/PFN_vkInternalFreeNotification.html
 *
 * @param pUserData User data specified in the allocator by the application.
 * @param size The size of the allocation to be freed in bytes.
 * @param allocationType The type of internal allocation.
 * @param allocationScope The scope and lifetime of the allocation.
 */
void vulkan_alloc_internal_free(void* pUserData, size_t size, VkInternalAllocationType allocationType, VkSystemAllocationScope allocationScope) {
#ifdef YVULKAN_ALLOCATOR_TRACE
    PRINT_TRACE("External free of size: %llu", size);
#endif
    yfree_report((u64)size, MEMORY_TAG_VULKAN_EXT);
}

/**
 * @brief Create a vulkan allocator object, filling out the function pointers
 * in the provided struct.
 *
 * @param callbacks A pointer to the allocation callbacks structure to be filled out.
 * @return b8 True on success; otherwise false.
 */
b8 create_vulkan_allocator(VULKAN_CONTEXT* context, VkAllocationCallbacks* callbacks) {
    if (callbacks) {
        callbacks->pfnAllocation = vulkan_alloc_allocation;
        callbacks->pfnReallocation = vulkan_alloc_reallocation;
        callbacks->pfnFree = vulkan_alloc_free;
        callbacks->pfnInternalAllocation = vulkan_alloc_internal_alloc;
        callbacks->pfnInternalFree = vulkan_alloc_internal_free;
        callbacks->pUserData = context;
        return true;
    }

    return false;
}
#endif  // YVULKAN_USE_CUSTOM_ALLOCATOR == 1

b8 vulkan_renderer_backend_init(RENDERER_PLUGIN* plugin, const RENDERER_BACKEND_CONFIG* config, u8* out_window_render_target_count) {
    VK_CHECK(volkInitialize());

    plugin->internal_context_size = sizeof(VULKAN_CONTEXT);
    plugin->internal_context = yallocate_aligned(plugin->internal_context_size, 8, MEMORY_TAG_RENDERER);
    yzero_memory(plugin->internal_context, plugin->internal_context_size);
    // Cold-cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;

    // Function pointers
    context->find_memory_index = find_memory_index;
    context->render_flag_changed = false;
    // NOTE: Custom allocator.
#if YVULKAN_USE_CUSTOM_ALLOCATOR == 1
    context->allocator = yallocate_aligned(sizeof(VkAllocationCallbacks), 8, MEMORY_TAG_RENDERER);
    if (!create_vulkan_allocator(context, context->allocator)) {
        // If this fails, gracefully fall back to the default allocator.
        PRINT_ERROR("Failed to create custom Vulkan allocator. Continuing using the driver's default allocator.");
        yfree(context->allocator);
        context->allocator = 0;
    }
#else
    context->allocator = 0;
#endif

    // Just set some default values for the framebuffer for now.
    // It doesn't really matter what these are because they will be
    // overridden, but are needed for swapchain creation.
    context->framebuffer_width = 1280;
    context->framebuffer_height = 720;

    //START Setup Vulkan instance.
    VkApplicationInfo app_info = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app_info.apiVersion = VK_API_VERSION_1_3;
    app_info.pApplicationName = config->application_name;
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "Ywmaa Engine";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);

    VkInstanceCreateInfo create_info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create_info.pApplicationInfo = &app_info;



    if (vulkan_setup_validation_layers(&create_info) == false) return false;

    vulkan_setup_extensions(&create_info);

    // With XR, the runtime creates the instance and device, adding the extensions it needs.
    b8 use_xr = vulkan_xr_initialize(context);
    b8 has_xr_instance = false;
    VkResult instance_result = VK_SUCCESS;
    if (use_xr) {
        app_info.apiVersion = vulkan_xr_api_version_clamp(app_info.apiVersion);
        has_xr_instance = vulkan_xr_instance_create(context, &create_info, &context->instance);
    } else {
        instance_result = vkCreateInstance(&create_info, context->allocator, &context->instance);
    }
    // The lists of names were only for creating it.
    if (create_info.ppEnabledExtensionNames) darray_destroy((void*)create_info.ppEnabledExtensionNames);
    if (create_info.ppEnabledLayerNames) darray_destroy((void*)create_info.ppEnabledLayerNames);
    if (use_xr) {
        if (!has_xr_instance) return false;
    } else {
        if (!vulkan_result_is_success(instance_result)) {
            const char* result_string = vulkan_result_string(instance_result, true);
            PRINT_ERROR("Vulkan instance creation failed with result: '%s'", result_string);
            return false;
        }
    }
    volkLoadInstance(context->instance);
    PRINT_INFO("Vulkan Instance created.");
    //END Setup Vulkan instance.

    // TODO: implement multi-threading.
    context->multithreading_enabled = false;

    vulkan_setup_debugger(context);

    //START Surface
    // XR renders into the headset's swapchains, not the window.
    if (!use_xr) {
        PRINT_DEBUG("Creating Vulkan surface...");
        if (!platform_create_vulkan_surface(context, platform_window_main_get(), &context->surface)) {
            PRINT_ERROR("Failed to create platform surface!");
            return false;
        }
        PRINT_DEBUG("Vulkan surface created.");
    }
    //END

    //START Device creation
    context->api_version_minor = VK_API_VERSION_MINOR(app_info.apiVersion);
    if (!vulkan_device_create(context)) {
        PRINT_ERROR("Failed to create device!");
        return false;
    }
    // The version actually usable: what was asked for (limited by XR runtimes) and what the device supports.
    // Shaders are compiled for it.
    context->api_version_minor = YMIN(context->api_version_minor, VK_API_VERSION_MINOR(context->device.properties.apiVersion));
    PRINT_INFO("Using Vulkan 1.%u.", context->api_version_minor);
    //END

    // Swapchain
    if (use_xr) {
        if (!vulkan_xr_swapchains_create(context)) {
            PRINT_ERROR("Failed to create the OpenXR session and swapchains!");
            return false;
        }
    } else {
        vulkan_swapchain_create(
            context,
            context->framebuffer_width,
            context->framebuffer_height,
            config->flags,
            &context->swapchain);
    }

    // Save off the number of images we have as the number of render targets needed.
    *out_window_render_target_count = context->swapchain.image_count;


    // Create command buffers.
    create_command_buffers(context);

    // Create sync objects.
    context->image_available_semaphores = darray_reserve(VkSemaphore, context->swapchain.max_frames_in_flight);
    context->queue_complete_semaphores = darray_reserve(VkSemaphore, VULKAN_MAX_SWAPCHAIN_IMAGES);
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        VkSemaphoreCreateInfo semaphore_create_info = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkCreateSemaphore(context->device.logical_device, &semaphore_create_info, context->allocator, &context->queue_complete_semaphores[i]);
    }

    for (u8 i = 0; i < context->swapchain.max_frames_in_flight; ++i) {
        VkSemaphoreCreateInfo semaphore_create_info = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkCreateSemaphore(context->device.logical_device, &semaphore_create_info, context->allocator, &context->image_available_semaphores[i]);

        // Create the fence in a signaled state, indicating that the first frame has already been "rendered".
        // This will prevent the application from waiting indefinitely for the first frame to render since it
        // cannot be rendered until a frame is "rendered" before it.
        VkFenceCreateInfo fence_create_info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fence_create_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(context->device.logical_device, &fence_create_info, context->allocator, &context->in_flight_fences[i]));
    }

    // In flight fences should not yet exist at this point, so clear the list. These are stored in pointers
    // because the initial state should be 0, and will be 0 when not in use. Acutal fences are not owned
    // by this list.
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        context->images_in_flight[i] = 0;
    }

    vulkan_timing_create(context);

    PRINT_INFO("Vulkan renderer initialized successfully.");
    return true;
}

// Of what the GPU is done with: everything up to a submission.
static void retired_destroy(VULKAN_CONTEXT* context, u64 finished_submission) {
    u32 kept = 0;
    for (u32 i = 0; i < context->retired_count; ++i) {
        VULKAN_RETIRED* retired = &context->retired[i];
        if (retired->submission > finished_submission) {
            context->retired[kept++] = *retired;
            continue;
        }
        if (retired->framebuffer) vkDestroyFramebuffer(context->device.logical_device, retired->framebuffer, context->allocator);
        if (retired->image.handle) vulkan_image_destroy(context, &retired->image);
    }
    context->retired_count = kept;
}

static VULKAN_RETIRED* retired_add(VULKAN_CONTEXT* context) {
    if (context->retired_count == VULKAN_MAX_RETIRED) {
        PRINT_WARNING("Too many retired images, waiting for the GPU.");
        // Not what the frame that is being recorded uses.
        vkDeviceWaitIdle(context->device.logical_device);
        retired_destroy(context, context->submission_count);
        if (context->retired_count == VULKAN_MAX_RETIRED) return 0;
    }
    VULKAN_RETIRED* retired = &context->retired[context->retired_count++];
    *retired = (VULKAN_RETIRED){.submission = context->submission_count + 1};
    return retired;
}

void vulkan_renderer_backend_shutdown(RENDERER_PLUGIN* plugin) {
    // Cold-cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    vkDeviceWaitIdle(context->device.logical_device);
    vulkan_uploads_shutdown(context);
    retired_destroy(context, UINT64_MAX);

    // Destroy in the opposite order of creation.
    vulkan_windows_destroy(plugin);

    // Persistent pick readback buffer
    if (context->pick_readback_buffer_created) {
        renderer_renderbuffer_unbind(&context->pick_readback_buffer);
        renderer_renderbuffer_destroy(&context->pick_readback_buffer);
        context->pick_readback_buffer_created = false;
        context->pixel_read_pending = false;
    }

    //START Destroy any remaining compute pipelines.
    for (u32 i = 0; i < VULKAN_MAX_COMPUTE_PIPELINES; ++i) {
        if (context->compute_pipelines[i].in_use) {
            vulkan_renderer_compute_pipeline_destroy(plugin, (RHI_COMPUTE_PIPELINE){i + 1});
        }
    }
    if (context->compute_point_sampler) {
        vkDestroySampler(context->device.logical_device, context->compute_point_sampler, context->allocator);
        context->compute_point_sampler = 0;
    }
    //END Destroy any remaining compute pipelines.

    // Bindless MDI world pipeline & descriptor resources
    vulkan_mdi_shutdown(context);
    vulkan_light_grid_shutdown(context);
    vulkan_materials_shutdown(context);

    vulkan_timing_destroy(context);

    // Sync objects
    for (u8 i = 0; i < context->swapchain.max_frames_in_flight; ++i) {
        if (context->image_available_semaphores[i]) {
            vkDestroySemaphore(
                context->device.logical_device,
                context->image_available_semaphores[i],
                context->allocator);
            context->image_available_semaphores[i] = 0;
        }
        vkDestroyFence(context->device.logical_device, context->in_flight_fences[i], context->allocator);
    }
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        vkDestroySemaphore(context->device.logical_device, context->queue_complete_semaphores[i], context->allocator);
    }
    darray_destroy(context->image_available_semaphores);
    context->image_available_semaphores = 0;

    darray_destroy(context->queue_complete_semaphores);
    context->queue_complete_semaphores = 0;

    // Command buffers
    if (context->graphics_command_buffers) {
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            if (context->graphics_command_buffers[i].handle) {
                vulkan_command_buffer_free(
                    context,
                    context->device.graphics_command_pool,
                    &context->graphics_command_buffers[i]);
                context->graphics_command_buffers[i].handle = 0;
            }
        }
        darray_destroy(context->graphics_command_buffers);
        context->graphics_command_buffers = 0;
    }

    // Swapchain
    if (vulkan_xr_enabled()) {
        vulkan_xr_swapchains_destroy(context);
    } else {
        vulkan_swapchain_destroy(context, &context->swapchain);
    }

    PRINT_DEBUG("Destroying Vulkan device...");
    vulkan_device_destroy(context);

    PRINT_DEBUG("Destroying Vulkan surface...");
    if (context->surface) {
        vkDestroySurfaceKHR(context->instance, context->surface, context->allocator);
        context->surface = 0;
    }

#if defined(_DEBUG)
    PRINT_DEBUG("Destroying Vulkan debugger...");
    if (context->debug_messenger) {
        PFN_vkDestroyDebugUtilsMessengerEXT func =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(context->instance, "vkDestroyDebugUtilsMessengerEXT");
        func(context->instance, context->debug_messenger, context->allocator);
    }
#endif

    PRINT_DEBUG("Destroying Vulkan instance...");
    vkDestroyInstance(context->instance, context->allocator);

    // Destroy the allocator callbacks if set.
    if (context->allocator) {
        yfree(context->allocator);
        context->allocator = 0;
    }

    if (plugin->internal_context) {
        yfree(plugin->internal_context);
        plugin->internal_context = 0;
        plugin->internal_context_size = 0;
    }
}

void vulkan_renderer_wait_idle(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (context && context->device.logical_device) {
        vkDeviceWaitIdle(context->device.logical_device);
    }
}

void vulkan_renderer_capabilities_get(RENDERER_PLUGIN* plugin, RHI_CAPABILITIES* out_caps) {
    if (!out_caps) {
        return;
    }
    yzero_memory(out_caps, sizeof(RHI_CAPABILITIES));
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context) {
        return;
    }
    out_caps->min_uniform_buffer_offset_alignment = (u32)context->device.properties.limits.minUniformBufferOffsetAlignment;
    out_caps->max_push_constant_size = context->device.properties.limits.maxPushConstantsSize;
    out_caps->max_bind_groups = YMIN(4u, context->device.properties.limits.maxBoundDescriptorSets);
    out_caps->max_storage_buffer_size = context->device.properties.limits.maxStorageBufferRange;
    out_caps->max_sampler_anisotropy = context->device.properties.limits.maxSamplerAnisotropy;
    out_caps->supports_push_constants = true;
    out_caps->supports_dynamic_rendering = context->device.supports_dynamic_rendering;
    out_caps->supports_sync2 = context->device.supports_sync2;
    out_caps->supports_anisotropy = context->device.features.samplerAnisotropy ? true : false;
    out_caps->supports_bindless = context->device.supports_bindless;
    out_caps->supports_multi_draw_indirect = context->device.supports_multi_draw_indirect;
    const u32 vendor_qualcomm = 0x5143;
    out_caps->prefers_single_draws = vulkan_xr_enabled() && context->device.properties.vendorID == vendor_qualcomm;
    out_caps->supports_xr_foveation = vulkan_xr_has_foveation();
    out_caps->supports_draw_indirect_count = context->device.supports_draw_indirect_count;
    out_caps->supports_timestamp_queries = (context->timestamp_query_pool != 0);
    out_caps->supports_bc7 = context->device.features.textureCompressionBC == VK_TRUE;
    out_caps->supports_astc = context->device.features.textureCompressionASTC_LDR == VK_TRUE;
    string_ncopy(out_caps->device_name, context->device.properties.deviceName, sizeof(out_caps->device_name) - 1);
    out_caps->device_name[sizeof(out_caps->device_name) - 1] = '\0';
    switch (context->device.properties.deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            out_caps->device_type = RHI_GPU_TYPE_INTEGRATED;
            break;
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            out_caps->device_type = RHI_GPU_TYPE_DISCRETE;
            break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            out_caps->device_type = RHI_GPU_TYPE_VIRTUAL;
            break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            out_caps->device_type = RHI_GPU_TYPE_CPU;
            break;
        default:
            out_caps->device_type = RHI_GPU_TYPE_UNKNOWN;
            break;
    }
    out_caps->hardware_gpu_count = context->device.hardware_gpu_count;
}

b8 vulkan_renderer_vram_budget_get(RENDERER_PLUGIN* plugin, RHI_VRAM_BUDGET* out_budget) {
    if (!plugin || !out_budget) return false;
    *out_budget = (RHI_VRAM_BUDGET){0};
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.physical_device) return false;

    u64 total_local = 0;
    for (u32 i = 0; i < context->device.memory.memoryHeapCount; ++i) {
        if (context->device.memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            total_local += (u64)context->device.memory.memoryHeaps[i].size;
        }
    }
    out_budget->total_local_bytes = total_local;

    if (!context->device.supports_memory_budget || !vkGetPhysicalDeviceMemoryProperties2) {
        return false;
    }

    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget_props = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 mem_props2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    mem_props2.pNext = &budget_props;
    vkGetPhysicalDeviceMemoryProperties2(context->device.physical_device, &mem_props2);

    u64 usage = 0;
    u64 budget = 0;
    u32 count = mem_props2.memoryProperties.memoryHeapCount;
    if (count > VK_MAX_MEMORY_HEAPS) count = VK_MAX_MEMORY_HEAPS;
    for (u32 i = 0; i < count; ++i) {
        if (mem_props2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            usage += (u64)budget_props.heapUsage[i];
            budget += (u64)budget_props.heapBudget[i];
        }
    }
    out_budget->usage_bytes = usage;
    out_budget->budget_bytes = budget;
    out_budget->valid = (budget > 0);
    return out_budget->valid;
}

void vulkan_renderer_gpu_timing_scope_begin(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope) {
    vulkan_timing_scope_begin((VULKAN_CONTEXT*)plugin->internal_context, scope);
}

void vulkan_renderer_gpu_timing_scope_end(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope) {
    vulkan_timing_scope_end((VULKAN_CONTEXT*)plugin->internal_context, scope);
}

b8 vulkan_renderer_gpu_timings_get(RENDERER_PLUGIN* plugin, RHI_GPU_FRAME_TIMINGS* out_timings) {
    if (!plugin || !out_timings) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context) {
        yzero_memory(out_timings, sizeof(RHI_GPU_FRAME_TIMINGS));
        return false;
    }
    *out_timings = context->last_gpu_timings;
    return out_timings->valid;
}

void vulkan_renderer_backend_on_resized(RENDERER_PLUGIN* plugin, u16 width, u16 height) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // XR eye images have a fixed size, unrelated to the window.
    if (vulkan_xr_enabled()) {
        return;
    }
    // Update the "framebuffer size generation", a counter which indicates when the
    // framebuffer size has been updated.
    context->framebuffer_width = width;
    context->framebuffer_height = height;
    context->framebuffer_size_generation++;

    PRINT_INFO("Vulkan renderer plugin->resized: w/h/gen: %i/%i/%llu", width, height, context->framebuffer_size_generation);
}

b8 vulkan_renderer_backend_frame_begin(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data, b8 has_main_window) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_DEVICE* device = &context->device;

    if (vulkan_xr_enabled()) {
        return vulkan_xr_frame_begin(context);
    }

    context->has_window_image = false;

    // Check if recreating swap chain and boot out.
    if (has_main_window && context->recreating_swapchain) {
        VkResult result = vkDeviceWaitIdle(device->logical_device);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("vulkan_renderer_backend_frame_begin vkDeviceWaitIdle (1) failed: '%s'", vulkan_result_string(result, true));
            return false;
        }
        PRINT_INFO("Recreating swapchain, booting.");
        return false;
    }

    // Check if the framebuffer has been resized. If so, a new swapchain must be created.
    // Also include a vsync changed check.
    if (has_main_window && (context->framebuffer_size_generation != context->framebuffer_size_last_generation || context->render_flag_changed)) {
        VkResult result = vkDeviceWaitIdle(device->logical_device);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("vulkan_renderer_backend_frame_begin vkDeviceWaitIdle (2) failed: '%s'", vulkan_result_string(result, true));
            return false;
        }

        if (context->render_flag_changed) {
            context->render_flag_changed = false;
        }

        // If the swapchain recreation failed (because, for example, the window was minimized),
        // boot out before unsetting the flag.
        if (!recreate_swapchain(context)) {
            return false;
        }

        PRINT_INFO("Resized, booting.");
        return false;
    }

    // Wait for the execution of the current frame to complete. The fence being free will allow this one to move on.
    VkResult result = vkWaitForFences(context->device.logical_device, 1, &context->in_flight_fences[context->current_frame], true, UINT64_MAX);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("In-flight fence wait failure! error: %s", vulkan_result_string(result, true));
        return false;
    }

    // The fence belonged to the frame this many frames ago.
    const u64 in_flight = context->swapchain.max_frames_in_flight;
    if (context->retired_count && context->submission_count + 1 > in_flight) retired_destroy(context, context->submission_count + 1 - in_flight);

    vulkan_timing_harvest(context);

    // Acquire the next image from the swap chain. Pass along the semaphore that should signaled when this completes.
    // This same semaphore will later be waited on by the queue submission to ensure this image is available.
    if (has_main_window) {
        if (!vulkan_swapchain_acquire_next_image_index(
                context,
                &context->swapchain,
                UINT64_MAX,
                context->image_available_semaphores[context->current_frame],
                0,
                &context->image_index)) {
            return false;
        }
        context->has_window_image = true;
    } else {
        // Only for what is stored per image. The one that was used longest ago is probably free.
        context->image_index = (context->image_index + 1) % context->swapchain.image_count;
    }

    // Everything stored per image (command buffer, uniforms, descriptors, object data) is written from here on,
    // so the frame that used this image last has to be finished.
    if (context->images_in_flight[context->image_index] != VK_NULL_HANDLE) {
        result = vkWaitForFences(context->device.logical_device, 1, &context->images_in_flight[context->image_index], true, UINT64_MAX);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("vkWaitForFences error: %s", vulkan_result_string(result, true));
        }
    }

    // Begin recording commands.
    context->command_buffer_index = context->image_index;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    vulkan_command_buffer_reset(command_buffer);
    vulkan_command_buffer_begin(command_buffer, false, false, false);
    vulkan_timing_frame_begin(context);

    // Dynamic state
    context->viewport_rect = (Vector4){0.0f, (f32)context->framebuffer_height, (f32)context->framebuffer_width, -(f32)context->framebuffer_height};
    vulkan_renderer_viewport_set(plugin, context->viewport_rect);

    context->scissor_rect = (Vector4){0, 0, context->framebuffer_width, context->framebuffer_height};
    vulkan_renderer_scissor_set(plugin, context->scissor_rect);

    return true;
}

b8 vulkan_renderer_backend_frame_end(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (vulkan_xr_enabled()) {
        return vulkan_xr_frame_end(context);
    }
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    vulkan_timing_frame_end(context);
    vulkan_command_buffer_end(command_buffer);

    // The frame's draws read what was uploaded while it was built.
    vulkan_uploads_submit(context);

    // Mark the image fence as in-use by this frame.
    context->images_in_flight[context->image_index] = context->in_flight_fences[context->current_frame];

    // Reset the fence for use on the next frame
    VK_CHECK(vkResetFences(context->device.logical_device, 1, &context->in_flight_fences[context->current_frame]));

    // Submit the queue and wait for the operation to complete.
    // Begin queue submission
    VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};

    // The images of all windows drawn in this frame.
    VkSemaphore wait_semaphores[PLATFORM_WINDOWS_MAX], signal_semaphores[PLATFORM_WINDOWS_MAX];
    // Each semaphore waits on the corresponding pipeline stage to complete. 1:1 ratio.
    // VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT prevents subsequent color attachment
    // writes from executing until the semaphore signals (i.e. one frame is presented at a time)
    VkPipelineStageFlags wait_stages[PLATFORM_WINDOWS_MAX];
    u32 semaphore_count = 0;
    if (context->has_window_image) {
        wait_semaphores[0] = context->image_available_semaphores[context->current_frame];
        signal_semaphores[0] = context->queue_complete_semaphores[context->image_index];
        semaphore_count = 1;
    }
    semaphore_count += vulkan_windows_semaphores_get(context, wait_semaphores + semaphore_count, signal_semaphores + semaphore_count);
    for (u32 i = 0; i < semaphore_count; ++i) wait_stages[i] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;

    // Command buffer(s) to be executed.
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command_buffer->handle;

    // The semaphore(s) to be signaled when the queue is complete.
    submit_info.signalSemaphoreCount = semaphore_count;
    submit_info.pSignalSemaphores = signal_semaphores;

    // Wait semaphore ensures that the operation cannot begin until the image is available.
    submit_info.waitSemaphoreCount = semaphore_count;
    submit_info.pWaitSemaphores = wait_semaphores;
    submit_info.pWaitDstStageMask = wait_stages;

    VkResult result = vkQueueSubmit(
        context->device.graphics_queue,
        1,
        &submit_info,
        context->in_flight_fences[context->current_frame]);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("vkQueueSubmit failed with result: %s", vulkan_result_string(result, true));
        return false;
    }

    context->submission_count++;
    vulkan_command_buffer_update_submitted(command_buffer);
    // End queue submission

    // Give the images back to the swapchains.
    if (context->has_window_image) {
        vulkan_swapchain_present(
            context,
            &context->swapchain,
            context->device.present_queue,
            context->queue_complete_semaphores[context->image_index],
            context->image_index);
        context->has_window_image = false;
    }
    vulkan_windows_present(context);

    // Increment (and loop) the index.
    context->current_frame = (context->current_frame + 1) % context->swapchain.max_frames_in_flight;

    return true;
}

void vulkan_renderer_viewport_set(RENDERER_PLUGIN* plugin, Vector4 rect) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Dynamic state
    VkViewport viewport;
    viewport.x = rect.x;
    viewport.y = rect.y;
    viewport.width = rect.z;
    viewport.height = rect.w;
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    vkCmdSetViewport(command_buffer->handle, 0, 1, &viewport);
}

void vulkan_renderer_viewport_reset(RENDERER_PLUGIN* plugin) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Just set the current viewport rect.
    vulkan_renderer_viewport_set(plugin, context->viewport_rect);
}

void vulkan_renderer_scissor_set(RENDERER_PLUGIN* plugin, Vector4 rect) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VkRect2D scissor;
    scissor.offset.x = rect.x;
    scissor.offset.y = rect.y;
    scissor.extent.width = rect.z;
    scissor.extent.height = rect.w;

    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    vkCmdSetScissor(command_buffer->handle, 0, 1, &scissor);
}

void vulkan_renderer_scissor_reset(RENDERER_PLUGIN* plugin) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Just set the current scissor rect.
    vulkan_renderer_scissor_set(plugin, context->scissor_rect);
}

b8 vulkan_renderer_renderpass_begin(RENDERER_PLUGIN* plugin, RENDERPASS* pass, RENDER_TARGET* target) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    // Begin the render pass.
    VULKAN_RENDERPASS* internal_data = pass->internal_data;

    if (vulkan_use_dynamic_rendering(context)) {
        VkRenderingAttachmentInfo color_attachments[VULKAN_MAX_COLOR_ATTACHMENTS];
        u32 color_count = 0;
        VkRenderingAttachmentInfo depth_attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        b8 has_depth = false;

        b8 do_clear_color = (pass->clear_flags & RENDERPASS_CLEAR_COLOR_BUFFER_FLAG) != 0;
        b8 do_clear_depth = (pass->clear_flags & RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG) != 0;
        b8 do_clear_stencil = (pass->clear_flags & RENDERPASS_CLEAR_STENCIL_BUFFER_FLAG) != 0;

        for (u32 i = 0; i < target->attachment_count; ++i) {
            RENDER_TARGET_ATTACHMENT* a = &target->attachments[i];
            if (a->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
                if (color_count >= VULKAN_MAX_COLOR_ATTACHMENTS) {
                    PRINT_ERROR("vulkan_renderer_renderpass_begin: exceeded VULKAN_MAX_COLOR_ATTACHMENTS (%u).", VULKAN_MAX_COLOR_ATTACHMENTS);
                    return false;
                }
                VkAttachmentLoadOp load_op = do_clear_color
                    ? VK_ATTACHMENT_LOAD_OP_CLEAR
                    : (a->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD
                        ? VK_ATTACHMENT_LOAD_OP_LOAD
                        : VK_ATTACHMENT_LOAD_OP_DONT_CARE);
                VkAttachmentStoreOp store_op = (a->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE)
                    ? VK_ATTACHMENT_STORE_OP_STORE
                    : VK_ATTACHMENT_STORE_OP_DONT_CARE;

                if (load_op == VK_ATTACHMENT_LOAD_OP_LOAD) {
                    vulkan_image_transition_attachment(context, command_buffer, a, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                } else {
                    vulkan_image_transition_attachment(context, command_buffer, a, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                }

                VkRenderingAttachmentInfo* att = &color_attachments[color_count++];
                yzero_memory(att, sizeof(VkRenderingAttachmentInfo));
                att->sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                att->imageView = vulkan_image_attachment_view(a);
                att->imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                att->loadOp = load_op;
                att->storeOp = store_op;
                ycopy_memory(att->clearValue.color.float32, pass->clear_color.elements, sizeof(f32) * 4);
            } else if (a->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
                VkAttachmentLoadOp load_op = do_clear_depth
                    ? VK_ATTACHMENT_LOAD_OP_CLEAR
                    : (a->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD
                        ? VK_ATTACHMENT_LOAD_OP_LOAD
                        : VK_ATTACHMENT_LOAD_OP_DONT_CARE);
                VkAttachmentStoreOp store_op = (a->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE)
                    ? VK_ATTACHMENT_STORE_OP_STORE
                    : VK_ATTACHMENT_STORE_OP_DONT_CARE;

                if (load_op == VK_ATTACHMENT_LOAD_OP_LOAD) {
                    vulkan_image_transition_attachment(context, command_buffer, a, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
                } else {
                    vulkan_image_transition_attachment(context, command_buffer, a, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
                }

                yzero_memory(&depth_attachment, sizeof(VkRenderingAttachmentInfo));
                depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depth_attachment.imageView = vulkan_image_attachment_view(a);
                depth_attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depth_attachment.loadOp = load_op;
                depth_attachment.storeOp = store_op;
                depth_attachment.clearValue.depthStencil.depth = internal_data->depth;
                depth_attachment.clearValue.depthStencil.stencil = do_clear_stencil ? internal_data->stencil : 0;
                has_depth = true;
            }
        }

        VkRenderingInfo rendering_info = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering_info.renderArea.offset.x = (i32)pass->render_area.x;
        rendering_info.renderArea.offset.y = (i32)pass->render_area.y;
        rendering_info.renderArea.extent.width = (u32)pass->render_area.z;
        rendering_info.renderArea.extent.height = (u32)pass->render_area.w;
        rendering_info.layerCount = 1;
        rendering_info.viewMask = internal_data->view_mask;
        rendering_info.colorAttachmentCount = color_count;
        rendering_info.pColorAttachments = color_count > 0 ? color_attachments : 0;
        rendering_info.pDepthAttachment = has_depth ? &depth_attachment : 0;

        VkRenderingFragmentDensityMapAttachmentInfoEXT density_info = {VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_INFO_EXT};
        density_info.imageView = internal_data->is_foveated ? vulkan_xr_foveation_view_get(context) : VK_NULL_HANDLE;
        density_info.imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
        if (density_info.imageView) {
            rendering_info.pNext = &density_info;
        }

        if (vkCmdBeginRendering) {
            vkCmdBeginRendering(command_buffer->handle, &rendering_info);
        } else {
            vkCmdBeginRenderingKHR(command_buffer->handle, &rendering_info);
        }

        internal_data->active_target = target;
        command_buffer->state = COMMAND_BUFFER_STATE_IN_RENDER_PASS;
        vulkan_pass_state_reset(context);
        return true;
    }

    VkRenderPassBeginInfo begin_info = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin_info.renderPass = internal_data->handle;
    begin_info.framebuffer = target->internal_framebuffer;
    begin_info.renderArea.offset.x = pass->render_area.x;
    begin_info.renderArea.offset.y = pass->render_area.y;
    begin_info.renderArea.extent.width = pass->render_area.z;
    begin_info.renderArea.extent.height = pass->render_area.w;

    // One value per attachment, in their order. Those of attachments that aren't cleared are ignored.
    VkClearValue clear_values[VULKAN_MAX_COLOR_ATTACHMENTS + 1] = {0};
    YASSERT(target->attachment_count <= VULKAN_MAX_COLOR_ATTACHMENTS + 1);
    for (u32 i = 0; i < target->attachment_count; ++i) {
        if (target->attachments[i].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
            clear_values[i].depthStencil.depth = internal_data->depth;
            clear_values[i].depthStencil.stencil = internal_data->stencil;
        } else {
            ycopy_memory(clear_values[i].color.float32, pass->clear_color.elements, sizeof(f32) * 4);
        }
    }
    begin_info.clearValueCount = target->attachment_count;
    begin_info.pClearValues = clear_values;

    vkCmdBeginRenderPass(command_buffer->handle, &begin_info, VK_SUBPASS_CONTENTS_INLINE);
    command_buffer->state = COMMAND_BUFFER_STATE_IN_RENDER_PASS;
    vulkan_pass_state_reset(context);

    return true;
}

// Gets the images ready to be presented, if this pass is the last one to draw to them.
static void present_transition(VULKAN_CONTEXT* context, VULKAN_COMMAND_BUFFER* command_buffer, VULKAN_RENDERPASS* pass) {
    // NOTE: A VkRenderPass does this itself, so there active_target is only set if it was started as another pass.
    if (pass->present_after && pass->active_target) {
        for (u32 i = 0; i < pass->active_target->attachment_count; ++i) {
            RENDER_TARGET_ATTACHMENT* a = &pass->active_target->attachments[i];
            if (a->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR && a->texture && a->texture->internal_data) {
                vulkan_image_transition_state(
                    context,
                    a->texture->type,
                    command_buffer,
                    (VULKAN_IMAGE*)a->texture->internal_data,
                    false,
                    RHI_RESOURCE_STATE_COLOR_ATTACHMENT,
                    RHI_RESOURCE_STATE_PRESENT);
            }
        }
    }
    pass->active_target = 0;
}

void vulkan_renderer_renderpass_continue(RENDERER_PLUGIN* plugin, RENDERPASS* open_pass, RENDERPASS* pass, RENDER_TARGET* target) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    ((VULKAN_RENDERPASS*)open_pass->internal_data)->active_target = 0;
    ((VULKAN_RENDERPASS*)pass->internal_data)->active_target = target;
    vulkan_pass_state_reset(context);
}

b8 vulkan_renderer_renderpass_end(RENDERER_PLUGIN* plugin, RENDERPASS* pass) {
    // cast the context
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    VULKAN_RENDERPASS* internal_data = pass->internal_data;

    if (vulkan_use_dynamic_rendering(context)) {
        if (vkCmdEndRendering) {
            vkCmdEndRendering(command_buffer->handle);
        } else {
            vkCmdEndRenderingKHR(command_buffer->handle);
        }

        present_transition(context, command_buffer, internal_data);
        command_buffer->state = COMMAND_BUFFER_STATE_RECORDING;
        vulkan_pass_state_reset(context);
        return true;
    }

    // End the renderpass.
    vkCmdEndRenderPass(command_buffer->handle);
    present_transition(context, command_buffer, internal_data);
    command_buffer->state = COMMAND_BUFFER_STATE_RECORDING;
    vulkan_pass_state_reset(context);
    return true;
}

static i32 find_memory_index(VULKAN_CONTEXT* context, u32 type_filter, u32 property_flags) {
    VkPhysicalDeviceMemoryProperties memory_properties;
    vkGetPhysicalDeviceMemoryProperties(context->device.physical_device, &memory_properties);

    for (u32 i = 0; i < memory_properties.memoryTypeCount; ++i) {
        // Check each memory type to see if its bit is set to 1.
        if (type_filter & (1 << i) && (memory_properties.memoryTypes[i].propertyFlags & property_flags) == property_flags) {
            return i;
        }
    }

    PRINT_WARNING("Unable to find suitable memory type!");
    return -1;
}

static void create_command_buffers(VULKAN_CONTEXT* context) {
    if (!context->graphics_command_buffers) {
        context->graphics_command_buffers = darray_reserve(VULKAN_COMMAND_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES);
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            yzero_memory(&context->graphics_command_buffers[i], sizeof(VULKAN_COMMAND_BUFFER));
        }
    }

    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (context->graphics_command_buffers[i].handle) {
            vulkan_command_buffer_free(
                context,
                context->device.graphics_command_pool,
                &context->graphics_command_buffers[i]);
            yzero_memory(&context->graphics_command_buffers[i], sizeof(VULKAN_COMMAND_BUFFER));
        }
    }

    for (u32 i = 0; i < context->swapchain.image_count; ++i) {
        yzero_memory(&context->graphics_command_buffers[i], sizeof(VULKAN_COMMAND_BUFFER));
        vulkan_command_buffer_allocate(
            context,
            context->device.graphics_command_pool,
            true,
            &context->graphics_command_buffers[i]);
    }

    PRINT_DEBUG("Vulkan command buffers created.");
}

static b8 recreate_swapchain(VULKAN_CONTEXT* context) {
    // If already being recreated, do not try again.
    if (context->recreating_swapchain) {
        PRINT_DEBUG("recreate_swapchain called when already recreating. Booting.");
        return false;
    }

    // Detect if the window is too small to be drawn to
    if (context->framebuffer_width == 0 || context->framebuffer_height == 0) {
        PRINT_DEBUG("recreate_swapchain called when window is < 1 in a dimension. Booting.");
        return false;
    }

    // Mark as recreating if the dimensions are valid.
    context->recreating_swapchain = true;

    // Wait for any operations to complete.
    vkDeviceWaitIdle(context->device.logical_device);

    vulkan_timing_reset(context);

    // Clear these out just in case.
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        context->images_in_flight[i] = 0;
    }

    // Requery support
    vulkan_device_query_swapchain_support(
        context->device.physical_device,
        context->surface,
        &context->device.swapchain_support);
    vulkan_device_detect_depth_format(&context->device);

    vulkan_swapchain_recreate(
        context,
        context->framebuffer_width,
        context->framebuffer_height,
        &context->swapchain);

    // Update framebuffer size generation.
    context->framebuffer_size_last_generation = context->framebuffer_size_generation;

    // cleanup swapchain
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (context->graphics_command_buffers[i].handle) {
            vulkan_command_buffer_free(context, context->device.graphics_command_pool, &context->graphics_command_buffers[i]);
            context->graphics_command_buffers[i].handle = 0;
        }
    }

    // Indicate to listeners that a render target refresh is required.
    EVENT_CONTEXT event_context = {0};
    event_fire(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, 0, event_context);

    create_command_buffers(context);

    // Clear the recreating flag.
    context->recreating_swapchain = false;

    return true;
}

VKAPI_ATTR VkBool32 VKAPI_CALL vk_debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT message_severity,
    VkDebugUtilsMessageTypeFlagsEXT message_types,
    const VkDebugUtilsMessengerCallbackDataEXT* callback_data,
    void* user_data) {
    switch (message_severity) {
        default:
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
            PRINT_ERROR(callback_data->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
            PRINT_WARNING(callback_data->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
            PRINT_INFO(callback_data->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
            PRINT_INFO(callback_data->pMessage);
            break;
    }
    return VK_FALSE;
}

b8 vulkan_setup_extensions(VkInstanceCreateInfo* create_info){
    //START Obtain a list of required extensions
    const char** required_extensions = darray_create(const char*);
    darray_push(required_extensions, &VK_KHR_SURFACE_EXTENSION_NAME);  // Generic surface extension
    platform_get_required_extension_names(&required_extensions);       // Platform-specific extension(s)
    u32 required_extension_count = 0;
    if (validation_enabled) {
        darray_push(required_extensions, &VK_EXT_DEBUG_UTILS_EXTENSION_NAME);  // debug utilities
    }
    required_extension_count = darray_length(required_extensions);
#if defined(_DEBUG)
    PRINT_DEBUG("Required extensions:");
    for (u32 i = 0; i < required_extension_count; ++i) {
        PRINT_DEBUG(required_extensions[i]);
    }
#endif

    create_info->enabledExtensionCount = darray_length(required_extensions);
    create_info->ppEnabledExtensionNames = required_extensions;

    u32 available_extension_count = 0;
    vkEnumerateInstanceExtensionProperties(0, &available_extension_count, 0);
    VkExtensionProperties* available_extensions = darray_reserve(VkExtensionProperties, available_extension_count);
    vkEnumerateInstanceExtensionProperties(0, &available_extension_count, available_extensions);

    // Verify required extensions are available.
    for (u32 i = 0; i < required_extension_count; ++i) {
        b8 found = false;
        for (u32 j = 0; j < available_extension_count; ++j) {
            if (strings_equal(required_extensions[i], available_extensions[j].extensionName)) {
                found = true;
                PRINT_INFO("Required exension found: %s...", required_extensions[i]);
                break;
            }
        }

        if (!found) {
            PRINT_ERROR("Required extension is missing: %s", required_extensions[i]);
            return false;
        }
    }
    darray_destroy(available_extensions);
    //END Obtain a list of required extensions
    return true;
}

b8 vulkan_setup_validation_layers(VkInstanceCreateInfo* create_info){
    //START Validation layers.
    const char** required_validation_layer_names = 0;
    u32 required_validation_layer_count = 0;

// If validation should be done, get a list of the required validation layert names
// and make sure they exist. Validation layers should only be enabled on non-release builds.
#if defined(_DEBUG)
    PRINT_INFO("Validation layers enabled. Enumerating...");

    // The list of validation layers required.
    required_validation_layer_names = darray_create(const char*);

    darray_push(required_validation_layer_names, &"VK_LAYER_KHRONOS_validation");
    required_validation_layer_count = darray_length(required_validation_layer_names);

    // Obtain a list of available validation layers
    u32 available_layer_count = 0;
    VK_CHECK(vkEnumerateInstanceLayerProperties(&available_layer_count, 0));
    VkLayerProperties* available_layers = darray_reserve(VkLayerProperties, available_layer_count);
    VK_CHECK(vkEnumerateInstanceLayerProperties(&available_layer_count, available_layers));

    // Verify all required layers are available.
    for (u32 i = 0; i < required_validation_layer_count; ++i) {
        b8 found = false;
        for (u32 j = 0; j < available_layer_count; ++j) {
            if (strings_equal(required_validation_layer_names[i], available_layers[j].layerName)) {
                found = true;
                PRINT_INFO("Found validation layer: %s...", required_validation_layer_names[i]);
                break;
            }
        }

        if (!found) {
#if defined(YPLATFORM_ANDROID)
            // Android only has validation layers when they're packaged into the APK.
            PRINT_WARNING("Validation layer is missing: %s. Continuing without validation.", required_validation_layer_names[i]);
            darray_destroy(available_layers);
            darray_destroy(required_validation_layer_names);
            return true;
#else
            PRINT_ERROR("Required validation layer is missing: %s", required_validation_layer_names[i]);
            return false;
#endif
        }
    }
    // Clean up.
    darray_destroy(available_layers);

    PRINT_INFO("All required validation layers are present.");
    validation_enabled = true;
#endif

    create_info->enabledLayerCount = required_validation_layer_count;
    create_info->ppEnabledLayerNames = required_validation_layer_names;

#if YPLATFORM_APPLE == 1
    create_info->flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif

    //END Validation layers.
    return true;
}


void vulkan_setup_debugger(VULKAN_CONTEXT* context){
    // Debugger
#if defined(_DEBUG)
    if (!validation_enabled) {
        return;
    }
    PRINT_DEBUG("Creating Vulkan debugger...");
    u32 log_severity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;  //|
                                                                      //    VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT;

    VkDebugUtilsMessengerCreateInfoEXT debug_create_info = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug_create_info.messageSeverity = log_severity;
    debug_create_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    debug_create_info.pfnUserCallback = vk_debug_callback;

    PFN_vkCreateDebugUtilsMessengerEXT func =
        (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(context->instance, "vkCreateDebugUtilsMessengerEXT");
    YASSERT_MSG(func, "Failed to create debug messenger!");
    VK_CHECK(func(context->instance, &debug_create_info, context->allocator, &context->debug_messenger));
    PRINT_DEBUG("Vulkan debugger created.");
#endif
}


static VkFormat vulkan_texture_format(E_TEXTURE_FORMAT format) {
    switch (format) {
        case TEXTURE_FORMAT_BC7:
            return VK_FORMAT_BC7_UNORM_BLOCK;
        case TEXTURE_FORMAT_ASTC_4X4:
            return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
        default:
            return VK_FORMAT_R8G8B8A8_UNORM;  // NOTE: Assumes 8 bits per channel.
    }
}

static VkFormat vulkan_channel_count_to_format(u8 channel_count, VkFormat default_format) {
    switch (channel_count) {
        case 1:
            return VK_FORMAT_R8_UNORM;
        case 2:
            return VK_FORMAT_R8G8_UNORM;
        case 3:
            return VK_FORMAT_R8G8B8_UNORM;
        case 4:
            return VK_FORMAT_R8G8B8A8_UNORM;
        default:
            return default_format;
    }
}
void vulkan_renderer_texture_create(RENDERER_PLUGIN* plugin, const u8* pixels, TEXTURE* t) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Internal data creation.
    // TODO: Use an allocator for this.
    t->internal_data = (VULKAN_IMAGE*)yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;
    u32 mip_levels = YMAX(t->mip_levels, 1);
    u32 size = (u32)texture_format_chain_size(t->format, t->width, t->height, mip_levels) * (t->type == TEXTURE_TYPE_CUBE ? 6 : 1);
    // Compressed textures can only be read.
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (t->format == TEXTURE_FORMAT_RGBA8) {
        usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }

    // NOTE: Lots of assumptions here, different texture types will require
    // different options here.
    vulkan_image_create(
        context,
        t->type,
        t->width,
        t->height,
        mip_levels,
        1,
        vulkan_texture_format(t->format),
        VK_IMAGE_TILING_OPTIMAL,
        usage,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        true,
        VK_IMAGE_ASPECT_COLOR_BIT,
        image);

    // Load the data.
    vulkan_renderer_texture_write_data(plugin, t, 0, size, pixels);

    t->generation++;
}

void vulkan_renderer_texture_write_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, const u8* pixels) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;

    VkFormat image_format = t->format == TEXTURE_FORMAT_RGBA8 ? vulkan_channel_count_to_format(t->channel_count, VK_FORMAT_R8G8B8A8_UNORM) : vulkan_texture_format(t->format);

    // Create a staging buffer and load data into it.
    RENDER_BUFFER staging;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STAGING, size, false, &staging)) {
        PRINT_ERROR("Failed to create staging buffer for texture write.");
        return;
    }
    renderer_renderbuffer_bind(&staging, 0);

    vulkan_buffer_load_range(plugin, &staging, 0, size, pixels);

    VULKAN_COMMAND_BUFFER temp_buffer;
    VkCommandPool pool = context->device.graphics_command_pool;
    VkQueue queue = context->device.graphics_queue;
    vulkan_command_buffer_allocate_and_begin_single_use(context, pool, &temp_buffer);

    // Transition the layout from whatever it is currently to optimal for recieving data.
    vulkan_image_transition_layout(
        context,
        t->type,
        &temp_buffer,
        image,
        image_format,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    // Copy the data from the buffer.
    vulkan_image_copy_from_buffer(context, t->type, t->format, image, ((VULKAN_BUFFER*)staging.internal_data)->handle, &temp_buffer);

    // Transition from optimal for data reciept to shader-read-only optimal layout.
    vulkan_image_transition_layout(
        context,
        t->type,
        &temp_buffer,
        image,
        image_format,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    vulkan_command_buffer_end_single_use(context, pool, &temp_buffer, queue);

    renderer_renderbuffer_unbind(&staging);
    renderer_renderbuffer_destroy(&staging);

    t->generation++;
}

void vulkan_renderer_texture_create_writeable(RENDERER_PLUGIN* plugin, TEXTURE* t) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Internal data creation.
    t->internal_data = (VULKAN_IMAGE*)yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;

    VkImageUsageFlagBits usage;
    VkImageAspectFlagBits aspect;
    VkFormat image_format;
    if (t->flags & TEXTURE_FLAG_DEPTH) {
        usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        image_format = context->device.depth_format;
    } else if (t->flags & TEXTURE_FLAG_HDR) {
        usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        image_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    } else {
        usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        image_format = t->flags & TEXTURE_FLAG_WINDOW_FORMAT ? context->swapchain.image_format.format
                                                             : vulkan_channel_count_to_format(t->channel_count, VK_FORMAT_R8G8B8A8_UNORM);
    }

    vulkan_image_create(context, t->type, t->width, t->height, 1, t->layer_count, image_format, VK_IMAGE_TILING_OPTIMAL, usage,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, true, aspect, image);
}

void vulkan_renderer_texture_read_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, void** out_memory) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;

    VkFormat image_format = vulkan_channel_count_to_format(t->channel_count, VK_FORMAT_R8G8B8A8_UNORM);

    // Create a staging buffer and load data into it.
    RENDER_BUFFER staging;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, size, false, &staging)) {
        PRINT_ERROR("Failed to create staging buffer for texture read.");
        return;
    }
    renderer_renderbuffer_bind(&staging, 0);

    VULKAN_COMMAND_BUFFER temp_buffer;
    VkCommandPool pool = context->device.graphics_command_pool;
    VkQueue queue = context->device.graphics_queue;
    vulkan_command_buffer_allocate_and_begin_single_use(context, pool, &temp_buffer);

    // NOTE: transition to VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
    // Transition the layout from whatever it is currently to optimal for handing out data.
    vulkan_image_transition_layout(
        context,
        t->type,
        &temp_buffer,
        image,
        image_format,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    // Copy the data to the buffer.
    vulkan_image_copy_to_buffer(context, t->type, image, ((VULKAN_BUFFER*)staging.internal_data)->handle, &temp_buffer);

    // Transition from optimal for data reading to shader-read-only optimal layout.
    vulkan_image_transition_layout(
        context,
        t->type,
        &temp_buffer,
        image,
        image_format,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    vulkan_command_buffer_end_single_use(context, pool, &temp_buffer, queue);

    if (!vulkan_buffer_read(plugin, &staging, offset, size, out_memory)) {
        PRINT_ERROR("vulkan_buffer_read failed.");
    }

    renderer_renderbuffer_unbind(&staging);
    renderer_renderbuffer_destroy(&staging);
}

b8 vulkan_renderer_texture_read_pixel_begin(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 x, u32 y) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (context->pixel_read_pending || !t || !t->internal_data) {
        return false;
    }
    if (!context->pick_readback_buffer_created) {
        if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, sizeof(u8) * 4, false, &context->pick_readback_buffer)) {
            PRINT_ERROR("Failed to create staging buffer for texture pixel read.");
            return false;
        }
        renderer_renderbuffer_bind(&context->pick_readback_buffer, 0);
        context->pick_readback_buffer_created = true;
    }

    // Render passes leave colour targets in the attachment layout, and the next one waits for what was done in it.
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;
    VkBuffer buffer = ((VULKAN_BUFFER*)context->pick_readback_buffer.internal_data)->handle;
    vulkan_image_transition_state(context, t->type, command_buffer, image, false, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_COPY_SRC);
    vulkan_image_copy_pixel_to_buffer(context, t->type, image, buffer, x, y, command_buffer);
    vulkan_image_transition_state(context, t->type, command_buffer, image, false, RHI_RESOURCE_STATE_COPY_SRC, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    // The fence alone doesn't make the copy visible to the CPU.
    VkBufferMemoryBarrier barrier = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command_buffer->handle, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, 0, 1, &barrier, 0, 0);

    context->pixel_read_pending = true;
    context->pixel_read_slot = context->current_frame;
    context->pixel_read_frame = plugin->frame_number;
    return true;
}

E_RHI_PIXEL_READ vulkan_renderer_texture_read_pixel_poll(RENDERER_PLUGIN* plugin, u8* out_rgba) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context->pixel_read_pending) {
        return RHI_PIXEL_READ_NONE;
    }
    // Until the frame is submitted, its fence still is the signaled one of an earlier frame.
    if (context->pixel_read_frame == plugin->frame_number ||
        vkGetFenceStatus(context->device.logical_device, context->in_flight_fences[context->pixel_read_slot]) != VK_SUCCESS) {
        return RHI_PIXEL_READ_WAITING;
    }
    context->pixel_read_pending = false;
    void* out_memory = out_rgba;
    return vulkan_buffer_read(plugin, &context->pick_readback_buffer, 0, sizeof(u8) * 4, &out_memory) ? RHI_PIXEL_READ_READY : RHI_PIXEL_READ_NONE;
}

void vulkan_renderer_texture_resize(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 new_width, u32 new_height) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (t && t->internal_data) {
        // Resizing is really just destroying the old image and creating a new one.
        // Data is not preserved because there's no reliable way to map the old data to the new
        // since the amount of data differs.
        VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;
        vulkan_image_destroy(context, image);

        VkFormat image_format = vulkan_channel_count_to_format(t->channel_count, VK_FORMAT_R8G8B8A8_UNORM);

        // TODO: Lots of assumptions here, different texture types will require
        // different options here.
        vulkan_image_create(
            context,
            t->type,
            new_width,
            new_height,
            1,
            1,
            image_format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            true,
            VK_IMAGE_ASPECT_COLOR_BIT,
            image);

        t->mip_levels = 1;
        t->format = TEXTURE_FORMAT_RGBA8;
        t->generation++;
    }
}

void vulkan_renderer_texture_destroy(RENDERER_PLUGIN* plugin, struct TEXTURE* texture) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    vkDeviceWaitIdle(context->device.logical_device);

    VULKAN_IMAGE* image = (VULKAN_IMAGE*)texture->internal_data;

    if (image) {
        vulkan_image_destroy(context, image);
        yzero_memory(image, sizeof(VULKAN_IMAGE));

        yfree(texture->internal_data);
    }
    yzero_memory(texture, sizeof(struct TEXTURE));
}

void vulkan_renderer_texture_retire(RENDERER_PLUGIN* plugin, struct TEXTURE* texture) {
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)texture->internal_data;
    VULKAN_RETIRED* retired = image ? retired_add((VULKAN_CONTEXT*)plugin->internal_context) : 0;
    if (retired) retired->image = *image;
    if (image) yfree(image);
    yzero_memory(texture, sizeof(struct TEXTURE));
}

void vulkan_renderer_texture_transition(RENDERER_PLUGIN* plugin, TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !texture || !texture->internal_data) {
        return;
    }
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    if (!command_buffer || !command_buffer->handle) {
        return;
    }
    b8 is_depth = (texture->flags & TEXTURE_FLAG_DEPTH) != 0;
    vulkan_image_transition_state(context, texture->type, command_buffer, (VULKAN_IMAGE*)texture->internal_data, is_depth, old_state, new_state);
}


// The index of the global descriptor set.
const u32 DESC_SET_INDEX_GLOBAL = 0;
// The index of the instance descriptor set.
const u32 DESC_SET_INDEX_INSTANCE = 1;

b8 vulkan_renderer_shader_create(RENDERER_PLUGIN* plugin, struct SHADER* shader, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char** stage_filenames, E_SHADER_STAGE* stages) {
    shader->internal_data = yallocate_aligned(sizeof(VULKAN_SHADER), 8, MEMORY_TAG_RENDERER);

    // Translate stages
    VkShaderStageFlags vk_stages[VULKAN_SHADER_MAX_STAGES];
    for (u8 i = 0; i < stage_count; ++i) {
        switch (stages[i]) {
            case SHADER_STAGE_FRAGMENT:
                vk_stages[i] = VK_SHADER_STAGE_FRAGMENT_BIT;
                break;
            case SHADER_STAGE_VERTEX:
                vk_stages[i] = VK_SHADER_STAGE_VERTEX_BIT;
                break;
            case SHADER_STAGE_GEOMETRY:
                PRINT_WARNING("vulkan_renderer_shader_create: VK_SHADER_STAGE_GEOMETRY_BIT is set but not yet supported.");
                vk_stages[i] = VK_SHADER_STAGE_GEOMETRY_BIT;
                break;
            case SHADER_STAGE_COMPUTE:
                PRINT_WARNING("vulkan_renderer_shader_create: SHADER_STAGE_COMPUTE is set but not yet supported.");
                vk_stages[i] = VK_SHADER_STAGE_COMPUTE_BIT;
                break;
            default:
                PRINT_ERROR("Unsupported stage type: %d", stages[i]);
                break;
        }
    }

    // TODO: configurable max descriptor allocate count.

    u32 max_descriptor_allocate_count = 1024;

    // Take a copy of the pointer to the context
    VULKAN_SHADER* internal_shader = (VULKAN_SHADER*)shader->internal_data;

    internal_shader->renderpass = pass->internal_data;

    // Build out the configuration.
    internal_shader->config.max_descriptor_set_count = max_descriptor_allocate_count;

    // Shader stages. Parse out the flags.
    yzero_memory(internal_shader->config.stages, sizeof(VULKAN_SHADER_STAGE_CONFIG) * VULKAN_SHADER_MAX_STAGES);
    internal_shader->config.stage_count = 0;
    // Iterate provided stages.
    for (u32 i = 0; i < stage_count; i++) {
        // Make sure there is room enough to add the stage.
        if (internal_shader->config.stage_count + 1 > VULKAN_SHADER_MAX_STAGES) {
            PRINT_ERROR("Shaders may have a maximum of %d stages", VULKAN_SHADER_MAX_STAGES);
            return false;
        }

        // Make sure the stage is a supported one.
        VkShaderStageFlagBits stage_flag;
        switch (stages[i]) {
            case SHADER_STAGE_VERTEX:
                stage_flag = VK_SHADER_STAGE_VERTEX_BIT;
                break;
            case SHADER_STAGE_FRAGMENT:
                stage_flag = VK_SHADER_STAGE_FRAGMENT_BIT;
                break;
            default:
                // Go to the next type.
                PRINT_ERROR("vulkan_shader_create: Unsupported shader stage flagged: %d. Stage ignored.", stages[i]);
                continue;
        }

        // Set the stage and bump the counter.
        internal_shader->config.stages[internal_shader->config.stage_count].stage = stage_flag;
        string_ncopy(internal_shader->config.stages[internal_shader->config.stage_count].file_name, stage_filenames[i], 255);
        internal_shader->config.stage_count++;
    }

    // Zero out arrays and counts.
    yzero_memory(internal_shader->config.descriptor_sets, sizeof(VULKAN_DESCRIPTOR_SET_CONFIG) * 2);
    internal_shader->config.descriptor_sets[0].sampler_binding_index = INVALID_ID_U8;
    internal_shader->config.descriptor_sets[1].sampler_binding_index = INVALID_ID_U8;

    // Attributes array.
    yzero_memory(internal_shader->config.attributes, sizeof(VkVertexInputAttributeDescription) * VULKAN_SHADER_MAX_ATTRIBUTES);

    // Get the uniform counts.
    internal_shader->global_uniform_count = 0;
    internal_shader->global_uniform_sampler_count = 0;
    internal_shader->instance_uniform_count = 0;
    internal_shader->instance_uniform_sampler_count = 0;
    internal_shader->local_uniform_count = 0;
    u32 total_count = darray_length(config->uniforms);
    for (u32 i = 0; i < total_count; ++i) {
        switch (config->uniforms[i].scope) {
            case SHADER_SCOPE_GLOBAL:
                if (shader_uniform_type_is_sampler(config->uniforms[i].type)) {
                    internal_shader->global_uniform_sampler_count++;
                } else {
                    internal_shader->global_uniform_count++;
                }
                break;
            case SHADER_SCOPE_INSTANCE:
                if (shader_uniform_type_is_sampler(config->uniforms[i].type)) {
                    internal_shader->instance_uniform_sampler_count++;
                } else {
                    internal_shader->instance_uniform_count++;
                }
                break;
            case SHADER_SCOPE_LOCAL:
                internal_shader->local_uniform_count++;
                break;
        }
    }

    // For now, shaders will only ever have these 3 types of descriptor pools.
    internal_shader->config.pool_sizes[0] = (VkDescriptorPoolSize){VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1024};          // HACK: max number of ubo descriptor sets.
    internal_shader->config.pool_sizes[1] = (VkDescriptorPoolSize){VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192};  // HACK: max number of image sampler descriptor sets.
    internal_shader->config.pool_sizes[2] = (VkDescriptorPoolSize){VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3};
    internal_shader->config.light_grid_binding = INVALID_ID;

    // Global descriptor set config.
    if (internal_shader->global_uniform_count > 0 || internal_shader->global_uniform_sampler_count > 0) {
        // Global descriptor set config.
        VULKAN_DESCRIPTOR_SET_CONFIG* set_config = &internal_shader->config.descriptor_sets[internal_shader->config.descriptor_set_count];

        // Global UBO binding is first, if present.
        if (internal_shader->global_uniform_count > 0) {
            u8 binding_index = set_config->binding_count;
            set_config->bindings[binding_index].binding = binding_index;
            set_config->bindings[binding_index].descriptorCount = 1;
            set_config->bindings[binding_index].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            set_config->bindings[binding_index].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            set_config->binding_count++;
        }

        // Add one binding per global sampler so mixed sampler types (e.g. sampler2D + samplerCube) work cleanly.
        if (internal_shader->global_uniform_sampler_count > 0) {
            if (set_config->binding_count + internal_shader->global_uniform_sampler_count > VULKAN_SHADER_MAX_BINDINGS) {
                PRINT_ERROR("vulkan_renderer_shader_create: global descriptor bindings (%u) exceed max %u.", set_config->binding_count + internal_shader->global_uniform_sampler_count, VULKAN_SHADER_MAX_BINDINGS);
                return false;
            }
            set_config->sampler_binding_index = set_config->binding_count;
            for (u32 s = 0; s < internal_shader->global_uniform_sampler_count; ++s) {
                u8 binding_index = set_config->binding_count;
                set_config->bindings[binding_index].binding = binding_index;
                set_config->bindings[binding_index].descriptorCount = 1;
                set_config->bindings[binding_index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                set_config->bindings[binding_index].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
                set_config->binding_count++;
            }
        }

        if (config->light_grid) {
            if (set_config->binding_count >= VULKAN_SHADER_MAX_BINDINGS) {
                PRINT_ERROR("vulkan_renderer_shader_create: no global binding is left for the lights.");
                return false;
            }
            u8 binding_index = set_config->binding_count;
            internal_shader->config.light_grid_binding = binding_index;
            set_config->bindings[binding_index].binding = binding_index;
            set_config->bindings[binding_index].descriptorCount = 1;
            set_config->bindings[binding_index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            set_config->bindings[binding_index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            set_config->binding_count++;
        }

        // Increment the set counter.
        internal_shader->config.descriptor_set_count++;
    }

    // If using instance uniforms, add a UBO descriptor set.
    if (internal_shader->instance_uniform_count > 0 || internal_shader->instance_uniform_sampler_count > 0) {
        // In that set, add a binding for UBO if used.
        VULKAN_DESCRIPTOR_SET_CONFIG* set_config = &internal_shader->config.descriptor_sets[internal_shader->config.descriptor_set_count];

        if (internal_shader->instance_uniform_count > 0) {
            u8 binding_index = set_config->binding_count;
            set_config->bindings[binding_index].binding = binding_index;
            set_config->bindings[binding_index].descriptorCount = 1;
            set_config->bindings[binding_index].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            set_config->bindings[binding_index].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            set_config->binding_count++;
        }

        // Add a binding for Samplers if used.
        if (internal_shader->instance_uniform_sampler_count > 0) {
            // One binding per texture.
            u8 sampler_binding_count = internal_shader->instance_uniform_sampler_count;
            if (set_config->binding_count + sampler_binding_count > VULKAN_SHADER_MAX_BINDINGS) {
                PRINT_ERROR("vulkan_renderer_shader_create: instance descriptor bindings (%u) exceed max %u.", set_config->binding_count + sampler_binding_count, VULKAN_SHADER_MAX_BINDINGS);
                return false;
            }
            set_config->sampler_binding_index = set_config->binding_count;
            for (u8 s = 0; s < sampler_binding_count; ++s) {
                u8 binding_index = set_config->binding_count;
                set_config->bindings[binding_index].binding = binding_index;
                set_config->bindings[binding_index].descriptorCount = 1;
                set_config->bindings[binding_index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                set_config->bindings[binding_index].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
                set_config->binding_count++;
            }
        }

        // Increment the set counter.
        internal_shader->config.descriptor_set_count++;
    }

    // Invalidate all instance states.
    // TODO: dynamic
    for (u32 i = 0; i < 1024; ++i) {
        internal_shader->instance_states[i].id = INVALID_ID;
    }

    // Keep a copy of the cull mode.
    internal_shader->config.cull_mode = config->cull_mode;
    string_ncopy(internal_shader->config.defines, config->defines, sizeof(internal_shader->config.defines));

    return true;
}

void vulkan_renderer_shader_destroy(RENDERER_PLUGIN* plugin, SHADER* s) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (s && s->internal_data) {
        VULKAN_SHADER* shader = s->internal_data;
        if (!shader) {
            PRINT_ERROR("vulkan_renderer_shader_destroy requires a valid pointer to a shader.");
            return;
        }

        VkDevice logical_device = context->device.logical_device;
        VkAllocationCallbacks* vk_allocator = context->allocator;

        // Descriptor set layouts.
        for (u32 i = 0; i < shader->config.descriptor_set_count; ++i) {
            if (shader->descriptor_set_layouts[i]) {
                vkDestroyDescriptorSetLayout(logical_device, shader->descriptor_set_layouts[i], vk_allocator);
                shader->descriptor_set_layouts[i] = 0;
            }
        }

        // Descriptor pool
        if (shader->descriptor_pool) {
            vkDestroyDescriptorPool(logical_device, shader->descriptor_pool, vk_allocator);
        }

        // Uniform buffer.
        if (shader->mapped_uniform_buffer_block) {
            vulkan_buffer_unmap_memory(plugin, &shader->uniform_buffer, 0, VK_WHOLE_SIZE);
            shader->mapped_uniform_buffer_block = 0;
        }
        if (shader->uniform_buffer.internal_data) {
            renderer_renderbuffer_destroy(&shader->uniform_buffer);
        }

        // Pipelines
        vulkan_pipeline_destroy(context, &shader->pipeline);
        for (u32 i = 0; i < SHADER_VARIANT_COUNT; ++i) vulkan_pipeline_destroy(context, &shader->variants[i]);

        // Shader modules
        for (u32 i = 0; i < shader->config.stage_count; ++i) {
            if (shader->stages[i].handle) vkDestroyShaderModule(context->device.logical_device, shader->stages[i].handle, context->allocator);
        }

        // Destroy the configuration.
        yzero_memory(&shader->config, sizeof(VULKAN_SHADER_CONFIG));

        // Free global sampler dirty-tracking states.
        if (shader->global_sampler_states) {
            yfree(shader->global_sampler_states);
            shader->global_sampler_states = 0;
        }

        // Free any remaining per-instance allocations.
        for (u32 i = 0; i < VULKAN_MAX_MATERIAL_COUNT; ++i) {
            if (shader->instance_states[i].sampler_states) {
                yfree(shader->instance_states[i].sampler_states);
                shader->instance_states[i].sampler_states = 0;
            }
            if (shader->instance_states[i].instance_texture_maps) {
                yfree(shader->instance_states[i].instance_texture_maps);
                shader->instance_states[i].instance_texture_maps = 0;
            }
        }

        // Free the internal data memory.
        yfree(s->internal_data);
        s->internal_data = 0;
    }
}

static b8 shader_pipeline_create(VULKAN_CONTEXT* context, SHADER* shader, const VULKAN_SHADER_STAGE* stages, E_FACE_CULL_MODE cull_mode, VULKAN_PIPELINE* out_pipeline) {
    VULKAN_SHADER* internal_shader = (VULKAN_SHADER*)shader->internal_data;
    // TODO: This feels wrong to have these here, at least in this fashion. Should probably
    // Be configured to pull from someplace instead.
    // Viewport.
    VkViewport viewport;
    viewport.x = 0.0f;
    viewport.y = (f32)context->framebuffer_height;
    viewport.width = (f32)context->framebuffer_width;
    viewport.height = -(f32)context->framebuffer_height;
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    // Scissor
    VkRect2D scissor;
    scissor.offset.x = scissor.offset.y = 0;
    scissor.extent.width = context->framebuffer_width;
    scissor.extent.height = context->framebuffer_height;

    VkPipelineShaderStageCreateInfo stage_create_infos[VULKAN_SHADER_MAX_STAGES];
    yzero_memory(stage_create_infos, sizeof(VkPipelineShaderStageCreateInfo) * VULKAN_SHADER_MAX_STAGES);
    for (u32 i = 0; i < internal_shader->config.stage_count; ++i) {
        stage_create_infos[i] = stages[i].shader_stage_create_info;
    }

    VULKAN_PIPELINE_CONFIG pipeline_config = {0};
    pipeline_config.renderpass = internal_shader->renderpass;
    pipeline_config.stride = shader->attribute_stride;
    pipeline_config.attribute_count = darray_length(shader->attributes);
    pipeline_config.attributes = internal_shader->config.attributes;  // shader->attributes,
    pipeline_config.descriptor_set_layout_count = internal_shader->config.descriptor_set_count;
    pipeline_config.descriptor_set_layouts = internal_shader->descriptor_set_layouts;
    pipeline_config.stage_count = internal_shader->config.stage_count;
    pipeline_config.stages = stage_create_infos;
    pipeline_config.viewport = viewport;
    pipeline_config.scissor = scissor;
    pipeline_config.cull_mode = cull_mode;
    pipeline_config.is_wireframe = false;
    pipeline_config.shader_flags = shader->flags;
    pipeline_config.push_constant_range_count = shader->push_constant_range_count;
    pipeline_config.push_constant_ranges = shader->push_constant_ranges;

    return vulkan_graphics_pipeline_create(context, &pipeline_config, out_pipeline);
}

b8 vulkan_renderer_shader_init(RENDERER_PLUGIN* plugin, SHADER* shader) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VkDevice logical_device = context->device.logical_device;
    VkAllocationCallbacks* vk_allocator = context->allocator;
    VULKAN_SHADER* internal_shader = (VULKAN_SHADER*)shader->internal_data;

    // Create a module for each stage.
    yzero_memory(internal_shader->stages, sizeof(VULKAN_SHADER_STAGE) * VULKAN_SHADER_MAX_STAGES);
    for (u32 i = 0; i < internal_shader->config.stage_count; ++i) {
        if (!vulkan_create_shader_module(context, shader, internal_shader->config.stages[i], 0, &internal_shader->stages[i])) {
            PRINT_ERROR("Unable to create %s shader module for '%s'. Shader will be destroyed.", internal_shader->config.stages[i].file_name, shader->name);
            return false;
        }
    }

    // Static lookup table for our types->Vulkan ones.
    static VkFormat* types = 0;
    static VkFormat t[11];
    if (!types) {
        t[SHADER_ATTRIB_TYPE_FLOAT32] = VK_FORMAT_R32_SFLOAT;
        t[SHADER_ATTRIB_TYPE_FLOAT32_2] = VK_FORMAT_R32G32_SFLOAT;
        t[SHADER_ATTRIB_TYPE_FLOAT32_3] = VK_FORMAT_R32G32B32_SFLOAT;
        t[SHADER_ATTRIB_TYPE_FLOAT32_4] = VK_FORMAT_R32G32B32A32_SFLOAT;
        t[SHADER_ATTRIB_TYPE_INT8] = VK_FORMAT_R8_SINT;
        t[SHADER_ATTRIB_TYPE_UINT8] = VK_FORMAT_R8_UINT;
        t[SHADER_ATTRIB_TYPE_INT16] = VK_FORMAT_R16_SINT;
        t[SHADER_ATTRIB_TYPE_UINT16] = VK_FORMAT_R16_UINT;
        t[SHADER_ATTRIB_TYPE_INT32] = VK_FORMAT_R32_SINT;
        t[SHADER_ATTRIB_TYPE_UINT32] = VK_FORMAT_R32_UINT;
        types = t;
    }

    // Process attributes
    u32 attribute_count = darray_length(shader->attributes);
    u32 offset = 0;
    for (u32 i = 0; i < attribute_count; ++i) {
        // Setup the new attribute.
        VkVertexInputAttributeDescription attribute;
        attribute.location = i;
        attribute.binding = 0;
        attribute.offset = offset;
        attribute.format = types[shader->attributes[i].type];

        // Push into the config'internal_shader attribute collection and add to the stride.
        internal_shader->config.attributes[i] = attribute;

        offset += shader->attributes[i].size;
    }

    // Descriptor pool. Size for VULKAN_MAX_SWAPCHAIN_IMAGES so shaders remain valid even if a driver
    // increases swapchain image count across a recreate (e.g. Android Mali creating 12 then 13 images).
    u32 image_count = VULKAN_MAX_SWAPCHAIN_IMAGES;
    VkDescriptorPoolSize pool_sizes[3];
    for (u32 i = 0; i < 3; ++i) {
        pool_sizes[i] = internal_shader->config.pool_sizes[i];
        pool_sizes[i].descriptorCount = (pool_sizes[i].descriptorCount * image_count + 2) / 3;
    }
    VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.poolSizeCount = 3;
    pool_info.pPoolSizes = pool_sizes;
    pool_info.maxSets = (internal_shader->config.max_descriptor_set_count * image_count + 2) / 3;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;

    // Create descriptor pool.
    VkResult result = vkCreateDescriptorPool(logical_device, &pool_info, vk_allocator, &internal_shader->descriptor_pool);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("vulkan_shader_initialize failed creating descriptor pool: '%internal_shader'", vulkan_result_string(result, true));
        return false;
    }

    // Create descriptor set layouts.
    yzero_memory(internal_shader->descriptor_set_layouts, sizeof(VkDescriptorSetLayout) * 2);
    for (u32 i = 0; i < internal_shader->config.descriptor_set_count; ++i) {
        VkDescriptorSetLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout_info.bindingCount = internal_shader->config.descriptor_sets[i].binding_count;
        layout_info.pBindings = internal_shader->config.descriptor_sets[i].bindings;
        result = vkCreateDescriptorSetLayout(logical_device, &layout_info, vk_allocator, &internal_shader->descriptor_set_layouts[i]);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("vulkan_shader_initialize failed creating descriptor pool: '%internal_shader'", vulkan_result_string(result, true));
            return false;
        }
    }

    if (!shader_pipeline_create(context, shader, internal_shader->stages, internal_shader->config.cull_mode, &internal_shader->pipeline)) {
        PRINT_ERROR("Failed to load graphics pipeline for object shader.");
        return false;
    }

    // Grab the UBO alignment requirement from the device.
    shader->required_ubo_alignment = context->device.properties.limits.minUniformBufferOffsetAlignment;

    // Make sure the UBO is aligned according to device requirements.
    shader->global_ubo_stride = get_aligned(shader->global_ubo_size, shader->required_ubo_alignment);
    shader->ubo_stride = get_aligned(shader->ubo_size, shader->required_ubo_alignment);

    // Uniform  buffer.
    // TODO: max count should be configurable, or perhaps long term support of buffer resizing.
    // One global region per possible swapchain image (or XR eye image), so a frame (or the other eye)
    // never overwrites globals still in use and swapchain recreation growth stays valid.
    u64 total_buffer_size = shader->global_ubo_stride * VULKAN_MAX_SWAPCHAIN_IMAGES + (shader->ubo_stride * VULKAN_MAX_MATERIAL_COUNT);  // globals + (locals)
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, total_buffer_size, true, &internal_shader->uniform_buffer)) {
        PRINT_ERROR("Vulkan buffer creation failed for object shader.");
        return false;
    }
    renderer_renderbuffer_bind(&internal_shader->uniform_buffer, 0);

    // Allocate space for the global UBOs, which should occupy the _stride_ space, _not_ the actual size used.
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (!renderer_renderbuffer_allocate(&internal_shader->uniform_buffer, shader->global_ubo_stride, &internal_shader->global_ubo_offsets[i])) {
            PRINT_ERROR("Failed to allocate space for the uniform buffer!");
            return false;
        }
    }
    shader->global_ubo_offset = internal_shader->global_ubo_offsets[0];

    // Map the entire buffer'internal_shader memory.
    internal_shader->mapped_uniform_buffer_block = vulkan_buffer_map_memory(plugin, &internal_shader->uniform_buffer, 0, VK_WHOLE_SIZE);

    // Allocate global descriptor sets, one per possible swapchain image. Global is always the first set.
    VkDescriptorSetLayout global_layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        global_layouts[i] = internal_shader->descriptor_set_layouts[DESC_SET_INDEX_GLOBAL];
    }

    VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc_info.descriptorPool = internal_shader->descriptor_pool;
    alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    alloc_info.pSetLayouts = global_layouts;
    VK_CHECK(vkAllocateDescriptorSets(context->device.logical_device, &alloc_info, internal_shader->global_descriptor_sets));

    // Allocate per-sampler dirty-tracking states for global samplers.
    if (internal_shader->global_uniform_sampler_count > 0) {
        internal_shader->global_sampler_states = yallocate_aligned(
            sizeof(VULKAN_SAMPLER_DESCRIPTOR_STATE) * internal_shader->global_uniform_sampler_count,
            8,
            MEMORY_TAG_ARRAY);
        for (u32 i = 0; i < internal_shader->global_uniform_sampler_count; ++i) {
            for (u32 j = 0; j < VULKAN_MAX_SWAPCHAIN_IMAGES; ++j) {
                internal_shader->global_sampler_states[i].texture_ids[j] = INVALID_ID;
                internal_shader->global_sampler_states[i].texture_generations[j] = INVALID_ID;
                internal_shader->global_sampler_states[i].sampler_ids[j] = INVALID_ID;
            }
        }
    } else {
        internal_shader->global_sampler_states = 0;
    }

    // Write static global UBO descriptors once per possible swapchain image.
    if (internal_shader->global_uniform_count > 0) {
        VkDescriptorBufferInfo global_buffer_infos[VULKAN_MAX_SWAPCHAIN_IMAGES];
        VkWriteDescriptorSet global_writes[VULKAN_MAX_SWAPCHAIN_IMAGES];
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            global_buffer_infos[i] = (VkDescriptorBufferInfo){0};
            global_buffer_infos[i].buffer = ((VULKAN_BUFFER*)internal_shader->uniform_buffer.internal_data)->handle;
            global_buffer_infos[i].offset = internal_shader->global_ubo_offsets[i];
            global_buffer_infos[i].range = shader->global_ubo_stride;

            global_writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            global_writes[i].dstSet = internal_shader->global_descriptor_sets[i];
            global_writes[i].dstBinding = 0;
            global_writes[i].dstArrayElement = 0;
            global_writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            global_writes[i].descriptorCount = 1;
            global_writes[i].pBufferInfo = &global_buffer_infos[i];
        }
        vkUpdateDescriptorSets(context->device.logical_device, VULKAN_MAX_SWAPCHAIN_IMAGES, global_writes, 0, 0);
    }

    // Each swapchain image has its own lights, always in the same place.
    if (internal_shader->config.light_grid_binding != INVALID_ID) {
        if (!vulkan_light_grid_buffer_ensure(plugin)) {
            return false;
        }
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            VkDescriptorBufferInfo info = vulkan_light_grid_descriptor_get(context, i);
            VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = internal_shader->global_descriptor_sets[i];
            write.dstBinding = internal_shader->config.light_grid_binding;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &info;
            vkUpdateDescriptorSets(context->device.logical_device, 1, &write, 0, 0);
        }
    }

    return true;
}

#ifdef _DEBUG
#define SHADER_VERIFY_SHADER_ID(shader_id)                                        \
    if (shader_id == INVALID_ID || context->shaders[shader_id].id == INVALID_ID) { \
        return false;                                                             \
    }
#else
#define SHADER_VERIFY_SHADER_ID(shader_id)  // do nothing
#endif

b8 vulkan_renderer_shader_use(RENDERER_PLUGIN* plugin, SHADER* shader) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal_shader = shader->internal_data;
    if (context->bound_pipeline != internal_shader->pipeline.handle) {
        vulkan_pipeline_bind(vulkan_command_buffer_current(context), VK_PIPELINE_BIND_POINT_GRAPHICS, &internal_shader->pipeline);
        context->bound_pipeline = internal_shader->pipeline.handle;
    }
    if (context->bound_pipeline_layout != internal_shader->pipeline.pipeline_layout) {
        context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
        context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
        context->bound_pipeline_layout = internal_shader->pipeline.pipeline_layout;
    }
    return true;
}

static b8 shader_variant_create(VULKAN_CONTEXT* context, SHADER* shader, u32 variant) {
    VULKAN_SHADER* internal = shader->internal_data;
    VULKAN_SHADER_STAGE stages[VULKAN_SHADER_MAX_STAGES];
    yzero_memory(stages, sizeof(stages));
    b8 result = true;
    for (u32 i = 0; i < internal->config.stage_count && result; ++i) {
        result = vulkan_create_shader_module(context, shader, internal->config.stages[i], variant, &stages[i]);
    }
    const E_FACE_CULL_MODE cull_mode = (variant & SHADER_VARIANT_DOUBLE_SIDED) ? FACE_CULL_MODE_NONE : internal->config.cull_mode;
    result = result && shader_pipeline_create(context, shader, stages, cull_mode, &internal->variants[variant]);
    for (u32 i = 0; i < internal->config.stage_count; ++i) {
        if (stages[i].handle) vkDestroyShaderModule(context->device.logical_device, stages[i].handle, context->allocator);
    }
    if (!result) PRINT_ERROR("Variant %u of shader '%s' could not be made.", variant, shader->name);
    return result;
}

b8 vulkan_renderer_shader_variant_use(RENDERER_PLUGIN* plugin, SHADER* shader, u32 variant) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = shader->internal_data;
    VULKAN_PIPELINE* pipeline = variant ? &internal->variants[variant] : &internal->pipeline;
    if (!pipeline->handle) {
        if (internal->variant_failed[variant]) return false;
        internal->variant_failed[variant] = !shader_variant_create(context, shader, variant);
        if (internal->variant_failed[variant]) return false;
    }
    // The layouts of all variants are the same, so descriptor sets stay bound.
    if (context->bound_pipeline != pipeline->handle) {
        vulkan_pipeline_bind(vulkan_command_buffer_current(context), VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        context->bound_pipeline = pipeline->handle;
    }
    return true;
}

E_RHI_SHADER_STATUS vulkan_renderer_shader_variant_prepare(RENDERER_PLUGIN* plugin, SHADER* shader, u32 variant) {
    VULKAN_SHADER* internal = shader->internal_data;
    if (variant && !internal->variants[variant].handle && !internal->variant_failed[variant]) {
        internal->variant_failed[variant] = !shader_variant_create((VULKAN_CONTEXT*)plugin->internal_context, shader, variant);
    }
    return internal->variant_failed[variant] ? RHI_SHADER_FAILED : RHI_SHADER_READY;
}

b8 vulkan_renderer_shader_bind_globals(RENDERER_PLUGIN* plugin, SHADER* s) {
    if (!s) {
        return false;
    }

    // Each swapchain image (or XR eye image) has its own globals.
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = s->internal_data;
    s->bound_ubo_offset = (u32)internal->global_ubo_offsets[context->image_index];
    return true;
}

b8 vulkan_renderer_shader_bind_instance(RENDERER_PLUGIN* plugin, SHADER* s, u32 instance_id) {
    if (!s) {
        PRINT_ERROR("vulkan_shader_bind_instance requires a valid pointer to a shader.");
        return false;
    }
    VULKAN_SHADER* internal = s->internal_data;

    s->bound_instance_id = instance_id;
    VULKAN_SHADER_INSTANCE_STATE* object_state = &internal->instance_states[instance_id];
    s->bound_ubo_offset = object_state->offset;
    return true;
}

b8 vulkan_renderer_shader_apply_globals(RENDERER_PLUGIN* plugin, SHADER* s) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    u32 image_index = context->image_index;
    VULKAN_SHADER* internal = s->internal_data;
    VkCommandBuffer command_buffer = vulkan_command_buffer_current(context)->handle;
    VkDescriptorSet global_descriptor = internal->global_descriptor_sets[image_index];

    // Update global image samplers when their texture/generation/sampler changed for this swapchain image.
    if (internal->global_uniform_sampler_count > 0) {
        u8 sampler_binding_index = internal->config.descriptor_sets[DESC_SET_INDEX_GLOBAL].sampler_binding_index;
        u32 total_sampler_count = internal->global_uniform_sampler_count;
        if (total_sampler_count > VULKAN_SHADER_MAX_GLOBAL_TEXTURES) {
            PRINT_ERROR("vulkan_renderer_shader_apply_globals: global sampler count %u exceeds max %u.", total_sampler_count, VULKAN_SHADER_MAX_GLOBAL_TEXTURES);
            return false;
        }

        VkDescriptorImageInfo image_infos[VULKAN_SHADER_MAX_GLOBAL_TEXTURES] = {0};
        b8 samplers_dirty = false;
        for (u32 i = 0; i < total_sampler_count; ++i) {
            TEXTURE_MAP* map = s->global_texture_maps[i];
            TEXTURE* t = (map && map->texture) ? map->texture : texture_system_get_default_texture();

            if (t->generation == INVALID_ID) {
                t = map ? texture_system_get_default_for_use(map->use) : texture_system_get_default_texture();
            }

            u32 tex_id = t->id;
            u32 tex_gen = t->generation;
            u32 samp_id = map ? (u32)(uintptr_t)map->internal_data : RHI_HANDLE_INVALID_ID;

            if (!internal->global_sampler_states ||
                internal->global_sampler_states[i].texture_ids[image_index] != tex_id ||
                internal->global_sampler_states[i].texture_generations[image_index] != tex_gen ||
                internal->global_sampler_states[i].sampler_ids[image_index] != samp_id) {
                samplers_dirty = true;
                if (internal->global_sampler_states) {
                    internal->global_sampler_states[i].texture_ids[image_index] = tex_id;
                    internal->global_sampler_states[i].texture_generations[image_index] = tex_gen;
                    internal->global_sampler_states[i].sampler_ids[image_index] = samp_id;
                }
            }

            VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;
            image_infos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            image_infos[i].imageView = image->view;
            image_infos[i].sampler = vulkan_sampler_get(context, (RHI_SAMPLER){samp_id});
        }

        if (samplers_dirty) {
            VkWriteDescriptorSet writes[VULKAN_SHADER_MAX_GLOBAL_TEXTURES];
            for (u32 i = 0; i < total_sampler_count; ++i) {
                writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                writes[i].dstSet = global_descriptor;
                writes[i].dstBinding = sampler_binding_index + i;
                writes[i].dstArrayElement = 0;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                writes[i].descriptorCount = 1;
                writes[i].pImageInfo = &image_infos[i];
            }
            vkUpdateDescriptorSets(context->device.logical_device, total_sampler_count, writes, 0, 0);
        }
    }

    // Global UBO descriptors are written once during shader initialization.
    if (context->bound_descriptor_sets[0] != global_descriptor || context->bound_pipeline_layout != internal->pipeline.pipeline_layout) {
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, internal->pipeline.pipeline_layout, 0, 1, &global_descriptor, 0, 0);
        context->bound_descriptor_sets[0] = global_descriptor;
    }
    return true;
}

b8 vulkan_renderer_shader_apply_instance(RENDERER_PLUGIN* plugin, SHADER* s, b8 needs_update) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = s->internal_data;

    if (internal->instance_uniform_count < 1 && internal->instance_uniform_sampler_count < 1) {
        PRINT_ERROR("This shader does not use instances.");
        return false;
    }

    u32 image_index = context->image_index;
    VkCommandBuffer command_buffer = vulkan_command_buffer_current(context)->handle;

    // Obtain instance data.
    VULKAN_SHADER_INSTANCE_STATE* object_state = &internal->instance_states[s->bound_instance_id];
    VkDescriptorSet object_descriptor_set = object_state->descriptor_set_state.descriptor_sets[image_index];

    if (needs_update) {
        VkWriteDescriptorSet descriptor_writes[2];  // Always a max of 2 descriptor sets.
        yzero_memory(descriptor_writes, sizeof(VkWriteDescriptorSet) * 2);
        u32 descriptor_count = 0;
        u32 descriptor_index = 0;

        VkDescriptorBufferInfo buffer_info = {0};
        VkDescriptorImageInfo image_infos[VULKAN_SHADER_MAX_GLOBAL_TEXTURES] = {0};

        // Descriptor 0 - Uniform buffer
        if (internal->instance_uniform_count > 0) {
            // Only do this if the descriptor has not yet been updated.
            u8* instance_ubo_generation = &(object_state->descriptor_set_state.descriptor_states[descriptor_index].generations[image_index]);
            // TODO: determine if update is required.
            if (*instance_ubo_generation == INVALID_ID_U8 /*|| *global_ubo_generation != material->generation*/) {
                buffer_info.buffer = ((VULKAN_BUFFER*)internal->uniform_buffer.internal_data)->handle;
                buffer_info.offset = object_state->offset;
                buffer_info.range = s->ubo_stride;

                VkWriteDescriptorSet ubo_descriptor = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                ubo_descriptor.dstSet = object_descriptor_set;
                ubo_descriptor.dstBinding = descriptor_index;
                ubo_descriptor.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                ubo_descriptor.descriptorCount = 1;
                ubo_descriptor.pBufferInfo = &buffer_info;

                descriptor_writes[descriptor_count] = ubo_descriptor;
                descriptor_count++;

                // Update the frame generation. In this case it is only needed once since this is a buffer.
                *instance_ubo_generation = 1;  // material->generation; TODO: some generation from... somewhere
            }
            descriptor_index++;
        }

        // Iterate samplers.
        if (internal->instance_uniform_sampler_count > 0) {
            u32 total_sampler_count = internal->instance_uniform_sampler_count;
            b8 samplers_dirty = false;
            for (u32 i = 0; i < total_sampler_count; ++i) {
                TEXTURE_MAP* map = internal->instance_states[s->bound_instance_id].instance_texture_maps[i];
                TEXTURE* t = map->texture;

                // Ensure the texture is valid.
                if (t->generation == INVALID_ID) {
                    t = texture_system_get_default_for_use(map->use);
                }

                u32 tex_id = t->id;
                u32 tex_gen = t->generation;
                u32 samp_id = (u32)(uintptr_t)map->internal_data;

                if (!object_state->sampler_states ||
                    object_state->sampler_states[i].texture_ids[image_index] != tex_id ||
                    object_state->sampler_states[i].texture_generations[image_index] != tex_gen ||
                    object_state->sampler_states[i].sampler_ids[image_index] != samp_id) {
                    samplers_dirty = true;
                    if (object_state->sampler_states) {
                        object_state->sampler_states[i].texture_ids[image_index] = tex_id;
                        object_state->sampler_states[i].texture_generations[image_index] = tex_gen;
                        object_state->sampler_states[i].sampler_ids[image_index] = samp_id;
                    }
                }

                VULKAN_IMAGE* image = (VULKAN_IMAGE*)t->internal_data;
                image_infos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                image_infos[i].imageView = image->view;
                image_infos[i].sampler = vulkan_sampler_get(context, (RHI_SAMPLER){samp_id});
            }

            if (samplers_dirty) {
                // With one binding per texture (WGSL), Vulkan continues the write into the following bindings.
                VkWriteDescriptorSet sampler_descriptor = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                sampler_descriptor.dstSet = object_descriptor_set;
                sampler_descriptor.dstBinding = descriptor_index;
                sampler_descriptor.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                sampler_descriptor.descriptorCount = total_sampler_count;
                sampler_descriptor.pImageInfo = image_infos;

                descriptor_writes[descriptor_count] = sampler_descriptor;
                descriptor_count++;
            }
        }

        if (descriptor_count > 0) {
            vkUpdateDescriptorSets(context->device.logical_device, descriptor_count, descriptor_writes, 0, 0);
        }
    }

    // Bind the descriptor set to be updated, or in case the shader changed.
    if (context->bound_descriptor_sets[1] != object_descriptor_set || context->bound_pipeline_layout != internal->pipeline.pipeline_layout) {
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, internal->pipeline.pipeline_layout, 1, 1, &object_descriptor_set, 0, 0);
        context->bound_descriptor_sets[1] = object_descriptor_set;
    }
    return true;
}

static VkSamplerAddressMode vulkan_convert_repeat_type(const char* axis, E_TEXTURE_REPEAT repeat) {
    switch (repeat) {
        case TEXTURE_REPEAT_REPEAT:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case TEXTURE_REPEAT_MIRRORED_REPEAT:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case TEXTURE_REPEAT_CLAMP_TO_EDGE:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case TEXTURE_REPEAT_CLAMP_TO_BORDER:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        default:
            PRINT_WARNING("vulkan_convert_repeat_type(axis='%s') Type '%x' not supported, defaulting to repeat.", axis, repeat);
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

static VkFilter vulkan_convert_filter_type(const char* op, E_TEXTURE_FILTER filter) {
    switch (filter) {
        case TEXTURE_FILTER_MODE_NEAREST:
            return VK_FILTER_NEAREST;
        case TEXTURE_FILTER_MODE_LINEAR:
            return VK_FILTER_LINEAR;
        default:
            PRINT_WARNING("vulkan_convert_filter_type(op='%s'): Unsupported filter type '%x', defaulting to linear.", op, filter);
            return VK_FILTER_LINEAR;
    }
}

RHI_SAMPLER vulkan_renderer_sampler_create(RENDERER_PLUGIN* plugin, const RHI_SAMPLER_DESC* desc) {
    RHI_SAMPLER invalid = {RHI_HANDLE_INVALID_ID};
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !desc) {
        return invalid;
    }

    u32 slot = VULKAN_MAX_SAMPLERS;
    for (u32 i = 0; i < VULKAN_MAX_SAMPLERS; ++i) {
        if (context->samplers[i] == VK_NULL_HANDLE) {
            slot = i;
            break;
        }
    }
    if (slot == VULKAN_MAX_SAMPLERS) {
        PRINT_ERROR("Vulkan sampler pool exhausted (%u entries).", VULKAN_MAX_SAMPLERS);
        return invalid;
    }

    VkSamplerCreateInfo sampler_info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler_info.minFilter = vulkan_convert_filter_type("min", desc->min_filter);
    sampler_info.magFilter = vulkan_convert_filter_type("mag", desc->mag_filter);
    sampler_info.addressModeU = vulkan_convert_repeat_type("U", desc->repeat_u);
    sampler_info.addressModeV = vulkan_convert_repeat_type("V", desc->repeat_v);
    sampler_info.addressModeW = vulkan_convert_repeat_type("W", desc->repeat_w);

    b8 use_aniso = (desc->max_anisotropy > 1.0f && context->device.features.samplerAnisotropy);
    sampler_info.anisotropyEnable = use_aniso ? VK_TRUE : VK_FALSE;
    sampler_info.maxAnisotropy = use_aniso ? desc->max_anisotropy : 1.0f;
    sampler_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    sampler_info.unnormalizedCoordinates = VK_FALSE;
    sampler_info.compareEnable = VK_FALSE;
    sampler_info.compareOp = VK_COMPARE_OP_ALWAYS;
    sampler_info.mipmapMode = desc->min_filter == TEXTURE_FILTER_MODE_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.mipLodBias = 0.0f;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod = VK_LOD_CLAMP_NONE;

    VkResult result = vkCreateSampler(context->device.logical_device, &sampler_info, context->allocator, &context->samplers[slot]);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("Error creating texture sampler: %s", vulkan_result_string(result, true));
        context->samplers[slot] = VK_NULL_HANDLE;
        return invalid;
    }

    return (RHI_SAMPLER){slot + 1};
}

void vulkan_renderer_sampler_destroy(RENDERER_PLUGIN* plugin, RHI_SAMPLER sampler) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || sampler.id == RHI_HANDLE_INVALID_ID || sampler.id > VULKAN_MAX_SAMPLERS) {
        return;
    }
    VkSampler handle = context->samplers[sampler.id - 1];
    if (handle != VK_NULL_HANDLE) {
        vkDestroySampler(context->device.logical_device, handle, context->allocator);
        context->samplers[sampler.id - 1] = VK_NULL_HANDLE;
    }
}

b8 vulkan_renderer_shader_instance_resources_acquire(RENDERER_PLUGIN* plugin, SHADER* s, TEXTURE_MAP** maps, u32* out_instance_id) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = s->internal_data;
    // TODO: dynamic
    *out_instance_id = INVALID_ID;
    for (u32 i = 0; i < 1024; ++i) {
        if (internal->instance_states[i].id == INVALID_ID) {
            internal->instance_states[i].id = i;
            *out_instance_id = i;
            break;
        }
    }
    if (*out_instance_id == INVALID_ID) {
        PRINT_ERROR("vulkan_shader_instance_resources_acquire failed to acquire new id");
        return false;
    }

    VULKAN_SHADER_INSTANCE_STATE* instance_state = &internal->instance_states[*out_instance_id];
    // Only setup if the shader actually requires it.
    if (s->instance_texture_count > 0) {
        u32 instance_texture_count = internal->instance_uniform_sampler_count;
        // Wipe out the memory for the entire array, even if it isn't all used.
        instance_state->instance_texture_maps = yallocate_aligned(sizeof(TEXTURE_MAP*) * s->instance_texture_count, 8, MEMORY_TAG_ARRAY);
        TEXTURE* default_texture = texture_system_get_default_texture();
        ycopy_memory(instance_state->instance_texture_maps, maps, sizeof(TEXTURE_MAP*) * s->instance_texture_count);
        // Set unassigned texture pointers to default until assigned.
        for (u32 i = 0; i < instance_texture_count; ++i) {
            if (!maps[i]->texture) {
                instance_state->instance_texture_maps[i]->texture = default_texture;
            }
        }
        instance_state->sampler_states = yallocate_aligned(sizeof(VULKAN_SAMPLER_DESCRIPTOR_STATE) * s->instance_texture_count, 8, MEMORY_TAG_ARRAY);
        for (u32 i = 0; i < s->instance_texture_count; ++i) {
            for (u32 j = 0; j < VULKAN_MAX_SWAPCHAIN_IMAGES; ++j) {
                instance_state->sampler_states[i].texture_ids[j] = INVALID_ID;
                instance_state->sampler_states[i].texture_generations[j] = INVALID_ID;
                instance_state->sampler_states[i].sampler_ids[j] = INVALID_ID;
            }
        }
    } else {
        instance_state->sampler_states = 0;
    }
    // Allocate some space in the UBO - by the stride, not the size.
    u64 size = s->ubo_stride;
    if (size > 0) {
        if (!renderer_renderbuffer_allocate(&internal->uniform_buffer, size, &instance_state->offset)) {
            PRINT_ERROR("vulkan_material_shader_acquire_resources failed to acquire ubo space");
            return false;
        }
    }

    VULKAN_SHADER_DESCRIPTOR_SET_STATE* set_state = &instance_state->descriptor_set_state;

    // Each descriptor binding in the set
    u32 binding_count = internal->config.descriptor_sets[DESC_SET_INDEX_INSTANCE].binding_count;
    yzero_memory(set_state->descriptor_states, sizeof(VULKAN_DESCRIPTOR_STATE) * VULKAN_SHADER_MAX_BINDINGS);
    for (u32 i = 0; i < binding_count; ++i) {
        for (u32 j = 0; j < VULKAN_MAX_SWAPCHAIN_IMAGES; ++j) {
            set_state->descriptor_states[i].generations[j] = INVALID_ID_U8;
            set_state->descriptor_states[i].ids[j] = INVALID_ID;
        }
    }

    // Allocate one descriptor set per possible swapchain image.
    VkDescriptorSetLayout layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        layouts[i] = internal->descriptor_set_layouts[DESC_SET_INDEX_INSTANCE];
    }

    VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc_info.descriptorPool = internal->descriptor_pool;
    alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    alloc_info.pSetLayouts = layouts;
    VkResult result = vkAllocateDescriptorSets(
        context->device.logical_device,
        &alloc_info,
        instance_state->descriptor_set_state.descriptor_sets);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Error allocating instance descriptor sets in shader: '%s'.", vulkan_result_string(result, true));
        return false;
    }

    return true;
}

b8 vulkan_renderer_shader_instance_resources_release(RENDERER_PLUGIN* plugin, SHADER* s, u32 instance_id) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = s->internal_data;
    VULKAN_SHADER_INSTANCE_STATE* instance_state = &internal->instance_states[instance_id];

    // Wait for any pending operations using the descriptor set to finish.
    vkDeviceWaitIdle(context->device.logical_device);

    // Free the descriptor sets (one per possible swapchain image)
    VkResult result = vkFreeDescriptorSets(
        context->device.logical_device,
        internal->descriptor_pool,
        VULKAN_MAX_SWAPCHAIN_IMAGES,
        instance_state->descriptor_set_state.descriptor_sets);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Error freeing object shader descriptor sets!");
    }

    // Destroy descriptor states.
    yzero_memory(instance_state->descriptor_set_state.descriptor_states, sizeof(VULKAN_DESCRIPTOR_STATE) * VULKAN_SHADER_MAX_BINDINGS);

    if (instance_state->sampler_states) {
        yfree(instance_state->sampler_states);
        instance_state->sampler_states = 0;
    }

    if (instance_state->instance_texture_maps) {
        yfree(instance_state->instance_texture_maps);
        instance_state->instance_texture_maps = 0;
    }

    if (s->ubo_stride != 0) {
        if (!renderer_renderbuffer_free(&internal->uniform_buffer, s->ubo_stride, instance_state->offset)) {
            PRINT_ERROR("vulkan_renderer_shader_instance_resources_release failed to free range from renderbuffer.");
        }
    }
    instance_state->offset = INVALID_ID;
    instance_state->id = INVALID_ID;

    return true;
}

b8 vulkan_renderer_uniform_set(RENDERER_PLUGIN* plugin, SHADER* s, SHADER_UNIFORM* uniform, const void* value) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_SHADER* internal = s->internal_data;
    if (shader_uniform_type_is_sampler(uniform->type)) {
        if (uniform->scope == SHADER_SCOPE_GLOBAL) {
            s->global_texture_maps[uniform->location] = (TEXTURE_MAP*)value;
        } else {
            internal->instance_states[s->bound_instance_id].instance_texture_maps[uniform->location] = (TEXTURE_MAP*)value;
        }
    } else {
        if (uniform->scope == SHADER_SCOPE_LOCAL) {
            // Is local, using push constants. Do this immediately.
            VkCommandBuffer command_buffer = vulkan_command_buffer_current(context)->handle;
            vkCmdPushConstants(command_buffer, internal->pipeline.pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, uniform->offset, uniform->size, value);
        } else {
            // Map the appropriate memory location and copy the data over.
            u64 addr = (u64)internal->mapped_uniform_buffer_block;
            addr += s->bound_ubo_offset + uniform->offset;
            ycopy_memory((void*)addr, value, uniform->size);
            if (addr) {
            }
        }
    }
    return true;
}
b8 vulkan_shader_after_renderpass(RENDERER_PLUGIN* plugin, struct SHADER *shader){
    return true;
}

b8 vulkan_renderpass_create(RENDERER_PLUGIN* plugin, const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    out_renderpass->internal_data = yallocate_aligned(sizeof(VULKAN_RENDERPASS), 8, MEMORY_TAG_RENDERER);
    VULKAN_RENDERPASS* internal_data = (VULKAN_RENDERPASS*)out_renderpass->internal_data;
    yzero_memory(internal_data, sizeof(VULKAN_RENDERPASS));

    internal_data->depth = config->depth;
    internal_data->stencil = config->stencil;
    internal_data->view_mask = out_renderpass->eye_count > 1 ? (1u << out_renderpass->eye_count) - 1u : 0;

    //START Populate dynamic rendering attachment format metadata.
    for (u32 i = 0; i < config->target.attachment_count; ++i) {
        RENDER_TARGET_ATTACHMENT_CONFIG* attachment_config = &config->target.attachments[i];
        if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
            if (internal_data->color_attachment_count >= VULKAN_MAX_COLOR_ATTACHMENTS) {
                PRINT_ERROR("vulkan_renderpass_create: exceeded VULKAN_MAX_COLOR_ATTACHMENTS (%u).", VULKAN_MAX_COLOR_ATTACHMENTS);
                return false;
            }
            VkFormat fmt = attachment_config->is_hdr
                ? VK_FORMAT_R16G16B16A16_SFLOAT
                : (attachment_config->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT
                    ? context->swapchain.image_format.format
                    : VK_FORMAT_R8G8B8A8_UNORM);
            internal_data->color_attachment_formats[internal_data->color_attachment_count++] = fmt;
            // Only sky and world: they cost the most, and the UI stays sharp everywhere. The map is made for images of the eyes' size.
            internal_data->is_foveated |= internal_data->view_mask && attachment_config->is_hdr && vulkan_xr_has_foveation() &&
                                          attachment_config->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
            if (attachment_config->present_after && !vulkan_xr_enabled()) {
                internal_data->present_after = true;
            }
        } else if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
            internal_data->has_depth_attachment = true;
            internal_data->depth_attachment_format = context->device.depth_format;
        }
    }

    if (vulkan_use_dynamic_rendering(context)) {
        internal_data->handle = VK_NULL_HANDLE;
        return true;
    }
    //END Populate dynamic rendering attachment format metadata.

    // Main subpass
    VkSubpassDescription subpass = {0};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;

    // Attachments.
    VkAttachmentDescription* attachment_descriptions = darray_create(VkAttachmentDescription);
    VkAttachmentDescription* colour_attachment_descs = darray_create(VkAttachmentDescription);
    VkAttachmentDescription* depth_attachment_descs = darray_create(VkAttachmentDescription);

    // Can always just look at the first target since they are all the same (one per frame).
    // render_target* target = &out_renderpass->targets[0];
    for (u32 i = 0; i < config->target.attachment_count; ++i) {
        RENDER_TARGET_ATTACHMENT_CONFIG* attachment_config = &config->target.attachments[i];

        VkAttachmentDescription attachment_desc = {0};
        if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
            // Colour attachment.
            b8 do_clear_colour = (out_renderpass->clear_flags & RENDERPASS_CLEAR_COLOR_BUFFER_FLAG) != 0;

            if (attachment_config->is_hdr) {
                attachment_desc.format = VK_FORMAT_R16G16B16A16_SFLOAT;
            } else if (attachment_config->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT) {
                attachment_desc.format = context->swapchain.image_format.format;
            } else {
                // TODO: configurable format?
                attachment_desc.format = VK_FORMAT_R8G8B8A8_UNORM;
            }

            attachment_desc.samples = VK_SAMPLE_COUNT_1_BIT;
            // attachment_desc.loadOp = do_clear_colour ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;

            // Determine which load operation to use.
            if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE) {
                // If we don't care, the only other thing that needs checking is if the attachment is being cleared.
                attachment_desc.loadOp = do_clear_colour ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            } else {
                // If we are loading, check if we are also clearing. This combination doesn't make sense, and should be warned about.
                if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD) {
                    if (do_clear_colour) {
                        PRINT_WARNING("Colour attachment load operation set to load, but is also set to clear. This combination is invalid, and will err toward clearing. Verify attachment configuration.");
                        attachment_desc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                    } else {
                        attachment_desc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    }
                } else {
                    PRINT_ERROR("Invalid and unsupported combination of load operation (0x%x) and clear flags (0x%x) for color attachment.", attachment_desc.loadOp, out_renderpass->clear_flags);
                    return false;
                }
            }

            // Determine which store operation to use.
            if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE) {
                attachment_desc.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            } else if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE) {
                attachment_desc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            } else {
                PRINT_ERROR("Invalid store operation (0x%x) set for depth attachment. Check configuration.", attachment_config->store_operation);
                return false;
            }

            // NOTE: these will never be used on a color attachment.
            attachment_desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment_desc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            // If loading, that means coming from another pass, meaning the format should be VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL. Otherwise it is undefined.
            attachment_desc.initialLayout = attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;

            // If this is the last pass writing to this attachment, present after should be set to true.
            // XR compositors take eye images in COLOR_ATTACHMENT_OPTIMAL.
            b8 present = attachment_config->present_after && !vulkan_xr_enabled();
            attachment_desc.finalLayout = present ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // Transitioned to after the render pass
            attachment_desc.flags = 0;

            // Push to color attachments array.
            darray_push(colour_attachment_descs, attachment_desc);
        } else if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
            // Depth attachment.
            b8 do_clear_depth = (out_renderpass->clear_flags & RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG) != 0;

            if (attachment_config->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT) {
                attachment_desc.format = context->device.depth_format;
            } else {
                // TODO: There may be a more optimal format to use when not the default depth target.
                attachment_desc.format = context->device.depth_format;
            }

            attachment_desc.samples = VK_SAMPLE_COUNT_1_BIT;
            // Determine which load operation to use.
            if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE) {
                // If we don't care, the only other thing that needs checking is if the attachment is being cleared.
                attachment_desc.loadOp = do_clear_depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            } else {
                // If we are loading, check if we are also clearing. This combination doesn't make sense, and should be warned about.
                if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD) {
                    if (do_clear_depth) {
                        PRINT_WARNING("Depth attachment load operation set to load, but is also set to clear. This combination is invalid, and will err toward clearing. Verify attachment configuration.");
                        attachment_desc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                    } else {
                        attachment_desc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    }
                } else {
                    PRINT_ERROR("Invalid and unsupported combination of load operation (0x%x) and clear flags (0x%x) for depth attachment.", attachment_desc.loadOp, out_renderpass->clear_flags);
                    return false;
                }
            }

            // Determine which store operation to use.
            if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE) {
                attachment_desc.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            } else if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE) {
                attachment_desc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            } else {
                PRINT_ERROR("Invalid store operation (0x%x) set for depth attachment. Check configuration.", attachment_config->store_operation);
                return false;
            }

            // TODO: Configurability for stencil attachments.
            attachment_desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment_desc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            // If coming from a previous pass, should already be VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL. Otherwise undefined.
            attachment_desc.initialLayout = attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
            // Final layout for depth stencil attachments is always this.
            attachment_desc.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            // Push to color attachments array.
            darray_push(depth_attachment_descs, attachment_desc);
        }
        // Push to general array.
        darray_push(attachment_descriptions, attachment_desc);
    }

    // Setup the attachment references.
    u32 attachments_added = 0;

    // Colour attachment reference.
    VkAttachmentReference* colour_attachment_references = 0;
    u32 colour_attachment_count = darray_length(colour_attachment_descs);
    if (colour_attachment_count > 0) {
        colour_attachment_references = yallocate(sizeof(VkAttachmentReference) * colour_attachment_count, MEMORY_TAG_ARRAY);
        for (u32 i = 0; i < colour_attachment_count; ++i) {
            colour_attachment_references[i].attachment = attachments_added;  // Attachment description array index
            colour_attachment_references[i].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachments_added++;
        }

        subpass.colorAttachmentCount = colour_attachment_count;
        subpass.pColorAttachments = colour_attachment_references;
    } else {
        subpass.colorAttachmentCount = 0;
        subpass.pColorAttachments = 0;
    }

    // Depth attachment reference.
    VkAttachmentReference* depth_attachment_references = 0;
    u32 depth_attachment_count = darray_length(depth_attachment_descs);
    if (depth_attachment_count > 0) {
        YASSERT_MSG(depth_attachment_count == 1, "Multiple depth attachments not supported.");
        depth_attachment_references = yallocate(sizeof(VkAttachmentReference) * depth_attachment_count, MEMORY_TAG_ARRAY);
        for (u32 i = 0; i < depth_attachment_count; ++i) {
            depth_attachment_references[i].attachment = attachments_added;  // Attachment description array index
            depth_attachment_references[i].layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            attachments_added++;
        }

        // Depth stencil data.
        subpass.pDepthStencilAttachment = depth_attachment_references;
    } else {

        subpass.pDepthStencilAttachment = 0;
    }

    // Input from a shader
    subpass.inputAttachmentCount = 0;
    subpass.pInputAttachments = 0;

    // Attachments used for multisampling color attachments
    subpass.pResolveAttachments = 0;

    // Attachments not used in this subpass, but must be preserved for the next.
    subpass.preserveAttachmentCount = 0;
    subpass.pPreserveAttachments = 0;

    // Render pass dependencies. TODO: make this configurable.
    VkSubpassDependency dependency = {0};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    // Attachments are shared by all frames: earlier frames have to be done writing and sampling them.
    VkPipelineStageFlags attachment_stages =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependency.srcStageMask = attachment_stages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependency.dstStageMask = attachment_stages;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependency.dependencyFlags = 0;

    // Render pass create.
    VkRenderPassCreateInfo render_pass_create_info = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    render_pass_create_info.attachmentCount = darray_length(attachment_descriptions);
    render_pass_create_info.pAttachments = attachment_descriptions;
    render_pass_create_info.subpassCount = 1;
    render_pass_create_info.pSubpasses = &subpass;
    render_pass_create_info.dependencyCount = 1;
    render_pass_create_info.pDependencies = &dependency;
    render_pass_create_info.pNext = 0;
    render_pass_create_info.flags = 0;
    VkRenderPassMultiviewCreateInfo multiview_info = {VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO};
    if (internal_data->view_mask) {
        multiview_info.subpassCount = 1;
        multiview_info.pViewMasks = &internal_data->view_mask;
        // The eyes see nearly the same.
        multiview_info.correlationMaskCount = 1;
        multiview_info.pCorrelationMasks = &internal_data->view_mask;
        render_pass_create_info.pNext = &multiview_info;
    }

    VK_CHECK(vkCreateRenderPass(context->device.logical_device, &render_pass_create_info, context->allocator, &internal_data->handle));

    // Cleanup
    if (attachment_descriptions) {
        darray_destroy(attachment_descriptions);
    }

    if (colour_attachment_descs) {
        darray_destroy(colour_attachment_descs);
    }
    if (colour_attachment_references) {
        yfree(colour_attachment_references);
    }

    if (depth_attachment_descs) {
        darray_destroy(depth_attachment_descs);
    }
    if (depth_attachment_references) {
        yfree(depth_attachment_references);
    }

    return true;
}

void vulkan_renderpass_destroy(RENDERER_PLUGIN* plugin, RENDERPASS* pass) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (pass && pass->internal_data) {
        VULKAN_RENDERPASS* internal_data = pass->internal_data;
        if (internal_data->handle != VK_NULL_HANDLE) {
            vkDestroyRenderPass(context->device.logical_device, internal_data->handle, context->allocator);
            internal_data->handle = 0;
        }
        yfree(internal_data);
        pass->internal_data = 0;
    }
}

b8 vulkan_renderer_render_target_create(RENDERER_PLUGIN* plugin, u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    ycopy_memory(out_target->attachments, attachments, sizeof(RENDER_TARGET_ATTACHMENT) * attachment_count);

    if (vulkan_use_dynamic_rendering(context)) {
        out_target->internal_framebuffer = 0;
        return true;
    }

    // Max number of attachments
    VkImageView attachment_views[32];
    for (u32 i = 0; i < attachment_count; ++i) {
        attachment_views[i] = vulkan_image_attachment_view(&attachments[i]);
    }

    VkFramebufferCreateInfo framebuffer_create_info = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebuffer_create_info.renderPass = ((VULKAN_RENDERPASS*)pass->internal_data)->handle;
    framebuffer_create_info.attachmentCount = attachment_count;
    framebuffer_create_info.pAttachments = attachment_views;
    framebuffer_create_info.width = width;
    framebuffer_create_info.height = height;
    framebuffer_create_info.layers = 1;

    VK_CHECK(vkCreateFramebuffer(context->device.logical_device, &framebuffer_create_info, context->allocator, (VkFramebuffer*)&out_target->internal_framebuffer));
    return true;
}
void vulkan_renderer_render_target_destroy(RENDERER_PLUGIN* plugin, RENDER_TARGET* target, b8 free_internal_memory) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (target) {
        if (target->internal_framebuffer) {
            vkDestroyFramebuffer(context->device.logical_device, (VkFramebuffer)target->internal_framebuffer, context->allocator);
            target->internal_framebuffer = 0;
        }
        if (free_internal_memory && target->attachments) {
            yfree(target->attachments);
            target->attachments = 0;
            target->attachment_count = 0;
        }
    }
}

void vulkan_renderer_render_target_retire(RENDERER_PLUGIN* plugin, RENDER_TARGET* target) {
    VULKAN_RETIRED* retired = target->internal_framebuffer ? retired_add((VULKAN_CONTEXT*)plugin->internal_context) : 0;
    if (retired) retired->framebuffer = (VkFramebuffer)target->internal_framebuffer;
    target->internal_framebuffer = 0;
}

TEXTURE* vulkan_renderer_window_attachment_get(RENDERER_PLUGIN* plugin, u8 index) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (index >= context->swapchain.image_count) {
        PRINT_ERROR("Attempting to get color attachment index out of range: %d. Attachment count: %d", index, context->swapchain.image_count);
        return 0;
    }

    return &context->swapchain.render_textures[index];
}

b8 vulkan_renderer_window_picture_copy(RENDERER_PLUGIN* plugin, u8 index, u8 eye, struct RENDER_BUFFER* buffer, b8* out_is_bgra) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    TEXTURE* texture = vulkan_renderer_window_attachment_get(plugin, index);
    if (!context->can_copy_pictures || !texture) {
        PRINT_ERROR("The window's pictures can't be copied.");
        return false;
    }
    VULKAN_IMAGE* image = (VULKAN_IMAGE*)texture->internal_data;
    VkCommandBuffer commands = vulkan_command_buffer_current(context)->handle;
    VkBuffer target = ((VULKAN_BUFFER*)buffer->internal_data)->handle;
    VkFormat format = context->swapchain.image_format.format;
    *out_is_bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;

    // What the last render pass left it in, and has to be in at the end of the frame.
    VkImageLayout final_layout = vulkan_xr_enabled() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkImageMemoryBarrier to_copy = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_copy.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_copy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to_copy.oldLayout = final_layout;
    to_copy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to_copy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_copy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_copy.image = image->handle;
    to_copy.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, eye, 1};
    // The last pass's own barrier ends at the bottom of the pipe, so wait for everything before.
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, 0, 0, 0, 1, &to_copy);

    VkBufferImageCopy region = {0};
    region.bufferRowLength = renderer_picture_row_size(image->width) / 4;
    region.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, eye, 1};
    region.imageExtent = (VkExtent3D){image->width, image->height, 1};
    vkCmdCopyImageToBuffer(commands, image->handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, 1, &region);

    VkImageMemoryBarrier back = to_copy;
    back.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    back.dstAccessMask = vulkan_xr_enabled() ? VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0;
    back.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    back.newLayout = final_layout;
    VkBufferMemoryBarrier to_host = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    to_host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.buffer = target;
    to_host.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(
        commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0, 0, 0, 1, &to_host, 1, &back);
    return true;
}

TEXTURE* vulkan_renderer_depth_attachment_get(RENDERER_PLUGIN* plugin, u8 index) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (index >= context->swapchain.image_count) {
        PRINT_ERROR("Attempting to get depth attachment index out of range: %d. Attachment count: %d", index, context->swapchain.image_count);
        return 0;
    }

    return &context->swapchain.depth_textures[index];
}

u8 vulkan_renderer_window_attachment_index_get(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    return (u8)context->image_index;
}

u8 vulkan_renderer_window_attachment_count_get(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    return (u8)context->swapchain.image_count;
}

u8 vulkan_renderer_xr_eye_count_get(RENDERER_PLUGIN* plugin) {
    return vulkan_xr_eye_count();
}

void vulkan_renderer_xr_foveation_set(RENDERER_PLUGIN* plugin, u32 strength) {
    (void)plugin;
    vulkan_xr_foveation_set(strength);
}

b8 vulkan_renderer_xr_eye_size_get(RENDERER_PLUGIN* plugin, u32* out_width, u32* out_height) {
    return vulkan_xr_eye_size_get(out_width, out_height);
}

b8 vulkan_renderer_xr_layer_create(RENDERER_PLUGIN* plugin, u32 width, u32 height, u32* out_layer) {
    return vulkan_xr_layer_create((VULKAN_CONTEXT*)plugin->internal_context, width, height, out_layer);
}

void vulkan_renderer_xr_layer_destroy(RENDERER_PLUGIN* plugin, u32 layer) {
    vulkan_xr_layer_destroy((VULKAN_CONTEXT*)plugin->internal_context, layer);
}

b8 vulkan_renderer_xr_layer_copy(RENDERER_PLUGIN* plugin, u32 layer, TEXTURE* source) {
    return vulkan_xr_layer_copy((VULKAN_CONTEXT*)plugin->internal_context, layer, source);
}

b8 vulkan_renderer_xr_layer_show(RENDERER_PLUGIN* plugin, u32 layer, const RENDERER_XR_LAYER* placement) {
    return vulkan_xr_layer_show(layer, placement);
}

b8 vulkan_renderer_is_multithreaded(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    return context->multithreading_enabled;
}

b8 vulkan_renderer_flag_enabled_get(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    return (context->swapchain.flags & flag);
}

void vulkan_renderer_flag_enabled_set(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag, b8 enabled) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    context->swapchain.flags = (enabled ? (context->swapchain.flags | flag) : (context->swapchain.flags & ~flag));
    context->render_flag_changed = true;
}

// NOTE: Begin vulkan buffer.

// Indicates if the provided buffer has device-local memory.
static b8 vulkan_buffer_is_device_local(RENDERER_PLUGIN* plugin, VULKAN_BUFFER* buffer) {
    return (buffer->memory_property_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
}

// Indicates if the provided buffer has host-visible memory.
static b8 vulkan_buffer_is_host_visible(RENDERER_PLUGIN* plugin, VULKAN_BUFFER* buffer) {
    return (buffer->memory_property_flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
}

// Indicates if the provided buffer has host-coherent memory.
static b8 vulkan_buffer_is_host_coherent(RENDERER_PLUGIN* plugin, VULKAN_BUFFER* buffer) {
    return (buffer->memory_property_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
}

b8 vulkan_buffer_create_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer) {
        PRINT_ERROR("vulkan_buffer_create_internal requires a valid pointer to a buffer.");
        return false;
    }

    VULKAN_BUFFER internal_buffer = {0};

    switch (buffer->type) {
        case RENDERBUFFER_TYPE_VERTEX:
            // Compute shaders write the vertices of skinned meshes.
            internal_buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            break;
        case RENDERBUFFER_TYPE_VERTEX_DYNAMIC: {
            // Rewritten by the CPU every frame, so load_range maps it instead of staging and waiting for the queue.
            u32 device_local_bits = context->device.supports_device_local_host_visible ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
            internal_buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | device_local_bits;
        } break;
        case RENDERBUFFER_TYPE_INDEX_DYNAMIC: {
            u32 device_local_bits = context->device.supports_device_local_host_visible ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
            internal_buffer.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | device_local_bits;
        } break;
        case RENDERBUFFER_TYPE_INDEX:
            internal_buffer.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            break;
        case RENDERBUFFER_TYPE_UNIFORM: {
            u32 device_local_bits = context->device.supports_device_local_host_visible ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
            internal_buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | device_local_bits;
        } break;
        case RENDERBUFFER_TYPE_STAGING:
            internal_buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            break;
        case RENDERBUFFER_TYPE_READ:
            internal_buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            break;
        case RENDERBUFFER_TYPE_STORAGE: {
            u32 device_local_bits = context->device.supports_device_local_host_visible ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
            internal_buffer.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | device_local_bits;
        } break;
        case RENDERBUFFER_TYPE_INDIRECT: {
            u32 device_local_bits = context->device.supports_device_local_host_visible ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
            internal_buffer.usage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            internal_buffer.memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | device_local_bits;
        } break;
        default:
            PRINT_ERROR("Unsupported buffer type: %i", buffer->type);
            return false;
    }

    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = buffer->total_size;
    buffer_info.usage = internal_buffer.usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;  // NOTE: Only used in one queue.

    VK_CHECK(vkCreateBuffer(context->device.logical_device, &buffer_info, context->allocator, &internal_buffer.handle));

    // Gather memory requirements.
    vkGetBufferMemoryRequirements(context->device.logical_device, internal_buffer.handle, &internal_buffer.memory_requirements);
    internal_buffer.memory_index = context->find_memory_index(context, internal_buffer.memory_requirements.memoryTypeBits, internal_buffer.memory_property_flags);
    if (internal_buffer.memory_index == -1) {
        PRINT_ERROR("Unable to create vulkan buffer because the required memory type index was not found.");
        return false;
    }

    // Allocate memory info
    VkMemoryAllocateInfo allocate_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate_info.allocationSize = internal_buffer.memory_requirements.size;
    allocate_info.memoryTypeIndex = (u32)internal_buffer.memory_index;

    // Allocate the memory.
    VkResult result = vkAllocateMemory(context->device.logical_device, &allocate_info, context->allocator, &internal_buffer.memory);

    // Determine if memory is on a device heap.
    b8 is_device_memory = (internal_buffer.memory_property_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

    // Report memory as in-use.
    yallocate_report(internal_buffer.memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);

    if (result != VK_SUCCESS) {
        PRINT_ERROR("Unable to create vulkan buffer because the required memory allocation failed. Error: %i", result);
        return false;
    }

    // Allocate the internal state block of memory at the end once we are sure everything was created successfully.
    buffer->internal_data = yallocate_aligned(sizeof(VULKAN_BUFFER), 8, MEMORY_TAG_VULKAN);
    *((VULKAN_BUFFER*)buffer->internal_data) = internal_buffer;

    return true;
}

void vulkan_buffer_destroy_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (buffer) {
        VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
        if (internal_buffer) {
            // Frames in flight and uploads may still use it. Staging and read buffers were waited for by their user.
            if (buffer->type != RENDERBUFFER_TYPE_STAGING && buffer->type != RENDERBUFFER_TYPE_READ) {
                vulkan_uploads_submit(context);
                vkDeviceWaitIdle(context->device.logical_device);
            }
            if (internal_buffer->memory) {
                vkFreeMemory(context->device.logical_device, internal_buffer->memory, context->allocator);
                internal_buffer->memory = 0;
            }
            if (internal_buffer->handle) {
                vkDestroyBuffer(context->device.logical_device, internal_buffer->handle, context->allocator);
                internal_buffer->handle = 0;
            }

            // Report the free memory.
            b8 is_device_memory = (internal_buffer->memory_property_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            yfree_report(internal_buffer->memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);
            yzero_memory(&internal_buffer->memory_requirements, sizeof(VkMemoryRequirements));

            internal_buffer->usage = 0;
            internal_buffer->is_locked = false;

            // Free up the internal buffer.
            yfree(buffer->internal_data);
            buffer->internal_data = 0;
        }
    }
}

b8 vulkan_buffer_resize(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 new_size) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        return false;
    }

    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;

    // Create new buffer.
    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = new_size;
    buffer_info.usage = internal_buffer->usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;  // NOTE: Only used in one queue.

    VkBuffer new_buffer;
    VK_CHECK(vkCreateBuffer(context->device.logical_device, &buffer_info, context->allocator, &new_buffer));

    // Gather memory requirements.
    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements(context->device.logical_device, new_buffer, &requirements);

    // Allocate memory info
    VkMemoryAllocateInfo allocate_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate_info.allocationSize = requirements.size;
    allocate_info.memoryTypeIndex = (u32)internal_buffer->memory_index;

    // Allocate the memory.
    VkDeviceMemory new_memory;
    VkResult result = vkAllocateMemory(context->device.logical_device, &allocate_info, context->allocator, &new_memory);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Unable to resize vulkan buffer because the required memory allocation failed. Error: %i", result);
        vkDestroyBuffer(context->device.logical_device, new_buffer, context->allocator);
        return false;
    }

    // Bind the new buffer's memory
    VK_CHECK(vkBindBufferMemory(context->device.logical_device, new_buffer, new_memory, 0));

    // Copy over the data.
    vulkan_buffer_copy_range_internal(context, internal_buffer->handle, 0, new_buffer, 0, buffer->total_size);

    // Make sure anything potentially using these is finished.
    // NOTE: We could use vkQueueWaitIdle here if we knew what queue this buffer would be used with...
    vkDeviceWaitIdle(context->device.logical_device);

    // Destroy the old
    if (internal_buffer->memory) {
        vkFreeMemory(context->device.logical_device, internal_buffer->memory, context->allocator);
        internal_buffer->memory = 0;
    }
    if (internal_buffer->handle) {
        vkDestroyBuffer(context->device.logical_device, internal_buffer->handle, context->allocator);
        internal_buffer->handle = 0;
    }

    // Report free of the old, allocate of the new.
    b8 is_device_memory = (internal_buffer->memory_property_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

    yfree_report(internal_buffer->memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);
    internal_buffer->memory_requirements = requirements;
    yallocate_report(internal_buffer->memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);

    // Set new properties
    internal_buffer->memory = new_memory;
    internal_buffer->handle = new_buffer;

    return true;
}

b8 vulkan_buffer_bind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("vulkan_buffer_bind requires valid pointer to a buffer.");
        return false;
    }
    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    VK_CHECK(vkBindBufferMemory(context->device.logical_device, internal_buffer->handle, internal_buffer->memory, offset));
    return true;
}

b8 vulkan_buffer_unbind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("vulkan_buffer_unbind requires valid pointer to a buffer.");
        return false;
    }

    // NOTE: Does nothing, for now.
    return true;
}


void* vulkan_buffer_map_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("vulkan_buffer_map_memory requires a valid pointer to a buffer.");
        return 0;
    }
    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    void* data;
    VK_CHECK(vkMapMemory(context->device.logical_device, internal_buffer->memory, offset, size, 0, &data));
    return data;
}

void vulkan_buffer_unmap_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("vulkan_buffer_unmap_memory requires a valid pointer to a buffer.");
        return;
    }
    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    vkUnmapMemory(context->device.logical_device, internal_buffer->memory);
}

b8 vulkan_buffer_flush(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("vulkan_buffer_flush requires a valid pointer to a buffer.");
        return false;
    }
    // NOTE: If not host-coherent, flush the mapped memory range.
    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    if (!vulkan_buffer_is_host_coherent(plugin, internal_buffer)) {
        VkMappedMemoryRange range = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = internal_buffer->memory;
        range.offset = offset;
        range.size = size;
        VK_CHECK(vkFlushMappedMemoryRanges(context->device.logical_device, 1, &range));
    }

    return true;
}

b8 vulkan_buffer_read(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data || !out_memory) {
        PRINT_ERROR("vulkan_buffer_read requires a valid pointer to a buffer and out_memory, and the size must be nonzero.");
        return false;
    }

    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    if (vulkan_buffer_is_device_local(plugin, internal_buffer) && !vulkan_buffer_is_host_visible(plugin, internal_buffer)) {
        // NOTE: If a read buffer is needed (i.e.) the target buffer's memory is not host visible but is device-local,
        // create the read buffer, copy data to it, then read from that buffer.

        // Create a host-visible staging buffer to copy to. Mark it as the destination of the transfer.
        RENDER_BUFFER read;
        if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, size, false, &read)) {
            PRINT_ERROR("vulkan_buffer_read() - Failed to create read buffer.");
            return false;
        }
        renderer_renderbuffer_bind(&read, 0);
        VULKAN_BUFFER* read_internal = (VULKAN_BUFFER*)read.internal_data;

        // Perform the copy from device local to the read buffer.
        vulkan_buffer_copy_range(plugin, buffer, offset, &read, 0, size);

        // Map/copy/unmap
        void* mapped_data;
        VK_CHECK(vkMapMemory(context->device.logical_device, read_internal->memory, 0, size, 0, &mapped_data));
        ycopy_memory(*out_memory, mapped_data, size);
        vkUnmapMemory(context->device.logical_device, read_internal->memory);

        // Clean up the read buffer.
        renderer_renderbuffer_unbind(&read);
        renderer_renderbuffer_destroy(&read);
    } else {
        // If no staging buffer is needed, map/copy/unmap.
        void* data_ptr;
        VK_CHECK(vkMapMemory(context->device.logical_device, internal_buffer->memory, offset, size, 0, &data_ptr));
        ycopy_memory(*out_memory, data_ptr, size);
        vkUnmapMemory(context->device.logical_device, internal_buffer->memory);
    }

    return true;
}

b8 vulkan_buffer_load_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data || !size || !data) {
        PRINT_ERROR("vulkan_buffer_load_range requires a valid pointer to a buffer, a nonzero size and a valid pointer to data.");
        return false;
    }

    VULKAN_BUFFER* internal_buffer = (VULKAN_BUFFER*)buffer->internal_data;
    if (vulkan_buffer_is_device_local(plugin, internal_buffer) && !vulkan_buffer_is_host_visible(plugin, internal_buffer)) {
        // NOTE: If the target buffer's memory is not host visible but is device-local, the data goes through staging memory.
        if ((buffer->type == RENDERBUFFER_TYPE_VERTEX || buffer->type == RENDERBUFFER_TYPE_INDEX) &&
            vulkan_uploads_push(context, internal_buffer->handle, offset, size, data)) {
            return true;
        }

        // Too large to batch: use a temporary staging buffer and wait for the copy.

        // Create a host-visible staging buffer to upload to. Mark it as the source of the transfer.
        RENDER_BUFFER staging;
        if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STAGING, size, false, &staging)) {
            PRINT_ERROR("vulkan_buffer_load_range() - Failed to create staging buffer.");
            return false;
        }
        renderer_renderbuffer_bind(&staging, 0);

        // Load the data into the staging buffer.
        vulkan_buffer_load_range(plugin, &staging, 0, size, data);

        // Perform the copy from staging to the device local buffer.
        vulkan_buffer_copy_range(plugin, &staging, 0, buffer, offset, size);

        // Clean up the staging buffer.
        renderer_renderbuffer_unbind(&staging);
        renderer_renderbuffer_destroy(&staging);
    } else {
        // If no staging buffer is needed, map/copy/unmap.
        void* data_ptr;
        VK_CHECK(vkMapMemory(context->device.logical_device, internal_buffer->memory, offset, size, 0, &data_ptr));
        ycopy_memory(data_ptr, data, size);
        vkUnmapMemory(context->device.logical_device, internal_buffer->memory);
    }

    return true;
}

static b8 vulkan_buffer_copy_range_internal(VULKAN_CONTEXT* context, VkBuffer source, u64 source_offset, VkBuffer dest, u64 dest_offset, u64 size) {
    // TODO: Assuming queue and pool usage here. Might want dedicated queue.
    VkQueue queue = context->device.graphics_queue;
    // Earlier uploads may write the same buffers.
    vulkan_uploads_submit(context);
    vkQueueWaitIdle(queue);
    // Create a one-time-use command buffer.
    VULKAN_COMMAND_BUFFER temp_command_buffer;
    vulkan_command_buffer_allocate_and_begin_single_use(context, context->device.graphics_command_pool, &temp_command_buffer);

    // Prepare the copy command and add it to the command buffer.
    VkBufferCopy copy_region = {0};
    copy_region.srcOffset = source_offset;
    copy_region.dstOffset = dest_offset;
    copy_region.size = size;
    vkCmdCopyBuffer(temp_command_buffer.handle, source, dest, 1, &copy_region);

    // Submit the buffer for execution and wait for it to complete.
    vulkan_command_buffer_end_single_use(context, context->device.graphics_command_pool, &temp_command_buffer, queue);

    return true;
}

b8 vulkan_buffer_copy_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!source || !source->internal_data || !dest || !dest->internal_data || !size) {
        PRINT_ERROR("vulkan_buffer_copy_range requires a valid pointers to source and destination buffers as well as a nonzero size.");
        return false;
    }

    return vulkan_buffer_copy_range_internal(
        context,
        ((VULKAN_BUFFER*)source->internal_data)->handle,
        source_offset,
        ((VULKAN_BUFFER*)dest->internal_data)->handle,
        dest_offset,
        size);
    return true;
}

b8 vulkan_buffer_draw(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    if (buffer->type == RENDERBUFFER_TYPE_VERTEX || buffer->type == RENDERBUFFER_TYPE_VERTEX_DYNAMIC) {
        VkBuffer handle = ((VULKAN_BUFFER*)buffer->internal_data)->handle;
        if (context->bound_vertex_buffer != handle || context->bound_vertex_offset != offset) {
            VkDeviceSize offsets[1] = {offset};
            vkCmdBindVertexBuffers(command_buffer->handle, 0, 1, &handle, offsets);
            context->bound_vertex_buffer = handle;
            context->bound_vertex_offset = offset;
        }
        if (!bind_only) {
            vkCmdDraw(command_buffer->handle, element_count, 1, 0, 0);
        }
        return true;
    } else if (buffer->type == RENDERBUFFER_TYPE_INDEX || buffer->type == RENDERBUFFER_TYPE_INDEX_DYNAMIC) {
        VkBuffer handle = ((VULKAN_BUFFER*)buffer->internal_data)->handle;
        if (context->bound_index_buffer != handle || context->bound_index_offset != offset) {
            vkCmdBindIndexBuffer(command_buffer->handle, handle, offset, VK_INDEX_TYPE_UINT32);
            context->bound_index_buffer = handle;
            context->bound_index_offset = offset;
        }
        if (!bind_only) {
            vkCmdDrawIndexed(command_buffer->handle, element_count, 1, 0, 0, 0);
        }
        return true;
    } else {
        PRINT_ERROR("Cannot draw buffer of type: %i", buffer->type);
        return false;
    }
}

b8 vulkan_renderer_draw_indexed_indirect(RENDERER_PLUGIN* plugin, RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride) {
    if (!plugin || !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    if (draw_count == 0) {
        return true;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    VkBuffer handle = ((VULKAN_BUFFER*)indirect_buffer->internal_data)->handle;
    if (context->device.supports_multi_draw_indirect || draw_count == 1) {
        vkCmdDrawIndexedIndirect(command_buffer->handle, handle, offset, draw_count, stride);
    } else {
        for (u32 i = 0; i < draw_count; ++i) {
            vkCmdDrawIndexedIndirect(command_buffer->handle, handle, offset + (u64)i * stride, 1, stride);
        }
    }
    return true;
}

#include "vulkan_shader_compiler.h"

static b8 vulkan_file_has_extension(const char* file_name, const char* extension) {
    u64 length = string_length(file_name);
    u64 extension_length = string_length(extension);
    return length > extension_length && strings_equal(file_name + length - extension_length, extension);
}

// True for precompiled SPIR-V stages, which skip the shader compilers.
static b8 vulkan_is_spirv_file(const char* file_name) {
    return vulkan_file_has_extension(file_name, ".spv");
}

/**
 * Finds where the resources of a WGSL shader go in Vulkan. WGSL shaders use the WebGPU backend's order:
 * a group for global uniforms, one for instance/local uniforms, then one with a sampler + texture pair per
 * sampler uniform, in declaration order. A pair shares one combined image sampler descriptor.
 */
static u32 vulkan_wgsl_bindings_get(SHADER* shader, YNAGA_BINDING* out_bindings, u32 max_bindings) {
    VULKAN_SHADER* internal = (VULKAN_SHADER*)shader->internal_data;
    u32 count = 0;
    u32 group = 0;
    if (internal->config.light_grid_binding != INVALID_ID) {
        out_bindings[count++] = (YNAGA_BINDING){group, 1, DESC_SET_INDEX_GLOBAL, internal->config.light_grid_binding};
    }
    if (internal->global_uniform_count > 0) {
        out_bindings[count++] = (YNAGA_BINDING){group++, 0, DESC_SET_INDEX_GLOBAL, 0};
    }
    if (internal->instance_uniform_count > 0 || internal->local_uniform_count > 0) {
        out_bindings[count++] = (YNAGA_BINDING){group++, 0, DESC_SET_INDEX_INSTANCE, 0};
    }

    u32 pair = 0;
    u32 set_sampler_count[2] = {0, 0};
    u32 uniform_count = darray_length(shader->uniforms);
    for (u32 i = 0; i < uniform_count; ++i) {
        SHADER_UNIFORM* uniform = &shader->uniforms[i];
        if (!shader_uniform_type_is_sampler(uniform->type)) {
            continue;
        }
        if (count + 2 > max_bindings) {
            PRINT_ERROR("Shader '%s' has too many samplers for WGSL.", shader->name);
            break;
        }
        u32 set = uniform->scope == SHADER_SCOPE_GLOBAL ? DESC_SET_INDEX_GLOBAL : DESC_SET_INDEX_INSTANCE;
        u32 vulkan_binding = internal->config.descriptor_sets[set].sampler_binding_index + set_sampler_count[set]++;
        out_bindings[count++] = (YNAGA_BINDING){group, pair * 2, set, vulkan_binding};
        out_bindings[count++] = (YNAGA_BINDING){group, pair * 2 + 1, set, vulkan_binding};
        ++pair;
    }
    return count;
}

static b8 vulkan_create_shader_module_from_spirv(VULKAN_CONTEXT* context, const char* file_name, VULKAN_SHADER_STAGE* shader_stage) {
    RESOURCE binary_resource;
    if (!resource_system_load(file_name, RESOURCE_TYPE_BINARY, 0, &binary_resource)) {
        PRINT_ERROR("Unable to read shader module: %s.", file_name);
        return false;
    }
    // Vulkan needs 4-byte aligned code, which the resource loader does not guarantee.
    u64 size = binary_resource.data_size;
    u32* code = 0;
    if (size >= 20 && size % 4 == 0) {
        code = yallocate_aligned(size, 4, MEMORY_TAG_RENDERER);
        ycopy_memory(code, binary_resource.data, size);
    }
    resource_system_unload(&binary_resource);
    if (!code || code[0] != 0x07230203u) {
        PRINT_ERROR("Not a valid SPIR-V file: %s.", file_name);
        if (code) {
            yfree(code);
        }
        return false;
    }

    yzero_memory(&shader_stage->create_info, sizeof(VkShaderModuleCreateInfo));
    shader_stage->create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader_stage->create_info.codeSize = size;
    shader_stage->create_info.pCode = code;
    VkResult result = vkCreateShaderModule(context->device.logical_device, &shader_stage->create_info, context->allocator, &shader_stage->handle);
    shader_stage->create_info.pCode = 0;
    yfree(code);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Failed to create shader module from: %s.", file_name);
        return false;
    }
    return true;
}

static void vulkan_shader_stage_info_set(VULKAN_SHADER_STAGE* shader_stage, VkShaderStageFlagBits stage, const char* entry_point) {
    yzero_memory(&shader_stage->shader_stage_create_info, sizeof(VkPipelineShaderStageCreateInfo));
    shader_stage->shader_stage_create_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shader_stage->shader_stage_create_info.stage = stage;
    shader_stage->shader_stage_create_info.module = shader_stage->handle;
    shader_stage->shader_stage_create_info.pName = entry_point;
}

static b8 vulkan_create_shader_module(VULKAN_CONTEXT* context, SHADER* shader, VULKAN_SHADER_STAGE_CONFIG config, u32 variant, VULKAN_SHADER_STAGE* shader_stage) {
    if (vulkan_is_spirv_file(config.file_name)) {
        if (!vulkan_create_shader_module_from_spirv(context, config.file_name, shader_stage)) {
            return false;
        }
        vulkan_shader_stage_info_set(shader_stage, config.stage, "main");
        return true;
    }

    if (!vulkan_file_has_extension(config.file_name, ".wgsl")) {
        PRINT_ERROR("Unsupported Vulkan shader file '%s', expected .wgsl or .spv.", config.file_name);
        return false;
    }
    b8 is_vertex = config.stage == VK_SHADER_STAGE_VERTEX_BIT;
    if (!is_vertex && config.stage != VK_SHADER_STAGE_FRAGMENT_BIT) {
        PRINT_ERROR("Unsupported stage type: %d", config.stage);
        return false;
    }
    const char* entry_point = is_vertex ? "vs_main" : "fs_main";
    // The GPU converts what is written to an sRGB image, so the shader must not do that as well.
    const VULKAN_RENDERPASS* pass = ((VULKAN_SHADER*)shader->internal_data)->renderpass;
    VkFormat target = pass && pass->color_attachment_count > 0 ? pass->color_attachment_formats[0] : VK_FORMAT_UNDEFINED;
    b8 is_srgb = target == VK_FORMAT_R8G8B8A8_SRGB || target == VK_FORMAT_B8G8R8A8_SRGB;
    b8 is_multiview = pass && pass->view_mask;
    char defined_names[160];
    snprintf(defined_names, sizeof(defined_names), "VULKAN%s%s%s%s %s",
             is_srgb ? " SRGB_TARGET" : "", is_multiview ? " MULTIVIEW" : "",
             (variant & SHADER_VARIANT_CUTOUT) ? " CUTOUT" : "", (variant & SHADER_VARIANT_DOUBLE_SIDED) ? " DOUBLE_SIDED" : "",
             ((VULKAN_SHADER*)shader->internal_data)->config.defines);
    YNAGA_BINDING bindings[3 + 2 * VULKAN_SHADER_MAX_GLOBAL_TEXTURES];
    u32 binding_count = vulkan_wgsl_bindings_get(shader, bindings, 2 + 2 * VULKAN_SHADER_MAX_GLOBAL_TEXTURES);
    shader_stage->handle = vulkan_wgsl_module_create(context, config.file_name, is_vertex ? YNAGA_STAGE_VERTEX : YNAGA_STAGE_FRAGMENT, entry_point, defined_names, bindings, binding_count);
    if (!shader_stage->handle) {
        return false;
    }
    vulkan_shader_stage_info_set(shader_stage, config.stage, entry_point);
    return true;
}

//START Compute pipeline & dispatch
static VkDescriptorType vulkan_compute_binding_type(E_RHI_COMPUTE_BINDING_TYPE type) {
    switch (type) {
        case RHI_COMPUTE_BINDING_UNIFORM_BUFFER:
            return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        case RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ:
        case RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE:
            return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        case RHI_COMPUTE_BINDING_SAMPLED_DEPTH_TEXTURE:
            return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        default:
            return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
}

RHI_COMPUTE_PIPELINE vulkan_renderer_compute_pipeline_create(RENDERER_PLUGIN* plugin, const RHI_COMPUTE_PIPELINE_DESC* desc) {
    RHI_COMPUTE_PIPELINE invalid = {RHI_HANDLE_INVALID_ID};
    if (!plugin || !desc || !desc->shader_path_base || desc->binding_count > RHI_COMPUTE_MAX_BINDINGS) {
        return invalid;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.logical_device) {
        return invalid;
    }

    u32 slot_index = VULKAN_MAX_COMPUTE_PIPELINES;
    for (u32 i = 0; i < VULKAN_MAX_COMPUTE_PIPELINES; ++i) {
        if (!context->compute_pipelines[i].in_use) {
            slot_index = i;
            break;
        }
    }
    if (slot_index == VULKAN_MAX_COMPUTE_PIPELINES) {
        PRINT_ERROR("Vulkan compute pipeline pool exhausted (%u entries).", VULKAN_MAX_COMPUTE_PIPELINES);
        return invalid;
    }

    char file_name[512];
    yzero_memory(file_name, sizeof(file_name));
    string_format(file_name, "%s.wgsl", desc->shader_path_base);

    const char* entry_point = (desc->entry_point && desc->entry_point[0]) ? desc->entry_point : "main";
    VkShaderModule shader_module = vulkan_wgsl_module_create(context, file_name, YNAGA_STAGE_COMPUTE, entry_point, vulkan_xr_enabled() ? "VULKAN MULTIVIEW" : "VULKAN", 0, 0);
    if (!shader_module) {
        return invalid;
    }

    VULKAN_COMPUTE_PIPELINE* slot = &context->compute_pipelines[slot_index];
    yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
    slot->binding_count = desc->binding_count;

    VkResult result = VK_SUCCESS;
    VkDescriptorSetLayoutBinding layout_bindings[RHI_COMPUTE_MAX_BINDINGS];
    u32 ubo_count = 0;
    u32 ssbo_count = 0;
    u32 sampler_count = 0;
    for (u32 i = 0; i < desc->binding_count; ++i) {
        slot->bindings[i] = desc->bindings[i];
        yzero_memory(&layout_bindings[i], sizeof(VkDescriptorSetLayoutBinding));
        layout_bindings[i].binding = desc->bindings[i].binding;
        layout_bindings[i].descriptorType = vulkan_compute_binding_type(desc->bindings[i].type);
        layout_bindings[i].descriptorCount = 1;
        layout_bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        if (layout_bindings[i].descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
            ubo_count++;
        } else if (layout_bindings[i].descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
            sampler_count++;
        } else {
            ssbo_count++;
        }
    }

    VkDescriptorSetLayoutCreateInfo set_layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_layout_info.bindingCount = desc->binding_count;
    set_layout_info.pBindings = desc->binding_count > 0 ? layout_bindings : 0;

    result = vkCreateDescriptorSetLayout(context->device.logical_device, &set_layout_info, context->allocator, &slot->descriptor_set_layout);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("Failed to create Vulkan compute descriptor set layout: %s", vulkan_result_string(result, true));
        vkDestroyShaderModule(context->device.logical_device, shader_module, context->allocator);
        yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
        return invalid;
    }

    VkPipelineLayoutCreateInfo pipeline_layout_info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &slot->descriptor_set_layout;

    result = vkCreatePipelineLayout(context->device.logical_device, &pipeline_layout_info, context->allocator, &slot->pipeline_layout);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("Failed to create Vulkan compute pipeline layout: %s", vulkan_result_string(result, true));
        vkDestroyDescriptorSetLayout(context->device.logical_device, slot->descriptor_set_layout, context->allocator);
        vkDestroyShaderModule(context->device.logical_device, shader_module, context->allocator);
        yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
        return invalid;
    }

    VkPipelineShaderStageCreateInfo stage_info = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stage_info.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage_info.module = shader_module;
    stage_info.pName = entry_point;

    VkComputePipelineCreateInfo pipeline_info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline_info.stage = stage_info;
    pipeline_info.layout = slot->pipeline_layout;

    result = vkCreateComputePipelines(context->device.logical_device, VK_NULL_HANDLE, 1, &pipeline_info, context->allocator, &slot->pipeline);
    vkDestroyShaderModule(context->device.logical_device, shader_module, context->allocator);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("Failed to create Vulkan compute pipeline '%s': %s", file_name, vulkan_result_string(result, true));
        vkDestroyPipelineLayout(context->device.logical_device, slot->pipeline_layout, context->allocator);
        vkDestroyDescriptorSetLayout(context->device.logical_device, slot->descriptor_set_layout, context->allocator);
        yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
        return invalid;
    }

    if (desc->binding_count > 0) {
        VkDescriptorPoolSize pool_sizes[3];
        u32 pool_size_count = 0;
        if (ubo_count > 0) {
            pool_sizes[pool_size_count].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            pool_sizes[pool_size_count].descriptorCount = ubo_count * VULKAN_MAX_SWAPCHAIN_IMAGES;
            pool_size_count++;
        }
        if (ssbo_count > 0) {
            pool_sizes[pool_size_count].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            pool_sizes[pool_size_count].descriptorCount = ssbo_count * VULKAN_MAX_SWAPCHAIN_IMAGES;
            pool_size_count++;
        }
        if (sampler_count > 0) {
            pool_sizes[pool_size_count].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            pool_sizes[pool_size_count].descriptorCount = sampler_count * VULKAN_MAX_SWAPCHAIN_IMAGES;
            pool_size_count++;
        }

        VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.poolSizeCount = pool_size_count;
        pool_info.pPoolSizes = pool_sizes;
        pool_info.maxSets = VULKAN_MAX_SWAPCHAIN_IMAGES;

        result = vkCreateDescriptorPool(context->device.logical_device, &pool_info, context->allocator, &slot->descriptor_pool);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("Failed to create Vulkan compute descriptor pool: %s", vulkan_result_string(result, true));
            vkDestroyPipeline(context->device.logical_device, slot->pipeline, context->allocator);
            vkDestroyPipelineLayout(context->device.logical_device, slot->pipeline_layout, context->allocator);
            vkDestroyDescriptorSetLayout(context->device.logical_device, slot->descriptor_set_layout, context->allocator);
            yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
            return invalid;
        }

        VkDescriptorSetLayout set_layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            set_layouts[i] = slot->descriptor_set_layout;
        }

        VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc_info.descriptorPool = slot->descriptor_pool;
        alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
        alloc_info.pSetLayouts = set_layouts;

        result = vkAllocateDescriptorSets(context->device.logical_device, &alloc_info, slot->descriptor_sets);
        if (!vulkan_result_is_success(result)) {
            PRINT_ERROR("Failed to allocate Vulkan compute descriptor sets: %s", vulkan_result_string(result, true));
            vkDestroyDescriptorPool(context->device.logical_device, slot->descriptor_pool, context->allocator);
            vkDestroyPipeline(context->device.logical_device, slot->pipeline, context->allocator);
            vkDestroyPipelineLayout(context->device.logical_device, slot->pipeline_layout, context->allocator);
            vkDestroyDescriptorSetLayout(context->device.logical_device, slot->descriptor_set_layout, context->allocator);
            yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
            return invalid;
        }
    }

    slot->in_use = true;
    return (RHI_COMPUTE_PIPELINE){slot_index + 1};
}

void vulkan_renderer_compute_pipeline_destroy(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline) {
    if (!plugin || pipeline.id == RHI_HANDLE_INVALID_ID || pipeline.id > VULKAN_MAX_COMPUTE_PIPELINES) {
        return;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.logical_device) {
        return;
    }
    VULKAN_COMPUTE_PIPELINE* slot = &context->compute_pipelines[pipeline.id - 1];
    if (!slot->in_use) {
        return;
    }
    if (slot->pipeline) {
        vkDestroyPipeline(context->device.logical_device, slot->pipeline, context->allocator);
    }
    if (slot->pipeline_layout) {
        vkDestroyPipelineLayout(context->device.logical_device, slot->pipeline_layout, context->allocator);
    }
    if (slot->descriptor_set_layout) {
        vkDestroyDescriptorSetLayout(context->device.logical_device, slot->descriptor_set_layout, context->allocator);
    }
    if (slot->descriptor_pool) {
        vkDestroyDescriptorPool(context->device.logical_device, slot->descriptor_pool, context->allocator);
    }
    yzero_memory(slot, sizeof(VULKAN_COMPUTE_PIPELINE));
}

b8 vulkan_renderer_compute_dispatch(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z) {
    if (!plugin || pipeline.id == RHI_HANDLE_INVALID_ID || pipeline.id > VULKAN_MAX_COMPUTE_PIPELINES) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.logical_device) {
        return false;
    }
    VULKAN_COMPUTE_PIPELINE* slot = &context->compute_pipelines[pipeline.id - 1];
    if (!slot->in_use) {
        return false;
    }
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    if (!command_buffer || command_buffer->state != COMMAND_BUFFER_STATE_RECORDING) {
        PRINT_ERROR("vulkan_renderer_compute_dispatch must be called outside an active renderpass while recording.");
        return false;
    }

    u32 set_index = context->image_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->image_index : 0;
    VkDescriptorSet dst_set = slot->descriptor_sets[set_index];

    if (binding_count > 0) {
        VkDescriptorBufferInfo buffer_infos[RHI_COMPUTE_MAX_BINDINGS];
        VkDescriptorImageInfo image_infos[RHI_COMPUTE_MAX_BINDINGS];
        VkWriteDescriptorSet writes[RHI_COMPUTE_MAX_BINDINGS];
        u32 write_count = 0;

        for (u32 i = 0; i < binding_count; ++i) {
            const RHI_COMPUTE_BINDING* b = &bindings[i];
            VkDescriptorType desc_type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b8 found_layout = false;
            for (u32 j = 0; j < slot->binding_count; ++j) {
                if (slot->bindings[j].binding == b->binding) {
                    desc_type = vulkan_compute_binding_type(slot->bindings[j].type);
                    found_layout = true;
                    break;
                }
            }
            if (!found_layout) {
                PRINT_ERROR("vulkan_renderer_compute_dispatch: binding %u not declared in pipeline layout.", b->binding);
                return false;
            }

            yzero_memory(&writes[write_count], sizeof(VkWriteDescriptorSet));
            writes[write_count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[write_count].dstSet = dst_set;
            writes[write_count].dstBinding = b->binding;
            writes[write_count].descriptorCount = 1;
            writes[write_count].descriptorType = desc_type;

            if (desc_type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                if (!b->texture || !b->texture->internal_data) {
                    PRINT_ERROR("vulkan_renderer_compute_dispatch: binding %u has invalid texture.", b->binding);
                    return false;
                }
                if (!context->compute_point_sampler) {
                    VkSamplerCreateInfo samp_info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                    samp_info.magFilter = VK_FILTER_NEAREST;
                    samp_info.minFilter = VK_FILTER_NEAREST;
                    samp_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                    samp_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    samp_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    samp_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    samp_info.anisotropyEnable = VK_FALSE;
                    samp_info.maxAnisotropy = 1.0f;
                    samp_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
                    if (!vulkan_result_is_success(vkCreateSampler(context->device.logical_device, &samp_info, context->allocator, &context->compute_point_sampler))) {
                        PRINT_ERROR("vulkan_renderer_compute_dispatch: failed to create compute point sampler.");
                        return false;
                    }
                }
                VULKAN_IMAGE* vk_img = (VULKAN_IMAGE*)b->texture->internal_data;
                image_infos[write_count].sampler = context->compute_point_sampler;
                image_infos[write_count].imageView = vk_img->view;
                image_infos[write_count].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                writes[write_count].pImageInfo = &image_infos[write_count];
            } else {
                if (!b->buffer || !b->buffer->internal_data) {
                    PRINT_ERROR("vulkan_renderer_compute_dispatch: binding %u has invalid buffer.", b->binding);
                    return false;
                }
                VULKAN_BUFFER* vk_buf = (VULKAN_BUFFER*)b->buffer->internal_data;
                buffer_infos[write_count].buffer = vk_buf->handle;
                buffer_infos[write_count].offset = b->offset;
                buffer_infos[write_count].range = (b->size == 0) ? (b->buffer->total_size - b->offset) : b->size;
                writes[write_count].pBufferInfo = &buffer_infos[write_count];
            }
            write_count++;
        }

        vkUpdateDescriptorSets(context->device.logical_device, write_count, writes, 0, 0);
    }

    // Some buffers are shared by all frames: let earlier draws finish reading before they are written again.
    vkCmdPipelineBarrier(
        command_buffer->handle,
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,
        0,
        0,
        0,
        0,
        0,
        0);

    vkCmdBindPipeline(command_buffer->handle, VK_PIPELINE_BIND_POINT_COMPUTE, slot->pipeline);
    if (slot->binding_count > 0) {
        vkCmdBindDescriptorSets(command_buffer->handle, VK_PIPELINE_BIND_POINT_COMPUTE, slot->pipeline_layout, 0, 1, &dst_set, 0, 0);
    }
    vkCmdDispatch(command_buffer->handle, group_count_x, group_count_y, group_count_z);

    VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        command_buffer->handle,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,
        1,
        &barrier,
        0,
        0,
        0,
        0);

    return true;
}
//END Compute pipeline & dispatch
