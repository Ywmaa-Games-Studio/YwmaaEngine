#pragma once
// RENDERED backend, CPU side: box tree -> batched quads (UISystem.md, section 5).
// One vertex array per frame, in draw order. A batch ends only when the texture or the scissor
// rectangle changes; solid boxes don't sample, so they never break a batch.
// The render view uploads the vertices and issues one draw per batch.

#include "ui_core.h"
#include "resources/resource_types.h"

struct LINEAR_ALLOCATOR;

typedef enum E_UI_VERTEX_MODE {
    UI_VERTEX_MODE_BOX = 0,    // rounded rectangle from a distance function, with border
    UI_VERTEX_MODE_GLYPH = 1,  // color * texture alpha
    UI_VERTEX_MODE_IMAGE = 2   // color * texture
} E_UI_VERTEX_MODE;

// Matches the attributes of shader.builtin.uibox.
typedef struct UI_VERTEX {
    Vector2 position;     // framebuffer pixels, top-left origin
    Vector2 texcoord;
    Vector4 color;        // fill
    Vector4 rect;         // xy: position relative to the box centre; zw: half size
    Vector4 params;       // x: corner radius, y: border width, z: E_UI_VERTEX_MODE
    Vector4 border_color;
} UI_VERTEX;

typedef struct UI_DRAW_BATCH {
    u32 first_quad;
    u32 quad_count;
    TEXTURE_MAP* texture;  // 0: no textured quads in this batch
    UI_RECT scissor;       // whole pixels, inside the viewport
} UI_DRAW_BATCH;

typedef struct UI_DRAW_LIST {
    UI_VERTEX* vertices;  // 4 per quad
    u32 quad_count;
    u32 quad_capacity;
    UI_DRAW_BATCH* batches;
    u32 batch_count;
    u32 batch_capacity;
    b8 overflowed;  // more quads than capacity this frame; the rest were dropped
} UI_DRAW_LIST;

// The font to draw a box's text with, for its style.font_size.
typedef FONT_DATA* (*PFN_ui_font_for_size)(void* user_data, f32 font_size);

typedef struct UI_DRAW_CONFIG {
    PFN_ui_font_for_size font_for_size;
    void* font_user_data;
    struct LINEAR_ALLOCATOR* text_arena;  // scratch for text layout; left as it was found
    f32 viewport_width, viewport_height;  // framebuffer pixels
    // Framebuffer pixels per UI unit (device pixel ratio). Layout is in UI units; vertices,
    // scissors and fonts are in pixels, so text is rasterized at its real size. 0 means 1.
    f32 scale;
    Color focus_ring_color;  // alpha 0 uses a default blue
} UI_DRAW_CONFIG;

YAPI b8 ui_draw_list_create(u32 max_quads, UI_DRAW_LIST* out_list);
YAPI void ui_draw_list_destroy(UI_DRAW_LIST* list);
// Rebuilds the list from the context's draw order (set by ui_end_frame).
YAPI void ui_draw_build(UI_CONTEXT* context, const UI_DRAW_CONFIG* config, UI_DRAW_LIST* list);

// The index pattern for quad i of a UI_DRAW_LIST: 6 indices, relative to the batch's first vertex.
YAPI void ui_draw_quad_indices(u32 quad, u32* out_indices);
