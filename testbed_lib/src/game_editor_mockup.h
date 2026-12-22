#pragma once

#include <defines.h>
#include <math/math_types.h>
#include <ui/ui_dock.h>
#include <ui/ui_graph.h>

#define MOCKUP_LAYER_COUNT 1000
#define MOCKUP_NODE_COUNT 200
#define MOCKUP_MAX_STROKES 512

typedef struct MOCKUP_STROKE_SEG {
    Vector2 a;
    Vector2 b;
    f32 radius;
} MOCKUP_STROKE_SEG;

typedef struct EDITOR_MOCKUP_STATE {
    b8 initialized;
    b8 open;
    UI_DOCK_SPACE dock;
    // 1,000 virtualised layers, reorderable by drag-and-drop.
    u32 layer_order[MOCKUP_LAYER_COUNT];
    u32 selected_layer;
    // Curve editor: 4 cubic bezier control points in normalized [0..1].
    Vector2 curve_pts[4];
    i32 curve_drag_pt;
    // Paint canvas stroke buffer.
    MOCKUP_STROKE_SEG strokes[MOCKUP_MAX_STROKES];
    u32 stroke_count;
    b8 painting;
    Vector2 paint_last;
    // 200-node graph.
    UI_GRAPH_STATE graph;
} EDITOR_MOCKUP_STATE;

void game_editor_mockup_build(EDITOR_MOCKUP_STATE* state);
