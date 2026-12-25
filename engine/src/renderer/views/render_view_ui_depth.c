#include "render_view_ui_depth.h"

#include "core/ymemory.h"
#include "renderer/renderer_frontend.h"

#define DEPTH_ID_FIRST 0x7B000000u  // the renderer's own textures have IDs that the texture system never reaches

b8 render_view_ui_depth_ensure(RENDER_VIEW_UI_DEPTH* depth) {
    for (u32 i = 0; i < RENDER_VIEW_UI_MAX_ATTACHMENTS && !depth->created; ++i) {
        TEXTURE_MAP* map = &depth->maps[i];
        if (map->internal_data) continue;
        map->texture = &depth->textures[i];
        map->use = TEXTURE_USE_UNKNOWN;
        map->filter_minify = map->filter_magnify = TEXTURE_FILTER_MODE_NEAREST;
        map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
        if (!renderer_texture_map_resources_acquire(map)) return false;
    }
    depth->created = true;
    return true;
}

void render_view_ui_depth_prepare(RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index) {
    TEXTURE* texture = renderer_depth_attachment_get(attachment_index);
    renderer_depth_texture_copy(&depth->textures[attachment_index], texture, DEPTH_ID_FIRST + attachment_index);
    renderer_texture_transition(texture, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
}

void render_view_ui_depth_destroy(RENDER_VIEW_UI_DEPTH* depth) {
    for (u32 i = 0; i < RENDER_VIEW_UI_MAX_ATTACHMENTS; ++i) {
        if (depth->maps[i].internal_data) renderer_texture_map_resources_release(&depth->maps[i]);
    }
    yzero_memory(depth, sizeof(RENDER_VIEW_UI_DEPTH));
}
