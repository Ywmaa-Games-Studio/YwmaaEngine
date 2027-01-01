#include "ui_graph.h"
#include "ui_core.h"
#include "ui_widgets.h"
#include "ui_widgets_internal.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#include <math.h>

#define UI_GRAPH_BODY_PAD_X 6.0f
#define UI_GRAPH_TOUCH_MIN 44.0f
#define TOUCH_ZOOM_MIN 0.45f  // at less, what fingers press gets smaller too

// Sizes in the world, at a zoom of 1. Of Blender 5.3 (node_intern.hh, widget_unit 20), Godot 4.8 (theme_modern.cpp) and, by
// pictures of it, Unreal 5.
typedef struct GRAPH_METRICS {
    f32 header, row, pad_top, pad_bottom;
    f32 title_font, label_font;
    f32 border;  // in UI units: it doesn't grow with the zoom
    f32 radius;
    f32 pin_x;    // the middle of a socket, from the node's edge
    f32 label_x;  // where its name starts, from there
} GRAPH_METRICS;

static const GRAPH_METRICS graph_metrics[] = {
    [UI_GRAPH_STYLE_BLENDER] = {.header = 20.0f, .row = 22.0f, .pad_top = 4.0f, .pad_bottom = 6.0f, .title_font = 12.0f, .label_font = 12.0f, .border = 1.0f, .radius = 4.0f, .pin_x = 0.0f, .label_x = 12.0f},
    [UI_GRAPH_STYLE_UNREAL] = {.header = 24.0f, .row = 26.0f, .pad_top = 6.0f, .pad_bottom = 8.0f, .title_font = 12.0f, .label_font = 12.0f, .border = 2.0f, .radius = 7.0f, .pin_x = 17.0f, .label_x = 30.0f},
    [UI_GRAPH_STYLE_GODOT] = {.header = 36.0f, .row = 30.0f, .pad_top = 1.0f, .pad_bottom = 2.0f, .title_font = 14.0f, .label_font = 14.0f, .border = 2.0f, .radius = 3.0f, .pin_x = 0.0f, .label_x = 20.0f},
};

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

static const GRAPH_METRICS* graph_metrics_get(void) {
    return &graph_metrics[graph_theme_style(ui_theme_get())];
}

// Fingers need their size, but from far away the nodes would only be rows that cover each other.
f32 ui_graph_touch_size(f32 zoom) {
    return zoom >= TOUCH_ZOOM_MIN ? UI_GRAPH_TOUCH_MIN * (zoom > 1.0f ? zoom : 1.0f) : UI_GRAPH_TOUCH_MIN * zoom / TOUCH_ZOOM_MIN;
}

// In the world.
static f32 graph_touch_size(f32 zoom) {
    return ui_graph_touch_size(zoom) / zoom;
}

b8 ui_graph_text_is_hidden(f32 font_size) {
    return font_size < 3.5f;
}

static f32 graph_header_height(const UI_GRAPH_STATE* state, f32 zoom) {
    return graph_uses_touch_sizing(state) ? graph_touch_size(zoom) : graph_metrics_get()->header;
}

static f32 graph_row_height(const UI_GRAPH_STATE* state, f32 zoom) {
    return graph_uses_touch_sizing(state) ? graph_touch_size(zoom) : graph_metrics_get()->row;
}

static Color color_mix(Color a, Color b, f32 t) {
    return (Color){{{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}}};
}

static Color color_opaque(Color color) {
    color.a = 1.0f;
    return color;
}

f32 ui_graph_node_height(const UI_GRAPH_STATE* state, u32 row_count) {
    const f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    const GRAPH_METRICS* m = graph_metrics_get();
    return graph_header_height(state, z) + m->pad_top + m->pad_bottom + (f32)row_count * graph_row_height(state, z) + m->border * 2.0f / z;
}

f32 ui_graph_socket_anchor_y(const UI_GRAPH_STATE* state, f32 node_y, b8 collapsed, u32 row_idx) {
    const f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    const GRAPH_METRICS* m = graph_metrics_get();
    const f32 header = graph_header_height(state, z), top = node_y + m->border / z;
    return collapsed ? top + header * 0.5f : top + header + m->pad_top + ((f32)row_idx + 0.5f) * graph_row_height(state, z);
}

static f32 abs_f32(f32 x) {
    return x < 0.0f ? -x : x;
}

static b8 pointer_is_over(const UI_CONTEXT* context, const UI_BOX* graph);

static f32 quantize_font_size(f32 size) {
    f32 q = (f32)((i32)(size * 0.5f + 0.5f)) * 2.0f;
    if (q < 6.0f) return size < 1.0f ? 1.0f : (f32)(i32)(size + 0.5f);
    if (q > 32.0f) return 32.0f;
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
        } else if (right_started && (context->input.modifiers & UI_MODIFIER_SHIFT) && pointer_is_over(context, box)) {
            state->is_slashing = true;
            state->suppress_context_menu = true;
            state->slash_start = ui_graph_pointer_world(state);
        }
        if (state->is_slashing) {
            state->slash_end = ui_graph_pointer_world(state);
            if (!right_down) {
                state->is_slashing = false;
                state->has_slash = true;
            }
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

// Where the first of these lines is in the viewport.
static f32 grid_start(f32 pan, f32 step) {
    const f32 start = pan - step * floorf(pan / step);
    return start >= step ? 0.0f : start;
}

static void grid_lines_draw(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, f32 step, f32 w, f32 h, Color color) {
    if (step < 6.0f || color.a <= 0.0f) return;
    for (f32 x = grid_start(state->pan.x, step); x <= w; x += step) ui_paint_line(paint, x, 0.0f, x, h, 1.0f, color);
    for (f32 y = grid_start(state->pan.y, step); y <= h; y += step) ui_paint_line(paint, 0.0f, y, w, y, 1.0f, color);
}

void ui_graph_draw_grid(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, UI_RECT viewport_rect) {
    if (!paint || !state) return;
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    const f32 w = viewport_rect.w > 0.0f ? viewport_rect.w : 600.0f;
    const f32 h = viewport_rect.h > 0.0f ? viewport_rect.h : 300.0f;
    Color minor = graph_grid_minor_color(theme), major = graph_grid_major_color(theme);

    if (style == UI_GRAPH_STYLE_UNREAL) {
        // From far away, with larger squares.
        f32 square = 16.0f * z;
        while (square * 8.0f < 40.0f) square *= 8.0f;
        grid_lines_draw(paint, state, square, w, h, minor);
        grid_lines_draw(paint, state, square * 8.0f, w, h, major);
        return;
    }
    // Dots. The small ones fade out when they get near to each other.
    const f32 size = style == UI_GRAPH_STYLE_GODOT ? 3.0f : 2.0f;
    f32 small = 20.0f * z;
    while (small * 5.0f < 30.0f) small *= 5.0f;
    const f32 large = small * 5.0f, shown = (small - 8.0f) / 12.0f;
    minor.a *= shown < 0.0f ? 0.0f : shown > 1.0f ? 1.0f : shown;
    if (small >= 11.0f && minor.a > 0.004f) ui_paint_dots(paint, grid_start(state->pan.x, small), grid_start(state->pan.y, small), small, size, w, h, minor);
    ui_paint_dots(paint, grid_start(state->pan.x, large), grid_start(state->pan.y, large), large, size, w, h, major);
}

void ui_graph_draw_watermark(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, const char* text) {
    if (!paint || !state || !text || graph_theme_style(ui_theme_get()) != UI_GRAPH_STYLE_UNREAL) return;
    const f32 size = 40.0f, width = (f32)string_length(text) * size * 0.68f;
    if (state->viewport_rect.w < width * 1.6f || state->viewport_rect.h < size * 5.0f) return;
    const Color color = graph_is_light_bg(ui_theme_get()) ? (Color){{{0.0f, 0.0f, 0.0f, 0.10f}}} : (Color){{{1.0f, 1.0f, 1.0f, 0.10f}}};
    ui_paint_text(paint, state->viewport_rect.w - width - 12.0f, state->viewport_rect.h - size * 1.45f, size, color, text);
}

void ui_graph_draw_selection_box(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state) {
    if (!paint || !state) return;
    if (state->is_slashing) {
        const UI_THEME* slash_theme = ui_theme_get();
        const f32 z = state->zoom;
        ui_paint_line(paint, state->slash_start.x * z + state->pan.x, state->slash_start.y * z + state->pan.y, state->slash_end.x * z + state->pan.x, state->slash_end.y * z + state->pan.y, 1.5f,
                      slash_theme ? slash_theme->text : (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}});
    }
    if (!state->box_selecting) return;
    const f32 x0 = state->box_select_start.x < state->box_select_end.x ? state->box_select_start.x : state->box_select_end.x;
    const f32 y0 = state->box_select_start.y < state->box_select_end.y ? state->box_select_start.y : state->box_select_end.y;
    const f32 w = abs_f32(state->box_select_end.x - state->box_select_start.x);
    const f32 h = abs_f32(state->box_select_end.y - state->box_select_start.y);
    if (w <= 4.0f && h <= 4.0f) return;
    const UI_THEME* theme = ui_theme_get();
    const Color line = theme && theme->graph_selection_line.a > 0.0f ? theme->graph_selection_line : graph_node_selected_color(theme);
    ui_paint_rect(paint, x0, y0, w, h, 0.0f, graph_selection_fill_color(theme));
    ui_paint_rect_outline(paint, x0, y0, w, h, 0.0f, 1.0f, line);
}

// How thick the style draws a wire that the program wants this thick.
static f32 wire_width(E_UI_GRAPH_STYLE style, f32 thickness) {
    if (style == UI_GRAPH_STYLE_GODOT) return thickness + 1.0f;                       // 4 there
    if (style == UI_GRAPH_STYLE_BLENDER && thickness <= 3.0f) return 2.5f;  // all the same
    return thickness;
}

// How far the handles of a wire are from its ends, in the world.
static f32 wire_handle(E_UI_GRAPH_STYLE style, f32 curvature, f32 dx, f32 dy) {
    const f32 x = abs_f32(dx), y = abs_f32(dy);
    if (curvature > 0.0f) {
        const f32 handle = x * curvature, least = dx < 0.0f ? 48.0f : 32.0f;
        return handle < least ? least : handle;
    }
    if (style == UI_GRAPH_STYLE_GODOT) return x * 0.5f;  // get_connection_line, lines_curvature 0.5
    if (style == UI_GRAPH_STYLE_BLENDER) {
        // calculate_inner_link_bezier_points with noodle_curving 4: nearly level wires are nearly straight.
        const f32 slope = x > 0.001f ? y / x * 3.5f : 1.0f;
        return 0.4f * x * (slope < 1.0f ? slope : 1.0f);
    }
    // FConnectionDrawingPolicy::ComputeSplineTangent. Its tangents are three times as long as the handles of a Bezier curve.
    if (dx >= 0.0f) return ((x < 1000.0f ? x : 1000.0f) + (y < 1000.0f ? y : 1000.0f)) / 3.0f;
    return ((x < 200.0f ? x : 200.0f) * 3.0f + (y < 200.0f ? y : 200.0f) * 1.5f) / 3.0f;
}

void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color) {
    if (!paint) return;
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    const f32 px = state ? state->pan.x : 0.0f, py = state ? state->pan.y : 0.0f;
    const f32 x0 = from_world.x * z + px, y0 = from_world.y * z + py;
    const f32 x3 = to_world.x * z + px, y3 = to_world.y * z + py;
    const f32 handle = wire_handle(style, theme ? theme->graph_wire_curvature : 0.0f, to_world.x - from_world.x, to_world.y - from_world.y) * z;
    f32 width = wire_width(style, thickness) * z;
    if (width < 1.25f) width = 1.25f;
    // A dark edge, so that wires which cross can be told apart.
    if (style == UI_GRAPH_STYLE_BLENDER && !graph_is_light_bg(theme)) {
        ui_paint_bezier(paint, x0, y0, x0 + handle, y0, x3 - handle, y3, x3, y3, width + 2.0f * z, color_opaque(graph_bg_color(theme)));
    }
    ui_paint_bezier(paint, x0, y0, x0 + handle, y0, x3 - handle, y3, x3, y3, width, color);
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
    // A filled triangle with its middle there, of lines that get shorter.
    const f32 head = (8.0f + thickness) * z, wing = head * 0.6f;
    const u32 slices = 8;
    for (u32 i = 0; i < slices; ++i) {
        const f32 t = ((f32)i + 0.5f) / (f32)slices, half = wing * t;
        const f32 sx = tip_x + ux * head * (0.5f - t), sy = tip_y + uy * head * (0.5f - t);
        ui_paint_line(paint, sx - nx * half, sy - ny * half, sx + nx * half, sy + ny * half, head / (f32)slices + 0.6f, color);
    }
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

// A part that is only painted: pointers go through it.
static UI_BOX* painted_box(const char* key, f32 width, f32 height, const UI_PAINT_LIST* paint, u32 flags) {
    UI_BOX* box = ui_box_make(key, UI_BOX_FLAG_PASS_THROUGH | flags);
    if (!box) return 0;
    box->role = UI_ROLE_CUSTOM;
    box->size[UI_AXIS_X] = UI_FIXED(width);
    box->size[UI_AXIS_Y] = UI_FIXED(height);
    box->paint = paint;
    return box;
}

static void header_icon_make(const char* key, const char* icon, Color color, f32 size) {
    if (ui_graph_text_is_hidden(size)) return;
    UI_BOX* box = ui_box_make(key, 0);
    if (!box) return;
    box->role = UI_ROLE_TEXT;
    box->style.text_color = color;
    box->style.font_size = quantize_font_size(size);
    ui_box_text_set(box, icon);
}

// The arrow that folds a node, painted: it needs no font with icons, and keeps its shape at any zoom.
static b8 header_toggle_make(const char* title, b8 is_collapsed, b8 is_touch, f32 height, f32 z, Color color) {
    UI_BOX* toggle = ui_box_begin("##gcollapse", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!toggle) return false;
    const UI_SIGNAL signal = ui_box_signal(toggle);
    toggle->role = UI_ROLE_BUTTON;
    toggle->aria_label = title;
    toggle->aria_state = UI_ARIA_CAN_EXPAND | (is_collapsed ? 0 : UI_ARIA_EXPANDED);
    toggle->size[UI_AXIS_X] = UI_FIXED(is_touch ? ui_graph_touch_size(z) : 16.0f * z);
    toggle->size[UI_AXIS_Y] = UI_FIXED(is_touch ? height : 16.0f * z);
    toggle->layout.main_align = toggle->layout.cross_align = UI_ALIGN_CENTER;
    toggle->style.corner_radius = 3.0f * z;
    if (!signal.hovered) color.a *= 0.8f;
    UI_PAINT_LIST* paint = ui_paint_list_begin(2);
    const f32 size = 16.0f * z, c = size * 0.5f, a = 3.6f * z, b = 1.9f * z, width = 1.3f * z < 1.0f ? 1.0f : 1.3f * z;
    if (is_collapsed) {
        ui_paint_line(paint, c - b, c - a, c + b, c, width, color);
        ui_paint_line(paint, c + b, c, c - b, c + a, width, color);
    } else {
        ui_paint_line(paint, c - a, c - b, c, c + b, width, color);
        ui_paint_line(paint, c, c + b, c + a, c - b, width, color);
    }
    painted_box("##garrow", size, size, paint, 0);
    ui_box_end();
    return signal.clicked;
}

static void node_header_build(const UI_GRAPH_NODE_DESC* desc, E_UI_GRAPH_STYLE style, b8* is_collapsed, b8 is_touch, f32 width, f32 height, f32 z, f32 radius, Color node_bg) {
    const UI_THEME* theme = ui_theme_get();
    const GRAPH_METRICS* m = &graph_metrics[style];
    UI_BOX* header = ui_box_begin("##gheader", 0);
    if (!header) return;
    const char* title = desc->title ? desc->title : "Node";
    const Color color = desc->color.a > 0.0f ? desc->color : theme && theme->graph_node_header.a > 0.0f ? theme->graph_node_header : node_bg;
    const Color end = color_opaque(color_mix(color, node_bg, 0.72f));
    // Dark letters where the header is light.
    const b8 is_light = color.r * 0.30f + color.g * 0.59f + color.b * 0.11f > 0.62f;
    const Color text = is_light ? (Color){{{0.10f, 0.10f, 0.10f, 1.0f}}} : style == UI_GRAPH_STYLE_GODOT ? (Color){{{0.80f, 0.80f, 0.80f, 1.0f}}} : (Color){{{0.91f, 0.91f, 0.91f, 1.0f}}};
    const f32 pad = style == UI_GRAPH_STYLE_GODOT ? 10.0f : style == UI_GRAPH_STYLE_UNREAL ? 9.0f : 5.0f;
    const b8 is_arrow_first = style == UI_GRAPH_STYLE_BLENDER;
    header->layout.axis = UI_AXIS_X;
    header->layout.cross_align = UI_ALIGN_CENTER;
    header->layout.gap = (style == UI_GRAPH_STYLE_UNREAL ? 6.0f : 3.0f) * z;
    header->layout.padding = (UI_EDGES){is_touch && is_arrow_first && desc->is_collapsed ? 0.0f : pad * z, 0.0f, is_touch && !is_arrow_first && desc->is_collapsed ? 0.0f : pad * 0.6f * z, 0.0f};
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->size[UI_AXIS_Y] = UI_FIXED(height);
    header->style.background = color;
    header->style.corner_radius = radius;
    if (style == UI_GRAPH_STYLE_UNREAL) ui_box_gradient_set(header, UI_GRADIENT_RIGHT, color, end);

    // Only its upper corners are round, unless it is all there is.
    if (!*is_collapsed && radius > 0.0f) {
        UI_BOX* lower = ui_box_make("##glower", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        if (lower) {
            lower->layout.float_anchor = UI_FLOAT_PARENT;
            lower->layout.float_y = UI_FLOAT_BOTTOM;
            lower->size[UI_AXIS_X] = UI_FIXED(width);  // growing leaves the padding out
            lower->size[UI_AXIS_Y] = UI_FIXED(radius + 1.0f);
            lower->style.background = color;
            if (style == UI_GRAPH_STYLE_UNREAL) ui_box_gradient_set(lower, UI_GRADIENT_RIGHT, color, end);
        }
    }
    if (style == UI_GRAPH_STYLE_UNREAL) {
        UI_BOX* gloss = ui_box_make("##ggloss", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        if (gloss) {
            gloss->layout.float_anchor = UI_FLOAT_PARENT;
            gloss->size[UI_AXIS_X] = UI_FIXED(width);
            gloss->size[UI_AXIS_Y] = UI_FIXED(height * 0.5f);
            gloss->style.corner_radius = radius;
            ui_box_gradient_set(gloss, UI_GRADIENT_DOWN, (Color){{{1.0f, 1.0f, 1.0f, 0.20f}}}, (Color){{{1.0f, 1.0f, 1.0f, 0.0f}}});
        }
    }

    if (is_arrow_first && desc->is_collapsed && header_toggle_make(title, *is_collapsed, is_touch, height, z, text)) *is_collapsed = *desc->is_collapsed = !*is_collapsed;
    const f32 icon_size = (is_touch ? 16.0f : 14.0f) * z;
    if (style == UI_GRAPH_STYLE_UNREAL && desc->icon) header_icon_make("##gicon", desc->icon, text, icon_size);
    if (desc->status_icon) header_icon_make("##gstatus", desc->status_icon, desc->status_color.a > 0.0f ? desc->status_color : text, icon_size);
    UI_BOX* title_box = ui_box_make("##gtitle", 0);
    if (title_box) {
        title_box->size[UI_AXIS_X] = UI_GROW(1);
        title_box->style.text_color = text;
        title_box->style.font_size = quantize_font_size(m->title_font * z);
        title_box->style.text_max_lines = 1;
        if (!ui_graph_text_is_hidden(m->title_font * z)) {
            title_box->role = UI_ROLE_TEXT;
            ui_box_text_set(title_box, title);
        }
    }
    if (!is_arrow_first && desc->is_collapsed && header_toggle_make(title, *is_collapsed, is_touch, height, z, text)) *is_collapsed = *desc->is_collapsed = !*is_collapsed;
    ui_box_end();
}

b8 ui_graph_node_begin(UI_GRAPH_STATE* state, u32 node_id, const char* title, Color header_color, Vector2* world_pos, f32 world_width, b8* collapsed, b8 selected, b8* out_clicked) {
    return ui_graph_node_begin_ex(state, &(UI_GRAPH_NODE_DESC){.id = node_id, .title = title, .color = header_color, .position = world_pos, .width = world_width,
                                                              .is_collapsed = collapsed, .is_selected = selected, .is_active = true}, out_clicked);
}

b8 ui_graph_node_begin_ex(UI_GRAPH_STATE* state, const UI_GRAPH_NODE_DESC* desc, b8* out_clicked) {
    if (!state || !desc || !desc->position) return false;
    if (out_clicked) *out_clicked = false;
    const u32 node_id = desc->id;
    Vector2* world_pos = desc->position;
    const f32 world_width = desc->width;
    const b8 selected = desc->is_selected;
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const GRAPH_METRICS* m = &graph_metrics[style];
    const b8 angular = theme && theme->corner_radius <= 0.0f;
    const b8 is_touch = graph_uses_touch_sizing(state);
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    b8 is_collapsed = desc->is_collapsed && *desc->is_collapsed;

    // Conservative culling box (real height may be smaller/larger depending on sockets).
    f32 cull_h = is_collapsed ? graph_header_height(state, z) : 520.0f;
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
    const Color node_bg = selected && theme && theme->graph_node_bg_selected.a > 0.0f ? theme->graph_node_bg_selected : graph_node_bg_color(theme);
    const Color sel_col = !desc->is_active && theme && theme->graph_node_selected_more.a > 0.0f ? theme->graph_node_selected_more : graph_node_selected_color(theme);
    const f32 base_radius = angular ? 0.0f : m->radius * z;
    node->layout.axis = UI_AXIS_Y;
    node->layout.float_offset = (Vector2){{{local.x, local.y}}};
    node->size[UI_AXIS_X] = UI_FIXED(local.w);
    node->style.background = node_bg;
    node->style.border_color = selected ? sel_col : desc->outline.a > 0.0f ? desc->outline : graph_node_border_color(theme);
    // The same when it is selected, so that nothing in it moves.
    node->style.border_width = m->border;
    node->style.corner_radius = base_radius;
    if (theme && style != UI_GRAPH_STYLE_GODOT && z > 0.3f) node->style.shadow = theme->popup_shadow;

    // Clicks and drags on the header go to the whole node, on both RENDERED and HTML.
    node_header_build(desc, style, &is_collapsed, is_touch, local.w - m->border * 2.0f, graph_header_height(state, z) * z, z, base_radius > m->border ? base_radius - m->border : 0.0f, node_bg);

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
            body->layout.padding = (UI_EDGES){UI_GRAPH_BODY_PAD_X * z, m->pad_top * z, UI_GRAPH_BODY_PAD_X * z, m->pad_bottom * z};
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

// Two boxes in one: a square that stands on a corner.
static void paint_diamond(UI_PAINT_LIST* paint, f32 x, f32 y, f32 reach, Color color) {
    const f32 half = reach * 0.5f;
    ui_paint_line(paint, x - half, y - half, x + half, y + half, reach * 1.41421356f, color);
}

static void paint_disc(UI_PAINT_LIST* paint, f32 x, f32 y, f32 radius, b8 is_angular, Color color) {
    if (is_angular) ui_paint_rect(paint, x - radius * 0.9f, y - radius * 0.9f, radius * 1.8f, radius * 1.8f, 0.0f, color);
    else ui_paint_circle(paint, x, y, radius, color);
}

// x, y: its middle. u: how large 1 of the world is. mark: around it, alpha 0: nothing.
static void pin_paint(UI_PAINT_LIST* paint, E_UI_GRAPH_STYLE style, E_UI_SOCKET_TYPE type, f32 x, f32 y, f32 u, Color color, Color inside, Color mark, b8 is_linked, b8 is_angular) {
    if (style == UI_GRAPH_STYLE_GODOT) {
        if (mark.a > 0.0f) paint_disc(paint, x, y, 6.5f * u, is_angular, mark);
        paint_disc(paint, x, y, 5.0f * u, is_angular, color);
        return;
    }
    if (style == UI_GRAPH_STYLE_BLENDER) {
        const Color edge = mark.a > 0.0f ? mark : (Color){{{0.06f, 0.06f, 0.06f, 1.0f}}};
        if (type == UI_SOCKET_EXEC || type == UI_SOCKET_POSE) {
            // As its sockets for geometry, which can't be given as a number either.
            ui_paint_rect(paint, x - 3.9f * u, y - 6.4f * u, 7.8f * u, 12.8f * u, 1.6f * u, edge);
            ui_paint_rect(paint, x - 2.9f * u, y - 5.4f * u, 5.8f * u, 10.8f * u, 0.8f * u, color);
        } else {
            paint_disc(paint, x, y, 5.7f * u, is_angular, edge);
            paint_disc(paint, x, y, 4.7f * u, is_angular, color);
        }
        return;
    }
    if (mark.a > 0.0f) {
        mark.a = 0.30f;
        ui_paint_circle(paint, x + 0.5f * u, y, 10.0f * u, mark);
    }
    if (type == UI_SOCKET_EXEC) {
        // A box with a point on its right, as an outline while nothing is connected.
        const f32 reach = 6.0f * u, line = 1.5f * u;
        ui_paint_rect(paint, x - reach, y - reach, reach, reach * 2.0f, 1.0f * u, color);
        paint_diamond(paint, x, y, reach, color);
        if (!is_linked) {
            ui_paint_rect(paint, x - reach + line, y - reach + line, reach - line * 1.35f, (reach - line) * 2.0f, 0.0f, inside);
            paint_diamond(paint, x, y, reach - line * 1.41421356f, inside);
        }
    } else if (type == UI_SOCKET_POSE) {
        if (!is_linked) color = color_mix(inside, color, 0.55f);
        ui_paint_circle(paint, x, y - 5.0f * u, 2.1f * u, color);
        ui_paint_rect(paint, x - 4.4f * u, y - 2.4f * u, 8.8f * u, 1.7f * u, 0.8f * u, color);
        ui_paint_rect(paint, x - 1.5f * u, y - 2.4f * u, 3.0f * u, 5.0f * u, 0.6f * u, color);
        ui_paint_line(paint, x - 0.6f * u, y + 2.0f * u, x - 2.2f * u, y + 6.8f * u, 1.7f * u, color);
        ui_paint_line(paint, x + 0.6f * u, y + 2.0f * u, x + 2.2f * u, y + 6.8f * u, 1.7f * u, color);
    } else {
        // A ring with a small point to the right.
        paint_diamond(paint, x + 5.4f * u, y, 2.9f * u, color);
        paint_disc(paint, x, y, 5.4f * u, is_angular, color);
        if (!is_linked) paint_disc(paint, x, y, 3.5f * u, is_angular, inside);
    }
}

static void socket_label_make(const char* label, b8 is_output, b8 fits, Color color, f32 font_size) {
    UI_BOX* text = ui_box_make("##gslbl", 0);
    if (!text) return;
    text->size[UI_AXIS_X] = fits ? UI_FIT() : UI_GROW(1);
    if (is_output && !fits) text->style.text_align = UI_TEXT_ALIGN_END;
    text->style.text_color = color;
    text->style.font_size = quantize_font_size(font_size);
    text->style.text_max_lines = 1;
    if (ui_graph_text_is_hidden(font_size)) return;
    text->role = UI_ROLE_TEXT;
    ui_box_text_set(text, label ? label : is_output ? "Out" : "In");
}

static b8 socket_row_begin_internal(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos, b8 leave_open, b8* out_interacted) {
    if (out_interacted) *out_interacted = false;
    if (!state) return false;
    u32 row_idx = state->current_node_row_idx++;
    f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    Color col = type == UI_SOCKET_CUSTOM || custom_color.a > 0.0f ? custom_color : ui_socket_type_color(type);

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
    const GRAPH_METRICS* m = &graph_metrics[style];
    const b8 angular = theme && theme->corner_radius <= 0.0f;
    const b8 light_bg = graph_is_light_bg(theme);
    Color label_col = (theme && theme->text.a > 0.0f) ? theme->text : (Color){{{0.85f, 0.85f, 0.87f, 1.0f}}};
    if (style == UI_GRAPH_STYLE_UNREAL && !light_bg) label_col = color_mix(label_col, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}, 0.5f);
    const Color sel_col = graph_node_selected_color(theme);
    const b8 is_active_source = state->linking && state->link_from_node == node_id &&
                                state->link_from_socket == socket_id && state->link_from_is_output == is_output;
    b8 interacted = false;
    const b8 is_touch = graph_uses_touch_sizing(state);
    const f32 row_px = graph_row_height(state, z) * z;
    const f32 font_size = (is_touch ? 14.0f : m->label_font) * z;
    // From the node's edge to this row's.
    const f32 row_x = m->border + UI_GRAPH_BODY_PAD_X * z;

    ui_push_id_u64(((u64)socket_id << 1) | (is_output ? 1u : 0u));
    const b8 is_row_pressed = is_touch && !leave_open;
    UI_BOX* row = ui_box_begin("##gsock_row", is_row_pressed ? (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE) : 0);
    if (!row) {
        ui_pop_id();
        return false;
    }
    row->layout.axis = UI_AXIS_X;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = 6.0f * z;
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->size[UI_AXIS_Y] = UI_FIXED(row_px);
    const f32 label_pad = m->label_x * z > row_x ? m->label_x * z - row_x : 0.0f;
    // With a field after it, what is pressed takes space: the field may not be under it.
    const b8 is_hit_in_row = is_touch && leave_open;
    if (!is_hit_in_row) row->layout.padding = (UI_EDGES){is_output ? 0.0f : label_pad, 0.0f, is_output ? label_pad : 0.0f, 0.0f};
    if (is_row_pressed) {
        row->role = UI_ROLE_BUTTON;
        row->aria_label = label ? label : is_output ? "Out" : "In";
    }
    UI_SIGNAL sig = is_row_pressed ? ui_box_signal(row) : (UI_SIGNAL){0};

    if (is_output) socket_label_make(label, true, leave_open, label_col, font_size);

    // What is pressed is larger than what is seen.
    if (!is_row_pressed) {
        const f32 hit_w = is_hit_in_row ? ui_graph_touch_size(z) : 24.0f * z;
        UI_BOX* hit = ui_box_make("##gshit", (is_hit_in_row ? 0 : UI_BOX_FLAG_FLOATING) | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (hit) {
            sig = ui_box_signal(hit);
            hit->role = UI_ROLE_BUTTON;
            hit->aria_label = label ? label : is_output ? "Out" : "In";
            hit->size[UI_AXIS_X] = UI_FIXED(hit_w);
            hit->size[UI_AXIS_Y] = UI_FIXED(row_px);
            if (!is_hit_in_row) {
                hit->layout.float_anchor = UI_FLOAT_PARENT;
                hit->layout.float_y = UI_FLOAT_CENTER;
                hit->layout.float_x = is_output ? UI_FLOAT_RIGHT : UI_FLOAT_LEFT;
                hit->layout.float_offset = (Vector2){{{m->pin_x * z - row_x - hit_w * 0.5f, 0.0f}}};
            }
        }
    }
    {
        const f32 unit = z * (is_touch ? 1.25f : 1.0f);
        // As far as the node's edge, where the wire starts.
        const f32 half = m->pin_x * z > 12.0f * unit ? m->pin_x * z : 12.0f * unit;
        UI_PAINT_LIST* paint = ui_paint_list_begin(8);
        if (is_linked && m->pin_x > 0.0f) {
            f32 width = wire_width(style, type == UI_SOCKET_EXEC || type == UI_SOCKET_POSE ? 3.0f : 2.0f) * z;
            if (width < 1.25f) width = 1.25f;
            ui_paint_rect(paint, is_output ? half : half - m->pin_x * z, half - width * 0.5f, m->pin_x * z, width, 0.0f, col);
        }
        const Color mark = is_active_source ? sel_col : sig.hovered ? (light_bg ? sel_col : (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}) : (Color){0};
        pin_paint(paint, style, type, half, half, unit, col, color_opaque(graph_node_bg_color(theme)), mark, is_linked, angular);
        UI_BOX* pin = painted_box("##gsdot", half * 2.0f, half * 2.0f, paint, UI_BOX_FLAG_FLOATING);
        if (pin) {
            pin->layout.float_anchor = UI_FLOAT_PARENT;
            pin->layout.float_y = UI_FLOAT_CENTER;
            pin->layout.float_x = is_output ? UI_FLOAT_RIGHT : UI_FLOAT_LEFT;
            pin->layout.float_offset = (Vector2){{{m->pin_x * z - row_x - half, 0.0f}}};
        }
    }

    {
        // Start linking on press_started (RENDERED drag-to-connect).
        if (sig.press_started && !state->linking && !state->ignores_press) {
            state->linking = true;
            state->link_from_node = node_id;
            state->link_from_socket = socket_id;
            state->link_from_is_output = is_output;
            state->link_from_was_linked = is_linked;
            state->link_is_through = false;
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
            state->link_is_through = false;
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

    // Blender has the name of a number in its field.
    if (leave_open && style == UI_GRAPH_STYLE_BLENDER && !is_output && type != UI_SOCKET_BOOL) {
        UI_BOX* field = ui_box_begin("##gfield", 0);
        if (field) {
            field->layout.axis = UI_AXIS_X;
            field->layout.cross_align = UI_ALIGN_CENTER;
            field->layout.gap = 4.0f * z;
            field->layout.padding = (UI_EDGES){8.0f * z, 0.0f, 2.0f * z, 0.0f};
            field->size[UI_AXIS_X] = UI_GROW(1);
            field->size[UI_AXIS_Y] = UI_FIXED(is_touch ? row_px : 18.0f * z);
            field->style.background = theme ? ui_color_or(theme->number, theme->input) : (Color){{{0.33f, 0.33f, 0.33f, 1.0f}}};
            field->style.corner_radius = angular ? 0.0f : 3.0f * z;
        }
    }
    if (!is_output) socket_label_make(label, false, leave_open, label_col, font_size);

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
    const UI_BOX* open = ui_box_parent();
    if (open && open->label && strings_equal(open->label, "##gfield")) ui_box_end();
    ui_box_end();  // row
    ui_pop_id();
}

//START Reroutes
#define WIRE_PARTS 24  // straight ones, for finding a wire

static u32 wire_segment_count(const UI_GRAPH_WIRE* wire) { return wire->reroute_count + 1; }

static Vector2 wire_point(const UI_GRAPH_WIRE* wire, u32 index) {
    return index == 0 ? wire->from : index > wire->reroute_count ? wire->to : *wire->reroutes[index - 1].position;
}

// A point of the curve that ui_graph_wire draws between two points.
static Vector2 wire_curve_at(E_UI_GRAPH_STYLE style, f32 curvature, Vector2 from, Vector2 to, f32 t) {
    const f32 handle = wire_handle(style, curvature, to.x - from.x, to.y - from.y), it = 1.0f - t;
    const f32 a = it * it * it, b = 3.0f * it * it * t, c = 3.0f * it * t * t, d = t * t * t;
    return (Vector2){{{a * from.x + b * (from.x + handle) + c * (to.x - handle) + d * to.x, (a + b) * from.y + (c + d) * to.y}}};
}

void ui_graph_wires_draw(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        for (u32 s = 0; s < wire_segment_count(&wires[i]); ++s) ui_graph_wire(paint, state, wire_point(&wires[i], s), wire_point(&wires[i], s + 1), wires[i].thickness, wires[i].color);
    }
}

b8 ui_graph_wire_find(const UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count, Vector2 at, UI_GRAPH_REROUTE_PLACE* out_place) {
    if (!state) return false;
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const f32 curvature = theme ? theme->graph_wire_curvature : 0.0f;
    f32 nearest = (graph_uses_touch_sizing(state) ? 20.0f : 8.0f) / (state->zoom > 0.0f ? state->zoom : 1.0f);
    nearest *= nearest;
    b8 has_found = false;
    for (u32 i = 0; i < count; ++i) {
        for (u32 s = 0; s < wire_segment_count(&wires[i]); ++s) {
            const Vector2 from = wire_point(&wires[i], s), to = wire_point(&wires[i], s + 1);
            Vector2 a = from;
            for (u32 p = 1; p <= WIRE_PARTS; ++p) {
                const Vector2 b = wire_curve_at(style, curvature, from, to, (f32)p / (f32)WIRE_PARTS);
                const f32 dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
                f32 t = length > 0.0f ? ((at.x - a.x) * dx + (at.y - a.y) * dy) / length : 0.0f;
                t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
                const Vector2 on = {{{a.x + dx * t, a.y + dy * t}}};
                const f32 distance = (at.x - on.x) * (at.x - on.x) + (at.y - on.y) * (at.y - on.y);
                if (distance < nearest) {
                    nearest = distance;
                    has_found = true;
                    if (out_place) *out_place = (UI_GRAPH_REROUTE_PLACE){.wire = i, .index = s, .position = on};
                }
                a = b;
            }
        }
    }
    return has_found;
}

// Where the line from c to d crosses the one from a to b.
static b8 lines_cross(Vector2 a, Vector2 b, Vector2 c, Vector2 d, Vector2* out_at) {
    const f32 x1 = b.x - a.x, y1 = b.y - a.y, x2 = d.x - c.x, y2 = d.y - c.y, turn = x1 * y2 - y1 * x2;
    if (abs_f32(turn) < 1.0e-6f) return false;
    const f32 t = ((c.x - a.x) * y2 - (c.y - a.y) * x2) / turn, u = ((c.x - a.x) * y1 - (c.y - a.y) * x1) / turn;
    if (t < 0.0f || t > 1.0f || u < 0.0f || u > 1.0f) return false;
    *out_at = (Vector2){{{a.x + x1 * t, a.y + y1 * t}}};
    return true;
}

static b8 wires_have_one_source(const UI_GRAPH_WIRE* a, const UI_GRAPH_WIRE* b) { return a->from_node == b->from_node && a->from_socket == b->from_socket; }

static u32 slash_places(const UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count, UI_GRAPH_REROUTE_PLACE* out_places, u32 capacity) {
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const f32 curvature = theme ? theme->graph_wire_curvature : 0.0f;
    u32 found = 0;
    for (u32 i = 0; i < count && found < capacity; ++i) {
        b8 is_crossed = false;
        for (u32 s = 0; s < wire_segment_count(&wires[i]) && !is_crossed; ++s) {
            const Vector2 from = wire_point(&wires[i], s), to = wire_point(&wires[i], s + 1);
            Vector2 a = from, at;
            for (u32 p = 1; p <= WIRE_PARTS && !is_crossed; ++p) {
                const Vector2 b = wire_curve_at(style, curvature, from, to, (f32)p / (f32)WIRE_PARTS);
                if (lines_cross(a, b, state->slash_start, state->slash_end, &at)) {
                    is_crossed = true;
                    // Those of one socket get one together.
                    for (u32 k = 0; k < found; ++k) if (wires_have_one_source(&wires[out_places[k].wire], &wires[i])) { at = out_places[k].position; break; }
                    out_places[found++] = (UI_GRAPH_REROUTE_PLACE){.wire = i, .index = s, .position = at};
                }
                a = b;
            }
        }
    }
    return found;
}

u32 ui_graph_reroutes_poll(UI_GRAPH_STATE* state, UI_BOX* graph, const UI_GRAPH_WIRE* wires, u32 count, UI_GRAPH_REROUTE_PLACE* out_places, u32 capacity) {
    const UI_CONTEXT* context = ui_context_get_current();
    if (!state || !graph || !context || !out_places || !capacity) return 0;
    if (state->has_slash) {
        state->has_slash = false;
        return slash_places(state, wires, count, out_places, capacity);
    }
    if (!ui_box_signal(graph).press_started || context->press_count != 2 || state->is_moving || state->linking || state->ignores_press) return 0;
    if (!ui_graph_wire_find(state, wires, count, ui_graph_pointer_world(state), &out_places[0])) return 0;
    state->box_selecting = false;
    // A part that wires of one socket share gets one for all of them.
    u32 found = 1;
    const UI_GRAPH_REROUTE_PLACE first = out_places[0];
    for (u32 i = 0; i < count && found < capacity; ++i) {
        if (i == first.wire || !wires_have_one_source(&wires[i], &wires[first.wire]) || first.index >= wires[i].reroute_count || first.index >= wires[first.wire].reroute_count) continue;
        b8 is_shared = true;
        for (u32 k = 0; k <= first.index && is_shared; ++k) {
            const Vector2 a = *wires[i].reroutes[k].position, b = *wires[first.wire].reroutes[k].position;
            is_shared = a.x == b.x && a.y == b.y;
        }
        if (is_shared) out_places[found++] = (UI_GRAPH_REROUTE_PLACE){.wire = i, .index = first.index, .position = first.position};
    }
    return found;
}

// Calls for each reroute that is the same dot as this one: of the same socket, at the same place.
static void reroute_change(const UI_GRAPH_WIRE* wires, u32 count, const UI_GRAPH_WIRE* wire, Vector2 at, const Vector2* to, const b8* is_selected) {
    for (u32 i = 0; i < count; ++i) {
        if (!wires_have_one_source(&wires[i], wire)) continue;
        for (u32 r = 0; r < wires[i].reroute_count; ++r) {
            const UI_GRAPH_REROUTE* reroute = &wires[i].reroutes[r];
            if (reroute->position->x != at.x || reroute->position->y != at.y) continue;
            if (is_selected) *reroute->is_selected = *is_selected;
            if (to) *reroute->position = *to;
        }
    }
}

static b8 reroute_is_drawn(const UI_GRAPH_WIRE* wires, u32 wire, Vector2 at) {
    for (u32 i = 0; i < wire; ++i) {
        if (!wires_have_one_source(&wires[i], &wires[wire])) continue;
        for (u32 r = 0; r < wires[i].reroute_count; ++r) if (wires[i].reroutes[r].position->x == at.x && wires[i].reroutes[r].position->y == at.y) return true;
    }
    return false;
}

static void reroute_paint(f32 half, f32 z, Color color, b8 is_selected, b8 is_hovered) {
    const UI_THEME* theme = ui_theme_get();
    const E_UI_GRAPH_STYLE style = graph_theme_style(theme);
    const b8 is_angular = theme && theme->corner_radius <= 0.0f;
    UI_PAINT_LIST* paint = ui_paint_list_begin(4);
    const f32 unit = z < 0.35f ? 0.35f : z, radius = (style == UI_GRAPH_STYLE_UNREAL ? 6.5f : 5.5f) * unit;
    if (is_selected) paint_disc(paint, half, half, radius + 3.0f * unit, is_angular, graph_node_selected_color(theme));
    else if (is_hovered) paint_disc(paint, half, half, radius + 3.0f * unit, is_angular, (Color){{{color.r, color.g, color.b, 0.35f}}});
    if (is_selected || style == UI_GRAPH_STYLE_BLENDER) paint_disc(paint, half, half, radius + 1.0f * unit, is_angular, color_opaque(graph_bg_color(theme)));
    paint_disc(paint, half, half, radius, is_angular, color);
    UI_BOX* dot = painted_box("##grdot", half * 2.0f, half * 2.0f, paint, UI_BOX_FLAG_FLOATING);
    if (dot) {
        dot->layout.float_anchor = UI_FLOAT_PARENT;
        dot->layout.float_x = dot->layout.float_y = UI_FLOAT_CENTER;
    }
}

b8 ui_graph_reroutes_build(UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!state || !context) return false;
    const f32 z = state->zoom > 0.0f ? state->zoom : 1.0f;
    const f32 half = graph_uses_touch_sizing(state) ? ui_graph_touch_size(z) * 0.5f : z < 0.5f ? 6.0f : 12.0f * z;
    const b8 is_adding = (context->input.modifiers & UI_MODIFIER_SHIFT) != 0;
    b8 is_chosen = false;
    for (u32 i = 0; i < count; ++i) {
        for (u32 r = 0; r < wires[i].reroute_count; ++r) {
            const Vector2 at = *wires[i].reroutes[r].position;
            if (reroute_is_drawn(wires, i, at)) continue;
            const UI_RECT local = ui_graph_world_to_local(state, (UI_RECT){at.x, at.y, 0.0f, 0.0f});
            const b8 is_dragged = state->dragging_node && state->drag_node_id == UI_GRAPH_REROUTE_ID;
            if (!is_dragged && (local.x < -half || local.y < -half || local.x > state->viewport_rect.w + half || local.y > state->viewport_rect.h + half)) continue;
            ui_push_id_u64(((u64)i << 32) | r);
            UI_BOX* dot = ui_box_begin("##greroute", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
            if (!dot) {
                ui_pop_id();
                continue;
            }
            const UI_SIGNAL signal = ui_box_signal(dot);
            dot->role = UI_ROLE_BUTTON;
            dot->aria_label = "Reroute";
            dot->layout.float_offset = (Vector2){{{local.x - half, local.y - half}}};
            dot->size[UI_AXIS_X] = dot->size[UI_AXIS_Y] = UI_FIXED(half * 2.0f);

            f32 dx = 0.0f, dy = 0.0f;
            b8 is_moved = false;
            if (ui_box_external_drag(dot, &dx, &dy)) {
                is_moved = true;
            } else if (signal.press_started && !state->ignores_press && !state->linking) {
                state->dragging_node = !is_adding;
                state->drag_node_id = UI_GRAPH_REROUTE_ID;
                state->node_drag_last = context->pointer.position;
                ui_capture_set(dot->id);
                if (!is_adding) {
                    const b8 is_selected = true, was_selected = *wires[i].reroutes[r].is_selected;
                    for (u32 w = 0; w < count && !was_selected; ++w) for (u32 k = 0; k < wires[w].reroute_count; ++k) *wires[w].reroutes[k].is_selected = false;
                    reroute_change(wires, count, &wires[i], at, 0, &is_selected);
                    is_chosen = !was_selected;
                }
            } else if (signal.pressed && state->dragging_node && state->drag_node_id == UI_GRAPH_REROUTE_ID) {
                dx = context->pointer.position.x - state->node_drag_last.x;
                dy = context->pointer.position.y - state->node_drag_last.y;
                state->node_drag_last = context->pointer.position;
                is_moved = dx != 0.0f || dy != 0.0f;
            } else if (signal.pressed && is_adding && !state->linking && !state->dragging_node) {
                // A new wire, which goes the same way up to here.
                if (abs_f32(context->pointer.position.x - state->node_drag_last.x) + abs_f32(context->pointer.position.y - state->node_drag_last.y) > 5.0f) {
                    state->linking = state->link_from_is_output = state->link_pointer_moved = state->link_is_through = true;
                    state->link_started_this_frame = state->link_handled_this_frame = true;
                    state->link_from_was_linked = false;
                    state->link_from_node = wires[i].from_node;
                    state->link_from_socket = wires[i].from_socket;
                    state->link_from_world = state->link_through = at;
                    state->link_start_pointer = state->node_drag_last;
                    state->link_color = wires[i].color;
                    ui_capture_set(UI_ID_NONE);
                }
            } else if (signal.clicked && is_adding && !state->linking) {
                const b8 is_selected = !*wires[i].reroutes[r].is_selected;
                reroute_change(wires, count, &wires[i], at, 0, &is_selected);
            }
            if (is_moved) {
                const Vector2 to = {{{at.x + dx / z, at.y + dy / z}}};
                reroute_change(wires, count, &wires[i], at, &to, 0);
                dot->layout.float_offset = (Vector2){{{local.x + dx - half, local.y + dy - half}}};
            }
            reroute_paint(half, z, wires[i].color, *wires[i].reroutes[r].is_selected, signal.hovered);
            ui_box_end();
            ui_pop_id();
        }
    }
    if (state->dragging_node && state->drag_node_id == UI_GRAPH_REROUTE_ID && !context->pointer_down) {
        state->dragging_node = false;
        ui_capture_set(UI_ID_NONE);
    }
    return is_chosen;
}
//END Reroutes

b8 ui_graph_link_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK* out_link) {
    if (!state || !state->has_link_event) return false;
    if (out_link) {
        *out_link = state->link_event;
        out_link->is_through = state->link_is_through && !out_link->disconnected && state->link_from_is_output;
        out_link->through = state->link_through;
    }
    state->link_is_through = false;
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
