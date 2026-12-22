#pragma once
// HTML backend: mirrors the HTML panels (the tree under UI_CONTEXT.html_root) into the DOM
// (UISystem.md, section 6). ui_html_diff compares the tree with what the DOM was last told and
// writes only the changes to one command buffer, which web/ui_dom.js applies in one pass. An
// idle panel writes nothing, so the web side makes no call at all.
//
// Plain C with no Emscripten include: the web glue lives in ui_system.c, and the unit tests run
// the diff natively.
//
// Command buffer: little-endian u32 words. Each command is an E_UI_HTML_OP followed by its
// operands. Strings are a byte length followed by the UTF-8 bytes, padded with zeros to 4 bytes.
// A handle is the box's pool index; 0 as a parent means the UI root element.

#include "ui_core.h"

typedef enum E_UI_HTML_OP {
    UI_HTML_OP_CREATE = 1,  // handle, role (E_UI_ROLE)
    UI_HTML_OP_REMOVE,      // handle
    UI_HTML_OP_INSERT,      // handle, parent handle, previous sibling handle (0: first child)
    UI_HTML_OP_SET_TEXT,    // handle, string
    UI_HTML_OP_SET_STYLE,   // handle, string: CSS declarations for the element's style attribute
    UI_HTML_OP_SET_FLAGS    // handle, flags (E_UI_BOX_FLAGS): disabled, focusable
} E_UI_HTML_OP;

// Events from the DOM, written by web/ui_dom.js into the buffer ui_system hands it:
// u32 count, u32 capacity, then count records of {u32 type, u32 handle}.
typedef enum E_UI_HTML_EVENT {
    UI_HTML_EVENT_CLICK = 1
} E_UI_HTML_EVENT;

// What the DOM was last told about the box at the same pool index.
typedef struct UI_HTML_NODE {
    UI_ID id;          // the box the element belongs to; reused indices get a new element
    u32 parent;        // handles, as last inserted
    u32 previous;
    u64 style_hash;    // of the inputs the CSS is made from
    u64 text_hash;
    u32 flags;
    u32 seen_frame;    // diff number this node was last visited in
    b8 live;           // the element exists
} UI_HTML_NODE;

typedef struct UI_HTML_STATE {
    UI_HTML_NODE* nodes;  // [node_capacity], indexed by handle
    u32 node_capacity;
    u8* commands;
    u32 command_size;
    u32 command_capacity;
    u32 frame;
} UI_HTML_STATE;

YAPI b8 ui_html_create(u32 box_capacity, UI_HTML_STATE* out_state);
YAPI void ui_html_destroy(UI_HTML_STATE* state);

/**
 * @brief Writes the commands that bring the DOM in line with the context's HTML tree. Call after
 * ui_end_frame. The commands stay in state->commands until the next call.
 * @return The number of bytes written; 0 when nothing changed.
 */
YAPI u32 ui_html_diff(UI_HTML_STATE* state, const UI_CONTEXT* context);

// The ID of the box a handle in an event refers to, or UI_ID_NONE if that element is gone.
YAPI UI_ID ui_html_handle_id(const UI_HTML_STATE* state, u32 handle);

// The CSS declarations for a box (exposed for tests). parent is 0 for a top-level panel.
// Returns the length written, at most capacity - 1.
YAPI u32 ui_html_css_build(const UI_BOX* box, const UI_BOX* parent, char* out, u32 capacity);
