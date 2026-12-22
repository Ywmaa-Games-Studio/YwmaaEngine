#pragma once
// Pan/zoom node graph container with off-screen culling and single-layer bezier wire drawing
// (UISystem.md, section 8). Works on both RENDERED and HTML backends.

#include "ui_types.h"
#include "ui_paint.h"

typedef struct UI_GRAPH_STATE {
    Vector2 pan;
    f32 zoom;
    b8 panning;
    Vector2 pan_last;
} UI_GRAPH_STATE;

YAPI void ui_graph_init(UI_GRAPH_STATE* state);
YAPI UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height);
YAPI b8 ui_graph_node_visible(const UI_GRAPH_STATE* state, UI_RECT world_rect, UI_RECT viewport_rect);
YAPI UI_RECT ui_graph_world_to_local(const UI_GRAPH_STATE* state, UI_RECT world_rect);
YAPI void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color);
YAPI void ui_graph_end(void);
