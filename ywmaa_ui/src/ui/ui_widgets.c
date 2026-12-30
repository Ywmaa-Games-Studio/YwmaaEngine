#include "core/logger.h"
#include "ui_widgets_internal.h"
#include "ui_text_edit.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#include <stddef.h>

UI_THEME ui_theme_default_dark(void) {
    return (UI_THEME){
        .panel_background = {{{0.11f, 0.12f, 0.14f, 0.94f}}},
        .panel_border = {{{1.0f, 1.0f, 1.0f, 0.10f}}},
        .text = {{{0.92f, 0.93f, 0.95f, 1.0f}}},
        .text_muted = {{{0.69f, 0.73f, 0.79f, 1.0f}}},
        .accent = {{{0.30f, 0.56f, 0.96f, 1.0f}}},
        .accent_hot = {{{0.40f, 0.64f, 1.0f, 1.0f}}},
        .accent_active = {{{0.22f, 0.45f, 0.84f, 1.0f}}},
        .button = {{{0.22f, 0.25f, 0.31f, 1.0f}}},
        .button_hot = {{{0.29f, 0.34f, 0.44f, 1.0f}}},
        .button_active = {{{0.17f, 0.19f, 0.25f, 1.0f}}},
        .button_text = {{{0.96f, 0.97f, 1.0f, 1.0f}}},
        .button_border = {{{1.0f, 1.0f, 1.0f, 0.14f}}},
        .input = {{{0.06f, 0.07f, 0.08f, 1.0f}}},
        .input_border = {{{1.0f, 1.0f, 1.0f, 0.18f}}},
        .input_border_focus = {{{0.40f, 0.62f, 1.0f, 1.0f}}},
        .checkbox_bg = {{{0.07f, 0.08f, 0.10f, 1.0f}}},
        .checkbox_check = {{{0.36f, 0.62f, 1.0f, 1.0f}}},
        .slider_track = {{{0.06f, 0.07f, 0.09f, 1.0f}}},
        .slider_fill = {{{0.30f, 0.56f, 0.96f, 1.0f}}},
        .slider_thumb = {{{0.94f, 0.96f, 1.0f, 1.0f}}},
        .scrollbar_track = {{{1.0f, 1.0f, 1.0f, 0.05f}}},
        .scrollbar_thumb = {{{1.0f, 1.0f, 1.0f, 0.24f}}},
        .tab_active = {{{0.18f, 0.22f, 0.29f, 1.0f}}},
        .tooltip_bg = {{{0.05f, 0.06f, 0.08f, 0.96f}}},
        .window_title_bg = {{{0.15f, 0.17f, 0.22f, 1.0f}}},
        .focus_ring = {{{0.43f, 0.66f, 1.0f, 1.0f}}},
        .font_size = 18.0f,
        .padding = 12.0f,
        .gap = 8.0f,
        .corner_radius = 6.0f,
        .border_width = 1.0f,
        .popup_shadow = {.color = {{{0.0f, 0.0f, 0.0f, 0.45f}}}, .offset = {{{0.0f, 4.0f}}}, .blur = 14.0f},
        .window_shadow = {.color = {{{0.0f, 0.0f, 0.0f, 0.50f}}}, .offset = {{{0.0f, 8.0f}}}, .blur = 28.0f},
        .transition_rate = 15.0f,
        .graph_background = {{{0.11f, 0.11f, 0.12f, 1.0f}}},
        .graph_grid_minor = {{{1.0f, 1.0f, 1.0f, 0.12f}}},
        .graph_grid_major = {{{1.0f, 1.0f, 1.0f, 0.20f}}},
        .graph_node_bg = {{{0.14f, 0.14f, 0.16f, 0.94f}}},
        .graph_node_border = {{{0.08f, 0.08f, 0.09f, 0.95f}}},
        .graph_node_selected = {{{0.94f, 0.56f, 0.19f, 1.0f}}},
        .graph_selection_fill = {{{0.30f, 0.56f, 0.96f, 0.18f}}},
        .graph_style = UI_GRAPH_STYLE_BLENDER,
        .graph_wire_curvature = 0.50f,
    };
}

UI_THEME ui_theme_default_light(void) {
    return (UI_THEME){
        .panel_background = {{{0.95f, 0.96f, 0.98f, 0.96f}}},
        .panel_border = {{{0.10f, 0.12f, 0.16f, 0.14f}}},
        .text = {{{0.11f, 0.13f, 0.16f, 1.0f}}},
        .text_muted = {{{0.34f, 0.38f, 0.44f, 1.0f}}},
        .accent = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .accent_hot = {{{0.24f, 0.53f, 0.96f, 1.0f}}},
        .accent_active = {{{0.13f, 0.36f, 0.76f, 1.0f}}},
        .button = {{{0.87f, 0.89f, 0.93f, 1.0f}}},
        .button_hot = {{{0.81f, 0.84f, 0.90f, 1.0f}}},
        .button_active = {{{0.74f, 0.78f, 0.85f, 1.0f}}},
        .button_text = {{{0.10f, 0.12f, 0.16f, 1.0f}}},
        .button_border = {{{0.10f, 0.12f, 0.16f, 0.18f}}},
        .input = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
        .input_border = {{{0.10f, 0.12f, 0.16f, 0.24f}}},
        .input_border_focus = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .checkbox_bg = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
        .checkbox_check = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .slider_track = {{{0.82f, 0.85f, 0.89f, 1.0f}}},
        .slider_fill = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .slider_thumb = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .scrollbar_track = {{{0.0f, 0.0f, 0.0f, 0.05f}}},
        .scrollbar_thumb = {{{0.0f, 0.0f, 0.0f, 0.24f}}},
        .tab_active = {{{0.82f, 0.86f, 0.93f, 1.0f}}},
        .tooltip_bg = {{{0.99f, 0.99f, 1.0f, 0.98f}}},
        .window_title_bg = {{{0.88f, 0.90f, 0.94f, 1.0f}}},
        .focus_ring = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .font_size = 18.0f,
        .padding = 12.0f,
        .gap = 8.0f,
        .corner_radius = 6.0f,
        .border_width = 1.0f,
        .popup_shadow = {.color = {{{0.08f, 0.10f, 0.16f, 0.24f}}}, .offset = {{{0.0f, 4.0f}}}, .blur = 14.0f},
        .window_shadow = {.color = {{{0.08f, 0.10f, 0.16f, 0.28f}}}, .offset = {{{0.0f, 8.0f}}}, .blur = 28.0f},
        .transition_rate = 15.0f,
        .graph_background = {{{0.90f, 0.91f, 0.93f, 1.0f}}},
        .graph_grid_minor = {{{0.0f, 0.0f, 0.0f, 0.06f}}},
        .graph_grid_major = {{{0.0f, 0.0f, 0.0f, 0.14f}}},
        .graph_node_bg = {{{0.98f, 0.98f, 0.99f, 0.97f}}},
        .graph_node_border = {{{0.10f, 0.12f, 0.16f, 0.24f}}},
        .graph_node_selected = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .graph_selection_fill = {{{0.18f, 0.46f, 0.90f, 0.16f}}},
        .graph_style = UI_GRAPH_STYLE_BLENDER,
        .graph_wire_curvature = 0.50f,
    };
}

//START Density
void ui_theme_density_set(UI_THEME* theme, E_UI_DENSITY density) {
    static const struct { f32 font, padding, gap, control, small, heading, icon, icon_button, indent, gap_small, handle, control_x, control_y; } sizes[UI_DENSITY_COUNT] = {
        [UI_DENSITY_NONE] = {.font = 18.0f, .padding = 12.0f, .gap = 8.0f},
        [UI_DENSITY_COMPACT] = {.font = 13.0f, .padding = 8.0f, .gap = 6.0f, .control = 24.0f, .small = 11.0f, .heading = 16.0f, .icon = 16.0f, .icon_button = 24.0f,
                                .indent = 16.0f, .gap_small = 4.0f, .handle = 6.0f, .control_x = 8.0f, .control_y = 1.0f},
        [UI_DENSITY_TOUCH] = {.font = 16.0f, .padding = 16.0f, .gap = 12.0f, .control = 44.0f, .small = 14.0f, .heading = 20.0f, .icon = 24.0f, .icon_button = 44.0f,
                              .indent = 24.0f, .gap_small = 8.0f, .handle = 24.0f, .control_x = 16.0f, .control_y = 8.0f},
    };
    if (!theme || (u32)density >= UI_DENSITY_COUNT) return;
    theme->font_size = sizes[density].font;
    theme->padding = sizes[density].padding;
    theme->gap = sizes[density].gap;
    theme->control_height = sizes[density].control;
    theme->font_size_small = sizes[density].small;
    theme->font_size_heading = sizes[density].heading;
    theme->icon_size = sizes[density].icon;
    theme->icon_button_size = sizes[density].icon_button;
    theme->indent = sizes[density].indent;
    theme->gap_small = sizes[density].gap_small;
    theme->handle_size = sizes[density].handle;
    theme->control_padding = (Vector2){{{sizes[density].control_x, sizes[density].control_y}}};
}

void ui_theme_sizes_copy(UI_THEME* to, const UI_THEME* from) {
    // They are beside each other in UI_THEME.
    ycopy_memory(&to->font_size, &from->font_size, offsetof(UI_THEME, corner_radius) - offsetof(UI_THEME, font_size));
}
//END Density

//START Theme
static UI_THEME g_theme;  // the program's
static b8 g_theme_initialized = false;
static u32 g_theme_version = 1;

typedef struct UI_THEME_ENTRY {
    UI_THEME theme;
    struct UI_THEME_ENTRY* next;
} UI_THEME_ENTRY;

static const UI_THEME* program_theme_get(void) {
    if (!g_theme_initialized) {
        g_theme = ui_theme_default_dark();
        g_theme_initialized = true;
    }
    return &g_theme;
}

const UI_THEME* ui_theme_get(void) {
    const UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->theme_depth) return program_theme_get();
    return context->theme_stack[(context->theme_depth < UI_MAX_THEMES ? context->theme_depth : UI_MAX_THEMES) - 1];
}

void ui_theme_set(const UI_THEME* theme) {
    if (!theme) return;
    g_theme = *theme;
    g_theme_initialized = true;
    g_theme_version++;
    if (ui_context_get_current()) ui_transition_rate_set(g_theme.transition_rate);
}

static b8 themes_equal(const UI_THEME* a, const UI_THEME* b) {
    const u32* x = (const u32*)a;
    const u32* y = (const u32*)b;
    for (u32 i = 0; i < sizeof(UI_THEME) / sizeof(u32); ++i) {
        if (x[i] != y[i]) return false;
    }
    return true;
}

void ui_theme_push(const UI_THEME* theme) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->in_frame) {
        PRINT_ERROR("UI: ui_theme_push outside of a frame.");
        return;
    }
    const UI_THEME* pushed = ui_theme_get();  // if there is no room for a new one
    if (context->theme_depth >= UI_MAX_THEMES) {
        PRINT_ERROR("UI: more than %u themes pushed inside each other.", UI_MAX_THEMES);
    } else if (theme) {
        // Pushed for every row of a list, it is still copied only once.
        UI_THEME_ENTRY* entry = context->themes;
        while (entry && !themes_equal(&entry->theme, theme)) entry = entry->next;
        if (!entry && (entry = ui_frame_allocate(sizeof(UI_THEME_ENTRY)))) {
            entry->theme = *theme;
            entry->next = context->themes;
            context->themes = entry;
        }
        if (entry) pushed = &entry->theme;
    }
    if (context->theme_depth < UI_MAX_THEMES) context->theme_stack[context->theme_depth] = pushed;
    context->theme_depth++;
}

void ui_theme_pop(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->in_frame || !context->theme_depth) {
        PRINT_ERROR("UI: ui_theme_pop without a matching ui_theme_push.");
        return;
    }
    context->theme_depth--;
}

u32 ui_theme_version_get(void) {
    return g_theme_version;
}
//END Theme

//START Words
static const char* (*g_word_get)(const char* key, const char* english);

void ui_words_set(const char* (*get)(const char* key, const char* english)) { g_word_get = get; }

const char* ui_word(const char* key, const char* english) {
    const char* word = g_word_get ? g_word_get(key, english) : 0;
    return word ? word : english;
}
//END Words

//START Containers
UI_BOX* ui_panel_begin(const char* label, const UI_PANEL_CONFIG* config) {
    const UI_THEME* theme = ui_theme_get();
    if (ui_backend_resolve(config ? config->backend : UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();  // false when nested: the panel stays in its parent's tree
    }
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) {
        ui_html_scope_end();
        return 0;
    }
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = theme->gap;
    box->layout.padding = UI_EDGES_ALL(theme->padding);
    box->style.background = theme->panel_background;
    box->style.border_color = theme->panel_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius * 1.5f;
    return box;
}

void ui_panel_end(void) {
    ui_box_end();
    ui_html_scope_end();  // only pops if this panel opened the HTML scope
}

UI_BOX* ui_column_begin(const char* label) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = theme->gap;
    return box;
}

void ui_column_end(void) { ui_box_end(); }

UI_BOX* ui_row_begin(const char* label) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_X;
    box->layout.gap = theme->gap;
    return box;
}

void ui_row_end(void) { ui_box_end(); }

UI_BOX* ui_grid_begin(const char* label, const UI_SIZE* columns, u32 column_count) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    ui_box_columns_set(box, columns, column_count);
    box->layout.gap = theme->gap;
    box->size[UI_AXIS_X] = UI_GROW(1);
    return box;
}

void ui_grid_end(void) { ui_box_end(); }
//END Containers

//START Content
static UI_BOX* text_box(const char* text) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(0, 0);
    if (!box) return 0;
    box->role = UI_ROLE_TEXT;
    box->style.text_color = theme->text;
    box->style.font_size = theme->font_size;
    ui_box_text_set(box, text);
    return box;
}

UI_BOX* ui_label(const char* text) {
    return text_box(text);
}

UI_BOX* ui_heading(const char* text) {
    UI_BOX* box = text_box(text);
    if (box) box->style.font_size = ui_text_heading(ui_theme_get());
    return box;
}

UI_BOX* ui_paragraph(const char* text) {
    UI_BOX* box = text_box(text);
    if (!box) return 0;
    // GROW on both axes: in a column it stretches across (and wraps); in a row it shares the width.
    box->size[UI_AXIS_X] = UI_GROW(1);
    return box;
}

b8 ui_button(const char* label) { return ui_button_key(label, label); }

b8 ui_button_key(const char* key, const char* label) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(key, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!box) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    box->role = UI_ROLE_BUTTON;
    ui_control_height_set(box);
    box->layout.padding = ui_control_padding(theme, theme->padding, theme->padding * 0.5f);
    Color background = ui_color_lerp(theme->button, theme->button_hot, box->hot_t);
    box->style.background = ui_color_lerp(background, theme->button_active, box->active_t);
    box->style.border_color = theme->button_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius;
    box->style.text_color = theme->button_text;
    box->style.font_size = theme->font_size;
    ui_box_text_set_n(box, label, ui_label_display_length(label));
    return signal.clicked;
}
//START Controls
b8 ui_checkbox(const char* label, b8* value) { return ui_checkbox_key(label, label, value); }

b8 ui_checkbox_key(const char* key, const char* label, b8* value) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(key, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!box || !value) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    b8 changed = false;
    f32 ext = 0.0f;
    if (ui_box_external_value(box, &ext)) {
        b8 next = ext > 0.5f;
        if (next != *value) {
            *value = next;
            changed = true;
        }
    } else if (signal.clicked) {
        *value = !*value;
        changed = true;
    }

    box->role = UI_ROLE_CHECKBOX;
    ui_control_height_set(box);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->layout.padding = (UI_EDGES){0.0f, 2.0f, 0.0f, 2.0f};
    box->style.background = *value ? ui_color_or(theme->checkbox_on, theme->checkbox_bg) : theme->checkbox_bg;
    box->style.border_color = *value ? theme->checkbox_check : theme->input_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius * 0.5f;
    box->style.text_color = theme->text;
    box->style.font_size = theme->font_size;
    box->value.kind = UI_VALUE_CHECKED;
    box->value.checked = *value;
    box->value.mark_size = ui_mark_size(theme);
    box->layout.gap = theme->gap_small;
    ui_box_text_set_n(box, label, ui_label_display_length(label));
    return changed;
}

// The nearest step, or the value itself without steps.
static f32 slider_snap(f32 value, f32 min, f32 max, f32 step) {
    if (step > 0.0f && max > min) {
        const f32 last = (f32)(i64)((max - min) / step + 1.0e-3f);
        f32 count = (f32)(i64)((value > min ? value - min : 0.0f) / step + 0.5f);
        value = min + (count > last ? last : count) * step;
    }
    return value < min ? min : (value > max ? max : value);
}

static b8 slider(const char* label, f32* value, f32 min, f32 max, f32 step) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!context || !box || !value) return false;
    UI_SIGNAL signal = ui_box_signal(box);

    if (max < min) max = min;
    f32 before = *value;
    f32 v = before < min ? min : (before > max ? max : before);
    b8 changed = false;
    const b8 is_rtl = ui_box_is_rtl(box);  // it grows from the right, and the arrow keys go the way they point

    f32 ext = 0.0f;
    if (ui_box_external_value(box, &ext)) {
        v = slider_snap(ext, min, max, step);
        changed = v != before;
        if (changed) ui_edit_begin(box->id);
        if (changed && step > 0.0f && ui_box_external_touch(box)) ui_haptic(UI_HAPTIC_TICK);
    } else if ((signal.pressed || signal.press_started) && max > min) {
        if (signal.press_started) {
            ui_edit_begin(box->id);
            context->drag_step_value = before;
        }
        f32 thumb_r = ui_size_or((f32)ui_mark_size(theme), 16.0f) * 0.5f;
        f32 x0 = box->rect.x + box->style.border_width + box->layout.padding.left + thumb_r;
        f32 usable = box->rect.w - box->style.border_width * 2.0f - box->layout.padding.left - box->layout.padding.right - thumb_r * 2.0f;
        if (usable > 0.0f) {
            f32 t = (context->pointer.position.x - x0) / usable;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            if (is_rtl) t = 1.0f - t;
            v = slider_snap(min + t * (max - min), min, max, step);
            changed = v != before;
            if (step > 0.0f && v != context->drag_step_value) ui_haptic(UI_HAPTIC_TICK);
            context->drag_step_value = v;
        }
    } else if (ui_edit_is_active(box->id) && !signal.pressed) {
        ui_edit_commit(box->id);
    }

    if (signal.focused && max > min) {
        u32 count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&count);
        for (u32 i = 0; i < count; ++i) {
            if (events[i].type != UI_KEY_EVENT_KEY) continue;
            f32 move = step > 0.0f ? step : (max - min) * ((events[i].modifiers & UI_MODIFIER_SHIFT) ? 0.01f : 0.05f);
            if (events[i].key == (is_rtl ? UI_KEY_RIGHT : UI_KEY_LEFT)) {
                v = slider_snap(v - move, min, max, step);
                changed = v != before;
            } else if (events[i].key == (is_rtl ? UI_KEY_LEFT : UI_KEY_RIGHT)) {
                v = slider_snap(v + move, min, max, step);
                changed = v != before;
            }
        }
    }

    *value = v;
    box->role = UI_ROLE_SLIDER;
    ui_control_height_set(box);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->style.background = theme->slider_track;
    box->style.border_color = theme->slider_fill;
    box->style.text_color = theme->slider_thumb;
    box->value.kind = UI_VALUE_RANGE;
    box->value.value = v;
    box->value.min = min;
    box->value.max = max;
    box->value.step = step;
    box->value.mark_size = ui_mark_size(theme);
    return changed;
}

b8 ui_slider(const char* label, f32* value, f32 min, f32 max) {
    return slider(label, value, min, max, 0.0f);
}

b8 ui_slider_steps(const char* label, f32* value, f32 min, f32 max, f32 step) {
    return slider(label, value, min, max, step > 0.0f ? step : 0.0f);
}

// The height between top and the bottom of the window, without the safe area.
f32 ui_height_below(f32 top) {
    const UI_BOX* root = ui_box_root();
    if (!root) return 0.0f;
    f32 height = root->size[UI_AXIS_Y].value - root->layout.padding.top - root->layout.padding.bottom - (top > 0.0f ? top : 0.0f) - ui_theme_get()->gap;
    return height > UI_FIT_MIN_HEIGHT ? height : UI_FIT_MIN_HEIGHT;
}

void ui_scroll_to_fit(UI_BOX* box) {
    if (!box) return;
    box->flags |= UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP;
    box->size[UI_AXIS_Y].max = ui_height_below(box->layout.float_offset.y);
    ui_scrollbar_padding_set(box, UI_SCROLLBAR_PADDING);
}

UI_BOX* ui_scroll_area_begin(const char* label, f32 width, f32 height) {
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = ui_theme_get()->gap * 0.5f;
    box->layout.padding = UI_EDGES_ALL(4.0f);
    box->layout.padding.bottom = UI_SCROLLBAR_PADDING;
    ui_scrollbar_padding_set(box, UI_SCROLLBAR_PADDING);
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    return box;
}

UI_BOX* ui_scroll_begin(const char* label, f32 height) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = theme->gap * 0.5f;
    box->layout.padding = UI_EDGES_ALL(4.0f);
    ui_scrollbar_padding_set(box, 14.0f);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    return box;
}

void ui_scroll_end(void) {
    ui_box_end();
}

void ui_scroll_set(UI_BOX* box, f32 x, f32 y) {
    if (!box) return;
    box->scroll[UI_AXIS_X] = x < 0.0f ? 0.0f : x;
    box->scroll[UI_AXIS_Y] = y < 0.0f ? 0.0f : y;
    box->scroll_set_by_app = true;
}

void ui_scroll_to_bottom(UI_BOX* box) {
    if (!box) return;
    f32 inner_h = box->rect.h - box->style.border_width * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
    f32 max_scroll = box->content_size[UI_AXIS_Y] > inner_h ? box->content_size[UI_AXIS_Y] - inner_h : 0.0f;
    box->scroll[UI_AXIS_Y] = max_scroll;
    box->scroll_set_by_app = true;
}

//START Dropdown, tabs, tooltip, virtualised list
UI_BOX* ui_dropdown_trigger(const char* shown, b8 is_open) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* trigger = ui_box_begin("##trigger", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!trigger) return 0;
    trigger->role = UI_ROLE_BUTTON;
    ui_control_height_set(trigger);
    trigger->aria = UI_ARIA_COMBO_BOX;
    trigger->aria_state = UI_ARIA_CAN_EXPAND | (is_open ? UI_ARIA_EXPANDED : 0);
    trigger->size[UI_AXIS_X] = UI_GROW(1);
    trigger->layout.axis = UI_AXIS_X;
    trigger->layout.cross_align = UI_ALIGN_CENTER;
    trigger->layout.gap = ui_size_or(theme->gap_small, 6.0f);
    trigger->layout.padding = ui_control_padding(theme, theme->padding * 0.75f, theme->padding * 0.45f);
    Color bg = ui_color_lerp(ui_color_or(theme->choice, theme->button), theme->button_hot, trigger->hot_t);
    trigger->style.background = ui_color_lerp(bg, theme->button_active, trigger->active_t);
    trigger->style.border_color = is_open ? theme->accent : theme->button_border;
    trigger->style.border_width = theme->border_width;
    trigger->style.corner_radius = theme->corner_radius;
    UI_BOX* text = ui_part_text(shown, (u32)string_length(shown), theme->button_text, theme->font_size);
    if (text) {
        text->size[UI_AXIS_X] = UI_GROW(1);
        text->style.text_max_lines = 1;
    }
    if (is_open) ui_part_icon(UI_ICON_CHEVRON_UP, "^", theme->text_muted, theme->font_size);
    else ui_part_icon(UI_ICON_CHEVRON_DOWN, "v", theme->text_muted, theme->font_size);
    ui_box_end();
    return trigger;
}

b8 ui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !selected || !items || item_count == 0) return false;
    if (*selected < 0) *selected = 0;
    if ((u32)*selected >= item_count) *selected = (i32)item_count - 1;

    b8 changed = false;
    UI_BOX* container = ui_box_begin(label, 0);
    if (!container) return false;
    container->layout.axis = UI_AXIS_Y;
    container->size[UI_AXIS_X] = UI_GROW(1);

    UI_ID popup_id = container->id;
    b8 is_open = ui_popup_is_open(popup_id);

    UI_BOX* trigger = ui_dropdown_trigger(items[*selected] ? items[*selected] : "", is_open);
    UI_SIGNAL trig_sig = ui_box_signal(trigger);

    // In HTML the click comes with the key that made it.
    const b8 from_keyboard = trig_sig.clicked && (trig_sig.activated || ui_box_key_pressed(trigger, UI_KEY_ENTER));
    if (trig_sig.clicked) {
        if (is_open) ui_popup_close();
        else ui_popup_open(popup_id);
        is_open = ui_popup_is_open(popup_id);
    }

    if (is_open) {
        UI_BOX* root = ui_box_root();
        UI_BOX* menu = ui_box_begin("##menu", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLIP | UI_BOX_FLAG_POPUP | UI_BOX_FLAG_SCROLL_Y);
        menu->aria = UI_ARIA_LIST_BOX;
        menu->layout.axis = UI_AXIS_Y;
        menu->layout.gap = 2.0f;
        menu->layout.padding = UI_EDGES_ALL(ui_size_or(theme->gap_small, 4.0f));
        menu->layout.float_anchor = UI_FLOAT_BELOW;
        menu->layout.float_offset.y = 2.0f;
        menu->size[UI_AXIS_Y].max = root && root->rect.h > 0.0f && root->rect.h < 320.0f ? root->rect.h : 320.0f;
        menu->size[UI_AXIS_X] = UI_FIXED(trigger->rect.w > 120.0f ? trigger->rect.w : 180.0f);
        ui_popup_style(menu);

        for (u32 i = 0; i < item_count; ++i) {
            ui_push_id_u64(i);
            UI_BOX* item = ui_box_make("##opt", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            UI_SIGNAL isig = ui_box_signal(item);
            item->role = UI_ROLE_BUTTON;
            ui_control_height_set(item);
            item->aria = UI_ARIA_OPTION;
            item->aria_state = UI_ARIA_CAN_SELECT | ((i32)i == *selected ? UI_ARIA_SELECTED : 0);
            item->size[UI_AXIS_X] = UI_GROW(1);
            item->layout.padding = ui_control_padding(theme, 8.0f, 5.0f);
            Color ibg = (i32)i == *selected ? ui_selected_background() : ui_color_lerp((Color){{{0, 0, 0, 0}}}, ui_color_or(theme->item_hot, theme->button_hot), item->hot_t);
            item->style.background = ibg;
            item->style.corner_radius = theme->corner_radius * 0.6f;
            item->style.text_color = theme->button_text;
            item->style.font_size = theme->font_size;
            ui_box_text_set(item, items[i] ? items[i] : "");
            if (from_keyboard && (i32)i == *selected) {
                ui_focus_move(item->id);
                ui_scroll_into_view(item->id);
            }
            if (isig.clicked) {
                if (*selected != (i32)i) {
                    *selected = (i32)i;
                    changed = true;
                }
                ui_popup_close();
            }
            ui_pop_id();
        }
        ui_box_end();

    }

    ui_box_end();
    ui_last_box_set(trigger);  // ui_tooltip goes on the trigger, not a menu item
    return changed;
}

b8 ui_tabs(const char* label, i32* active_tab, const char* const* labels, u32 count) {
    const UI_THEME* theme = ui_theme_get();
    if (!active_tab || !labels || count == 0) return false;
    if (*active_tab < 0) *active_tab = 0;
    if ((u32)*active_tab >= count) *active_tab = (i32)count - 1;

    b8 changed = false;
    UI_BOX* row = ui_box_begin(label, UI_BOX_FLAG_TABS);
    if (!row) return false;
    row->aria = UI_ARIA_TAB_LIST;
    row->layout.axis = UI_AXIS_X;
    row->layout.gap = ui_size_or(theme->gap_small, 4.0f);
    row->layout.wrap = true;  // in a narrow window
    row->size[UI_AXIS_X] = UI_GROW(1);
    const i32 row_step = (ui_box_key_pressed(row, UI_KEY_PAGE_DOWN) && *active_tab + 1 < (i32)count) - (ui_box_key_pressed(row, UI_KEY_PAGE_UP) && *active_tab > 0);
    if (row_step) {
        *active_tab += row_step;
        changed = true;
    }

    const E_UI_KEY next = ui_box_is_rtl(row) ? UI_KEY_LEFT : UI_KEY_RIGHT, previous = ui_box_is_rtl(row) ? UI_KEY_RIGHT : UI_KEY_LEFT;
    for (u32 i = 0; i < count; ++i) {
        ui_push_id_u64(i);
        b8 is_active = (i32)i == *active_tab;
        UI_BOX* tab = ui_box_make("##tab", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        UI_SIGNAL sig = ui_box_signal(tab);
        tab->role = UI_ROLE_BUTTON;
        ui_control_height_set(tab);
        tab->aria = UI_ARIA_TAB;
        tab->aria_state = UI_ARIA_CAN_SELECT | (is_active ? UI_ARIA_SELECTED : 0);
        tab->layout.padding = ui_control_padding(theme, theme->padding, theme->padding * 0.45f);
        Color base = is_active ? theme->tab_active : theme->button;
        tab->style.background = ui_color_lerp(ui_color_lerp(base, theme->button_hot, tab->hot_t), theme->button_active, tab->active_t);
        tab->style.border_color = is_active ? theme->accent : theme->button_border;
        tab->style.border_width = is_active ? 2.0f : theme->border_width;
        tab->style.corner_radius = theme->corner_radius;
        tab->style.text_color = is_active ? theme->button_text : theme->text_muted;
        tab->style.font_size = theme->font_size;
        ui_box_text_set_n(tab, labels[i], ui_label_display_length(labels[i]));
        if (row_step && is_active) ui_focus_move(tab->id);
        if (sig.clicked && !is_active) {
            *active_tab = (i32)i;
            changed = true;
        }
        i32 step = (ui_box_key_pressed(tab, next) && i + 1 < count) - (ui_box_key_pressed(tab, previous) && i > 0);
        if (step) {
            *active_tab = (i32)i + step;
            changed = true;
        }
        ui_pop_id();
    }

    ui_box_end();
    return changed;
}

// A small text box next to the pointer, moved to stay inside the window. In HTML the page places it, too.
static void pointer_text(const char* label, const char* text, const UI_THEME* theme, Vector2 pointer, b8 is_html) {
    UI_CONTEXT* context = ui_context_get_current();
    // Measured now rather than read from last frame, so it is placed right on its first frame.
    const f32 max_width = 320.0f, pad_x = 8.0f, pad_y = 5.0f;
    f32 font_size = ui_text_small(theme, 0.88f);
    f32 inset_x = (pad_x + theme->border_width) * 2.0f, inset_y = (pad_y + theme->border_width) * 2.0f;
    f32 x = pointer.x + 12.0f, y = pointer.y + 16.0f;
    UI_BOX* root = ui_box_root();
    if (root && context->config.measure_text) {
        void* user_data = context->config.measure_user_data;
        u32 length = (u32)string_length(text);
        UI_TEXT_DESC desc = {.text = text, .length = length, .font_size = font_size};
        f32 w = context->config.measure_text(user_data, &desc, 0.0f).x + inset_x;
        if (w > max_width) w = max_width;
        f32 h = context->config.measure_text(user_data, &desc, w - inset_x).y + inset_y;
        if (x + w > root->rect.w) x = root->rect.w - w;
        if (y + h > root->rect.h) y = pointer.y - h - 4.0f;  // no room below: above the pointer
        if (x < 0.0f) x = 0.0f;
        if (y < 0.0f) y = 0.0f;
    }

    u32 last_box = context->last_box;
    ui_theme_push(theme);
    UI_BOX* tip = 0;
    if (is_html) {
        ui_root_scope_begin();
        ui_html_scope_begin();
        tip = ui_box_begin(label, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_PASS_THROUGH);
        tip->layout.float_anchor = UI_FLOAT_WINDOW;
        tip->aria = UI_ARIA_HIDDEN;
    } else {
        tip = ui_overlay_begin(label);
    }
    if (!tip) {
        ui_theme_pop();
        return;
    }
    tip->layout.axis = UI_AXIS_Y;  // a column, so long text wraps at max_width
    tip->layout.float_offset = (Vector2){{{x, y}}};
    tip->layout.padding = (UI_EDGES){pad_x, pad_y, pad_x, pad_y};
    tip->size[UI_AXIS_X].max = max_width;
    tip->style.background = theme->tooltip_bg;
    tip->style.border_color = theme->panel_border;
    tip->style.border_width = theme->border_width;
    tip->style.corner_radius = theme->corner_radius * 0.7f;
    tip->style.shadow = theme->popup_shadow;
    UI_BOX* tip_text = ui_box_make(0, 0);
    tip_text->role = UI_ROLE_TEXT;
    tip_text->style.text_color = theme->text;
    tip_text->style.font_size = font_size;
    ui_box_text_set(tip_text, text);
    if (is_html) {
        ui_box_end();
        ui_html_scope_end();
        ui_root_scope_end();
    } else {
        ui_overlay_end();
    }
    ui_theme_pop();
    context->last_box = last_box;
}

void ui_tooltip(const char* text) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* target = ui_last_box();
    if (!context || !target || !text || !text[0]) return;
    ui_box_tooltip_set(target, text);
    if (ui_in_html_scope()) return;  // HTML renders native/DOM tooltip via OP_SET_TOOLTIP
    const UI_ID id = context->tip_id != UI_ID_NONE ? context->tip_id : context->hot_id;
    if (id == UI_ID_NONE || target->id != id || context->dragging) return;
    // Who presses it knows what it is, and a menu may be there now.
    if (context->active_id == id) context->tip_pressed_id = id;
    if (context->tip_pressed_id == id) return;
    // An open dropdown's menu is there. Items in a menu have their own.
    const UI_BOX* parent = &context->boxes[target->parent];
    if (!(parent->flags & UI_BOX_FLAG_POPUP) && ui_popup_is_open(parent->id)) return;
    pointer_text("##tooltip", text, target->theme ? target->theme : program_theme_get(), context->pointer.position, false);  // like the widget, also after ui_theme_pop
}

void ui_accessible_name(const char* name) {
    UI_BOX* target = ui_last_box();
    if (!target || !name || !name[0]) return;
    u32 length = (u32)string_length(name);
    char* copy = ui_frame_allocate(length + 1);
    if (!copy) return;
    for (u32 i = 0; i < length; ++i) copy[i] = name[i];
    target->aria_label = copy;
}

void ui_drag_label_build(void* data) {
    const UI_DRAG_LABEL* label = data;
    pointer_text("##drag_preview", label->text, label->theme ? label->theme : program_theme_get(), (Vector2){0}, false);
}

void ui_drag_preview(void) {
    const UI_CONTEXT* context = ui_context_get_current();
    const UI_DRAG_PAYLOAD* payload = context && context->dragging ? &context->drag_payload : 0;  // otherwise the system shows it
    if (!payload || !payload->preview[0]) return;
    pointer_text("##drag_preview", payload->preview, context->has_drag_theme ? &context->drag_theme : program_theme_get(),
                 context->drag_is_page ? context->drag_position : context->pointer.position, context->drag_is_page);
}

UI_VLIST_RANGE ui_vlist_begin(const char* label, u32 item_count, f32 item_height, f32 viewport_height) {
    UI_VLIST_RANGE range = {0, 0};
    UI_CONTEXT* context = ui_context_get_current();
    if (!context) return range;
    if (item_height <= 0.0f) item_height = 20.0f;
    UI_BOX* box = ui_scroll_begin(label, viewport_height);
    if (!box) return range;
    box->layout.gap = 0.0f;

    f32 scroll_y = box->scroll[UI_AXIS_Y];
    if (scroll_y < 0.0f) scroll_y = 0.0f;
    f32 vis_h = box->rect.h > 0.0f ? box->rect.h : (viewport_height > 0.0f ? viewport_height : 200.0f);
    u32 first = (u32)(scroll_y / item_height);
    first = first > 2 ? first - 2 : 0;
    u32 visible = (u32)(vis_h / item_height) + 1;
    u32 last = first + visible + 4;
    if (first > item_count) first = item_count;
    if (last > item_count) last = item_count;
    if (last < first) last = first;

    if (context->vlist_depth < UI_VLIST_MAX_DEPTH) {
        context->vlist_stack[context->vlist_depth++] = (UI_VLIST_STATE){item_count, last, item_height, 0};
    }

    UI_BOX* top_spacer = ui_box_make("##vlist_top", 0);
    if (top_spacer) {
        top_spacer->size[UI_AXIS_X] = UI_GROW(1);
        top_spacer->size[UI_AXIS_Y] = UI_FIXED((f32)first * item_height);
    }
    range.first = first;
    range.last = last;
    return range;
}

static f32 list_row_height(const f32* heights, u32 row, f32 estimate) { return heights[row] > 0.0f ? heights[row] : estimate; }

void ui_vlist_end(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (context && context->vlist_depth > 0) {
        UI_VLIST_STATE s = context->vlist_stack[--context->vlist_depth];
        f32 rest = s.item_count > s.last && !s.heights ? (f32)(s.item_count - s.last) * s.item_height : 0.0f;
        for (u32 i = s.last; s.heights && i < s.item_count; ++i) rest += list_row_height(s.heights, i, s.item_height);
        UI_BOX* bot_spacer = ui_box_make("##vlist_bot", 0);
        if (bot_spacer) {
            bot_spacer->size[UI_AXIS_X] = UI_GROW(1);
            bot_spacer->size[UI_AXIS_Y] = UI_FIXED(rest);
        }
    }
    ui_scroll_end();
}
UI_VLIST_RANGE ui_list_begin(const char* label, f32* heights, u32 row_count, f32 estimate, f32 viewport_height) {
    UI_VLIST_RANGE range = {0, 0};
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || (!heights && row_count)) return range;
    if (estimate <= 0.0f) estimate = 40.0f;
    UI_BOX* box = ui_scroll_begin(label, viewport_height);
    if (!box) return range;
    box->layout.gap = 0.0f;

    f32 scroll = box->scroll[UI_AXIS_Y], view = box->rect.h > 0.0f ? box->rect.h : viewport_height > 0.0f ? viewport_height : 200.0f;
    // Heights measured since the last frame. What is above the view must not push the rest down; browsers see to that themselves.
    f32 top = 0.0f, pushed = 0.0f;
    ui_push_id_str("##row");
    for (u32 i = 0; i < row_count && top < scroll + view + estimate * 4.0f; ++i) {
        ui_push_id_u64(i);
        const UI_BOX* row = ui_box_from_id(ui_id_from_label("##row"));
        ui_pop_id();
        f32 height = list_row_height(heights, i, estimate);
        if (row && row->rect.h > 0.0f && row->rect.h != height) {
            if (top + height <= scroll) pushed += row->rect.h - height;
            heights[i] = row->rect.h;
        }
        top += height;
    }
    ui_pop_id();
    if (pushed != 0.0f && !ui_in_html_scope()) scroll = box->scroll[UI_AXIS_Y] = scroll + pushed;

    f32 first_top = 0.0f;
    while (range.first < row_count) {
        f32 height = list_row_height(heights, range.first, estimate);
        if (first_top + height > scroll - estimate) break;
        first_top += height;
        range.first++;
    }
    if (range.first == row_count) {
        // Scrolled past the end: the last rows.
        f32 below = 0.0f;
        while (range.first > 0 && below < view + estimate) {
            f32 height = list_row_height(heights, --range.first, estimate);
            below += height;
            first_top -= height;
        }
        scroll = first_top + below - view;
    }
    f32 bottom = first_top;
    range.last = range.first;
    while (range.last < row_count && bottom < scroll + view + estimate) bottom += list_row_height(heights, range.last++, estimate);

    if (context->vlist_depth < UI_VLIST_MAX_DEPTH) context->vlist_stack[context->vlist_depth++] = (UI_VLIST_STATE){row_count, range.last, estimate, heights};
    UI_BOX* spacer = ui_box_make("##vlist_top", 0);
    if (spacer) {
        spacer->size[UI_AXIS_X] = UI_GROW(1);
        spacer->size[UI_AXIS_Y] = UI_FIXED(first_top);
    }
    return range;
}

UI_BOX* ui_list_row_begin(u32 row) {
    ui_push_id_str("##row");
    ui_push_id_u64(row);
    UI_ID id = ui_id_from_label("##row");
    const UI_BOX* before = ui_box_from_id(id);
    if (!before || before->rect.h <= 0.0f) ui_redraw_after(0.0f);  // its height is known after this frame
    UI_BOX* box = ui_box_begin("##row", UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->size[UI_AXIS_X] = UI_GROW(1);
    return box;
}

void ui_list_row_end(void) {
    ui_box_end();
    ui_pop_id();
    ui_pop_id();
}

void ui_list_end(void) {
    ui_vlist_end();
}
//END Dropdown, tabs, tooltip, virtualised list

//START Image, tree item, window
UI_BOX* ui_image(const char* label, UI_TEXTURE texture, const char* image_source, f32 width, f32 height) {
    UI_BOX* box = ui_box_make(label, 0);
    if (!box) return 0;
    box->role = UI_ROLE_IMAGE;
    box->size[UI_AXIS_X] = UI_FIXED(width);
    box->size[UI_AXIS_Y] = UI_FIXED(height);
    box->style.texture = texture;
    box->style.image_source = image_source;
    box->style.image_uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    return box;
}

// How many items around this place are open; 0: it isn't in a tree.
static u32 tree_level_get(void) {
    const UI_CONTEXT* context = ui_context_get_current();
    const UI_BOX* box = ui_box_parent();
    while (box && box->parent != UI_INDEX_NONE) {
        if (box->aria == UI_ARIA_TREE_GROUP) return box->aria_index;
        box = &context->boxes[box->parent];
    }
    return 0;
}

b8 ui_tree_item_begin(const char* label, b8* expanded, b8 is_leaf) { return ui_tree_item_begin_key(label, label, expanded, is_leaf); }

b8 ui_tree_item_begin_key(const char* key, const char* label, b8* expanded, b8 is_leaf) {
    const UI_THEME* theme = ui_theme_get();
    const u32 level = tree_level_get();
    UI_BOX* container = ui_box_begin(key, 0);
    if (!container) return false;
    const b8 is_rtl = ui_box_is_rtl(container);
    if (!level) container->aria = UI_ARIA_TREE;  // each item outside of others is one
    container->layout.axis = UI_AXIS_Y;
    container->layout.gap = theme->gap * 0.25f;
    container->size[UI_AXIS_X] = UI_GROW(1);

    b8 open = !is_leaf && expanded && *expanded;
    u32 display_len = ui_label_display_length(label);
    char row_text[256];
    // An icon counts as a left-to-right letter, so in a right-to-left tree a mark (U+200F) before it sets the direction.
#define RTL "\xE2\x80\x8F"
    const char* prefix = open ? ui_icon(UI_ICON_CHEVRON_DOWN " ", "v  ") : ui_icon(UI_ICON_CHEVRON_RIGHT " ", ">  ");
    if (is_rtl) prefix = open ? ui_icon(RTL UI_ICON_CHEVRON_DOWN " ", RTL "v  ") : ui_icon(RTL UI_ICON_CHEVRON_LEFT " ", RTL ">  ");  // brackets are mirrored by the text
    if (is_leaf) prefix = "";
#undef RTL
    u32 plen = (u32)string_length(prefix);
    for (u32 i = 0; i < plen; ++i) row_text[i] = prefix[i];
    u32 copy_len = display_len < sizeof(row_text) - plen - 1 ? display_len : (u32)sizeof(row_text) - plen - 1;
    for (u32 i = 0; i < copy_len; ++i) row_text[plen + i] = label[i];
    row_text[plen + copy_len] = 0;

    UI_BOX* header = ui_box_make("##header", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL sig = ui_box_signal(header);
    header->role = UI_ROLE_BUTTON;
    ui_control_height_set(header);
    header->aria = UI_ARIA_TREE_ITEM;
    header->aria_index = level + 1;
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->layout.padding = ui_control_padding(theme, 6.0f, 3.0f);
    if (is_leaf) *(is_rtl ? &header->layout.padding.right : &header->layout.padding.left) += theme->font_size * 1.27f;  // where the text after an arrow starts
    Color hbg = ui_color_lerp((Color){{{0.0f, 0.0f, 0.0f, 0.0f}}}, theme->button_hot, header->hot_t);
    header->style.background = ui_color_lerp(hbg, theme->button_active, header->active_t);
    header->style.corner_radius = theme->corner_radius * 0.5f;
    header->style.text_color = theme->text;
    header->style.font_size = theme->font_size;
    ui_box_text_set(header, row_text);
    header->aria_label = header->text ? header->text + plen : 0;  // without the arrow
    if (!level) container->aria_label = header->aria_label;

    if (!is_leaf && expanded) {
        if (sig.clicked) {
            *expanded = !*expanded;
            open = *expanded;
        }
        if (ui_box_key_pressed(header, is_rtl ? UI_KEY_LEFT : UI_KEY_RIGHT)) *expanded = open = true;
        if (ui_box_key_pressed(header, is_rtl ? UI_KEY_RIGHT : UI_KEY_LEFT)) *expanded = open = false;
    }

    if (!is_leaf) header->aria_state = UI_ARIA_CAN_EXPAND | (open ? UI_ARIA_EXPANDED : 0);

    if (open) {
        UI_BOX* children = ui_box_begin("##children", 0);
        if (children) {
            children->aria = UI_ARIA_TREE_GROUP;
            children->aria_index = level + 1;
            children->layout.axis = UI_AXIS_Y;
            children->layout.gap = theme->gap * 0.25f;
            const f32 indent = ui_size_or(theme->indent, 18.0f);
            children->layout.padding = (UI_EDGES){is_rtl ? 0.0f : indent, 2.0f, is_rtl ? indent : 0.0f, 2.0f};
            children->size[UI_AXIS_X] = UI_GROW(1);
        }
        return true;
    }

    ui_box_end();
    return false;
}

void ui_tree_item_end(void) {
    ui_box_end();  // children
    ui_box_end();  // container
}

//START Modals
b8 ui_modal_begin(const char* title, b8* open) { return ui_modal_begin_key(title, title, open); }

b8 ui_modal_begin_key(const char* key, const char* title, b8* open) {
    const UI_THEME* theme = ui_theme_get();
    if (!open || !*open) {
        return false;
    }
    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();
    }
    UI_ID id = ui_id_from_label(key);  // the backdrop's, so in the same scope
    if (!ui_popup_is_open(id)) ui_popup_open_ex(id, true);
    UI_BOX* root = ui_box_root();
    UI_BOX* backdrop = ui_box_begin(key, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_MODAL | UI_BOX_FLAG_CLICKABLE);
    if (!backdrop) {
        ui_html_scope_end();
        return false;
    }
    backdrop->layout.axis = UI_AXIS_Y;
    backdrop->layout.main_align = UI_ALIGN_CENTER;
    backdrop->layout.cross_align = UI_ALIGN_CENTER;
    backdrop->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
    const UI_EDGES safe = root ? root->layout.padding : (UI_EDGES){0};
    const f32 margin = theme->gap;
    backdrop->layout.padding = (UI_EDGES){safe.left + margin, safe.top + margin, safe.right + margin, safe.bottom + margin};
    backdrop->size[UI_AXIS_X] = root ? UI_FIXED(root->size[UI_AXIS_X].value) : UI_GROW(1);
    backdrop->size[UI_AXIS_Y] = root ? UI_FIXED(root->size[UI_AXIS_Y].value) : UI_GROW(1);
    backdrop->style.background = (Color){{{0.0f, 0.0f, 0.0f, 0.55f}}};

    UI_BOX* dialog = ui_box_begin("##dialog", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    dialog->aria = UI_ARIA_DIALOG;
    dialog->aria_state = UI_ARIA_MODAL;
    dialog->layout.axis = UI_AXIS_Y;
    dialog->layout.gap = theme->gap;
    dialog->layout.padding = UI_EDGES_ALL(theme->padding);
    ui_scrollbar_padding_set(dialog, UI_SCROLLBAR_PADDING);
    dialog->size[UI_AXIS_X] = UI_GROW(1);  // narrower on a small screen
    dialog->size[UI_AXIS_X].max = 380.0f;
    dialog->style.background = theme->panel_background;
    dialog->style.border_color = theme->panel_border;
    dialog->style.border_width = theme->border_width;
    dialog->style.corner_radius = theme->corner_radius * 1.5f;
    dialog->style.shadow = theme->window_shadow;

    UI_BOX* header = ui_box_begin("##modal_header", 0);
    header->layout.axis = UI_AXIS_X;
    header->layout.cross_align = UI_ALIGN_CENTER;
    header->size[UI_AXIS_X] = UI_GROW(1);
    UI_BOX* tbox = ui_box_make(0, 0);
    tbox->role = UI_ROLE_TEXT;
    tbox->size[UI_AXIS_X] = UI_GROW(1);
    tbox->style.text_color = theme->text;
    tbox->style.font_size = ui_text_heading(theme);
    ui_box_text_set_n(tbox, title, ui_label_display_length(title));
    dialog->aria_label = tbox->text;
    UI_BOX* close_btn = ui_box_make("##modal_close", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL csig = ui_box_signal(close_btn);
    close_btn->role = UI_ROLE_BUTTON;
    ui_close_button_style(close_btn);
    ui_box_end();  // header

    if (csig.clicked || ui_box_key_pressed(backdrop, UI_KEY_ESCAPE)) {
        *open = false;
        ui_popup_close();
    }
    return true;
}

void ui_modal_end(void) {
    ui_box_end();  // dialog
    ui_box_end();  // backdrop
    ui_html_scope_end();
}
//END Modals

//START Custom canvas
UI_BOX* ui_custom_canvas(const char* label, const char* accessible_label, f32 width, f32 height, const UI_PAINT_LIST* paint) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->role = UI_ROLE_CUSTOM;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_FIXED(160.0f);
    box->style.background = theme->input;
    box->style.border_color = theme->input_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius * 0.5f;
    box->paint = paint;
    if (accessible_label) {
        box->aria_label = accessible_label;
        ui_box_tooltip_set(box, accessible_label);
    }
    return box;
}

b8 ui_custom_pointer(const UI_BOX* box, Vector2* out_local_pos, b8* out_down, b8* out_pressed, b8* out_released) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !box) return false;

    UI_EXTERNAL_POINTER ep;
    if (ui_box_external_pointer(box, &ep)) {
        if (out_local_pos) *out_local_pos = (Vector2){{{ep.x, ep.y}}};
        if (out_down) *out_down = (ep.buttons & 1) != 0 || ep.phase == 1;
        if (out_pressed) *out_pressed = ep.phase == 1;
        if (out_released) *out_released = ep.phase == 2;
        return true;
    }

    UI_SIGNAL sig = ui_box_signal(box);
    if (!sig.hovered && !sig.pressed && !sig.press_started && !sig.clicked) return false;
    if (out_local_pos) *out_local_pos = ui_box_local_pointer(box);
    if (out_down) *out_down = sig.pressed || sig.press_started;
    if (out_pressed) *out_pressed = sig.press_started;
    if (out_released) *out_released = !sig.pressed && context->clicked_id == box->id;
    return true;
}
//END Custom canvas

//START Viewport
UI_RECT ui_viewport(const char* label, UI_TEXTURE texture, f32 width, f32 height) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_ZOOM);
    if (!box) return (UI_RECT){0};
    box->role = UI_ROLE_VIEWPORT;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    box->style.texture = texture;
    box->style.image_uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    box->style.border_width = theme->border_width;
    box->style.border_color = theme->panel_border;
    return box->rect;
}
//END Viewport
//END Image, tree item, window
//END Controls

//END Content
