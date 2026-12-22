#include "ui_graph.h"
#include "ui_core.h"
#include "ui_widgets.h"

void ui_graph_init(UI_GRAPH_STATE* state) {
    if (!state) return;
    state->pan = (Vector2){{{0.0f, 0.0f}}};
    state->zoom = 1.0f;
    state->panning = false;
    state->pan_last = (Vector2){{{0.0f, 0.0f}}};
}

UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height) {
    UI_CONTEXT* context = ui_context_get_current();
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_CLIP | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (!box) return 0;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    box->style.background = theme->input;
    box->style.border_color = theme->panel_border;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius;

    if (state && context) {
        if (state->zoom <= 0.0f) state->zoom = 1.0f;
        UI_SIGNAL sig = ui_box_signal(box);

        // Pan via dragging graph background (both RENDERED and HTML).
        f32 dx = 0.0f, dy = 0.0f;
        if (ui_box_external_drag(box, &dx, &dy)) {
            state->pan.x += dx;
            state->pan.y += dy;
        } else if (sig.press_started) {
            state->panning = true;
            state->pan_last = context->input.pointer;
        } else if (sig.pressed && state->panning) {
            state->pan.x += context->input.pointer.x - state->pan_last.x;
            state->pan.y += context->input.pointer.y - state->pan_last.y;
            state->pan_last = context->input.pointer;
        } else if (!sig.pressed) {
            state->panning = false;
        }

        // Zoom via wheel when hovering graph.
        if (sig.hovered && context->input.scroll.y != 0.0f) {
            f32 old_zoom = state->zoom;
            f32 factor = context->input.scroll.y > 0.0f ? 1.12f : (1.0f / 1.12f);
            f32 next_zoom = old_zoom * factor;
            if (next_zoom < 0.25f) next_zoom = 0.25f;
            if (next_zoom > 2.5f) next_zoom = 2.5f;
            Vector2 local = ui_box_local_pointer(box);
            state->pan.x = local.x - (local.x - state->pan.x) * (next_zoom / old_zoom);
            state->pan.y = local.y - (local.y - state->pan.y) * (next_zoom / old_zoom);
            state->zoom = next_zoom;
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

void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color) {
    if (!paint) return;
    f32 z = state && state->zoom > 0.0f ? state->zoom : 1.0f;
    f32 px = state ? state->pan.x : 0.0f;
    f32 py = state ? state->pan.y : 0.0f;
    f32 x0 = from_world.x * z + px, y0 = from_world.y * z + py;
    f32 x3 = to_world.x * z + px, y3 = to_world.y * z + py;
    f32 dist = x3 - x0;
    if (dist < 0.0f) dist = -dist;
    f32 handle = dist * 0.5f;
    if (handle < 30.0f * z) handle = 30.0f * z;
    ui_paint_bezier(paint, x0, y0, x0 + handle, y0, x3 - handle, y3, x3, y3, thickness * z, color);
}

void ui_graph_end(void) {
    ui_box_end();
}
