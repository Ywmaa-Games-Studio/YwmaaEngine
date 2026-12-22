#pragma once
// UI core: box pool, IDs, tree building, pruning (UISystem.md, section 3).
// Immediate-style API on top of retained boxes. No renderer, platform or Emscripten includes.
//
//     ui_begin_frame(width, height);
//         UI_BOX* panel = ui_box_begin("settings", 0);
//         panel->layout.axis = UI_AXIS_Y;
//             UI_BOX* label = ui_box_make("volume_label", 0);
//             label->role = UI_ROLE_TEXT;
//             ui_box_text_set(label, "Volume");
//         ui_box_end();
//     ui_end_frame();  // prunes boxes not touched this frame, then lays out
//
// Interaction uses the previous frame's layout: ui_begin_frame hit-tests the boxes as they were
// drawn, and ui_box_signal tells the code building this frame whether a box is hovered, pressed
// or clicked.
//
// IDs: hash of the parent's ID (or the last pushed ID) and the label. "Delete##row" hashes the
// whole string; ui_label_display_length gives the part to show ("Delete"). In loops, push a
// stable item ID with ui_push_id_u64 so state follows the item when rows move.

#include "ui_types.h"
#include "memory/linear_allocator.h"

#define UI_MAX_DEPTH 64
#define UI_MAX_ID_STACK 128

typedef struct UI_CONFIG {
    u32 max_boxes;          // live boxes at once; 0 = 4096
    u64 frame_memory_size;  // per-frame bytes for strings; 0 = 256 KiB
    PFN_ui_measure_text measure_text;
    void* measure_user_data;
    // What UI_BACKEND_AUTO means. AUTO here means RENDERED.
    E_UI_BACKEND default_backend;
} UI_CONFIG;

#define UI_MAX_EXTERNAL_CLICKS 16

// Open addressing UI_ID -> pool index. Key 0 marks an empty slot (UI_ID_NONE is never used).
typedef struct UI_ID_MAP {
    UI_ID* keys;
    u32* values;
    u32 capacity;  // power of two
} UI_ID_MAP;

typedef struct UI_CONTEXT {
    UI_CONFIG config;

    UI_BOX* boxes;     // [box_capacity]; index 0 is a scratch box, never live
    u32 box_capacity;  // max_boxes + 1
    u32 free_head;     // free boxes, linked through next_sibling
    u32 live_count;
    UI_ID_MAP map;

    LINEAR_ALLOCATOR frame_memory;
    u64 frame_index;
    b8 in_frame;
    u32 root;
    // Parent of the HTML panels. Engine layout, drawing and hit-testing never see this tree;
    // the HTML backend (ui_html.h) mirrors it into the DOM.
    u32 html_root;

    u32 parent_stack[UI_MAX_DEPTH];
    u32 id_depth_at_parent[UI_MAX_DEPTH];
    u32 parent_depth;
    UI_ID id_stack[UI_MAX_ID_STACK];
    u32 id_depth;

    u32 duplicate_id_count;  // this frame

    //START Interaction, from hit-testing last frame's layout in ui_begin_frame
    UI_INPUT input;
    b8 pointer_was_down;
    UI_ID hot_id;      // topmost clickable box under the pointer
    UI_ID active_id;   // pressed on, until the pointer is released
    UI_ID clicked_id;  // released over the box it was pressed on, this frame
    b8 wants_pointer;  // the pointer is over UI, or dragging from it
    // Clicks reported by a backend that does its own hit-testing (HTML): queued by
    // ui_event_click, seen by ui_box_signal during the next frame.
    UI_ID pending_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 pending_click_count;
    UI_ID external_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 external_click_count;
    //END Interaction

    UI_DRAW_ITEM* draw_order;  // [box_capacity], rebuilt by ui_end_frame
    u32 draw_order_count;
} UI_CONTEXT;

//START Context
YAPI b8 ui_context_create(const UI_CONFIG* config, UI_CONTEXT* out_context);
YAPI void ui_context_destroy(UI_CONTEXT* context);
// The context the ui_* building functions work on.
YAPI void ui_context_set_current(UI_CONTEXT* context);
YAPI UI_CONTEXT* ui_context_get_current(void);
//END Context

//START Frame
// Starts building. The root box is a column of the given size.
YAPI void ui_begin_frame(f32 width, f32 height);
// Removes boxes not touched this frame, then runs layout.
YAPI void ui_end_frame(void);
//END Frame

//START Boxes
// Creates or finds a box and makes it the parent of the boxes made until ui_box_end.
// label may be 0 for an anonymous box, keyed by its position among its siblings.
YAPI UI_BOX* ui_box_begin(const char* label, u32 flags);
YAPI void ui_box_end(void);
// Creates or finds a leaf box.
YAPI UI_BOX* ui_box_make(const char* label, u32 flags);
// Copies text into frame memory and sets it on the box.
YAPI void ui_box_text_set(UI_BOX* box, const char* text);
// The same for the first length bytes of text.
YAPI void ui_box_text_set_n(UI_BOX* box, const char* text, u32 length);
// The live box with this ID, or 0.
YAPI UI_BOX* ui_box_from_id(UI_ID id);
YAPI UI_BOX* ui_box_root(void);
//END Boxes

//START Backends
// AUTO becomes the context's default backend.
YAPI E_UI_BACKEND ui_backend_resolve(E_UI_BACKEND backend);
// Makes the HTML root the parent of the next boxes, so a top-level panel made now becomes an
// HTML panel. Only works at the top level (the parent is the root); returns false otherwise,
// and the panel stays in the tree it is in. Boxes inside an HTML panel are HTML too.
YAPI b8 ui_html_scope_begin(void);
// Ends ui_html_scope_begin if the HTML root is the current parent; otherwise does nothing.
YAPI void ui_html_scope_end(void);
//END Backends

//START Interaction
// Pointer state for the next ui_begin_frame.
YAPI void ui_input_set(const UI_INPUT* input);
YAPI UI_SIGNAL ui_box_signal(const UI_BOX* box);
// A click a backend detected itself (a DOM click on an HTML panel). ui_box_signal reports it as
// clicked during the next frame.
YAPI void ui_event_click(UI_ID id);
// True when the pointer is over a UI box (or dragging from one): the game should ignore it.
YAPI b8 ui_wants_pointer(void);
// Boxes in draw order with their clip rectangles, from the last ui_end_frame.
YAPI const UI_DRAW_ITEM* ui_draw_order_get(u32* out_count);
//END Interaction

//START IDs
YAPI void ui_push_id_u64(u64 value);
YAPI void ui_push_id_str(const char* str);
YAPI void ui_pop_id(void);
// The ID a box with this label would get here and now.
YAPI UI_ID ui_id_from_label(const char* label);
// Bytes of the label to display: everything before "##".
YAPI u32 ui_label_display_length(const char* label);
//END IDs
