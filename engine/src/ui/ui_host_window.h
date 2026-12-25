#pragma once
// More windows of the system for the UIs of a host (UI_HOST_WINDOWS in ui_plugin.h). Engine-free: the caller opens the
// windows and collects their input (systems/ui_host_system.c does this for the engine, tests do it themselves).
//
// Each window is one more instance of a plugin, as a panel in the world is. It has all of the window's input for itself, and
// its own cursor. Only one window of the program has something to type into: a press in one takes that from the others.

#include "ui_drawing.h"
#include "ui_host.h"

typedef struct UI_HOST_WINDOW {
    UI_HOST_PLUGIN entry;
    u64 key;
    void* system;  // the backend's
    b8 building;
    b8 built;      // this frame
    u32 outer_gui_target_depth, outer_gui_window_depth;
    u32 pressed_count;  // pointers with a button down, in its last frame
    E_UI_CURSOR cursor;
    b8 cursor_applied;
    // What it shows: a copy, valid until its next frame.
    UI_DRAWING drawing;
    u64 content_hash;
    b8 is_changed;  // since ui_host_window_drawn
} UI_HOST_WINDOW;

typedef struct UI_HOST_WINDOW_BACKEND {
    // Sets window->system. False if there can't be another one.
    b8 (*open)(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config);
    void (*close)(UI_HOST_WINDOW* window);
    // Once per frame. The window's input state is the current one from here until end. Fills in what differs from the main
    // window's input. A window that the system closed says close_requested.
    void (*begin)(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config, UI_FRAME_INPUT* input, UI_HOST_WINDOW_INFO* out_info);
    void (*end)(UI_HOST_WINDOW* window);
    void (*cursor_apply)(E_UI_CURSOR cursor);  // for the window between begin and end
    void (*move_begin)(UI_HOST_WINDOW* window);
    void (*resize_begin)(UI_HOST_WINDOW* window, u32 edges);
    b8 (*drag_begin)(const UI_HOST_DRAG_PICTURE* picture, const UI_HOST_DRAG_CONTENT* content);  // content may be 0
    const UI_HOST_DRAG* (*drag_get)(void);
} UI_HOST_WINDOW_BACKEND;

// After ui_host_create and before the plugins start. Without it, UI_HOST_API.windows is 0. The backend must stay valid.
YAPI void ui_host_windows_enable(UI_HOST* host, const UI_HOST_WINDOW_BACKEND* backend);
YAPI UI_HOST_WINDOW* ui_host_window_find(u64 key);
// It has something to type into.
YAPI b8 ui_host_window_wants_keyboard(const UI_HOST_WINDOW* window);
// What it shows was drawn. It isn't changed any more until it looks different.
YAPI void ui_host_window_drawn(UI_HOST_WINDOW* window);
// True when a UI in one of the windows needs a frame with no new input.
YAPI b8 ui_host_windows_need_frame(f64 time);

//START For ui_host.c
void ui_host_windows_frame_begin(UI_HOST* host);
// Closes those that weren't built.
void ui_host_windows_frame_end(UI_HOST* host);
// plugin_name 0: all of them.
void ui_host_windows_close(UI_HOST* host, const char* plugin_name);
// What they show may name textures that are gone.
void ui_host_windows_drawings_drop(UI_HOST* host);
void ui_host_windows_keyboard_release(UI_HOST* host, const UI_HOST_WINDOW* except);
//END For ui_host.c
