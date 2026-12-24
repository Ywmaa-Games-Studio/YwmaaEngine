#include "vulkan_swapchain.h"

#include "core/engine.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "vulkan_device.h"
#include "vulkan_image.h"

#include "systems/texture_system.h"

static void create(VULKAN_CONTEXT* context, u32 width, u32 height, RENDERER_CONFIG_FLAGS flags, VULKAN_SWAPCHAIN* swapchain);
static void destroy(VULKAN_CONTEXT* context, VULKAN_SWAPCHAIN* swapchain);

void vulkan_swapchain_create(
    VULKAN_CONTEXT* context,
    u32 width,
    u32 height,
    RENDERER_CONFIG_FLAGS flags,
    VULKAN_SWAPCHAIN* out_swapchain) {
    // Simply create a new one.
    create(context, width, height, flags, out_swapchain);
}

void vulkan_swapchain_recreate(
    VULKAN_CONTEXT* context,
    u32 width,
    u32 height,
    VULKAN_SWAPCHAIN* swapchain) {
    // Destroy the old and create a new one.
    destroy(context, swapchain);
    create(context, width, height, swapchain->flags, swapchain);
}

void vulkan_swapchain_destroy(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain) {
    destroy(context, swapchain);

    if (swapchain->depth_textures) {
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            if (swapchain->depth_textures[i].internal_data) {
                yfree(swapchain->depth_textures[i].internal_data);
                swapchain->depth_textures[i].internal_data = 0;
            }
        }
        yfree(swapchain->depth_textures);
        swapchain->depth_textures = 0;
    }

    if (swapchain->render_textures) {
        for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
            if (swapchain->render_textures[i].internal_data) {
                yfree(swapchain->render_textures[i].internal_data);
                swapchain->render_textures[i].internal_data = 0;
            }
        }
        yfree(swapchain->render_textures);
        swapchain->render_textures = 0;
    }
}

b8 vulkan_swapchain_acquire_next_image_index(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain,
    u64 timeout_ns,
    VkSemaphore image_available_semaphore,
    VkFence fence,
    u32* out_image_index) {

    VkResult result = vkAcquireNextImageKHR(
        context->device.logical_device,
        swapchain->handle,
        timeout_ns,
        image_available_semaphore,
        fence,
        out_image_index);

    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        // Trigger swapchain recreation, then boot out of the render loop.
        vulkan_swapchain_recreate(context, context->framebuffer_width, context->framebuffer_height, swapchain);
        PRINT_DEBUG("Swapchain recreated because swapchain returned out of date or suboptimal.");
        return false;
    } else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        PRINT_ERROR("Failed to acquire swapchain image!");
        return false;
    }

    return true;
}

void vulkan_swapchain_present(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain,
    VkQueue present_queue,
    VkSemaphore render_complete_semaphore,
    u32 present_image_index) {

    // Return the image to the swapchain for presentation.
    VkPresentInfoKHR present_info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = &render_complete_semaphore;
    present_info.swapchainCount = 1;
    present_info.pSwapchains = &swapchain->handle;
    present_info.pImageIndices = &present_image_index;
    present_info.pResults = 0;

    VkResult result = vkQueuePresentKHR(present_queue, &present_info);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        // Swapchain is out of date, suboptimal or a framebuffer resize has occurred. Trigger swapchain recreation.
        //vulkan_swapchain_recreate(context, context->framebuffer_width, context->framebuffer_height, swapchain);
    } else if (result != VK_SUCCESS) {
        PRINT_ERROR("Failed to present swap chain image!");
    }

    // Increment (and loop) the index.
    context->current_frame = (context->current_frame + 1) % swapchain->max_frames_in_flight;
}

static void create(VULKAN_CONTEXT* context, u32 width, u32 height, RENDERER_CONFIG_FLAGS flags, VULKAN_SWAPCHAIN* swapchain) {
    VkExtent2D swapchain_extent = {width, height};

    // Choose a swap surface format.
    b8 found = false;
    for (u32 i = 0; i < context->device.swapchain_support.format_count; ++i) {
        VkSurfaceFormatKHR format = context->device.swapchain_support.formats[i];
        // Preferred formats
        if (format.format == VK_FORMAT_B8G8R8A8_UNORM &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            swapchain->image_format = format;
            found = true;
            break;
        }
    }

    if (!found) {
        swapchain->image_format = context->device.swapchain_support.formats[0];
    }


    // FIFO and MAILBOX support vsync, IMMEDIATE does not.
    // TODO: vsync seems to hold up the game update for some reason.
    // It theoretically should be post-update and pre-render where that happens.
    swapchain->flags = flags;
    VkPresentModeKHR present_mode;
    if (flags & RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) {
        present_mode = VK_PRESENT_MODE_FIFO_KHR;
        // Only try for mailbox mode if not in power-saving mode.
        if ((flags & RENDERER_CONFIG_FLAG_POWER_SAVING_BIT) == 0) {
            for (u32 i = 0; i < context->device.swapchain_support.present_mode_count; ++i) {
                VkPresentModeKHR mode = context->device.swapchain_support.present_modes[i];
                if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                    present_mode = mode;
                    break;
                }
            }
        }
    } else {
        // Prefer IMMEDIATE, then MAILBOX, falling back to FIFO (Android usually lacks IMMEDIATE).
        present_mode = VK_PRESENT_MODE_FIFO_KHR;
        b8 has_mailbox = false;
        for (u32 i = 0; i < context->device.swapchain_support.present_mode_count; ++i) {
            VkPresentModeKHR mode = context->device.swapchain_support.present_modes[i];
            if (mode == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
                break;
            }
            if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                has_mailbox = true;
            }
        }
        if (present_mode == VK_PRESENT_MODE_FIFO_KHR && has_mailbox) {
            present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
        }
    }
    PRINT_INFO("Vulkan swapchain present_mode=%d", (int)present_mode);

    // Requery swapchain support.
    vulkan_device_query_swapchain_support(
        context->device.physical_device,
        context->surface,
        &context->device.swapchain_support);

    // Swapchain extent
    if (context->device.swapchain_support.capabilities.currentExtent.width != UINT32_MAX) {
        swapchain_extent = context->device.swapchain_support.capabilities.currentExtent;
    }

    // Clamp to the value allowed by the GPU.
    VkExtent2D min = context->device.swapchain_support.capabilities.minImageExtent;
    VkExtent2D max = context->device.swapchain_support.capabilities.maxImageExtent;
    swapchain_extent.width = YCLAMP(swapchain_extent.width, min.width, max.width);
    swapchain_extent.height = YCLAMP(swapchain_extent.height, min.height, max.height);

    // One image more than frames in flight, or what the surface needs if that is more. Asking for further images
    // made Sponza 3.5 ms per frame slower on a Mali-G610.
    u32 image_count = YMAX(context->device.swapchain_support.capabilities.minImageCount, VULKAN_MAX_FRAMES_IN_FLIGHT + 1);
    if (context->device.swapchain_support.capabilities.maxImageCount > 0 && image_count > context->device.swapchain_support.capabilities.maxImageCount) {
        image_count = context->device.swapchain_support.capabilities.maxImageCount;
    }

    // Per-image arrays in vulkan_types.inl are sized for at most VULKAN_MAX_SWAPCHAIN_IMAGES.
    if (image_count > VULKAN_MAX_SWAPCHAIN_IMAGES) {
        image_count = YMAX(context->device.swapchain_support.capabilities.minImageCount, VULKAN_MAX_SWAPCHAIN_IMAGES);
    }

    // Frames in flight are independent of the image count (some Android drivers require 6+ images).
    swapchain->max_frames_in_flight = YMIN(image_count - 1, VULKAN_MAX_FRAMES_IN_FLIGHT);

    // Swapchain create info
    VkSwapchainCreateInfoKHR swapchain_create_info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    swapchain_create_info.surface = context->surface;
    swapchain_create_info.minImageCount = image_count;
    swapchain_create_info.imageFormat = swapchain->image_format.format;
    swapchain_create_info.imageColorSpace = swapchain->image_format.colorSpace;
    swapchain_create_info.imageExtent = swapchain_extent;
    swapchain_create_info.imageArrayLayers = 1;
    swapchain_create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    context->can_copy_pictures = engine_pictures_get() && (context->device.swapchain_support.capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (context->can_copy_pictures) {
        swapchain_create_info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    // Setup the queue family indices
    if (context->device.graphics_queue_index != context->device.present_queue_index) {
        u32 queueFamilyIndices[] = {
            (u32)context->device.graphics_queue_index,
            (u32)context->device.present_queue_index};
        swapchain_create_info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        swapchain_create_info.queueFamilyIndexCount = 2;
        swapchain_create_info.pQueueFamilyIndices = queueFamilyIndices;
    } else {
        swapchain_create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        swapchain_create_info.queueFamilyIndexCount = 0;
        swapchain_create_info.pQueueFamilyIndices = 0;
    }

    const VkSurfaceCapabilitiesKHR* capabilities = &context->device.swapchain_support.capabilities;

    // Rendering isn't pre-rotated, so prefer identity and let the compositor rotate if needed
    // (on Android, currentTransform follows the device orientation).
    if (capabilities->supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        swapchain_create_info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    } else {
        swapchain_create_info.preTransform = capabilities->currentTransform;
    }

    // Prefer opaque, falling back to whatever the surface supports (Android often only has inherit).
    const VkCompositeAlphaFlagBitsKHR composite_alpha_candidates[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR};
    swapchain_create_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (u32 i = 0; i < sizeof(composite_alpha_candidates) / sizeof(composite_alpha_candidates[0]); ++i) {
        if (capabilities->supportedCompositeAlpha & composite_alpha_candidates[i]) {
            swapchain_create_info.compositeAlpha = composite_alpha_candidates[i];
            break;
        }
    }
    swapchain_create_info.presentMode = present_mode;
    swapchain_create_info.clipped = VK_TRUE;
    swapchain_create_info.oldSwapchain = 0;

    VK_CHECK(vkCreateSwapchainKHR(context->device.logical_device, &swapchain_create_info, context->allocator, &swapchain->handle));

    // Start with a zero frame index.
    context->current_frame = 0;

    // Images
    swapchain->image_count = 0;
    VK_CHECK(vkGetSwapchainImagesKHR(context->device.logical_device, swapchain->handle, &swapchain->image_count, 0));
    PRINT_INFO("Swapchain images: requested %u (surface min %u, max %u), created %u.",
               image_count,
               context->device.swapchain_support.capabilities.minImageCount,
               context->device.swapchain_support.capabilities.maxImageCount,
               swapchain->image_count);
    YASSERT_MSG(swapchain->image_count <= VULKAN_MAX_SWAPCHAIN_IMAGES, "Driver created more swapchain images than VULKAN_MAX_SWAPCHAIN_IMAGES.");
    if (!swapchain->render_textures) {
        swapchain->render_textures = (TEXTURE*)yallocate_aligned(sizeof(TEXTURE) * VULKAN_MAX_SWAPCHAIN_IMAGES, 8, MEMORY_TAG_RENDERER);
        yzero_memory(swapchain->render_textures, sizeof(TEXTURE) * VULKAN_MAX_SWAPCHAIN_IMAGES);
    }
    for (u32 i = 0; i < swapchain->image_count; ++i) {
        if (!swapchain->render_textures[i].internal_data) {
            void* internal_data = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
            yzero_memory(internal_data, sizeof(VULKAN_IMAGE));

            char tex_name[48];
            string_format(tex_name, "__internal_vulkan_swapchain_image_%u__", i);

            texture_system_wrap_internal(
                tex_name,
                swapchain_extent.width,
                swapchain_extent.height,
                4,
                false,
                true,
                false,
                internal_data,
                &swapchain->render_textures[i]);
            if (!swapchain->render_textures[i].internal_data) {
                PRINT_ERROR("Failed to generate new swapchain image texture!");
                return;
            }
        } else {
            // Just update the dimensions.
            texture_system_resize(&swapchain->render_textures[i], swapchain_extent.width, swapchain_extent.height, false);
        }
    }
    VkImage swapchain_images[32];
    VK_CHECK(vkGetSwapchainImagesKHR(context->device.logical_device, swapchain->handle, &swapchain->image_count, swapchain_images));
    for (u32 i = 0; i < swapchain->image_count; ++i) {
        // Update the internal image for each.
        VULKAN_IMAGE* image = (VULKAN_IMAGE*)swapchain->render_textures[i].internal_data;
        image->handle = swapchain_images[i];
        image->width = swapchain_extent.width;
        image->height = swapchain_extent.height;
    }

    // Views
    for (u32 i = 0; i < swapchain->image_count; ++i) {
        VULKAN_IMAGE* image = (VULKAN_IMAGE*)swapchain->render_textures[i].internal_data;
        VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image->handle;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = swapchain->image_format.format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.baseMipLevel = 0;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.baseArrayLayer = 0;
        view_info.subresourceRange.layerCount = 1;

        VK_CHECK(vkCreateImageView(context->device.logical_device, &view_info, context->allocator, &image->view));
    }

    // Depth resources
    if (!vulkan_device_detect_depth_format(&context->device)) {
        context->device.depth_format = VK_FORMAT_UNDEFINED;
        PRINT_ERROR("Failed to find a supported format!");
    }

    if (!swapchain->depth_textures) {
        swapchain->depth_textures = (TEXTURE*)yallocate_aligned(sizeof(TEXTURE) * VULKAN_MAX_SWAPCHAIN_IMAGES, 8, MEMORY_TAG_RENDERER);
        yzero_memory(swapchain->depth_textures, sizeof(TEXTURE) * VULKAN_MAX_SWAPCHAIN_IMAGES);
    }

    for (u32 i = 0; i < context->swapchain.image_count; ++i) {
        // Create depth image and its view.
        VULKAN_IMAGE* image = yallocate_aligned(sizeof(VULKAN_IMAGE), 8, MEMORY_TAG_TEXTURE);
        vulkan_image_create(
            context,
            TEXTURE_TYPE_2D,
            swapchain_extent.width,
            swapchain_extent.height,
            1,
            1,
            context->device.depth_format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            true,
            VK_IMAGE_ASPECT_DEPTH_BIT,
            image);

        // Wrap it in a texture.
        texture_system_wrap_internal(
            "__ywmaaengine_default_depth_texture__",
            swapchain_extent.width,
            swapchain_extent.height,
            context->device.depth_channel_count,
            false,
            true,
            false,
            image,
            &context->swapchain.depth_textures[i]);
        context->swapchain.depth_textures[i].flags |= TEXTURE_FLAG_DEPTH;
    }

    PRINT_INFO("Swapchain created successfully.");
}

static void destroy(VULKAN_CONTEXT* context, VULKAN_SWAPCHAIN* swapchain) {
    vkDeviceWaitIdle(context->device.logical_device);

    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (swapchain->depth_textures && swapchain->depth_textures[i].internal_data) {
            vulkan_image_destroy(context, (VULKAN_IMAGE*)swapchain->depth_textures[i].internal_data);
            yfree(swapchain->depth_textures[i].internal_data);
            swapchain->depth_textures[i].internal_data = 0;
        }
    }

    // Only destroy the views, not the images, since those are owned by the swapchain and are thus
    // destroyed when it is.
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        if (swapchain->render_textures && swapchain->render_textures[i].internal_data) {
            VULKAN_IMAGE* image = (VULKAN_IMAGE*)swapchain->render_textures[i].internal_data;
            if (image->view != VK_NULL_HANDLE) {
                vkDestroyImageView(context->device.logical_device, image->view, context->allocator);
                image->view = VK_NULL_HANDLE;
            }
            image->handle = VK_NULL_HANDLE;
        }
    }

    vkDestroySwapchainKHR(context->device.logical_device, swapchain->handle, context->allocator);
}
