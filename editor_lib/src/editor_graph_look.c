#include "editor_graph_look.h"
#include "editor_theme.h"

#include <ui/ui_graph.h>

#ifdef YUI_YWMAA
#include <core/engine.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#define RGB(hex) {{{((hex) >> 16 & 255) / 255.0f, ((hex) >> 8 & 255) / 255.0f, ((hex) & 255) / 255.0f, 1.0f}}}
#define STYLE_COUNT 3

static u32 style_get(void) {
    const u32 style = ui_theme_get()->graph_style;
    return style < STYLE_COUNT ? style : UI_GRAPH_STYLE_BLENDER;
}

//START Nodes
static const Color node_colors[STYLE_COUNT][EDITOR_GRAPH_NODE_COUNT] = {
    // The nodeclass colors of Blender 5.3's dark theme (userdef_default_theme.c).
    [UI_GRAPH_STYLE_BLENDER] = {
        [EDITOR_GRAPH_NODE_EVENT] = RGB(0x82354C),          // input
        [EDITOR_GRAPH_NODE_BRANCH] = RGB(0x412B51),         // filter
        [EDITOR_GRAPH_NODE_LOOP] = RGB(0x412B51),
        [EDITOR_GRAPH_NODE_RETURN] = RGB(0x3E232A),         // output
        [EDITOR_GRAPH_NODE_CALL] = RGB(0x1D725E),           // geometry
        [EDITOR_GRAPH_NODE_PURE_CALL] = RGB(0x246283),      // converter
        [EDITOR_GRAPH_NODE_SET_VARIABLE] = RGB(0x1D2546),   // attribute
        [EDITOR_GRAPH_NODE_GET_VARIABLE] = RGB(0x82354C),
        [EDITOR_GRAPH_NODE_CONSTANT] = RGB(0x82354C),
        [EDITOR_GRAPH_NODE_MATH] = RGB(0x246283),
        [EDITOR_GRAPH_NODE_VECTOR] = RGB(0x3C3C83),         // vector
        [EDITOR_GRAPH_NODE_CODE] = RGB(0x203C3C),           // script
        [EDITOR_GRAPH_NODE_CLIP] = RGB(0x82354C),
        [EDITOR_GRAPH_NODE_BLEND_1D] = RGB(0x246283),
        [EDITOR_GRAPH_NODE_BLEND_2D] = RGB(0x3C3C83),
        [EDITOR_GRAPH_NODE_LAYERED] = RGB(0x6E6E23),        // color, which mixes
        [EDITOR_GRAPH_NODE_ADDITIVE] = RGB(0x6E6E23),
        [EDITOR_GRAPH_NODE_SLOT] = RGB(0x79461D),           // texture
        [EDITOR_GRAPH_NODE_STATE_MACHINE] = RGB(0x374725),  // group
        [EDITOR_GRAPH_NODE_OUTPUT] = RGB(0x3E232A),
        [EDITOR_GRAPH_NODE_STATE] = RGB(0x303030),          // layout
        [EDITOR_GRAPH_NODE_ANY_STATE] = RGB(0x203C3C),
    },
    // What is seen of them in Unreal 5, at the left of a header: a texture makes the title colors of its settings darker.
    [UI_GRAPH_STYLE_UNREAL] = {
        [EDITOR_GRAPH_NODE_EVENT] = RGB(0x8C1A1C),
        [EDITOR_GRAPH_NODE_BRANCH] = RGB(0x7C7C7C),  // macros and flow control
        [EDITOR_GRAPH_NODE_LOOP] = RGB(0x7C7C7C),
        [EDITOR_GRAPH_NODE_RETURN] = RGB(0x6C2487),  // the ends of a function
        [EDITOR_GRAPH_NODE_CALL] = RGB(0x4C7B98),
        [EDITOR_GRAPH_NODE_PURE_CALL] = RGB(0x5E8257),
        [EDITOR_GRAPH_NODE_SET_VARIABLE] = RGB(0x21706E),
        [EDITOR_GRAPH_NODE_GET_VARIABLE] = RGB(0x5E8257),
        [EDITOR_GRAPH_NODE_CONSTANT] = RGB(0x5E8257),
        [EDITOR_GRAPH_NODE_MATH] = RGB(0x5E8257),
        [EDITOR_GRAPH_NODE_VECTOR] = RGB(0x1F4E96),  // structures
        [EDITOR_GRAPH_NODE_CODE] = RGB(0x8A6424),
        [EDITOR_GRAPH_NODE_CLIP] = RGB(0xA0322C),
        [EDITOR_GRAPH_NODE_BLEND_1D] = RGB(0xB4702A),
        [EDITOR_GRAPH_NODE_BLEND_2D] = RGB(0xB4702A),
        [EDITOR_GRAPH_NODE_LAYERED] = RGB(0x3F6C9C),
        [EDITOR_GRAPH_NODE_ADDITIVE] = RGB(0x3F6C9C),
        [EDITOR_GRAPH_NODE_SLOT] = RGB(0x5B5B94),
        [EDITOR_GRAPH_NODE_STATE_MACHINE] = RGB(0x7C7C7C),
        [EDITOR_GRAPH_NODE_OUTPUT] = RGB(0x7C7C7C),
        [EDITOR_GRAPH_NODE_STATE] = RGB(0x5C5C5C),
        [EDITOR_GRAPH_NODE_ANY_STATE] = RGB(0x46707C),
    },
    // The category colors of Godot 4.8 for its visual shaders (editors/visual_editors). Its AnimationTree has none.
    [UI_GRAPH_STYLE_GODOT] = {
        [EDITOR_GRAPH_NODE_EVENT] = RGB(0x803334),         // input
        [EDITOR_GRAPH_NODE_BRANCH] = RGB(0x35854C),        // conditional
        [EDITOR_GRAPH_NODE_LOOP] = RGB(0x35854C),
        [EDITOR_GRAPH_NODE_RETURN] = RGB(0x421A26),        // output
        [EDITOR_GRAPH_NODE_CALL] = RGB(0x195C4B),          // special
        [EDITOR_GRAPH_NODE_PURE_CALL] = RGB(0x333333),     // utility
        [EDITOR_GRAPH_NODE_SET_VARIABLE] = RGB(0x804D80),  // transform
        [EDITOR_GRAPH_NODE_GET_VARIABLE] = RGB(0x804D80),
        [EDITOR_GRAPH_NODE_CONSTANT] = RGB(0x1A8099),      // scalar
        [EDITOR_GRAPH_NODE_MATH] = RGB(0x1A8099),
        [EDITOR_GRAPH_NODE_VECTOR] = RGB(0x333380),        // vector
        [EDITOR_GRAPH_NODE_CODE] = RGB(0x804D1A),          // textures
    },
};

static const char* const node_icons[EDITOR_GRAPH_NODE_COUNT] = {
    [EDITOR_GRAPH_NODE_EVENT] = UI_ICON_ZAP,
    [EDITOR_GRAPH_NODE_BRANCH] = UI_ICON_SPLIT,
    [EDITOR_GRAPH_NODE_LOOP] = UI_ICON_REPEAT,
    [EDITOR_GRAPH_NODE_RETURN] = UI_ICON_LOG_OUT,
    [EDITOR_GRAPH_NODE_CALL] = UI_ICON_SQUARE_FUNCTION,
    [EDITOR_GRAPH_NODE_PURE_CALL] = UI_ICON_SQUARE_FUNCTION,
    [EDITOR_GRAPH_NODE_SET_VARIABLE] = UI_ICON_PENCIL,
    [EDITOR_GRAPH_NODE_GET_VARIABLE] = UI_ICON_VARIABLE,
    [EDITOR_GRAPH_NODE_CONSTANT] = UI_ICON_HASH,
    [EDITOR_GRAPH_NODE_MATH] = UI_ICON_CALCULATOR,
    [EDITOR_GRAPH_NODE_VECTOR] = UI_ICON_MOVE_3D,
    [EDITOR_GRAPH_NODE_CODE] = UI_ICON_BRACES,
    [EDITOR_GRAPH_NODE_CLIP] = UI_ICON_FILM,
    [EDITOR_GRAPH_NODE_BLEND_1D] = UI_ICON_SPLINE,
    [EDITOR_GRAPH_NODE_BLEND_2D] = UI_ICON_GRID_2X2,
    [EDITOR_GRAPH_NODE_LAYERED] = UI_ICON_LAYERS,
    [EDITOR_GRAPH_NODE_ADDITIVE] = UI_ICON_CIRCLE_PLUS,
    [EDITOR_GRAPH_NODE_SLOT] = UI_ICON_PLUG,
    [EDITOR_GRAPH_NODE_STATE_MACHINE] = UI_ICON_WORKFLOW,
    [EDITOR_GRAPH_NODE_OUTPUT] = UI_ICON_PERSON_STANDING,
    [EDITOR_GRAPH_NODE_STATE] = UI_ICON_CIRCLE_DOT,
    [EDITOR_GRAPH_NODE_ANY_STATE] = UI_ICON_ASTERISK,
};

Color editor_graph_node_color(E_EDITOR_GRAPH_NODE kind) {
    return (u32)kind < EDITOR_GRAPH_NODE_COUNT ? node_colors[style_get()][kind] : (Color){0};
}

const char* editor_graph_node_icon(E_EDITOR_GRAPH_NODE kind) {
    return (u32)kind < EDITOR_GRAPH_NODE_COUNT ? node_icons[kind] : 0;
}

// Bright colors can't be seen on a light graph.
static b8 is_light_graph(void) {
    const Color back = ui_theme_get()->graph_background;
    return back.r + back.g + back.b > 1.5f;
}

Color editor_graph_entry_color(void) {
    if (is_light_graph()) return (Color)RGB(0x2A8F45);
    static const Color colors[STYLE_COUNT] = {[UI_GRAPH_STYLE_BLENDER] = RGB(0x8BDC00), [UI_GRAPH_STYLE_UNREAL] = RGB(0x6FC24A), [UI_GRAPH_STYLE_GODOT] = RGB(0x94F59E)};
    return colors[style_get()];
}

Color editor_graph_playing_color(void) {
    if (is_light_graph()) return (Color)RGB(0xC96A00);
    static const Color colors[STYLE_COUNT] = {[UI_GRAPH_STYLE_BLENDER] = RGB(0x71A8FF), [UI_GRAPH_STYLE_UNREAL] = RGB(0xFF8A1F), [UI_GRAPH_STYLE_GODOT] = RGB(0xFFDE66)};
    return colors[style_get()];
}
//END Nodes

Color editor_graph_pin_color(E_EDITOR_GRAPH_PIN kind) {
    static const Color colors[STYLE_COUNT][EDITOR_GRAPH_PIN_COUNT] = {
        // std_node_socket_colors. What runs is as its collections, a pose as its geometry.
        [UI_GRAPH_STYLE_BLENDER] = {
            [EDITOR_GRAPH_PIN_FLOW] = RGB(0xF5F5F5), [EDITOR_GRAPH_PIN_BOOL] = RGB(0xCCA6D6), [EDITOR_GRAPH_PIN_INT] = RGB(0x598C5C), [EDITOR_GRAPH_PIN_FLOAT] = RGB(0xA1A1A1),
            [EDITOR_GRAPH_PIN_VECTOR] = RGB(0x6363C7), [EDITOR_GRAPH_PIN_COLOR] = RGB(0xC7C729), [EDITOR_GRAPH_PIN_STRING] = RGB(0x70B3FF), [EDITOR_GRAPH_PIN_ENTITY] = RGB(0xED9E5C),
            [EDITOR_GRAPH_PIN_NAME] = RGB(0x5C789C), [EDITOR_GRAPH_PIN_ANY] = RGB(0x7D7D3B), [EDITOR_GRAPH_PIN_POSE] = RGB(0x00D6A3)},
        // The defaults of GraphEditorSettings, converted from linear light.
        [UI_GRAPH_STYLE_UNREAL] = {
            [EDITOR_GRAPH_PIN_FLOW] = RGB(0xFFFFFF), [EDITOR_GRAPH_PIN_BOOL] = RGB(0x950000), [EDITOR_GRAPH_PIN_INT] = RGB(0x1FE3AF), [EDITOR_GRAPH_PIN_FLOAT] = RGB(0x38D500),
            [EDITOR_GRAPH_PIN_VECTOR] = RGB(0xFFCA23), [EDITOR_GRAPH_PIN_COLOR] = RGB(0x0059CB), [EDITOR_GRAPH_PIN_STRING] = RGB(0xFF00D4), [EDITOR_GRAPH_PIN_ENTITY] = RGB(0x00AAF5),
            [EDITOR_GRAPH_PIN_NAME] = RGB(0xCC83FF), [EDITOR_GRAPH_PIN_ANY] = RGB(0xA5A5A5), [EDITOR_GRAPH_PIN_POSE] = RGB(0xFFFFFF)},
        // The connection colors of its visual shaders. A pose has the color of its text, as in the AnimationTree.
        [UI_GRAPH_STYLE_GODOT] = {
            [EDITOR_GRAPH_PIN_FLOW] = RGB(0xE0E0E0), [EDITOR_GRAPH_PIN_BOOL] = RGB(0x3E9C59), [EDITOR_GRAPH_PIN_INT] = RGB(0x6B9AA8), [EDITOR_GRAPH_PIN_FLOAT] = RGB(0x8C8C8C),
            [EDITOR_GRAPH_PIN_VECTOR] = RGB(0x5650B5), [EDITOR_GRAPH_PIN_COLOR] = RGB(0xB3A625), [EDITOR_GRAPH_PIN_STRING] = RGB(0xA86623), [EDITOR_GRAPH_PIN_ENTITY] = RGB(0xB55BA3),
            [EDITOR_GRAPH_PIN_NAME] = RGB(0xC98A45), [EDITOR_GRAPH_PIN_ANY] = RGB(0xA0A0A0), [EDITOR_GRAPH_PIN_POSE] = RGB(0xCACACA)},
    };
    if ((u32)kind >= EDITOR_GRAPH_PIN_COUNT) return (Color){0};
    Color color = colors[style_get()][kind];
    // Nearly white ones can't be seen on a light graph.
    if (is_light_graph() && color.r + color.g + color.b > 2.1f) color = (Color)RGB(0x3A3F47);
    return color;
}

b8 editor_graph_menu_has_icons(void) {
    return style_get() != UI_GRAPH_STYLE_BLENDER;
}

// Text that is too small to be read is left out, in its place.
static f32 text_size(f32 size, Color* color) {
    if (ui_graph_text_is_hidden(size)) color->a = 0.0f;
    return size < 1.0f ? 1.0f : size;
}

b8 editor_graph_show_all_poll(const UI_BOX* graph, b8* is_wanted, Vector2* size) {
    if (!*is_wanted) return false;
    engine_request_redraw();
    if (graph->rect.w <= 1.0f || graph->rect.h <= 1.0f) return false;
    if (size->x == graph->rect.w && size->y == graph->rect.h) {
        *is_wanted = false;
        *size = (Vector2){0};
    } else {
        *size = (Vector2){{{graph->rect.w, graph->rect.h}}};
    }
    return true;
}

b8 editor_graph_arrange_ask(b8* is_asking, b8 has_reroutes) {
    b8 is_open = true;
    if (!*is_asking) return false;
    ui_root_scope_begin();  // over what floats in the pane
    if (!ui_modal_begin_key("##graph_arrange", "Arrange all nodes?", &is_open)) {
        ui_root_scope_end();
        return false;
    }
    ui_paragraph(has_reroutes ? "The places you gave the nodes are lost, and the reroutes of the wires are removed. Undo brings them back." : "The places you gave the nodes are lost. Undo brings them back.");
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel");
    const b8 arranges = ui_button(UI_ICON_NETWORK " Arrange");
    ui_row_end();
    if ((cancels || arranges) && is_open) ui_popup_close();
    ui_modal_end();
    ui_root_scope_end();
    if (cancels || arranges || !is_open) *is_asking = false;
    return arranges;
}

void editor_graph_text_style(f32 zoom, b8 is_touch) {
    UI_BOX* box = ui_last_box();
    if (!box) return;
    box->style.font_size = text_size((is_touch ? 14.0f : 12.0f) * zoom, &box->style.text_color);
    if (box->role != UI_ROLE_BUTTON || is_touch) return;
    box->size[UI_AXIS_Y] = UI_FIXED(20.0f * zoom);
    const f32 above = (20.0f * zoom - box->style.font_size * 1.36f) * 0.5f;
    box->layout.padding = (UI_EDGES){0.0f, above > 0.0f ? above : 0.0f, 0.0f, 0.0f};
    box->style.text_align = UI_TEXT_ALIGN_CENTER;
    if (ui_theme_get()->corner_radius > 0.0f) box->style.corner_radius = 3.0f * zoom;
}

void editor_graph_field_style(f32 zoom, b8 is_touch) {
    UI_BOX* box = ui_last_box();
    if (!box) return;
    const UI_THEME* theme = ui_theme_get();
    const u32 style = style_get();
    const f32 height = style == UI_GRAPH_STYLE_GODOT ? 24.0f : 18.0f;
    const f32 touch_size = ui_graph_touch_size(zoom);
    const f32 font = is_touch ? 13.0f * touch_size / 44.0f : (style == UI_GRAPH_STYLE_GODOT ? 13.0f : 12.0f) * zoom;
    box->size[UI_AXIS_Y] = UI_FIXED(is_touch ? touch_size : height * zoom);
    box->style.font_size = text_size(font, &box->style.text_color);
    box->layout.padding = (UI_EDGES){5.0f * zoom, 0.0f, 5.0f * zoom, 0.0f};
    if (theme->corner_radius > 0.0f) box->style.corner_radius = 3.0f * zoom;
    const b8 has_focus = ui_focus_get() == box->id;
    if (style == UI_GRAPH_STYLE_BLENDER) {
        // ui_graph has a field around it, with its name.
        box->style.background = has_focus ? theme->input : (Color){0};
        box->style.border_width = has_focus ? box->style.border_width : 0.0f;
        box->style.text_align = UI_TEXT_ALIGN_END;
    } else if (style == UI_GRAPH_STYLE_UNREAL && !has_focus) {
        box->style.background.a = 0.0f;
        box->style.border_color = theme->text;
        box->style.border_color.a = 0.65f;
        box->style.border_width = 1.0f;
        if (theme->corner_radius > 0.0f) box->style.corner_radius = 2.0f * zoom;
    }
}

#endif
