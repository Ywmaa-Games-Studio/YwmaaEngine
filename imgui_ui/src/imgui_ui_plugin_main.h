#pragma once
// Dear ImGui as a UI plugin named "imgui_ui" (UISystem.md, section 9), through its C bindings, cimgui.
// Between the host's frame_begin and frame_end, call the ig* functions from cimgui.h:
//
//     #define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
//     #include <cimgui.h>
//     if (imgui_ui_running() && igBegin("Debug", 0, 0)) { ... }
//
// It can run several times: once on the screen, and in panels in the world (ui/ui_world_panel.h). The ig* functions
// build into the current one. All share the font of the first one to start.
//
// Don't call them when it isn't running: Dear ImGui has no context then, and crashes.

#include "defines.h"

// The config for UI_PLUGIN_CONFIG.config. All 0 is fine.
typedef struct IMGUI_UI_CONFIG {
    // A font resource of the program (assets/fonts). 0: Dear ImGui's built-in one.
    const char* font;
    f32 font_size;  // 0: the font's default, or 16
    f32 scale;      // framebuffer pixels per UI unit. 0: the platform's
} IMGUI_UI_CONFIG;

// The plugin's entry point; out_interface is a UI_PLUGIN.
YAPI b8 imgui_ui_create(void* out_interface);

// True while ig* functions may build widgets: the plugin runs, and a UI frame is being built.
YAPI b8 imgui_ui_running(void);
