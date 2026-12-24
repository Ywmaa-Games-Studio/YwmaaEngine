#pragma once

#include "vulkan_types.inl"

/**
 * Batched uploads to vertex and index buffers in device memory.
 * Data is copied to a reusable staging buffer right away. The GPU copies are recorded together and submitted before the
 * frame that is being built, so nothing waits for the GPU. Buffers still in use by an earlier frame are safe to upload to.
 */

/** @brief Destroys the staging buffers. The device has to be idle. */
void vulkan_uploads_shutdown(VULKAN_CONTEXT* context);

/**
 * @brief Adds a copy of data to dest. Draws recorded for the current frame, or later, see the new content.
 * @return False if the data is too large to batch or a resource could not be created. Nothing was uploaded then.
 */
b8 vulkan_uploads_push(VULKAN_CONTEXT* context, VkBuffer dest, u64 dest_offset, u64 size, const void* data);

/** @brief Submits the recorded copies, if there are any. Work submitted to the graphics queue afterwards sees them. */
void vulkan_uploads_submit(VULKAN_CONTEXT* context);
