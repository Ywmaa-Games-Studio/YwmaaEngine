#include "vulkan_window.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/vulkan_platform.h"
#include "systems/texture_system.h"
#include "vulkan_backend.h"
#include "vulkan_device.h"
#include "vulkan_swapchain.h"
#include "vulkan_utils.h"

typedef struct WINDOW_IMAGE {
    VULKAN_IMAGE image;  // the swapchain owns its handle
    TEXTURE texture;
    RENDER_TARGET_ATTACHMENT attachment;
    RENDER_TARGET target;
    VkSemaphore finished;  // presenting it waits for this
} WINDOW_IMAGE;

typedef struct VULKAN_WINDOW {
    PLATFORM_WINDOW handle;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;  // 0: to be made
    u32 asked_width, asked_height;  // what the swapchain was made for. A surface can insist on another size
    b8 is_outdated;
    b8 is_lost;    // the surface
    b8 has_failed; // not tried again
    b8 is_drawn;   // in this frame
    VkSemaphore available[VULKAN_MAX_FRAMES_IN_FLIGHT];
    u32 image_index;
    u32 image_count;
    WINDOW_IMAGE images[VULKAN_MAX_SWAPCHAIN_IMAGES];
} VULKAN_WINDOW;

//START Life
static void images_destroy(RENDERER_PLUGIN* plugin, VULKAN_WINDOW* window) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    for (u32 i = 0; i < window->image_count; ++i) {
        WINDOW_IMAGE* image = &window->images[i];
        if (image->target.attachments) vulkan_renderer_render_target_destroy(plugin, &image->target, false);
        if (image->image.view) vkDestroyImageView(context->device.logical_device, image->image.view, context->allocator);
        if (image->finished) vkDestroySemaphore(context->device.logical_device, image->finished, context->allocator);
        yzero_memory(image, sizeof(WINDOW_IMAGE));
    }
    window->image_count = 0;
}

// The GPU must be done with it.
static void surface_destroy(RENDERER_PLUGIN* plugin, VULKAN_WINDOW* window) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    // Presenting may still use the images' semaphores until the swapchain is gone.
    if (window->swapchain) vkDestroySwapchainKHR(context->device.logical_device, window->swapchain, context->allocator);
    window->swapchain = 0;
    images_destroy(plugin, window);
    if (window->surface) vkDestroySurfaceKHR(context->instance, window->surface, context->allocator);
    window->surface = 0;
}

static void window_destroy(RENDERER_PLUGIN* plugin, u32 index) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_WINDOW* window = context->windows[index];
    if (!window) return;
    vkDeviceWaitIdle(context->device.logical_device);
    surface_destroy(plugin, window);
    for (u32 i = 0; i < VULKAN_MAX_FRAMES_IN_FLIGHT; ++i) {
        if (window->available[i]) vkDestroySemaphore(context->device.logical_device, window->available[i], context->allocator);
    }
    yfree(window);
    context->windows[index] = 0;
}

void vulkan_renderer_window_destroy(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW handle) {
    const VULKAN_CONTEXT* context = (const VULKAN_CONTEXT*)plugin->internal_context;
    if (handle.index >= PLATFORM_WINDOWS_MAX || !context->windows[handle.index]) return;
    if (platform_window_equal(context->windows[handle.index]->handle, handle)) window_destroy(plugin, handle.index);
}

void vulkan_windows_destroy(RENDERER_PLUGIN* plugin) {
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) window_destroy(plugin, i);
}

static VkSemaphore semaphore_create(VULKAN_CONTEXT* context) {
    VkSemaphoreCreateInfo info = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore semaphore = 0;
    VK_CHECK(vkCreateSemaphore(context->device.logical_device, &info, context->allocator, &semaphore));
    return semaphore;
}

static VULKAN_WINDOW* window_create(VULKAN_CONTEXT* context, PLATFORM_WINDOW handle) {
    VULKAN_WINDOW* window = yallocate_aligned(sizeof(VULKAN_WINDOW), 8, MEMORY_TAG_RENDERER);
    yzero_memory(window, sizeof(VULKAN_WINDOW));
    window->handle = handle;
    for (u32 i = 0; i < VULKAN_MAX_FRAMES_IN_FLIGHT; ++i) window->available[i] = semaphore_create(context);
    return window;
}
//END Life

//START Swapchain
// One that doesn't make the others wait, if there is one. Without tearing if possible.
static VkPresentModeKHR present_mode_choose(const VULKAN_SWAPCHAIN_SUPPORT_INFO* support) {
    VkPresentModeKHR chosen = VK_PRESENT_MODE_FIFO_KHR;
    for (u32 i = 0; i < support->present_mode_count; ++i) {
        if (support->present_modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) return VK_PRESENT_MODE_MAILBOX_KHR;
        if (support->present_modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) chosen = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    return chosen;
}

static b8 surface_create(VULKAN_CONTEXT* context, VULKAN_WINDOW* window) {
    if (!platform_create_vulkan_surface(context, window->handle, &window->surface)) return false;
    VkBool32 can_present = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(context->device.physical_device, (u32)context->device.present_queue_index, window->surface, &can_present);
    if (!can_present) PRINT_ERROR("Vulkan: the GPU can't show pictures in this window.");
    return can_present;
}

static b8 swapchain_create(RENDERER_PLUGIN* plugin, VULKAN_WINDOW* window, u32 width, u32 height, RENDERPASS* pass) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VkDevice device = context->device.logical_device;
    window->asked_width = width;
    window->asked_height = height;
    window->is_outdated = false;

    VULKAN_SWAPCHAIN_SUPPORT_INFO support = {0};
    vulkan_device_query_swapchain_support(context->device.physical_device, window->surface, &support);
    VkSwapchainCreateInfoKHR info = vulkan_swapchain_info_get(context, window->surface, &support.capabilities, width, height);
    info.imageFormat = context->swapchain.image_format.format;  // the pass was made for it
    info.imageColorSpace = context->swapchain.image_format.colorSpace;
    info.presentMode = present_mode_choose(&support);
    info.oldSwapchain = window->swapchain;
    b8 has_format = false;
    for (u32 i = 0; i < support.format_count; ++i) {
        has_format |= support.formats[i].format == info.imageFormat && support.formats[i].colorSpace == info.imageColorSpace;
    }
    if (support.formats) yfree(support.formats);
    if (support.present_modes) yfree(support.present_modes);
    if (!has_format) {
        PRINT_ERROR("Vulkan: this window has other colour formats than the main one, so nothing can be drawn into it.");
        window->has_failed = true;
        return false;
    }

    VkSwapchainKHR swapchain = 0;
    VkResult result = VK_SUCCESS;
    // Minimized on some systems: it has no size.
    if (info.imageExtent.width == 0 || info.imageExtent.height == 0) {
        window->is_outdated = true;
        return false;
    }
    vkDeviceWaitIdle(device);
    result = vkCreateSwapchainKHR(device, &info, context->allocator, &swapchain);
    if (window->swapchain) vkDestroySwapchainKHR(device, window->swapchain, context->allocator);
    window->swapchain = 0;
    images_destroy(plugin, window);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Vulkan: no swapchain for a window: %s", vulkan_result_string(result, true));
        window->is_lost = result == VK_ERROR_SURFACE_LOST_KHR;
        window->has_failed = !window->is_lost;
        return false;
    }
    window->swapchain = swapchain;

    VkImage images[VULKAN_MAX_SWAPCHAIN_IMAGES];
    u32 count = VULKAN_MAX_SWAPCHAIN_IMAGES;
    VK_CHECK(vkGetSwapchainImagesKHR(device, swapchain, &count, images));
    window->image_count = count;
    for (u32 i = 0; i < count; ++i) {
        WINDOW_IMAGE* image = &window->images[i];
        image->finished = semaphore_create(context);
        image->image.handle = images[i];
        image->image.width = info.imageExtent.width;
        image->image.height = info.imageExtent.height;
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = images[i];
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = info.imageFormat;
        view.subresourceRange = (VkImageSubresourceRange){.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1};
        VK_CHECK(vkCreateImageView(device, &view, context->allocator, &image->image.view));
        texture_system_wrap_internal("__window_image__", info.imageExtent.width, info.imageExtent.height, 4, false, true, false, &image->image, &image->texture);

        RENDER_TARGET_ATTACHMENT attachment = pass->targets[0].attachments[0];
        attachment.texture = &image->texture;
        image->target.attachment_count = 1;
        image->target.attachments = &image->attachment;
        vulkan_renderer_render_target_create(plugin, 1, &attachment, pass, info.imageExtent.width, info.imageExtent.height, &image->target);
    }
    PRINT_DEBUG("Vulkan: swapchain for window %u, %u x %u, %u images, present mode %d.", window->handle.index, info.imageExtent.width, info.imageExtent.height,
                count, (int)info.presentMode);
    return true;
}
//END Swapchain

//START Frame
RENDER_TARGET* vulkan_renderer_window_begin(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW handle, u32 width, u32 height, RENDERPASS* pass) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (handle.index == 0 || handle.index >= PLATFORM_WINDOWS_MAX || !platform_window_is_open(handle)) return 0;
    VULKAN_WINDOW* window = context->windows[handle.index];
    if (window && !platform_window_equal(window->handle, handle)) {
        window_destroy(plugin, handle.index);
        window = 0;
    }
    if (!window) window = context->windows[handle.index] = window_create(context, handle);
    if (window->has_failed || window->is_drawn) return 0;

    if (window->is_lost) {
        PRINT_WARNING("Vulkan: the surface of window %u was lost, making a new one.", handle.index);
        vkDeviceWaitIdle(context->device.logical_device);
        surface_destroy(plugin, window);
        window->is_lost = false;
    }
    if (!window->surface && !surface_create(context, window)) {
        window->has_failed = true;
        return 0;
    }
    if (!window->swapchain || window->is_outdated || window->asked_width != width || window->asked_height != height) {
        if (!swapchain_create(plugin, window, width, height, pass)) return 0;
    }

    // If all images are in use, it is this window's turn in a later frame. It still has to wait a moment: with 0, NVIDIA's
    // driver doesn't look on Wayland which images the compositor has given back, and never finds one. That takes it 0.01 ms.
    const u64 wait = 1000000;  // nanoseconds
    VkResult result = vkAcquireNextImageKHR(context->device.logical_device, window->swapchain, wait, window->available[context->current_frame], 0, &window->image_index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) window->is_outdated = true;
    else if (result == VK_ERROR_SURFACE_LOST_KHR) window->is_lost = true;
    else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR && result != VK_NOT_READY && result != VK_TIMEOUT) {
        PRINT_ERROR("Vulkan: no image for a window: %s", vulkan_result_string(result, true));
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return 0;
    window->is_drawn = true;
    return &window->images[window->image_index].target;
}

u32 vulkan_windows_semaphores_get(const VULKAN_CONTEXT* context, VkSemaphore* out_wait, VkSemaphore* out_signal) {
    u32 count = 0;
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        const VULKAN_WINDOW* window = context->windows[i];
        if (!window || !window->is_drawn) continue;
        out_wait[count] = window->available[context->current_frame];
        out_signal[count] = window->images[window->image_index].finished;
        ++count;
    }
    return count;
}

void vulkan_windows_present(VULKAN_CONTEXT* context) {
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        VULKAN_WINDOW* window = context->windows[i];
        if (!window || !window->is_drawn) continue;
        window->is_drawn = false;
        platform_window_present_begin(window->handle);
        VkPresentInfoKHR info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &window->images[window->image_index].finished;
        info.swapchainCount = 1;
        info.pSwapchains = &window->swapchain;
        info.pImageIndices = &window->image_index;
        VkResult result = vkQueuePresentKHR(context->device.present_queue, &info);
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) continue;
        platform_window_present_failed(window->handle);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) window->is_outdated = true;
        else if (result == VK_ERROR_SURFACE_LOST_KHR) window->is_lost = true;
        else PRINT_ERROR("Vulkan: a window's picture can't be shown: %s", vulkan_result_string(result, true));
    }
}
//END Frame
