#pragma once
// Runs any number of UI plugins side by side (UISystem.md, section 9), and decides which one gets what
// input. Engine-free: the caller passes in the input and the services (systems/ui_host_system.h does
// this for the engine, tests do it themselves).
//
// Plugins have a layer. Drawing goes from the lowest layer to the highest, input from the highest to the
// lowest:
//   - A hovering pointer reaches plugins from the top down to the first one that is at its position.
//   - A pressed pointer belongs to the plugin it was pressed on until it is released, and only that one
//     sees it. Pressed on no UI, it belongs to the game and no plugin sees it, so one finger can steer
//     while another taps a button.
//   - One plugin at a time has the keyboard. It is told to let go when another takes it, or when a press
//     lands anywhere else.

#include "ui_plugin.h"

#define UI_HOST_MAX_PLUGINS 8
#define UI_HOST_MAX_EVENTS 1024  // on-screen keyboards correct a word with many keys at once
#define UI_HOST_DELAY_NONE 1.0e30f
#define UI_HOST_MAX_GUI_DEPTH 16

typedef struct UI_HOST_PLUGIN {
    UI_PLUGIN plugin;
    u32 id;  // unique while the host lives; never 0
    i32 layer;
    b8 wanted_keyboard;  // when last asked
} UI_HOST_PLUGIN;

// A pointer with a button down.
typedef struct UI_HOST_PRESS {
    u32 pointer_id;
    u32 owner;  // UI_HOST_PLUGIN.id, or 0 for the game
    b8 seen;    // in this frame's input
} UI_HOST_PRESS;

// What to draw, from bottom to top.
typedef struct UI_DRAW_LAYERS {
    const UI_DRAW_DATA* layers[UI_HOST_MAX_PLUGINS];
    u32 count;
} UI_DRAW_LAYERS;

typedef struct UI_HOST {
    UI_HOST_API api;                    // as given to plugins
    void (*cursor_apply)(E_UI_CURSOR);  // the caller's cursor_set
    UI_HOST_PLUGIN* plugins[UI_HOST_MAX_PLUGINS];  // bottom to top. Pointers: plugins keep the address of their UI_PLUGIN
    u32 plugin_count;
    u32 next_id;
    UI_HOST_PRESS presses[UI_MAX_POINTERS];
    u32 press_count;
    u32 keyboard_owner;  // UI_HOST_PLUGIN.id, or 0
    b8 in_frame;
    E_UI_CURSOR cursor;  // asked for this frame
    b8 cursor_applied;   // the cursor's shape is a UI's choice
    f32 redraw_delay;
    f64 last_frame_time;
    UI_DRAW_LAYERS draw;
    // Which plugin gui_* builds with (ui/gui.h): the last pushed one, or the default.
    u32 gui_default;  // UI_HOST_PLUGIN.id, or 0: the topmost with common widgets
    UI_PLUGIN* gui_targets[UI_HOST_MAX_GUI_DEPTH];
    u32 gui_target_depth;
    UI_PLUGIN* gui_windows[UI_HOST_MAX_GUI_DEPTH];  // being built; 0: closed
    u32 gui_window_depth;
    // Input for one plugin at a time.
    UI_POINTER pointers[UI_MAX_POINTERS];
    UI_FRAME_EVENT events[UI_HOST_MAX_EVENTS];
} UI_HOST;

// allocate and free must be set. cursor_set and redraw_request are wrapped, so that several plugins can
// share them; redraw_request itself is never called (see ui_host_needs_frame).
YAPI b8 ui_host_create(const UI_HOST_API* api, UI_HOST* out_host);
// Shuts the plugins down, last added first.
YAPI void ui_host_destroy(UI_HOST* host);
// The host the functions below work on. 0: there is no UI, and they do nothing.
YAPI void ui_host_set_current(UI_HOST* host);
YAPI UI_HOST* ui_host_get_current(void);

// Starts a plugin. Between two with the same layer, the later one is on top. Not during a frame.
YAPI b8 ui_host_plugin_add(const UI_PLUGIN* plugin, i32 layer, const void* config);
YAPI b8 ui_host_plugin_remove(const char* name);
YAPI UI_PLUGIN* ui_host_plugin_get(const char* name);
YAPI u32 ui_host_plugin_count(void);

YAPI void ui_host_frame_begin(const UI_FRAME_INPUT* input);
// time: seconds, on the clock ui_host_needs_frame gets.
YAPI void ui_host_frame_end(f64 time);
// From the last ui_host_frame_end; 0 when there is nothing to draw.
YAPI const UI_DRAW_LAYERS* ui_host_draw_layers_get(void);

// The pointer is over a UI, or dragging from one: the game should ignore it.
YAPI b8 ui_host_wants_pointer(void);
// A UI has keyboard focus: typing belongs to it.
YAPI b8 ui_host_wants_keyboard(void);
// True if a UI is at this framebuffer pixel, as last drawn. Use it when a finger lands, which
// ui_host_wants_pointer doesn't know about yet.
YAPI b8 ui_host_contains_point(f32 x, f32 y);
// True when a UI needs a frame with no new input, such as for an animation.
YAPI b8 ui_host_needs_frame(f64 time);

// Around a renderer rebuild or backend swap.
YAPI void ui_host_gpu_release(void);
YAPI b8 ui_host_gpu_rebuild(void);
