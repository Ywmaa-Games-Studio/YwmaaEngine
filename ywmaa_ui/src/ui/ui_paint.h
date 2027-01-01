#pragma once
// Backend-independent 2D paint command list for UI_ROLE_CUSTOM widgets (UISystem.md, section 8).
// Rendered as batched quads on RENDERED and replayed on a <canvas> 2D context on HTML (only when
// the list's hash changes). No renderer, platform or Emscripten includes.

#include "defines.h"
#include "math/math_types.h"

typedef enum E_UI_PAINT_OP {
    UI_PAINT_RECT = 1,
    UI_PAINT_RECT_OUTLINE = 2,
    UI_PAINT_CIRCLE = 3,
    UI_PAINT_LINE = 4,
    UI_PAINT_BEZIER = 5,
    UI_PAINT_GRADIENT_RECT = 6,
    UI_PAINT_TEXT = 7,
    UI_PAINT_DOTS = 8  // squares in rows and columns, as one command
} E_UI_PAINT_OP;

// Flat, pointer-free, 128-byte command record (32 little-endian u32 words) for trivial
// serialization to web/ui_dom.js.
typedef struct UI_PAINT_CMD {
    u32 op;            // E_UI_PAINT_OP
    u32 text_offset;   // byte offset in UI_PAINT_LIST.text (for UI_PAINT_TEXT)
    u32 text_length;
    u32 reserved;
    f32 p[8];          // geometry params
    f32 thickness;     // stroke width, radius (RECT), or font size (TEXT)
    f32 param;         // corner radius (RECT_OUTLINE)
    f32 pad0;
    f32 pad1;
    Color color;       // primary fill / stroke / top-left gradient color
    Color color2;      // top-right gradient color
    Color color3;      // bottom-right gradient color
    Color color4;      // bottom-left gradient color
} UI_PAINT_CMD;

typedef struct UI_PAINT_LIST {
    UI_PAINT_CMD* cmds;
    u32 count;
    u32 capacity;
    char* text;
    u32 text_length;
    u32 text_capacity;
    u64 hash;
} UI_PAINT_LIST;

YAPI UI_PAINT_LIST* ui_paint_list_begin(u32 max_cmds);
YAPI void ui_paint_rect(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, f32 radius, Color color);
YAPI void ui_paint_rect_outline(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, f32 radius, f32 thickness, Color color);
YAPI void ui_paint_circle(UI_PAINT_LIST* list, f32 cx, f32 cy, f32 r, Color color);
YAPI void ui_paint_line(UI_PAINT_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 thickness, Color color);
YAPI void ui_paint_bezier(UI_PAINT_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, f32 thickness, Color color);
// Squares of this size, centred on (x + n * step, y + n * step), up to the far edges of the area. The area starts at 0, 0.
YAPI void ui_paint_dots(UI_PAINT_LIST* list, f32 x, f32 y, f32 step, f32 size, f32 area_w, f32 area_h, Color color);
YAPI void ui_paint_gradient_rect(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, Color tl, Color tr, Color br, Color bl);
YAPI void ui_paint_text(UI_PAINT_LIST* list, f32 x, f32 y, f32 font_size, Color color, const char* text);
