#pragma once
// UI system shared types. See UISystem.md.
// No renderer, platform or Emscripten includes here: ui_core and ui_layout must stay backend-free.

#include "defines.h"
#include "math/math_types.h"

// A box's identity: the hash of its parent's ID (or pushed ID) and its label or key.
typedef u64 UI_ID;
#define UI_ID_NONE 0

// Boxes refer to each other by pool index. Index 0 is never a live box.
#define UI_INDEX_NONE 0

typedef enum E_UI_ROLE {  // meaning: drives the HTML tag and accessibility
    UI_ROLE_NONE,         // <div>
    UI_ROLE_TEXT,         // <span>
    UI_ROLE_BUTTON,       // <button>
    UI_ROLE_CHECKBOX,     // <input type="checkbox">
    UI_ROLE_SLIDER,       // <input type="range">
    UI_ROLE_TEXT_INPUT,   // <input type="text">
    UI_ROLE_IMAGE,        // <img>
    UI_ROLE_CUSTOM,       // <canvas>, painted from a UI_PAINT list
    UI_ROLE_VIEWPORT      // transparent hole showing the engine canvas
} E_UI_ROLE;

// Where a panel is shown. Chosen per top-level panel (UISystem.md, section 1).
typedef enum E_UI_BACKEND {
    UI_BACKEND_AUTO = 0,  // the context's default: HTML for screen panels on web, RENDERED elsewhere
    UI_BACKEND_RENDERED,  // engine layout and batched quads; works everywhere, including XR
    UI_BACKEND_HTML       // real DOM elements laid out by the browser; web builds only
} E_UI_BACKEND;

typedef enum E_UI_BOX_FLAGS {  // behaviour and drawing
    UI_BOX_FLAG_CLICKABLE = 0x01,
    UI_BOX_FLAG_FOCUSABLE = 0x02,
    UI_BOX_FLAG_SCROLL_X = 0x04,
    UI_BOX_FLAG_SCROLL_Y = 0x08,
    UI_BOX_FLAG_CLIP = 0x10,
    UI_BOX_FLAG_FLOATING = 0x20,
    UI_BOX_FLAG_DISABLED = 0x40,
    UI_BOX_FLAG_DRAGGABLE = 0x80,
    UI_BOX_FLAG_MODAL = 0x100,
    UI_BOX_FLAG_POPUP = 0x200,    // a floating box above all others that its ancestors don't clip
    UI_BOX_FLAG_OVERLAY = 0x400,  // drawn above everything and ignored by the pointer; see ui_overlay_begin
    UI_BOX_FLAG_CONTEXT_MENU = 0x800  // has a context menu; set by ui_context_menu_begin
} E_UI_BOX_FLAGS;

typedef enum E_UI_AXIS {
    UI_AXIS_X = 0,  // row
    UI_AXIS_Y = 1   // column
} E_UI_AXIS;

// FIT is 0 so a zeroed UI_SIZE fits its content, like a CSS flex item with `flex: 0 0 auto`.
typedef enum E_UI_SIZE_KIND {
    UI_SIZE_FIT = 0,  // natural size of the content
    UI_SIZE_FIXED,    // value is the size in UI units
    UI_SIZE_GROW      // value is the weight (<= 0 means 1); shares the space left on the main axis
} E_UI_SIZE_KIND;

typedef struct UI_SIZE {
    E_UI_SIZE_KIND kind;
    f32 value;
    f32 min;  // 0: no minimum
    f32 max;  // <= 0: no maximum
} UI_SIZE;

#define UI_FIT() ((UI_SIZE){UI_SIZE_FIT, 0.0f, 0.0f, 0.0f})
#define UI_FIXED(n) ((UI_SIZE){UI_SIZE_FIXED, (f32)(n), 0.0f, 0.0f})
#define UI_GROW(weight) ((UI_SIZE){UI_SIZE_GROW, (f32)(weight), 0.0f, 0.0f})

typedef enum E_UI_ALIGN {
    UI_ALIGN_START = 0,  // logical start: left in LTR rows, right in RTL rows
    UI_ALIGN_CENTER,
    UI_ALIGN_END
} E_UI_ALIGN;

typedef enum E_UI_DIRECTION {
    UI_DIRECTION_INHERIT = 0,
    UI_DIRECTION_LTR,
    UI_DIRECTION_RTL  // CSS direction: rtl; also reverses rows
} E_UI_DIRECTION;

// Where a floating box goes. BELOW and WINDOW keep it inside the window.
typedef enum E_UI_FLOAT_ANCHOR {
    UI_FLOAT_PARENT = 0,  // float_offset from the parent's top-left corner (CSS position:absolute)
    UI_FLOAT_BELOW,       // under the parent, float_offset.y away; above it when there is no room below
    UI_FLOAT_WINDOW       // float_offset from the window's top-left corner
} E_UI_FLOAT_ANCHOR;

// The mouse cursor over a box. DEFAULT follows the box's role and flags, then its parent.
typedef enum E_UI_CURSOR {
    UI_CURSOR_DEFAULT = 0,
    UI_CURSOR_ARROW,
    UI_CURSOR_TEXT,
    UI_CURSOR_HAND,
    UI_CURSOR_RESIZE_HORIZONTAL,
    UI_CURSOR_RESIZE_VERTICAL,
    UI_CURSOR_MOVE,
    UI_CURSOR_CROSSHAIR,
    UI_CURSOR_NOT_ALLOWED
} E_UI_CURSOR;

// Physical edges, like CSS padding-left/top/right/bottom.
typedef struct UI_EDGES {
    f32 left, top, right, bottom;
} UI_EDGES;

#define UI_EDGES_ALL(n) ((UI_EDGES){(f32)(n), (f32)(n), (f32)(n), (f32)(n)})

typedef struct UI_LAYOUT {
    E_UI_AXIS axis;  // direction children flow in
    f32 gap;
    UI_EDGES padding;
    E_UI_ALIGN main_align;   // justify-content
    E_UI_ALIGN cross_align;  // align-items, for children that are not GROW on the cross axis
    E_UI_DIRECTION direction;
    // UI_BOX_FLAG_FLOATING
    E_UI_FLOAT_ANCHOR float_anchor;
    Vector2 float_offset;
} UI_LAYOUT;

typedef struct UI_RECT {
    f32 x, y, w, h;
} UI_RECT;

typedef struct UI_STYLE {
    Color background;
    Color border_color;
    Color text_color;
    f32 border_width;  // all sides; takes layout space (box-sizing: border-box)
    f32 corner_radius;
    f32 font_size;
    // Image / nine-slice (texture is an opaque TEXTURE_MAP* on RENDERED; image_source is used on HTML).
    void* texture;
    const char* image_source;  // frame memory or string literal
    UI_RECT image_uv;          // zero w/h means (0, 0, 1, 1)
    UI_EDGES nine_slice;       // border insets in UI units
    Vector2 nine_slice_size;   // source texture size in pixels (for nine-slice UVs)

    E_UI_CURSOR cursor;
} UI_STYLE;

typedef enum E_UI_VALUE_KIND {
    UI_VALUE_NONE = 0,
    UI_VALUE_CHECKED,
    UI_VALUE_RANGE
} E_UI_VALUE_KIND;

typedef struct UI_VALUE {
    E_UI_VALUE_KIND kind;
    f32 value;
    f32 min;
    f32 max;
    b8 checked;
} UI_VALUE;

typedef struct UI_BOX {
    UI_ID id;
    u32 parent, first_child, last_child, next_sibling;  // pool indices
    u32 child_count;
    u64 last_frame_touched;

    //START Set every frame by the code building the UI
    E_UI_ROLE role;
    u32 flags;  // E_UI_BOX_FLAGS
    UI_SIZE size[2];  // x, y
    UI_LAYOUT layout;
    UI_STYLE style;
    const char* text;  // frame memory; valid this frame only
    u32 text_length;   // bytes
    const char* label;  // the full label the ID came from, frame memory (debug/logging)
    const char* tooltip;  // optional tooltip text, frame memory
    const char* aria_label;  // accessible label for custom/icon boxes
    const struct UI_PAINT_LIST* paint;  // frame memory paint commands for UI_ROLE_CUSTOM
    UI_VALUE value;       // widget value state (checkbox/slider) for HTML diffing
    //END Set every frame by the code building the UI

    //START Layout scratch, valid after the frame's layout
    f32 natural[2];      // content-based size, padding and border included
    f32 size_final[2];   // resolved size
    f32 text_height;     // text wrapped at its final width
    f32 content_size[2]; // extent of the children (main axis sum, cross axis max), for scrolling
    b8 grow_frozen;      // GROW distribution: size settled at a min/max
    //END Layout scratch

    //START Retained between frames
    UI_RECT rect;   // from the last completed layout
    f32 scroll[2];  // clamped by layout to the scrollable range
    b8 scroll_set_by_app;  // tells HTML to write scroll[0..1] back to the DOM element
    f32 hot_t, active_t, focus_t;  // animation 0..1
    u64 property_hash;    // used by the HTML diff
    //END Retained between frames
} UI_BOX;

// Pointer state for one frame, in UI units. Filled by the platform side (ui_system).
typedef struct UI_INPUT {
    Vector2 pointer;
    b8 pointer_present;  // a mouse, or a touch that is down (or lifting this frame)
    b8 pointer_down;
    b8 right_down;
    b8 middle_down;
    b8 pointer_is_touch;  // a finger: dragging inside a scroll box scrolls it
    Vector2 scroll;      // wheel steps this frame; positive y scrolls content up
    f32 delta_time;      // seconds, for hover/press animations
} UI_INPUT;

// What happened to a box this frame, from hit-testing last frame's layout.
typedef struct UI_SIGNAL {
    b8 hovered;  // topmost interactive box under the pointer
    b8 pressed;  // pointer went down on it and is still held
    b8 press_started;  // pressed, and the press began this frame
    b8 clicked;  // released over it after being pressed on it, or activated via keyboard/nav
    b8 double_clicked;  // clicked for the second time shortly after the first; clicked is true too
    b8 right_clicked;   // like clicked, with the other buttons
    b8 middle_clicked;
    b8 long_pressed;    // a finger has just been held still on it. Lifting it still clicks: call ui_pointer_cancel to prevent that
    b8 focused;  // has keyboard/nav focus
    b8 activated;  // Space/Enter/UI_NAV_ACTIVATE pressed while focused (non-text-input)
    b8 edit_started;   // undo hook: an edit session (slider drag / text edit) began this frame
    b8 edit_committed; // undo hook: the active edit session finished this frame
} UI_SIGNAL;

// A box in draw order (tree order, floating boxes after the rest), with its clip rectangle.
typedef struct UI_DRAW_ITEM {
    u32 box;
    UI_RECT clip;
} UI_DRAW_ITEM;

//START Keyboard
// Keys a focused UI box handles. The platform side (ui_system) maps engine keys to these, so
// ui_core needs no input include.
typedef enum E_UI_KEY {
    UI_KEY_NONE = 0,
    UI_KEY_LEFT,
    UI_KEY_RIGHT,
    UI_KEY_UP,
    UI_KEY_DOWN,
    UI_KEY_HOME,
    UI_KEY_END,
    UI_KEY_BACKSPACE,
    UI_KEY_DELETE,
    UI_KEY_ENTER,
    UI_KEY_ESCAPE,
    UI_KEY_TAB,
    UI_KEY_SPACE,
    UI_KEY_PAGE_UP,
    UI_KEY_PAGE_DOWN,
    UI_KEY_A,  // with UI_MODIFIER_SHORTCUT: select all
    UI_KEY_C,  // copy
    UI_KEY_V,  // paste
    UI_KEY_X,  // cut
    UI_KEY_MENU  // the Menu key or Shift+F10: opens the focused box's context menu
} E_UI_KEY;

// High-level focus navigation actions (keyboard, gamepad, or remote control).
typedef enum E_UI_NAV_ACTION {
    UI_NAV_NONE = 0,
    UI_NAV_NEXT,
    UI_NAV_PREV,
    UI_NAV_UP,
    UI_NAV_DOWN,
    UI_NAV_LEFT,
    UI_NAV_RIGHT,
    UI_NAV_ACTIVATE,
    UI_NAV_CANCEL
} E_UI_NAV_ACTION;

typedef enum E_UI_MODIFIERS {
    UI_MODIFIER_SHIFT = 0x01,
    UI_MODIFIER_SHORTCUT = 0x02,  // Ctrl, or Cmd on macOS: Ctrl+C, Ctrl+V
    UI_MODIFIER_WORD = 0x04       // moves and deletes by word: Ctrl, or Alt on macOS
} E_UI_MODIFIERS;

typedef enum E_UI_KEY_EVENT_TYPE {
    UI_KEY_EVENT_KEY = 1,    // key pressed or repeated
    UI_KEY_EVENT_CHAR,       // a typed character
    UI_KEY_EVENT_PASTE,      // clipboard text arrived: insert it
    UI_KEY_EVENT_REPLACE     // the whole text was changed outside (an HTML <input>): take it
} E_UI_KEY_EVENT_TYPE;

typedef struct UI_KEY_EVENT {
    u8 type;        // E_UI_KEY_EVENT_TYPE
    u8 modifiers;   // E_UI_MODIFIERS, for KEY
    u16 key;        // E_UI_KEY, for KEY
    u32 codepoint;  // CHAR
    u32 text_offset, text_length;  // PASTE, REPLACE: bytes in the frame's text (ui_key_event_text)
} UI_KEY_EVENT;
//END Keyboard

// Measures UTF-8 text. max_width <= 0 means no wrapping. Returns the width of the widest line
// and the total height. Layout calls it, so tests can run without a GPU or fonts.
typedef Vector2 (*PFN_ui_measure_text)(void* user_data, const char* text, u32 length, f32 font_size, f32 max_width);

// The byte offset of the caret position nearest to x in a single line of text (a text input),
// given in UI units from the left of a box content_width wide, scrolled by scroll from the
// text's start edge. See ui_text_layout_scroll_window.
typedef u32 (*PFN_ui_text_hit)(void* user_data, const char* text, u32 length, f32 font_size, f32 content_width, f32 scroll, f32 x);
typedef struct UI_DRAG_PAYLOAD {
    u32 type;
    u64 id;
    void* data;
    u32 size;
    char preview[64];
} UI_DRAG_PAYLOAD;

#define UI_VLIST_MAX_DEPTH 16

typedef struct UI_VLIST_STATE {
    u32 item_count;
    u32 last;
    f32 item_height;
} UI_VLIST_STATE;

// The system clipboard. A paste comes back later through ui_event_paste.
typedef void (*PFN_ui_clipboard_set)(void* user_data, const char* text, u32 length);
typedef void (*PFN_ui_clipboard_request)(void* user_data);
