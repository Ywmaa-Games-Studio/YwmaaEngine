#include "game_editor_mockup.h"

#include <core/ystring.h>
#include <input/input.h>
#include <ui/ui_core.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>

#define DRAG_TYPE_LAYER 0x4C415952u

static void mockup_init(EDITOR_MOCKUP_STATE* state) {
    ui_dock_init(&state->dock);
    u32 left = 0, right = 0, left_top = 0, left_bot = 0, right_top = 0, right_bot = 0;
    ui_dock_split(&state->dock, state->dock.root, UI_AXIS_X, 0.28f, &left, &right);
    ui_dock_split(&state->dock, left, UI_AXIS_Y, 0.55f, &left_top, &left_bot);
    ui_dock_split(&state->dock, right, UI_AXIS_Y, 0.50f, &right_top, &right_bot);
    ui_dock_add_tab(&state->dock, left_top, 0);   // Layers
    ui_dock_add_tab(&state->dock, left_bot, 1);   // Curve Editor
    ui_dock_add_tab(&state->dock, right_top, 2);  // Paint Canvas
    ui_dock_add_tab(&state->dock, right_bot, 3);  // Node Graph

    for (u32 i = 0; i < MOCKUP_LAYER_COUNT; ++i) state->layer_order[i] = i;
    state->curve_pts[0] = (Vector2){{{0.08f, 0.85f}}};
    state->curve_pts[1] = (Vector2){{{0.35f, 0.15f}}};
    state->curve_pts[2] = (Vector2){{{0.65f, 0.85f}}};
    state->curve_pts[3] = (Vector2){{{0.92f, 0.15f}}};
    state->curve_drag_pt = -1;
    ui_graph_init(&state->graph);
    state->initialized = true;
}

static void draw_layers_pane(EDITOR_MOCKUP_STATE* state) {
    UI_VLIST_RANGE range = ui_vlist_begin("layers_vlist", MOCKUP_LAYER_COUNT, 24.0f, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        u32 layer_id = state->layer_order[i];
        ui_push_id_u64(layer_id);
        char label[64];
        string_format(label, "Layer %u", layer_id);
        UI_BOX* row = ui_box_make("##layer_row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (row) {
            UI_SIGNAL sig = ui_box_signal(row);
            row->role = UI_ROLE_BUTTON;
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(24.0f);
            row->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
            const UI_THEME* t = ui_theme_get();
            row->style.background = state->selected_layer == layer_id ? t->accent : (sig.hovered ? t->button_hot : t->button);
            row->style.text_color = t->button_text;
            row->style.font_size = 13.0f;
            ui_box_text_set(row, label);
            if (sig.clicked) state->selected_layer = layer_id;
            ui_drag_source(row, DRAG_TYPE_LAYER, i, label);
            u64 src_idx = 0;
            if (ui_drop_target(row, DRAG_TYPE_LAYER, &src_idx) && src_idx < MOCKUP_LAYER_COUNT && src_idx != i) {
                u32 moved = state->layer_order[src_idx];
                if (src_idx < i) {
                    for (u32 k = (u32)src_idx; k < i; ++k) state->layer_order[k] = state->layer_order[k + 1];
                } else {
                    for (u32 k = (u32)src_idx; k > i; --k) state->layer_order[k] = state->layer_order[k - 1];
                }
                state->layer_order[i] = moved;
            }
        }
        ui_pop_id();
    }
    ui_vlist_end();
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

static void draw_paint_pane(EDITOR_MOCKUP_STATE* state) {
    ui_row_begin("paint_bar");
    if (ui_button("Clear##paint_clear")) state->stroke_count = 0;
    char info[64];
    string_format(info, "Strokes: %u (pressure-scaled)", state->stroke_count);
    ui_label(info);
    ui_row_end();

    UI_PAINT_LIST* paint = ui_paint_list_begin(state->stroke_count + 4);
    Color stroke_col = {{{0.96f, 0.54f, 0.28f, 0.95f}}};
    for (u32 i = 0; i < state->stroke_count; ++i) {
        const MOCKUP_STROKE_SEG* seg = &state->strokes[i];
        ui_paint_line(paint, seg->a.x, seg->a.y, seg->b.x, seg->b.y, seg->radius * 2.0f, stroke_col);
    }

    UI_BOX* canvas = ui_custom_canvas("paint_canvas", "Painting Viewport", 0.0f, 0.0f, paint);
    if (canvas) canvas->size[UI_AXIS_Y] = UI_GROW(1);

    // Drain pen samples (tracks pressure from tablets on web, synthetic mouse on native).
    INPUT_PEN_SAMPLE samples[32];
    u32 n_samples = input_pen_samples_get(samples, 32);
    f32 last_pressure = n_samples > 0 ? samples[n_samples - 1].pressure : 1.0f;

    Vector2 lp;
    b8 down = false, pressed = false, released = false;
    if (ui_custom_pointer(canvas, &lp, &down, &pressed, &released)) {
        if (pressed) {
            state->painting = true;
            state->paint_last = lp;
        } else if (down && state->painting && state->stroke_count < MOCKUP_MAX_STROKES) {
            f32 r = 2.0f + last_pressure * 6.0f;
            state->strokes[state->stroke_count++] = (MOCKUP_STROKE_SEG){state->paint_last, lp, r};
            state->paint_last = lp;
        }
        if (released || !down) state->painting = false;
    }
}

static void draw_graph_pane(EDITOR_MOCKUP_STATE* state) {
    UI_BOX* graph = ui_graph_begin("node_graph", &state->graph, 0.0f, 0.0f);
    if (!graph) return;
    UI_RECT vp = graph->rect;
    if (vp.w <= 0.0f) vp.w = 600.0f;
    if (vp.h <= 0.0f) vp.h = 300.0f;

    // Draw all visible wires in one UI_PAINT_LIST layer.
    UI_PAINT_LIST* wires = ui_paint_list_begin(256);
    Color wire_col = {{{0.45f, 0.65f, 0.95f, 0.85f}}};
    const u32 cols = 20;
    for (u32 i = 0; i + 1 < MOCKUP_NODE_COUNT; ++i) {
        u32 col = i % cols, row = i / cols;
        if (col + 1 < cols) {
            Vector2 a = {{{(f32)col * 160.0f + 120.0f, (f32)row * 80.0f + 26.0f}}};
            Vector2 b = {{{(f32)(col + 1) * 160.0f, (f32)row * 80.0f + 26.0f}}};
            UI_RECT span = {a.x, a.y - 20.0f, b.x - a.x, 40.0f};
            if (ui_graph_node_visible(&state->graph, span, vp)) {
                ui_graph_wire(wires, &state->graph, a, b, 2.0f, wire_col);
            }
        }
    }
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
    const UI_THEME* t = ui_theme_get();
    for (u32 i = 0; i < MOCKUP_NODE_COUNT; ++i) {
        u32 col = i % cols, row = i / cols;
        UI_RECT world = {(f32)col * 160.0f, (f32)row * 80.0f, 120.0f, 52.0f};
        if (!ui_graph_node_visible(&state->graph, world, vp)) continue;
        UI_RECT local = ui_graph_world_to_local(&state->graph, world);
        ui_push_id_u64(i);
        UI_BOX* node = ui_box_make("##node", UI_BOX_FLAG_FLOATING);
        if (node) {
            node->role = UI_ROLE_TEXT;
            node->layout.float_offset = (Vector2){{{local.x, local.y}}};
            node->size[UI_AXIS_X] = UI_FIXED(local.w);
            node->size[UI_AXIS_Y] = UI_FIXED(local.h);
            node->layout.padding = UI_EDGES_ALL(6.0f);
            node->style.background = t->panel_background;
            node->style.border_color = t->accent;
            node->style.border_width = 1.0f;
            node->style.corner_radius = 6.0f;
            node->style.text_color = t->text;
            node->style.font_size = 12.0f;
            char name[32];
            string_format(name, "Node %u", i);
            ui_box_text_set(node, name);
        }
        ui_pop_id();
    }
    ui_graph_end();
}

static void draw_dock_pane(u32 pane_id, void* user_data) {
    EDITOR_MOCKUP_STATE* state = (EDITOR_MOCKUP_STATE*)user_data;
    switch (pane_id) {
        case 0: draw_layers_pane(state); break;
        case 1: draw_curve_pane(state); break;
        case 2: draw_paint_pane(state); break;
        case 3: draw_graph_pane(state); break;
        default: break;
    }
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

    ui_row_begin("editor_header");
    UI_BOX* title = ui_label("Editor Mock-Up (1000 layers, Curve, Paint, 200-node Graph)");
    if (title) {
        title->size[UI_AXIS_X] = UI_GROW(1);
        title->style.font_size = 18.0f;
    }
    if (ui_button("Close editor##close_editor")) state->open = false;
    ui_row_end();

    const char* titles[4] = {"Layers (1000)", "Curve Editor", "Paint Canvas", "Node Graph (200)"};
    ui_dock_render(&state->dock, "editor_dock", titles, draw_dock_pane, state);
    ui_panel_end();
}
