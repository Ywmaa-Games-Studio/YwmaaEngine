#pragma once
// Panels of the UI host in the world (ui/ui_world_panel.h), as a part of the UI view. Each has a picture, which is
// drawn before the renderpass when the panel has changed. The pictures are shown on rectangles in the UI's pass,
// after tonemapping, so their colours are exactly the UI's. What the world has in front of them is found by
// comparing with its depth buffer.
// In a headset, a panel with xr_layer is shown by the compositor instead: its picture is copied to a layer when it
// has changed. Such a panel is over all the others, so the beam and the dot of a controller are layers, too.

#include "defines.h"
#include "renderer/render_ui_draw.h"
#include "renderer/views/render_view_ui_depth.h"
#include "ui/ui_world_panel.h"

typedef struct RENDER_VIEW_UI_PANELS {
    //START Drawing the pictures
    RENDERPASS* screen_pass;
    b8 created, failed;  // made when the first panel is seen
    RENDERPASS picture_pass;
    UI_DRAWER drawer;
    u32 next_picture_id;
    //END Drawing the pictures
    //START Showing them
    struct SHADER* shader;
    u16 projection_location, view_location, panel_location, picture_location, depth_location;
    RENDER_BUFFER vertex_buffer;
    TEXTURE_MAP white_map;
    u32 white_instance;
    UI_WORLD_PANEL* visible[UI_HOST_MAX_PANELS];  // in the current picture of the world, furthest first
    u32 visible_count;
    Vector3 eye;  // in XR the middle between them
    //END Showing them
    //START Layers of the headset's compositor
    TEXTURE pointer_picture;  // dots and a beam, see pointer_layer_create
    u32 pointer_layer;
    b8 has_pointer_layer, pointer_layer_failed;
    //END Layers of the headset's compositor
} RENDER_VIEW_UI_PANELS;

void render_view_ui_panels_create(RENDERPASS* screen_pass, RENDER_VIEW_UI_PANELS* out_panels);
void render_view_ui_panels_destroy(RENDER_VIEW_UI_PANELS* panels);
/** @brief Returns true if there is something to draw, and then the depth has to be ready for shaders. */
b8 render_view_ui_panels_prepare(RENDER_VIEW_UI_PANELS* panels, RENDER_VIEW_UI_DEPTH* depth, u64 frame_number, u8 attachment_index);
void render_view_ui_panels_draw(RENDER_VIEW_UI_PANELS* panels, RENDER_VIEW_UI_DEPTH* depth, u64 frame_number, u8 attachment_index);
void render_view_ui_panels_texture_forget(RENDER_VIEW_UI_PANELS* panels, const struct TEXTURE_MAP* map);

// Is a panel in this picture of the world? If so, its depth buffer is needed after the world's pass.
b8 render_view_ui_panels_visible(const RENDER_EYES* eyes);
// UI_HOST.panel_picture_destroy
void render_view_ui_panel_picture_destroy(UI_WORLD_PANEL* panel);
