#include "ui_common.h"
#include "ui_widgets.h"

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
//END Widgets

const UI_COMMON_WIDGETS* ui_common_widgets_get(void) {
    static const UI_COMMON_WIDGETS widgets = {
        .window_begin = window_begin, .window_end = window_end, .row_begin = row_begin, .row_end = row_end,
        .scroll_begin = scroll_begin, .scroll_end = scroll_end, .tree_item_begin = tree_item_begin, .tree_item_end = tree_item_end,
        .id_push = id_push, .id_pop = id_pop, .text = text, .separator = separator, .image = image, .tooltip = tooltip,
        .button = button, .checkbox = checkbox, .slider = slider, .text_input = text_input, .dropdown = dropdown, .tabs = tabs};
    return &widgets;
}
