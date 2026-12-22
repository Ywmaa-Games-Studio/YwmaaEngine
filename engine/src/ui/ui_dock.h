#pragma once
// Application-owned docking layout tree built from standard UI boxes (UISystem.md, section 8).
// Supports horizontal/vertical splits with draggable splitters, tabbed panes, and text
// serialization. Works identically on both RENDERED and HTML backends.

#include "ui_types.h"

#define UI_DOCK_MAX_NODES 64
#define UI_DOCK_MAX_TABS 8
#define UI_DOCK_NONE 0xFFFFFFFFu

typedef enum E_UI_DOCK_NODE_TYPE {
    UI_DOCK_EMPTY = 0,
    UI_DOCK_SPLIT_X,
    UI_DOCK_SPLIT_Y,
    UI_DOCK_TABS
} E_UI_DOCK_NODE_TYPE;

typedef struct UI_DOCK_NODE {
    E_UI_DOCK_NODE_TYPE type;
    f32 ratio;  // 0.1..0.9 for split nodes
    i32 active_tab;
    u32 left, right;
    u32 tab_ids[UI_DOCK_MAX_TABS];
    u32 tab_count;
} UI_DOCK_NODE;

typedef struct UI_DOCK_SPACE {
    UI_DOCK_NODE nodes[UI_DOCK_MAX_NODES];
    u32 node_count;
    u32 root;
} UI_DOCK_SPACE;

typedef void (*PFN_ui_dock_draw_pane)(u32 pane_id, void* user_data);

YAPI void ui_dock_init(UI_DOCK_SPACE* dock);
YAPI u32 ui_dock_split(UI_DOCK_SPACE* dock, u32 node, E_UI_AXIS axis, f32 ratio, u32* out_first, u32* out_second);
YAPI void ui_dock_add_tab(UI_DOCK_SPACE* dock, u32 node, u32 pane_id);
YAPI void ui_dock_render(UI_DOCK_SPACE* dock, const char* label, const char* const* pane_titles,
                         PFN_ui_dock_draw_pane draw_pane, void* user_data);
YAPI u32 ui_dock_serialize(const UI_DOCK_SPACE* dock, char* out, u32 capacity);
YAPI b8 ui_dock_deserialize(UI_DOCK_SPACE* dock, const char* text);
