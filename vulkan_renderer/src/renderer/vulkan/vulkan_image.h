#pragma once

#include "vulkan_types.inl"

void vulkan_image_create(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE image_type,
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
    VULKAN_IMAGE* out_image);

void vulkan_image_view_create(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VkFormat format,
    VULKAN_IMAGE* image,
    VkImageAspectFlags aspect_flags);

/**
 * Transitions the provided image from old_layout to new_layout.
 */
void vulkan_image_transition_layout(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_COMMAND_BUFFER* command_buffer,
    VULKAN_IMAGE* image,
    VkFormat format,
    VkImageLayout old_layout,
    VkImageLayout new_layout);

/** @brief The view to draw to an attachment's image, or to one of its layers. */
VkImageView vulkan_image_attachment_view(const RENDER_TARGET_ATTACHMENT* attachment);

/**
 * Transitions the provided image between portable RHI resource states using
 * Synchronization2 when available, falling back to Sync1 on legacy drivers.
 */
void vulkan_image_transition_state(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_COMMAND_BUFFER* command_buffer,
    VULKAN_IMAGE* image,
    b8 is_depth,
    E_RHI_RESOURCE_STATE old_state,
    E_RHI_RESOURCE_STATE new_state);

/** @brief The same for an attachment that is about to be drawn to. Other layers of its image stay as they are. */
void vulkan_image_transition_attachment(
    VULKAN_CONTEXT* context,
    VULKAN_COMMAND_BUFFER* command_buffer,
    const RENDER_TARGET_ATTACHMENT* attachment,
    E_RHI_RESOURCE_STATE old_state,
    E_RHI_RESOURCE_STATE new_state);

/**
 * Copies data in buffer to provided image.
 * @param context The Vulkan context.
 * @param type The type of texture. Provides hints to creation.
 * @param image The image to copy the buffer's data to.
 * @param buffer The buffer whose data will be copied.
 */
void vulkan_image_copy_from_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    E_TEXTURE_FORMAT format,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    VULKAN_COMMAND_BUFFER* command_buffer);

/**
 * @brief Copies data in the provided image to the given buffer.
 *
 * @param context The Vulkan context.
 * @param type The type of texture. Provides hints to layer count.
 * @param image The image to copy the image's data from.
 * @param buffer The buffer to copy to.
 * @param command_buffer The command buffer to be used for the copy.
 */
void vulkan_image_copy_to_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    VULKAN_COMMAND_BUFFER* command_buffer);

/**
 * @brief Copies a single pixel's data from the given image to the provided buffer.
 * 
 * @param context The Vulkan context.
 * @param type The type of texture. Provides hints to layer count.
 * @param image The image to copy the image's data from.
 * @param buffer The buffer to copy to.
 * @param x The x-coordinate of the pixel to copy.
 * @param y The y-coordinate of the pixel to copy.
 * @param command_buffer The command buffer to be used for the copy.
 */
void vulkan_image_copy_pixel_to_buffer(
    VULKAN_CONTEXT* context,
    E_TEXTURE_TYPE type,
    VULKAN_IMAGE* image,
    VkBuffer buffer,
    u32 x,
    u32 y,
    VULKAN_COMMAND_BUFFER* command_buffer);


void vulkan_image_destroy(VULKAN_CONTEXT* context, VULKAN_IMAGE* image);
