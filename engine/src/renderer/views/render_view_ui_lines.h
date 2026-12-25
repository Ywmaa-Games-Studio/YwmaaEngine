#pragma once
// Draws the lines of renderer/debug_lines.h, as a part of the UI view: after tonemapping, so their colours are exact.
// What the world has in front of them is found by comparing with its depth buffer, as for UI panels in the world.

#include "defines.h"
#include "renderer/renderer_types.inl"
#include "renderer/views/render_view_ui_depth.h"

typedef struct RENDER_VIEW_UI_LINES {
    RENDERPASS* screen_pass;
    b8 created, failed;  // made when the first line is drawn
    struct SHADER* shader;
    u16 projection_location, view_location, screen_location, depth_location;
    RENDER_BUFFER vertex_buffer;  // a region for each frame that can be on its way
    RENDER_BUFFER index_buffer;
    u32 region;
    u32 instance_ids[RENDER_VIEW_UI_MAX_ATTACHMENTS];
    u32 count;  // in this frame
} RENDER_VIEW_UI_LINES;

void render_view_ui_lines_create(RENDERPASS* screen_pass, RENDER_VIEW_UI_LINES* out_lines);
void render_view_ui_lines_destroy(RENDER_VIEW_UI_LINES* lines);
/** @brief Uploads this frame's lines. Returns true if there are any, and then the depth has to be ready for shaders. */
b8 render_view_ui_lines_prepare(RENDER_VIEW_UI_LINES* lines, RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index);
void render_view_ui_lines_draw(RENDER_VIEW_UI_LINES* lines, RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index);
