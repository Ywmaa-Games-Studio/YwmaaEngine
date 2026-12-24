#pragma once
// Draws what UI plugins hand over (UI_DRAW_DATA) with one renderpass: the screen's, or the one that draws the
// pictures of panels in the world.

#include "defines.h"
#include "renderer/renderer_types.inl"
#include "ui/ui_plugin.h"

struct TEXTURE_MAP;
struct UI_PIPELINE;

typedef struct UI_DRAWER_CONFIG {
    RENDERPASS* pass;
    const char* shader_name_suffix;  // shaders belong to one renderpass, so every drawer has its own. "" for none
    // What can be drawn in a frame; more is dropped.
    u32 max_quads;                           // of UI_VERTEX_FORMAT_BOX
    u32 max_mesh_vertices, max_mesh_indices;  // of UI_VERTEX_FORMAT_MESH
} UI_DRAWER_CONFIG;

typedef struct UI_DRAWER {
    UI_DRAWER_CONFIG config;
    struct UI_PIPELINE* pipelines[2];  // by E_UI_VERTEX_FORMAT
    u64 frame;
    u32 region;                        // of the buffers, for this frame
    u32 used_vertices[2], used_indices[2];
} UI_DRAWER;

void ui_drawer_create(const UI_DRAWER_CONFIG* config, UI_DRAWER* out_drawer);
void ui_drawer_destroy(UI_DRAWER* drawer);
// Makes what is needed to draw this format, if it wasn't yet. Not during a renderpass.
b8 ui_drawer_prepare(UI_DRAWER* drawer, E_UI_VERTEX_FORMAT format);
// Before drawing something in a frame. The same number again, such as for the second eye, means the same frame.
void ui_drawer_frame_begin(UI_DRAWER* drawer, u64 frame);
// Draws the same as before into the same place, such as for the second eye.
void ui_drawer_rewind(UI_DRAWER* drawer);
b8 ui_drawer_has_room(const UI_DRAWER* drawer, const UI_DRAW_DATA* data);
// After each renderpass_begin.
void ui_drawer_pass_begin(UI_DRAWER* drawer);
// Call renderer_scissor_reset afterwards.
b8 ui_drawer_draw(UI_DRAWER* drawer, const UI_DRAW_DATA* data, const Matrice4* projection, const Matrice4* view, const Matrice4* model, u64 frame_number);
b8 ui_drawer_pass_ended(UI_DRAWER* drawer);
// Before a texture it drew with is destroyed. Waits for the GPU if it was drawn.
void ui_drawer_texture_forget(UI_DRAWER* drawer, const struct TEXTURE_MAP* map);
