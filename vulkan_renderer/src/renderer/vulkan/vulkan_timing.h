#pragma once

#include "vulkan_types.inl"

/**
 * GPU times of a frame and its passes. They are read once the frame's fence was waited for, so nothing waits for them.
 * In XR both eyes are drawn at once, so the times are of both.
 */

b8 vulkan_timing_create(VULKAN_CONTEXT* context);
void vulkan_timing_destroy(VULKAN_CONTEXT* context);
/** @brief Forgets the timestamps of frames that were not read yet. */
void vulkan_timing_reset(VULKAN_CONTEXT* context);

/** @brief Reads the times of the frame that used the current slot before. Its fence has to be signaled. */
void vulkan_timing_harvest(VULKAN_CONTEXT* context);
/** @brief Starts the time of the whole frame. The command buffer has just begun. */
void vulkan_timing_frame_begin(VULKAN_CONTEXT* context);
void vulkan_timing_frame_end(VULKAN_CONTEXT* context);

/** @brief Times a pass, outside of any renderpass. At most once per frame. */
void vulkan_timing_scope_begin(VULKAN_CONTEXT* context, E_RHI_GPU_TIMING_SCOPE scope);
void vulkan_timing_scope_end(VULKAN_CONTEXT* context, E_RHI_GPU_TIMING_SCOPE scope);
