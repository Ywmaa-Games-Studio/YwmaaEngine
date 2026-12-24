#include "ui_graph.h"
#include "ui_core.h"
#include "ui_widgets.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#define UI_GRAPH_HEADER_HEIGHT 26.0f
#define UI_GRAPH_ROW_HEIGHT 22.0f
#define UI_GRAPH_BODY_PAD_TOP 4.0f
#define UI_GRAPH_BODY_PAD_BOT 6.0f
#define UI_GRAPH_SOCKET_SIZE 10.0f

static f32 abs_f32(f32 x) {
    return x < 0.0f ? -x : x;
}

static f32 quantize_font_size(f32 size) {
    f32 q = (f32)((i32)(size * 0.5f + 0.5f)) * 2.0f;
    if (q < 9.0f) return 9.0f;
    if (q > 18.0f) return 18.0f;
    return q;
}

Color ui_socket_type_color(E_UI_SOCKET_TYPE type) {
    switch (type) {
        case UI_SOCKET_FLOAT:  return (Color){{{0.63f, 0.63f, 0.63f, 1.0f}}};  // gray
        case UI_SOCKET_VECTOR: return (Color){{{0.39f, 0.39f, 0.78f, 1.0f}}};  // blue-purple
        case UI_SOCKET_COLOR:  return (Color){{{0.78f, 0.78f, 0.16f, 1.0f}}};  // yellow
        case UI_SOCKET_SHADER: return (Color){{{0.39f, 0.78f, 0.39f, 1.0f}}};  // green
        case UI_SOCKET_INT:    return (Color){{{0.25f, 0.68f, 0.65f, 1.0f}}};  // teal
        case UI_SOCKET_BOOL:   return (Color){{{0.82f, 0.45f, 0.68f, 1.0f}}};  // pink
        default:               return (Color){{{0.85f, 0.85f, 0.85f, 1.0f}}};
    }
}

void ui_graph_init(UI_GRAPH_STATE* state) {
    if (!state) return;
    yzero_memory(state, sizeof(UI_GRAPH_STATE));
    state->zoom = 1.0f;
}

UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_CLIP | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (!box) return 0;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    // Blender-like dark node editor backdrop.
    box->style.background = (Color){{{0.11f, 0.11f, 0.12f, 1.0f}}};
    box->style.border_color = (Color){{{0.20f, 0.20f, 0.22f, 1.0f}}};
    box->style.border_width = 1.0f;
    box->style.corner_radius = 4.0f;

    if (state && context) {
        if (state->zoom <= 0.0f) state->zoom = 1.0f;
        state->viewport_rect = box->rect;
        if (state->viewport_rect.w <= 0.0f) state->viewport_rect.w = 600.0f;
        if (state->viewport_rect.h <= 0.0f) state->viewport_rect.h = 300.0f;
        state->graph_screen_origin = (Vector2){{{box->rect.x, box->rect.y}}};
        // Previous frame ended a drag release without hitting a target socket: disconnect or cancel.
        if (state->linking && state->link_just_released && state->link_pointer_moved && !state->link_handled_this_frame) {
            if (state->link_from_was_linked && !state->link_from_is_output) {
                state->link_event = (UI_GRAPH_LINK){0, 0, state->link_from_node, state->link_from_socket, true};
                state->has_link_event = true;
            }
            state->linking = false;
        }

        state->link_just_released = state->prev_pointer_down && !context->pointer_down;
        state->prev_pointer_down = context->pointer_down;
        state->link_started_this_frame = false;
        state->link_handled_this_frame = false;

        // Track if user moved pointer while linking (distinguishes drag-to-connect from click-to-connect).
        if (state->linking) {
            f32 dx = context->pointer.position.x - state->link_start_pointer.x;
            f32 dy = context->pointer.position.y - state->link_start_pointer.y;
            if (abs_f32(dx) + abs_f32(dy) > 5.0f) {
                state->link_pointer_moved = true;
            }
            // Escape cancels active wire linking.
            u32 kcount = 0;
            const UI_KEY_EVENT* events = ui_key_events_get(&kcount);
            for (u32 k = 0; k < kcount; ++k) {
                if (events[k].type == UI_KEY_EVENT_KEY && events[k].key == UI_KEY_ESCAPE) {
                    state->linking = false;
                    break;
                }
            }
        }

        UI_SIGNAL sig = ui_box_signal(box);

        // Clicking empty graph background cancels linking.
        if (sig.clicked && state->linking && !state->link_started_this_frame) {
            state->linking = false;
        }

        // Pan via dragging graph background (skip while dragging a node or linking a wire).
        if (!state->dragging_node && !state->linking) {
            f32 dx = 0.0f, dy = 0.0f;
            if (ui_box_external_drag(box, &dx, &dy)) {
                state->pan.x += dx;
                state->pan.y += dy;
            } else if (sig.press_started) {
                state->panning = true;
                state->pan_last = context->pointer.position;
            } else if (sig.pressed && state->panning) {
                state->pan.x += context->pointer.position.x - state->pan_last.x;
                state->pan.y += context->pointer.position.y - state->pan_last.y;
                state->pan_last = context->pointer.position;
            } else if (!sig.pressed) {
                state->panning = false;
            }
        } else if (!context->pointer_down) {
            state->panning = false;
        }

        // Zoom via wheel when pointer is inside the graph (works on both RENDERED and HTML).
        if (context->pointer.scroll.y != 0.0f) {
            b8 over_graph = context->pointer.position.x >= box->rect.x &&
                            context->pointer.position.x <= box->rect.x + box->rect.w &&
                            context->pointer.position.y >= box->rect.y &&
                            context->pointer.position.y <= box->rect.y + box->rect.h;
            if (over_graph) {
                f32 old_zoom = state->zoom;
                f32 steps = context->pointer.scroll.y;
                f32 abs_steps = abs_f32(steps);
                if (abs_steps > 8.0f) abs_steps = 8.0f;
                f32 step_mul = steps > 0.0f ? 1.12f : (1.0f / 1.12f);
                f32 factor = 1.0f;
                for (f32 s = 0.0f; s < abs_steps; s += 1.0f) factor *= step_mul;
                f32 next_zoom = old_zoom * factor;
                if (next_zoom < UI_GRAPH_MIN_ZOOM) next_zoom = UI_GRAPH_MIN_ZOOM;
                if (next_zoom > UI_GRAPH_MAX_ZOOM) next_zoom = UI_GRAPH_MAX_ZOOM;
                Vector2 local = ui_box_local_pointer(box);
                state->pan.x = local.x - (local.x - state->pan.x) * (next_zoom / old_zoom);
                state->pan.y = local.y - (local.y - state->pan.y) * (next_zoom / old_zoom);
                state->zoom = next_zoom;
            }
        }
    }
    return box;
}

UI_RECT ui_graph_world_to_local(const UI_GRAPH_STATE* state, UI_RECT world_rect) {
    f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 px = state ? state->pan.x : 0.0f;
    f32 py = state ? state->pan.y : 0.0f;
    return (UI_RECT){
        world_rect.x * z + px,
        world_rect.y * z + py,
        world_rect.w * z,
        world_rect.h * z,
    };
}

b8 ui_graph_node_visible(const UI_GRAPH_STATE* state, UI_RECT world_rect, UI_RECT viewport_rect) {
    UI_RECT r = ui_graph_world_to_local(state, world_rect);
    return r.x < viewport_rect.w && r.x + r.w > 0.0f && r.y < viewport_rect.h && r.y + r.h > 0.0f;
}

void ui_graph_clamp_pan(UI_GRAPH_STATE* state, UI_RECT content_world_bounds) {
    if (!state) return;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    if (z < UI_GRAPH_MIN_ZOOM) z = UI_GRAPH_MIN_ZOOM;
    if (z > UI_GRAPH_MAX_ZOOM) z = UI_GRAPH_MAX_ZOOM;
    state->zoom = z;

    f32 vw = state->viewport_rect.w > 0.0f ? state->viewport_rect.w : 600.0f;
    f32 vh = state->viewport_rect.h > 0.0f ? state->viewport_rect.h : 300.0f;
    f32 margin_x = vw * 0.35f < 120.0f ? vw * 0.35f : 120.0f;
    f32 margin_y = vh * 0.35f < 120.0f ? vh * 0.35f : 120.0f;

    f32 min_pan_x = margin_x - (content_world_bounds.x + content_world_bounds.w) * z;
    f32 max_pan_x = (vw - margin_x) - content_world_bounds.x * z;
    f32 min_pan_y = margin_y - (content_world_bounds.y + content_world_bounds.h) * z;
    f32 max_pan_y = (vh - margin_y) - content_world_bounds.y * z;

    if (min_pan_x <= max_pan_x) {
        if (state->pan.x < min_pan_x) state->pan.x = min_pan_x;
        if (state->pan.x > max_pan_x) state->pan.x = max_pan_x;
    }
    if (min_pan_y <= max_pan_y) {
        if (state->pan.y < min_pan_y) state->pan.y = min_pan_y;
        if (state->pan.y > max_pan_y) state->pan.y = max_pan_y;
    }
}

void ui_graph_draw_grid(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, UI_RECT viewport_rect) {
    if (!paint || !state) return;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 w = viewport_rect.w > 0.0f ? viewport_rect.w : 600.0f;
    f32 h = viewport_rect.h > 0.0f ? viewport_rect.h : 300.0f;

    Color minor_col = {{{1.0f, 1.0f, 1.0f, 0.04f}}};
    Color major_col = {{{1.0f, 1.0f, 1.0f, 0.09f}}};

    // Minor grid lines (20px world spacing), skipped when zoomed far out to stay bounded.
    if (z >= 0.45f) {
        f32 step = 20.0f * z;
        f32 ox = state->pan.x;
        while (ox < 0.0f) ox += step;
        while (ox >= step) ox -= step;
        u32 count = 0;
        for (f32 x = ox; x <= w && count < 120; x += step, ++count) {
            ui_paint_line(paint, x, 0.0f, x, h, 1.0f, minor_col);
        }
        f32 oy = state->pan.y;
        while (oy < 0.0f) oy += step;
        while (oy >= step) oy -= step;
        count = 0;
        for (f32 y = oy; y <= h && count < 120; y += step, ++count) {
            ui_paint_line(paint, 0.0f, y, w, y, 1.0f, minor_col);
        }
    }

    // Major grid lines (100px world spacing).
    f32 major = 100.0f * z;
    if (major >= 8.0f) {
        f32 ox = state->pan.x;
        while (ox < 0.0f) ox += major;
        while (ox >= major) ox -= major;
        u32 count = 0;
        for (f32 x = ox; x <= w && count < 80; x += major, ++count) {
            ui_paint_line(paint, x, 0.0f, x, h, 1.0f, major_col);
        }
        f32 oy = state->pan.y;
        while (oy < 0.0f) oy += major;
        while (oy >= major) oy -= major;
        count = 0;
        for (f32 y = oy; y <= h && count < 80; y += major, ++count) {
            ui_paint_line(paint, 0.0f, y, w, y, 1.0f, major_col);
        }
    }
}

void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color) {
    if (!paint) return;
    f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 px = state ? state->pan.x : 0.0f;
    f32 py = state ? state->pan.y : 0.0f;
    f32 x0 = from_world.x * z + px, y0 = from_world.y * z + py;
    f32 x3 = to_world.x * z + px, y3 = to_world.y * z + py;
    f32 dist = abs_f32(x3 - x0);
    f32 handle = dist * 0.5f;
    if (handle < 30.0f * z) handle = 30.0f * z;
    ui_paint_bezier(paint, x0, y0, x0 + handle, y0, x3 - handle, y3, x3, y3, thickness * z, color);
}

void ui_graph_link_draw_preview(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state) {
    if (!paint || !state || !state->linking) return;
    UI_CONTEXT* context = ui_context_get_current();
    if (!context) return;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    Vector2 cursor_local = {{{
        context->pointer.position.x - state->graph_screen_origin.x,
        context->pointer.position.y - state->graph_screen_origin.y
    }}};
    Vector2 cursor_world = {{{
        (cursor_local.x - state->pan.x) / z,
        (cursor_local.y - state->pan.y) / z
    }}};
    if (state->link_from_is_output) {
        ui_graph_wire(paint, state, state->link_from_world, cursor_world, 2.5f, state->link_color);
    } else {
        ui_graph_wire(paint, state, cursor_world, state->link_from_world, 2.5f, state->link_color);
    }
}

b8 ui_graph_node_begin(UI_GRAPH_STATE* state, u32 node_id, const char* title, Color header_color, Vector2* world_pos, f32 world_width, b8* collapsed, b8 selected, b8* out_clicked) {
    if (!state || !world_pos) return false;
    if (out_clicked) *out_clicked = false;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    b8 is_collapsed = collapsed && *collapsed;

    // Conservative culling box (real height may be smaller/larger depending on sockets).
    f32 cull_h = is_collapsed ? UI_GRAPH_HEADER_HEIGHT : 260.0f;
    UI_RECT world_rect = {world_pos->x, world_pos->y, world_width, cull_h};
    if (!ui_graph_node_visible(state, world_rect, state->viewport_rect)) {
        return false;
    }

    UI_RECT local = ui_graph_world_to_local(state, world_rect);
    UI_CONTEXT* context = ui_context_get_current();

    ui_push_id_u64(node_id);
    UI_BOX* node = ui_box_begin("##gnode", UI_BOX_FLAG_FLOATING);
    if (!node) {
        ui_pop_id();
        return false;
    }
    node->layout.axis = UI_AXIS_Y;
    node->layout.float_offset = (Vector2){{{local.x, local.y}}};
    node->size[UI_AXIS_X] = UI_FIXED(local.w);
    // Dark translucent Blender node body.
    node->style.background = (Color){{{0.14f, 0.14f, 0.16f, 0.94f}}};
    node->style.border_color = selected ? (Color){{{0.94f, 0.56f, 0.19f, 1.0f}}} : (Color){{{0.08f, 0.08f, 0.09f, 0.95f}}};
    node->style.border_width = selected ? 2.0f : 1.0f;
    node->style.corner_radius = 6.0f * z;

    // Colored header bar (draggable on both RENDERED and HTML).
    UI_BOX* header = ui_box_begin("##gheader", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (header) {
        UI_SIGNAL hsig = ui_box_signal(header);
        header->layout.axis = UI_AXIS_X;
        header->layout.cross_align = UI_ALIGN_CENTER;
        header->layout.gap = 4.0f * z;
        header->layout.padding = (UI_EDGES){6.0f * z, 2.0f * z, 6.0f * z, 2.0f * z};
        header->size[UI_AXIS_X] = UI_GROW(1);
        header->size[UI_AXIS_Y] = UI_FIXED(UI_GRAPH_HEADER_HEIGHT * z);
        header->style.background = header_color;
        header->style.corner_radius = is_collapsed ? 5.0f * z : 4.0f * z;

        if (collapsed) {
            UI_BOX* toggle = ui_box_make("##gcollapse", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            if (toggle) {
                UI_SIGNAL tsig = ui_box_signal(toggle);
                toggle->role = UI_ROLE_BUTTON;
                toggle->aria_label = title ? title : "Node";
                toggle->aria_state = UI_ARIA_CAN_EXPAND | (is_collapsed ? 0 : UI_ARIA_EXPANDED);
                toggle->size[UI_AXIS_X] = UI_FIXED(16.0f * z);
                toggle->size[UI_AXIS_Y] = UI_FIXED(18.0f * z);
                toggle->style.background = (Color){{{0.0f, 0.0f, 0.0f, 0.18f}}};
                toggle->style.corner_radius = 3.0f * z;
                toggle->style.text_color = (Color){{{0.95f, 0.95f, 0.95f, 1.0f}}};
                toggle->style.font_size = quantize_font_size(10.0f * z);
                ui_box_text_set(toggle, is_collapsed ? ">" : "v");
                if (tsig.clicked) {
                    *collapsed = !*collapsed;
                    is_collapsed = *collapsed;
                }
            }
        }

        UI_BOX* title_box = ui_box_make("##gtitle", 0);
        if (title_box) {
            title_box->role = UI_ROLE_TEXT;
            title_box->size[UI_AXIS_X] = UI_GROW(1);
            title_box->style.text_color = (Color){{{0.96f, 0.96f, 0.96f, 1.0f}}};
            title_box->style.font_size = quantize_font_size(12.0f * z);
            ui_box_text_set(title_box, title ? title : "Node");
        }

        // Node dragging (HTML external drag + RENDERED pointer capture).
        f32 dx = 0.0f, dy = 0.0f;
        if (ui_box_external_drag(header, &dx, &dy)) {
            world_pos->x += dx / z;
            world_pos->y += dy / z;
            node->layout.float_offset = (Vector2){{{world_pos->x * z + state->pan.x, world_pos->y * z + state->pan.y}}};
            if (out_clicked) *out_clicked = true;
        } else if (context) {
            if (hsig.press_started) {
                state->dragging_node = true;
                state->drag_node_id = node_id;
                state->node_drag_last = context->pointer.position;
                ui_capture_set(header->id);
                ui_edit_begin(header->id);
                if (out_clicked) *out_clicked = true;
            } else if (hsig.pressed && state->dragging_node && state->drag_node_id == node_id) {
                f32 mdx = context->pointer.position.x - state->node_drag_last.x;
                f32 mdy = context->pointer.position.y - state->node_drag_last.y;
                world_pos->x += mdx / z;
                world_pos->y += mdy / z;
                state->node_drag_last = context->pointer.position;
                node->layout.float_offset = (Vector2){{{world_pos->x * z + state->pan.x, world_pos->y * z + state->pan.y}}};
            } else if (!context->pointer_down && state->dragging_node && state->drag_node_id == node_id) {
                state->dragging_node = false;
                ui_capture_set(UI_ID_NONE);
                ui_edit_commit(header->id);
            }
            if (hsig.clicked && out_clicked) *out_clicked = true;
        }
        ui_box_end();  // header
    }

    // Body container (still opened when collapsed so ui_graph_node_end stays symmetric).
    UI_BOX* body = ui_box_begin("##gbody", 0);
    if (body) {
        body->layout.axis = UI_AXIS_Y;
        body->layout.gap = 0.0f;
        body->size[UI_AXIS_X] = UI_GROW(1);
        if (is_collapsed) {
            body->layout.padding = UI_EDGES_ALL(0.0f);
            body->size[UI_AXIS_Y] = UI_FIXED(0.0f);
        } else {
            body->layout.padding = (UI_EDGES){6.0f * z, UI_GRAPH_BODY_PAD_TOP * z, 6.0f * z, UI_GRAPH_BODY_PAD_BOT * z};
        }
    }

    state->current_node_id = node_id;
    state->current_node_world_pos = *world_pos;
    state->current_node_world_w = world_width;
    state->current_node_row_idx = 0;
    state->current_node_collapsed = is_collapsed;
    return true;
}

void ui_graph_node_end(void) {
    ui_box_end();  // body
    ui_box_end();  // node
    ui_pop_id();
}

b8 ui_graph_socket(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos) {
    if (!state) return false;
    u32 row_idx = state->current_node_row_idx++;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    Color col = type == UI_SOCKET_CUSTOM ? custom_color : ui_socket_type_color(type);

    f32 anchor_x = is_output ? (state->current_node_world_pos.x + state->current_node_world_w) : state->current_node_world_pos.x;
    f32 anchor_y = state->current_node_collapsed
                       ? (state->current_node_world_pos.y + UI_GRAPH_HEADER_HEIGHT * 0.5f)
                       : (state->current_node_world_pos.y + UI_GRAPH_HEADER_HEIGHT + UI_GRAPH_BODY_PAD_TOP + ((f32)row_idx + 0.5f) * UI_GRAPH_ROW_HEIGHT);
    Vector2 anchor_world = {{{anchor_x, anchor_y}}};
    if (out_world_pos) *out_world_pos = anchor_world;

    if (state->current_node_collapsed) {
        return false;
    }

    UI_CONTEXT* context = ui_context_get_current();
    b8 interacted = false;

    ui_push_id_u64(((u64)socket_id << 1) | (is_output ? 1u : 0u));
    UI_BOX* row = ui_box_begin("##gsock_row", 0);
    if (row) {
        row->layout.axis = UI_AXIS_X;
        row->layout.cross_align = UI_ALIGN_CENTER;
        row->layout.gap = 6.0f * z;
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->size[UI_AXIS_Y] = UI_FIXED(UI_GRAPH_ROW_HEIGHT * z);

        if (is_output) {
            UI_BOX* text = ui_box_make("##gslbl", 0);
            if (text) {
                text->role = UI_ROLE_TEXT;
                text->size[UI_AXIS_X] = UI_GROW(1);
                text->style.text_color = (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
                text->style.font_size = quantize_font_size(11.0f * z);
                ui_box_text_set(text, label ? label : "Out");
            }
        }

        UI_BOX* dot = ui_box_make("##gsdot", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (dot) {
            UI_SIGNAL sig = ui_box_signal(dot);
            f32 sz = UI_GRAPH_SOCKET_SIZE * z;
            dot->role = UI_ROLE_BUTTON;
            dot->aria_label = label ? label : is_output ? "Out" : "In";
            dot->size[UI_AXIS_X] = UI_FIXED(sz);
            dot->size[UI_AXIS_Y] = UI_FIXED(sz);
            dot->style.corner_radius = sz * 0.5f;
            dot->style.background = is_linked ? col : (Color){{{col.r * 0.55f, col.g * 0.55f, col.b * 0.55f, 1.0f}}};
            dot->style.border_color = sig.hovered ? (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}} : (Color){{{0.08f, 0.08f, 0.09f, 1.0f}}};
            dot->style.border_width = sig.hovered ? 2.0f : 1.0f;

            b8 pointer_down = context ? context->pointer_down : false;
            (void)pointer_down;

            // Start linking on press_started (RENDERED drag-to-connect).
            if (sig.press_started && !state->linking) {
                state->linking = true;
                state->link_from_node = node_id;
                state->link_from_socket = socket_id;
                state->link_from_is_output = is_output;
                state->link_from_was_linked = is_linked;
                state->link_from_world = anchor_world;
                state->link_start_pointer = context ? context->pointer.position : (Vector2){{{0.0f, 0.0f}}};
                state->link_color = col;
                state->link_pointer_moved = false;
                state->link_started_this_frame = true;
                state->link_handled_this_frame = true;
                interacted = true;
            }
            // Complete drag-to-connect when pointer is released over a compatible opposite socket.
            else if (state->linking && !state->link_started_this_frame && state->link_just_released && sig.hovered) {
                if (state->link_from_is_output != is_output && state->link_from_node != node_id) {
                    UI_GRAPH_LINK ev;
                    yzero_memory(&ev, sizeof(ev));
                    if (state->link_from_is_output) {
                        ev.from_node = state->link_from_node;
                        ev.from_socket = state->link_from_socket;
                        ev.to_node = node_id;
                        ev.to_socket = socket_id;
                    } else {
                        ev.from_node = node_id;
                        ev.from_socket = socket_id;
                        ev.to_node = state->link_from_node;
                        ev.to_socket = state->link_from_socket;
                    }
                    state->link_event = ev;
                    state->has_link_event = true;
                    state->linking = false;
                    state->link_handled_this_frame = true;
                    interacted = true;
                }
            }
            // Click-to-connect (works identically on HTML and RENDERED).
            else if (sig.clicked) {
                interacted = true;
                if (!state->linking) {
                    state->linking = true;
                    state->link_from_node = node_id;
                    state->link_from_socket = socket_id;
                    state->link_from_is_output = is_output;
                    state->link_from_was_linked = is_linked;
                    state->link_from_world = anchor_world;
                    state->link_start_pointer = context ? context->pointer.position : (Vector2){{{0.0f, 0.0f}}};
                    state->link_color = col;
                    state->link_pointer_moved = false;
                    state->link_started_this_frame = true;
                    state->link_handled_this_frame = true;
                } else if (state->link_from_node == node_id && state->link_from_socket == socket_id && state->link_from_is_output == is_output) {
                    if (!state->link_started_this_frame) {
                        state->linking = false;
                        state->link_handled_this_frame = true;
                    }
                } else if (state->link_from_is_output != is_output && state->link_from_node != node_id) {
                    UI_GRAPH_LINK ev;
                    yzero_memory(&ev, sizeof(ev));
                    if (state->link_from_is_output) {
                        ev.from_node = state->link_from_node;
                        ev.from_socket = state->link_from_socket;
                        ev.to_node = node_id;
                        ev.to_socket = socket_id;
                    } else {
                        ev.from_node = node_id;
                        ev.from_socket = socket_id;
                        ev.to_node = state->link_from_node;
                        ev.to_socket = state->link_from_socket;
                    }
                    state->link_event = ev;
                    state->has_link_event = true;
                    state->linking = false;
                    state->link_handled_this_frame = true;
                }
            }
        }

        if (!is_output) {
            UI_BOX* text = ui_box_make("##gslbl", 0);
            if (text) {
                text->role = UI_ROLE_TEXT;
                text->size[UI_AXIS_X] = UI_GROW(1);
                text->style.text_color = (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
                text->style.font_size = quantize_font_size(11.0f * z);
                ui_box_text_set(text, label ? label : "In");
            }
        }

        ui_box_end();  // row
    }
    ui_pop_id();
    return interacted;
}

b8 ui_graph_link_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK* out_link) {
    if (!state || !state->has_link_event) return false;
    if (out_link) *out_link = state->link_event;
    state->has_link_event = false;
    return true;
}

void ui_graph_end(void) {
    ui_box_end();
}
