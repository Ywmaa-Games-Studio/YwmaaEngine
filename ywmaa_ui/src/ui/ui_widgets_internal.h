#pragma once
// Shared by the files that make widgets. Not for programs.

#include "ui_icons.h"
#include "ui_widgets.h"

// Windows and panels that fit themselves to the space below them stay at least this high.
#define UI_FIT_MIN_HEIGHT 120.0f
// Keeps content clear of the scrollbar.
#define UI_SCROLLBAR_PADDING 16.0f

static inline Color ui_color_lerp(Color a, Color b, f32 t) {
    return (Color){{{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}}};
}

static inline Color ui_color_fade(Color color, f32 alpha) {
    color.a *= alpha;
    return color;
}

static inline f32 ui_clamp(f32 value, f32 min, f32 max) {
    return value < min ? min : value > max ? max : value;
}

// The height between top and the bottom of the window, without the safe area; at least UI_FIT_MIN_HEIGHT.
f32 ui_height_below(f32 top);
// A line of text inside a widget: an anonymous box that isn't in the way of the pointer.
UI_BOX* ui_part_text(const char* text, u32 length, Color color, f32 font_size);
// An icon inside a widget, in a box as wide as it is high. letter is shown when the UI has no icon font.
UI_BOX* ui_part_icon(const char* icon, const char* letter, Color color, f32 font_size);
// The look of what floats above everything: menus, dropdowns.
void ui_popup_style(UI_BOX* box);
// The background of something clickable that has none until the pointer is on it.
Color ui_quiet_background(const UI_BOX* box);
// The closed part of a dropdown.
UI_BOX* ui_dropdown_trigger(const char* shown, b8 is_open);
// A small button with only an icon. Hidden from screen readers: give them another way to do the same.
b8 ui_icon_button(const char* label, const char* icon, const char* letter);
