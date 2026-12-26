#pragma once

#include "defines.h"
#include "renderer/renderer_types.inl"

struct VULKAN_CONTEXT;

void vulkan_mdi_shutdown(struct VULKAN_CONTEXT* context);

u32 vulkan_renderer_texture_number_get(RENDERER_PLUGIN* plugin, const struct TEXTURE_MAP* map);
b8 vulkan_renderer_mdi_objects_update(RENDERER_PLUGIN* plugin, RENDERPASS* pass, const RHI_MDI_OBJECT* objects, u32 object_count, u64 revision);

b8 vulkan_renderer_mdi_world_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_DRAW_RANGE* ranges,
    u32 range_count);

b8 vulkan_renderer_mdi_shadow_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count);

b8 vulkan_renderer_mdi_shader_prepare(RENDERER_PLUGIN* plugin, RENDERPASS* pass, const char* shader, u32 variant, b8 is_shadow);
void vulkan_renderer_mdi_shader_release(RENDERER_PLUGIN* plugin, const char* shader);

/** @brief Its places in the list of textures are free for others. For an image that the GPU is done with. */
void vulkan_mdi_image_forget(struct VULKAN_CONTEXT* context, u32 image_serial);

b8 vulkan_renderer_instanced_cubes_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset);
