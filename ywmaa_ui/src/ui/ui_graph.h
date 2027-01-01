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
    UI_SOCKET_CUSTOM = 6,
    UI_SOCKET_EXEC = 7,  // what runs next
    UI_SOCKET_POSE = 8   // of a skeleton
} E_UI_SOCKET_TYPE;

typedef enum E_UI_GRAPH_PRESET {
    UI_GRAPH_PRESET_AUTO = 0,     // TOUCH when theme->control_height >= 44 or touch/hand pointer active; else BLENDER
    UI_GRAPH_PRESET_BLENDER,      // Desktop: MMB pan, LMB box-select on empty canvas, wheel zoom, Blender keys, drag-to-connect
    UI_GRAPH_PRESET_TOUCH         // Android/Touch: one-finger pan, tap-to-connect, pinch zoom, long-press context menu, 44px+ targets
} E_UI_GRAPH_PRESET;

typedef struct UI_GRAPH_LINK {
    u32 from_node;
    u32 from_socket;
    u32 to_node;
    u32 to_socket;
    b8 disconnected;  // true when user pulled an existing wire off an input socket
    b8 is_through;    // it began at a reroute: it goes the same way up to there
    Vector2 through;
} UI_GRAPH_LINK;

typedef struct UI_GRAPH_LINK_DROP {
    u32 from_node;
    u32 from_socket;
    b8 from_is_output;
    Vector2 drop_world_pos;
    Vector2 drop_screen_pos;
} UI_GRAPH_LINK_DROP;

typedef struct UI_GRAPH_STATE {
    E_UI_GRAPH_PRESET preset;
    Vector2 pan;
    f32 zoom;
    b8 panning;
    b8 mid_panning;
    b8 pan_moved;
    Vector2 pan_last;

    // Right-click cancel & empty-canvas deselection tracking.
    b8 prev_right_down;
    b8 suppress_context_menu;
    b8 move_cancelled_by_right;
    b8 clear_selection_requested;

    // Box selection (Blender desktop preset).
    b8 box_selecting;
    b8 box_select_additive;
    b8 box_select_just_finished;
    Vector2 box_select_start;
    Vector2 box_select_end;
    UI_RECT box_select_world;

    // Right-click / long-press / Menu-key context menu event.
    b8 has_context_menu;
    Vector2 context_menu_screen_pos;
    Vector2 context_menu_world_pos;

    // Viewport geometry recorded in ui_graph_begin.
    UI_RECT viewport_rect;
    Vector2 graph_screen_origin;

    // Shift and the right button draw a line: wires that it crosses get a reroute.
    b8 is_slashing;
    b8 has_slash;
    Vector2 slash_start;  // in the world
    Vector2 slash_end;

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
    b8 link_is_through;    // it began at a reroute, not at a socket
    Vector2 link_through;
    b8 link_started_this_frame;
    b8 link_handled_this_frame;
    b8 link_just_released;
    b8 prev_pointer_down;

    // Completed link/disconnect event for ui_graph_link_poll.
    b8 has_link_event;
    UI_GRAPH_LINK link_event;

    // Released wire over empty canvas for ui_graph_link_drop_poll.
    b8 has_link_drop;
    UI_GRAPH_LINK_DROP link_drop;

    // Nodes that follow the pointer after G (ui_graph_keys).
    b8 is_moving;
    u32 move_axis;         // 0: both, 1: only sideways, 2: only up and down
    Vector2 move_from;     // the pointer in the world, when it began
    Vector2 move_applied;  // how far they are from their places
    b8 ignores_press;      // this frame's press ended that, and isn't for the node below it

    // Active node context between ui_graph_node_begin and ui_graph_node_end.
    u32 current_node_id;
    Vector2 current_node_world_pos;
    f32 current_node_world_w;
    u32 current_node_row_idx;
    b8 current_node_collapsed;
} UI_GRAPH_STATE;

// What ui_graph_keys moves, selects and shows.
typedef struct UI_GRAPH_NODE {
    Vector2* position;  // in the world. 0: this one doesn't exist now
    Vector2 size;
    b8* is_selected;
} UI_GRAPH_NODE;

typedef enum E_UI_GRAPH_KEY {
    UI_GRAPH_KEY_NONE = 0,
    // Done already, for programs that keep steps for undo:
    UI_GRAPH_KEY_SELECTED,   // A: all, and again: none
    UI_GRAPH_KEY_MOVED,      // G, then a click or Enter. Escape takes the way back, and tells nothing
    // For the program:
    UI_GRAPH_KEY_ADD,        // Shift+A: a menu with nodes, at the pointer
    UI_GRAPH_KEY_DUPLICATE,  // Shift+D: copy the selected ones, select the copies and call ui_graph_move_begin
    UI_GRAPH_KEY_DELETE      // X or Delete
} E_UI_GRAPH_KEY;

typedef struct UI_GRAPH_NODE_DESC {
    u32 id;
    const char* title;
    const char* icon;         // of ui_icons.h, for what kind of node it is. Only UI_GRAPH_STYLE_UNREAL shows it. May be 0
    const char* status_icon;  // shown in all styles, like a breakpoint. May be 0
    Color status_color;
    Color color;              // of the header. Alpha 0: UI_THEME.graph_node_header
    Color outline;            // alpha 0: none. Behind the one of selected nodes
    Vector2* position;
    f32 width;
    b8* is_collapsed;         // 0: can't be
    b8 is_selected;
    b8 is_active;             // the one of the selected nodes that is shown in an inspector
} UI_GRAPH_NODE_DESC;

// Those of Blender's node editor (space_node.cc). Godot has 0.23 to 2.07.
#define UI_GRAPH_MIN_ZOOM 0.05f
#define UI_GRAPH_MAX_ZOOM 2.31f

// Of ui_graph_reroutes_build, in UI_GRAPH_STATE.drag_node_id.
#define UI_GRAPH_REROUTE_ID 0xFFFFFFF0U

// A point that a wire goes through, to keep a graph tidy. Blender, Unreal and Godot call it a reroute. Wires of the same
// socket that go through the same place have one together.
typedef struct UI_GRAPH_REROUTE {
    Vector2* position;  // in the world
    b8* is_selected;
} UI_GRAPH_REROUTE;

typedef struct UI_GRAPH_WIRE {
    u32 from_node, from_socket;
    Vector2 from, to;  // in the world
    f32 thickness;
    Color color;
    const UI_GRAPH_REROUTE* reroutes;  // in the order the wire goes through them
    u32 reroute_count;
} UI_GRAPH_WIRE;

// Where a wire gets a new reroute.
typedef struct UI_GRAPH_REROUTE_PLACE {
    u32 wire;
    u32 index;  // in its reroutes
    Vector2 position;
} UI_GRAPH_REROUTE_PLACE;

YAPI void ui_graph_init(UI_GRAPH_STATE* state);
YAPI void ui_graph_preset_set(UI_GRAPH_STATE* state, E_UI_GRAPH_PRESET preset);
YAPI E_UI_GRAPH_PRESET ui_graph_preset_resolve(const UI_GRAPH_STATE* state);
YAPI Color ui_socket_type_color(E_UI_SOCKET_TYPE type);

YAPI UI_BOX* ui_graph_begin(const char* label, UI_GRAPH_STATE* state, f32 width, f32 height);
YAPI b8 ui_graph_node_visible(const UI_GRAPH_STATE* state, UI_RECT world_rect, UI_RECT viewport_rect);
YAPI UI_RECT ui_graph_world_to_local(const UI_GRAPH_STATE* state, UI_RECT world_rect);
YAPI void ui_graph_clamp_pan(UI_GRAPH_STATE* state, UI_RECT content_world_bounds);
YAPI void ui_graph_draw_grid(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, UI_RECT viewport_rect);
YAPI void ui_graph_draw_selection_box(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state);
YAPI void ui_graph_wire(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color);
YAPI void ui_graph_arrow(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, Vector2 from_world, Vector2 to_world, f32 thickness, Color color, f32 curve_offset);
YAPI void ui_graph_link_draw_preview(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state);
// The program's name for the graph, large in a corner. Only in UI_GRAPH_STYLE_UNREAL.
YAPI void ui_graph_draw_watermark(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, const char* text);
// How high a node with so many rows of sockets is, in the world.
YAPI f32 ui_graph_node_height(const UI_GRAPH_STATE* state, u32 row_count);
YAPI f32 ui_graph_socket_anchor_y(const UI_GRAPH_STATE* state, f32 node_y, b8 collapsed, u32 row_idx);

// Blender-style node container. Returns false if culled off-screen (caller must skip body and NOT call ui_graph_node_end).
YAPI b8 ui_graph_node_begin(UI_GRAPH_STATE* state, u32 node_id, const char* title, Color header_color, Vector2* world_pos, f32 world_width, b8* collapsed, b8 selected, b8* out_clicked);
YAPI b8 ui_graph_node_begin_ex(UI_GRAPH_STATE* state, const UI_GRAPH_NODE_DESC* desc, b8* out_clicked);
YAPI void ui_graph_node_end(void);

// Typed socket row inside an open node. Reports world-space anchor in *out_world_pos (even when collapsed).
// Returns true if the socket was clicked/interacted with. custom_color with an alpha is used in place of the type's color.
YAPI b8 ui_graph_socket(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos);
// Like ui_graph_socket, but leaves the horizontal socket row open for inline widgets (e.g. default value editors).
// Returns true when expanded (caller must call ui_graph_socket_row_end); returns false when collapsed (do NOT call end).
YAPI b8 ui_graph_socket_row_begin(UI_GRAPH_STATE* state, u32 node_id, u32 socket_id, b8 is_output, E_UI_SOCKET_TYPE type, Color custom_color, const char* label, b8 is_linked, Vector2* out_world_pos);
YAPI void ui_graph_socket_row_end(void);

// Keys as in Blender, while the pointer is over the graph and nothing is typed: A, G (then X or Y for one axis), Shift+A,
// Shift+D, X, F (shows the selected nodes, or all) and Home (all). Call it after ui_graph_begin, before the nodes, so that
// they are drawn where they are. The graph has the focus while the pointer is over it, so that keys come here. HTML panels don't report letters without a text field.
YAPI E_UI_GRAPH_KEY ui_graph_keys(UI_GRAPH_STATE* state, UI_BOX* graph, const UI_GRAPH_NODE* nodes, u32 count);
// The selected nodes follow the pointer until a click or Enter, as after G.
YAPI void ui_graph_move_begin(UI_GRAPH_STATE* state);
// The pointer in the graph's world, for placing a new node.
YAPI Vector2 ui_graph_pointer_world(const UI_GRAPH_STATE* state);
// Pans and zooms so that this part of the world is in the middle.
YAPI void ui_graph_show(UI_GRAPH_STATE* state, UI_RECT world_rect);

YAPI void ui_graph_wires_draw(UI_PAINT_LIST* paint, const UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count);
// The wire at a point of the world, or near to it. Returns false if there is none.
YAPI b8 ui_graph_wire_find(const UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count, Vector2 at, UI_GRAPH_REROUTE_PLACE* out_place);
// Reroutes that the user made in this frame: with a double click on a wire, or with Shift and the right button across wires.
// At most one for each wire. Returns how many.
YAPI u32 ui_graph_reroutes_poll(UI_GRAPH_STATE* state, UI_BOX* graph, const UI_GRAPH_WIRE* wires, u32 count, UI_GRAPH_REROUTE_PLACE* out_places, u32 capacity);
// The dots, which can be dragged and selected. Shift and dragging begins a new wire there. Call it after the nodes. Returns
// true when one was clicked without Shift: then nothing else should stay selected.
YAPI b8 ui_graph_reroutes_build(UI_GRAPH_STATE* state, const UI_GRAPH_WIRE* wires, u32 count);
// How high something that fingers press is, in UI units. Smaller when the graph is seen from far away.
YAPI f32 ui_graph_touch_size(f32 zoom);
// Text of this size can't be read: leave it out. Sizes of fonts in a graph are the zoom times the size at a zoom of 1.
YAPI b8 ui_graph_text_is_hidden(f32 font_size);

// Polls and clears the most recent link/disconnect event.
YAPI b8 ui_graph_link_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK* out_link);
// Polls and clears the most recent wire release over empty canvas.
YAPI b8 ui_graph_link_drop_poll(UI_GRAPH_STATE* state, UI_GRAPH_LINK_DROP* out_drop);
// Polls and clears the most recent context menu request (right-click, long-press, or Menu key).
YAPI b8 ui_graph_context_menu_poll(UI_GRAPH_STATE* state, Vector2* out_screen_pos, Vector2* out_world_pos);
YAPI void ui_graph_end(void);
