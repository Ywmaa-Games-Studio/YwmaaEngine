#include "ui_widgets.h"

static UI_THEME g_theme = {
    .panel_background = {{{0.11f, 0.12f, 0.14f, 0.94f}}},
    .panel_border = {{{1.0f, 1.0f, 1.0f, 0.10f}}},
    .text = {{{0.92f, 0.93f, 0.95f, 1.0f}}},
    .button = {{{0.22f, 0.25f, 0.31f, 1.0f}}},
    .button_hot = {{{0.29f, 0.34f, 0.44f, 1.0f}}},
    .button_active = {{{0.17f, 0.19f, 0.25f, 1.0f}}},
    .button_text = {{{0.96f, 0.97f, 1.0f, 1.0f}}},
    .button_border = {{{1.0f, 1.0f, 1.0f, 0.14f}}},
    .font_size = 18.0f,
    .padding = 12.0f,
    .gap = 8.0f,
    .corner_radius = 6.0f,
    .border_width = 1.0f,
};

const UI_THEME* ui_theme_get(void) { return &g_theme; }

void ui_theme_set(const UI_THEME* theme) {
    if (theme) g_theme = *theme;
}

static Color color_lerp(Color a, Color b, f32 t) {
    return (Color){{{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}}};
}

//START Containers
UI_BOX* ui_panel_begin(const char* label, const UI_PANEL_CONFIG* config) {
    if (ui_backend_resolve(config ? config->backend : UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();  // false when nested: the panel stays in its parent's tree
    }
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) {
        ui_html_scope_end();
        return 0;
    }
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = g_theme.gap;
    box->layout.padding = UI_EDGES_ALL(g_theme.padding);
    box->style.background = g_theme.panel_background;
    box->style.border_color = g_theme.panel_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius * 1.5f;
    return box;
}

void ui_panel_end(void) {
    ui_box_end();
    ui_html_scope_end();  // only pops if this panel opened the HTML scope
}

UI_BOX* ui_column_begin(const char* label) {
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = g_theme.gap;
    return box;
}

void ui_column_end(void) { ui_box_end(); }

UI_BOX* ui_row_begin(const char* label) {
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_X;
    box->layout.gap = g_theme.gap;
    return box;
}

void ui_row_end(void) { ui_box_end(); }
//END Containers

//START Content
static UI_BOX* text_box(const char* text) {
    UI_BOX* box = ui_box_make(0, 0);
    if (!box) return 0;
    box->role = UI_ROLE_TEXT;
    box->style.text_color = g_theme.text;
    box->style.font_size = g_theme.font_size;
    ui_box_text_set(box, text);
    return box;
}

UI_BOX* ui_label(const char* text) {
    return text_box(text);
}

UI_BOX* ui_paragraph(const char* text) {
    UI_BOX* box = text_box(text);
    if (!box) return 0;
    // GROW on both axes: in a column it stretches across (and wraps); in a row it shares the width.
    box->size[UI_AXIS_X] = UI_GROW(1);
    return box;
}

b8 ui_button(const char* label) {
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!box) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    box->role = UI_ROLE_BUTTON;
    box->layout.padding = (UI_EDGES){g_theme.padding, g_theme.padding * 0.5f, g_theme.padding, g_theme.padding * 0.5f};
    Color background = color_lerp(g_theme.button, g_theme.button_hot, box->hot_t);
    box->style.background = color_lerp(background, g_theme.button_active, box->active_t);
    box->style.border_color = g_theme.button_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius;
    box->style.text_color = g_theme.button_text;
    box->style.font_size = g_theme.font_size;
    ui_box_text_set_n(box, label, ui_label_display_length(label));
    return signal.clicked;
}
//END Content
