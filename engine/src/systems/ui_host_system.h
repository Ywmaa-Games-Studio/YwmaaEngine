#pragma once
// Connects the UI host (ui/ui_host.h) to the engine: collects the frame's input for it, gives plugins the
// engine's services, and keeps clicks and typing meant for a UI away from the game.
//
// Frame order:
//   1. ui_host_system_update (systems manager, before the game's update): input, frame_begin.
//   2. The game and layers build their UI.
//   3. ui_host_system_end_frame (engine render loop, after the game's update): layout, draw data.
//   4. The UI view draws ui_host_draw_layers_get().
//
// With no plugins and no panels, none of this does anything.

#include "defines.h"
#include "platform/platform.h"
#include "ui/ui_host.h"

struct FRAME_DATA;
struct RENDER_PACKET;
struct TEXTURE_MAP;

// One UI to run. Later entries of a list are on top of earlier ones with the same layer.
typedef struct UI_PLUGIN_CONFIG {
    const char* name;    // of the plugin: see core/plugin_loader.h
    i32 layer;           // higher is on top
    const void* config;  // the plugin's own config struct, or 0. Read once, when it starts.
} UI_PLUGIN_CONFIG;

typedef struct UI_HOST_SYSTEM_CONFIG {
    UI_PLUGIN_CONFIG plugins[UI_HOST_MAX_PLUGINS];
    u32 plugin_count;  // 0: no UI
    u16 start_width;
    u16 start_height;
    const char* title;  // what a screen reader calls the window. Must stay valid.
} UI_HOST_SYSTEM_CONFIG;

b8 ui_host_system_init(u64* memory_requirement, void* memory, void* config);
void ui_host_system_shutdown(void* state);
b8 ui_host_system_update(void* state, const struct FRAME_DATA* p_frame_data);
// is_shown: this frame is drawn into the main window.
void ui_host_system_end_frame(b8 is_shown);
// The UIs' other windows, added to those the program draws. After its render function.
void ui_host_system_windows_add(struct RENDER_PACKET* packet);
// The engine calls it after boot, since the first resize event fires before this system exists.
void ui_host_system_on_resized(u16 width, u16 height);
// Idle rendering checks this before it skips a frame.
b8 ui_host_system_needs_frame(void);
// The same for the UIs' other windows.
b8 ui_host_system_windows_need_frame(void);

// Which of the configured UIs to run, from the command line (--ui=ywmaa,imgui or --ui=none). "ywmaa" is the
// plugin "ywmaa_ui". Call it before the engine starts; without it, all of them run.
YAPI void engine_ui_set(const char* names);

// A window for UI_HOST_WINDOW_CONFIG.owner.
static inline u64 ui_host_window_owner(PLATFORM_WINDOW window) {
    return (u64)window.generation << 32 | window.index;
}

// Loads and starts a UI plugin while the program runs.
YAPI b8 ui_host_plugin_load(const char* name, i32 layer, const void* config);

struct UI_WORLD_PANEL;
struct UI_WORLD_PANEL_CONFIG;
// Makes a panel in the 3D world with one more instance of a UI plugin, also of one that isn't on the screen: see ui/ui_world_panel.h.
YAPI struct UI_WORLD_PANEL* ui_host_panel_load(const char* name, const struct UI_WORLD_PANEL_CONFIG* config, const void* plugin_config);
// True while this XR hand (E_XR_HAND), with a controller or without, points at a panel: its trigger, pinch and thumbstick belong to the UI, and the game should ignore them.
YAPI b8 ui_host_xr_hand_on_panel(u32 hand);

// Lets a plugin draw with a texture of the engine, such as a font atlas. The map must have its
// resources acquired, and outlive its use.
// The texture system loads image files with their bottom row first: draw those with the image_uv (0, 1, 1, -1).
YAPI UI_TEXTURE ui_texture_from_map(struct TEXTURE_MAP* map);
YAPI struct TEXTURE_MAP* ui_texture_map_get(UI_TEXTURE texture);
