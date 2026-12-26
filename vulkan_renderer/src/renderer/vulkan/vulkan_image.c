#include "vulkan_image.h"

#include "vulkan_device.h"
#include "vulkan_mdi.h"

#include "core/ymemory.h"
#include "core/logger.h"
#include "resources/image_mips.h"

static u32 mip_levels_get(const VULKAN_IMAGE* image) {
    return image->mip_levels > 0 ? image->mip_levels : 1;
}

static u32 layer_count_get(const VULKAN_IMAGE* image) {
    return image->layer_count > 0 ? image->layer_count : 1;
}

void vulkan_image_create(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    u32 width,
    u32 height,
    u32 mip_levels,
    u32 layer_count,
    VkFormat format,
    VkImageTiling tiling,
    VkImageUsageFlags usage,
    VkMemoryPropertyFlags memory_flags,
    b32 create_view,
    VkImageAspectFlags view_aspect_flags,
    VULKAN_IMAGE* out_image) {

    // Copy params
    out_image->width = width;
    out_image->height = height;
    out_image->mip_levels = mip_levels > 0 ? mip_levels : 1;
    out_image->layer_count = type == TEXTURE_TYPE_CUBE ? 6 : (type == TEXTURE_TYPE_2D_ARRAY ? YMIN(YMAX(layer_count, 1u), TEXTURE_MAX_LAYERS) : 1);
    out_image->memory_flags = memory_flags;
    static u32 last_serial = 0;
    out_image->serial = ++last_serial;

    // Creation info.
    VkImageCreateInfo image_create_info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    switch (type) {
        default:
        case TEXTURE_TYPE_2D:
        case TEXTURE_TYPE_2D_ARRAY:
        case TEXTURE_TYPE_CUBE:  // Intentional, there is no cube image type.
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            break;
    }
    image_create_info.extent.width = width;
    image_create_info.extent.height = height;
    image_create_info.extent.depth = 1;                                 // TODO: Support configurable depth.
    image_create_info.mipLevels = out_image->mip_levels;
    image_create_info.arrayLayers = out_image->layer_count;
    image_create_info.format = format;
    image_create_info.tiling = tiling;
    image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    image_create_info.usage = usage;
    image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;          // TODO: Configurable sample count.
    image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;  // TODO: Configurable sharing mode.

    if (type == TEXTURE_TYPE_CUBE) {
        image_create_info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    VK_CHECK(vkCreateImage(context->device.logical_device, &image_create_info, context->allocator, &out_image->handle));

    // Query memory requirements.
    vkGetImageMemoryRequirements(context->device.logical_device, out_image->handle, &out_image->memory_requirements);

    i32 memory_type = context->find_memory_index(context, out_image->memory_requirements.memoryTypeBits, memory_flags);
    if (memory_type == -1) {
        PRINT_ERROR("Required memory type not found. Image not valid.");
    }

    // Allocate memory
    VkMemoryAllocateInfo memory_allocate_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory_allocate_info.allocationSize = out_image->memory_requirements.size;
    memory_allocate_info.memoryTypeIndex = memory_type;
    VK_CHECK(vkAllocateMemory(context->device.logical_device, &memory_allocate_info, context->allocator, &out_image->memory));

    // Bind the memory
    VK_CHECK(vkBindImageMemory(context->device.logical_device, out_image->handle, out_image->memory, 0));  // TODO: configurable memory offset.

    // Report the memory as in-use.
    b8 is_device_memory = (out_image->memory_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    yallocate_report(out_image->memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);

    // Create view
    if (create_view) {
        out_image->view = 0;
        yzero_memory(out_image->layer_views, sizeof(out_image->layer_views));
        vulkan_image_view_create(context, type, format, out_image, view_aspect_flags);
    }
}

void vulkan_image_view_create(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VkFormat format,
    VULKAN_IMAGE* image,
    VkImageAspectFlags aspect_flags) {
    VkImageViewCreateInfo view_create_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view_create_info.image = image->handle;
    switch (type) {
        case TEXTURE_TYPE_CUBE:
            view_create_info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
            break;
        case TEXTURE_TYPE_2D_ARRAY:
            view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            break;
        default:
        case TEXTURE_TYPE_2D:
            view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            break;
    }
    view_create_info.format = format;
    view_create_info.subresourceRange.aspectMask = aspect_flags;

    // TODO: Make configurable
    view_create_info.subresourceRange.baseMipLevel = 0;
    view_create_info.subresourceRange.levelCount = mip_levels_get(image);
    view_create_info.subresourceRange.baseArrayLayer = 0;
    view_create_info.subresourceRange.layerCount = layer_count_get(image);

    VK_CHECK(vkCreateImageView(context->device.logical_device, &view_create_info, context->allocator, &image->view));

    for (u32 i = 0; type == TEXTURE_TYPE_2D_ARRAY && i < layer_count_get(image); ++i) {
        view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_create_info.subresourceRange.baseArrayLayer = i;
        view_create_info.subresourceRange.layerCount = 1;
        VK_CHECK(vkCreateImageView(context->device.logical_device, &view_create_info, context->allocator, &image->layer_views[i]));
    }
}

static b8 is_one_layer(const RENDER_TARGET_ATTACHMENT* attachment) {
    return attachment->texture->type == TEXTURE_TYPE_2D_ARRAY && attachment->layer != RENDER_TARGET_LAYER_PER_EYE;
}

VkImageView vulkan_image_attachment_view(const RENDER_TARGET_ATTACHMENT* attachment) {
    const VULKAN_IMAGE* image = (const VULKAN_IMAGE*)attachment->texture->internal_data;
    return is_one_layer(attachment) ? image->layer_views[attachment->layer] : image->view;
}

static void vulkan_rhi_state_to_sync2(
    E_RHI_RESOURCE_STATE state,
    b8 is_depth,
    VkImageLayout* out_layout,
    VkPipelineStageFlags2* out_stage,
    VkAccessFlags2* out_access) {
    switch (state) {
        case RHI_RESOURCE_STATE_UNDEFINED:
            *out_layout = VK_IMAGE_LAYOUT_UNDEFINED;
            *out_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
            *out_access = 0;
            break;
        case RHI_RESOURCE_STATE_COMMON:
            *out_layout = VK_IMAGE_LAYOUT_GENERAL;
            *out_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            *out_access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            break;
        case RHI_RESOURCE_STATE_SHADER_READ:
            *out_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            *out_stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            *out_access = VK_ACCESS_2_SHADER_READ_BIT;
            break;
        case RHI_RESOURCE_STATE_COLOR_ATTACHMENT:
            *out_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            *out_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
            *out_access = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
            break;
        case RHI_RESOURCE_STATE_DEPTH_ATTACHMENT:
            *out_layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            *out_stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            *out_access = is_depth
                ? (VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)
                : 0;
            break;
        case RHI_RESOURCE_STATE_COPY_SRC:
            *out_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            *out_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            *out_access = VK_ACCESS_2_TRANSFER_READ_BIT;
            break;
        case RHI_RESOURCE_STATE_COPY_DST:
            *out_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            *out_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            *out_access = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            break;
        case RHI_RESOURCE_STATE_PRESENT:
            *out_layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            *out_stage = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
            *out_access = 0;
            break;
        default:
            *out_layout = VK_IMAGE_LAYOUT_GENERAL;
            *out_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            *out_access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            break;
    }
}

static void vulkan_emit_image_barrier_sync2(
    VULKAN_CONTEXT* context,
    VULKAN_COMMAND_BUFFER* command_buffer,
    const VULKAN_IMAGE* image,
    VkImageAspectFlags aspect,
    u32 base_layer,
    u32 layer_count,
    VkImageLayout old_layout,
    VkImageLayout new_layout,
    VkPipelineStageFlags2 src_stage,
    VkAccessFlags2 src_access,
    VkPipelineStageFlags2 dst_stage,
    VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.dstQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.image = image->handle;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = mip_levels_get(image);
    barrier.subresourceRange.baseArrayLayer = base_layer;
    barrier.subresourceRange.layerCount = layer_count;

    VkDependencyInfo dep_info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep_info.imageMemoryBarrierCount = 1;
    dep_info.pImageMemoryBarriers = &barrier;

    if (vkCmdPipelineBarrier2) {
        vkCmdPipelineBarrier2(command_buffer->handle, &dep_info);
    } else if (vkCmdPipelineBarrier2KHR) {
        vkCmdPipelineBarrier2KHR(command_buffer->handle, &dep_info);
    }
}

static void image_layers_transition(
    VULKAN_CONTEXT* context,
    VULKAN_COMMAND_BUFFER* command_buffer,
    const VULKAN_IMAGE* image,
    u32 base_layer,
    u32 layer_count,
    b8 is_depth,
    E_RHI_RESOURCE_STATE old_state,
    E_RHI_RESOURCE_STATE new_state) {
    if (!context || !command_buffer || !image) {
        return;
    }

    VkImageLayout old_layout, new_layout;
    VkPipelineStageFlags2 src_stage, dst_stage;
    VkAccessFlags2 src_access, dst_access;
    vulkan_rhi_state_to_sync2(old_state, is_depth, &old_layout, &src_stage, &src_access);
    vulkan_rhi_state_to_sync2(new_state, is_depth, &new_layout, &dst_stage, &dst_access);

    if (old_state == RHI_RESOURCE_STATE_UNDEFINED) {
        // The old content is not needed, but the image is shared by all frames, so what earlier frames do with it has to end.
        switch (new_state) {
            case RHI_RESOURCE_STATE_COLOR_ATTACHMENT:
                src_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                src_access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
                break;
            case RHI_RESOURCE_STATE_DEPTH_ATTACHMENT:
                src_stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                src_access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                break;
            default:
                src_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                src_access = VK_ACCESS_2_MEMORY_WRITE_BIT;
                break;
        }
    }

    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    if (is_depth) {
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (context->device.depth_format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
            context->device.depth_format == VK_FORMAT_D24_UNORM_S8_UINT) {
            aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
    }

    if (context->device.supports_sync2 && (vkCmdPipelineBarrier2 || vkCmdPipelineBarrier2KHR)) {
        vulkan_emit_image_barrier_sync2(
            context, command_buffer, image, aspect, base_layer, layer_count,
            old_layout, new_layout, src_stage, src_access, dst_stage, dst_access);
        return;
    }

    // Legacy Sync1 fallback.
    VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.dstQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.image = image->handle;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = mip_levels_get(image);
    barrier.subresourceRange.baseArrayLayer = base_layer;
    barrier.subresourceRange.layerCount = layer_count;
    barrier.srcAccessMask = (VkAccessFlags)src_access;
    barrier.dstAccessMask = (VkAccessFlags)dst_access;

    VkPipelineStageFlags s1 = src_stage ? (VkPipelineStageFlags)src_stage : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags d1 = dst_stage ? (VkPipelineStageFlags)dst_stage : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    vkCmdPipelineBarrier(command_buffer->handle, s1, d1, 0, 0, 0, 0, 0, 1, &barrier);
}

void vulkan_image_transition_state(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_COMMAND_BUFFER* command_buffer,
    VULKAN_IMAGE* image,
    b8 is_depth,
    E_RHI_RESOURCE_STATE old_state,
    E_RHI_RESOURCE_STATE new_state) {
    (void)type;
    if (image) {
        image_layers_transition(context, command_buffer, image, 0, layer_count_get(image), is_depth, old_state, new_state);
    }
}

void vulkan_image_transition_attachment(
    VULKAN_CONTEXT* context,
    VULKAN_COMMAND_BUFFER* command_buffer,
    const RENDER_TARGET_ATTACHMENT* attachment,
    E_RHI_RESOURCE_STATE old_state,
    E_RHI_RESOURCE_STATE new_state) {
    const VULKAN_IMAGE* image = (const VULKAN_IMAGE*)attachment->texture->internal_data;
    b8 one_layer = is_one_layer(attachment);
    image_layers_transition(
        context, command_buffer, image,
        one_layer ? attachment->layer : 0,
        one_layer ? 1 : layer_count_get(image),
        attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH, old_state, new_state);
}

void vulkan_image_transition_layout(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_COMMAND_BUFFER* command_buffer,
    VULKAN_IMAGE* image,
    VkFormat format,
    VkImageLayout old_layout,
    VkImageLayout new_layout) {
    (void)format;
    VkPipelineStageFlags2 src_stage2 = 0;
    VkPipelineStageFlags2 dst_stage2 = 0;
    VkAccessFlags2 src_access2 = 0;
    VkAccessFlags2 dst_access2 = 0;

    // Don't care about the old layout - transition to optimal layout (for the underlying implementation).
    if (old_layout == VK_IMAGE_LAYOUT_UNDEFINED && new_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        src_access2 = VK_ACCESS_2_MEMORY_WRITE_BIT;
        dst_access2 = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        src_stage2 = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;  // Earlier frames may still use the image.
        dst_stage2 = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        src_access2 = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        dst_access2 = VK_ACCESS_2_SHADER_READ_BIT;
        src_stage2 = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        dst_stage2 = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        src_access2 = VK_ACCESS_2_TRANSFER_READ_BIT;
        dst_access2 = VK_ACCESS_2_SHADER_READ_BIT;
        src_stage2 = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        dst_stage2 = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        src_access2 = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        dst_access2 = VK_ACCESS_2_TRANSFER_READ_BIT;
        src_stage2 = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        dst_stage2 = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_UNDEFINED && new_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        src_access2 = VK_ACCESS_2_MEMORY_WRITE_BIT;
        dst_access2 = VK_ACCESS_2_TRANSFER_READ_BIT;
        src_stage2 = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;  // Earlier frames may still use the image.
        dst_stage2 = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    } else {
        PRINT_ERROR("unsupported layout transition!");
        return;
    }

    u32 layer_count = layer_count_get(image);
    if (context->device.supports_sync2 && (vkCmdPipelineBarrier2 || vkCmdPipelineBarrier2KHR)) {
        vulkan_emit_image_barrier_sync2(
            context, command_buffer, image, VK_IMAGE_ASPECT_COLOR_BIT, 0, layer_count,
            old_layout, new_layout, src_stage2, src_access2, dst_stage2, dst_access2);
        return;
    }

    VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.dstQueueFamilyIndex = context->device.graphics_queue_index;
    barrier.image = image->handle;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = mip_levels_get(image);
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = layer_count;
    barrier.srcAccessMask = (VkAccessFlags)src_access2;
    barrier.dstAccessMask = (VkAccessFlags)dst_access2;

    vkCmdPipelineBarrier(
        command_buffer->handle,
        (VkPipelineStageFlags)src_stage2, (VkPipelineStageFlags)dst_stage2,
        0,
        0, 0,
        0, 0,
        1, &barrier);
}

void vulkan_image_copy_from_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    E_TEXTURE_FORMAT format,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    VULKAN_COMMAND_BUFFER* command_buffer) {
    // One region per mip level; the levels are one after another in the buffer.
    VkBufferImageCopy regions[32];
    yzero_memory(regions, sizeof(regions));
    u32 layer_count = layer_count_get(image);
    u32 level_count = YMIN(mip_levels_get(image), 32u);
    u64 offset = 0;
    for (u32 level = 0; level < level_count; ++level) {
        VkBufferImageCopy* region = &regions[level];
        region->bufferOffset = offset;
        region->imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region->imageSubresource.mipLevel = level;
        region->imageSubresource.layerCount = layer_count;
        region->imageExtent.width = image_mip_dimension(image->width, level);
        region->imageExtent.height = image_mip_dimension(image->height, level);
        region->imageExtent.depth = 1;
        offset += texture_format_level_size(format, region->imageExtent.width, region->imageExtent.height) * layer_count;
    }

    vkCmdCopyBufferToImage(
        command_buffer->handle,
        buffer,
        image->handle,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        level_count,
        regions);
}


void vulkan_image_copy_to_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    VULKAN_COMMAND_BUFFER* command_buffer) {
    VkBufferImageCopy region = {0};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;

    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = layer_count_get(image);

    region.imageExtent.width = image->width;
    region.imageExtent.height = image->height;
    region.imageExtent.depth = 1;

    vkCmdCopyImageToBuffer(
        command_buffer->handle,
        image->handle,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        buffer,
        1,
        &region);
}

void vulkan_image_copy_pixel_to_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    u32 x,
    u32 y,
    VULKAN_COMMAND_BUFFER* command_buffer) {
    VkBufferImageCopy region = {0};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;

    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = layer_count_get(image);

    region.imageOffset.x = x;
    region.imageOffset.y = y;
    region.imageExtent.width = 1;
    region.imageExtent.height = 1;
    region.imageExtent.depth = 1;

    vkCmdCopyImageToBuffer(
        command_buffer->handle,
        image->handle,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        buffer,
        1,
        &region);
}

void vulkan_image_destroy(VULKAN_CONTEXT* context, VULKAN_IMAGE* image) {
    vulkan_mdi_image_forget(context, image->serial);
    image->serial = 0;
    if (image->view) {
        vkDestroyImageView(context->device.logical_device, image->view, context->allocator);
        image->view = 0;
    }
    for (u32 i = 0; i < TEXTURE_MAX_LAYERS; ++i) {
        if (image->layer_views[i]) {
            vkDestroyImageView(context->device.logical_device, image->layer_views[i], context->allocator);
            image->layer_views[i] = 0;
        }
    }
    if (image->memory) {
        vkFreeMemory(context->device.logical_device, image->memory, context->allocator);
        image->memory = 0;
    }
    if (image->handle) {
        vkDestroyImage(context->device.logical_device, image->handle, context->allocator);
        image->handle = 0;
    }

    // Report the memory as no longer in-use.
    b8 is_device_memory = (image->memory_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    yfree_report(image->memory_requirements.size, is_device_memory ? MEMORY_TAG_GPU_LOCAL : MEMORY_TAG_VULKAN);
    yzero_memory(&image->memory_requirements, sizeof(VkMemoryRequirements));
}
