#include "vulkan_light_grid.h"

#include "core/logger.h"
#include "renderer/light_grid.h"
#include "renderer/renderer_frontend.h"

// Vulkan's largest possible minStorageBufferOffsetAlignment.
#define PART_ALIGNMENT 256

static u64 part_size_get(void) {
    return get_aligned(sizeof(RENDER_LIGHT_GRID), PART_ALIGNMENT);
}

b8 vulkan_light_grid_buffer_ensure(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (context->light_grid_buffer.internal_data) {
        return true;
    }
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, part_size_get() * VULKAN_MAX_SWAPCHAIN_IMAGES, false, &context->light_grid_buffer) ||
        !renderer_renderbuffer_bind(&context->light_grid_buffer, 0)) {
        PRINT_ERROR("Failed to create the buffer for the point lights.");
        return false;
    }
    // No lights until some are set.
    static const u8 no_lights[offsetof(RENDER_LIGHT_GRID, cells)] = {0};
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        renderer_renderbuffer_load_range(&context->light_grid_buffer, i * part_size_get(), sizeof(no_lights), no_lights);
    }
    return true;
}

VkDescriptorBufferInfo vulkan_light_grid_descriptor_get(VULKAN_CONTEXT* context, u32 image_index) {
    return (VkDescriptorBufferInfo){
        ((VULKAN_BUFFER*)context->light_grid_buffer.internal_data)->handle,
        image_index * part_size_get(),
        sizeof(RENDER_LIGHT_GRID)};
}

b8 vulkan_renderer_light_grid_set(RENDERER_PLUGIN* plugin, const struct RENDER_LIGHT_GRID* grid) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!vulkan_light_grid_buffer_ensure(plugin)) {
        return false;
    }
    u64 part = context->image_index * part_size_get();
    return renderer_renderbuffer_load_range(&context->light_grid_buffer, part, light_grid_lights_end(grid), grid) &&
           (grid->index_count == 0 ||
            renderer_renderbuffer_load_range(&context->light_grid_buffer, part + offsetof(RENDER_LIGHT_GRID, indices), grid->index_count * sizeof(u16), grid->indices));
}

void vulkan_light_grid_shutdown(VULKAN_CONTEXT* context) {
    if (context->light_grid_buffer.internal_data) {
        renderer_renderbuffer_unbind(&context->light_grid_buffer);
        renderer_renderbuffer_destroy(&context->light_grid_buffer);
    }
}
