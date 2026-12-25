#include "game_panels.h"
#include "game_state.h"
#include "game_ui.h"

#include <core/language.h>
#include <core/ystring.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <systems/ui_host_system.h>
#include <ui/gui.h>
#include <ui/ui_world_panel.h>
#ifdef YUI_YWMAA
#include <ui/ui_widgets.h>
#endif
#ifdef YUI_IMGUI
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#endif

#define PANEL_WIDTH 1.1f
#define PANEL_PIXELS 1024
#define PANEL_SCALE 2.0f

#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
// In front of the camera, turned towards it. angle: to the right, in radians.
static void panel_place(UI_WORLD_PANEL* panel, Camera* camera, f32 angle, f32 distance) {
    Vector3 forward = camera_forward(camera);
    f32 yaw = yatan2(-forward.x, -forward.z) - angle;  // 0 looks along -Z
    Vector3 position = camera_position_get(camera);
    position.x -= ysin(yaw) * distance;
    position.z -= ycos(yaw) * distance;
    Quaternion turn = {{{0.0f, ysin(yaw * 0.5f), 0.0f, ycos(yaw * 0.5f)}}};
    ui_world_panel_place(panel, position, turn);
}
#endif

#ifdef YUI_YWMAA
// What this side of the player is, and where the index finger of a tracked hand is.
static void hand_row_build(E_XR_HAND side) {
    INPUT_XR_CONTROLLER controller;
    INPUT_XR_HAND hand;
    input_get_xr_controller(side, &controller);
    char text[96];
    const char* name = side == XR_HAND_LEFT ? "Left" : "Right";
    if (input_get_xr_hand(side, &hand)) {
        const Vector3 tip = hand.joints[XR_JOINT_INDEX_TIP].position;
        string_format(text, "%s: hand, pinch %.1f, fingertip %.2f %.2f %.2f", name, hand.pinch[XR_FINGER_INDEX], tip.x, tip.y, tip.z);
    } else {
        string_format(text, "%s: %s", name, controller.active ? "controller" : "not tracked");
    }
    ui_label(text);
}

static void ywmaa_panel_build(TESTBED_GAME_STATE* state) {
    GAME_PANELS_STATE* panels = &state->panels;
    UI_BOX* box = ui_panel_begin("World panel", 0);
    if (box) {
        box->size[UI_AXIS_X] = UI_FIXED(PANEL_PIXELS / PANEL_SCALE);
        box->size[UI_AXIS_Y] = UI_FIXED(PANEL_PIXELS / PANEL_SCALE);
    }
    ui_label("A panel in the world");
    const char* tabs[3] = {"Widgets", "Graphics", "List"};
    ui_tabs("panel_tabs", &panels->tab, tabs, 3);
    if (panels->tab == 0) {
        ui_scroll_begin("panel_widgets", 380.0f);
        if (input_xr_active()) ui_switch("OpenXR layers", &panels->xr_layer);
        ui_paragraph("The same widgets as on the screen. A controller points with a ray, presses with the trigger and scrolls with the thumbstick. A hand presses by pinching, and scrolls by pinching and moving.");
        char label[64];
        string_format(label, "Amount: %.2f", panels->amount);
        ui_label(label);
        ui_slider("panel_amount", &panels->amount, 0.0f, 1.0f);
        ui_switch("An option", &panels->option);
        for (u32 hand = 0; hand < XR_HAND_COUNT && input_xr_active(); ++hand) hand_row_build((E_XR_HAND)hand);
        ui_text_input("panel_text", panels->text, sizeof(panels->text));
        ui_row_begin("panel_buttons");
        if (ui_button("Click")) panels->clicks++;
        ui_tooltip("A tooltip in the panel");
        if (ui_button("Close")) panels->open = false;
        ui_row_end();
        string_format(label, "Clicked %u times", panels->clicks);
        ui_label(label);
        ui_scroll_end();
    } else if (panels->tab == 1) {
        ui_scroll_begin("panel_graphics", 380.0f);
        game_graphics_settings_build(state);
        ui_scroll_end();
    } else {
        UI_VLIST_RANGE range = ui_vlist_begin("panel_list", 1000, 26.0f, 380.0f);
        for (u32 i = range.first; i < range.last; ++i) {
            char label[32];
            string_format(label, "Row %u", i);
            UI_BOX* row = ui_label(label);
            if (row) row->size[UI_AXIS_Y] = UI_FIXED(26.0f);
        }
        ui_vlist_end();
    }
    ui_panel_end();
}
#endif

#ifdef YUI_IMGUI
static void imgui_panel_build(TESTBED_GAME_STATE* state) {
    GAME_PANELS_STATE* panels = &state->panels;
    igSetNextWindowPos((ImVec2){0.0f, 0.0f}, ImGuiCond_Always, (ImVec2){0.0f, 0.0f});
    igSetNextWindowSize(igGetIO_Nil()->DisplaySize, ImGuiCond_Always);
    if (igBegin("Dear ImGui in the world", 0, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
        gui_slider("Amount", &panels->amount, 0.0f, 1.0f);
        gui_checkbox("An option", &panels->option);
        if (input_xr_active()) gui_checkbox("OpenXR layers", &panels->xr_layer);
        igColorEdit4("Color", state->ui_demo_color.elements, 0);
        igSeparatorText("Graphics");
        language_push("en");  // like the window
        game_graphics_settings_build(state);
        language_pop();
    }
    igEnd();
}
#endif

void game_panels_build(TESTBED_GAME_STATE* state) {
#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
    GAME_PANELS_STATE* panels = &state->panels;
    if (!panels->initialized) {
        panels->initialized = true;
        panels->amount = 0.5f;
        string_copy(panels->text, "Type here");
    }
    if (input_xr_active() && !panels->xr_shown) panels->open = panels->xr_shown = true;
    if (!panels->open) {
        if (panels->ywmaa) ui_world_panel_destroy(panels->ywmaa);
        if (panels->imgui) ui_world_panel_destroy(panels->imgui);
        panels->ywmaa = panels->imgui = 0;
        return;
    }
    UI_WORLD_PANEL_CONFIG config = {.width = PANEL_PIXELS, .height = PANEL_PIXELS, .scale = PANEL_SCALE, .world_width = PANEL_WIDTH};
#ifdef YUI_YWMAA
    if (!panels->ywmaa && ui_host_plugin_get("ywmaa_ui")) {
        panels->ywmaa = ui_host_panel_load("ywmaa_ui", &config, 0);
        panels->place = true;
    }
#endif
#ifdef YUI_IMGUI
    if (!panels->imgui && ui_host_plugin_get("imgui_ui")) {
        panels->imgui = ui_host_panel_load("imgui_ui", &config, 0);
        panels->place = true;
    }
#endif
    if (panels->place) {
        // On a screen, further away and next to the settings.
        b8 xr = input_xr_active();
        panel_place(panels->ywmaa, state->world_camera, xr ? -0.38f : 0.08f, xr ? 1.6f : 2.6f);
        panel_place(panels->imgui, state->world_camera, xr ? 0.38f : 0.51f, xr ? 1.6f : 2.6f);
        panels->place = false;
    }
    ui_world_panel_xr_layer_set(panels->ywmaa, panels->xr_layer);
    ui_world_panel_xr_layer_set(panels->imgui, panels->xr_layer);
#ifdef YUI_YWMAA
    if (ui_world_panel_begin(panels->ywmaa)) {
        ywmaa_panel_build(state);
        ui_world_panel_end(panels->ywmaa);
    }
#endif
#ifdef YUI_IMGUI
    if (ui_world_panel_begin(panels->imgui)) {
        imgui_panel_build(state);
        ui_world_panel_end(panels->imgui);
    }
#endif
#endif
}
