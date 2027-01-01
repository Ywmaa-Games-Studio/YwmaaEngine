#pragma once
// UI system shared types. See UISystem.md.
// No renderer, platform or Emscripten includes here: ui_core and ui_layout must stay backend-free.

#include "defines.h"
#include "math/math_types.h"
#include "ui/ui_plugin.h"
#include "ui_capacities.h"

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

// What a box is for a screen reader, where E_UI_ROLE doesn't say it. The widgets set it.
typedef enum E_UI_ARIA {
    UI_ARIA_NONE,
    UI_ARIA_HIDDEN,         // only decoration, such as an icon next to text
    UI_ARIA_TAB_LIST,
    UI_ARIA_TAB,
    UI_ARIA_COMBO_BOX,      // the closed part of a dropdown
    UI_ARIA_LIST_BOX,
    UI_ARIA_OPTION,
    UI_ARIA_MENU_BAR,
    UI_ARIA_MENU,
    UI_ARIA_MENU_ITEM,
    UI_ARIA_TREE,
    UI_ARIA_TREE_GROUP,     // what is inside an open item
    UI_ARIA_TREE_ITEM,
    UI_ARIA_GRID,           // a table
    UI_ARIA_ROW_GROUP,
    UI_ARIA_ROW,
    UI_ARIA_COLUMN_HEADER,
    UI_ARIA_CELL,
    UI_ARIA_RADIO,
    UI_ARIA_SWITCH,
    UI_ARIA_PROGRESS,       // aria_index of aria_count; aria_count 0: not known how far
    UI_ARIA_DIALOG,         // windows and modals
    UI_ARIA_SEPARATOR,
    UI_ARIA_STATUS,         // read out when it appears
    UI_ARIA_ALERT           // the same, interrupting
} E_UI_ARIA;

typedef enum E_UI_ARIA_STATE {  // web/ui_dom.js has the same values
    UI_ARIA_CAN_EXPAND = UI_ACCESS_CAN_EXPAND,
    UI_ARIA_EXPANDED = UI_ACCESS_EXPANDED,
    UI_ARIA_CAN_SELECT = UI_ACCESS_CAN_SELECT,
    UI_ARIA_SELECTED = UI_ACCESS_SELECTED,
    UI_ARIA_CAN_CHECK = UI_ACCESS_CAN_CHECK,
    UI_ARIA_CHECKED = UI_ACCESS_CHECKED,
    UI_ARIA_MODAL = UI_ACCESS_MODAL,
    UI_ARIA_SORTED_UP = UI_ACCESS_SORTED_UP,
    UI_ARIA_SORTED_DOWN = UI_ACCESS_SORTED_DOWN,
    UI_ARIA_HAS_MENU = UI_ACCESS_HAS_MENU,
    UI_ARIA_HIGHLIGHTED = 0x400  // only here: the option that Enter in the text field above would choose
} E_UI_ARIA_STATE;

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
    UI_BOX_FLAG_CONTEXT_MENU = 0x800,  // has a context menu; set by ui_context_menu_begin
    UI_BOX_FLAG_MULTILINE = 0x1000,    // UI_ROLE_TEXT_INPUT: several lines, scrolled up and down
    UI_BOX_FLAG_READ_ONLY = 0x2000,    // UI_ROLE_TEXT_INPUT: can be selected and copied, not changed
    UI_BOX_FLAG_SELECTABLE = 0x4000,   // UI_ROLE_TEXT: can be selected and copied
    UI_BOX_FLAG_WINDOW = 0x8000,       // a floating box that comes in front when it is pressed; set by ui_window_register
    UI_BOX_FLAG_TOPMOST = 0x10000,     // a floating child of the root above windows and popups. Unlike OVERLAY, it gets the pointer; with it, only its place
    UI_BOX_FLAG_PASS_THROUGH = 0x20000, // the pointer goes through it, but not through its children
    UI_BOX_FLAG_TABS = 0x40000,        // a row of tabs: gets UI_KEY_PAGE_UP and PAGE_DOWN when a gamepad changes the tab
    UI_BOX_FLAG_ZOOM = 0x80000,        // zooms what it shows, see ui_box_zoom. In HTML panels only these get touchpad pinches and Ctrl+wheel
    UI_BOX_FLAG_FILE_TARGET = 0x100000, // takes files; set by ui_file_target
    UI_BOX_FLAG_DRAG_SOURCE = 0x200000, // in HTML panels: the page reports drags that start on it; set by ui_drag_source
    UI_BOX_FLAG_ACCEPT_TAB = 0x400000   // UI_ROLE_TEXT_INPUT: Tab inserts indentation instead of moving focus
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

// Where a floating box goes. All but PARENT keep it inside the window.
typedef enum E_UI_FLOAT_ANCHOR {
    UI_FLOAT_PARENT = 0,  // in the parent, at float_x and float_y, inside its border (CSS position:absolute)
    UI_FLOAT_BELOW,       // under the parent, float_offset.y away; above it when there is no room below
    UI_FLOAT_WINDOW,      // in the window, at float_x and float_y; no ancestor clips it
    UI_FLOAT_BESIDE       // at the end side of the parent, float_offset away; at the other side when there is no room
} E_UI_FLOAT_ANCHOR;

// Which side of its parent (PARENT) or of the window (WINDOW) a floating box is at. float_offset is the distance
// inwards from that side, so a negative one sticks out. From the center it goes right and down.
// LEFT and RIGHT stay left and right in RTL layouts, as in CSS. START and END follow the direction of the floating box,
// which is its parent's unless it sets one.
typedef enum E_UI_FLOAT_SIDE {
    UI_FLOAT_LEFT = 0,
    UI_FLOAT_TOP = 0,
    UI_FLOAT_CENTER = 1,
    UI_FLOAT_RIGHT = 2,
    UI_FLOAT_BOTTOM = 2,
    UI_FLOAT_START = 3,  // float_x only
    UI_FLOAT_END = 4     // float_x only
} E_UI_FLOAT_SIDE;

typedef enum E_UI_TEXT_ALIGN {
    UI_TEXT_ALIGN_START = 0,  // where the paragraph's direction starts: left, or right in Arabic
    UI_TEXT_ALIGN_CENTER,
    UI_TEXT_ALIGN_END
} E_UI_TEXT_ALIGN;

typedef enum E_UI_TEXT_RUN_FLAGS {
    UI_TEXT_RUN_FLAG_UNDERLINE = 0x01,
    UI_TEXT_RUN_FLAG_STRIKETHROUGH = 0x02
} E_UI_TEXT_RUN_FLAGS;

// Part of a box's text that looks different. Sorted by start, not overlapping.
typedef struct UI_TEXT_RUN {
    u32 start, end;  // bytes
    Color color;     // alpha 0: the box's
    f32 font_size;   // 0: the box's
    u32 font;        // 0: the box's; see ui_system_font_add
    u32 flags;       // E_UI_TEXT_RUN_FLAGS
    u32 link;        // not 0: can be clicked, see ui_rich_text
} UI_TEXT_RUN;

// Physical edges, like CSS padding-left/top/right/bottom.
typedef struct UI_EDGES {
    f32 left, top, right, bottom;
} UI_EDGES;

#define UI_EDGES_ALL(n) ((UI_EDGES){(f32)(n), (f32)(n), (f32)(n), (f32)(n)})

//START Grid
#define UI_COLUMN_SPAN_ALL 0xFFFFFFFFu   // a row of its own
//END Grid

typedef struct UI_LAYOUT {
    E_UI_AXIS axis;  // direction children flow in
    f32 gap;
    u32 wrap;      // UI_AXIS_X, not 0: children that don't fit continue on the next line (flex-wrap)
    f32 line_gap;  // between those lines, and between the rows of a grid. 0: like gap
    // A grid (UI_BOX.columns), not 0: its columns are repeated as often as they fit. For that each has to be FIXED,
    // or GROW with a min, and the grid must not be FIT wide.
    u32 columns_repeat;
    u32 column_span;  // a child of a grid: how many columns it takes, at most those listed, or UI_COLUMN_SPAN_ALL. 0: one
    UI_EDGES padding;
    E_UI_ALIGN main_align;   // justify-content; in a grid justify-items, for children narrower than their columns
    E_UI_ALIGN cross_align;  // align-items, for children that are not GROW on the cross axis
    E_UI_DIRECTION direction;
    // UI_BOX_FLAG_FLOATING
    E_UI_FLOAT_ANCHOR float_anchor;
    E_UI_FLOAT_SIDE float_x, float_y;
    Vector2 float_offset;
    u32 float_rank;  // UI_BOX_FLAG_WINDOW: 1 is the one at the back. Set by ui_end_frame
} UI_LAYOUT;

// Like CSS box-shadow, UI units. Drawn around the box and not under it, so a translucent box stays clean. It takes no
// space and no input, and is clipped like the box itself. Not for checkboxes and sliders.
typedef struct UI_SHADOW {
    Color color;  // alpha 0: no shadow
    Vector2 offset;
    f32 blur;    // how wide the soft edge is, half of it outside. 0: sharp
    f32 spread;  // how much bigger than the box on each side; may be negative
} UI_SHADOW;

// From background to background_end, over the whole box with its border. RIGHT stays right in RTL layouts, as in CSS.
typedef enum E_UI_GRADIENT {
    UI_GRADIENT_NONE = 0,
    UI_GRADIENT_DOWN,
    UI_GRADIENT_RIGHT,
    UI_GRADIENT_DOWN_RIGHT  // from corner to corner; the other two corners are halfway
} E_UI_GRADIENT;

//START Theme
// How large everything is, apart from how it looks: ui_theme_density_set writes the sizes for one into a theme.
typedef enum E_UI_DENSITY {
    UI_DENSITY_NONE = 0,  // the sizes of the default themes, where each widget has its own
    UI_DENSITY_COMPACT,   // for a mouse: much fits on the screen
    UI_DENSITY_TOUCH,     // for fingers: what can be pressed is at least 44 units high
    UI_DENSITY_COUNT
} E_UI_DENSITY;

// Visual style of node graph editors (ui_graph.h).
typedef enum E_UI_GRAPH_STYLE {
    UI_GRAPH_STYLE_BLENDER = 0,  // flat header with an arrow, sockets on the edge, fields with their name inside, dots as a grid
    UI_GRAPH_STYLE_UNREAL,       // glossy header with an icon, pins inside: rings, and arrows for what runs; lines as a grid
    UI_GRAPH_STYLE_GODOT         // tall title bar over a darker body, round ports on the edge, thick wires, dots as a grid
} E_UI_GRAPH_STYLE;

// See ui_theme_set and ui_theme_push. Only 4-byte fields, so it can be compared and hashed.
typedef struct UI_THEME {
    Color panel_background;
    Color panel_border;
    Color text;
    Color text_muted;
    Color accent;
    Color accent_hot;
    Color accent_active;
    Color button;
    Color button_hot;
    Color button_active;
    Color button_text;
    Color button_border;
    Color input;               // text input background
    Color input_border;
    Color input_border_focus;  // while it has keyboard focus
    Color checkbox_bg;
    Color checkbox_check;
    Color slider_track;
    Color slider_fill;
    Color slider_thumb;
    Color scrollbar_track;
    Color scrollbar_thumb;
    Color tab_active;
    Color tooltip_bg;
    Color window_title_bg;
    Color focus_ring;
    Color selected;            // background of what is chosen in a list, see ui_selected_background. Alpha 0: between panel_background and accent
    //START Alpha 0: as most programs have it, without a color of its own
    Color number;              // background of number fields, otherwise input. With it, the number is in the middle, and one between 0 and 1 fills its field with slider_fill
    Color choice;              // background of dropdowns, otherwise button
    Color section;             // background of the headers of ui_collapsible_begin, otherwise button
    Color checkbox_on;         // background of a checked checkbox, with a check mark in checkbox_check. Otherwise checkbox_bg, with a square
    Color item_hot;            // background of an item in a menu, otherwise button_hot
    //END Alpha 0
    //START Sizes, which a density sets. 0 for one of the later ones: each widget has a size of its own
    f32 font_size;
    f32 padding;               // of panels and windows
    f32 gap;                   // between widgets
    f32 control_height;        // the least height of what can be pressed, such as buttons and sliders. 0: as high as its text
    f32 font_size_small;       // shortcuts, tooltips, titles of tables
    f32 font_size_heading;     // ui_heading and titles of dialogs
    f32 icon_size;             // also of checkboxes, radio buttons, switches and the thumbs of sliders
    f32 icon_button_size;      // both sides of buttons with only an icon, such as Close; also the height of docking tabs
    f32 indent;                // of what is inside a tree item or a section
    f32 gap_small;             // between an icon and its text, and around the items of a menu
    f32 handle_size;           // how thick the area is that takes hold of a splitter or an edge. Never less than without it
    Vector2 control_padding;   // left and right, above and below the text of buttons, text fields, tabs and rows
    //END Sizes
    f32 corner_radius;
    f32 border_width;
    UI_SHADOW popup_shadow;    // menus, dropdowns, tooltips and toasts
    UI_SHADOW window_shadow;   // windows and modals
    f32 transition_rate;       // hover/press/focus animation speed per second
    //START Graph (only 4-byte fields; alpha 0 / 0.0f falls back to defaults)
    Color graph_background;
    Color graph_grid_minor;
    Color graph_grid_major;
    Color graph_node_bg;
    Color graph_node_border;
    Color graph_node_selected;
    Color graph_selection_fill;
    Color graph_selection_line;      // around the marquee. Alpha 0: graph_node_selected
    Color graph_node_header;         // of nodes without a color of their own
    Color graph_node_bg_selected;    // alpha 0: as the others
    Color graph_node_selected_more;  // around selected nodes that aren't the active one. Alpha 0: graph_node_selected
    u32 graph_style;           // E_UI_GRAPH_STYLE
    f32 graph_wire_curvature;  // Bezier handle ratio (0: as in the program the style is from)
    //END Graph
} UI_THEME;
//END Theme

typedef struct UI_STYLE {
    Color background;
    Color background_end;  // with a gradient; see ui_box_gradient_set
    Color border_color;
    Color text_color;
    UI_SHADOW shadow;
    u32 gradient;      // E_UI_GRADIENT. Not for images, checkboxes and sliders
    f32 border_width;  // all sides; takes layout space (box-sizing: border-box)
    f32 corner_radius;
    f32 font_size;
    f32 transparency;    // of the box with everything in it, 0: none, 1: can't be seen. See ui_box_opacity_set
    u32 font;            // 0: the default font; see ui_system_font_add
    u32 text_align;      // E_UI_TEXT_ALIGN
    u32 text_max_lines;  // 0: all. What doesn't fit is replaced by an ellipsis
    // Image / nine-slice (texture is used on RENDERED; image_source is used on HTML).
    UI_TEXTURE texture;
    const char* image_source;  // frame memory or string literal
    UI_RECT image_uv;          // zero w/h means (0, 0, 1, 1); negative mirrors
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
    f32 step;  // of a slider; 0: smooth
    b8 checked;
    b8 is_filled;  // a number field shows how far it is, with the theme's slider_fill
    u8 mark_size;  // of the square of a checkbox and the thumb of a slider, in whole units. 0: by the text, and 16
} UI_VALUE;

// Retained from the previous completed layout so hit-testing matches the pixels
// on screen even when callers restyle font, size, padding, or alignment after creation.
typedef struct UI_PREV_TEXT {
    UI_RECT content_rect;  // box->rect inset by border_width + padding as last laid out
    f32 font_size;
    u32 font;
    u16 max_lines;
    u8 text_align;
    b8 valid;
} UI_PREV_TEXT;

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
    const UI_TEXT_RUN* runs;  // frame memory
    u32 run_count;
    // Not 0: a grid. Children fill its rows from the start, and axis doesn't matter. FIXED columns are value wide,
    // FIT ones as wide as their widest child, and GROW ones share the rest by weight, with a min but no max.
    const UI_SIZE* columns;  // frame memory; see ui_box_columns_set
    u32 column_count;
    const char* label;  // the full label the ID came from, frame memory (debug/logging)
    const char* tooltip;  // optional tooltip text, frame memory
    const char* aria_label;  // what a screen reader calls it, if that isn't its text; valid this frame only
    E_UI_ARIA aria;
    u32 aria_state;   // E_UI_ARIA_STATE
    u32 aria_index;   // row of a table from 1, level in a tree from 1, or how far progress is
    u32 aria_count;   // rows of a table, or what progress ends at
    const struct UI_PAINT_LIST* paint;  // frame memory paint commands for UI_ROLE_CUSTOM
    UI_VALUE value;       // widget value state (checkbox/slider) for HTML diffing
    const UI_THEME* theme;  // frame memory: the one pushed when the box was made. 0: the program's
    f32 transition_rate;    // of that theme; 0: the context's
    b8 keeps_scroll;        // see ui_scroll_keep_begin
    //END Set every frame by the code building the UI

    //START Layout scratch, valid after the frame's layout
    f32 natural[2];      // content-based size, padding and border included
    f32 size_final[2];   // resolved size
    f32 text_height;     // text wrapped at its final width
    f32 content_size[2]; // extent of the children (main axis sum, cross axis max; for a grid all columns and rows), for scrolling
    f32 opacity;         // its own and that of all boxes it is in; only for what the engine draws
    b8 grow_frozen;      // GROW distribution: size settled at a min/max
    //END Layout scratch

    //START Retained between frames
    UI_RECT rect;   // from the last completed layout
    UI_PREV_TEXT prev_text;  // text geometry and style matching rect
    f32 scroll[2];  // clamped by layout to the scrollable range
    b8 scroll_set_by_app;  // tells HTML to write scroll[0..1] back to the DOM element
    f32 hot_t, active_t, focus_t;  // animation 0..1
    f32 value_t;          // of ui_box_animate
    b8 has_value_t;
    u64 property_hash;    // used by the HTML diff
    //END Retained between frames
} UI_BOX;

// The pointers of one frame, positions in UI units. One pointer at a time works the UI: the one that
// pressed first, until it is released; otherwise the one that worked it last.
typedef struct UI_INPUT {
    UI_POINTER pointers[UI_MAX_POINTERS];
    u32 pointer_count;
    u32 modifiers;   // E_UI_MODIFIERS, held now
    f32 delta_time;  // seconds, for hover/press animations
    UI_FILES files;  // dragged from another program over this UI, or dropped on it, position in UI units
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
    UI_KEY_Z,  // undo; with Shift: redo
    UI_KEY_Y,  // redo
    UI_KEY_MENU,  // the Menu key or Shift+F10: opens the focused box's context menu
    // Only for programs: widgets do nothing with them.
    UI_KEY_B, UI_KEY_D, UI_KEY_E, UI_KEY_F, UI_KEY_G, UI_KEY_H, UI_KEY_I, UI_KEY_J, UI_KEY_K, UI_KEY_L,
    UI_KEY_M, UI_KEY_N, UI_KEY_O, UI_KEY_P, UI_KEY_Q, UI_KEY_R, UI_KEY_S, UI_KEY_T, UI_KEY_U, UI_KEY_W,
    UI_KEY_F1, UI_KEY_F2, UI_KEY_F3, UI_KEY_F4, UI_KEY_F5, UI_KEY_F6, UI_KEY_F7, UI_KEY_F8, UI_KEY_F9, UI_KEY_F10, UI_KEY_F11, UI_KEY_F12,
    UI_KEY_0, UI_KEY_COMMA, UI_KEY_PERIOD, UI_KEY_SLASH, UI_KEY_EQUAL, UI_KEY_MINUS
} E_UI_KEY;

typedef enum E_UI_MODIFIERS {
    UI_MODIFIER_SHIFT = 0x01,
    UI_MODIFIER_SHORTCUT = 0x02,  // Ctrl, or Cmd on macOS: Ctrl+C, Ctrl+V
    UI_MODIFIER_WORD = 0x04,      // moves and deletes by word: Ctrl, or Alt on macOS
    UI_MODIFIER_ALT = 0x08        // Alt, or Option on macOS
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

struct UI_TEXT_EDIT_BUFFER;
struct UI_TEXT_EDIT_STATE;
typedef b8 (*PFN_ui_text_key)(void* user, const UI_KEY_EVENT* event, struct UI_TEXT_EDIT_BUFFER* text, struct UI_TEXT_EDIT_STATE* state, b8* out_changed);
//END Keyboard

// A text and what decides its size.
typedef struct UI_TEXT_DESC {
    const char* text;  // UTF-8
    u32 length;        // bytes
    f32 font_size;
    u32 font;
    u32 max_lines;
    b8 is_editable;    // a text input: also has a line when it is empty, and after a newline at its end
    const UI_TEXT_RUN* runs;
    u32 run_count;
} UI_TEXT_DESC;

// max_width <= 0 means no wrapping. Returns the width of the widest line and the total height.
// Layout calls it, so tests can run without a GPU or fonts.
typedef Vector2 (*PFN_ui_measure_text)(void* user_data, const UI_TEXT_DESC* text, f32 max_width);

typedef enum E_UI_TEXT_QUERY_KIND {
    UI_TEXT_QUERY_HIT,         // x, y -> offset of the nearest caret position
    UI_TEXT_QUERY_CARET,       // offset -> the caret: x, y (top), height
    UI_TEXT_QUERY_LINE,        // offset, line_delta -> offset at x, that many lines further; or the text's start or end
    UI_TEXT_QUERY_LINE_START,  // offset -> offset of the start of its line
    UI_TEXT_QUERY_LINE_END,
    UI_TEXT_QUERY_RUN          // x, y -> offset: number of the run there + 1, or 0
} E_UI_TEXT_QUERY_KIND;

// A question about where the characters of a text are, as it is drawn in a box content_width wide.
typedef struct UI_TEXT_QUERY {
    E_UI_TEXT_QUERY_KIND kind;
    UI_TEXT_DESC text;
    u32 align;          // E_UI_TEXT_ALIGN
    f32 content_width;  // UI units
    b8 is_single_line;  // a one-line text input: not wrapped, scrolled sideways by scroll from the text's start edge
    f32 scroll;
    f32 x, y;           // UI units from the content's top-left corner
    u32 offset;         // bytes
    i32 line_delta;
    f32 height;
} UI_TEXT_QUERY;

typedef void (*PFN_ui_text_query)(void* user_data, UI_TEXT_QUERY* query);

typedef struct UI_DRAG_PAYLOAD {
    u32 type;
    u64 id;
    void* data;
    u32 size;
    char preview[64];
} UI_DRAG_PAYLOAD;


typedef struct UI_VLIST_STATE {
    u32 item_count;
    u32 last;
    f32 item_height;
    f32* heights;  // of every row, for ui_list_begin; otherwise 0
} UI_VLIST_STATE;

// The system clipboard. A paste comes back later through ui_event_paste.
typedef void (*PFN_ui_clipboard_set)(void* user_data, const char* text, u32 length);
typedef void (*PFN_ui_clipboard_request)(void* user_data);
typedef void (*PFN_ui_haptic)(void* user_data, E_UI_HAPTIC haptic);
