#pragma once
// Color picker widget and floating color picker window (works on both RENDERED and HTML backends).
// Includes RGB/HSV conversion, hex formatting/parsing, SV square, hue bar, optional alpha bar,
// preview swatch, hex text input, RGB/HSV sliders, and preset swatches.
// No renderer, platform or Emscripten includes.

#include "ui_core.h"
#include "ui_paint.h"

typedef struct UI_COLOR_PICKER_STATE {
    f32 h;  // [0, 360)
    f32 s;  // [0, 1]
    f32 v;  // [0, 1]
    f32 a;  // [0, 1]
    Color last_synced;
    char hex_buf[16];
    i32 mode_tab;  // 0 = RGB, 1 = HSV
    b8 dragging_sv;
    b8 dragging_hue;
    b8 dragging_alpha;
    b8 initialized;
} UI_COLOR_PICKER_STATE;

//START Color conversion helpers
YAPI void ui_color_rgb_to_hsv(Color rgba, f32* out_h, f32* out_s, f32* out_v);
YAPI Color ui_color_hsv_to_rgb(f32 h, f32 s, f32 v, f32 a);
YAPI void ui_color_to_hex(Color rgba, char* out_buf, u32 capacity, b8 include_alpha);
YAPI b8 ui_color_from_hex(const char* hex, Color* out_rgba);
//END Color conversion helpers

//START Color picker widget and window
YAPI void ui_color_picker_init(UI_COLOR_PICKER_STATE* state, Color initial);
YAPI b8 ui_color_picker(const char* label, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha);
// A window with one. A press somewhere else closes it, as does its X. The button that opens it opens it again with its click.
YAPI b8 ui_color_picker_window(const char* title, Vector2* position, b8* open, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha);
YAPI b8 ui_color_picker_window_key(const char* key, const char* title, Vector2* position, b8* open, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha);
//END Color picker widget and window
