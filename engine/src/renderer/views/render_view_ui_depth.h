#pragma once
// The world's depth buffer, for what the UI view draws into the world: panels and lines.

#include "defines.h"
#include "renderer/renderer_types.inl"

#define RENDER_VIEW_UI_MAX_ATTACHMENTS 20  // as many as the frontend's HDR targets

typedef struct RENDER_VIEW_UI_DEPTH {
    TEXTURE textures[RENDER_VIEW_UI_MAX_ATTACHMENTS];  // copies, with IDs of their own
    TEXTURE_MAP maps[RENDER_VIEW_UI_MAX_ATTACHMENTS];
    b8 created;
} RENDER_VIEW_UI_DEPTH;

/** @brief Creates the maps if they aren't there yet. */
b8 render_view_ui_depth_ensure(RENDER_VIEW_UI_DEPTH* depth);
/** @brief Lets shaders read it in this frame. Nobody needs it as it was: the next world clears it. */
void render_view_ui_depth_prepare(RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index);
void render_view_ui_depth_destroy(RENDER_VIEW_UI_DEPTH* depth);
