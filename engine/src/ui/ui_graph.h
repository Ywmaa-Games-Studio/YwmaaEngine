#pragma once
// Pan/zoom Blender-style node graph container with grid, off-screen culling, draggable/collapsible
// nodes, color-coded typed sockets, and single-layer bezier wire drawing (UISystem.md, section 8).
// Works on both RENDERED and HTML backends.

#include "ui_types.h"
#include "ui_paint.h"

typedef enum E_UI_SOCKET_TYPE {
    UI_SOCKET_FLOAT = 0,
    UI_SOCKET_VECTOR = 1,
    UI_SOCKET_COLOR = 2,
    UI_SOCKET_SHADER = 3,
    UI_SOCKET_INT = 4,
    UI_SOCKET_BOOL = 5,
    UI_SOCKET_CUSTOM = 6
} E_UI_SOCKET_TYPE;

typedef struct UI_GRAPH_LINK {
    u32 from_node;
    u32 from_socket;
    u32 to_node;
    u32 to_socket;
    b8 disconnected;  // true when user pulled an existing wire off an input socket
} UI_GRAPH_LINK;

typedef struct UI_GRAPH_STATE {
    Vector2 pan;
    f32 zoom;
    b8 panning;
    Vector2 pan_last;

    // Viewport geometry recorded in ui_graph_begin.
    UI_RECT viewport_rect;
    Vector2 graph_screen_origin;

    // Node dragging.
    u32 drag_node_id;
    b8 dragging_node;
    Vector2 node_drag_last;

    // Active wire creation / rewiring.
    b8 linking;
    u32 link_from_node;
    u32 link_from_socket;
    b8 link_from_is_output;
    b8 link_from_was_linked;
    Vector2 link_from_world;
    Vector2 link_start_pointer;
    Color link_color;
    b8 link_pointer_moved;
    b8 link_started_this_frame;
    b8 link_handled_this_frame;
    b8 link_just_released;
    b8 prev_pointer_down;

    // Completed link/disconnect event for ui_graph_link_poll.
    b8 has_link_event;
    UI_GRAPH_LINK link_event;

    // Active node context between ui_graph_node_begin and ui_graph_node_end.
    u32 current_node_id;
    Vector2 current_node_world_pos;
    f32 current_node_world_w;
    u32 current_node_row_idx;
    b8 current_node_collapsed;
} UI_GRAPH_STATE;

#define UI_GRAPH_MIN_ZOOM 0.45f
#define UI_GRAPH_MAX_ZOOM 1.65f

YAPI void ui_graph_init(UI_GRAPH_STATE* state);
YAPI Color ui_socket_type_color(E_UI_SOCKET_TYPE type);

YAPI UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height);
YAPI b8 ui_graph_node_visible(const UI_GRAPH_STATE* state, UI_RECT world_rect, UI_RECT viewport_rect);
YAPI UI_RECT ui_graph_world_to_local(const UI_GRAPH_STATE* state, UI_RECT world_rect);
YAPI void ui_graph_clamp_pan(UI_GRAPH_STATE* state, UI_RECT content_world_bounds);
YAPI void ui_graph_draw_grid(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, UI_RECT viewport_rect);
YAPI void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color);
YAPI void ui_graph_link_draw_preview(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state);

// Blender-style node container. Returns false if culled off-screen (caller must skip body and NOT call ui_graph_node_end).
YAPI b8 ui_graph_node_begin(UI_GRAPH_STATE* state, u32 node_id, const char* title, Color header_color, Vector2* world_pos, f32 world_width, b8* collapsed, b8 selected, b8* out_clicked);
YAPI void ui_graph_node_end(void);

// Typed socket row inside an open node. Reports world-space anchor in *out_world_pos (even when collapsed).
// Returns true if the socket was clicked/interacted with.
YAPI b8 ui_graph_socket(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos);

// Polls and clears the most recent link/disconnect event.
YAPI b8 ui_graph_link_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK* out_link);
YAPI void ui_graph_end(void);
