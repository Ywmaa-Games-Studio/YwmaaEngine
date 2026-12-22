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
} UI_CONFIG;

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

    u32 parent_stack[UI_MAX_DEPTH];
    u32 id_depth_at_parent[UI_MAX_DEPTH];
    u32 parent_depth;
    UI_ID id_stack[UI_MAX_ID_STACK];
    u32 id_depth;

    u32 duplicate_id_count;  // this frame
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
// The live box with this ID, or 0.
YAPI UI_BOX* ui_box_from_id(UI_ID id);
YAPI UI_BOX* ui_box_root(void);
//END Boxes

//START IDs
YAPI void ui_push_id_u64(u64 value);
YAPI void ui_push_id_str(const char* str);
YAPI void ui_pop_id(void);
// The ID a box with this label would get here and now.
YAPI UI_ID ui_id_from_label(const char* label);
// Bytes of the label to display: everything before "##".
YAPI u32 ui_label_display_length(const char* label);
//END IDs
