#pragma once

#include <defines.h>
#include <application_types.h>
#include <math/math_types.h>
#include <systems/camera_system.h>

// TODO: temp
#include <core/clock.h>
#include <input/keymap.h>
#include <renderer/render_scene.h>

#include "debug_console.h"
#include "physics_demo.h"
#ifdef YUI_YWMAA
#include "game_editor_mockup.h"
#include "game_level_builder.h"
#endif
#include "game_touch_controls.h"
#include "game_actions.h"
#include "editor_memory_overlay.h"
#include "panel_profiler.h"
#include "game_panels.h"
#include "game_world.h"
#include "game_system.h"
#ifdef YUI_YWMAA
#include <ui/ui_color_picker.h>
#include "game_density.h"
#include "game_gestures.h"
#include "game_notes.h"
#include "game_widgets.h"
#endif

typedef struct TESTBED_GAME_STATE {
    f32 delta_time;
    Camera* world_camera;

    u16 width, height;

    Frustum camera_frustum;

    native_clock update_clock;
    native_clock render_clock;
    f64 last_update_elapsed;

    // TODO: temp
    struct RENDER_SCENE* scene;

    GAME_WORLD world;

    char hud_text[2048];

    DEBUG_CONSOLE_STATE debug_console;

    TOUCH_CONTROLS_STATE touch_controls;

    PLATFORM_WINDOW second_window;  // game_windows.c

    // The unique identifier of the currently hovered-over object.
    u32 hovered_object_id;

    KEYMAP global_keymap;
    KEYMAP testbed_keymap;
    KEYMAP windows_keymap;
    KEYMAP console_keymap;
    GAME_ACTIONS actions;

    u64 alloc_count;
    u64 prev_alloc_count;

    // UI system demo (game_ui.c).
    u32 ui_apply_count;
    char ui_file_name[256];  // of the first file dropped on the box for them
    u32 ui_file_count;
    b8 ui_stress_test;
    char ui_name[64];        // the settings panel's text field
    u32 ui_name_submits;
    i32 ui_tab;
    b8 ui_checkbox_val;
    f32 ui_slider_val;
    i32 ui_dropdown_idx;
    b8 ui_tree_root_open;
    b8 ui_tree_child_open;
    b8 ui_color_picker_open;
    Vector2 ui_color_picker_pos;
    Color ui_demo_color;
#ifdef YUI_YWMAA
    UI_COLOR_PICKER_STATE ui_color_picker;
    GAME_NOTES_STATE notes;
    GAME_WIDGETS_STATE widgets;
    GAME_GESTURES_STATE gestures;
    GAME_DENSITY_STATE density;
    EDITOR_MOCKUP_STATE editor_mockup;
    LEVEL_BUILDER_STATE level_builder;
#endif
    GAME_SYSTEM_STATE system;
    GAME_PANELS_STATE panels;
    EDITOR_MEMORY_OVERLAY_STATE memory_overlay;
    PANEL_PROFILER_STATE profiler_overlay;
    PHYSICS_DEMO physics_demo;
#ifdef YEDITOR
    struct EDITOR* editor;  // game_editor.c
    KEYMAP editor_keymap;
    b8 editor_open;
#endif
    b8 imgui_demo_open;
    b8 ui_dark_theme;
    b8 ui_right_to_left;    // the settings
    b8 ui_settings_hidden;  // all but their title
    b8 ui_state_initialized;
    f32 sun_azimuth_deg;
    f32 sun_elevation_deg;
    b8 sun_auto_rotate;
    // TODO: end temp
} TESTBED_GAME_STATE;

typedef struct TESTBED_APPLICATION_FRAME_DATA {
    i32 dummy;
} TESTBED_APPLICATION_FRAME_DATA;
