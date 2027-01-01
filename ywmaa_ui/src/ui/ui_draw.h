#pragma once
// RENDERED backend, CPU side: box tree -> batched quads (UISystem.md, section 5).
// One vertex array per frame, in draw order. A batch ends only when the texture or the scissor
// rectangle changes; solid boxes don't sample, so they never break a batch.
// The render view uploads the vertices and issues one draw per batch.

#include "ui_core.h"
#include "ui_font.h"

struct LINEAR_ALLOCATOR;

// The texcoord of a line with soft edges, which is a turned box. Boxes have 0, and neither reads a texture.
#define UI_LINE_TEXCOORD -1.0f

typedef struct UI_DRAW_BATCH {
    u32 first_quad;
    u32 quad_count;
    UI_TEXTURE texture;  // 0: no textured quads in this batch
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
    UI_MEMORY* memory;
    // For programs with little memory. If set, ui_draw_build calls it whenever the list is full, and at the end with
    // the rest, so a list for 32 quads can draw any UI. Draw list->batches, in order. Nothing is dropped then, and the
    // list is empty after ui_draw_build. Set it after creating the list.
    void (*flush)(void* user_data, const struct UI_DRAW_LIST* list);
    void* flush_user_data;
    //START Set by ui_draw_build
    struct UI_FONTS* fonts;
    u32 box_first_quad;  // of the box that is being drawn
    f32 box_opacity;
    //END Set by ui_draw_build
} UI_DRAW_LIST;

typedef struct UI_DRAW_CONFIG {
    struct UI_FONTS* fonts;  // 0: no text
    struct LINEAR_ALLOCATOR* text_arena;  // scratch for text layout; left as it was found
    f32 viewport_width, viewport_height;  // framebuffer pixels
    // Framebuffer pixels per UI unit (device pixel ratio). Layout is in UI units; vertices,
    // scissors and fonts are in pixels, so text is rasterized at its real size. 0 means 1.
    f32 scale;
    const UI_THEME* theme;  // of boxes made without a ui_theme_push, for focus rings and scrollbars. 0: the dark one
    // Framebuffer pixels: only what is in here, for drawing a part. It decides what is left out, not how the rest looks.
    // w or h 0: everything
    UI_RECT clip;
} UI_DRAW_CONFIG;

// False if there is no memory.
YAPI b8 ui_draw_list_create(u32 max_quads, UI_DRAW_LIST* out_list);
YAPI b8 ui_draw_list_create_in(UI_MEMORY* memory, u32 max_quads, UI_DRAW_LIST* out_list);
YAPI void ui_draw_list_destroy(UI_DRAW_LIST* list);
// Rebuilds the list from the context's draw order (set by ui_end_frame).
YAPI void ui_draw_build(UI_CONTEXT* context, const UI_DRAW_CONFIG* config, UI_DRAW_LIST* list);
