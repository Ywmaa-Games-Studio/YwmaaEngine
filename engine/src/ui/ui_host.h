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
//   - Files dragged onto the window go to the topmost plugin at their position. The program hears about them, too.
//   - Gamepads belong to the game until it calls ui_host_nav_begin. Then one plugin on the screen has them, until the
//     player goes back from it, a press lands anywhere else, or nothing in it can have focus.
//
// The host also has panels: UIs in the 3D world (ui_world_panel.h). They are below everything on the screen. A pointer
// that is on no UI of the screen points into the world with a ray.
//
// And it can have more windows of the system, each with an instance of a plugin for itself (ui_host_window.h).

#include "ui_plugin.h"

#define UI_HOST_MAX_PLUGINS 8
#define UI_HOST_MAX_PANELS 64
#define UI_HOST_MAX_WINDOWS 15  // besides the main one
#define UI_HOST_MAX_EVENTS 1024  // on-screen keyboards correct a word with many keys at once
#define UI_HOST_DELAY_NONE 1.0e30f
#define UI_HOST_MAX_GUI_DEPTH 16

typedef struct UI_HOST_PLUGIN {
    UI_PLUGIN plugin;
    u32 id;  // unique while the host lives; never 0
    i32 layer;
    b8 wanted_keyboard;  // when last asked
    E_UI_NAV_ACTION nav_change;  // UI_NAV_BEGIN or UI_NAV_END: its next frame starts with it
} UI_HOST_PLUGIN;

// A pointer with a button down.
typedef struct UI_HOST_PRESS {
    u32 pointer_id;
    u32 owner;  // UI_HOST_PLUGIN.id, or 0 for the game
    b8 seen;    // in this frame's input
} UI_HOST_PRESS;

// A line into the world.
typedef struct UI_RAY {
    Vector3 origin;
    Vector3 direction;  // length 1
} UI_RAY;

// An XR controller that points at panels, and what it points at.
typedef struct UI_HOST_RAY {
    UI_POINTER pointer;  // its position isn't used; its ID must not be that of a pointer on the screen
    UI_RAY ray;
    //START Set by ui_host_frame_begin
    struct UI_WORLD_PANEL* panel;  // it is on, or was pressed on, or 0
    Vector2 point;           // on the panel, in pixels of its picture
    f32 distance;
    //END Set by ui_host_frame_begin
} UI_HOST_RAY;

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
    u64 access_salt;     // of the plugin that ends its frame: mixed into its nodes' IDs, so that two can use the same
    u32 nav_owner;       // the one a gamepad navigates: UI_HOST_PLUGIN.id, or 0 for the game
    u32 files_owner;         // the UI that files were last dragged over: UI_HOST_PLUGIN.id, or 0
    Vector2 files_position;  // and where
    b8 in_frame;
    u64 frame_count;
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
    //START Panels
    struct UI_WORLD_PANEL* panels[UI_HOST_MAX_PANELS];
    u32 panel_count;
    struct UI_WORLD_PANEL* building_panel;
    UI_FRAME_INPUT frame;  // as given to ui_host_frame_begin
    UI_HOST_RAY rays[UI_MAX_POINTERS];
    u32 ray_count;
    b8 pointer_on_panel;   // one of the screen
    // Set these after ui_host_create if there are panels. The ray from a point on the screen into the world; false if
    // there is no world. Without it, only ui_host_rays_set reaches panels.
    b8 (*ray_from_point)(Vector2 point, UI_RAY* out_ray);
    void (*panel_picture_destroy)(struct UI_WORLD_PANEL* panel);  // frees UI_WORLD_PANEL.picture; may be 0
    //END Panels
    //START Windows of the system
    struct UI_HOST_WINDOW* windows[UI_HOST_MAX_WINDOWS];
    u32 window_count;
    struct UI_HOST_WINDOW* building_window;
    const struct UI_HOST_WINDOW_BACKEND* window_backend;  // 0: there is only the main one
    f32 windows_redraw_delay;
    //END Windows of the system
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

// input's arrays must stay as they are until ui_host_frame_end.
YAPI void ui_host_frame_begin(const UI_FRAME_INPUT* input);
// The XR controllers that point into the world, from the next ui_host_frame_begin on.
YAPI void ui_host_rays_set(const UI_HOST_RAY* rays, u32 count);
// This frame's ray with this pointer ID, or 0. If it is on a panel, the game should ignore the controller's trigger and stick.
YAPI const UI_HOST_RAY* ui_host_ray_get(u32 pointer_id);
// time: seconds, on the clock ui_host_needs_frame gets.
YAPI void ui_host_frame_end(f64 time);
// From the last ui_host_frame_end; 0 when there is nothing to draw.
YAPI const UI_DRAW_LAYERS* ui_host_draw_layers_get(void);

// The pointer is over a UI, or dragging from one: the game should ignore it.
YAPI b8 ui_host_wants_pointer(void);
// A UI has keyboard focus: typing belongs to it.
YAPI b8 ui_host_wants_keyboard(void);
// A widget takes the files that are being dragged over it, or that were dropped on it since the last frame. A program
// that also opens files dropped anywhere should ignore those. The events of platform_file_drop.h come before the UI is
// built, so remember the drop, and ask after building the UI of that frame.
YAPI b8 ui_host_wants_files(void);
//START Gamepads
// Gives gamepads to a UI on the screen: it shows what has focus, and the game's gamepad actions stop. name: a plugin's,
// or 0 for the one with the keyboard, or else the topmost with something to focus. False if there is none. Until the
// player goes back, or ui_host_nav_end.
YAPI b8 ui_host_nav_begin(const char* name);
// For a button that switches between the game and its UIs: from the game to the topmost UI, on to the one below it, and
// from the last one back to the game.
YAPI void ui_host_nav_next(void);
YAPI void ui_host_nav_end(void);
// A gamepad navigates a UI: the game should ignore it.
YAPI b8 ui_host_wants_gamepad(void);
//END Gamepads
// True if a UI, or a panel in the world, is at this framebuffer pixel, as last drawn. Use it when a finger lands, which
// ui_host_wants_pointer doesn't know about yet.
YAPI b8 ui_host_contains_point(f32 x, f32 y);
// True when a UI needs a frame with no new input, such as for an animation.
YAPI b8 ui_host_needs_frame(f64 time);

//START For ui_world_panel.c
b8 ui_host_plugin_check(const UI_PLUGIN* plugin);
// Fills host->events with those of the frame that are for this UI, and returns how many.
u32 ui_host_events_for(UI_HOST* host, UI_HOST_PLUGIN* entry, u32 tab_target);
//END For ui_world_panel.c

//START For ui_host_window.c
// A press landed in a window: nobody else has something to type into.
void ui_host_keyboard_release_all(UI_HOST* host, const struct UI_HOST_WINDOW* except);
//END For ui_host_window.c

// Around a renderer rebuild or backend swap.
YAPI void ui_host_gpu_release(void);
YAPI b8 ui_host_gpu_rebuild(void);
