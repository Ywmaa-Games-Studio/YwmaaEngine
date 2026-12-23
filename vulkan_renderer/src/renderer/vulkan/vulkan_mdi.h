#pragma once

#include "defines.h"
#include "renderer/renderer_types.inl"

struct VULKAN_CONTEXT;

void vulkan_mdi_shutdown(struct VULKAN_CONTEXT* context);

b8 vulkan_renderer_mdi_world_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    const RHI_MDI_WORLD_DRAW_ITEM* items,
    u32 item_count,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset);

b8 vulkan_renderer_mdi_shadow_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const Matrice4* models,
    u32 model_count,
    RENDER_BUFFER* indirect_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count);

b8 vulkan_renderer_instanced_cubes_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset);
