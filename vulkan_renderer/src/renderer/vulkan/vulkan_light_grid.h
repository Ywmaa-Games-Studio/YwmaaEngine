#pragma once
#include "vulkan_types.inl"

// The point lights of the world shader, in a buffer that both ways of drawing the world share. Each swapchain image has
// its own part of it, because the GPU may still read the lights of the frame before.

/** @brief Creates the buffer if it isn't there yet. */
b8 vulkan_light_grid_buffer_ensure(RENDERER_PLUGIN* plugin);
VkDescriptorBufferInfo vulkan_light_grid_descriptor_get(VULKAN_CONTEXT* context, u32 image_index);
b8 vulkan_renderer_light_grid_set(RENDERER_PLUGIN* plugin, const struct RENDER_LIGHT_GRID* grid);
void vulkan_light_grid_shutdown(VULKAN_CONTEXT* context);
