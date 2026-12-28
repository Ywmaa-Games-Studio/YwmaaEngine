#include <defines.h>
#ifdef YUI_YWMAA
#include "game_editor_mockup.h"
#include "game_system.h"

#include <core/ystring.h>
#include <input/input.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

typedef enum MOCKUP_PANE {
    PANE_LAYERS,
    PANE_CURVE,
    PANE_PAINT,
    PANE_GRAPH,
    PANE_ASSETS,
    PANE_NOTES,
    PANE_COUNT
} MOCKUP_PANE;
static const char* const g_pane_titles[PANE_COUNT] = {"Layers", "Curve Editor", "Paint Canvas", "Node Graph", "Assets", "Notes"};

#define DRAG_TYPE_LAYER 0x4C415952u

// Matches ui_graph.c row layout metrics so wires stay locked to sockets on the same frame.
#define MOCKUP_HEADER_H 26.0f
#define MOCKUP_BODY_PAD_TOP 4.0f
#define MOCKUP_ROW_H 22.0f

typedef struct MOCKUP_SOCKET_DEF {
    u32 id;
    b8 is_output;
    E_UI_SOCKET_TYPE type;
    const char* label;
} MOCKUP_SOCKET_DEF;

typedef struct MOCKUP_NODE_DESC {
    const char* title;
    Color header_color;
    f32 width;
    u32 socket_count;
    const MOCKUP_SOCKET_DEF* sockets;
} MOCKUP_NODE_DESC;

static const MOCKUP_SOCKET_DEF g_node0_socks[] = {
    {0, true, UI_SOCKET_VECTOR, "Generated"},
    {1, true, UI_SOCKET_VECTOR, "UV"},
};
static const MOCKUP_SOCKET_DEF g_node1_socks[] = {
    {0, true, UI_SOCKET_FLOAT, "Fac"},
    {1, true, UI_SOCKET_COLOR, "Color"},
    {0, false, UI_SOCKET_VECTOR, "Vector"},
    {1, false, UI_SOCKET_FLOAT, "Scale"},
};
static const MOCKUP_SOCKET_DEF g_node2_socks[] = {
    {0, true, UI_SOCKET_COLOR, "Color"},
    {1, true, UI_SOCKET_FLOAT, "Alpha"},
    {0, false, UI_SOCKET_FLOAT, "Fac"},
};
static const MOCKUP_SOCKET_DEF g_node3_socks[] = {
    {0, true, UI_SOCKET_COLOR, "Result"},
    {0, false, UI_SOCKET_FLOAT, "Factor"},
    {1, false, UI_SOCKET_COLOR, "A"},
    {2, false, UI_SOCKET_COLOR, "B"},
};
static const MOCKUP_SOCKET_DEF g_node4_socks[] = {
    {0, true, UI_SOCKET_SHADER, "BSDF"},
    {0, false, UI_SOCKET_COLOR, "Base Color"},
    {1, false, UI_SOCKET_FLOAT, "Roughness"},
    {2, false, UI_SOCKET_FLOAT, "Metallic"},
};
static const MOCKUP_SOCKET_DEF g_node5_socks[] = {
    {0, false, UI_SOCKET_SHADER, "Surface"},
    {1, false, UI_SOCKET_SHADER, "Volume"},
};
static const MOCKUP_SOCKET_DEF g_generic_socks[] = {
    {0, true, UI_SOCKET_FLOAT, "Value"},
    {0, false, UI_SOCKET_FLOAT, "A"},
};

static const MOCKUP_NODE_DESC g_shader_nodes[6] = {
    {"Texture Coordinate", {{{0.56f, 0.21f, 0.26f, 1.0f}}}, 165.0f, 2, g_node0_socks},
    {"Noise Texture",      {{{0.60f, 0.34f, 0.12f, 1.0f}}}, 155.0f, 4, g_node1_socks},
    {"ColorRamp",          {{{0.18f, 0.36f, 0.56f, 1.0f}}}, 145.0f, 3, g_node2_socks},
    {"Mix Color",          {{{0.48f, 0.40f, 0.12f, 1.0f}}}, 140.0f, 4, g_node3_socks},
    {"Principled BSDF",    {{{0.22f, 0.48f, 0.28f, 1.0f}}}, 175.0f, 4, g_node4_socks},
    {"Material Output",    {{{0.50f, 0.18f, 0.18f, 1.0f}}}, 150.0f, 2, g_node5_socks},
};

static const MOCKUP_NODE_DESC* node_desc_get(u32 node_id) {
    if (node_id < 6) return &g_shader_nodes[node_id];
    static const MOCKUP_NODE_DESC generic_desc = {
        "Math",
        {{{0.22f, 0.38f, 0.52f, 1.0f}}},
        130.0f,
        2,
        g_generic_socks,
    };
    return &generic_desc;
}

static b8 socket_anchor_world(const EDITOR_MOCKUP_STATE* state, u32 node_id, u32 socket_id, b8 is_output, Vector2* out_pos, E_UI_SOCKET_TYPE* out_type) {
    if (node_id >= MOCKUP_NODE_COUNT) return false;
    const MOCKUP_NODE_DESC* desc = node_desc_get(node_id);
    u32 row_idx = 0;
    b8 found = false;
    E_UI_SOCKET_TYPE stype = UI_SOCKET_FLOAT;
    for (u32 i = 0; i < desc->socket_count; ++i) {
        if (desc->sockets[i].id == socket_id && desc->sockets[i].is_output == is_output) {
            row_idx = i;
            stype = desc->sockets[i].type;
            found = true;
            break;
        }
    }
    if (!found) return false;
    f32 x = state->node_pos[node_id].x + (is_output ? desc->width : 0.0f);
    f32 y = state->node_collapsed[node_id]
                ? (state->node_pos[node_id].y + MOCKUP_HEADER_H * 0.5f)
                : (state->node_pos[node_id].y + MOCKUP_HEADER_H + MOCKUP_BODY_PAD_TOP + ((f32)row_idx + 0.5f) * MOCKUP_ROW_H);
    if (out_pos) *out_pos = (Vector2){{{x, y}}};
    if (out_type) *out_type = stype;
    return true;
}

static b8 is_socket_linked(const EDITOR_MOCKUP_STATE* state, u32 node_id, u32 socket_id, b8 is_output) {
    for (u32 i = 0; i < state->link_count; ++i) {
        if (is_output && state->links[i].from_node == node_id && state->links[i].from_socket == socket_id) return true;
        if (!is_output && state->links[i].to_node == node_id && state->links[i].to_socket == socket_id) return true;
    }
    return false;
}

static void link_add(EDITOR_MOCKUP_STATE* state, u32 from_node, u32 from_sock, u32 to_node, u32 to_sock) {
    // Blender rule: one incoming link per input socket (replace existing if present).
    for (u32 i = 0; i < state->link_count; ++i) {
        if (state->links[i].to_node == to_node && state->links[i].to_socket == to_sock) {
            state->links[i].from_node = from_node;
            state->links[i].from_socket = from_sock;
            return;
        }
    }
    if (state->link_count < MOCKUP_MAX_LINKS) {
        state->links[state->link_count++] = (MOCKUP_NODE_LINK){from_node, from_sock, to_node, to_sock};
    }
}

static void link_remove_input(EDITOR_MOCKUP_STATE* state, u32 to_node, u32 to_sock) {
    for (u32 i = 0; i < state->link_count; ++i) {
        if (state->links[i].to_node == to_node && state->links[i].to_socket == to_sock) {
            state->links[i] = state->links[--state->link_count];
            return;
        }
    }
}

static void layout_reset(EDITOR_MOCKUP_STATE* state) {
    ui_dock_init(&state->dock);
    u32 left = 0, right = 0, left_top = 0, left_bot = 0, right_top = 0, right_bot = 0;
    ui_dock_split(&state->dock, state->dock.root, UI_AXIS_X, 0.28f, &left, &right);
    ui_dock_split(&state->dock, left, UI_AXIS_Y, 0.55f, &left_top, &left_bot);
    ui_dock_split(&state->dock, right, UI_AXIS_Y, 0.42f, &right_top, &right_bot);
    ui_dock_add_tab(&state->dock, left_top, PANE_LAYERS);
    ui_dock_add_tab(&state->dock, left_bot, PANE_CURVE);
    ui_dock_add_tab(&state->dock, left_bot, PANE_NOTES);
    ui_dock_add_tab(&state->dock, right_top, PANE_PAINT);
    ui_dock_add_tab(&state->dock, right_bot, PANE_GRAPH);
    ui_dock_add_tab(&state->dock, right_bot, PANE_ASSETS);
}

static void mockup_init(EDITOR_MOCKUP_STATE* state) {
    layout_reset(state);
    for (u32 i = 0; i < MOCKUP_LAYER_COUNT; ++i) state->layer_order[i] = i;
    state->curve_pts[0] = (Vector2){{{0.08f, 0.85f}}};
    state->curve_pts[1] = (Vector2){{{0.35f, 0.15f}}};
    state->curve_pts[2] = (Vector2){{{0.65f, 0.85f}}};
    state->curve_pts[3] = (Vector2){{{0.92f, 0.15f}}};
    state->curve_drag_pt = -1;

    state->brush_color = (Color){{{0.96f, 0.54f, 0.28f, 0.95f}}};
    state->color_picker_open = false;
    state->color_picker_pos = (Vector2){{{760.0f, 90.0f}}};
    ui_color_picker_init(&state->color_picker, state->brush_color);

    ui_graph_init(&state->graph);
    state->node_selected[4] = true;  // Principled BSDF selected by default

    // Main Blender shader chain (nodes 0..5).
    state->node_pos[0] = (Vector2){{{20.0f,  40.0f}}};
    state->node_pos[1] = (Vector2){{{215.0f, 25.0f}}};
    state->node_pos[2] = (Vector2){{{400.0f, 25.0f}}};
    state->node_pos[3] = (Vector2){{{240.0f, 165.0f}}};
    state->node_pos[4] = (Vector2){{{575.0f, 40.0f}}};
    state->node_pos[5] = (Vector2){{{785.0f, 55.0f}}};

    link_add(state, 0, 1, 1, 0);  // TexCoord.UV -> Noise.Vector
    link_add(state, 1, 0, 2, 0);  // Noise.Fac -> ColorRamp.Fac
    link_add(state, 1, 1, 3, 1);  // Noise.Color -> Mix.A
    link_add(state, 2, 0, 4, 0);  // ColorRamp.Color -> Principled.Base Color
    link_add(state, 4, 0, 5, 0);  // Principled.BSDF -> Output.Surface

    // Nodes 6..199: tiled math nodes for culling stress test.
    const u32 cols = 20;
    for (u32 i = 6; i < MOCKUP_NODE_COUNT; ++i) {
        u32 idx = i - 6;
        u32 col = idx % cols;
        u32 row = idx / cols;
        state->node_pos[i] = (Vector2){{{(f32)col * 170.0f + 20.0f, (f32)row * 100.0f + 320.0f}}};
        if (col + 1 < cols && i + 1 < MOCKUP_NODE_COUNT) {
            link_add(state, i, 0, i + 1, 0);
        }
    }

    state->initialized = true;
}

static void layer_move(EDITOR_MOCKUP_STATE* state, u32 from, u32 to) {
    u32 moved = state->layer_order[from];
    for (u32 k = from; k < to; ++k) state->layer_order[k] = state->layer_order[k + 1];
    for (u32 k = from; k > to; --k) state->layer_order[k] = state->layer_order[k - 1];
    state->layer_order[to] = moved;
}

static void draw_layers_pane(EDITOR_MOCKUP_STATE* state) {
    u32 move_from = 0, move_to = 0;  // done after the list is built
    UI_VLIST_RANGE range = ui_vlist_begin("layers_vlist", MOCKUP_LAYER_COUNT, 24.0f, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        u32 layer_id = state->layer_order[i];
        ui_push_id_u64(layer_id);
        char label[64];
        string_format(label, state->layer_hidden[layer_id] ? "Layer %u (hidden)" : "Layer %u", layer_id);
        UI_BOX* row = ui_box_make("##layer_row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (row) {
            UI_SIGNAL sig = ui_box_signal(row);
            row->role = UI_ROLE_BUTTON;
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(24.0f);
            row->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
            const UI_THEME* t = ui_theme_get();
            row->style.background = state->selected_layer == layer_id ? ui_selected_background() : (sig.hovered ? t->button_hot : t->button);
            row->style.text_color = t->button_text;
            row->style.font_size = 13.0f;
            ui_box_text_set(row, label);
            if (sig.clicked || sig.right_clicked) state->selected_layer = layer_id;
            if (sig.double_clicked) state->layer_hidden[layer_id] = !state->layer_hidden[layer_id];
            ui_drag_source(row, DRAG_TYPE_LAYER, i, label);
            u64 src_idx = 0;
            if (ui_drop_target(row, DRAG_TYPE_LAYER, &src_idx) && src_idx < MOCKUP_LAYER_COUNT && src_idx != i) {
                move_from = (u32)src_idx;
                move_to = i;
            }
            if (ui_context_menu_begin("##layer_menu", row)) {
                if (ui_menu_item(state->layer_hidden[layer_id] ? "Show" : "Hide")) state->layer_hidden[layer_id] = !state->layer_hidden[layer_id];
                if (ui_menu_item("Move to top")) move_from = i, move_to = 0;
                if (ui_menu_item("Move to bottom")) move_from = i, move_to = MOCKUP_LAYER_COUNT - 1;
                ui_menu_end();
            }
        }
        ui_pop_id();
    }
    ui_vlist_end();
    if (move_from != move_to) layer_move(state, move_from, move_to);
}

static void draw_curve_pane(EDITOR_MOCKUP_STATE* state) {
    f32 w = 240.0f, h = 150.0f;
    UI_PAINT_LIST* paint = ui_paint_list_begin(32);
    Color grid = {{{1.0f, 1.0f, 1.0f, 0.12f}}};
    Color handle_line = {{{0.6f, 0.7f, 0.9f, 0.5f}}};
    Color curve_col = {{{0.36f, 0.68f, 1.0f, 1.0f}}};
    Color pt_col = {{{0.98f, 0.98f, 1.0f, 1.0f}}};
    for (u32 g = 1; g < 4; ++g) {
        f32 t = (f32)g * 0.25f;
        ui_paint_line(paint, t * w, 0, t * w, h, 1.0f, grid);
        ui_paint_line(paint, 0, t * h, w, t * h, 1.0f, grid);
    }
    Vector2 p[4];
    for (u32 i = 0; i < 4; ++i) p[i] = (Vector2){{{state->curve_pts[i].x * w, state->curve_pts[i].y * h}}};
    ui_paint_line(paint, p[0].x, p[0].y, p[1].x, p[1].y, 1.0f, handle_line);
    ui_paint_line(paint, p[2].x, p[2].y, p[3].x, p[3].y, 1.0f, handle_line);
    ui_paint_bezier(paint, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y, p[3].x, p[3].y, 2.5f, curve_col);
    for (u32 i = 0; i < 4; ++i) ui_paint_circle(paint, p[i].x, p[i].y, 5.0f, pt_col);

    UI_BOX* canvas = ui_custom_canvas("curve_editor", "Curve Editor", w, h, paint);
    Vector2 lp;
    b8 down = false, pressed = false, released = false;
    if (ui_custom_pointer(canvas, &lp, &down, &pressed, &released)) {
        if (pressed) {
            for (u32 i = 0; i < 4; ++i) {
                f32 dx = lp.x - p[i].x, dy = lp.y - p[i].y;
                if (dx * dx + dy * dy <= 144.0f) {
                    state->curve_drag_pt = (i32)i;
                    ui_edit_begin(canvas->id);
                    break;
                }
            }
        }
        if (down && state->curve_drag_pt >= 0 && state->curve_drag_pt < 4) {
            f32 nx = lp.x / w, ny = lp.y / h;
            state->curve_pts[state->curve_drag_pt].x = nx < 0.0f ? 0.0f : (nx > 1.0f ? 1.0f : nx);
            state->curve_pts[state->curve_drag_pt].y = ny < 0.0f ? 0.0f : (ny > 1.0f ? 1.0f : ny);
        }
        if (released && state->curve_drag_pt >= 0) {
            state->curve_drag_pt = -1;
            ui_edit_commit(canvas->id);
        }
    }
}

static void stroke_add(EDITOR_MOCKUP_STATE* state, Vector2 to, f32 pressure, b8 is_eraser) {
    const f32 x = to.x - state->paint_last.x, y = to.y - state->paint_last.y;
    if (x * x + y * y < 2.0f || state->stroke_count >= MOCKUP_MAX_STROKES) return;
    state->strokes[state->stroke_count++] =
        (MOCKUP_STROKE_SEG){state->paint_last, to, (is_eraser ? 8.0f : 1.0f) + pressure * 8.0f, is_eraser ? ui_theme_get()->input : state->brush_color};
    state->paint_last = to;
}

static void draw_paint_pane(EDITOR_MOCKUP_STATE* state) {
    ui_row_begin("paint_bar");
    if (ui_button("Clear##paint_clear")) state->stroke_count = 0;
    UI_BOX* swatch = ui_box_make("##brush_swatch", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (swatch) {
        UI_SIGNAL sig = ui_box_signal(swatch);
        swatch->role = UI_ROLE_BUTTON;
        swatch->aria_label = "Brush color";
        swatch->size[UI_AXIS_X] = UI_FIXED(28.0f);
        swatch->size[UI_AXIS_Y] = UI_FIXED(22.0f);
        swatch->style.background = state->brush_color;
        swatch->style.border_color = sig.hovered ? ui_theme_get()->accent : ui_theme_get()->panel_border;
        swatch->style.border_width = sig.hovered ? 2.0f : 1.0f;
        swatch->style.corner_radius = 4.0f;
        if (sig.clicked) state->color_picker_open = !state->color_picker_open;
    }
    if (ui_button(state->color_picker_open ? "Hide Picker##paint_cp" : "Color Picker##paint_cp")) {
        state->color_picker_open = !state->color_picker_open;
    }
    char info[64];
    string_format(info, "Strokes: %u", state->stroke_count);
    ui_label(info);
    if (state->pen.is_pen) {
        const INPUT_PEN_SAMPLE* pen = &state->pen;
        string_format(info, "%s %s %.2f, tilt %.0f %.0f", pen->is_eraser ? "Eraser" : "Pen", pen->is_down ? "down" : "up", pen->pressure, pen->tilt.x, pen->tilt.y);
        ui_label(info);
    }
    ui_row_end();

    UI_PAINT_LIST* paint = ui_paint_list_begin(state->stroke_count + 4);
    for (u32 i = 0; i < state->stroke_count; ++i) {
        const MOCKUP_STROKE_SEG* seg = &state->strokes[i];
        ui_paint_line(paint, seg->a.x, seg->a.y, seg->b.x, seg->b.y, seg->radius * 2.0f, seg->color);
    }

    UI_BOX* canvas = ui_custom_canvas("paint_canvas", "Painting Viewport", 0.0f, 0.0f, paint);
    if (canvas) canvas->size[UI_AXIS_Y] = UI_GROW(1);

    // Every sample since the last frame has its own place and pressure. Without a pen they come from the mouse.
    INPUT_PEN_SAMPLE samples[INPUT_MAX_PEN_SAMPLES];
    const u32 sample_count = input_pen_samples_get(samples, INPUT_MAX_PEN_SAMPLES);
    if (sample_count) state->pen = samples[sample_count - 1];

    Vector2 pointer;
    b8 down = false, pressed = false, released = false;
    if (ui_custom_pointer(canvas, &pointer, &down, &pressed, &released)) {
        if (pressed) {
            state->painting = true;
            state->paint_last = pointer;
        }
        // Samples are in the window's pixels. The last one is where the pointer is.
        b8 is_first = pressed;
        for (u32 i = 0; i < sample_count && state->painting; ++i) {
            const INPUT_PEN_SAMPLE* sample = &samples[i];
            if (!sample->is_down) continue;
            const f32 scale = ui_system_scale_get();
            const Vector2 at = {{{pointer.x + (sample->position.x - state->pen.position.x) / scale, pointer.y + (sample->position.y - state->pen.position.y) / scale}}};
            if (is_first) state->paint_last = at;
            is_first = false;
            stroke_add(state, at, sample->pressure, sample->is_eraser);
        }
        if (!sample_count && down && state->painting) stroke_add(state, pointer, 1.0f, false);
        if (released || !down) state->painting = false;
    }
}

// A deleted math node is where the pointer is, and is the only selected one. False if none was deleted.
static b8 node_bring_back(EDITOR_MOCKUP_STATE* state) {
    for (u32 i = 6; i < MOCKUP_NODE_COUNT; ++i) {
        if (!state->node_is_gone[i]) continue;
        for (u32 n = 0; n < MOCKUP_NODE_COUNT; ++n) state->node_selected[n] = n == i;
        state->node_is_gone[i] = false;
        state->node_pos[i] = ui_graph_pointer_world(&state->graph);
        return true;
    }
    ui_toast(UI_TOAST_INFO, "This example only has room for 200 nodes. Delete one with X first.", 0.0f);
    return false;
}

static void graph_keys_update(EDITOR_MOCKUP_STATE* state, UI_BOX* graph) {
    static UI_GRAPH_NODE nodes[MOCKUP_NODE_COUNT];
    for (u32 i = 0; i < MOCKUP_NODE_COUNT; ++i) nodes[i] = (UI_GRAPH_NODE){.position = state->node_is_gone[i] ? 0 : &state->node_pos[i], .size = {{{node_desc_get(i)->width, 90.0f}}}, .is_selected = &state->node_selected[i]};
    const E_UI_GRAPH_KEY key = ui_graph_keys(&state->graph, graph, nodes, MOCKUP_NODE_COUNT);
    if (key == UI_GRAPH_KEY_ADD) {
        node_bring_back(state);
    } else if (key == UI_GRAPH_KEY_DUPLICATE) {
        if (node_bring_back(state)) ui_graph_move_begin(&state->graph);
    } else if (key == UI_GRAPH_KEY_DELETE) {
        for (u32 i = 0; i < MOCKUP_NODE_COUNT; ++i) {
            if (!state->node_selected[i] || state->node_is_gone[i]) continue;
            state->node_is_gone[i] = true;
            state->node_selected[i] = false;
            for (u32 l = state->link_count; l-- > 0u;) if (state->links[l].from_node == i || state->links[l].to_node == i) state->links[l] = state->links[--state->link_count];
        }
    }
}

static void draw_graph_pane(EDITOR_MOCKUP_STATE* state) {
    UI_BOX* graph = ui_graph_begin("node_graph", &state->graph, 0.0f, 0.0f);
    if (!graph) return;
    graph_keys_update(state, graph);
    UI_RECT vp = state->graph.viewport_rect;

    // Clamp pan/zoom so nodes always remain reachable and visible.
    f32 min_x = state->node_pos[0].x, min_y = state->node_pos[0].y;
    f32 max_x = min_x + node_desc_get(0)->width, max_y = min_y + 180.0f;
    for (u32 i = 1; i < MOCKUP_NODE_COUNT; ++i) {
        f32 nw = node_desc_get(i)->width;
        if (state->node_pos[i].x < min_x) min_x = state->node_pos[i].x;
        if (state->node_pos[i].y < min_y) min_y = state->node_pos[i].y;
        if (state->node_pos[i].x + nw > max_x) max_x = state->node_pos[i].x + nw;
        if (state->node_pos[i].y + 140.0f > max_y) max_y = state->node_pos[i].y + 140.0f;
    }
    ui_graph_clamp_pan(&state->graph, (UI_RECT){min_x, min_y, max_x - min_x, max_y - min_y});

    // Single UI_PAINT_LIST layer: Blender-style background grid + all visible links + live wire preview.
    UI_PAINT_LIST* wires = ui_paint_list_begin(768);
    ui_graph_draw_grid(wires, &state->graph, vp);

    for (u32 i = 0; i < state->link_count; ++i) {
        const MOCKUP_NODE_LINK* l = &state->links[i];
        Vector2 a, b;
        E_UI_SOCKET_TYPE stype = UI_SOCKET_FLOAT;
        if (!socket_anchor_world(state, l->from_node, l->from_socket, true, &a, &stype)) continue;
        if (!socket_anchor_world(state, l->to_node, l->to_socket, false, &b, 0)) continue;
        f32 min_x = a.x < b.x ? a.x : b.x;
        f32 max_x = a.x > b.x ? a.x : b.x;
        f32 min_y = a.y < b.y ? a.y : b.y;
        f32 max_y = a.y > b.y ? a.y : b.y;
        UI_RECT span = {min_x - 30.0f, min_y - 30.0f, (max_x - min_x) + 60.0f, (max_y - min_y) + 60.0f};
        if (ui_graph_node_visible(&state->graph, span, vp)) {
            ui_graph_wire(wires, &state->graph, a, b, 2.5f, ui_socket_type_color(stype));
        }
    }
    ui_graph_link_draw_preview(wires, &state->graph);

    UI_BOX* wire_layer = ui_custom_canvas("graph_wires", "Graph Wires", 0.0f, 0.0f, wires);
    if (wire_layer) {
        wire_layer->flags = UI_BOX_FLAG_FLOATING;
        wire_layer->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
        wire_layer->size[UI_AXIS_X] = UI_GROW(1);
        wire_layer->size[UI_AXIS_Y] = UI_GROW(1);
        wire_layer->style.background = (Color){{{0, 0, 0, 0}}};
        wire_layer->style.border_width = 0.0f;
    }

    // Draw only visible nodes out of 200.
    for (u32 i = 0; i < MOCKUP_NODE_COUNT; ++i) {
        if (state->node_is_gone[i]) continue;
        const MOCKUP_NODE_DESC* desc = node_desc_get(i);
        char title_buf[48];
        const char* title = desc->title;
        if (i >= 6) {
            string_format(title_buf, "Math %u", i);
            title = title_buf;
        }
        b8 clicked = false;
        if (!ui_graph_node_begin(&state->graph, i, title, desc->header_color, &state->node_pos[i], desc->width, &state->node_collapsed[i], state->node_selected[i], &clicked)) {
            continue;
        }
        if (clicked && (input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT))) state->node_selected[i] = true;
        else if (clicked) for (u32 n = 0; n < MOCKUP_NODE_COUNT; ++n) state->node_selected[n] = n == i;

        for (u32 s = 0; s < desc->socket_count; ++s) {
            const MOCKUP_SOCKET_DEF* sd = &desc->sockets[s];
            b8 linked = is_socket_linked(state, i, sd->id, sd->is_output);
            ui_graph_socket(&state->graph, i, sd->id, sd->is_output, sd->type, (Color){{{0, 0, 0, 0}}}, sd->label, linked, 0);
        }

        // Principled BSDF displays a Base Color swatch button that opens the Color Picker Window.
        if (i == 4 && !state->node_collapsed[i]) {
            UI_BOX* swatch_btn = ui_box_make("##bsdf_color", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            if (swatch_btn) {
                UI_SIGNAL sig = ui_box_signal(swatch_btn);
                swatch_btn->role = UI_ROLE_BUTTON;
                swatch_btn->aria_label = "Base color";
                swatch_btn->size[UI_AXIS_X] = UI_GROW(1);
                swatch_btn->size[UI_AXIS_Y] = UI_FIXED(18.0f * state->graph.zoom);
                swatch_btn->style.background = state->brush_color;
                swatch_btn->style.border_color = sig.hovered ? (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}} : (Color){{{0.08f, 0.08f, 0.09f, 1.0f}}};
                swatch_btn->style.border_width = 1.0f;
                swatch_btn->style.corner_radius = 3.0f * state->graph.zoom;
                if (sig.clicked) state->color_picker_open = true;
            }
        }

        ui_graph_node_end();
    }

    UI_GRAPH_LINK link_ev;
    while (ui_graph_link_poll(&state->graph, &link_ev)) {
        if (link_ev.disconnected) {
            link_remove_input(state, link_ev.to_node, link_ev.to_socket);
        } else {
            link_add(state, link_ev.from_node, link_ev.from_socket, link_ev.to_node, link_ev.to_socket);
        }
    }

    // Floating Reset View button in the top-left corner of the graph pane.
    UI_BOX* reset_btn = ui_box_make("##graph_reset_view", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (reset_btn) {
        UI_SIGNAL rsig = ui_box_signal(reset_btn);
        reset_btn->role = UI_ROLE_BUTTON;
        reset_btn->layout.float_offset = (Vector2){{{8.0f, 8.0f}}};
        reset_btn->layout.padding = (UI_EDGES){8.0f, 3.0f, 8.0f, 3.0f};
        reset_btn->style.background = rsig.hovered ? ui_theme_get()->button_hot : (Color){{{0.16f, 0.16f, 0.18f, 0.88f}}};
        reset_btn->style.border_color = ui_theme_get()->panel_border;
        reset_btn->style.border_width = 1.0f;
        reset_btn->style.corner_radius = 4.0f;
        reset_btn->style.text_color = ui_theme_get()->button_text;
        reset_btn->style.font_size = 11.0f;
        char zlabel[32];
        string_format(zlabel, "Reset %.0f%%", state->graph.zoom * 100.0f);
        ui_box_text_set(reset_btn, zlabel);
        if (rsig.clicked) {
            state->graph.pan = (Vector2){{{0.0f, 0.0f}}};
            state->graph.zoom = 1.0f;
        }
    }

    ui_graph_end();
}

static void draw_notes_pane(EDITOR_MOCKUP_STATE* state) {
    static const char* const kinds[] = {"To do", "Idea", "Bug"};
    UI_BOX* column = ui_column_begin("notes_pane");
    column->size[UI_AXIS_X] = UI_GROW(1);
    ui_dropdown("Kind", &state->notes_kind, kinds, 3);
    ui_text_area("Note", state->notes, sizeof(state->notes), 90.0f);
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* target = ui_column_begin("notes_files");
    target->size[UI_AXIS_X] = UI_GROW(1);
    target->layout.padding = UI_EDGES_ALL(10);
    target->style.background = theme->button;
    target->style.corner_radius = theme->corner_radius;
    UI_FILES files;
    const u32 result = ui_file_target(target, &files);
    if ((result & UI_FILES_DROPPED) && files.count) {
        const char* name = files.paths[0];
        for (const char* c = name; *c; ++c) if ((*c == '/' || *c == '\\') && c[1]) name = c + 1;
        string_ncopy(state->notes_file, name, sizeof(state->notes_file) - 1);
    }
    ui_paragraph(result & UI_FILES_OVER ? "Let go to add it" : state->notes_file[0] ? state->notes_file : "Drop a file here");
    ui_column_end();
    game_system_drag_build();
    ui_column_end();
}

static void draw_dock_pane(u32 pane_id, void* user_data) {
    EDITOR_MOCKUP_STATE* state = (EDITOR_MOCKUP_STATE*)user_data;
    switch (pane_id) {
        case PANE_LAYERS: draw_layers_pane(state); break;
        case PANE_CURVE: draw_curve_pane(state); break;
        case PANE_PAINT: draw_paint_pane(state); break;
        case PANE_GRAPH: draw_graph_pane(state); break;
        case PANE_NOTES: draw_notes_pane(state); break;
        case PANE_ASSETS: game_assets_table_build(&state->assets, 0.0f); break;
        default: break;
    }
}

static void menu_bar_build(EDITOR_MOCKUP_STATE* state) {
    UI_BOX* bar = ui_menu_bar_begin("editor_menu");
    if (bar) bar->size[UI_AXIS_X] = (UI_SIZE){.kind = UI_SIZE_FIT};
    if (ui_submenu_begin("File")) {
        if (ui_menu_item_ex("Clear painting", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_TRASH_2, .is_disabled = state->stroke_count == 0})) state->stroke_count = 0;
        ui_separator(0);
        if (ui_menu_item_ex("Close editor", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_X})) state->open = false;
        ui_submenu_end();
    }
    if (ui_submenu_begin("View")) {
        for (u32 i = 0; i < PANE_COUNT; ++i) {
            b8 is_shown = ui_dock_find(&state->dock, i) != UI_DOCK_NONE;
            if (!ui_menu_item_ex(g_pane_titles[i], &(UI_MENU_ITEM_CONFIG){.is_checked = is_shown, .keeps_open = true})) continue;
            if (is_shown) ui_dock_close(&state->dock, i);
            else ui_dock_show(&state->dock, i);
        }
        if (ui_menu_item_ex("Color Picker", &(UI_MENU_ITEM_CONFIG){.is_checked = state->color_picker_open})) state->color_picker_open = !state->color_picker_open;
        ui_submenu_end();
    }
    if (ui_submenu_begin("Layout")) {
        if (ui_menu_item_ex("Save", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE})) ui_dock_serialize(&state->dock, state->saved_layout, sizeof(state->saved_layout));
        if (ui_menu_item_ex("Load", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN, .is_disabled = !state->saved_layout[0]})) ui_dock_deserialize(&state->dock, state->saved_layout);
        ui_separator(0);
        if (ui_menu_item_ex("Reset", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_UNDO_2})) layout_reset(state);
        ui_submenu_end();
    }
    ui_menu_bar_end();
}

void game_editor_mockup_build(EDITOR_MOCKUP_STATE* state) {
    if (!state || !state->open) return;
    if (!state->initialized) mockup_init(state);

    UI_BOX* root = ui_box_root();
    f32 w = root && root->rect.w > 80.0f ? root->rect.w - 32.0f : 1120.0f;
    f32 h = root && root->rect.h > 80.0f ? root->rect.h - 32.0f : 640.0f;

    UI_BOX* panel = ui_panel_begin("editor_mockup", 0);
    if (!panel) return;
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{16.0f, 16.0f}}};
    panel->size[UI_AXIS_X] = UI_FIXED(w);
    panel->size[UI_AXIS_Y] = UI_FIXED(h);

    UI_BOX* header = ui_row_begin("editor_header");
    if (header) {
        header->size[UI_AXIS_X] = UI_GROW(1);
        header->layout.cross_align = UI_ALIGN_CENTER;
    }
    menu_bar_build(state);
    UI_BOX* title = ui_label("Editor mock-up: drag the tabs");
    if (title) {
        title->size[UI_AXIS_X] = UI_GROW(1);
        title->style.text_color = ui_theme_get()->text_muted;
        title->style.text_align = UI_TEXT_ALIGN_CENTER;
        title->style.text_max_lines = 1;
    }
    if (ui_button(state->color_picker_open ? "Hide Color Picker##hdr_cp" : "Color Picker##hdr_cp")) {
        state->color_picker_open = !state->color_picker_open;
    }
    if (ui_button("Close editor##close_editor")) state->open = false;
    ui_row_end();

    ui_dock_render_ex(&state->dock, "editor_dock", &(UI_DOCK_CONFIG){.titles = g_pane_titles, .draw_pane = draw_dock_pane, .user_data = state, .can_move = true, .can_close = true});
    ui_panel_end();

    if (state->color_picker_open) {
        ui_color_picker_window("Color Picker", &state->color_picker_pos, &state->color_picker_open, &state->brush_color, &state->color_picker, true);
    }
}
#endif  // YUI_YWMAA
