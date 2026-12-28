#pragma once
// Shared by the files that make widgets. Not for programs.

#include "ui_icons.h"
#include "ui_widgets.h"

// Windows and panels that fit themselves to the space below them stay at least this high.
#define UI_FIT_MIN_HEIGHT 120.0f
// Keeps content clear of the scrollbar.
#define UI_SCROLLBAR_PADDING 16.0f

// Makes room for the vertical scrollbar on the side where it is.
static inline void ui_scrollbar_padding_set(UI_BOX* box, f32 width) {
    f32* side = ui_box_is_rtl(box) ? &box->layout.padding.left : &box->layout.padding.right;
    if (*side < width) *side = width;
}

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

// For everything that can be pressed: high enough for a finger, if the theme says so.
static inline void ui_control_height_set(UI_BOX* box) {
    box->size[UI_AXIS_Y].min = ui_theme_get()->control_height;
}

// The same for rows whose height has to be known.
static inline f32 ui_control_row_height(f32 height) {
    const f32 least = ui_theme_get()->control_height;
    return height > least ? height : least;
}

//START Sizes of the theme, or what a widget had before there were any
static inline f32 ui_size_or(f32 size, f32 own) { return size > 0.0f ? size : own; }

static inline b8 ui_theme_has_density(const UI_THEME* theme) { return theme->icon_button_size > 0.0f; }

// times: of the font size, without a density.
static inline f32 ui_text_small(const UI_THEME* theme, f32 times) { return ui_size_or(theme->font_size_small, theme->font_size * times); }
static inline f32 ui_text_normal(const UI_THEME* theme, f32 times) { return ui_theme_has_density(theme) ? theme->font_size : theme->font_size * times; }
static inline f32 ui_text_heading(const UI_THEME* theme) { return ui_size_or(theme->font_size_heading, theme->font_size * 1.15f); }

static inline UI_EDGES ui_control_padding(const UI_THEME* theme, f32 x, f32 y) {
    const Vector2 given = theme->control_padding;
    if (given.x > 0.0f || given.y > 0.0f) return (UI_EDGES){given.x, given.y, given.x, given.y};
    return (UI_EDGES){x, y, x, y};
}

// For rows with an icon, which is higher than the text: control_height gives the room above and below it.
static inline UI_EDGES ui_icon_row_padding(const UI_THEME* theme, f32 x, f32 y) {
    UI_EDGES edges = ui_control_padding(theme, x, y);
    if (theme->icon_size > 0.0f) edges.top = edges.bottom = 0.0f;
    return edges;
}

static inline f32 ui_handle_size(const UI_THEME* theme, f32 least) { return theme->handle_size > least ? theme->handle_size : least; }

// The square of a checkbox and the thumb of a slider.
static inline u8 ui_mark_size(const UI_THEME* theme) { return (u8)ui_clamp(theme->icon_size, 0.0f, 255.0f); }

// A button with only an icon: a square of icon_button_size, or as large as the icon in font_size and the padding.
void ui_icon_button_size_set(UI_BOX* box, f32 padding_x, f32 padding_y, f32 font_size);
// The Close button of windows and dialogs, without what it does.
void ui_close_button_style(UI_BOX* box);
// The sizes that a density sets, from another theme.
void ui_theme_sizes_copy(UI_THEME* to, const UI_THEME* from);
//END Sizes of the theme

// The height between top and the bottom of the window, without the safe area; at least UI_FIT_MIN_HEIGHT.
f32 ui_height_below(f32 top);
// A line of text inside a widget: an anonymous box that isn't in the way of the pointer.
UI_BOX* ui_part_text(const char* text, u32 length, Color color, f32 font_size);
// An icon inside a widget, in a box as wide as it is high. letter is shown when the UI has no icon font.
UI_BOX* ui_part_icon(const char* icon, const char* letter, Color color, f32 font_size);
// The look of what floats above everything: menus, dropdowns.
void ui_popup_style(UI_BOX* box);

// The box beside the pointer in a drag that the system shows. data is a UI_DRAG_LABEL.
typedef struct UI_DRAG_LABEL {
    const char* text;
    const UI_THEME* theme;  // 0: the program's
} UI_DRAG_LABEL;
void ui_drag_label_build(void* data);
// The background of something clickable that has none until the pointer is on it.
Color ui_quiet_background(const UI_BOX* box);
/** @brief The same for what is in a menu. */
Color ui_item_background(const UI_BOX* box);
// The closed part of a dropdown.
/** @brief A color of a theme that can be without one. */
static inline Color ui_color_or(Color color, Color otherwise) { return color.a > 0.0f ? color : otherwise; }
UI_BOX* ui_dropdown_trigger(const char* shown, b8 is_open);
// A small button with only an icon. Hidden from screen readers: give them another way to do the same.
b8 ui_icon_button(const char* label, const char* icon, const char* letter);
// For a window of the system that has no title bar of its own (UI_SYSTEM_WINDOW_INFO.needs_title_bar), first in it.
// True when it is to be closed.
b8 ui_system_title_bar(const UI_WINDOWS* windows, const char* title, b8 is_rtl);
// Its edges, which resize it, last in it.
void ui_system_edges(const UI_WINDOWS* windows, Vector2 size);
