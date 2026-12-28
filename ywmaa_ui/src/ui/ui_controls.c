#include "ui_widgets_internal.h"

#include "math/ymath.h"

#define SPINNER_DOTS 8
#define SPINNER_STEPS_PER_SECOND 10.0f
#define PROGRESS_SWEEP_SECONDS 1.6f
#define PROGRESS_PULSE_SECONDS 0.05f  // between its frames

//START Parts of widgets
UI_BOX* ui_part_text(const char* text, u32 length, Color color, f32 font_size) {
    UI_BOX* box = ui_box_make(0, 0);
    if (!box) return 0;
    box->role = UI_ROLE_TEXT;
    box->style.text_color = color;
    box->style.font_size = font_size;
    ui_box_text_set_n(box, text, length);
    return box;
}

UI_BOX* ui_part_icon(const char* icon, const char* letter, Color color, f32 font_size) {
    const char* text = ui_icon(icon, letter);
    u32 length = 0;
    while (text[length]) length++;
    UI_BOX* box = ui_part_text(text, length, color, font_size);
    if (!box) return 0;
    box->aria = UI_ARIA_HIDDEN;
    box->size[UI_AXIS_X] = UI_FIXED(font_size);
    box->style.text_align = UI_TEXT_ALIGN_CENTER;
    return box;
}

void ui_popup_style(UI_BOX* box) {
    const UI_THEME* theme = ui_theme_get();
    box->style.background = theme->tooltip_bg;
    box->style.border_color = theme->panel_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius;
    box->style.shadow = theme->popup_shadow;
}

static Color hot_background(const UI_BOX* box, Color hot) {
    Color none = hot;
    none.a = 0.0f;
    return ui_color_lerp(ui_color_lerp(none, hot, box->hot_t), ui_theme_get()->button_active, box->active_t);
}

Color ui_quiet_background(const UI_BOX* box) { return hot_background(box, ui_theme_get()->button_hot); }

Color ui_item_background(const UI_BOX* box) {
    const UI_THEME* theme = ui_theme_get();
    return hot_background(box, ui_color_or(theme->item_hot, theme->button_hot));
}

Color ui_selected_background(void) {
    const UI_THEME* theme = ui_theme_get();
    if (theme->selected.a > 0.0f) return theme->selected;
    Color color = ui_color_lerp(theme->panel_background, theme->accent, 0.35f);
    color.a = 1.0f;
    return color;
}

void ui_icon_button_size_set(UI_BOX* box, f32 padding_x, f32 padding_y, f32 font_size) {
    const UI_THEME* theme = ui_theme_get();
    box->style.font_size = ui_size_or(theme->icon_size, font_size);
    if (theme->icon_button_size > 0.0f) {
        box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(theme->icon_button_size);
        box->style.text_align = UI_TEXT_ALIGN_CENTER;
    } else {
        box->layout.padding = (UI_EDGES){padding_x, padding_y, padding_x, padding_y};
    }
}

void ui_close_button_style(UI_BOX* box) {
    const UI_THEME* theme = ui_theme_get();
    ui_icon_button_size_set(box, 8.0f, 2.0f, theme->font_size * 0.9f);
    box->style.background = ui_color_lerp(theme->button, theme->button_hot, box->hot_t);
    box->style.corner_radius = theme->corner_radius * 0.6f;
    box->style.text_color = theme->button_text;
    ui_box_text_set(box, ui_icon(UI_ICON_X, "x"));
    box->aria_label = ui_word("ui.close", "Close");
}

b8 ui_icon_button(const char* label, const char* icon, const char* letter) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE);
    if (!box) return false;
    box->role = UI_ROLE_BUTTON;
    box->aria = UI_ARIA_HIDDEN;
    ui_icon_button_size_set(box, 6.0f, 2.0f, theme->font_size);
    box->style.background = ui_quiet_background(box);
    box->style.corner_radius = theme->corner_radius * 0.6f;
    box->style.text_color = theme->text;
    ui_box_text_set(box, ui_icon(icon, letter));
    return ui_box_signal(box).clicked;
}
//END Parts of widgets

// A clickable row: what a radio button and a switch are made of.
static UI_BOX* choice_begin(const char* key, UI_SIGNAL* out_signal) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* row = ui_box_begin(key, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!row) return 0;
    *out_signal = ui_box_signal(row);
    row->role = UI_ROLE_BUTTON;
    ui_control_height_set(row);
    row->layout.axis = UI_AXIS_X;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = ui_size_or(theme->gap_small, 8.0f);
    row->style.corner_radius = theme->corner_radius * 0.6f;
    return row;
}

static void choice_end(UI_BOX* row, const char* label) {
    const UI_THEME* theme = ui_theme_get();
    u32 length = ui_label_display_length(label);
    if (length) ui_part_text(label, length, theme->text, theme->font_size);
    ui_box_end();
    ui_last_box_set(row);
}

b8 ui_radio(const char* label, i32* value, i32 option) { return ui_radio_key(label, label, value, option); }

b8 ui_radio_key(const char* key, const char* label, i32* value, i32 option) {
    if (!value) return false;
    const UI_THEME* theme = ui_theme_get();
    UI_SIGNAL signal;
    UI_BOX* row = choice_begin(key, &signal);
    if (!row) return false;
    b8 changed = signal.clicked && *value != option;
    if (changed) *value = option;
    f32 on = ui_box_animate(row, *value == option ? 1.0f : 0.0f);
    row->aria = UI_ARIA_RADIO;
    row->aria_state = UI_ARIA_CAN_CHECK | (*value == option ? UI_ARIA_CHECKED : 0);

    f32 size = ui_size_or(theme->icon_size, (f32)(i32)(theme->font_size * 1.05f)), dot = size * 0.5f * on;
    UI_BOX* circle = ui_box_begin("##circle", 0);
    circle->size[UI_AXIS_X] = circle->size[UI_AXIS_Y] = UI_FIXED(size);
    circle->layout.main_align = circle->layout.cross_align = UI_ALIGN_CENTER;
    circle->style.background = ui_color_lerp(theme->checkbox_bg, theme->button_hot, row->hot_t * 0.5f);
    circle->style.border_color = ui_color_lerp(theme->input_border, theme->checkbox_check, on);
    circle->style.border_width = theme->border_width;
    circle->style.corner_radius = size * 0.5f;
    if (dot > 0.5f) {
        UI_BOX* mark = ui_box_make("##dot", 0);
        mark->size[UI_AXIS_X] = mark->size[UI_AXIS_Y] = UI_FIXED(dot);
        mark->style.background = theme->checkbox_check;
        mark->style.corner_radius = dot * 0.5f;
    }
    ui_box_end();
    choice_end(row, label);
    return changed;
}

b8 ui_switch(const char* label, b8* value) { return ui_switch_key(label, label, value); }

b8 ui_switch_key(const char* key, const char* label, b8* value) {
    if (!value) return false;
    const UI_THEME* theme = ui_theme_get();
    UI_SIGNAL signal;
    UI_BOX* row = choice_begin(key, &signal);
    if (!row) return false;
    if (signal.clicked) *value = !*value;
    f32 on = ui_box_animate(row, *value ? 1.0f : 0.0f);
    row->aria = UI_ARIA_SWITCH;
    row->aria_state = UI_ARIA_CAN_CHECK | (*value ? UI_ARIA_CHECKED : 0);

    const f32 height = ui_size_or(theme->icon_size, 20.0f), width = (f32)(i32)(height * 1.7f), inset = (f32)(i32)(height * 0.15f), knob_size = height - inset * 2.0f;
    UI_BOX* track = ui_box_begin("##track", 0);
    track->size[UI_AXIS_X] = UI_FIXED(width);
    track->size[UI_AXIS_Y] = UI_FIXED(height);
    track->style.background = ui_color_lerp(ui_color_lerp(theme->slider_track, theme->button_hot, row->hot_t), theme->accent, on);
    track->style.border_color = theme->input_border;
    track->style.border_width = theme->border_width;
    track->style.corner_radius = height * 0.5f;
    UI_BOX* knob = ui_box_make("##knob", UI_BOX_FLAG_FLOATING);
    knob->size[UI_AXIS_X] = knob->size[UI_AXIS_Y] = UI_FIXED(knob_size);
    knob->layout.float_offset = (Vector2){{{inset - theme->border_width + (width - knob_size - inset * 2.0f) * on, inset - theme->border_width}}};
    // The thumb of a light theme is the accent color, which can't be seen on the track of a switch that is on.
    knob->style.background = ui_color_lerp(theme->slider_thumb, (Color){{{0.96f, 0.97f, 1.0f, 1.0f}}}, on);
    knob->style.corner_radius = knob_size * 0.5f;
    ui_box_end();
    choice_end(row, label);
    return signal.clicked;
}

static void progress_part(const char* label, f32 weight, Color color, f32 radius) {
    if (weight < 0.001f) return;  // a weight of 0 means 1
    UI_BOX* part = ui_box_make(label, 0);
    part->size[UI_AXIS_X] = UI_GROW(weight);
    part->size[UI_AXIS_Y] = UI_GROW(1);
    part->style.background = color;
    part->style.corner_radius = radius;
}

UI_BOX* ui_progress(const char* label, f32 fraction) {
    const UI_THEME* theme = ui_theme_get();
    const f32 height = 8.0f;
    UI_BOX* track = ui_box_begin(label, UI_BOX_FLAG_CLIP);
    if (!track) return 0;
    track->aria = UI_ARIA_PROGRESS;
    track->layout.axis = UI_AXIS_X;
    track->size[UI_AXIS_X] = UI_GROW(1);
    track->size[UI_AXIS_X].min = 40.0f;
    track->size[UI_AXIS_Y] = UI_FIXED(height);
    track->style.background = theme->slider_track;
    track->style.corner_radius = height * 0.5f;
    Color none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    if (fraction >= 0.0f) {
        fraction = ui_clamp(fraction, 0.0f, 1.0f);
        track->aria_index = (u32)(fraction * 100.0f + 0.5f);
        track->aria_count = 100;
        progress_part("##done", fraction, theme->slider_fill, height * 0.5f);
        progress_part("##left", 1.0f - fraction, none, 0.0f);
    } else if (ui_motion_is_reduced()) {
        // All of it gets brighter and darker, slowly.
        const f32 t = ui_time_fraction(PROGRESS_SWEEP_SECONDS * 2.0f);
        progress_part("##piece", 1.0f, ui_color_fade(theme->slider_fill, 0.35f + 0.5f * (t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f)), height * 0.5f);
        ui_redraw_after(PROGRESS_PULSE_SECONDS);
    } else {
        // A piece that goes back and forth.
        f32 t = ui_time_fraction(PROGRESS_SWEEP_SECONDS);
        t = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;
        t = t * t * (3.0f - 2.0f * t);
        progress_part("##before", 0.7f * t, none, 0.0f);
        progress_part("##piece", 0.3f, theme->slider_fill, height * 0.5f);
        progress_part("##after", 0.7f * (1.0f - t), none, 0.0f);
        ui_redraw_after(0.0f);
    }
    ui_box_end();
    ui_last_box_set(track);
    return track;
}

UI_BOX* ui_spinner(const char* label, f32 size) {
    const UI_THEME* theme = ui_theme_get();
    if (size <= 0.0f) size = theme->font_size * 1.4f;
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->aria = UI_ARIA_PROGRESS;
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(size);
    f32 dot = size * 0.2f, radius = (size - dot) * 0.5f;
    f32 turn = ui_time_fraction(SPINNER_DOTS / SPINNER_STEPS_PER_SECOND) * SPINNER_DOTS;
    u32 head = (u32)turn;
    for (u32 i = 0; i < SPINNER_DOTS; ++i) {
        f32 angle = (f32)i * (2.0f * Y_PI / SPINNER_DOTS);
        u32 age = (head + SPINNER_DOTS - i) % SPINNER_DOTS;
        UI_BOX* part = ui_box_make(0, UI_BOX_FLAG_FLOATING);
        part->size[UI_AXIS_X] = part->size[UI_AXIS_Y] = UI_FIXED(dot);
        part->layout.float_offset = (Vector2){{{radius + ysin(angle) * radius, radius - ycos(angle) * radius}}};
        part->style.background = ui_color_fade(theme->accent, 1.0f - 0.85f * (f32)age / (SPINNER_DOTS - 1));
        part->style.corner_radius = dot * 0.5f;
    }
    ui_redraw_after((1.0f - (turn - (f32)head)) / SPINNER_STEPS_PER_SECOND);
    ui_box_end();
    ui_last_box_set(box);
    return box;
}

static void separator_line(b8 upright, b8 whole_grid_row) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* line = ui_box_make(0, 0);
    line->aria = UI_ARIA_SEPARATOR;
    if (whole_grid_row) line->layout.column_span = UI_COLUMN_SPAN_ALL;
    line->size[UI_AXIS_X] = upright ? UI_FIXED(1.0f) : UI_GROW(1);
    line->size[UI_AXIS_Y] = upright ? UI_GROW(1) : UI_FIXED(1.0f);
    line->style.background = ui_color_fade(theme->text_muted, 0.4f);
}

void ui_separator(const char* text) {
    const UI_THEME* theme = ui_theme_get();
    const UI_BOX* parent = ui_box_parent();
    b8 in_grid = parent && parent->column_count;
    if (parent && parent->layout.axis == UI_AXIS_X && !in_grid) {
        separator_line(true, false);
        return;
    }
    u32 length = text ? ui_label_display_length(text) : 0;
    if (!length) {
        separator_line(false, in_grid);
        return;
    }
    UI_BOX* row = ui_box_begin(0, 0);
    if (!row) return;
    row->layout.axis = UI_AXIS_X;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = theme->gap;
    if (in_grid) row->layout.column_span = UI_COLUMN_SPAN_ALL;
    row->size[UI_AXIS_X] = UI_GROW(1);
    ui_part_text(text, length, theme->text_muted, ui_text_small(theme, 0.88f));
    separator_line(false, false);
    ui_box_end();
}

b8 ui_collapsible_begin(const char* label, b8* open) { return ui_collapsible_begin_key(label, label, open); }

b8 ui_collapsible_begin_key(const char* key, const char* label, b8* open) {
    if (!open) return false;
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* section = ui_box_begin(key, 0);
    if (!section) return false;
    const b8 is_rtl = ui_box_is_rtl(section);
    section->layout.axis = UI_AXIS_Y;
    section->layout.gap = theme->gap;
    section->size[UI_AXIS_X] = UI_GROW(1);

    UI_BOX* header = ui_box_begin("##header", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL signal = ui_box_signal(header);
    if (signal.clicked) *open = !*open;
    header->role = UI_ROLE_BUTTON;
    ui_control_height_set(header);
    header->aria_state = UI_ARIA_CAN_EXPAND | (*open ? UI_ARIA_EXPANDED : 0);
    header->layout.axis = UI_AXIS_X;
    header->layout.cross_align = UI_ALIGN_CENTER;
    header->layout.gap = ui_size_or(theme->gap_small, 6.0f);
    header->layout.padding = ui_control_padding(theme, 8.0f, 4.0f);
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->style.background = ui_color_lerp(ui_color_lerp(ui_color_or(theme->section, theme->button), theme->button_hot, header->hot_t), theme->button_active, header->active_t);
    header->style.corner_radius = theme->corner_radius;
    if (*open) ui_part_icon(UI_ICON_CHEVRON_DOWN, "v", theme->text_muted, theme->font_size);
    else ui_part_icon(is_rtl ? UI_ICON_CHEVRON_LEFT : UI_ICON_CHEVRON_RIGHT, is_rtl ? "<" : ">", theme->text_muted, theme->font_size);
    UI_BOX* title = ui_part_text(label, ui_label_display_length(label), theme->button_text, theme->font_size);
    title->size[UI_AXIS_X] = UI_GROW(1);
    ui_box_end();

    if (!*open) {
        ui_box_end();
        ui_last_box_set(header);
        return false;
    }
    UI_BOX* content = ui_box_begin("##content", 0);
    content->layout.axis = UI_AXIS_Y;
    content->layout.gap = theme->gap;
    const f32 indent = ui_size_or(theme->indent, theme->padding);
    content->layout.padding = (UI_EDGES){is_rtl ? 0.0f : indent, 0.0f, is_rtl ? indent : 0.0f, theme->gap * 0.5f};
    content->size[UI_AXIS_X] = UI_GROW(1);
    return true;
}

void ui_collapsible_end(void) {
    ui_box_end();  // content
    ui_box_end();  // section
}
