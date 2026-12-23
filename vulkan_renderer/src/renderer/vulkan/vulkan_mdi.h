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
