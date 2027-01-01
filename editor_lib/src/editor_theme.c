#include "editor_theme.h"

#include <ui/gui.h>

#include <math.h>

f32 editor_tool_scale(void) {
#ifdef YUI_YWMAA
    const UI_THEME* theme = gui_is("ywmaa_ui") ? ui_theme_get() : 0;
    if (theme && theme->font_size_small > 0.0f) return theme->font_size_small / 11.0f;
#endif
    return 1.0f;
}

#ifdef YUI_YWMAA
#include <math/ymath.h>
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
    b8 is_angular;  // no round corners
    Color number, choice, section, checkbox_on, check, item_hot;  // see UI_THEME. Alpha 0: as there
} LOOK;

// As the default of Unreal 5: neutral, so that nothing tints how colors in the Viewport and in materials are seen. Muted is lighter
// than its #808080, which is hard to read here.
#define UNREAL_COLORS \
    .backdrop = RGB(0x151515), .pane = RGB(0x242424), .line = RGB(0x0F0F0F), .text = RGB(0xC0C0C0), .muted = RGB(0x909090), \
    .accent = RGB(0x18A0FB), .accent_hot = RGB(0x26BBFF), .accent_active = RGB(0x0E86FF), .filled = RGB(0x0070E0), \
    .selected = RGB(0x0070E0), .on_selected = RGB(0xFFFFFF), \
    .button = RGB(0x383838), .button_hot = RGB(0x575757), .button_active = RGB(0x2F2F2F), .button_line = RGB(0x383838), \
    .field = RGB(0x0F0F0F), .field_line = RGB(0x383838), .tab = RGB(0x2F2F2F), .title = RGB(0x151515), .tip = RGB(0x0F0F0F)

static const LOOK looks[EDITOR_THEME_COUNT] = {
    [EDITOR_THEME_DARK] = {UNREAL_COLORS},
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
    // Neon signs at night: yellow for what is chosen, cyan for what can be pressed, red for edges.
    [EDITOR_THEME_CYBERPUNK] = {
        .backdrop = RGB(0x07060B), .pane = RGB(0x11101A), .line = RGBA(0xFF2A4D, 0.38f), .text = RGB(0xD5F4F7), .muted = RGB(0x86A9B5),
        .accent = RGB(0xFCEE0A), .accent_hot = RGB(0xFFF75E), .accent_active = RGB(0xC9BC00), .filled = RGB(0x00F0FF),
        .selected = RGB(0xA80F4B), .on_selected = RGB(0xF3FEFF),
        .button = RGB(0x0F2C38), .button_hot = RGB(0x15495A), .button_active = RGB(0x0A2029), .button_line = RGBA(0x00F0FF, 0.35f),
        .field = RGB(0x08070D), .field_line = RGBA(0x00F0FF, 0.28f), .tab = RGB(0x2A0E22), .title = RGB(0x1A0C18), .tip = RGB(0x08070D), .is_angular = true},
    [EDITOR_THEME_UNREAL] = {UNREAL_COLORS},
    // Read from the dark default of Blender 5.3 (userdef_default_theme.c). Only the accent is lighter than its #4772B3, which fills
    // things there and can't be read as text.
    [EDITOR_THEME_BLENDER] = {
        .backdrop = RGB(0x161616), .pane = RGB(0x303030), .line = RGBA(0xFFFFFF, 0.08f), .text = RGB(0xE6E6E6), .muted = RGB(0xA0A0A0),
        .accent = RGB(0x7FA8E0), .accent_hot = RGB(0x9ABCEB), .accent_active = RGB(0x4772B3), .filled = RGB(0x4772B3),
        .selected = RGB(0x4772B3), .on_selected = RGB(0xFFFFFF),
        .button = RGB(0x545454), .button_hot = RGB(0x656565), .button_active = RGB(0x474747), .button_line = RGB(0x3D3D3D),
        .field = RGB(0x1D1D1D), .field_line = RGB(0x3D3D3D), .tab = RGB(0x4B4B4B), .title = RGB(0x181818), .tip = RGB(0x181818),
        .number = RGB(0x545454), .choice = RGB(0x282828), .section = RGB(0x3D3D3D), .checkbox_on = RGB(0x4772B3), .check = RGB(0xFFFFFF), .item_hot = RGB(0x4772B3)},
    // Read from the theme of Godot 4.8 (style Modern, preset Default). Its text is white with an alpha of 0.75.
    [EDITOR_THEME_GODOT] = {
        .backdrop = RGB(0x141414), .pane = RGB(0x292929), .line = RGB(0x1D1D1D), .text = RGB(0xCACACA), .muted = RGB(0x9E9E9E),
        .accent = RGB(0x569EFF), .accent_hot = RGB(0x7AB3FF), .accent_active = RGB(0x3E7FD6), .filled = RGB(0x569EFF),
        .selected = RGB(0x424242), .on_selected = RGB(0xFFFFFF),
        .button = RGB(0x424242), .button_hot = RGB(0x4D4D4D), .button_active = RGB(0x505050), .button_line = RGB(0x484848),
        .field = RGB(0x1C1C1C), .field_line = RGB(0x1C1C1C), .tab = RGB(0x292929), .title = RGB(0x141414), .tip = RGB(0x121212)},
};

typedef struct GRAPH_LOOK {
    Color background, grid_minor, grid_major;
    Color node_bg, node_bg_selected, node_header, node_border;
    Color node_selected, node_selected_more;
    Color selection_fill, selection_line;
    E_UI_GRAPH_STYLE style;
    f32 wire_curvature;  // 0: as in the program the style is from
} GRAPH_LOOK;

// Measured in pictures of Unreal 5: its thick lines are darker than the graph, its thin ones lighter.
#define UNREAL_GRAPH \
    .background = RGB(0x262626), .grid_minor = RGBA(0xFFFFFF, 0.045f), .grid_major = RGBA(0x0A0A0A, 0.75f), \
    .node_bg = RGBA(0x111311, 0.94f), .node_header = RGB(0x5C5C5C), .node_border = RGBA(0x050505, 0.90f), \
    .selection_fill = RGBA(0xFFFFFF, 0.04f), .selection_line = RGBA(0xFFFFFF, 0.70f), .style = UI_GRAPH_STYLE_UNREAL

static const GRAPH_LOOK graph_looks[EDITOR_THEME_COUNT] = {
    [EDITOR_THEME_DARK] = {UNREAL_GRAPH, .node_selected = RGB(0x18A0FB)},
    [EDITOR_THEME_LIGHT] = {
        .background = RGB(0xE4E6EA), .grid_minor = RGBA(0x000000, 0.08f), .grid_major = RGBA(0x000000, 0.16f),
        .node_bg = RGBA(0xFAFAFC, 0.97f), .node_bg_selected = RGB(0xEAF1FB), .node_header = RGB(0xD5D9E0), .node_border = RGBA(0x000000, 0.22f), .node_selected = RGB(0x1862C8),
        .selection_fill = RGBA(0x1862C8, 0.12f), .selection_line = RGB(0x1862C8), .style = UI_GRAPH_STYLE_GODOT},
    [EDITOR_THEME_YWMAA] = {
        .background = RGB(0x0D0B16), .grid_minor = RGBA(0x8D7BC8, 0.08f), .grid_major = RGBA(0x28B8E7, 0.16f),
        .node_bg = RGBA(0x1A162B, 0.94f), .node_header = RGB(0x3A2360), .node_border = RGBA(0x8D7BC8, 0.36f), .node_selected = RGB(0x02F2FA),
        .selection_fill = RGBA(0x28B8E7, 0.14f), .selection_line = RGB(0x28B8E7), .style = UI_GRAPH_STYLE_UNREAL},
    [EDITOR_THEME_CYBERPUNK] = {
        .background = RGB(0x07060B), .grid_minor = RGBA(0x00F0FF, 0.06f), .grid_major = RGBA(0xFF2A4D, 0.18f),
        .node_bg = RGBA(0x100E19, 0.95f), .node_header = RGB(0x2A0E22), .node_border = RGBA(0xFF2A4D, 0.48f), .node_selected = RGB(0xFCEE0A),
        .selection_fill = RGBA(0x00F0FF, 0.12f), .selection_line = RGB(0x00F0FF), .style = UI_GRAPH_STYLE_UNREAL, .wire_curvature = 0.30f},
    [EDITOR_THEME_UNREAL] = {UNREAL_GRAPH, .node_selected = RGB(0xF1A51E)},
    // space_node of userdef_default_theme.c, 5.3.
    [EDITOR_THEME_BLENDER] = {
        .background = RGB(0x1A1A1A), .grid_minor = RGBA(0xFFFFFF, 0.04f), .grid_major = RGBA(0xFFFFFF, 0.11f),
        .node_bg = RGB(0x303030), .node_header = RGB(0x303030), .node_border = RGB(0x4F4F4F), .node_selected = RGB(0xFFFFFF), .node_selected_more = RGB(0xED5700),
        .selection_fill = RGBA(0xFFFFFF, 0.05f), .selection_line = RGBA(0xFFFFFF, 0.70f), .style = UI_GRAPH_STYLE_BLENDER},
    // Read from GraphEdit and GraphNode in the running editor of Godot 4.8.
    [EDITOR_THEME_GODOT] = {
        .background = RGB(0x141414), .grid_minor = RGBA(0xFFFFFF, 0.07f), .grid_major = RGBA(0xFFFFFF, 0.035f),
        .node_bg = RGB(0x0B0B0B), .node_bg_selected = RGB(0x414141), .node_header = RGB(0x1F1F1F), .node_border = RGB(0x161616), .node_selected = RGB(0xFFFFFF),
        .selection_fill = RGBA(0xA6A6A6, 0.15f), .selection_line = RGBA(0x8C8C8C, 0.55f), .style = UI_GRAPH_STYLE_GODOT},
};

// In place of those of Compact. In Touch, fingers decide, and only the arrangement stays.
typedef struct LOOK_SIZES {
    f32 font, padding, gap, control, small, heading, icon, icon_button, indent, gap_small, control_x, control_y;
} LOOK_SIZES;

// By eye and from memory: Epic's source needs an account. A property's row is 26 high there: a field of 24 and a line on each side.
#define UNREAL_SIZES \
    .font = 13.0f, .padding = 8.0f, .gap = 8.0f, .control = 24.0f, .small = 11.0f, \
    .heading = 14.0f, .icon = 16.0f, .icon_button = 24.0f, .indent = 12.0f, .gap_small = 4.0f, .control_x = 8.0f, .control_y = 1.0f

static const LOOK_SIZES look_sizes[EDITOR_THEME_COUNT] = {
    [EDITOR_THEME_SYSTEM] = {UNREAL_SIZES}, [EDITOR_THEME_LIGHT] = {UNREAL_SIZES}, [EDITOR_THEME_DARK] = {UNREAL_SIZES},
    [EDITOR_THEME_YWMAA] = {UNREAL_SIZES}, [EDITOR_THEME_CYBERPUNK] = {UNREAL_SIZES}, [EDITOR_THEME_UNREAL] = {UNREAL_SIZES},
    // Of Blender 5.3 at a scale of 1: widget_unit 20, templatespace 5, panelspace 8. Its text is 11, with a font that looks
    // larger, and its icons are 16: here they are letters, whose lines are higher than that.
    [EDITOR_THEME_BLENDER] = {.font = 12.0f, .padding = 8.0f, .gap = 5.0f, .control = 20.0f, .small = 11.0f, .heading = 13.0f, .icon = 14.0f, .icon_button = 20.0f, .indent = 20.0f,
                              .gap_small = 3.0f, .control_x = 8.0f, .control_y = 1.0f},
    // Measured in Godot 4.8: rows of a tree 24, fields 29, tabs 32, buttons with an icon 28.
    [EDITOR_THEME_GODOT] = {.font = 14.0f, .padding = 8.0f, .gap = 6.0f, .control = 24.0f, .small = 12.0f, .heading = 14.0f, .icon = 16.0f, .icon_button = 28.0f, .indent = 12.0f,
                            .gap_small = 4.0f, .control_x = 8.0f, .control_y = 4.0f},
};

#define UNREAL_ARRANGEMENT .tabs = UI_DOCK_TABS_JOINED, .pane_gap = 4.0f, .inspector = INSPECTOR_LAYOUT_TABLE
// Of the editor's own themes: as in Unreal, with the lines in trees that Godot has.
#define OWN_ARRANGEMENT UNREAL_ARRANGEMENT, .tree_lines = TREE_LINES_BRANCHES

static const EDITOR_ARRANGEMENT arrangements[EDITOR_THEME_COUNT] = {
    [EDITOR_THEME_SYSTEM] = {OWN_ARRANGEMENT, .has_axis_letters = true}, [EDITOR_THEME_LIGHT] = {OWN_ARRANGEMENT, .has_axis_letters = true},
    [EDITOR_THEME_DARK] = {OWN_ARRANGEMENT, .has_axis_letters = true}, [EDITOR_THEME_YWMAA] = {OWN_ARRANGEMENT, .has_axis_letters = true},
    [EDITOR_THEME_CYBERPUNK] = {OWN_ARRANGEMENT, .folder = RGB(0xFCEE0A)},
    [EDITOR_THEME_UNREAL] = {UNREAL_ARRANGEMENT},
    [EDITOR_THEME_BLENDER] = {.tabs = UI_DOCK_TABS_JOINED, .pane_gap = 3.0f, .inspector = INSPECTOR_LAYOUT_STACKED, .tree_lines = TREE_LINES_LEVELS, .folder = RGB(0xCCAD63),
                              .card = RGB(0x3D3D3D), .tree = RGB(0x282828), .row = RGB(0x1D314D), .row_active = RGB(0x334D80), .row_name = RGB(0xFFAF29), .row_text = RGB(0xC3C3C3),
                              .tool = RGB(0x282828), .tab_strip = RGB(0x1D1D1D), .has_icon_colors = true, .has_search_inside = true, .has_names_at_field = true},
    [EDITOR_THEME_GODOT] = {.tabs = UI_DOCK_TABS_JOINED, .pane_gap = 3.0f, .inspector = INSPECTOR_LAYOUT_BARS, .has_quiet_tools = true, .tree_lines = TREE_LINES_BRANCHES, .folder = RGB(0x7AA7E4)},
};
static EDITOR_ARRANGEMENT used;
static b8 is_in_tools;

void editor_theme_arrangement_use(const EDITOR_ARRANGEMENT* arrangement) {
    used = arrangement ? *arrangement : (EDITOR_ARRANGEMENT){0};
}

const EDITOR_ARRANGEMENT* editor_theme_arrangement_get(E_EDITOR_THEME look) {
    return &arrangements[(u32)look < EDITOR_THEME_COUNT ? look : EDITOR_THEME_SYSTEM];
}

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
    theme.number = from->number;
    theme.choice = from->choice;
    theme.section = from->section;
    theme.item_hot = from->item_hot;
    theme.checkbox_on = from->checkbox_on;
    if (from->checkbox_on.a > 0.0f) {
        theme.checkbox_check = from->check;
        theme.checkbox_bg = from->number;
    }
    theme.slider_track = from->is_light ? from->button_active : from->field;
    theme.slider_thumb = from->is_light ? from->filled : from->on_selected;
    theme.tab_active = from->tab;
    theme.window_title_bg = from->title;
    theme.tooltip_bg = from->tip;
    theme.corner_radius = from->is_angular ? 0.0f : 4.0f;
    const E_EDITOR_THEME resolved_look = (look == EDITOR_THEME_SYSTEM || (u32)look >= EDITOR_THEME_COUNT) ? (is_light ? EDITOR_THEME_LIGHT : EDITOR_THEME_DARK) : look;
    const GRAPH_LOOK* gl = &graph_looks[resolved_look];
    theme.graph_background = gl->background;
    theme.graph_grid_minor = gl->grid_minor;
    theme.graph_grid_major = gl->grid_major;
    theme.graph_node_bg = gl->node_bg;
    theme.graph_node_border = gl->node_border;
    theme.graph_node_selected = gl->node_selected;
    theme.graph_selection_fill = gl->selection_fill;
    theme.graph_selection_line = gl->selection_line;
    theme.graph_node_header = gl->node_header;
    theme.graph_node_bg_selected = gl->node_bg_selected;
    theme.graph_node_selected_more = gl->node_selected_more;
    theme.graph_style = (u32)gl->style;
    theme.graph_wire_curvature = gl->wire_curvature;
    ui_theme_density_set(&theme, density);
    const LOOK_SIZES* sizes = &look_sizes[(u32)look < EDITOR_THEME_COUNT ? look : EDITOR_THEME_SYSTEM];
    if (density == UI_DENSITY_COMPACT) {
        theme.font_size = sizes->font;
        theme.padding = sizes->padding;
        theme.gap = sizes->gap;
        theme.control_height = sizes->control;
        theme.font_size_small = sizes->small;
        theme.font_size_heading = sizes->heading;
        theme.icon_size = sizes->icon;
        theme.icon_button_size = sizes->icon_button;
        theme.indent = sizes->indent;
        theme.gap_small = sizes->gap_small;
        theme.control_padding = (Vector2){{{sizes->control_x, sizes->control_y}}};
    }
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
    if (used.card.a > 0.0f) return used.card;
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
    if (used.has_quiet_tools) editor_quiet_style(box);
    editor_tool_style(box);
    ui_tooltip(tip);
    ui_accessible_name(tip);
    return is_clicked;
}

void editor_tool_style(UI_BOX* box) {
    if (!box || used.tool.a <= 0.0f) return;
    const UI_THEME* theme = ui_theme_get();
    for (u32 i = 0; i < 3; ++i) box->style.background.elements[i] = used.tool.elements[i] + (theme->button_hot.elements[i] - used.tool.elements[i]) * box->hot_t;
    if (!is_in_tools) return;
    box->style.background.a *= box->hot_t;
    box->style.border_width = 0.0f;
}

void editor_tools_begin(const char* key) {
    if (used.tool.a <= 0.0f) return;
    UI_BOX* row = ui_row_begin(key);
    row->layout.gap = 1.0f;
    row->style.background = used.tool;
    row->style.corner_radius = ui_theme_get()->corner_radius;
    is_in_tools = true;
}

void editor_tools_end(void) {
    if (!is_in_tools) return;
    is_in_tools = false;
    ui_row_end();
}

Color editor_icon_color(E_EDITOR_ICON_COLOR kind, Color otherwise) {
    static const Color colors[EDITOR_ICON_COLOR_COUNT] = {
        [EDITOR_ICON_ENTITY] = RGB(0xE19658), [EDITOR_ICON_DATA] = RGB(0x00D4A3), [EDITOR_ICON_SHADING] = RGB(0xCC6670), [EDITOR_ICON_SCENE] = RGB(0xCCCCCC)};
    return used.has_icon_colors ? colors[kind] : otherwise;
}

void editor_tree_style(UI_BOX* list) {
    if (list && used.tree.a > 0.0f) list->style.background = used.tree;
}

void editor_tree_row_style(UI_BOX* row, b8 is_selected, b8 is_active, b8 is_hovered) {
    const UI_THEME* theme = ui_theme_get();
    const Color none = {{{0.0f, 0.0f, 0.0f, 0.0f}}}, light = RGBA(0xFFFFFF, 0.06f);
    row->style.corner_radius = theme->corner_radius;
    if (used.row.a <= 0.0f) {
        row->style.background = is_selected ? ui_selected_background() : is_hovered ? theme->button_hot : none;
        return;
    }
    row->style.background = is_selected ? is_active ? used.row_active : used.row : is_hovered ? light : none;
}

Color editor_tree_text_color(b8 is_selected, b8 is_active) {
    const UI_THEME* theme = ui_theme_get();
    if (is_selected) return is_active && used.row_name.a > 0.0f ? used.row_name : theme->button_text;
    return used.row_text.a > 0.0f ? used.row_text : theme->text;
}

u32 editor_search_build(const char* key, char* buffer, u32 capacity, const char* name) {
    const UI_THEME *theme = ui_theme_get(), *sizes = editor_sizes();
    if (!used.has_search_inside) editor_row_icon(UI_ICON_SEARCH, theme->text_muted);
    const u32 result = ui_text_input(key, buffer, capacity);
    UI_BOX *field = ui_last_box(), *parent = ui_box_parent();
    if (field && parent && used.has_search_inside) {
        const f32 before = sizes->gap_small * 2.0f, icon = sizes->icon_size;
        field->layout.padding.left = before + icon + sizes->gap_small;
        ui_push_id_str(key);
        UI_BOX* sign = ui_box_begin("##search_sign", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        // Where the field was in the last frame.
        const f32 from = ui_direction_get() == UI_DIRECTION_RTL ? parent->rect.x + parent->rect.w - field->rect.x - field->rect.w : field->rect.x - parent->rect.x;
        sign->layout.float_offset = (Vector2){{{from + before, field->rect.y - parent->rect.y}}};
        sign->layout.gap = sizes->gap_small;
        sign->layout.cross_align = UI_ALIGN_CENTER;
        sign->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
        if (field->rect.w > 0.0f) editor_row_icon(UI_ICON_SEARCH, theme->text_muted);
        if (field->rect.w > sizes->font_size * 8.0f && !buffer[0] && ui_focus_get() != field->id) editor_muted(ui_label("Search"));
        ui_box_end();
        ui_pop_id();
        ui_last_box_set(field);
    }
    ui_accessible_name(name);
    return result;
}

Color editor_folder_color(void) {
    return used.folder.a > 0.0f ? used.folder : ui_theme_get()->accent;
}

Color editor_folder_color_on_row(Color otherwise) {
    return used.has_icon_colors ? editor_folder_color() : otherwise;
}

u32 editor_tree_lines_next(u32* below, u32 depth) {
    // Bit n: further down there is one more of level n, before one of a level above.
    const u32 bit = 1u << YMIN(depth, 31u), found = *below & (bit | (bit - 1u));
    *below = (found & (bit - 1u)) | bit;
    return found;
}

static void tree_line_build(u32 number, f32 x, f32 y, f32 width, f32 height, Color color) {
    ui_push_id_u64(number);
    UI_BOX* line = ui_box_make("##tree_line", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
    if (line) {
        line->layout.float_offset = (Vector2){{{x, y}}};
        line->size[UI_AXIS_X] = UI_FIXED(width);
        line->size[UI_AXIS_Y] = UI_FIXED(height);
        line->style.background = color;
    }
    ui_pop_id();
}

void editor_tree_lines_build(u32 depth, u32 lines, b8 has_children) {
    if (used.tree_lines == TREE_LINES_NONE || !depth) return;
    const UI_THEME* sizes = editor_sizes();
    Color color = ui_theme_get()->text_muted;
    color.a = 0.35f;
    const f32 arrow = YMIN(sizes->icon_button_size, sizes->control_height), height = sizes->control_height;
    for (u32 level = 1; level <= depth && level < 32u; ++level) {
        // Below the middle of the arrow that opens this level.
        const f32 x = floorf((f32)(level - 1u) * sizes->indent + arrow * 0.5f);
        const b8 goes_on = (lines >> level & 1u) != 0;
        if (used.tree_lines == TREE_LINES_LEVELS || goes_on) tree_line_build(level, x, 0.0f, 1.0f, height, color);
        else if (level == depth) tree_line_build(level, x, 0.0f, 1.0f, floorf(height * 0.5f), color);
    }
    if (used.tree_lines != TREE_LINES_BRANCHES) return;
    const f32 from = floorf((f32)(depth - 1u) * sizes->indent + arrow * 0.5f), to = (f32)depth * sizes->indent + arrow * (has_children ? 0.2f : 0.85f);
    tree_line_build(0, from, floorf(height * 0.5f), to - from, 1.0f, color);
}

b8 editor_row_button(const char* key, const char* icon, Color color) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_box_make(key, key ? UI_BOX_FLAG_CLICKABLE : 0);
    if (!box) return false;
    box->size[UI_AXIS_X] = UI_FIXED(YMIN(sizes->icon_button_size, sizes->control_height));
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
    const b8 is_clicked = editor_icon_button(key, UI_ICON_ROTATE_CCW, "Back to the default");
    if (used.has_names_at_field) editor_quiet_style(ui_last_box());
    return is_clicked;
}

UI_BOX* editor_name_label(const char* text) {
    UI_BOX* box = ui_label(text);
    if (!box) return 0;
    box->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 8.0f);
    box->style.text_max_lines = 1;
    return box;
}

void editor_property_name_style(UI_BOX* box) {
    if (box && used.has_names_at_field) box->style.text_align = UI_TEXT_ALIGN_END;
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
