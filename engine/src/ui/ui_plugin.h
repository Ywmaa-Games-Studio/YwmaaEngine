#pragma once
// What the engine's UI host and a UI plugin agree on (UISystem.md, section 9): the plugin interface, the
// services the host offers, one frame of input, and what to draw. Everything is in framebuffer pixels
// from the top-left corner. No engine systems are needed here, so a UI can also run in another program.
//
// Each frame the host calls frame_begin on every plugin, the game builds its UI by calling the UIs'
// own functions, then the host calls frame_end and collects draw_data_get.
//
// A plugin can run several times: once on the screen, and in any number of panels in the world and other windows of the
// system. Its functions build into the current instance: the last one whose frame_begin was called.

#include "defines.h"
#include "math/math_types.h"

// Raised whenever a struct in this file changes, or what its values mean. The host refuses plugins built for another version.
#define UI_PLUGIN_API_VERSION 17

//START Input
#define UI_MAX_POINTERS 16

typedef enum E_UI_POINTER_TYPE {
    UI_POINTER_TYPE_MOUSE = 0,
    UI_POINTER_TYPE_TOUCH,  // only there while the finger is down, and in the frame it lifts
    UI_POINTER_TYPE_RAY,    // an XR controller
    UI_POINTER_TYPE_HAND    // a hand in XR that points and pinches: drags like a finger, but it is there without pinching, too
} E_UI_POINTER_TYPE;

typedef enum E_UI_POINTER_BUTTON {
    UI_POINTER_BUTTON_LEFT = 0x01,  // also a finger touching the screen
    UI_POINTER_BUTTON_RIGHT = 0x02,
    UI_POINTER_BUTTON_MIDDLE = 0x04
} E_UI_POINTER_BUTTON;

typedef struct UI_POINTER {
    u32 id;  // stays the same while the pointer exists; no two pointers of a frame share one
    E_UI_POINTER_TYPE type;
    Vector2 position;
    u32 buttons;     // held down: E_UI_POINTER_BUTTON
    Vector2 scroll;  // wheel steps this frame, with fractions; positive y moves the content down, positive x moves it right
    f32 zoom;        // how much a touchpad pinch zooms this frame: 2 is twice as large. 0: no pinch
} UI_POINTER;

typedef enum E_UI_FRAME_MODIFIER {
    UI_FRAME_MODIFIER_SHIFT = 0x01,
    UI_FRAME_MODIFIER_CONTROL = 0x02,
    UI_FRAME_MODIFIER_ALT = 0x04,
    UI_FRAME_MODIFIER_SUPER = 0x08
} E_UI_FRAME_MODIFIER;

typedef enum E_UI_FRAME_EVENT_TYPE {
    UI_FRAME_EVENT_KEY_DOWN,  // key, modifiers; repeats come as more of these
    UI_FRAME_EVENT_KEY_UP,    // key, modifiers
    UI_FRAME_EVENT_CHAR,      // codepoint
    UI_FRAME_EVENT_PASTE,     // text, text_length: the answer to clipboard_request
    UI_FRAME_EVENT_NAV,       // nav, repeat: only for the UI that a gamepad navigates
    UI_FRAME_EVENT_ACCESS     // access, access_id, access_value: from a screen reader. Every UI gets it: ignore unknown IDs
} E_UI_FRAME_EVENT_TYPE;

// What a screen reader does to a node of UI_HOST_API.accessibility_set.
typedef enum E_UI_ACCESS_ACTION {
    UI_ACCESS_ACTION_NONE = 0,
    UI_ACCESS_ACTION_PRESS,  // also opens and closes
    UI_ACCESS_ACTION_FOCUS,
    UI_ACCESS_ACTION_INCREASE,
    UI_ACCESS_ACTION_DECREASE,
    UI_ACCESS_ACTION_SET_VALUE,
    UI_ACCESS_ACTION_SHOW  // scrolls to it
} E_UI_ACCESS_ACTION;

// Moving around in a UI without a pointer: with a gamepad, or a remote control.
typedef enum E_UI_NAV_ACTION {
    UI_NAV_NONE = 0,
    UI_NAV_NEXT,
    UI_NAV_PREV,
    UI_NAV_UP,
    UI_NAV_DOWN,
    UI_NAV_LEFT,
    UI_NAV_RIGHT,
    UI_NAV_ACTIVATE,  // presses what has focus
    UI_NAV_CANCEL,    // goes back: closes a menu, or gives the gamepad back to the game (UI_HOST_API.nav_end)
    UI_NAV_DECREASE,  // the value of what has focus; the tab before if it has no value
    UI_NAV_INCREASE,  // the same upwards, or the next tab
    UI_NAV_TAB_PREV,  // of the tabs around the focus
    UI_NAV_TAB_NEXT,
    UI_NAV_MENU,      // the context menu of what has focus
    UI_NAV_BEGIN,     // from the host: this UI has the gamepad now, so something in it should show focus
    UI_NAV_END        // from the host: it no longer has it
} E_UI_NAV_ACTION;

typedef struct UI_FRAME_EVENT {
    E_UI_FRAME_EVENT_TYPE type;
    u16 key;        // E_KEYS (input/input.h)
    b8 repeat;
    u32 modifiers;  // E_UI_FRAME_MODIFIER
    u32 codepoint;
    E_UI_NAV_ACTION nav;
    E_UI_ACCESS_ACTION access;
    u64 access_id;
    f32 access_value;
    const char* text;  // UTF-8, valid during frame_begin
    u32 text_length;   // bytes
} UI_FRAME_EVENT;

// Files dragged from another program onto the window, for the UI that is there.
typedef struct UI_FILES {
    b8 is_over;     // they are being dragged over this UI. What they are is only known once they are dropped
    b8 is_dropped;  // they were dropped on this UI since the last frame
    Vector2 position;  // framebuffer pixels
    const char* const* paths;  // of the dropped files and folders, UTF-8. Valid until frame_end
    u32 count;
} UI_FILES;

// The host gives each plugin its own copy: only the pointers, events and files meant for it.
typedef struct UI_FRAME_INPUT {
    const UI_POINTER* pointers;
    u32 pointer_count;
    u32 modifiers;  // E_UI_FRAME_MODIFIER, the ones held now: for clicks
    const UI_FRAME_EVENT* events;  // in the order they happened
    u32 event_count;
    // The window lost focus or similar: a press or drag in progress ends, but isn't a click or a drop.
    b8 pointers_cancelled;
    f32 width, height;  // framebuffer pixels
    f32 scale;          // framebuffer pixels per logical pixel, as the platform reports it
    // Framebuffer pixels at the window's edges that aren't good for widgets: camera notches, rounded corners.
    f32 safe_left, safe_top, safe_right, safe_bottom;
    f32 keyboard_inset;  // framebuffer pixels at the bottom that an on-screen keyboard covers
    // What an input method or on-screen keyboard is composing: to show at the caret. It isn't typed until it
    // comes as UI_FRAME_EVENT_CHARs. Only for the UI that has the keyboard.
    const char* composition;  // UTF-8, valid during frame_begin
    u32 composition_length, composition_cursor;  // bytes
    // The stick that scrolls around the focus, -1..1, right and up positive. Only for the UI that a gamepad navigates.
    Vector2 nav_scroll;
    UI_FILES files;     // never for a panel in the world
    f32 delta_time;     // seconds
    // The same for all UIs of one frame, and never 0 from the host. Several instances of a plugin that share
    // something, such as a glyph atlas, may only throw it away when this changes.
    u64 frame_index;
} UI_FRAME_INPUT;
//END Input

struct UI_PLUGIN;

//START Drawing
typedef struct UI_RECT {
    f32 x, y, w, h;
} UI_RECT;

// A texture made with UI_HOST_API.texture_create. 0 means none.
typedef struct UI_TEXTURE_T* UI_TEXTURE;

typedef enum E_UI_VERTEX_FORMAT {
    UI_VERTEX_FORMAT_BOX = 0,  // UI_VERTEX, shader.builtin.uibox: rounded boxes, glyphs and images
    UI_VERTEX_FORMAT_MESH = 1  // UI_MESH_VERTEX, shader.builtin.uimesh: textured triangles (Dear ImGui)
} E_UI_VERTEX_FORMAT;

typedef enum E_UI_VERTEX_MODE {
    UI_VERTEX_MODE_BOX = 0,    // rounded rectangle from a distance function, with border
    UI_VERTEX_MODE_GLYPH = 1,  // color * texture alpha
    UI_VERTEX_MODE_IMAGE = 2,  // color * texture
    UI_VERTEX_MODE_GLYPH_SDF = 3, // color, inside the outline of a distance field in the texture's alpha (0.5: the outline)
    UI_VERTEX_MODE_SHADOW = 4  // color, a blurred rounded rectangle, but not where its box is
} E_UI_VERTEX_MODE;

// Matches the attributes of shader.builtin.uibox.
typedef struct UI_VERTEX {
    Vector2 position;
    Vector2 texcoord;
    Vector4 color;        // fill
    Vector4 rect;         // xy: position relative to the box centre; zw: half size
    // x: corner radius, y: border width, z: E_UI_VERTEX_MODE, w: 1 if the color of a BOX is multiplied by its alpha.
    // SHADOW: rect and x are the shadow's, y is the standard deviation of the blur.
    Vector4 params;
    Vector4 border_color;  // SHADOW: xy: offset from the box, z: spread, w: corner radius of the box
} UI_VERTEX;

// Matches the attributes of shader.builtin.uimesh, and ImDrawVert.
typedef struct UI_MESH_VERTEX {
    Vector2 position;
    Vector2 texcoord;
    u32 color;  // RGBA, 8 bits each, red in the lowest byte; multiplied with the texture
} UI_MESH_VERTEX;

// One draw call.
typedef struct UI_DRAW_COMMAND {
    UI_TEXTURE texture;  // 0: white
    UI_RECT scissor;     // whole pixels, inside the window
    u32 vertex_offset;   // added to every index of this command
    u32 first_index;
    u32 index_count;
} UI_DRAW_COMMAND;

typedef struct UI_DRAW_DATA {
    E_UI_VERTEX_FORMAT format;
    const void* vertices;
    u32 vertex_count;
    // 0: every 4 vertices are a quad, 6 indices each (ui_quad_indices). Then first_index must be 0, and
    // vertex_offset chooses the first quad.
    const u32* indices;
    u32 index_count;
    const UI_DRAW_COMMAND* commands;
    u32 command_count;
} UI_DRAW_DATA;

// The indices of a quad whose vertices are top-left, bottom-right, bottom-left, top-right.
static inline void ui_quad_indices(u32 quad, u32* out_indices) {
    u32 base = quad * 4;
    out_indices[0] = base + 2;
    out_indices[1] = base + 1;
    out_indices[2] = base + 0;
    out_indices[3] = base + 3;
    out_indices[4] = base + 0;
    out_indices[5] = base + 1;
}
//END Drawing

//START Accessibility
typedef enum E_UI_ACCESS_ROLE {
    UI_ACCESS_GROUP = 0,
    UI_ACCESS_TEXT,
    UI_ACCESS_BUTTON,
    UI_ACCESS_CHECK_BOX,
    UI_ACCESS_RADIO,
    UI_ACCESS_SWITCH,
    UI_ACCESS_SLIDER,
    UI_ACCESS_TEXT_INPUT,
    UI_ACCESS_TEXT_AREA,
    UI_ACCESS_NUMBER_INPUT,
    UI_ACCESS_IMAGE,
    UI_ACCESS_TAB_LIST,
    UI_ACCESS_TAB,
    UI_ACCESS_COMBO_BOX,
    UI_ACCESS_LIST_BOX,
    UI_ACCESS_OPTION,
    UI_ACCESS_MENU_BAR,
    UI_ACCESS_MENU,
    UI_ACCESS_MENU_ITEM,
    UI_ACCESS_TREE,
    UI_ACCESS_TREE_ITEM,
    UI_ACCESS_TABLE,
    UI_ACCESS_ROW_GROUP,
    UI_ACCESS_ROW,
    UI_ACCESS_COLUMN_HEADER,
    UI_ACCESS_CELL,
    UI_ACCESS_PROGRESS,
    UI_ACCESS_DIALOG,
    UI_ACCESS_SEPARATOR,
    UI_ACCESS_STATUS,  // read out when it appears
    UI_ACCESS_ALERT    // the same, interrupting
} E_UI_ACCESS_ROLE;

typedef enum E_UI_ACCESS_STATE {
    UI_ACCESS_CAN_EXPAND = 0x01,
    UI_ACCESS_EXPANDED = 0x02,
    UI_ACCESS_CAN_SELECT = 0x04,
    UI_ACCESS_SELECTED = 0x08,
    UI_ACCESS_CAN_CHECK = 0x10,
    UI_ACCESS_CHECKED = 0x20,
    UI_ACCESS_MODAL = 0x40,
    UI_ACCESS_SORTED_UP = 0x80,
    UI_ACCESS_SORTED_DOWN = 0x100,
    UI_ACCESS_HAS_MENU = 0x200,
    UI_ACCESS_FOCUSED = 0x400,  // has keyboard focus: at most one
    UI_ACCESS_CAN_FOCUS = 0x800,
    UI_ACCESS_CAN_PRESS = 0x1000,
    UI_ACCESS_DISABLED = 0x2000,
    UI_ACCESS_READ_ONLY = 0x4000
} E_UI_ACCESS_STATE;

#define UI_ACCESS_NO_PARENT 0xFFFFFFFFu

// Something a screen reader can read.
typedef struct UI_ACCESS_NODE {
    u64 id;      // not 0, and the same in every frame
    u32 parent;  // index in the list, before this one, or UI_ACCESS_NO_PARENT
    E_UI_ACCESS_ROLE role;
    u32 state;   // E_UI_ACCESS_STATE
    UI_RECT rect;  // framebuffer pixels
    // UTF-8, lengths in bytes. The name is what the text says, or what a control is for.
    const char* name;
    const char* value;        // of a text field or dropdown
    const char* description;  // a tooltip
    u32 name_length, value_length, description_length;
    b8 has_range;  // number, and min and max if they differ
    f32 number, min, max;
    b8 has_caret;  // a text field that has focus. Bytes in value; caret == anchor: nothing is selected
    u32 caret, anchor;
    u32 index;  // row of a table from 1, or level in a tree from 1
    u32 count;  // rows of a table
} UI_ACCESS_NODE;
//END Accessibility

//START Windows of the system
// Besides the main one. Each shows one more instance of a plugin. They are known by a key that the plugin chooses, and stay
// open for as long as they are built in every frame.
#define UI_HOST_WINDOW_MAIN 0ull
#define UI_HOST_WINDOW_OUTSIDE 0xFFFFFFFFFFFFFFFFull  // none of the program's

typedef enum E_UI_WINDOW_EDGE {
    UI_WINDOW_EDGE_LEFT = 0x01,
    UI_WINDOW_EDGE_RIGHT = 0x02,
    UI_WINDOW_EDGE_TOP = 0x04,
    UI_WINDOW_EDGE_BOTTOM = 0x08
} E_UI_WINDOW_EDGE;

typedef struct UI_HOST_WINDOW_CONFIG {
    const char* title;
    Vector2 size, min_size;  // framebuffer pixels
    b8 has_position;         // only a wish: Wayland ignores it
    Vector2 position;        // the desktop's pixels
    b8 is_placed_again;      // also moves and resizes a window that is open already
    u64 owner;               // the window it stays in front of, as the host calls it. 0: none
    const void* plugin_config;  // for a new instance, as in UI_PLUGIN.init
} UI_HOST_WINDOW_CONFIG;

typedef struct UI_HOST_WINDOW_INFO {
    f32 width, height;  // framebuffer pixels
    f32 scale;
    b8 position_known;
    Vector2 position;    // the desktop's pixels
    b8 needs_title_bar;  // the system draws none, so the UI should, with a way to close, move and resize the window
    b8 is_maximized;     // or fullscreen
    b8 close_requested;  // the user wants to close it, in this frame. It stays open until it isn't built any more
} UI_HOST_WINDOW_INFO;

typedef struct UI_HOST_DRAG_PICTURE {
    u32 width, height;
    const u8* pixels;  // 8-bit RGBA, colors multiplied by alpha, row by row
    Vector2 offset;    // of its top left corner from the pointer, in pixels
} UI_HOST_DRAG_PICTURE;

typedef enum E_UI_HOST_DRAG_STATE {
    UI_HOST_DRAG_ACTIVE = 0,
    UI_HOST_DRAG_DROPPED,   // in this frame
    UI_HOST_DRAG_CANCELLED  // the same
} E_UI_HOST_DRAG_STATE;

typedef struct UI_HOST_DRAG {
    E_UI_HOST_DRAG_STATE state;
    u64 window;        // the key of the one it is over, UI_HOST_WINDOW_MAIN or UI_HOST_WINDOW_OUTSIDE
    Vector2 position;  // in that window's framebuffer pixels
    b8 desktop_known;
    Vector2 desktop_position;
    b8 is_here;    // it is over the window that is being built now
    b8 is_out;     // it began with a UI_HOST_DRAG_CONTENT
    b8 is_copied;  // then, another program took a copy. Dropped outside without it: that program never said what it did
} UI_HOST_DRAG;

// What other programs get. They choose: a file manager takes the files, a text editor the text.
typedef struct UI_HOST_DRAG_CONTENT {
    const char* const* files;  // full paths, in UTF-8
    u32 file_count;
    const char* text;          // 0: none
    b8 is_for_own_windows;     // the program's windows get the files, too, as UI_FRAME_INPUT.files
} UI_HOST_DRAG_CONTENT;

typedef struct UI_HOST_WINDOWS {
    // Builds a window, inside the frame of the instance on the screen: ui functions build into it until end. Opens it the
    // first time. False if that isn't possible, and then end isn't called.
    b8 (*begin)(const struct UI_PLUGIN* self, u64 key, const UI_HOST_WINDOW_CONFIG* config, UI_HOST_WINDOW_INFO* out_info);
    void (*end)(void);
    // For the window that is being built, while a button is held on it: the system moves or resizes it with the pointer.
    void (*move_begin)(void);
    void (*resize_begin)(u32 edges);  // E_UI_WINDOW_EDGE

    // From a pressed pointer in any window: something that can be dropped on the program's other windows, or outside them.
    // False if the system can't. It may also refuse later: then drag_get never returns anything, and the pointer goes on as
    // usual. Otherwise the window it was pressed in may see the press cancelled.
    // With content, other programs take it, too: they get a copy. The drag ends when the other program is done with it.
    b8 (*drag_begin)(const UI_HOST_DRAG_PICTURE* picture, const UI_HOST_DRAG_CONTENT* content);
    // 0 when nothing is being dragged. The same for all of a frame.
    const UI_HOST_DRAG* (*drag_get)(void);
} UI_HOST_WINDOWS;
//END Windows of the system

//START Host services
typedef enum E_UI_CURSOR {
    UI_CURSOR_DEFAULT = 0,  // in a style: decided by the box's role. From a plugin: the pointer isn't over it
    UI_CURSOR_ARROW,
    UI_CURSOR_TEXT,
    UI_CURSOR_HAND,
    UI_CURSOR_RESIZE_HORIZONTAL,
    UI_CURSOR_RESIZE_VERTICAL,
    UI_CURSOR_MOVE,
    UI_CURSOR_CROSSHAIR,
    UI_CURSOR_NOT_ALLOWED,
    UI_CURSOR_RESIZE_NWSE,  // from the top left to the bottom right
    UI_CURSOR_RESIZE_NESW,
    UI_CURSOR_COUNT
} E_UI_CURSOR;

typedef enum E_UI_LOG_LEVEL {
    UI_LOG_ERROR = 0,
    UI_LOG_WARNING,
    UI_LOG_INFO
} E_UI_LOG_LEVEL;

// The text field that has keyboard focus, for on-screen keyboards and input methods.
typedef struct UI_TEXT_INPUT_REQUEST {
    UI_RECT caret;  // framebuffer pixels
    b8 is_multiline;
    b8 is_number;
} UI_TEXT_INPUT_REQUEST;

// Short vibrations that answer a finger.
typedef enum E_UI_HAPTIC {
    UI_HAPTIC_TICK = 0,   // the lightest: a slider or number went on by a step
    UI_HAPTIC_PRESS,      // something was dropped where it is taken
    UI_HAPTIC_LONG_PRESS  // the strongest: a long press did something, or something was picked up
} E_UI_HAPTIC;

// What a UI may ask of the program it runs in. Call these from the main thread.
typedef struct UI_HOST_API {
    void* (*allocate)(u64 size);  // zeroed, aligned to 16 bytes
    void (*free)(void* memory);
    void (*log)(E_UI_LOG_LEVEL level, const char* message);

    void (*clipboard_set)(const char* text, u32 length);
    void (*clipboard_request)(void);  // answered with a UI_FRAME_EVENT_PASTE

    // 8-bit RGBA pixels, row by row. Textures are lost when the renderer is rebuilt: see gpu_release.
    UI_TEXTURE (*texture_create)(u32 width, u32 height, const u8* pixels);
    void (*texture_update)(UI_TEXTURE texture, const u8* pixels);  // all of it
    void (*texture_destroy)(UI_TEXTURE texture);

    // A font file (TTF or OTF) of the program, by resource name. Give it back with font_file_free.
    void* (*font_file_load)(const char* name, u64* out_size);
    void (*font_file_free)(void* file);

    // Any file of the program, by its path in the assets folder ("fonts/pixel.fnt"). Give it back with free.
    void* (*file_load)(const char* path, u64* out_size);
    // The 8-bit RGBA pixels of an image of the program, by its file name, top row first. Give them back with free.
    u8* (*image_load)(const char* name, u32* out_width, u32* out_height);

    // The mouse cursor over this UI. Call it in frame_end, every frame. The topmost UI under the pointer decides.
    void (*cursor_set)(E_UI_CURSOR cursor);
    // Asks for a frame at most this many seconds after the current one, even with no input. Lasts for one frame.
    void (*redraw_request)(f32 delay);

    // Call it in frame_end, every frame a text field has focus: otherwise there is no on-screen keyboard.
    void (*text_input_set)(const UI_TEXT_INPUT_REQUEST* request);
    // Something other than typing moved the caret, changed the text or went to another field: drops what is being
    // composed. To keep that, insert it first. Also brings back a keyboard that the user closed.
    void (*text_input_cancel)(void);
    // UI_NAV_CANCEL came and there was nothing to go back from: the game gets the gamepad.
    void (*nav_end)(void);

    // A screen reader is listening. Then call accessibility_set in frame_end, every frame. It answers with
    // UI_FRAME_EVENT_ACCESS. The nodes and their texts must stay valid until the next frame_begin. False for panels in the world.
    b8 (*accessibility_wanted)(void);
    void (*accessibility_set)(const UI_ACCESS_NODE* nodes, u32 count);

    // Vibrates once. Only for what a finger did, never for a mouse, pen, gamepad or XR ray. Optional.
    void (*haptic)(E_UI_HAPTIC haptic);

    // More windows of the system. 0 where there can only be one.
    const UI_HOST_WINDOWS* windows;
} UI_HOST_API;
//END Host services

//START Common widgets
typedef enum E_UI_COMMON_TEXT_INPUT {
    UI_COMMON_TEXT_INPUT_CHANGED = 0x01,   // the text in the buffer changed
    UI_COMMON_TEXT_INPUT_SUBMITTED = 0x02  // Enter was pressed
} E_UI_COMMON_TEXT_INPUT;

// A few lines of text in a corner, such as the frame rate (systems/performance_overlay.h). It takes no input: the pointer goes through.
typedef enum E_UI_COMMON_CORNER {
    UI_COMMON_CORNER_TOP_LEFT = 0,
    UI_COMMON_CORNER_TOP_RIGHT,
    UI_COMMON_CORNER_BOTTOM_LEFT,
    UI_COMMON_CORNER_BOTTOM_RIGHT
} E_UI_COMMON_CORNER;

typedef struct UI_COMMON_OVERLAY_LINE {
    const char* label;  // at the left
    const char* value;  // at the right, or 0
    Color color;        // alpha 0: that of other text
    b8 is_large;
} UI_COMMON_OVERLAY_LINE;

typedef struct UI_COMMON_OVERLAY {
    const char* key;
    E_UI_COMMON_CORNER corner;
    b8 is_inside;  // in the box or window that is being built. Otherwise in the whole window, above everything
    f32 width;     // in heights of its text. 0: as wide as the lines
    const UI_COMMON_OVERLAY_LINE* lines;
    u32 line_count;
    // Bars below the first line, the oldest at the left. 0: none.
    const f32* graph;
    u32 graph_count;
    f32 graph_max;   // higher ones are cut off
    f32 graph_good;  // a line is drawn there, and bars above it have another color
} UI_COMMON_OVERLAY;

// Basic widgets every UI can build with its own, behind the gui_* functions (ui/gui.h, which says what
// each does). All must be set. In labels, "##" starts a part that isn't shown. A widget is identified by its key, or by
// its label if key is 0: a label with the same text as a key means the same widget. A _begin that returns
// false has cleaned up after itself: its _end isn't called.
typedef struct UI_COMMON_WIDGETS {
    // position and size: where it first opens, in UI units; 0 components: the UI decides. open may be 0.
    b8 (*window_begin)(struct UI_PLUGIN* self, const char* key, const char* title, Vector2 position, Vector2 size, b8* open);
    void (*window_end)(struct UI_PLUGIN* self);
    void (*row_begin)(struct UI_PLUGIN* self);
    void (*row_end)(struct UI_PLUGIN* self);
    void (*scroll_begin)(struct UI_PLUGIN* self, const char* label, f32 height);
    void (*scroll_end)(struct UI_PLUGIN* self);
    b8 (*tree_item_begin)(struct UI_PLUGIN* self, const char* key, const char* label, b8* open);  // open 0: a leaf, returns false
    void (*tree_item_end)(struct UI_PLUGIN* self);
    void (*id_push)(struct UI_PLUGIN* self, u64 id);
    void (*id_pop)(struct UI_PLUGIN* self);

    void (*text)(struct UI_PLUGIN* self, const char* text, b8 wrap);
    void (*separator)(struct UI_PLUGIN* self);
    void (*image)(struct UI_PLUGIN* self, const char* label, UI_TEXTURE texture, f32 width, f32 height);
    void (*tooltip)(struct UI_PLUGIN* self, const char* text);  // of the last widget
    b8 (*button)(struct UI_PLUGIN* self, const char* key, const char* label);
    b8 (*checkbox)(struct UI_PLUGIN* self, const char* key, const char* label, b8* value);
    b8 (*slider)(struct UI_PLUGIN* self, const char* key, const char* label, f32* value, f32 min, f32 max);
    u32 (*text_input)(struct UI_PLUGIN* self, const char* key, const char* label, char* buffer, u32 capacity);  // E_UI_COMMON_TEXT_INPUT
    b8 (*dropdown)(struct UI_PLUGIN* self, const char* key, const char* label, i32* selected, const char* const* items, u32 item_count);
    b8 (*tabs)(struct UI_PLUGIN* self, const char* label, i32* active, const char* const* labels, u32 count);
    void (*overlay)(struct UI_PLUGIN* self, const UI_COMMON_OVERLAY* overlay);
} UI_COMMON_WIDGETS;
//END Common widgets

//START Plugin
typedef enum E_UI_WANT {
    UI_WANT_POINTER = 0x01,   // the pointer is over this UI, or dragging from it: the game should ignore it
    UI_WANT_KEYBOARD = 0x02,  // something here has keyboard focus: typing belongs to it
    UI_WANT_TAB = 0x04,       // nothing has focus, but Tab can give it to something here
    UI_WANT_NAV = 0x08,       // there is something a gamepad can move to, focused or not
    UI_WANT_FILES = 0x10,     // a widget here takes the files of UI_FRAME_INPUT.files. Known once the frame was built
    UI_WANT_PAGE = 0x20       // the pointer is over an HTML element of this UI, which covers all that the engine draws
} E_UI_WANT;

// Filled by the plugin's entry point: <name>_create(UI_PLUGIN*). Functions marked optional may be 0.
typedef struct UI_PLUGIN {
    u32 api_version;  // UI_PLUGIN_API_VERSION
    const char* name;
    void* state;
    // Set by the host before init: this instance is a panel in the world (ui_world_panel.h), or shows another window of the
    // system (ui_host_window.h). There can be many, so it should start with little memory. Its frame is inside that of the
    // instance on the screen, which must be the current one again after frame_end.
    b8 is_panel;
    b8 is_window;  // together with is_panel: it is in a window of the system (UI_HOST_WINDOWS)

    // host stays valid until shutdown. config is the plugin's own struct, or 0; it must be copied.
    b8 (*init)(struct UI_PLUGIN* self, const UI_HOST_API* host, const void* config);
    void (*shutdown)(struct UI_PLUGIN* self);

    void (*frame_begin)(struct UI_PLUGIN* self, const UI_FRAME_INPUT* input);
    void (*frame_end)(struct UI_PLUGIN* self);
    // What to draw after frame_end, or 0. Valid until any instance of the plugin begins or ends a frame.
    // Optional: a UI that shows itself (HTML) has nothing to draw.
    const UI_DRAW_DATA* (*draw_data_get)(struct UI_PLUGIN* self);

    u32 (*wants)(struct UI_PLUGIN* self);  // E_UI_WANT
    // Is this UI at this point, as last drawn? Decides who a new press belongs to.
    b8 (*contains_point)(struct UI_PLUGIN* self, Vector2 point);
    // Another UI took the keyboard, or a press landed outside this UI, which it doesn't get to see: drop
    // keyboard focus and close menus. Optional.
    void (*keyboard_release)(struct UI_PLUGIN* self);

    // Around a renderer rebuild or a Vulkan/WebGPU swap: destroy, then recreate, what was made with
    // texture_create. Optional.
    void (*gpu_release)(struct UI_PLUGIN* self);
    b8 (*gpu_rebuild)(struct UI_PLUGIN* self);

    // Optional: without it, gui_* does nothing for this UI.
    const UI_COMMON_WIDGETS* common;
} UI_PLUGIN;
//END Plugin
