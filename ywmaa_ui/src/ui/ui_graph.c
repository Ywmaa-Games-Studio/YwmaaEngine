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

static b8 graph_uses_touch_sizing(const UI_GRAPH_STATE* state) {
    if (state && state->preset == UI_GRAPH_PRESET_TOUCH) return true;
    if (state && state->preset == UI_GRAPH_PRESET_BLENDER) return false;
    const UI_THEME* theme = ui_theme_get();
    return theme && theme->control_height >= UI_GRAPH_TOUCH_MIN;
}

E_UI_GRAPH_PRESET ui_graph_preset_resolve(const UI_GRAPH_STATE* state) {
    if (state && state->preset != UI_GRAPH_PRESET_AUTO) return state->preset;
    const UI_THEME* theme = ui_theme_get();
    if (theme && theme->control_height >= UI_GRAPH_TOUCH_MIN) return UI_GRAPH_PRESET_TOUCH;
    const UI_CONTEXT* context = ui_context_get_current();
    if (context && context->pointer_present && ui_pointer_drags_content(&context->pointer)) return UI_GRAPH_PRESET_TOUCH;
    return UI_GRAPH_PRESET_BLENDER;
}

void ui_graph_preset_set(UI_GRAPH_STATE* state, E_UI_GRAPH_PRESET preset) {
    if (!state) return;
    state->preset = preset;
    if (preset == UI_GRAPH_PRESET_TOUCH) {
        state->box_selecting = false;
        state->box_select_just_finished = false;
    }
}

static f32 graph_header_height(const UI_GRAPH_STATE* state) {
    return graph_uses_touch_sizing(state) ? UI_GRAPH_TOUCH_MIN : UI_GRAPH_HEADER_HEIGHT;
}

static f32 graph_row_height(const UI_GRAPH_STATE* state) {
    return graph_uses_touch_sizing(state) ? UI_GRAPH_TOUCH_MIN : UI_GRAPH_ROW_HEIGHT;
}

static E_UI_GRAPH_STYLE graph_theme_style(const UI_THEME* theme) {
    if (!theme) return UI_GRAPH_STYLE_BLENDER;
    if (theme->graph_style == UI_GRAPH_STYLE_UNREAL) return UI_GRAPH_STYLE_UNREAL;
    if (theme->graph_style == UI_GRAPH_STYLE_GODOT) return UI_GRAPH_STYLE_GODOT;
    return UI_GRAPH_STYLE_BLENDER;
}

static Color graph_bg_color(const UI_THEME* theme) {
    if (theme && theme->graph_background.a > 0.0f) return theme->graph_background;
    return (Color){{{0.11f, 0.11f, 0.12f, 1.0f}}};
}

static Color graph_grid_minor_color(const UI_THEME* theme) {
    if (theme && theme->graph_grid_minor.a > 0.0f) return theme->graph_grid_minor;
    return (Color){{{1.0f, 1.0f, 1.0f, 0.04f}}};
}

static Color graph_grid_major_color(const UI_THEME* theme) {
    if (theme && theme->graph_grid_major.a > 0.0f) return theme->graph_grid_major;
    return (Color){{{1.0f, 1.0f, 1.0f, 0.09f}}};
}

static Color graph_node_bg_color(const UI_THEME* theme) {
    if (theme && theme->graph_node_bg.a > 0.0f) return theme->graph_node_bg;
    return (Color){{{0.14f, 0.14f, 0.16f, 0.94f}}};
}

static Color graph_node_border_color(const UI_THEME* theme) {
    if (theme && theme->graph_node_border.a > 0.0f) return theme->graph_node_border;
    return (Color){{{0.08f, 0.08f, 0.09f, 0.95f}}};
}

static Color graph_node_selected_color(const UI_THEME* theme) {
    if (theme && theme->graph_node_selected.a > 0.0f) return theme->graph_node_selected;
    return (Color){{{0.94f, 0.56f, 0.19f, 1.0f}}};
}

static Color graph_selection_fill_color(const UI_THEME* theme) {
    if (theme && theme->graph_selection_fill.a > 0.0f) return theme->graph_selection_fill;
    return (Color){{{0.30f, 0.56f, 0.96f, 0.18f}}};
}

static b8 graph_is_light_bg(const UI_THEME* theme) {
    const Color bg = graph_bg_color(theme);
    return (bg.r + bg.g + bg.b) > 1.5f;
}

static f32 graph_wire_curvature(const UI_THEME* theme, E_UI_GRAPH_STYLE style) {
    if (theme && theme->graph_wire_curvature > 0.0f) return theme->graph_wire_curvature;
    switch (style) {
        case UI_GRAPH_STYLE_UNREAL: return 0.45f;
        case UI_GRAPH_STYLE_GODOT:  return 0.36f;
        default:                    return 0.58f;
    }
}

f32 ui_graph_socket_anchor_y(const UI_GRAPH_STATE* state, f32 node_y, b8 collapsed, u32 row_idx) {
    const f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    if (!graph_uses_touch_sizing(state)) {
        return collapsed
                   ? (node_y + UI_GRAPH_HEADER_HEIGHT * 0.5f)
                   : (node_y + UI_GRAPH_HEADER_HEIGHT + UI_GRAPH_BODY_PAD_TOP + ((f32)row_idx + 0.5f) * UI_GRAPH_ROW_HEIGHT);
    }
    const f32 hdr_h = graph_header_height(state);
    const f32 row_h = graph_row_height(state);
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
        case UI_SOCKET_EXEC:   return (Color){{{0.96f, 0.96f, 0.98f, 1.0f}}};  // crisp white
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
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_CLIP | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_ZOOM | UI_BOX_FLAG_CONTEXT_MENU);
    if (!box) return 0;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    // Theme-aware node editor backdrop.
    box->style.background = graph_bg_color(theme);
    box->style.border_color = theme && theme->panel_border.a > 0.0f ? theme->panel_border : (Color){{{0.20f, 0.20f, 0.22f, 1.0f}}};
    box->style.border_width = theme && theme->border_width > 0.0f ? theme->border_width : 1.0f;
    box->style.corner_radius = theme ? theme->corner_radius : 4.0f;

    if (state && context) {
        if (state->zoom <= 0.0f) state->zoom = 1.0f;
        const b8 touch_gestures = ui_graph_preset_resolve(state) == UI_GRAPH_PRESET_TOUCH;
        state->ignores_press = false;
        state->viewport_rect = box->rect;
        if (state->viewport_rect.w <= 0.0f) state->viewport_rect.w = 600.0f;
        if (state->viewport_rect.h <= 0.0f) state->viewport_rect.h = 300.0f;
        state->graph_screen_origin = (Vector2){{{box->rect.x, box->rect.y}}};
        // A wire or marquee that the first of two zooming fingers began is dropped, not connected or cut.
        if (context->fingers_ignored) {
            if (state->prev_pointer_down) state->linking = false;
            state->prev_pointer_down = false;
            state->box_selecting = false;
            state->panning = false;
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

        // Track if user moved pointer while linking (distinguishes drag-to-connect from click/tap-to-connect).
        if (state->linking) {
            const f32 move_thresh = touch_gestures ? 12.0f : 5.0f;
            f32 dx = context->pointer.position.x - state->link_start_pointer.x;
            f32 dy = context->pointer.position.y - state->link_start_pointer.y;
            if (abs_f32(dx) + abs_f32(dy) > move_thresh) {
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

        // Right-click (desktop) cancels active G-move or linking without opening the context menu.
        const b8 right_down = context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_RIGHT) != 0;
        const b8 right_started = right_down && !state->prev_right_down;
        state->prev_right_down = right_down;
        if (right_started && state->is_moving) {
            state->move_cancelled_by_right = true;
            state->suppress_context_menu = true;
        } else if (right_started && state->linking) {
            state->linking = false;
            state->suppress_context_menu = true;
        }

        // Right-click (desktop), long-press (touch), Menu key, or HTML contextmenu.
        Vector2 ctx_pt = {0};
        if (ui_context_menu_requested(box, &ctx_pt)) {
            if (state->is_moving) {
                state->move_cancelled_by_right = true;
            } else if (!state->suppress_context_menu) {
                state->panning = false;
                state->mid_panning = false;
                state->box_selecting = false;
                state->linking = false;
                state->is_moving = false;
                state->has_context_menu = true;
                state->context_menu_screen_pos = ctx_pt;
                const f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
                state->context_menu_world_pos = (Vector2){{{
                    (ctx_pt.x - state->graph_screen_origin.x - state->pan.x) / z,
                    (ctx_pt.y - state->graph_screen_origin.y - state->pan.y) / z
                }}};
            }
        }
        if (!right_down) state->suppress_context_menu = false;

        UI_SIGNAL sig = ui_box_signal(box);

        // Clicking empty graph background cancels linking.
        b8 cancelled_link = false;
        if (sig.clicked && state->linking && !state->link_started_this_frame) {
            state->linking = false;
            cancelled_link = true;
        }

        // Pan via middle-mouse drag anywhere over graph (Blender-style), one-finger pan (Touch),
        // or box-select with LMB drag on empty canvas (Blender desktop preset).
        const b8 mid_down = context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_MIDDLE) != 0;
        const Vector2 local_ptr = ui_box_local_pointer(box);
        if (!state->dragging_node && !state->linking && !state->is_moving && !state->has_context_menu) {
            f32 dx = 0.0f, dy = 0.0f;
            if (mid_down && !state->mid_panning && pointer_is_over(context, box)) {
                state->mid_panning = true;
                state->panning = false;
                state->box_selecting = false;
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
                    state->box_selecting = false;
                } else if (touch_gestures) {
                    state->box_selecting = false;
                    if (sig.press_started) {
                        state->panning = true;
                        state->pan_moved = false;
                        state->pan_last = context->pointer.position;
                    } else if (sig.pressed && state->panning) {
                        const f32 mdx = context->pointer.position.x - state->pan_last.x;
                        const f32 mdy = context->pointer.position.y - state->pan_last.y;
                        state->pan.x += mdx;
                        state->pan.y += mdy;
                        state->pan_last = context->pointer.position;
                        if (abs_f32(mdx) + abs_f32(mdy) > 6.0f) state->pan_moved = true;
                    } else if (!sig.pressed) {
                        if (sig.clicked && !state->pan_moved && !state->ignores_press && !cancelled_link) {
                            state->clear_selection_requested = true;
                        }
                        state->panning = false;
                    }
                } else {
                    const b8 pan_mod = (context->input.modifiers & UI_MODIFIER_WORD) != 0;
                    if (sig.press_started) {
                        if (pan_mod) {
                            state->panning = true;
                            state->box_selecting = false;
                            state->pan_last = context->pointer.position;
                        } else {
                            state->panning = false;
                            state->box_selecting = true;
                            state->box_select_additive = (context->input.modifiers & UI_MODIFIER_SHIFT) != 0;
                            state->box_select_start = local_ptr;
                            state->box_select_end = local_ptr;
                        }
                    } else if (sig.pressed && state->panning) {
                        state->pan.x += context->pointer.position.x - state->pan_last.x;
                        state->pan.y += context->pointer.position.y - state->pan_last.y;
                        state->pan_last = context->pointer.position;
                    } else if (sig.pressed && state->box_selecting) {
                        state->box_select_end = local_ptr;
                    } else if (!sig.pressed) {
                        if (state->box_selecting) {
                            const f32 bw = abs_f32(state->box_select_end.x - state->box_select_start.x);
                            const f32 bh = abs_f32(state->box_select_end.y - state->box_select_start.y);
                            if (bw > 4.0f || bh > 4.0f) {
                                const f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
                                const f32 x0 = state->box_select_start.x < state->box_select_end.x ? state->box_select_start.x : state->box_select_end.x;
                                const f32 y0 = state->box_select_start.y < state->box_select_end.y ? state->box_select_start.y : state->box_select_end.y;
                                const f32 x1 = state->box_select_start.x > state->box_select_end.x ? state->box_select_start.x : state->box_select_end.x;
                                const f32 y1 = state->box_select_start.y > state->box_select_end.y ? state->box_select_start.y : state->box_select_end.y;
                                state->box_select_world = (UI_RECT){
                                    (x0 - state->pan.x) / z,
                                    (y0 - state->pan.y) / z,
                                    (x1 - x0) / z,
                                    (y1 - y0) / z,
                                };
                                state->box_select_just_finished = true;
                            } else if (!state->box_select_additive && !state->ignores_press && !cancelled_link) {
                                state->clear_selection_requested = true;
                            }
                            state->box_selecting = false;
                        }
                        state->panning = false;
                    }
                }
            }
        } else {
            if (!mid_down) state->mid_panning = false;
            if (!context->pointer_down) {
                state->panning = false;
                state->box_selecting = false;
            }
        }

        UI_ZOOM zoom;
        if (ui_box_zoom(box, &zoom)) {
            state->box_selecting = false;
            state->panning = false;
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
    if (state->move_cancelled_by_right) {
        is_dropped = true;
        state->move_cancelled_by_right = false;
    }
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
    if (state->box_select_just_finished) {
        state->box_select_just_finished = false;
        const UI_RECT sel = state->box_select_world;
        for (u32 i = 0; i < count; ++i) {
            if (!nodes[i].position || !nodes[i].is_selected) continue;
            const f32 nx = nodes[i].position->x, ny = nodes[i].position->y;
            const f32 nw = nodes[i].size.x, nh = nodes[i].size.y;
            const b8 hit = nx < sel.x + sel.w && nx + nw > sel.x && ny < sel.y + sel.h && ny + nh > sel.y;
            if (state->box_select_additive) {
                if (hit) *nodes[i].is_selected = true;
            } else {
                *nodes[i].is_selected = hit;
            }
        }
        return UI_GRAPH_KEY_SELECTED;
    }
    if (state->clear_selection_requested) {
        state->clear_selection_requested = false;
        b8 any_was = false;
        for (u32 i = 0; i < count; ++i) {
            if (!nodes[i].position || !nodes[i].is_selected) continue;
            if (*nodes[i].is_selected) {
                *nodes[i].is_selected = false;
                any_was = true;
            }
        }
        if (any_was) return UI_GRAPH_KEY_SELECTED;
    }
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
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 w = viewport_rect.w > 0.0f ? viewport_rect.w : 600.0f;
    f32 h = viewport_rect.h > 0.0f ? viewport_rect.h : 300.0f;

    Color minor_col = graph_grid_minor_color(theme);
    Color major_col = graph_grid_major_color(theme);

    if (style == UI_GRAPH_STYLE_BLENDER) {
        // Blender-style dot grid. Stay bounded even in small paint buffers (e.g. 256-cmd tests).
        const u32 cap_limit = (paint->capacity * 3) / 4;
        const u32 max_dots = cap_limit < 380 ? cap_limit : 380;
        if (z >= 0.45f) {
            f32 step = 24.0f * z;
            while (step < 8.0f) step *= 2.0f;
            while (((w / step) + 1.0f) * ((h / step) + 1.0f) > (f32)max_dots) step *= 2.0f;
            f32 ox = state->pan.x;
            while (ox < 0.0f) ox += step;
            while (ox >= step) ox -= step;
            f32 oy = state->pan.y;
            while (oy < 0.0f) oy += step;
            while (oy >= step) oy -= step;
            u32 emitted = 0;
            for (f32 y = oy; y <= h && emitted < max_dots; y += step) {
                for (f32 x = ox; x <= w && emitted < max_dots; x += step) {
                    ui_paint_rect(paint, x - 1.0f, y - 1.0f, 2.0f, 2.0f, 0.0f, minor_col);
                    emitted++;
                }
            }
        } else {
            f32 major = 120.0f * z;
            while (major < 72.0f) major *= 2.0f;
            while (((w / major) + 1.0f) * ((h / major) + 1.0f) > (f32)max_dots) major *= 2.0f;
            f32 ox = state->pan.x;
            while (ox < 0.0f) ox += major;
            while (ox >= major) ox -= major;
            f32 oy = state->pan.y;
            while (oy < 0.0f) oy += major;
            while (oy >= major) oy -= major;
            u32 emitted = 0;
            for (f32 y = oy; y <= h && emitted < max_dots; y += major) {
                for (f32 x = ox; x <= w && emitted < max_dots; x += major) {
                    ui_paint_rect(paint, x - 1.0f, y - 1.0f, 2.0f, 2.0f, 0.0f, major_col);
                    emitted++;
                }
            }
        }
        return;
    }

    f32 minor_step = 20.0f;
    f32 major_step = 100.0f;
    f32 major_thick = 1.25f;
    if (style == UI_GRAPH_STYLE_UNREAL) {
        minor_step = 16.0f;
        major_step = 128.0f;
        major_thick = 1.5f;
    }

    // Minor grid lines, skipped when zoomed far out to stay bounded.
    if (z >= 0.45f) {
        f32 step = minor_step * z;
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

    // Major grid lines.
    f32 major = major_step * z;
    if (major >= 8.0f) {
        f32 ox = state->pan.x;
        while (ox < 0.0f) ox += major;
        while (ox >= major) ox -= major;
        u32 count = 0;
        for (f32 x = ox; x <= w && count < 80; x += major, ++count) {
            ui_paint_line(paint, x, 0.0f, x, h, major_thick, major_col);
        }
        f32 oy = state->pan.y;
        while (oy < 0.0f) oy += major;
        while (oy >= major) oy -= major;
        count = 0;
        for (f32 y = oy; y <= h && count < 80; y += major, ++count) {
            ui_paint_line(paint, 0.0f, y, w, y, major_thick, major_col);
        }
    }
}

void ui_graph_draw_selection_box(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state) {
    if (!paint || !state || !state->box_selecting) return;
    const f32 x0 = state->box_select_start.x < state->box_select_end.x ? state->box_select_start.x : state->box_select_end.x;
    const f32 y0 = state->box_select_start.y < state->box_select_end.y ? state->box_select_start.y : state->box_select_end.y;
    const f32 w = abs_f32(state->box_select_end.x - state->box_select_start.x);
    const f32 h = abs_f32(state->box_select_end.y - state->box_select_start.y);
    if (w <= 4.0f && h <= 4.0f) return;
    const UI_THEME* theme = ui_theme_get();
    const f32 radius = (theme && theme->corner_radius <= 0.0f) ? 0.0f : 2.0f;
    ui_paint_rect(paint, x0, y0, w, h, radius, graph_selection_fill_color(theme));
    ui_paint_rect_outline(paint, x0, y0, w, h, radius, 1.5f, graph_node_selected_color(theme));
}

void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color) {
    if (!paint) return;
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const f32 curv = graph_wire_curvature(theme, style);
    f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 px = state ? state->pan.x : 0.0f;
    f32 py = state ? state->pan.y : 0.0f;
    f32 x0 = from_world.x * z + px, y0 = from_world.y * z + py;
    f32 x3 = to_world.x * z + px, y3 = to_world.y * z + py;
    f32 dist = abs_f32(x3 - x0);
    f32 handle = dist * curv;
    if (style == UI_GRAPH_STYLE_UNREAL) {
        const f32 min_h = (x3 < x0 ? 48.0f : 32.0f) * z;
        if (handle < min_h) handle = min_h;
        // Subtle Blueprint casing/shadow pass behind the colored wire when paint buffer has room.
        if (paint->count + 2 <= paint->capacity) {
            const Color casing = graph_is_light_bg(theme)
                                     ? (Color){{{1.0f, 1.0f, 1.0f, 0.35f}}}
                                     : (Color){{{0.0f, 0.0f, 0.0f, 0.45f}}};
            ui_paint_bezier(paint, x0, y0, x0 + handle, y0, x3 - handle, y3, x3, y3, (thickness + 2.0f) * z, casing);
        }
    } else if (style == UI_GRAPH_STYLE_GODOT) {
        if (handle < 24.0f * z) handle = 24.0f * z;
    } else {
        handle += abs_f32(y3 - y0) * 0.04f;
        if (handle < 30.0f * z) handle = 30.0f * z;
    }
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
    if (!context->pointer_present) {
        // Finger lifted during Touch tap-to-connect: highlight the armed source socket.
        const f32 sx = state->link_from_world.x * z + state->pan.x;
        const f32 sy = state->link_from_world.y * z + state->pan.y;
        ui_paint_circle(paint, sx, sy, 8.0f * z, state->link_color);
        return;
    }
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
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const b8 angular = theme && theme->corner_radius <= 0.0f;
    const b8 is_touch = graph_uses_touch_sizing(state);
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    b8 is_collapsed = collapsed && *collapsed;

    // Conservative culling box (real height may be smaller/larger depending on sockets).
    f32 cull_h = is_collapsed ? graph_header_height(state) : (is_touch ? 520.0f : 260.0f);
    UI_RECT world_rect = {world_pos->x, world_pos->y, world_width, cull_h};
    if (!ui_graph_node_visible(state, world_rect, state->viewport_rect)) {
        return false;
    }

    UI_RECT local = ui_graph_world_to_local(state, world_rect);
    UI_CONTEXT* context = ui_context_get_current();

    ui_push_id_u64(node_id);
    UI_BOX* node = ui_box_begin("##gnode", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (!node) {
        ui_pop_id();
        return false;
    }
    UI_SIGNAL nsig = ui_box_signal(node);
    const Color node_bg = graph_node_bg_color(theme);
    const Color node_border = graph_node_border_color(theme);
    const Color sel_col = graph_node_selected_color(theme);
    const f32 base_radius = angular ? 0.0f : (style == UI_GRAPH_STYLE_UNREAL ? 8.0f : style == UI_GRAPH_STYLE_GODOT ? 4.0f : 5.0f) * z;
    node->layout.axis = UI_AXIS_Y;
    node->layout.float_offset = (Vector2){{{local.x, local.y}}};
    node->size[UI_AXIS_X] = UI_FIXED(local.w);
    node->style.background = node_bg;
    node->style.border_color = selected ? sel_col : node_border;
    if (style == UI_GRAPH_STYLE_UNREAL) {
        node->style.border_width = selected ? 2.5f : 1.0f;
        if (theme) node->style.shadow = theme->popup_shadow;
    } else if (style == UI_GRAPH_STYLE_GODOT) {
        node->style.border_width = selected ? 2.0f : 1.5f;
    } else {
        node->style.border_width = selected ? 1.5f : 1.0f;
        if (theme) node->style.shadow = theme->popup_shadow;
    }
    node->style.corner_radius = base_radius;

    // Colored header bar (clicks/drags bubble to the whole node on both RENDERED and HTML).
    const f32 hdr_px = is_touch ? ((graph_header_height(state) * z < UI_GRAPH_TOUCH_MIN) ? UI_GRAPH_TOUCH_MIN : graph_header_height(state) * z) : (UI_GRAPH_HEADER_HEIGHT * z);
    UI_BOX* header = ui_box_begin("##gheader", 0);
    if (header) {
        header->layout.axis = UI_AXIS_X;
        header->layout.cross_align = UI_ALIGN_CENTER;
        header->layout.gap = 4.0f * z;
        header->layout.padding = (UI_EDGES){6.0f * z, is_touch ? 0.0f : 2.0f * z, 6.0f * z, is_touch ? 0.0f : 2.0f * z};
        header->size[UI_AXIS_X] = UI_GROW(1);
        header->size[UI_AXIS_Y] = UI_FIXED(hdr_px);
        header->style.background = header_color;
        if (style == UI_GRAPH_STYLE_UNREAL) {
            const Color header_end = (Color){{{
                header_color.r + (node_bg.r - header_color.r) * 0.40f,
                header_color.g + (node_bg.g - header_color.g) * 0.40f,
                header_color.b + (node_bg.b - header_color.b) * 0.40f,
                1.0f
            }}};
            ui_box_gradient_set(header, UI_GRADIENT_RIGHT, header_color, header_end);
        }
        header->style.corner_radius = angular ? 0.0f : (is_collapsed ? base_radius : (base_radius > 1.0f ? base_radius - 1.0f : base_radius));

        if (collapsed) {
            UI_BOX* toggle = ui_box_make("##gcollapse", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            if (toggle) {
                UI_SIGNAL tsig = ui_box_signal(toggle);
                toggle->role = UI_ROLE_BUTTON;
                toggle->aria_label = title ? title : "Node";
                toggle->aria_state = UI_ARIA_CAN_EXPAND | (is_collapsed ? 0 : UI_ARIA_EXPANDED);
                toggle->size[UI_AXIS_X] = UI_FIXED(is_touch ? UI_GRAPH_TOUCH_MIN : 16.0f * z);
                toggle->size[UI_AXIS_Y] = UI_FIXED(is_touch ? hdr_px : 18.0f * z);
                toggle->style.background = (style == UI_GRAPH_STYLE_BLENDER) ? (Color){{{0.0f, 0.0f, 0.0f, 0.0f}}} : (Color){{{0.0f, 0.0f, 0.0f, 0.18f}}};
                toggle->style.corner_radius = angular ? 0.0f : 3.0f * z;
                toggle->style.text_color = (Color){{{0.95f, 0.95f, 0.95f, 1.0f}}};
                toggle->style.font_size = quantize_font_size(is_touch ? 14.0f : 10.0f * z);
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

        ui_box_end();  // header
    }

    // Whole-node selection and dragging (HTML external drag + RENDERED pointer capture).
    f32 dx = 0.0f, dy = 0.0f;
    if (ui_box_external_drag(node, &dx, &dy)) {
        world_pos->x += dx / z;
        world_pos->y += dy / z;
        node->layout.float_offset = (Vector2){{{world_pos->x * z + state->pan.x, world_pos->y * z + state->pan.y}}};
        if (out_clicked) *out_clicked = true;
    } else if (context) {
        if (nsig.press_started && !state->ignores_press) {
            state->dragging_node = true;
            state->drag_node_id = node_id;
            state->node_drag_last = context->pointer.position;
            ui_capture_set(node->id);
            ui_edit_begin(node->id);
            if (out_clicked) *out_clicked = true;
        } else if (nsig.pressed && state->dragging_node && state->drag_node_id == node_id) {
            f32 mdx = context->pointer.position.x - state->node_drag_last.x;
            f32 mdy = context->pointer.position.y - state->node_drag_last.y;
            world_pos->x += mdx / z;
            world_pos->y += mdy / z;
            state->node_drag_last = context->pointer.position;
            node->layout.float_offset = (Vector2){{{world_pos->x * z + state->pan.x, world_pos->y * z + state->pan.y}}};
        } else if (!context->pointer_down && state->dragging_node && state->drag_node_id == node_id) {
            state->dragging_node = false;
            ui_capture_set(UI_ID_NONE);
            ui_edit_commit(node->id);
        }
        if (nsig.clicked && out_clicked) *out_clicked = true;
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
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const b8 angular = theme && theme->corner_radius <= 0.0f;
    const b8 light_bg = graph_is_light_bg(theme);
    const Color label_col = (theme && theme->text.a > 0.0f) ? theme->text : (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
    const Color sel_col = graph_node_selected_color(theme);
    const b8 is_active_source = state->linking && state->link_from_node == node_id &&
                                state->link_from_socket == socket_id && state->link_from_is_output == is_output;
    b8 interacted = false;
    const b8 is_touch = graph_uses_touch_sizing(state);
    const f32 row_px = is_touch ? ((graph_row_height(state) * z < UI_GRAPH_TOUCH_MIN) ? UI_GRAPH_TOUCH_MIN : graph_row_height(state) * z) : (UI_GRAPH_ROW_HEIGHT * z);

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
    const b8 blender_edge_socket = (style == UI_GRAPH_STYLE_BLENDER) && !is_touch;
    if (blender_edge_socket) {
        row->layout.padding = (UI_EDGES){is_output ? 0.0f : 4.0f * z, 0.0f, is_output ? 4.0f * z : 0.0f, 0.0f};
    }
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
            if (!leave_open) text->style.text_align = UI_TEXT_ALIGN_END;
            text->style.text_color = label_col;
            text->style.font_size = quantize_font_size(is_touch ? 14.0f * z : 11.0f * z);
            ui_box_text_set(text, label ? label : "Out");
        }
    }

    const b8 use_touch_wrap = is_touch && leave_open;
    const b8 use_hit_wrap = use_touch_wrap || blender_edge_socket;
    const b8 dot_clickable = !is_touch && !blender_edge_socket;
    UI_BOX* hit_wrap = 0;
    UI_SIGNAL sig = row_sig;
    const f32 sz = (is_touch ? 14.0f : UI_GRAPH_SOCKET_SIZE) * z;
    if (use_hit_wrap) {
        const u32 wrap_flags = (blender_edge_socket ? UI_BOX_FLAG_FLOATING : 0) | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE;
        hit_wrap = ui_box_begin("##gshit", wrap_flags);
        if (hit_wrap) {
            sig = ui_box_signal(hit_wrap);
            hit_wrap->role = UI_ROLE_BUTTON;
            hit_wrap->aria_label = label ? label : is_output ? "Out" : "In";
            hit_wrap->size[UI_AXIS_Y] = UI_FIXED(row_px);
            hit_wrap->layout.cross_align = UI_ALIGN_CENTER;
            hit_wrap->style.background = (Color){{{0.0f, 0.0f, 0.0f, 0.0f}}};
            if (blender_edge_socket) {
                hit_wrap->size[UI_AXIS_X] = UI_FIXED(22.0f * z);
                hit_wrap->layout.float_anchor = UI_FLOAT_PARENT;
                hit_wrap->layout.float_y = UI_FLOAT_CENTER;
                hit_wrap->layout.float_x = is_output ? UI_FLOAT_RIGHT : UI_FLOAT_LEFT;
                hit_wrap->layout.float_offset = (Vector2){{{-(6.0f * z + sz * 0.5f + 1.0f), 0.0f}}};
                hit_wrap->layout.main_align = is_output ? UI_ALIGN_END : UI_ALIGN_START;
            } else {
                hit_wrap->size[UI_AXIS_X] = UI_FIXED(UI_GRAPH_TOUCH_MIN);
                hit_wrap->layout.main_align = UI_ALIGN_CENTER;
            }
        }
    }
    UI_BOX* dot = ui_box_make("##gsdot", dot_clickable ? (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE) : 0);
    if (dot) {
        if (dot_clickable) {
            sig = ui_box_signal(dot);
            dot->role = UI_ROLE_BUTTON;
            dot->aria_label = label ? label : is_output ? "Out" : "In";
        }
        dot->size[UI_AXIS_X] = UI_FIXED(sz);
        dot->size[UI_AXIS_Y] = UI_FIXED(sz);
        if (style == UI_GRAPH_STYLE_UNREAL) {
            dot->style.corner_radius = angular ? 0.0f : (type == UI_SOCKET_EXEC ? 1.5f * z : sz * 0.5f);
            dot->style.background = is_linked
                                        ? col
                                        : (light_bg ? (Color){{{col.r * 0.25f + 0.72f, col.g * 0.25f + 0.72f, col.b * 0.25f + 0.72f, 1.0f}}}
                                                    : (Color){{{col.r * 0.16f, col.g * 0.16f, col.b * 0.16f, 1.0f}}});
            dot->style.border_color = is_active_source ? sel_col : (sig.hovered ? (light_bg ? sel_col : (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}) : col);
            dot->style.border_width = is_active_source ? 2.5f : (is_linked ? (sig.hovered ? 2.0f : 1.5f) : 2.0f);
        } else if (style == UI_GRAPH_STYLE_GODOT) {
            dot->style.corner_radius = angular ? 0.0f : sz * 0.30f;
            dot->style.background = is_linked ? col : (Color){{{col.r * 0.60f, col.g * 0.60f, col.b * 0.60f, 1.0f}}};
            dot->style.border_color = is_active_source ? sel_col : (sig.hovered ? (light_bg ? sel_col : (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}) : graph_node_border_color(theme));
            dot->style.border_width = is_active_source ? 2.5f : (sig.hovered ? 2.0f : 1.5f);
        } else {
            dot->style.corner_radius = angular ? 0.0f : sz * 0.5f;
            dot->style.background = col;
            dot->style.border_color = is_active_source ? sel_col : (sig.hovered ? (light_bg ? sel_col : (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}) : (Color){{{0.08f, 0.08f, 0.08f, 1.0f}}});
            dot->style.border_width = is_active_source ? 2.0f : (sig.hovered ? 2.0f : 1.5f);
        }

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
        // Click-to-connect / tap-to-connect (works identically on HTML, RENDERED, and Touch).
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
    if (hit_wrap) ui_box_end();

    if (!is_output) {
        UI_BOX* text = ui_box_make("##gslbl", 0);
        if (text) {
            text->role = UI_ROLE_TEXT;
            text->size[UI_AXIS_X] = leave_open ? UI_FIT() : UI_GROW(1);
            text->style.text_color = label_col;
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

b8 ui_graph_context_menu_poll(UI_GRAPH_STATE* state, Vector2* out_screen_pos, Vector2* out_world_pos) {
    if (!state || !state->has_context_menu) return false;
    if (out_screen_pos) *out_screen_pos = state->context_menu_screen_pos;
    if (out_world_pos) *out_world_pos = state->context_menu_world_pos;
    state->has_context_menu = false;
    return true;
}

void ui_graph_end(void) {
    ui_box_end();
}
