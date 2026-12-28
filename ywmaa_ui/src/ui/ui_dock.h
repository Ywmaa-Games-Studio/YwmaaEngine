#pragma once
// Application-owned docking layout tree built from standard UI boxes (UISystem.md, section 8).
// Horizontal and vertical splits with draggable splitters, panes in tabs that can be dragged to another place or out
// into a window of their own, and a text form to save. Works the same on both backends.
//
// Where the program can have more windows of the system (UI_CONFIG.windows), a tab let go outside of all of them gets one.
// It can be dragged from there to any other, and closing the window puts its panes back.

#include "ui_types.h"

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

// Panes in a window of their own: one inside the UI, or one of the system.
typedef struct UI_DOCK_FLOAT {
    u32 number;  // tells the windows apart
    u32 root;
    Vector2 position, size;
    //START Windows of the system. Where there can't be any, they are inside the UI like the others
    b8 is_system;
    b8 has_position;  // position is known, in the desktop's pixels
    b8 must_place;    // put it at its position and size even if it is open
    // Where the panes go when it closes: next to a pane, or next to the split that is home_levels above that one.
    u32 home_pane;    // UI_DOCK_NONE: wherever there is room
    u32 home_side;    // E_UI_DOCK_SIDE
    u32 home_index;   // among the tabs, for UI_DOCK_CENTER
    u32 home_levels;
    f32 home_ratio;
    //END Windows of the system
} UI_DOCK_FLOAT;

typedef struct UI_DOCK_SPACE {
    UI_DOCK_NODE nodes[UI_DOCK_MAX_NODES];
    u32 node_count;  // with the ones that aren't used now
    u32 root;
    UI_DOCK_FLOAT floats[UI_DOCK_MAX_FLOATS];
    u32 float_count;
} UI_DOCK_SPACE;

// Where a pane goes in a node: with its tabs, or next to it.
typedef enum E_UI_DOCK_SIDE {
    UI_DOCK_CENTER = 0,
    UI_DOCK_LEFT,
    UI_DOCK_RIGHT,
    UI_DOCK_TOP,
    UI_DOCK_BOTTOM
} E_UI_DOCK_SIDE;

typedef void (*PFN_ui_dock_draw_pane)(u32 pane_id, void* user_data);

YAPI void ui_dock_init(UI_DOCK_SPACE* dock);
YAPI u32 ui_dock_split(UI_DOCK_SPACE* dock, u32 node, E_UI_AXIS axis, f32 ratio, u32* out_first, u32* out_second);
YAPI void ui_dock_add_tab(UI_DOCK_SPACE* dock, u32 node, u32 pane_id);
// The node a pane is in, or UI_DOCK_NONE.
YAPI u32 ui_dock_find(const UI_DOCK_SPACE* dock, u32 pane_id);
// Moves a pane, or adds it. index is its place among the tabs, for UI_DOCK_CENTER. Nodes that get empty go away; the
// others keep their number. False when there is no room, and then nothing changed.
YAPI b8 ui_dock_place(UI_DOCK_SPACE* dock, u32 pane_id, u32 node, E_UI_DOCK_SIDE side, u32 index);
// Puts a pane in a window of its own.
YAPI b8 ui_dock_float(UI_DOCK_SPACE* dock, u32 pane_id, Vector2 position, Vector2 size);
// The same in a window of the system. position is in the desktop's pixels, 0: the system chooses.
YAPI b8 ui_dock_float_system(UI_DOCK_SPACE* dock, u32 pane_id, const Vector2* position, Vector2 size);
// Puts the panes of a window of the system back to where they came from, or wherever there is room. Without any, it becomes
// a window inside the UI. window: index in floats.
YAPI void ui_dock_window_return(UI_DOCK_SPACE* dock, u32 window);
YAPI void ui_dock_close(UI_DOCK_SPACE* dock, u32 pane_id);
// Selects the tab of a pane, and adds the pane where there is room when it was closed.
YAPI b8 ui_dock_show(UI_DOCK_SPACE* dock, u32 pane_id);

// How the tabs of a pane look.
typedef enum E_UI_DOCK_TABS {
    UI_DOCK_TABS_BOXED = 0,  // each in a frame, inside of the pane
    UI_DOCK_TABS_FLAT,       // without frames, in a strip over the pane with window_title_bg. The chosen one is filled
    UI_DOCK_TABS_JOINED      // the same, and the chosen one has the pane's color and goes on into it
} E_UI_DOCK_TABS;

typedef struct UI_DOCK_CONFIG {
    const char* const* titles;  // by pane id
    PFN_ui_dock_draw_pane draw_pane;
    void* user_data;
    b8 can_move;   // drag tabs to other panes, to the sides of panes, or out into a window
    b8 can_close;
    b8 hides_close;  // no X in the tabs: they close with their menu or the middle button
    E_UI_DOCK_TABS tabs;
    f32 gap;  // between two panes. 0: 6. What is dragged there stays at least as wide as the theme's handle_size
} UI_DOCK_CONFIG;
YAPI void ui_dock_render_ex(UI_DOCK_SPACE* dock, const char* label, const UI_DOCK_CONFIG* config);
// Without moving or closing tabs.
YAPI void ui_dock_render(UI_DOCK_SPACE* dock, const char* label, const char* const* pane_titles,
                         PFN_ui_dock_draw_pane draw_pane, void* user_data);
YAPI u32 ui_dock_serialize(const UI_DOCK_SPACE* dock, char* out, u32 capacity);
YAPI b8 ui_dock_deserialize(UI_DOCK_SPACE* dock, const char* text);
