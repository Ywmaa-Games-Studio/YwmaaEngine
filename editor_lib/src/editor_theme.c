#include "editor_theme.h"

#include <ui/gui.h>

f32 editor_tool_scale(void) {
#ifdef YUI_YWMAA
    const UI_THEME* theme = gui_is("ywmaa_ui") ? ui_theme_get() : 0;
    if (theme && theme->font_size_small > 0.0f) return theme->font_size_small / 11.0f;
#endif
    return 1.0f;
}

#ifdef YUI_YWMAA
#include <platform/platform_touch.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>

#define RGB(hex) {{{((hex) >> 16 & 255) / 255.0f, ((hex) >> 8 & 255) / 255.0f, ((hex) & 255) / 255.0f, 1.0f}}}
#define RGBA(hex, alpha) {{{((hex) >> 16 & 255) / 255.0f, ((hex) >> 8 & 255) / 255.0f, ((hex) & 255) / 255.0f, alpha}}}

//START Looks
// What a theme is made of. The rest comes from these.
typedef struct LOOK {
    Color backdrop, pane, line;            // line: around panes and cards
    Color text, muted;
    Color accent, accent_hot, accent_active;  // edges of what is chosen, links. Can be read on a pane
    Color filled;                          // checkboxes and sliders
    Color selected, on_selected;           // rows and buttons that are chosen. on_selected is also the text of buttons
    Color button, button_hot, button_active, button_line;
    Color field, field_line;
    Color tab, title, tip;
    b8 is_light;
} LOOK;

static const LOOK looks[EDITOR_THEME_COUNT] = {
    // Neutral, so that nothing tints how colors in the Viewport and in materials are seen.
    [EDITOR_THEME_DARK] = {
        .backdrop = RGB(0x191919), .pane = RGB(0x262626), .line = RGBA(0xFFFFFF, 0.09f), .text = RGB(0xE6E6E6), .muted = RGB(0xA3A3A3),
        .accent = RGB(0x4D9BFF), .accent_hot = RGB(0x6EAEFF), .accent_active = RGB(0x3680E0), .filled = RGB(0x4D9BFF),
        .selected = RGB(0x344F72), .on_selected = RGB(0xECECEC),
        .button = RGB(0x363636), .button_hot = RGB(0x444444), .button_active = RGB(0x2E2E2E), .button_line = RGBA(0xFFFFFF, 0.08f),
        .field = RGB(0x181818), .field_line = RGBA(0xFFFFFF, 0.12f), .tab = RGB(0x363636), .title = RGB(0x2E2E2E), .tip = RGB(0x121212)},
    [EDITOR_THEME_LIGHT] = {
        .backdrop = RGB(0xD6D6D6), .pane = RGB(0xF2F2F2), .line = RGBA(0x000000, 0.14f), .text = RGB(0x1E1E1E), .muted = RGB(0x5C5C5C),
        .accent = RGB(0x1862C8), .accent_hot = RGB(0x2A74DA), .accent_active = RGB(0x124E9F), .filled = RGB(0x1862C8),
        .selected = RGB(0xA9C6EE), .on_selected = RGB(0x1A1A1A),
        .button = RGB(0xE2E2E2), .button_hot = RGB(0xD6D6D6), .button_active = RGB(0xC8C8C8), .button_line = RGBA(0x000000, 0.16f),
        .field = RGB(0xFFFFFF), .field_line = RGBA(0x000000, 0.22f), .tab = RGB(0xE2E2E2), .title = RGB(0xE2E2E2), .tip = RGB(0xFCFCFC), .is_light = true},
    // The logo (assets/textures/ywmaastudioicon.png): cyan #02F2FA and #28B8E7, blue #2083D6, purple #8031C2, on a dark violet.
    [EDITOR_THEME_YWMAA] = {
        .backdrop = RGB(0x100E1B), .pane = RGB(0x1B182B), .line = RGBA(0x8D7BC8, 0.22f), .text = RGB(0xECEAF6), .muted = RGB(0xA9A3C4),
        .accent = RGB(0x28B8E7), .accent_hot = RGB(0x02F2FA), .accent_active = RGB(0x2083D6), .filled = RGB(0x28B8E7),
        .selected = RGB(0x5F2A96), .on_selected = RGB(0xF4F2FC),
        .button = RGB(0x2B2644), .button_hot = RGB(0x3C3262), .button_active = RGB(0x231E38), .button_line = RGBA(0x8D7BC8, 0.28f),
        .field = RGB(0x110F1D), .field_line = RGBA(0x8D7BC8, 0.35f), .tab = RGB(0x3A2360), .title = RGB(0x2B2644), .tip = RGB(0x0D0B16)},
    // As the default of Unreal 5. Muted is lighter than its #808080, which is hard to read here.
    [EDITOR_THEME_UNREAL] = {
        .backdrop = RGB(0x151515), .pane = RGB(0x242424), .line = RGB(0x0F0F0F), .text = RGB(0xC0C0C0), .muted = RGB(0x909090),
        .accent = RGB(0x18A0FB), .accent_hot = RGB(0x26BBFF), .accent_active = RGB(0x0E86FF), .filled = RGB(0x0070E0),
        .selected = RGB(0x0070E0), .on_selected = RGB(0xFFFFFF),
        .button = RGB(0x383838), .button_hot = RGB(0x575757), .button_active = RGB(0x2F2F2F), .button_line = RGB(0x383838),
        .field = RGB(0x0F0F0F), .field_line = RGB(0x383838), .tab = RGB(0x2F2F2F), .title = RGB(0x151515), .tip = RGB(0x0F0F0F)},
    // As the dark default of Blender 5. The accent is lighter than its #4772B3, which fills things there and can't be read as text.
    [EDITOR_THEME_BLENDER] = {
        .backdrop = RGB(0x161616), .pane = RGB(0x303030), .line = RGBA(0xFFFFFF, 0.08f), .text = RGB(0xE6E6E6), .muted = RGB(0xA0A0A0),
        .accent = RGB(0x7FA8E0), .accent_hot = RGB(0x9ABCEB), .accent_active = RGB(0x4772B3), .filled = RGB(0x4772B3),
        .selected = RGB(0x4772B3), .on_selected = RGB(0xFFFFFF),
        .button = RGB(0x545454), .button_hot = RGB(0x656565), .button_active = RGB(0x474747), .button_line = RGB(0x3D3D3D),
        .field = RGB(0x1D1D1D), .field_line = RGB(0x3D3D3D), .tab = RGB(0x3D3D3D), .title = RGB(0x3D3D3D), .tip = RGB(0x181818)},
};

static const LOOK* look_get(E_EDITOR_THEME look, b8 is_light) {
    if (look == EDITOR_THEME_SYSTEM || (u32)look >= EDITOR_THEME_COUNT) look = is_light ? EDITOR_THEME_LIGHT : EDITOR_THEME_DARK;
    return &looks[look];
}

UI_THEME editor_theme_get(E_EDITOR_THEME look, b8 is_light, E_UI_DENSITY density) {
    const LOOK* from = look_get(look, is_light);
    UI_THEME theme = from->is_light ? ui_theme_default_light() : ui_theme_default_dark();  // shadows, scrollbars and speed
    theme.panel_background = from->pane;
    theme.panel_border = from->line;
    theme.text = from->text;
    theme.text_muted = from->muted;
    theme.accent = theme.input_border_focus = theme.focus_ring = from->accent;
    theme.accent_hot = from->accent_hot;
    theme.accent_active = from->accent_active;
    theme.checkbox_check = theme.slider_fill = from->filled;
    theme.selected = from->selected;
    theme.button = from->button;
    theme.button_hot = from->button_hot;
    theme.button_active = from->button_active;
    theme.button_text = from->on_selected;
    theme.button_border = from->button_line;
    theme.input = theme.checkbox_bg = from->field;
    theme.input_border = from->field_line;
    theme.slider_track = from->is_light ? from->button_active : from->field;
    theme.slider_thumb = from->is_light ? from->filled : from->on_selected;
    theme.tab_active = from->tab;
    theme.window_title_bg = from->title;
    theme.tooltip_bg = from->tip;
    theme.corner_radius = 4.0f;
    ui_theme_density_set(&theme, density);
    return theme;
}

Color editor_theme_backdrop(E_EDITOR_THEME look, b8 is_light) {
    return look_get(look, is_light)->backdrop;
}
//END Looks

//START Sizes
E_UI_DENSITY editor_density_get(E_EDITOR_DENSITY chosen) {
    if (chosen == EDITOR_DENSITY_AUTO) return platform_touch_is_main() ? UI_DENSITY_TOUCH : UI_DENSITY_COMPACT;
    return chosen == EDITOR_DENSITY_TOUCH ? UI_DENSITY_TOUCH : UI_DENSITY_COMPACT;
}

const UI_THEME* editor_sizes(void) {
    const UI_THEME* theme = ui_theme_get();
    if (theme->icon_button_size > 0.0f) return theme;
    static UI_THEME filled;
    filled = *theme;
    ui_theme_density_set(&filled, UI_DENSITY_COMPACT);
    return &filled;
}
//END Sizes

Color editor_card_color(void) {
    const UI_THEME* theme = ui_theme_get();
    Color color;
    for (u32 i = 0; i < 4; ++i) color.elements[i] = theme->panel_background.elements[i] + (theme->button.elements[i] - theme->panel_background.elements[i]) * 0.55f;
    return color;
}

//START Parts of panes
b8 editor_icon_button(const char* key, const char* icon, const char* tip) {
    const b8 is_clicked = ui_button_key(key, icon);
    UI_BOX* box = ui_last_box();
    if (!box) return false;
    const UI_THEME* sizes = editor_sizes();
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(sizes->icon_button_size);
    box->layout.padding = (UI_EDGES){0};
    box->style.font_size = sizes->icon_size;
    box->style.text_align = UI_TEXT_ALIGN_CENTER;
    ui_tooltip(tip);
    ui_accessible_name(tip);
    return is_clicked;
}

b8 editor_row_button(const char* key, const char* icon, Color color) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_box_make(key, key ? UI_BOX_FLAG_CLICKABLE : 0);
    if (!box) return false;
    box->size[UI_AXIS_X] = UI_FIXED(sizes->icon_button_size);
    if (!key) {
        box->size[UI_AXIS_Y] = UI_FIXED(1.0f);
        return false;
    }
    box->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
    box->role = UI_ROLE_BUTTON;
    box->style.font_size = sizes->icon_size;
    box->style.text_color = color;
    box->style.text_align = UI_TEXT_ALIGN_CENTER;
    ui_box_text_set(box, icon);
    return ui_box_signal(box).clicked;
}

UI_BOX* editor_row_icon(const char* icon, Color color) {
    UI_BOX* box = ui_label(icon);
    if (!box) return 0;
    box->style.font_size = editor_sizes()->icon_size;
    box->style.text_color = color;
    return box;
}

void editor_color_window_place(Vector2* position) {
    const UI_BOX* box = ui_last_box();
    if (!box) return;
    // The names of the fields are to the left of the swatch.
    const f32 left = box->rect.x - editor_sizes()->font_size * 29.0f;
    *position = (Vector2){{{YMAX(left, 8.0f), 72.0f}}};
}

b8 editor_swatch(const char* key, const char* name, Color color) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* swatch = ui_box_make(key, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!swatch) return false;
    const UI_SIGNAL signal = ui_box_signal(swatch);
    swatch->role = UI_ROLE_BUTTON;
    swatch->aria_label = name;
    swatch->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->control_height * 1.75f);
    swatch->size[UI_AXIS_Y] = UI_FIXED(editor_sizes()->control_height);
    swatch->style.background = color;
    swatch->style.border_color = signal.hovered ? theme->accent : theme->input_border;
    swatch->style.border_width = signal.hovered ? 2.0f : 1.0f;
    swatch->style.corner_radius = theme->corner_radius;
    return signal.clicked;
}

void editor_form_begin(const char* key) {
    static UI_SIZE columns[3];
    columns[0] = UI_FIT();
    columns[1] = UI_GROW(1);
    columns[1].min = editor_sizes()->font_size * 7.0f;
    columns[2] = UI_FIT();
    UI_BOX* form = ui_grid_begin(key, columns, 3);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;
}

b8 editor_default_button(b8 is_shown, const char* key) {
    if (!is_shown) {
        ui_box_make(key, 0);
        return false;
    }
    return editor_icon_button(key, UI_ICON_ROTATE_CCW, "Back to the default");
}

UI_BOX* editor_name_label(const char* text) {
    UI_BOX* box = ui_label(text);
    if (!box) return 0;
    box->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 8.0f);
    box->style.text_max_lines = 1;
    return box;
}

// Its first letter decides, as in the text's own layout.
static b8 text_is_rtl(const char* text) {
    for (const u8* at = (const u8*)text; *at; ++at) {
        if ((*at >= 'A' && *at <= 'Z') || (*at >= 'a' && *at <= 'z')) return false;
        if (*at < 0xC3) continue;
        return (*at >= 0xD6 && *at <= 0xDF) || (*at == 0xE0 && at[1] < 0xA4) || (*at == 0xEF && at[1] >= 0xAC && at[1] <= 0xBB);
    }
    return ui_direction_get() == UI_DIRECTION_RTL;
}

UI_BOX* editor_row_name(const char* text, Color color) {
    UI_BOX* box = ui_label(text);
    if (!box) return 0;
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->style.text_max_lines = 1;
    box->style.text_color = color;
    if (text_is_rtl(text) != (ui_direction_get() == UI_DIRECTION_RTL)) box->style.text_align = UI_TEXT_ALIGN_END;
    return box;
}

void editor_quiet_style(UI_BOX* box) {
    if (!box) return;
    box->style.border_width = 0.0f;
    box->style.background.a *= box->hot_t;
}

UI_BOX* editor_choices_begin(void) {
    UI_BOX* row = ui_row_begin("choices");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.main_align = UI_ALIGN_END;
    return row;
}

UI_BOX* editor_muted(UI_BOX* box) {
    if (box) box->style.text_color = ui_theme_get()->text_muted;
    return box;
}
//END Parts of panes
#endif  // YUI_YWMAA
