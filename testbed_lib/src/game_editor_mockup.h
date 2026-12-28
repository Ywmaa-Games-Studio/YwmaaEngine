#pragma once

#include <defines.h>
#include <input/input.h>
#include <math/math_types.h>
#include <ui/ui_color_picker.h>
#include <ui/ui_dock.h>
#include <ui/ui_graph.h>
#include "game_assets_table.h"

#define MOCKUP_LAYER_COUNT 1000
#define MOCKUP_NODE_COUNT 200
#define MOCKUP_MAX_LINKS 256
#define MOCKUP_MAX_STROKES 1024

typedef struct MOCKUP_STROKE_SEG {
    Vector2 a;
    Vector2 b;
    f32 radius;
    Color color;
} MOCKUP_STROKE_SEG;

typedef struct MOCKUP_NODE_LINK {
    u32 from_node;
    u32 from_socket;
    u32 to_node;
    u32 to_socket;
} MOCKUP_NODE_LINK;

typedef struct EDITOR_MOCKUP_STATE {
    b8 initialized;
    b8 open;
    UI_DOCK_SPACE dock;
    char saved_layout[4096];  // View > Save layout
    GAME_ASSETS_TABLE_STATE assets;
    //START Notes: what a window has to take: typing, a list that opens, files
    char notes[2048];
    char notes_file[128];  // the last one dropped
    i32 notes_kind;
    //END Notes
    // 1,000 virtualised layers, reorderable by drag-and-drop.
    u32 layer_order[MOCKUP_LAYER_COUNT];
    b8 layer_hidden[MOCKUP_LAYER_COUNT];  // by layer, not by row
    u32 selected_layer;
    // Curve editor: 4 cubic bezier control points in normalized [0..1].
    Vector2 curve_pts[4];
    i32 curve_drag_pt;
    // Paint canvas stroke buffer + brush color picker.
    MOCKUP_STROKE_SEG strokes[MOCKUP_MAX_STROKES];
    u32 stroke_count;
    b8 painting;
    Vector2 paint_last;
    INPUT_PEN_SAMPLE pen;  // the last sample
    Color brush_color;
    b8 color_picker_open;
    Vector2 color_picker_pos;
    UI_COLOR_PICKER_STATE color_picker;
    // 200-node Blender-style graph.
    UI_GRAPH_STATE graph;
    Vector2 node_pos[MOCKUP_NODE_COUNT];
    b8 node_collapsed[MOCKUP_NODE_COUNT];
    b8 node_selected[MOCKUP_NODE_COUNT];
    b8 node_is_gone[MOCKUP_NODE_COUNT];  // deleted: Shift+A and Shift+D bring math nodes back
    MOCKUP_NODE_LINK links[MOCKUP_MAX_LINKS];
    u32 link_count;
} EDITOR_MOCKUP_STATE;

void game_editor_mockup_build(EDITOR_MOCKUP_STATE* state);
