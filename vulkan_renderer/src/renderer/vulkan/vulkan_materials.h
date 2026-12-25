#pragma once
#include "vulkan_types.inl"

// The values of all materials, in a buffer that both ways of drawing the world share. Each swapchain image has its own
// copy of them, because the GPU may still read those of the frame before.

/** @brief Creates the buffer if it isn't there yet. */
b8 vulkan_materials_ensure(RENDERER_PLUGIN* plugin);
VkDescriptorBufferInfo vulkan_materials_descriptor_get(VULKAN_CONTEXT* context, u32 image_index);
b8 vulkan_renderer_material_buffer_update(RENDERER_PLUGIN* plugin, const struct RENDER_MATERIAL_BUFFER* materials);
void vulkan_materials_shutdown(VULKAN_CONTEXT* context);
