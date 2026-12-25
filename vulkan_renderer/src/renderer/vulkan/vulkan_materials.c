#include "vulkan_materials.h"

#include "core/logger.h"
#include "renderer/material_buffer.h"
#include "renderer/renderer_frontend.h"

// Vulkan's largest possible minStorageBufferOffsetAlignment.
STATIC_ASSERT(MATERIAL_BUFFER_SIZE % 256 == 0, "The copies of the materials' values have to be aligned.");

b8 vulkan_materials_ensure(RENDERER_PLUGIN* plugin) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (context->materials_buffer.internal_data) {
        return true;
    }
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, (u64)MATERIAL_BUFFER_SIZE * VULKAN_MAX_SWAPCHAIN_IMAGES, false, &context->materials_buffer) ||
        !renderer_renderbuffer_bind(&context->materials_buffer, 0)) {
        PRINT_ERROR("Failed to create the buffer for the values of materials.");
        return false;
    }
    return true;
}

VkDescriptorBufferInfo vulkan_materials_descriptor_get(VULKAN_CONTEXT* context, u32 image_index) {
    return (VkDescriptorBufferInfo){
        ((VULKAN_BUFFER*)context->materials_buffer.internal_data)->handle,
        (u64)image_index * MATERIAL_BUFFER_SIZE,
        MATERIAL_BUFFER_SIZE};
}

b8 vulkan_renderer_material_buffer_update(RENDERER_PLUGIN* plugin, const struct RENDER_MATERIAL_BUFFER* materials) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    u64* copy_revision = &context->materials_revisions[context->image_index];
    if (*copy_revision == materials->revision) {
        return true;
    }
    if (!vulkan_materials_ensure(plugin)) {
        return false;
    }
    const u64 copy = (u64)context->image_index * MATERIAL_BUFFER_SIZE;
    for (u64 offset = 0, size = 0; material_buffer_next_change(materials, *copy_revision, &offset, &size);) {
        if (!renderer_renderbuffer_load_range(&context->materials_buffer, copy + offset, size, materials->bytes + offset)) {
            return false;
        }
    }
    *copy_revision = materials->revision;
    return true;
}

void vulkan_materials_shutdown(VULKAN_CONTEXT* context) {
    if (context->materials_buffer.internal_data) {
        renderer_renderbuffer_unbind(&context->materials_buffer);
        renderer_renderbuffer_destroy(&context->materials_buffer);
    }
}
