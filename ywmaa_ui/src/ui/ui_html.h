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

#define UI_HTML_FLAGS_ANCHOR_SHIFT 16   // 2 bits
#define UI_HTML_FLAGS_FLOAT_X_SHIFT 18  // 3 bits
#define UI_HTML_FLAGS_FLOAT_Y_SHIFT 21  // 3 bits
#define UI_HTML_FLAG_TABS 0x01  // UI_BOX_FLAG_TABS, whose own bit is one of the anchor's
#define UI_HTML_FLAG_ZOOM 0x04  // the same for UI_BOX_FLAG_ZOOM
#define UI_HTML_FLAG_TOOL 0x08  // the window of UI_WINDOW_CONFIG.is_tool
#define UI_HTML_FLAG_SOURCE 0x10      // UI_BOX_FLAG_DRAG_SOURCE
#define UI_HTML_FLAG_FILES_OVER 0x20  // it takes the files that are dragged over it: highlighted

typedef enum E_UI_HTML_OP {
    UI_HTML_OP_CREATE = 1,  // handle, role (E_UI_ROLE) and UI_HTML_CREATE_* bits
    UI_HTML_OP_REMOVE,      // handle
    UI_HTML_OP_INSERT,      // handle, parent handle, previous sibling handle (0: first child)
    UI_HTML_OP_SET_TEXT,    // handle, string
    UI_HTML_OP_SET_STYLE,   // handle, string: CSS declarations for the element's style attribute
    UI_HTML_OP_SET_FLAGS,   // handle, flags (E_UI_BOX_FLAGS and UI_HTML_FLAG_*), and a floating box's anchor and sides, see UI_HTML_FLAGS_ANCHOR_SHIFT
    UI_HTML_OP_SET_THEME,   // handle, string: CSS custom properties. 0 is #ui-root; others are for a box with its own theme, empty: no longer
    UI_HTML_OP_SET_CHECKED, // handle, u32 (0 or 1)
    UI_HTML_OP_SET_RANGE,   // handle, f32 value, f32 min, f32 max, f32 step or 0 (bit-cast to u32)
    UI_HTML_OP_SET_SCROLL,  // handle, f32 x, f32 y (bit-cast to u32)
    UI_HTML_OP_SET_TOOLTIP, // handle, string
    UI_HTML_OP_SET_IMAGE,   // handle, string (img src URL)
    UI_HTML_OP_SET_PAINT,   // handle, u32 cmd_count, u32 text_bytes, raw cmds, padded text
    UI_HTML_OP_FOCUS = 15,  // handle: gets keyboard focus
    UI_HTML_OP_SET_ARIA = 16, // handle, E_UI_ARIA, E_UI_ARIA_STATE, index, count, string: the name
    UI_HTML_OP_INSPECT = 17,  // handle: the one to outline, or 0; E_UI_HTML_INSPECT
    UI_HTML_OP_SET_RUNS = 14 // handle, u32 run_count, then for each {u32 start, u32 end, u32 link, string: CSS}
} E_UI_HTML_OP;

typedef enum E_UI_HTML_INSPECT {
    UI_HTML_INSPECT_CLOSED = 0,  // the page does nothing for the inspector
    UI_HTML_INSPECT_OPEN = 1,    // reports the rectangle of the outlined element, and the tool's button under the pointer
    UI_HTML_INSPECT_PICKING = 2  // also reports any other element under the pointer. Presses don't reach them
} E_UI_HTML_INSPECT;

// Events from the DOM, written by web/ui_dom.js into a u32 buffer C owns: [0] words of records
// used, [1] words of record space, then records of {u32 type, u32 handle, u32 byte length, the
// UTF-8 bytes padded to 4}. A record that doesn't fit is dropped.
typedef enum E_UI_HTML_EVENT {
    UI_HTML_EVENT_CLICK = 1,
    UI_HTML_EVENT_TEXT_CHANGED,  // the <input>'s whole value (not sent while an IME is composing)
    UI_HTML_EVENT_FOCUS,
    UI_HTML_EVENT_BLUR,
    UI_HTML_EVENT_SUBMIT,         // Enter in an <input>
    UI_HTML_EVENT_VALUE_CHANGED,  // 8-byte {f32 value, u32 is_touch} payload (checkbox 0/1, slider value)
    UI_HTML_EVENT_SCROLL,         // 8-byte {f32 x, f32 y} payload
    UI_HTML_EVENT_OUTSIDE_CLICK,  // click outside an open popup
    UI_HTML_EVENT_DRAG,           // 8-byte {f32 dx, f32 dy} payload, for number inputs also u32 is_touch
    UI_HTML_EVENT_POINTER,        // 16-byte {f32 x, f32 y, u32 buttons, u32 phase} payload
    UI_HTML_EVENT_RECT,           // 16-byte {f32 x, f32 y, f32 w, f32 h} payload (ResizeObserver)
    UI_HTML_EVENT_WHEEL,          // 4-byte f32 payload (+1 scroll up / -1 scroll down)
    UI_HTML_EVENT_EXTRA_CLICK,    // 4-byte u32 E_UI_EXTRA_CLICK payload
    UI_HTML_EVENT_CONTEXT_MENU,   // 8-byte {f32 x, f32 y} payload, in window coordinates
    UI_HTML_EVENT_STEP,           // 4-byte f32 payload: +1 or -1, the up and down keys in a number input
    UI_HTML_EVENT_HOVER = 17,     // while a popup is open: the button under the pointer. Handle 0: none
    UI_HTML_EVENT_KEY = 18,       // 4-byte u32 E_UI_KEY payload: an arrow key or Enter on the element with focus
    UI_HTML_EVENT_POPUP_CANCEL = 19,  // Escape
    UI_HTML_EVENT_RELEASE = 20,   // 4-byte u32 payload, 1: cancelled. The end of a drag
    UI_HTML_EVENT_ZOOM_OVER = 21, // the wheel or pinch of this frame is over this UI_BOX_FLAG_ZOOM box
    UI_HTML_EVENT_INSPECT = 22,   // 4-byte u32 payload, 1: pressed. For the inspector: the element under the pointer. Handle 0: none
    UI_HTML_EVENT_FILES = 23,     // 4-byte u32 payload, 1: over the UI. Files are dragged over this element, the topmost one. Handle 0: over none
    UI_HTML_EVENT_SOURCE = 24,    // 12-byte {f32 x, f32 y, u32 E_UI_SOURCE_EVENT} payload in window coordinates. The handle is what the drag was dropped on, or 0
    UI_HTML_EVENT_PRESS = 16      // 12-byte {f32 x, f32 y, u32 is_touch} payload in window coordinates: the pointer went down in a window or on a draggable element or drag source, or focus went into a window
} E_UI_HTML_EVENT;

#define UI_HTML_EVENT_HEADER_WORDS 2

#define UI_HTML_CREATE_MULTILINE 0x100  // a text input that is a <textarea>
#define UI_HTML_CREATE_NUMBER 0x200     // a text input for a number

// What the DOM was last told about the box at the same pool index.
typedef struct UI_HTML_NODE {
    UI_ID id;          // the box the element belongs to; reused indices get a new element
    u32 parent;        // handles, as last inserted
    u32 previous;
    u64 style_hash;    // of the inputs the CSS is made from
    u64 text_hash;
    u64 tooltip_hash;
    u64 image_hash;
    u64 paint_hash;
    u64 value_hash;
    u64 runs_hash;
    u64 aria_hash;
    u64 theme_hash;    // 0: like the element it is in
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
    u32 theme_version;
    const struct UI_FONTS* fonts;  // for the CSS names of fonts; may be 0
    // For the inspector, set before ui_html_diff: what the page has to do, and the box to outline.
    E_UI_HTML_INSPECT inspect;
    UI_ID inspect_id;
    E_UI_HTML_INSPECT inspect_sent;
    u32 inspect_sent_handle;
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

// Hands the DOM events in buffer to the current UI context (clicks, focus, typed text) and
// empties the buffer. Call before ui_begin_frame.
YAPI void ui_html_events_apply(const UI_HTML_STATE* state, u32* buffer);

// The CSS declarations for a box (exposed for tests). parent is 0 for a top-level panel.
// Returns the length written, at most capacity - 1.
YAPI u32 ui_html_css_build(const UI_BOX* box, const UI_BOX* parent, char* out, u32 capacity);
