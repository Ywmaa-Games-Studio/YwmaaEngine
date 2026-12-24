#include "vulkan_xr.h"

#include "vulkan_command_buffer.h"
#include "vulkan_device.h"
#include "vulkan_image.h"
#include "vulkan_upload.h"
#include "vulkan_utils.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <platform/xr/platform_xr.h>
#include <systems/texture_system.h>

#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr_platform.h>

#define XR_FUNCTIONS(X)                     \
    X(xrGetVulkanGraphicsRequirements2KHR)  \
    X(xrCreateVulkanInstanceKHR)            \
    X(xrGetVulkanGraphicsDevice2KHR)        \
    X(xrCreateVulkanDeviceKHR)              \
    X(xrEnumerateViewConfigurationViews)    \
    X(xrEnumerateSwapchainFormats)          \
    X(xrCreateSwapchain)                    \
    X(xrDestroySwapchain)                   \
    X(xrEnumerateSwapchainImages)           \
    X(xrAcquireSwapchainImage)              \
    X(xrWaitSwapchainImage)                 \
    X(xrReleaseSwapchainImage)

#define XR_DECLARE_FUNCTION(name) static PFN_##name name = 0;
XR_FUNCTIONS(XR_DECLARE_FUNCTION)
#undef XR_DECLARE_FUNCTION

typedef struct VULKAN_XR_STATE {
    b8 enabled;
    XrGraphicsRequirementsVulkan2KHR requirements;

    u32 eye_count;
    u32 eye_width;
    u32 eye_height;
    u32 images_per_eye;
    XrSwapchain swapchains[PLATFORM_XR_MAX_EYES];
    // The image acquired from each eye's swapchain this frame.
    u32 acquired_images[PLATFORM_XR_MAX_EYES];
    // Eyes being rendered this frame, 0 when not rendering.
    u32 frame_eye_count;
} VULKAN_XR_STATE;

static VULKAN_XR_STATE xr = {0};

static b8 xr_check(XrResult result, const char* what) {
    if (XR_SUCCEEDED(result)) {
        return true;
    }
    PRINT_ERROR("OpenXR %s failed (%d).", what, result);
    return false;
}

b8 vulkan_xr_initialize(VULKAN_CONTEXT* context) {
    yzero_memory(&xr, sizeof(VULKAN_XR_STATE));
    if (!platform_xr_available()) {
        return false;
    }

    XrInstance instance = platform_xr_instance_get();
    PFN_xrGetInstanceProcAddr get_proc_addr = platform_xr_get_instance_proc_addr();
#define XR_LOAD_FUNCTION(name)                                                               \
    if (!XR_SUCCEEDED(get_proc_addr(instance, #name, (PFN_xrVoidFunction*)&name))) {          \
        PRINT_ERROR("Failed to load OpenXR function " #name ", rendering without XR.");     \
        return false;                                                                        \
    }
    XR_FUNCTIONS(XR_LOAD_FUNCTION)
#undef XR_LOAD_FUNCTION

    // Required by the spec before creating the Vulkan instance.
    xr.requirements = (XrGraphicsRequirementsVulkan2KHR){XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    if (!xr_check(xrGetVulkanGraphicsRequirements2KHR(instance, platform_xr_system_id_get(), &xr.requirements), "xrGetVulkanGraphicsRequirements2KHR")) {
        return false;
    }

    // Eye image sizes.
    XrViewConfigurationView views[PLATFORM_XR_MAX_EYES];
    for (u32 i = 0; i < PLATFORM_XR_MAX_EYES; ++i) {
        views[i] = (XrViewConfigurationView){XR_TYPE_VIEW_CONFIGURATION_VIEW};
    }
    if (!xr_check(xrEnumerateViewConfigurationViews(instance, platform_xr_system_id_get(), XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, PLATFORM_XR_MAX_EYES, &xr.eye_count, views), "xrEnumerateViewConfigurationViews")) {
        return false;
    }
    // Both eyes are rendered at the same size.
    xr.eye_width = views[0].recommendedImageRectWidth;
    xr.eye_height = views[0].recommendedImageRectHeight;
    PRINT_INFO("OpenXR: rendering %u eyes at %ux%u.", xr.eye_count, xr.eye_width, xr.eye_height);

    xr.enabled = true;
    return true;
}

b8 vulkan_xr_enabled(void) {
    return xr.enabled;
}

u32 vulkan_xr_api_version_clamp(u32 requested_version) {
    XrVersion max_version = xr.requirements.maxApiVersionSupported;
    u32 max_api_version = VK_MAKE_API_VERSION(0, XR_VERSION_MAJOR(max_version), XR_VERSION_MINOR(max_version), 0);
    return YMIN(requested_version, max_api_version);
}

b8 vulkan_xr_instance_create(VULKAN_CONTEXT* context, const VkInstanceCreateInfo* create_info, VkInstance* out_instance) {
    XrVulkanInstanceCreateInfoKHR xr_create_info = {XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    xr_create_info.systemId = platform_xr_system_id_get();
    xr_create_info.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xr_create_info.vulkanCreateInfo = create_info;
    xr_create_info.vulkanAllocator = context->allocator;

    VkResult vk_result = VK_SUCCESS;
    XrResult result = xrCreateVulkanInstanceKHR(platform_xr_instance_get(), &xr_create_info, out_instance, &vk_result);
    if (!xr_check(result, "xrCreateVulkanInstanceKHR") || vk_result != VK_SUCCESS) {
        PRINT_ERROR("Vulkan instance creation through OpenXR failed: '%s'", vulkan_result_string(vk_result, true));
        return false;
    }
    return true;
}

b8 vulkan_xr_physical_device_get(VULKAN_CONTEXT* context, VkPhysicalDevice* out_physical_device) {
    XrVulkanGraphicsDeviceGetInfoKHR get_info = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    get_info.systemId = platform_xr_system_id_get();
    get_info.vulkanInstance = context->instance;
    return xr_check(xrGetVulkanGraphicsDevice2KHR(platform_xr_instance_get(), &get_info, out_physical_device), "xrGetVulkanGraphicsDevice2KHR");
}

b8 vulkan_xr_device_create(VULKAN_CONTEXT* context, const VkDeviceCreateInfo* create_info, VkDevice* out_device) {
    XrVulkanDeviceCreateInfoKHR xr_create_info = {XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    xr_create_info.systemId = platform_xr_system_id_get();
    xr_create_info.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xr_create_info.vulkanPhysicalDevice = context->device.physical_device;
    xr_create_info.vulkanCreateInfo = create_info;
    xr_create_info.vulkanAllocator = context->allocator;

    VkResult vk_result = VK_SUCCESS;
    XrResult result = xrCreateVulkanDeviceKHR(platform_xr_instance_get(), &xr_create_info, out_device, &vk_result);
    if (!xr_check(result, "xrCreateVulkanDeviceKHR") || vk_result != VK_SUCCESS) {
        PRINT_ERROR("Vulkan device creation through OpenXR failed: '%s'", vulkan_result_string(vk_result, true));
        return false;
    }
    return true;
}

static int64_t swapchain_format_choose(XrSession session) {
    u32 format_count = 0;
    if (!XR_SUCCEEDED(xrEnumerateSwapchainFormats(session, 0, &format_count, 0)) || format_count == 0) {
        return VK_FORMAT_R8G8B8A8_SRGB;
    }
    // Runtimes can list a lot of formats (Quest lists more than 64).
    int64_t* formats = yallocate_aligned(sizeof(int64_t) * format_count, 8, MEMORY_TAG_ARRAY);
    if (!XR_SUCCEEDED(xrEnumerateSwapchainFormats(session, format_count, &format_count, formats))) {
        format_count = 0;
    }

    // sRGB is what headset compositors expect; the runtime lists formats in its own preferred order otherwise.
    const int64_t preferred[] = {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM};
    int64_t chosen = format_count > 0 ? formats[0] : VK_FORMAT_R8G8B8A8_SRGB;
    for (u32 p = 0; p < sizeof(preferred) / sizeof(preferred[0]); ++p) {
        b8 found = false;
        for (u32 i = 0; i < format_count && !found; ++i) {
            found = formats[i] == preferred[p];
        }
        if (found) {
            chosen = preferred[p];
            break;
        }
    }
    yfree(formats);
    return chosen;
}

b8 vulkan_xr_swapchains_create(VULKAN_CONTEXT* context) {
    XrGraphicsBindingVulkan2KHR binding = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    binding.instance = context->instance;
    binding.physicalDevice = context->device.physical_device;
    binding.device = context->device.logical_device;
    binding.queueFamilyIndex = (u32)context->device.graphics_queue_index;
    binding.queueIndex = 0;
    if (!platform_xr_session_create(&binding)) {
        return false;
    }

    XrSession session = platform_xr_session_get();
    VkFormat format = (VkFormat)swapchain_format_choose(session);

    // One swapchain per eye, all eye images back to back: eye * images_per_eye + image.
    VkImage eye_images[PLATFORM_XR_MAX_EYES][VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 eye = 0; eye < xr.eye_count; ++eye) {
        XrSwapchainCreateInfo swapchain_info = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
        swapchain_info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        swapchain_info.format = format;
        swapchain_info.sampleCount = 1;
        swapchain_info.width = xr.eye_width;
        swapchain_info.height = xr.eye_height;
        swapchain_info.faceCount = 1;
        swapchain_info.arraySize = 1;
        swapchain_info.mipCount = 1;
        if (!xr_check(xrCreateSwapchain(session, &swapchain_info, &xr.swapchains[eye]), "xrCreateSwapchain")) {
            return false;
        }

        u32 image_count = 0;
        xrEnumerateSwapchainImages(xr.swapchains[eye], 0, &image_count, 0);
        if (eye == 0) {
            xr.images_per_eye = image_count;
        }
        if (image_count != xr.images_per_eye || image_count * xr.eye_count > VULKAN_MAX_SWAPCHAIN_IMAGES) {
            PRINT_ERROR("Unsupported OpenXR swapchain image count: %u per eye.", image_count);
            return false;
        }

        XrSwapchainImageVulkan2KHR images[VULKAN_MAX_SWAPCHAIN_IMAGES];
        for (u32 i = 0; i < image_count; ++i) {
            images[i] = (XrSwapchainImageVulkan2KHR){XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
        }
        if (!xr_check(xrEnumerateSwapchainImages(xr.swapchains[eye], image_count, &image_count, (XrSwapchainImageBaseHeader*)images), "xrEnumerateSwapchainImages")) {
            return false;
        }
        for (u32 i = 0; i < image_count; ++i) {
            eye_images[eye][i] = images[i].image;
        }
    }

    // Stand in for the window swapchain, so render targets get created from the eye images.
    VULKAN_SWAPCHAIN* swapchain = &context->swapchain;
    swapchain->image_format.format = format;
    swapchain->image_format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    swapchain->image_count = xr.eye_count * xr.images_per_eye;
    swapchain->max_frames_in_flight = VULKAN_MAX_FRAMES_IN_FLIGHT;
    swapchain->render_textures = yallocate_aligned(sizeof(TEXTURE) * swapchain->image_count, 8, MEMORY_TAG_RENDERER);
    swapchain->depth_textures = yallocate_aligned(sizeof(TEXTURE) * swapchain->image_count, 8, MEMORY_TAG_RENDERER);
    context->framebuffer_width = xr.eye_width;
    context->framebuffer_height = xr.eye_height;

    if (!vulkan_device_detect_depth_format(&context->device)) {
        PRINT_ERROR("Failed to find a supported depth format!");
        return false;
    }

    for (u32 slot = 0; slot < swapchain->image_count; ++slot) {
        u32 eye = slot / xr.images_per_eye;
        u32 image_index = slot % xr.images_per_eye;

        VULKAN_IMAGE* image = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
        image->handle = eye_images[eye][image_index];
        image->width = xr.eye_width;
        image->height = xr.eye_height;

        VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image->handle;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;
        VK_CHECK(vkCreateImageView(context->device.logical_device, &view_info, context->allocator, &image->view));

        char name[64];
        string_format(name, "__internal_vulkan_xr_eye_%u_image_%u__", eye, image_index);
        texture_system_wrap_internal(name, xr.eye_width, xr.eye_height, 4, false, true, false, image, &swapchain->render_textures[slot]);

        VULKAN_IMAGE* depth_image = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
        vulkan_image_create(
            context,
            TEXTURE_TYPE_2D,
            xr.eye_width,
            xr.eye_height,
            1,
            context->device.depth_format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            true,
            VK_IMAGE_ASPECT_DEPTH_BIT,
            depth_image);
        texture_system_wrap_internal("__ywmaaengine_default_xr_depth_texture__", xr.eye_width, xr.eye_height, context->device.depth_channel_count, false, true, false, depth_image, &swapchain->depth_textures[slot]);
        swapchain->depth_textures[slot].flags |= TEXTURE_FLAG_DEPTH;
    }

    PRINT_INFO("OpenXR swapchains created: %u images per eye.", xr.images_per_eye);
    return true;
}

void vulkan_xr_swapchains_destroy(VULKAN_CONTEXT* context) {
    if (!xr.enabled) {
        return;
    }
    vkDeviceWaitIdle(context->device.logical_device);

    VULKAN_SWAPCHAIN* swapchain = &context->swapchain;
    for (u32 slot = 0; slot < swapchain->image_count; ++slot) {
        if (swapchain->depth_textures && swapchain->depth_textures[slot].internal_data) {
            vulkan_image_destroy(context, (VULKAN_IMAGE*)swapchain->depth_textures[slot].internal_data);
            yfree(swapchain->depth_textures[slot].internal_data);
            swapchain->depth_textures[slot].internal_data = 0;
        }
        // The images belong to the OpenXR swapchains, only the views are ours.
        if (swapchain->render_textures && swapchain->render_textures[slot].internal_data) {
            VULKAN_IMAGE* image = (VULKAN_IMAGE*)swapchain->render_textures[slot].internal_data;
            vkDestroyImageView(context->device.logical_device, image->view, context->allocator);
            yfree(image);
            swapchain->render_textures[slot].internal_data = 0;
        }
    }
    if (swapchain->depth_textures) {
        yfree(swapchain->depth_textures);
        swapchain->depth_textures = 0;
    }
    if (swapchain->render_textures) {
        yfree(swapchain->render_textures);
        swapchain->render_textures = 0;
    }

    for (u32 eye = 0; eye < xr.eye_count; ++eye) {
        if (xr.swapchains[eye]) {
            xrDestroySwapchain(xr.swapchains[eye]);
            xr.swapchains[eye] = XR_NULL_HANDLE;
        }
    }
    platform_xr_session_destroy();
}

b8 vulkan_xr_frame_begin(VULKAN_CONTEXT* context) {
    xr.frame_eye_count = 0;

    E_PLATFORM_XR_FRAME_RESULT result = platform_xr_frame_begin();
    if (result == PLATFORM_XR_FRAME_SKIPPED) {
        // Session not running (e.g. headset not worn yet): nothing paces the loop, so don't spin.
        platform_sleep(10);
        return false;
    }
    if (result == PLATFORM_XR_FRAME_NO_RENDER) {
        platform_xr_frame_end(0, 0, 0);
        return false;
    }

    // Wait until the GPU is done with the command buffer and resources of this frame in flight.
    VkResult wait_result = vkWaitForFences(context->device.logical_device, 1, &context->in_flight_fences[context->current_frame], true, UINT64_MAX);
    if (!vulkan_result_is_success(wait_result)) {
        PRINT_ERROR("In-flight fence wait failure! error: %s", vulkan_result_string(wait_result, true));
        platform_xr_frame_end(0, 0, 0);
        return false;
    }

    //START Harvest completed stereo frame GPU timestamp (zero stall).
    u32 ts_slot = context->current_frame % VULKAN_MAX_FRAMES_IN_FLIGHT;
    if (context->timestamp_query_pool && (context->timestamp_written_mask[ts_slot] & (1u << (u32)RHI_GPU_TIMING_SCOPE_FRAME)) != 0) {
        u64 results[4] = {0};
        VkResult qres = vkGetQueryPoolResults(
            context->device.logical_device,
            context->timestamp_query_pool,
            ts_slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME + (u32)RHI_GPU_TIMING_SCOPE_FRAME * 2,
            2,
            sizeof(results),
            results,
            sizeof(u64) * 2,
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if ((qres == VK_SUCCESS || qres == VK_NOT_READY) && results[1] != 0 && results[3] != 0 && results[2] >= results[0]) {
            f64 ns_to_ms = (f64)context->device.properties.limits.timestampPeriod * 1e-6;
            context->last_gpu_timings.frame_ms = (f64)(results[2] - results[0]) * ns_to_ms;
            context->last_gpu_timings.valid = true;
        }
    }
    context->timestamp_started_mask[ts_slot] = 0;
    context->timestamp_written_mask[ts_slot] = 0;
    //END Harvest completed stereo frame GPU timestamp.

    u32 eye_count = YMIN(platform_xr_eye_count(), xr.eye_count);
    for (u32 eye = 0; eye < eye_count; ++eye) {
        XrSwapchainImageAcquireInfo acquire_info = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrSwapchainImageWaitInfo wait_info = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait_info.timeout = XR_INFINITE_DURATION;
        if (!xr_check(xrAcquireSwapchainImage(xr.swapchains[eye], &acquire_info, &xr.acquired_images[eye]), "xrAcquireSwapchainImage") ||
            !xr_check(xrWaitSwapchainImage(xr.swapchains[eye], &wait_info), "xrWaitSwapchainImage")) {
            // Give back what was acquired so far, and drop the frame.
            for (u32 i = 0; i < eye; ++i) {
                XrSwapchainImageReleaseInfo release_info = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                xrReleaseSwapchainImage(xr.swapchains[i], &release_info);
            }
            platform_xr_frame_end(0, 0, 0);
            return false;
        }
    }
    xr.frame_eye_count = eye_count;

    // Every eye is recorded into the same command buffer.
    context->command_buffer_index = context->current_frame;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    vulkan_command_buffer_reset(command_buffer);
    vulkan_command_buffer_begin(command_buffer, false, false, false);

    if (context->timestamp_query_pool) {
        u32 base = ts_slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME;
        vkCmdResetQueryPool(command_buffer->handle, context->timestamp_query_pool, base, VULKAN_TIMESTAMP_QUERIES_PER_FRAME);
        vkCmdWriteTimestamp(
            command_buffer->handle,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            context->timestamp_query_pool,
            base + (u32)RHI_GPU_TIMING_SCOPE_FRAME * 2);
        context->timestamp_started_mask[ts_slot] |= (1u << (u32)RHI_GPU_TIMING_SCOPE_FRAME);
    }

    context->image_index = xr.acquired_images[0];
    return true;
}

u8 vulkan_xr_eye_begin(VULKAN_CONTEXT* context, u8 eye) {
    context->image_index = eye * xr.images_per_eye + xr.acquired_images[eye];

    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    // Same flipped viewport as the window, so the engine's projections work unchanged.
    VkViewport viewport = {0.0f, (f32)xr.eye_height, (f32)xr.eye_width, -(f32)xr.eye_height, 0.0f, 1.0f};
    vkCmdSetViewport(command_buffer->handle, 0, 1, &viewport);
    VkRect2D scissor = {{0, 0}, {xr.eye_width, xr.eye_height}};
    vkCmdSetScissor(command_buffer->handle, 0, 1, &scissor);
    context->viewport_rect = (Vector4){{{0.0f, (f32)xr.eye_height, (f32)xr.eye_width, -(f32)xr.eye_height}}};
    context->scissor_rect = (Vector4){{{0.0f, 0.0f, (f32)xr.eye_width, (f32)xr.eye_height}}};

    return (u8)context->image_index;
}

b8 vulkan_xr_frame_end(VULKAN_CONTEXT* context) {
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    if (context->timestamp_query_pool) {
        u32 ts_slot = context->current_frame % VULKAN_MAX_FRAMES_IN_FLIGHT;
        if ((context->timestamp_started_mask[ts_slot] & (1u << (u32)RHI_GPU_TIMING_SCOPE_FRAME)) != 0) {
            u32 base = ts_slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME;
            vkCmdWriteTimestamp(
                command_buffer->handle,
                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                context->timestamp_query_pool,
                base + (u32)RHI_GPU_TIMING_SCOPE_FRAME * 2 + 1);
            context->timestamp_written_mask[ts_slot] |= (1u << (u32)RHI_GPU_TIMING_SCOPE_FRAME);
        }
    }

    vulkan_command_buffer_end(command_buffer);

    // The frame's draws read what was uploaded while it was built.
    vulkan_uploads_submit(context);

    VK_CHECK(vkResetFences(context->device.logical_device, 1, &context->in_flight_fences[context->current_frame]));

    // No semaphores: the eye images are synchronized by OpenXR's acquire/wait/release.
    VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command_buffer->handle;
    VkResult result = vkQueueSubmit(context->device.graphics_queue, 1, &submit_info, context->in_flight_fences[context->current_frame]);
    vulkan_command_buffer_update_submitted(command_buffer);

    for (u32 eye = 0; eye < xr.frame_eye_count; ++eye) {
        XrSwapchainImageReleaseInfo release_info = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(xr.swapchains[eye], &release_info);
    }

    if (result != VK_SUCCESS) {
        PRINT_ERROR("vkQueueSubmit failed with result: %s", vulkan_result_string(result, true));
        platform_xr_frame_end(0, 0, 0);
        return false;
    }

    b8 ended = platform_xr_frame_end(xr.swapchains, xr.eye_width, xr.eye_height);
    context->current_frame = (context->current_frame + 1) % context->swapchain.max_frames_in_flight;
    xr.frame_eye_count = 0;
    return ended;
}

u8 vulkan_xr_eye_count(void) {
    return (u8)xr.frame_eye_count;
}

b8 vulkan_xr_eye_size_get(u32* out_width, u32* out_height) {
    if (!xr.enabled) {
        return false;
    }
    *out_width = xr.eye_width;
    *out_height = xr.eye_height;
    return true;
}
