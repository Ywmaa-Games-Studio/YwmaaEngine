#include "ui_common.h"
#include "ui_paint.h"
#include "ui_widgets.h"
#include "ui_widgets_internal.h"

static UI_COMMON_WINDOW* window_get(const char* key, Vector2 position, Vector2 size) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_ID id = ui_id_from_label(key);
    for (u32 i = 0; i < context->common_window_count; ++i) {
        if (context->common_windows[i].id == id) return &context->common_windows[i];
    }
    u32 index = context->common_window_count < UI_MAX_COMMON_WINDOWS ? context->common_window_count++ : UI_MAX_COMMON_WINDOWS - 1;
    if (position.x == 0.0f && position.y == 0.0f) position = (Vector2){{{60.0f + 24.0f * (index % 8), 60.0f + 24.0f * (index % 8)}}};
    if (size.x <= 0.0f) size.x = 360.0f;
    context->common_windows[index] = (UI_COMMON_WINDOW){id, position, size};
    return &context->common_windows[index];
}

// Shown above widgets that don't show their label themselves.
static void label_above(const char* label) {
    u32 length = label ? ui_label_display_length(label) : 0;
    if (!length) return;
    UI_BOX* box = ui_label("");
    if (box) ui_box_text_set_n(box, label, length);
}

//START Containers
static b8 window_begin(UI_PLUGIN* self, const char* key, const char* title, Vector2 position, Vector2 size, b8* open) {
    (void)self;
    if (!key) key = title;
    UI_COMMON_WINDOW* window = window_get(key, position, size);
    return ui_window_begin_ex(title, &(UI_WINDOW_CONFIG){.position = &window->position, .size = &window->size, .open = open, .is_resizable = true, .key = key});
}

static void window_end(UI_PLUGIN* self) {
    (void)self;
    ui_window_end();
}

static void row_begin(UI_PLUGIN* self) {
    (void)self;
    UI_BOX* row = ui_row_begin(0);
    if (!row) return;
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.wrap = true;  // in a narrow window
}

static void row_end(UI_PLUGIN* self) {
    (void)self;
    ui_row_end();
}

static void scroll_begin(UI_PLUGIN* self, const char* label, f32 height) {
    (void)self;
    ui_scroll_begin(label, height);
}

static void scroll_end(UI_PLUGIN* self) {
    (void)self;
    ui_scroll_end();
}

static b8 tree_item_begin(UI_PLUGIN* self, const char* key, const char* label, b8* open) {
    (void)self;
    return ui_tree_item_begin_key(key ? key : label, label, open, open == 0);
}

static void tree_item_end(UI_PLUGIN* self) {
    (void)self;
    ui_tree_item_end();
}

static void id_push(UI_PLUGIN* self, u64 id) {
    (void)self;
    ui_push_id_u64(id);
}

static void id_pop(UI_PLUGIN* self) {
    (void)self;
    ui_pop_id();
}
//END Containers

//START Widgets
static void text(UI_PLUGIN* self, const char* string, b8 wrap) {
    (void)self;
    if (wrap) ui_paragraph(string);
    else ui_label(string);
}

static void separator(UI_PLUGIN* self) {
    (void)self;
    UI_BOX* line = ui_box_make(0, 0);
    if (!line) return;
    line->size[UI_AXIS_X] = UI_GROW(1);
    line->size[UI_AXIS_Y] = UI_FIXED(1);
    line->style.background = ui_theme_get()->panel_border;
}

static void image(UI_PLUGIN* self, const char* label, UI_TEXTURE texture, f32 width, f32 height) {
    (void)self;
    ui_image(label, texture, 0, width, height);
}

static void tooltip(UI_PLUGIN* self, const char* string) {
    (void)self;
    ui_tooltip(string);
}

static b8 button(UI_PLUGIN* self, const char* key, const char* label) {
    (void)self;
    return ui_button_key(key ? key : label, label);
}

static b8 checkbox(UI_PLUGIN* self, const char* key, const char* label, b8* value) {
    (void)self;
    return ui_checkbox_key(key ? key : label, label, value);
}

static b8 slider(UI_PLUGIN* self, const char* key, const char* label, f32* value, f32 min, f32 max) {
    (void)self;
    label_above(label);
    return ui_slider(key ? key : label, value, min, max);
}

static u32 text_input(UI_PLUGIN* self, const char* key, const char* label, char* buffer, u32 capacity) {
    (void)self;
    label_above(label);
    u32 result = ui_text_input(key ? key : label, buffer, capacity);
    return (result & UI_TEXT_INPUT_CHANGED ? UI_COMMON_TEXT_INPUT_CHANGED : 0) | (result & UI_TEXT_INPUT_SUBMITTED ? UI_COMMON_TEXT_INPUT_SUBMITTED : 0);
}

static b8 dropdown(UI_PLUGIN* self, const char* key, const char* label, i32* selected, const char* const* items, u32 item_count) {
    (void)self;
    label_above(label);
    return ui_dropdown(key ? key : label, selected, items, item_count);
}

static b8 tabs(UI_PLUGIN* self, const char* label, i32* active, const char* const* labels, u32 count) {
    (void)self;
    return ui_tabs(label, active, labels, count);
}

static UI_PAINT_LIST* bars_paint(const UI_COMMON_OVERLAY* overlay, f32 width, f32 height) {
    UI_PAINT_LIST* paint = ui_paint_list_begin(overlay->graph_count + 1);
    if (!paint || overlay->graph_max <= 0.0f) return paint;
    const f32 step = width / (f32)overlay->graph_count;
    for (u32 i = 0; i < overlay->graph_count; ++i) {
        const f32 value = overlay->graph[i], part = YCLAMP(value / overlay->graph_max, 0.0f, 1.0f);
        const Color color = value <= overlay->graph_good * 1.1f ? (Color){{{0.35f, 0.80f, 0.50f, 0.9f}}} : value <= overlay->graph_good * 2.2f ? (Color){{{0.98f, 0.78f, 0.30f, 0.95f}}} : (Color){{{0.98f, 0.38f, 0.34f, 1.0f}}};
        if (part > 0.0f) ui_paint_rect(paint, (f32)i * step, height * (1.0f - part), step, height * part, 0.0f, color);
    }
    const f32 good = height * (1.0f - overlay->graph_good / overlay->graph_max);
    if (good > 0.0f && good < height) ui_paint_rect(paint, 0.0f, good, width, 1.0f, 0.0f, (Color){{{1.0f, 1.0f, 1.0f, 0.45f}}});
    return paint;
}

static void overlay(UI_PLUGIN* self, const UI_COMMON_OVERLAY* overlay) {
    (void)self;
    const UI_THEME* theme = ui_theme_get();
    const f32 font_size = ui_text_small(theme, 0.88f), margin = 8.0f, pad = 8.0f, width = overlay->width * font_size;
    const b8 is_html = !overlay->is_inside && ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML;
    UI_BOX* box;
    if (is_html) {
        ui_root_scope_begin();
        ui_html_scope_begin();
        box = ui_box_begin(overlay->key, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_PASS_THROUGH);
    } else {
        box = overlay->is_inside ? ui_box_begin(overlay->key, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH) : ui_overlay_begin(overlay->key);
    }
    if (!box) return;  // no frame, so nothing was begun
    const b8 is_right = overlay->corner == UI_COMMON_CORNER_TOP_RIGHT || overlay->corner == UI_COMMON_CORNER_BOTTOM_RIGHT;
    const b8 is_bottom = overlay->corner == UI_COMMON_CORNER_BOTTOM_LEFT || overlay->corner == UI_COMMON_CORNER_BOTTOM_RIGHT;
    const UI_EDGES safe = overlay->is_inside ? (UI_EDGES){0} : ui_context_get_current()->safe_area;
    box->layout.float_x = is_right ? UI_FLOAT_RIGHT : UI_FLOAT_LEFT;
    box->layout.float_y = is_bottom ? UI_FLOAT_BOTTOM : UI_FLOAT_TOP;
    box->layout.float_offset = (Vector2){{{margin + (is_right ? safe.right : safe.left), margin + (is_bottom ? safe.bottom : safe.top)}}};
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = 2.0f;
    box->layout.padding = (UI_EDGES){pad, pad * 0.5f, pad, pad * 0.5f};
    if (width > 0.0f) box->size[UI_AXIS_X] = UI_FIXED(width);
    box->style.background = (Color){{{0.05f, 0.06f, 0.08f, 0.78f}}};
    box->style.corner_radius = theme->corner_radius;
    box->aria = UI_ARIA_HIDDEN;  // it changes all the time
    for (u32 i = 0; i < overlay->line_count; ++i) {
        const UI_COMMON_OVERLAY_LINE* line = &overlay->lines[i];
        ui_push_id_u64(i);
        UI_BOX* row = ui_row_begin("line");
        row->layout.gap = pad;
        if (width > 0.0f) row->size[UI_AXIS_X] = UI_GROW(1);
        const Color color = line->color.a > 0.0f ? line->color : (Color){{{0.93f, 0.95f, 0.98f, 1.0f}}};
        for (u32 side = 0; side < 2; ++side) {
            const char* string = side ? line->value : line->label;
            if (!string) continue;
            UI_BOX* part = ui_label(string);
            part->style.font_size = line->is_large ? font_size * 1.6f : font_size;
            part->style.text_color = color;
            part->style.text_max_lines = 1;
            if (!side && width > 0.0f) part->size[UI_AXIS_X] = UI_GROW(1);
        }
        ui_row_end();
        ui_pop_id();
        if (i == 0 && overlay->graph_count && width > 0.0f) {
            const f32 inner = width - pad * 2.0f, height = font_size * 3.0f;
            ui_custom_canvas("graph", "", inner, height, bars_paint(overlay, inner, height));
        }
    }
    if (!is_html && !overlay->is_inside) {
        ui_overlay_end();
        return;
    }
    ui_box_end();
    if (!is_html) return;
    ui_html_scope_end();
    ui_root_scope_end();
}
//END Widgets

const UI_COMMON_WIDGETS* ui_common_widgets_get(void) {
    static const UI_COMMON_WIDGETS widgets = {
        .window_begin = window_begin, .window_end = window_end, .row_begin = row_begin, .row_end = row_end,
        .scroll_begin = scroll_begin, .scroll_end = scroll_end, .tree_item_begin = tree_item_begin, .tree_item_end = tree_item_end,
        .id_push = id_push, .id_pop = id_pop, .text = text, .separator = separator, .image = image, .tooltip = tooltip,
        .button = button, .checkbox = checkbox, .slider = slider, .text_input = text_input, .dropdown = dropdown, .tabs = tabs, .overlay = overlay};
    return &widgets;
}
