#pragma once

#include <defines.h>
#include <application_types.h>
#include <math/math_types.h>
#include <systems/camera_system.h>

// TODO: temp
#include <resources/skybox.h>
#include <resources/ui_text.h>
#include <core/clock.h>
#include <input/keymap.h>
#include <systems/light_system.h>
#include <resources/simple_scene.h>

#include "debug_console.h"
#include "game_editor_mockup.h"
#include "game_touch_controls.h"
#include <ui/ui_color_picker.h>

typedef struct TESTBED_GAME_STATE {
    f32 delta_time;
    Camera* world_camera;

    u16 width, height;

    Frustum camera_frustum;

    native_clock update_clock;
    native_clock render_clock;
    f64 last_update_elapsed;

    // TODO: temp
    SIMPLE_SCENE main_scene;
    b8 main_scene_unload_triggered;

    Mesh meshes[10];

    POINT_LIGHT* p_light_1;

    Mesh ui_meshes[10];
    UI_TEXT test_text;
    UI_TEXT test_sys_text;

    DEBUG_CONSOLE_STATE debug_console;

    TOUCH_CONTROLS_STATE touch_controls;

    // The unique identifier of the currently hovered-over object.
    u32 hovered_object_id;

    KEYMAP console_keymap;

    u64 alloc_count;
    u64 prev_alloc_count;

    // UI system demo (game_ui.c).
    u32 ui_apply_count;
    b8 ui_stress_test;
    char ui_name[64];        // the settings panel's text field
    u32 ui_name_submits;
    i32 ui_tab;
    b8 ui_checkbox_val;
    f32 ui_slider_val;
    i32 ui_dropdown_idx;
    b8 ui_tree_root_open;
    b8 ui_tree_child_open;
    b8 ui_window_open;
    Vector2 ui_window_pos;
    b8 ui_color_picker_open;
    Vector2 ui_color_picker_pos;
    Color ui_demo_color;
    UI_COLOR_PICKER_STATE ui_color_picker;
    b8 ui_dark_theme;
    b8 ui_state_initialized;
    f32 sun_azimuth_deg;
    f32 sun_elevation_deg;
    b8 sun_auto_rotate;
    EDITOR_MOCKUP_STATE editor_mockup;
    // TODO: end temp
} TESTBED_GAME_STATE;

typedef struct TESTBED_APPLICATION_FRAME_DATA {
    i32 dummy;
} TESTBED_APPLICATION_FRAME_DATA;
