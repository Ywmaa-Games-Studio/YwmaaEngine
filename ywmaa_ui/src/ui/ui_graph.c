#include "ui_graph.h"
#include "ui_core.h"
#include "ui_widgets.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#include <math.h>

#define UI_GRAPH_HEADER_HEIGHT 26.0f
#define UI_GRAPH_ROW_HEIGHT 22.0f
#define UI_GRAPH_BODY_PAD_TOP 4.0f
#define UI_GRAPH_BODY_PAD_BOT 6.0f
#define UI_GRAPH_SOCKET_SIZE 10.0f
#define UI_GRAPH_TOUCH_MIN 44.0f

static b8 graph_is_touch(void) {
    const UI_THEME* theme = ui_theme_get();
    return theme && theme->control_height >= UI_GRAPH_TOUCH_MIN;
}

static f32 graph_header_height(void) {
    return graph_is_touch() ? UI_GRAPH_TOUCH_MIN : UI_GRAPH_HEADER_HEIGHT;
}

static f32 graph_row_height(void) {
    return graph_is_touch() ? UI_GRAPH_TOUCH_MIN : UI_GRAPH_ROW_HEIGHT;
}

f32 ui_graph_socket_anchor_y(const UI_GRAPH_STATE* state, f32 node_y, b8 collapsed, u32 row_idx) {
    const f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    if (!graph_is_touch()) {
        return collapsed
                   ? (node_y + UI_GRAPH_HEADER_HEIGHT * 0.5f)
                   : (node_y + UI_GRAPH_HEADER_HEIGHT + UI_GRAPH_BODY_PAD_TOP + ((f32)row_idx + 0.5f) * UI_GRAPH_ROW_HEIGHT);
    }
    const f32 hdr_h = graph_header_height();
    const f32 row_h = graph_row_height();
    const f32 hdr_eff = hdr_h * z < UI_GRAPH_TOUCH_MIN ? UI_GRAPH_TOUCH_MIN / z : hdr_h;
    const f32 row_eff = row_h * z < UI_GRAPH_TOUCH_MIN ? UI_GRAPH_TOUCH_MIN / z : row_h;
    return collapsed
               ? (node_y + hdr_eff * 0.5f)
               : (node_y + hdr_eff + UI_GRAPH_BODY_PAD_TOP + ((f32)row_idx + 0.5f) * row_eff);
}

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

static b8 pointer_is_over(const UI_CONTEXT* context, const UI_BOX* graph);

UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_CLIP | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_ZOOM);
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
        state->ignores_press = false;
        state->viewport_rect = box->rect;
        if (state->viewport_rect.w <= 0.0f) state->viewport_rect.w = 600.0f;
        if (state->viewport_rect.h <= 0.0f) state->viewport_rect.h = 300.0f;
        state->graph_screen_origin = (Vector2){{{box->rect.x, box->rect.y}}};
        // A wire that the first of two zooming fingers began is dropped, not connected or cut.
        if (context->fingers_ignored) {
            if (state->prev_pointer_down) state->linking = false;
            state->prev_pointer_down = false;
        }
        // Previous frame ended a drag release without hitting a target socket: disconnect or drop on empty canvas.
        if (state->linking && state->link_just_released && state->link_pointer_moved && !state->link_handled_this_frame) {
            if (state->link_from_was_linked && !state->link_from_is_output) {
                state->link_event = (UI_GRAPH_LINK){0, 0, state->link_from_node, state->link_from_socket, true};
                state->has_link_event = true;
            } else {
                state->link_drop = (UI_GRAPH_LINK_DROP){
                    .from_node = state->link_from_node,
                    .from_socket = state->link_from_socket,
                    .from_is_output = state->link_from_is_output,
                    .drop_world_pos = ui_graph_pointer_world(state),
                    .drop_screen_pos = context->pointer.position,
                };
                state->has_link_drop = true;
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

        // Pan via middle-mouse drag anywhere over graph (Blender-style) or dragging graph background.
        const b8 mid_down = context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_MIDDLE) != 0;
        if (!state->dragging_node && !state->linking && !state->is_moving) {
            f32 dx = 0.0f, dy = 0.0f;
            if (mid_down && !state->mid_panning && pointer_is_over(context, box)) {
                state->mid_panning = true;
                state->panning = false;
                state->pan_last = context->pointer.position;
            } else if (mid_down && state->mid_panning) {
                state->pan.x += context->pointer.position.x - state->pan_last.x;
                state->pan.y += context->pointer.position.y - state->pan_last.y;
                state->pan_last = context->pointer.position;
            } else {
                state->mid_panning = false;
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
            }
        } else {
            if (!mid_down) state->mid_panning = false;
            if (!context->pointer_down) state->panning = false;
        }

        UI_ZOOM zoom;
        if (ui_box_zoom(box, &zoom)) {
            f32 next_zoom = state->zoom * zoom.factor;
            if (next_zoom < UI_GRAPH_MIN_ZOOM) next_zoom = UI_GRAPH_MIN_ZOOM;
            if (next_zoom > UI_GRAPH_MAX_ZOOM) next_zoom = UI_GRAPH_MAX_ZOOM;
            // What is under the pointer, or between the fingers, stays there.
            state->pan.x = zoom.point.x - (zoom.point.x - zoom.pan.x - state->pan.x) * (next_zoom / state->zoom);
            state->pan.y = zoom.point.y - (zoom.point.y - zoom.pan.y - state->pan.y) * (next_zoom / state->zoom);
            state->zoom = next_zoom;
        }
    }
    return box;
}

//START Keys
Vector2 ui_graph_pointer_world(const UI_GRAPH_STATE* state) {
    const UI_CONTEXT* context = ui_context_get_current();
    if (!state || !context) return (Vector2){{{0.0f, 0.0f}}};
    const f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    return (Vector2){{{(context->pointer.position.x - state->graph_screen_origin.x - state->pan.x) / z, (context->pointer.position.y - state->graph_screen_origin.y - state->pan.y) / z}}};
}

void ui_graph_show(UI_GRAPH_STATE* state, UI_RECT world_rect) {
    if (!state || state->viewport_rect.w <= 0.0f || state->viewport_rect.h <= 0.0f) return;
    const f32 margin = 40.0f;
    const f32 x = (state->viewport_rect.w - margin * 2.0f) / (world_rect.w > 1.0f ? world_rect.w : 1.0f);
    const f32 y = (state->viewport_rect.h - margin * 2.0f) / (world_rect.h > 1.0f ? world_rect.h : 1.0f);
    f32 z = x < y ? x : y;
    if (z > 1.0f) z = 1.0f;  // one small node isn't blown up
    if (z < UI_GRAPH_MIN_ZOOM) z = UI_GRAPH_MIN_ZOOM;
    state->zoom = z;
    state->pan.x = state->viewport_rect.w * 0.5f - (world_rect.x + world_rect.w * 0.5f) * z;
    state->pan.y = state->viewport_rect.h * 0.5f - (world_rect.y + world_rect.h * 0.5f) * z;
}

void ui_graph_move_begin(UI_GRAPH_STATE* state) {
    if (!state) return;
    state->is_moving = true;
    state->move_axis = 0;
    state->move_from = ui_graph_pointer_world(state);
    state->move_applied = (Vector2){{{0.0f, 0.0f}}};
}

static void nodes_move_to(UI_GRAPH_STATE* state, const UI_GRAPH_NODE* nodes, u32 count, f32 x, f32 y) {
    for (u32 i = 0; i < count; ++i) {
        if (!nodes[i].position || !nodes[i].is_selected || !*nodes[i].is_selected) continue;
        nodes[i].position->x += x - state->move_applied.x;
        nodes[i].position->y += y - state->move_applied.y;
    }
    state->move_applied = (Vector2){{{x, y}}};
}

static void nodes_show(UI_GRAPH_STATE* state, const UI_GRAPH_NODE* nodes, u32 count, b8 only_selected) {
    f32 left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
    b8 has_any = false;
    for (u32 i = 0; i < count; ++i) {
        const UI_GRAPH_NODE* node = &nodes[i];
        if (!node->position || (only_selected && !(node->is_selected && *node->is_selected))) continue;
        const f32 x = node->position->x, y = node->position->y;
        if (!has_any || x < left) left = x;
        if (!has_any || y < top) top = y;
        if (!has_any || x + node->size.x > right) right = x + node->size.x;
        if (!has_any || y + node->size.y > bottom) bottom = y + node->size.y;
        has_any = true;
    }
    if (has_any) ui_graph_show(state, (UI_RECT){left, top, right - left, bottom - top});
    else if (only_selected) nodes_show(state, nodes, count, false);
}

// Not when a window that is in front of the graph has the pointer.
static b8 pointer_is_over(const UI_CONTEXT* context, const UI_BOX* graph) {
    const Vector2 at = ui_box_local_pointer(graph);
    if (!context->pointer_present || at.x < 0.0f || at.y < 0.0f || at.x >= graph->rect.w || at.y >= graph->rect.h) return false;
    const UI_BOX* box = context->hot_id == UI_ID_NONE ? graph : ui_box_from_id(context->hot_id);
    while (box && box != graph) box = box->parent == UI_INDEX_NONE ? 0 : &context->boxes[box->parent];
    return box == graph;
}

static E_UI_GRAPH_KEY move_update(UI_CONTEXT* context, UI_GRAPH_STATE* state, const UI_GRAPH_NODE* nodes, u32 count) {
    b8 is_kept = context->press_started, is_dropped = false;
    u32 event_count = 0;
    const UI_KEY_EVENT* events = ui_key_events_get(&event_count);
    for (u32 i = 0; i < event_count; ++i) {
        if (events[i].type == UI_KEY_EVENT_KEY) {
            is_kept |= events[i].key == UI_KEY_ENTER || events[i].key == UI_KEY_SPACE;
            is_dropped |= events[i].key == UI_KEY_ESCAPE;
        } else if (events[i].type == UI_KEY_EVENT_CHAR) {
            const u32 axis = events[i].codepoint == 'x' ? 1 : events[i].codepoint == 'y' ? 2 : 0;
            if (axis) state->move_axis = state->move_axis == axis ? 0 : axis;  // again: both
        }
    }
    const Vector2 at = ui_graph_pointer_world(state);
    if (is_dropped) nodes_move_to(state, nodes, count, 0.0f, 0.0f);
    else nodes_move_to(state, nodes, count, state->move_axis == 2 ? 0.0f : at.x - state->move_from.x, state->move_axis == 1 ? 0.0f : at.y - state->move_from.y);
    if (!is_kept && !is_dropped) return UI_GRAPH_KEY_NONE;
    state->is_moving = state->panning = false;
    if (context->press_started) {
        state->ignores_press = true;
        ui_pointer_cancel();
    }
    return is_dropped || (state->move_applied.x == 0.0f && state->move_applied.y == 0.0f) ? UI_GRAPH_KEY_NONE : UI_GRAPH_KEY_MOVED;
}

E_UI_GRAPH_KEY ui_graph_keys(UI_GRAPH_STATE* state, UI_BOX* graph, const UI_GRAPH_NODE* nodes, u32 count) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !state || !graph || (count && !nodes)) return UI_GRAPH_KEY_NONE;
    if (state->is_moving) return move_update(context, state, nodes, count);
    const UI_BOX* focused = ui_box_from_id(ui_focus_get());
    graph->flags |= UI_BOX_FLAG_FOCUSABLE;
    if (context->nav_active || (focused && focused->role == UI_ROLE_TEXT_INPUT) || ui_popup_top() != UI_ID_NONE || ui_modal_is_active()) return UI_GRAPH_KEY_NONE;
    if (!pointer_is_over(context, graph)) {
        if (focused == graph && !context->pointer_down) ui_focus_set(UI_ID_NONE);
        return UI_GRAPH_KEY_NONE;
    }
    // Keys only come to something with the focus.
    if (focused != graph && !context->pointer_down) ui_focus_set(graph->id);
    if (state->linking || state->dragging_node) return UI_GRAPH_KEY_NONE;
    b8 has_selected = false, has_all = true;
    for (u32 i = 0; i < count; ++i) {
        if (!nodes[i].position || !nodes[i].is_selected) continue;
        has_selected |= *nodes[i].is_selected;
        has_all &= *nodes[i].is_selected;
    }
    u32 event_count = 0;
    const UI_KEY_EVENT* events = ui_key_events_get(&event_count);
    for (u32 i = 0; i < event_count; ++i) {
        const UI_KEY_EVENT* event = &events[i];
        if (event->type == UI_KEY_EVENT_KEY) {
            if (event->key == UI_KEY_HOME) nodes_show(state, nodes, count, false);
            else if (event->key == UI_KEY_DELETE && has_selected) return UI_GRAPH_KEY_DELETE;
            continue;
        }
        if (event->type != UI_KEY_EVENT_CHAR) continue;
        switch (event->codepoint) {
            case 'a':
                for (u32 n = 0; n < count; ++n) if (nodes[n].position && nodes[n].is_selected) *nodes[n].is_selected = !has_all;
                return UI_GRAPH_KEY_SELECTED;
            case 'g':
                if (has_selected) ui_graph_move_begin(state);
                return UI_GRAPH_KEY_NONE;
            case 'f': nodes_show(state, nodes, count, true); break;
            case 'A': return UI_GRAPH_KEY_ADD;
            case 'D':
                if (has_selected) return UI_GRAPH_KEY_DUPLICATE;
                break;
            case 'x':
                if (has_selected) return UI_GRAPH_KEY_DELETE;
                break;
            default: break;
        }
    }
    return UI_GRAPH_KEY_NONE;
}
//END Keys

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

void ui_graph_arrow(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color, f32 curve_offset) {
    if (!paint) return;
    f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 px = state ? state->pan.x : 0.0f;
    f32 py = state ? state->pan.y : 0.0f;
    f32 x0 = from_world.x * z + px, y0 = from_world.y * z + py;
    f32 x3 = to_world.x * z + px, y3 = to_world.y * z + py;
    f32 dx = x3 - x0, dy = y3 - y0;
    f32 len = sqrtf(dx * dx + dy * dy);
    if (len < 1.0f) return;
    f32 ux = dx / len, uy = dy / len;
    f32 nx = -uy, ny = ux;
    f32 off = curve_offset * z;
    f32 tip_x, tip_y;
    if (abs_f32(off) > 0.5f) {
        f32 cx1 = x0 + dx * 0.33f + nx * off;
        f32 cy1 = y0 + dy * 0.33f + ny * off;
        f32 cx2 = x0 + dx * 0.67f + nx * off;
        f32 cy2 = y0 + dy * 0.67f + ny * off;
        ui_paint_bezier(paint, x0, y0, cx1, cy1, cx2, cy2, x3, y3, thickness * z, color);
        // Evaluate cubic Bezier at t = 0.5.
        tip_x = 0.125f * x0 + 0.375f * cx1 + 0.375f * cx2 + 0.125f * x3;
        tip_y = 0.125f * y0 + 0.375f * cy1 + 0.375f * cy2 + 0.125f * y3;
        // Tangent at t = 0.5.
        f32 tx = 0.75f * (cx1 - x0) + 1.5f * (cx2 - cx1) + 0.75f * (x3 - cx2);
        f32 ty = 0.75f * (cy1 - y0) + 1.5f * (cy2 - cy1) + 0.75f * (y3 - cy2);
        f32 tlen = sqrtf(tx * tx + ty * ty);
        if (tlen > 0.001f) {
            ux = tx / tlen;
            uy = ty / tlen;
            nx = -uy;
            ny = ux;
        }
    } else {
        ui_paint_line(paint, x0, y0, x3, y3, thickness * z, color);
        tip_x = (x0 + x3) * 0.5f;
        tip_y = (y0 + y3) * 0.5f;
    }
    f32 head = (7.5f + thickness) * z;
    f32 wing = head * 0.58f;
    f32 bx = tip_x - ux * head, by = tip_y - uy * head;
    ui_paint_line(paint, bx + nx * wing, by + ny * wing, tip_x, tip_y, thickness * z, color);
    ui_paint_line(paint, bx - nx * wing, by - ny * wing, tip_x, tip_y, thickness * z, color);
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
    const b8 is_touch = graph_is_touch();
    const f32 hdr_px = is_touch ? ((graph_header_height() * z < UI_GRAPH_TOUCH_MIN) ? UI_GRAPH_TOUCH_MIN : graph_header_height() * z) : (UI_GRAPH_HEADER_HEIGHT * z);
    UI_BOX* header = ui_box_begin("##gheader", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (header) {
        UI_SIGNAL hsig = ui_box_signal(header);
        header->layout.axis = UI_AXIS_X;
        header->layout.cross_align = UI_ALIGN_CENTER;
        header->layout.gap = 4.0f * z;
        header->layout.padding = (UI_EDGES){6.0f * z, is_touch ? 0.0f : 2.0f * z, 6.0f * z, is_touch ? 0.0f : 2.0f * z};
        header->size[UI_AXIS_X] = UI_GROW(1);
        header->size[UI_AXIS_Y] = UI_FIXED(hdr_px);
        header->style.background = header_color;
        header->style.corner_radius = is_collapsed ? 5.0f * z : 4.0f * z;

        if (collapsed) {
            UI_BOX* toggle = ui_box_make("##gcollapse", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            if (toggle) {
                UI_SIGNAL tsig = ui_box_signal(toggle);
                toggle->role = UI_ROLE_BUTTON;
                toggle->aria_label = title ? title : "Node";
                toggle->aria_state = UI_ARIA_CAN_EXPAND | (is_collapsed ? 0 : UI_ARIA_EXPANDED);
                toggle->size[UI_AXIS_X] = UI_FIXED(is_touch ? 36.0f * z : 16.0f * z);
                toggle->size[UI_AXIS_Y] = UI_FIXED(is_touch ? hdr_px : 18.0f * z);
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
            if (hsig.press_started && !state->ignores_press) {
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

static b8 socket_row_begin_internal(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos, b8 leave_open, b8* out_interacted) {
    if (out_interacted) *out_interacted = false;
    if (!state) return false;
    u32 row_idx = state->current_node_row_idx++;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    Color col = type == UI_SOCKET_CUSTOM ? custom_color : ui_socket_type_color(type);

    f32 anchor_x = is_output ? (state->current_node_world_pos.x + state->current_node_world_w) : state->current_node_world_pos.x;
    f32 anchor_y = ui_graph_socket_anchor_y(state, state->current_node_world_pos.y, state->current_node_collapsed, row_idx);
    Vector2 anchor_world = {{{anchor_x, anchor_y}}};
    if (out_world_pos) *out_world_pos = anchor_world;

    if (state->current_node_collapsed) {
        return false;
    }

    UI_CONTEXT* context = ui_context_get_current();
    b8 interacted = false;
    const b8 is_touch = graph_is_touch();
    const f32 row_px = is_touch ? ((graph_row_height() * z < UI_GRAPH_TOUCH_MIN) ? UI_GRAPH_TOUCH_MIN : graph_row_height() * z) : (UI_GRAPH_ROW_HEIGHT * z);

    ui_push_id_u64(((u64)socket_id << 1) | (is_output ? 1u : 0u));
    UI_BOX* row = ui_box_begin("##gsock_row", is_touch && !leave_open ? (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE) : 0);
    if (!row) {
        ui_pop_id();
        return false;
    }
    row->layout.axis = UI_AXIS_X;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = 6.0f * z;
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->size[UI_AXIS_Y] = UI_FIXED(row_px);
    if (is_touch && !leave_open) {
        row->role = UI_ROLE_BUTTON;
        row->aria_label = label ? label : is_output ? "Out" : "In";
    }
    UI_SIGNAL row_sig = is_touch && !leave_open ? ui_box_signal(row) : (UI_SIGNAL){0};

    if (is_output) {
        UI_BOX* text = ui_box_make("##gslbl", 0);
        if (text) {
            text->role = UI_ROLE_TEXT;
            text->size[UI_AXIS_X] = leave_open ? UI_FIT() : UI_GROW(1);
            text->style.text_color = (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
            text->style.font_size = quantize_font_size(is_touch ? 14.0f * z : 11.0f * z);
            ui_box_text_set(text, label ? label : "Out");
        }
    }

    const b8 dot_clickable = !is_touch || leave_open;
    UI_BOX* dot = ui_box_make("##gsdot", dot_clickable ? (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE) : 0);
    if (dot) {
        UI_SIGNAL sig = dot_clickable ? ui_box_signal(dot) : row_sig;
        f32 sz = (is_touch ? 14.0f : UI_GRAPH_SOCKET_SIZE) * z;
        if (dot_clickable) {
            dot->role = UI_ROLE_BUTTON;
            dot->aria_label = label ? label : is_output ? "Out" : "In";
        }
        dot->size[UI_AXIS_X] = UI_FIXED(sz);
        dot->size[UI_AXIS_Y] = UI_FIXED(sz);
        dot->style.corner_radius = sz * 0.5f;
        dot->style.background = is_linked ? col : (Color){{{col.r * 0.55f, col.g * 0.55f, col.b * 0.55f, 1.0f}}};
        dot->style.border_color = sig.hovered ? (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}} : (Color){{{0.08f, 0.08f, 0.09f, 1.0f}}};
        dot->style.border_width = sig.hovered ? 2.0f : 1.0f;

        // Start linking on press_started (RENDERED drag-to-connect).
        if (sig.press_started && !state->linking && !state->ignores_press) {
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
            text->size[UI_AXIS_X] = leave_open ? UI_FIT() : UI_GROW(1);
            text->style.text_color = (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
            text->style.font_size = quantize_font_size(is_touch ? 14.0f * z : 11.0f * z);
            ui_box_text_set(text, label ? label : "In");
        }
    }

    if (out_interacted) *out_interacted = interacted;
    if (!leave_open) {
        ui_box_end();  // row
        ui_pop_id();
    }
    return true;
}

b8 ui_graph_socket(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos) {
    b8 interacted = false;
    (void)socket_row_begin_internal(state, node_id, socket_id, is_output, type, custom_color, label, is_linked, out_world_pos, false, &interacted);
    return interacted;
}

b8 ui_graph_socket_row_begin(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos) {
    return socket_row_begin_internal(state, node_id, socket_id, is_output, type, custom_color, label, is_linked, out_world_pos, true, 0);
}

void ui_graph_socket_row_end(void) {
    ui_box_end();  // row
    ui_pop_id();
}

b8 ui_graph_link_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK* out_link) {
    if (!state || !state->has_link_event) return false;
    if (out_link) *out_link = state->link_event;
    state->has_link_event = false;
    return true;
}

b8 ui_graph_link_drop_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK_DROP* out_drop) {
    if (!state || !state->has_link_drop) return false;
    if (out_drop) *out_drop = state->link_drop;
    state->has_link_drop = false;
    return true;
}

void ui_graph_end(void) {
    ui_box_end();
}
