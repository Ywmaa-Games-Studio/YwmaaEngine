#include "vulkan_xr.h"

#include "vulkan_command_buffer.h"
#include "vulkan_device.h"
#include "vulkan_image.h"
#include "vulkan_timing.h"
#include "vulkan_upload.h"
#include "vulkan_utils.h"

#include <core/engine.h>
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
// Of XR_FB_foveation, only loaded with it.
XR_DECLARE_FUNCTION(xrCreateFoveationProfileFB)
XR_DECLARE_FUNCTION(xrDestroyFoveationProfileFB)
XR_DECLARE_FUNCTION(xrUpdateSwapchainFB)
#undef XR_DECLARE_FUNCTION

// Both eyes are drawn at once, each into its own layer of the images.
#define EYE_COUNT 2
#define MAX_LAYER_IMAGES 8
// Kept free for layers that are on top of the others, such as pointers.
#define TOP_LAYERS_RESERVED 4

// A picture shown by the compositor.
typedef struct VULKAN_XR_LAYER {
    XrSwapchain swapchain;  // null: unused slot
    u32 width, height;
    u32 image_count;
    VkImage images[MAX_LAYER_IMAGES];
    b8 acquired;  // copied to in this frame, released once that is submitted
    b8 has_picture;
} VULKAN_XR_LAYER;

typedef struct VULKAN_XR_SHOWN_LAYER {
    u32 layer;
    RENDERER_XR_LAYER placement;
} VULKAN_XR_SHOWN_LAYER;

typedef struct VULKAN_XR_STATE {
    b8 enabled;
    XrGraphicsRequirementsVulkan2KHR requirements;

    u32 eye_width;
    u32 eye_height;
    XrSwapchain swapchain;
    // Less detail at the edge of view: how much each part of the eyes' images needs, by the image's index. The runtime owns them.
    VkImageView density_views[VULKAN_MAX_SWAPCHAIN_IMAGES];
    b8 has_foveation;
    u32 foveation;  // RENDERER_GRAPHICS_SETTINGS.xr_foveation
    // Eyes being rendered this frame, 0 when not rendering.
    u32 frame_eye_count;

    VULKAN_XR_LAYER layers[PLATFORM_XR_MAX_LAYERS];
    // This frame's, from the bottom up.
    VULKAN_XR_SHOWN_LAYER shown[PLATFORM_XR_MAX_LAYERS];
    u32 shown_count;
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
    if (vulkan_xr_api_version_clamp(VK_API_VERSION_1_1) < VK_API_VERSION_1_1) {
        PRINT_ERROR("OpenXR: the runtime has no Vulkan 1.1, rendering without XR.");
        return false;
    }

    // Eye image sizes.
    XrViewConfigurationView views[EYE_COUNT];
    u32 eye_count = 0;
    for (u32 i = 0; i < EYE_COUNT; ++i) {
        views[i] = (XrViewConfigurationView){XR_TYPE_VIEW_CONFIGURATION_VIEW};
    }
    if (!xr_check(xrEnumerateViewConfigurationViews(instance, platform_xr_system_id_get(), XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, EYE_COUNT, &eye_count, views), "xrEnumerateViewConfigurationViews")) {
        return false;
    }
    if (eye_count != EYE_COUNT) {
        PRINT_ERROR("OpenXR: the headset has %u eyes, rendering without XR.", eye_count);
        return false;
    }
    // Both eyes are rendered at the same size.
    xr.eye_width = views[0].recommendedImageRectWidth;
    xr.eye_height = views[0].recommendedImageRectHeight;
    PRINT_INFO("OpenXR: rendering %u eyes at %ux%u.", eye_count, xr.eye_width, xr.eye_height);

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

static b8 swapchain_format_supported(XrSession session, int64_t format) {
    u32 format_count = 0;
    if (!XR_SUCCEEDED(xrEnumerateSwapchainFormats(session, 0, &format_count, 0)) || format_count == 0) {
        return false;
    }
    int64_t* formats = yallocate_aligned(sizeof(int64_t) * format_count, 8, MEMORY_TAG_ARRAY);
    b8 found = false;
    if (XR_SUCCEEDED(xrEnumerateSwapchainFormats(session, format_count, &format_count, formats))) {
        for (u32 i = 0; i < format_count && !found; ++i) {
            found = formats[i] == format;
        }
    }
    yfree(formats);
    return found;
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
    // The shaders that write to it leave out the conversion the GPU does then (SRGB_TARGET). A view without sRGB would do the
    // same, but the image has to allow that, which cost 2.7 ms per frame on Quest 3S.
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

static void eye_layers_set(TEXTURE* texture) {
    texture->type = TEXTURE_TYPE_2D_ARRAY;
    texture->layer_count = EYE_COUNT;
}

static b8 foveation_functions_load(void) {
    XrInstance instance = platform_xr_instance_get();
    PFN_xrGetInstanceProcAddr get_proc_addr = platform_xr_get_instance_proc_addr();
    return XR_SUCCEEDED(get_proc_addr(instance, "xrCreateFoveationProfileFB", (PFN_xrVoidFunction*)&xrCreateFoveationProfileFB)) &&
           XR_SUCCEEDED(get_proc_addr(instance, "xrDestroyFoveationProfileFB", (PFN_xrVoidFunction*)&xrDestroyFoveationProfileFB)) &&
           XR_SUCCEEDED(get_proc_addr(instance, "xrUpdateSwapchainFB", (PFN_xrVoidFunction*)&xrUpdateSwapchainFB));
}

static void foveation_views_create(VULKAN_CONTEXT* context, const XrSwapchainImageFoveationVulkanFB* maps, u32 count) {
    for (u32 i = 0; i < count && xr.has_foveation; ++i) {
        VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = maps[i].image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view_info.format = VK_FORMAT_R8G8_UNORM;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = EYE_COUNT;
        xr.has_foveation = maps[i].image && vkCreateImageView(context->device.logical_device, &view_info, context->allocator, &xr.density_views[i]) == VK_SUCCESS;
    }
    if (xr.has_foveation) {
        PRINT_INFO("OpenXR foveation: %u density maps of %ux%u.", count, maps[0].width, maps[0].height);
    } else {
        PRINT_WARNING("OpenXR foveation: the runtime gave no usable density maps, drawing without it.");
    }
}

void vulkan_xr_foveation_set(u32 strength) {
    if (!xr.has_foveation || strength == xr.foveation) {
        return;
    }
    static const XrFoveationLevelFB levels[] = {XR_FOVEATION_LEVEL_NONE_FB, XR_FOVEATION_LEVEL_LOW_FB, XR_FOVEATION_LEVEL_MEDIUM_FB, XR_FOVEATION_LEVEL_HIGH_FB};
    xr.foveation = strength;
    XrFoveationLevelProfileCreateInfoFB level_info = {XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB};
    level_info.level = levels[YMIN(strength, 3u)];
    level_info.dynamic = XR_FOVEATION_DYNAMIC_DISABLED_FB;
    XrFoveationProfileCreateInfoFB profile_info = {XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB};
    profile_info.next = &level_info;
    XrFoveationProfileFB profile = XR_NULL_HANDLE;
    if (xr_check(xrCreateFoveationProfileFB(platform_xr_session_get(), &profile_info, &profile), "xrCreateFoveationProfileFB")) {
        XrSwapchainStateFoveationFB state = {XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB};
        state.profile = profile;
        if (!xr_check(xrUpdateSwapchainFB(xr.swapchain, (const XrSwapchainStateBaseHeaderFB*)&state), "xrUpdateSwapchainFB")) {
            xr.foveation = 0;
        }
        xrDestroyFoveationProfileFB(profile);
    } else {
        xr.foveation = 0;
    }
}

b8 vulkan_xr_has_foveation(void) {
    return xr.has_foveation;
}

VkImageView vulkan_xr_foveation_view_get(const VULKAN_CONTEXT* context) {
    return xr.has_foveation && xr.foveation ? xr.density_views[context->image_index] : VK_NULL_HANDLE;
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

    XrSwapchainCreateInfo swapchain_info = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    swapchain_info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    context->can_copy_pictures = engine_pictures_get() != 0;
    if (context->can_copy_pictures) {
        swapchain_info.usageFlags |= XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
    }
    swapchain_info.format = format;
    swapchain_info.sampleCount = 1;
    swapchain_info.width = xr.eye_width;
    swapchain_info.height = xr.eye_height;
    swapchain_info.faceCount = 1;
    swapchain_info.arraySize = EYE_COUNT;
    swapchain_info.mipCount = 1;
    xr.foveation = 0;
    xr.has_foveation = context->device.supports_density_map && foveation_functions_load();
    XrSwapchainCreateInfoFoveationFB foveation_info = {XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB};
    foveation_info.flags = XR_SWAPCHAIN_CREATE_FOVEATION_FRAGMENT_DENSITY_MAP_BIT_FB;
    if (xr.has_foveation) {
        swapchain_info.next = &foveation_info;
    }
    if (!xr_check(xrCreateSwapchain(session, &swapchain_info, &xr.swapchain), "xrCreateSwapchain")) {
        return false;
    }

    XrSwapchainImageVulkan2KHR images[VULKAN_MAX_SWAPCHAIN_IMAGES];
    XrSwapchainImageFoveationVulkanFB density_maps[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        images[i] = (XrSwapchainImageVulkan2KHR){XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
        density_maps[i] = (XrSwapchainImageFoveationVulkanFB){XR_TYPE_SWAPCHAIN_IMAGE_FOVEATION_VULKAN_FB};
        images[i].next = xr.has_foveation ? &density_maps[i] : 0;
    }
    u32 image_count = 0;
    if (!xr_check(xrEnumerateSwapchainImages(xr.swapchain, VULKAN_MAX_SWAPCHAIN_IMAGES, &image_count, (XrSwapchainImageBaseHeader*)images), "xrEnumerateSwapchainImages")) {
        return false;
    }

    if (xr.has_foveation) {
        foveation_views_create(context, density_maps, image_count);
    }

    // Stand in for the window swapchain, so render targets get created from the eye images.
    VULKAN_SWAPCHAIN* swapchain = &context->swapchain;
    swapchain->image_format.format = format;
    swapchain->image_format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    swapchain->image_count = image_count;
    // Uniforms and descriptor sets go by image, so no two frames in flight may use the same one.
    swapchain->max_frames_in_flight = YMIN(VULKAN_MAX_FRAMES_IN_FLIGHT, image_count);
    swapchain->render_textures = yallocate_aligned(sizeof(TEXTURE) * swapchain->image_count, 8, MEMORY_TAG_RENDERER);
    swapchain->depth_textures = yallocate_aligned(sizeof(TEXTURE) * swapchain->image_count, 8, MEMORY_TAG_RENDERER);
    context->framebuffer_width = xr.eye_width;
    context->framebuffer_height = xr.eye_height;

    if (!vulkan_device_detect_depth_format(&context->device)) {
        PRINT_ERROR("Failed to find a supported depth format!");
        return false;
    }

    for (u32 slot = 0; slot < swapchain->image_count; ++slot) {
        VULKAN_IMAGE* image = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
        image->handle = images[slot].image;
        image->width = xr.eye_width;
        image->height = xr.eye_height;
        image->layer_count = EYE_COUNT;

        VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image->handle;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view_info.format = format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = EYE_COUNT;
        VK_CHECK(vkCreateImageView(context->device.logical_device, &view_info, context->allocator, &image->view));

        char name[64];
        string_format(name, "__internal_vulkan_xr_image_%u__", slot);
        texture_system_wrap_internal(name, xr.eye_width, xr.eye_height, 4, false, true, false, image, &swapchain->render_textures[slot]);
        eye_layers_set(&swapchain->render_textures[slot]);

        VULKAN_IMAGE* depth_image = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
        vulkan_image_create(
            context,
            TEXTURE_TYPE_2D_ARRAY,
            xr.eye_width,
            xr.eye_height,
            1,
            EYE_COUNT,
            context->device.depth_format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            true,
            VK_IMAGE_ASPECT_DEPTH_BIT,
            depth_image);
        texture_system_wrap_internal("__ywmaaengine_default_xr_depth_texture__", xr.eye_width, xr.eye_height, context->device.depth_channel_count, false, true, false, depth_image, &swapchain->depth_textures[slot]);
        eye_layers_set(&swapchain->depth_textures[slot]);
        swapchain->depth_textures[slot].flags |= TEXTURE_FLAG_DEPTH;
        swapchain->depth_textures[slot].generation = ++context->depth_texture_generation;
    }

    PRINT_INFO("OpenXR swapchain created: %u images, with a layer for each eye.", image_count);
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
        // The images belong to the OpenXR swapchain, only the views are ours.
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

    for (u32 i = 0; i < PLATFORM_XR_MAX_LAYERS; ++i) {
        vulkan_xr_layer_destroy(context, i);
    }
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (xr.density_views[i]) {
            vkDestroyImageView(context->device.logical_device, xr.density_views[i], context->allocator);
            xr.density_views[i] = VK_NULL_HANDLE;
        }
    }
    if (xr.swapchain) {
        xrDestroySwapchain(xr.swapchain);
        xr.swapchain = XR_NULL_HANDLE;
    }
    platform_xr_session_destroy();
}

b8 vulkan_xr_frame_begin(VULKAN_CONTEXT* context) {
    xr.frame_eye_count = 0;
    xr.shown_count = 0;

    E_PLATFORM_XR_FRAME_RESULT result = platform_xr_frame_begin();
    if (result == PLATFORM_XR_FRAME_SKIPPED) {
        // Session not running (e.g. headset not worn yet): nothing paces the loop, so don't spin.
        platform_sleep(10);
        return false;
    }
    if (result == PLATFORM_XR_FRAME_NO_RENDER || platform_xr_eye_count() != EYE_COUNT) {
        platform_xr_frame_end(XR_NULL_HANDLE, 0, 0, 0, 0);
        return false;
    }

    // Wait until the GPU is done with the command buffer and resources of this frame in flight.
    VkResult wait_result = vkWaitForFences(context->device.logical_device, 1, &context->in_flight_fences[context->current_frame], true, UINT64_MAX);
    if (!vulkan_result_is_success(wait_result)) {
        PRINT_ERROR("In-flight fence wait failure! error: %s", vulkan_result_string(wait_result, true));
        platform_xr_frame_end(XR_NULL_HANDLE, 0, 0, 0, 0);
        return false;
    }

    vulkan_timing_harvest(context);

    XrSwapchainImageAcquireInfo acquire_info = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrSwapchainImageWaitInfo wait_info = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait_info.timeout = XR_INFINITE_DURATION;
    u32 image_index = 0;
    if (!xr_check(xrAcquireSwapchainImage(xr.swapchain, &acquire_info, &image_index), "xrAcquireSwapchainImage") ||
        !xr_check(xrWaitSwapchainImage(xr.swapchain, &wait_info), "xrWaitSwapchainImage")) {
        platform_xr_frame_end(XR_NULL_HANDLE, 0, 0, 0, 0);
        return false;
    }
    xr.frame_eye_count = EYE_COUNT;
    context->image_index = image_index;

    context->command_buffer_index = context->current_frame;
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    vulkan_command_buffer_reset(command_buffer);
    vulkan_command_buffer_begin(command_buffer, false, false, false);
    vulkan_timing_frame_begin(context);

    // Same flipped viewport as the window, so the engine's projections work unchanged.
    VkViewport viewport = {0.0f, (f32)xr.eye_height, (f32)xr.eye_width, -(f32)xr.eye_height, 0.0f, 1.0f};
    vkCmdSetViewport(command_buffer->handle, 0, 1, &viewport);
    VkRect2D scissor = {{0, 0}, {xr.eye_width, xr.eye_height}};
    vkCmdSetScissor(command_buffer->handle, 0, 1, &scissor);
    context->viewport_rect = (Vector4){{{0.0f, (f32)xr.eye_height, (f32)xr.eye_width, -(f32)xr.eye_height}}};
    context->scissor_rect = (Vector4){{{0.0f, 0.0f, (f32)xr.eye_width, (f32)xr.eye_height}}};

    return true;
}

b8 vulkan_xr_frame_end(VULKAN_CONTEXT* context) {
    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);

    vulkan_timing_frame_end(context);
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

    XrSwapchainImageReleaseInfo release_info = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xrReleaseSwapchainImage(xr.swapchain, &release_info);
    for (u32 i = 0; i < PLATFORM_XR_MAX_LAYERS; ++i) {
        if (xr.layers[i].acquired) {
            xrReleaseSwapchainImage(xr.layers[i].swapchain, &release_info);
            xr.layers[i].acquired = false;
        }
    }

    if (result != VK_SUCCESS) {
        PRINT_ERROR("vkQueueSubmit failed with result: %s", vulkan_result_string(result, true));
        platform_xr_frame_end(XR_NULL_HANDLE, 0, 0, 0, 0);
        return false;
    }

    PLATFORM_XR_QUAD_LAYER quads[PLATFORM_XR_MAX_LAYERS];
    for (u32 i = 0; i < xr.shown_count; ++i) {
        const RENDERER_XR_LAYER* placement = &xr.shown[i].placement;
        quads[i] = (PLATFORM_XR_QUAD_LAYER){
            .swapchain = xr.layers[xr.shown[i].layer].swapchain,
            .x = (i32)placement->x,
            .y = (i32)placement->y,
            .width = (i32)placement->width,
            .height = (i32)placement->height,
            .position = placement->position,
            .orientation = placement->orientation,
            .size = placement->size,
            .straight_alpha = placement->straight_alpha};
    }
    b8 ended = platform_xr_frame_end(xr.swapchain, xr.eye_width, xr.eye_height, quads, xr.shown_count);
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

//START Layers
b8 vulkan_xr_layer_create(VULKAN_CONTEXT* context, u32 width, u32 height, u32* out_layer) {
    if (!xr.enabled || !width || !height || !platform_xr_max_quad_layers_get()) {
        return false;
    }
    u32 slot = 0;
    while (slot < PLATFORM_XR_MAX_LAYERS && xr.layers[slot].swapchain) {
        slot++;
    }
    // The pictures hold colours that are ready for the display. Their bytes are copied, so the image has to be
    // sRGB with the same order of channels; the compositor would take the values of any other for linear light.
    XrSession session = platform_xr_session_get();
    if (slot == PLATFORM_XR_MAX_LAYERS || !swapchain_format_supported(session, VK_FORMAT_R8G8B8A8_SRGB)) {
        PRINT_WARNING("OpenXR: no layer for a picture, %s.", slot == PLATFORM_XR_MAX_LAYERS ? "there are too many" : "the runtime has no RGBA sRGB images");
        return false;
    }

    VULKAN_XR_LAYER layer = {.width = width, .height = height};
    XrSwapchainCreateInfo swapchain_info = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    // Colour attachment: it decides the layout that images are acquired and released in.
    swapchain_info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    swapchain_info.format = VK_FORMAT_R8G8B8A8_SRGB;
    swapchain_info.sampleCount = 1;
    swapchain_info.width = width;
    swapchain_info.height = height;
    swapchain_info.faceCount = 1;
    swapchain_info.arraySize = 1;
    swapchain_info.mipCount = 1;
    if (!xr_check(xrCreateSwapchain(session, &swapchain_info, &layer.swapchain), "xrCreateSwapchain for a layer")) {
        return false;
    }
    XrSwapchainImageVulkan2KHR images[MAX_LAYER_IMAGES];
    for (u32 i = 0; i < MAX_LAYER_IMAGES; ++i) {
        images[i] = (XrSwapchainImageVulkan2KHR){XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
    }
    if (!xr_check(xrEnumerateSwapchainImages(layer.swapchain, MAX_LAYER_IMAGES, &layer.image_count, (XrSwapchainImageBaseHeader*)images), "xrEnumerateSwapchainImages for a layer")) {
        xrDestroySwapchain(layer.swapchain);
        return false;
    }
    for (u32 i = 0; i < layer.image_count; ++i) {
        layer.images[i] = images[i].image;
    }
    xr.layers[slot] = layer;
    *out_layer = slot;
    return true;
}

void vulkan_xr_layer_destroy(VULKAN_CONTEXT* context, u32 layer) {
    if (layer >= PLATFORM_XR_MAX_LAYERS || !xr.layers[layer].swapchain) {
        return;
    }
    u32 kept = 0;
    for (u32 i = 0; i < xr.shown_count; ++i) {
        if (xr.shown[i].layer != layer) {
            xr.shown[kept++] = xr.shown[i];
        }
    }
    xr.shown_count = kept;
    vkDeviceWaitIdle(context->device.logical_device);
    xrDestroySwapchain(xr.layers[layer].swapchain);
    xr.layers[layer] = (VULKAN_XR_LAYER){0};
}

b8 vulkan_xr_layer_copy(VULKAN_CONTEXT* context, u32 layer, TEXTURE* source) {
    if (!xr.frame_eye_count || layer >= PLATFORM_XR_MAX_LAYERS || !xr.layers[layer].swapchain || !source || !source->internal_data) {
        return false;
    }
    VULKAN_XR_LAYER* to = &xr.layers[layer];
    if (to->acquired || source->width != to->width || source->height != to->height || source->channel_count != 4) {
        PRINT_ERROR("OpenXR layer: %s.", to->acquired ? "copied to twice in a frame" : "the picture has another size or format");
        return false;
    }

    XrSwapchainImageAcquireInfo acquire_info = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    u32 image_index = 0;
    if (!xr_check(xrAcquireSwapchainImage(to->swapchain, &acquire_info, &image_index), "xrAcquireSwapchainImage for a layer")) {
        return false;
    }
    // Waits until the compositor doesn't read it any more.
    XrSwapchainImageWaitInfo wait_info = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait_info.timeout = XR_INFINITE_DURATION;
    if (!xr_check(xrWaitSwapchainImage(to->swapchain, &wait_info), "xrWaitSwapchainImage for a layer")) {
        return false;
    }
    to->acquired = true;

    VULKAN_COMMAND_BUFFER* command_buffer = vulkan_command_buffer_current(context);
    VULKAN_IMAGE* from_image = (VULKAN_IMAGE*)source->internal_data;
    VULKAN_IMAGE to_image = {.handle = to->images[image_index], .width = to->width, .height = to->height};
    vulkan_image_transition_state(context, TEXTURE_TYPE_2D, command_buffer, from_image, false, RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_COPY_SRC);
    vulkan_image_transition_state(context, TEXTURE_TYPE_2D, command_buffer, &to_image, false, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_COPY_DST);
    VkImageCopy region = {0};
    region.srcSubresource.aspectMask = region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource.layerCount = region.dstSubresource.layerCount = 1;
    region.extent = (VkExtent3D){to->width, to->height, 1};
    vkCmdCopyImage(command_buffer->handle, from_image->handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to_image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    vulkan_image_transition_state(context, TEXTURE_TYPE_2D, command_buffer, &to_image, false, RHI_RESOURCE_STATE_COPY_DST, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    vulkan_image_transition_state(context, TEXTURE_TYPE_2D, command_buffer, from_image, false, RHI_RESOURCE_STATE_COPY_SRC, RHI_RESOURCE_STATE_SHADER_READ);
    to->has_picture = true;
    return true;
}

static b8 shown_above(const RENDERER_XR_LAYER* a, const RENDERER_XR_LAYER* b) {
    if (a->on_top != b->on_top) {
        return a->on_top;
    }
    return a->distance < b->distance;
}

b8 vulkan_xr_layer_show(u32 layer, const RENDERER_XR_LAYER* placement) {
    if (!xr.frame_eye_count || layer >= PLATFORM_XR_MAX_LAYERS || !xr.layers[layer].has_picture) {
        return false;
    }
    u32 room = platform_xr_max_quad_layers_get();
    if (!placement->on_top) {
        room = room > TOP_LAYERS_RESERVED ? room - TOP_LAYERS_RESERVED : 0;
    }
    if (xr.shown_count >= room) {
        return false;
    }
    u32 at = xr.shown_count++;
    for (; at > 0 && shown_above(&xr.shown[at - 1].placement, placement); --at) {
        xr.shown[at] = xr.shown[at - 1];
    }
    xr.shown[at] = (VULKAN_XR_SHOWN_LAYER){layer, *placement};
    return true;
}
//END Layers
