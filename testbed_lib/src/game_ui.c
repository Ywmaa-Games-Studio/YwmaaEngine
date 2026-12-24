#include "game_ui.h"
#include "game_state.h"

#include <core/ystring.h>
#include <core/engine.h>
#include <core/event.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <platform/platform_file_drop.h>
#include <systems/job_system.h>
#include <math/ymath.h>
#include <renderer/renderer_frontend.h>
#include <renderer/render_scene.h>
#include <ui/gui.h>
#include <ui/ui_host.h>
#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#include <ui/ui_draw.h>
#include <ui/ui_widgets.h>
#include "game_editor_mockup.h"
#endif
#ifdef YUI_IMGUI
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <imgui_ui_plugin_main.h>
#endif

static const char* gpu_type_short_label(E_RHI_GPU_TYPE type) {
    switch (type) {
        case RHI_GPU_TYPE_INTEGRATED: return "Integrated";
        case RHI_GPU_TYPE_DISCRETE: return "Discrete";
        case RHI_GPU_TYPE_VIRTUAL: return "Virtual";
        case RHI_GPU_TYPE_CPU: return "CPU";
        default: return "Unknown";
    }
}

// Built with the common widgets only, so it works in any UI.
void game_graphics_settings_build(TESTBED_GAME_STATE* state) {
    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    b8 changed = false;

#ifndef YPLATFORM_WEB
    gui_label("Renderer backend (B: swap, R: rebuild)");
    if (engine_renderer_backend_swap_supported()) {
        const char* backend_names[2] = {"Vulkan", "WebGPU"};
        E_RENDERER_BACKEND_API cur_api = renderer_get_backend_api();
        i32 backend_idx = (cur_api == RENDERER_BACKEND_API_WEBGPU) ? 1 : 0;
        if (gui_dropdown("##gfx_backend", &backend_idx, backend_names, 2)) {
            E_RENDERER_BACKEND_API target_api = (backend_idx == 1)
                ? RENDERER_BACKEND_API_WEBGPU
                : RENDERER_BACKEND_API_VULKAN;
            if (target_api != cur_api) {
                engine_renderer_backend_swap_request(target_api);
            }
        }
    } else {
        gui_label("Backend: Vulkan (locked for XR)");
    }
#endif
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    char gpu_label[192];
    string_format(
        gpu_label,
        "GPU: %s (%s)",
        (caps && caps->device_name[0]) ? caps->device_name : "Unknown",
        gpu_type_short_label(caps ? caps->device_type : RHI_GPU_TYPE_UNKNOWN));
    gui_label(gpu_label);
#ifndef YPLATFORM_WEB
    if (engine_renderer_backend_swap_supported()) {
        gui_label((caps && caps->hardware_gpu_count == 1)
            ? "GPU power preference (1 GPU detected)"
            : "GPU power preference");
        const char* gpu_pref_names[2] = {"High Performance", "Low Power"};
        E_RHI_GPU_PREFERENCE cur_pref = engine_gpu_preference_get();
        i32 pref_idx = (cur_pref == RHI_GPU_PREFERENCE_LOW_POWER) ? 1 : 0;
        if (gui_dropdown("##gfx_gpu_pref", &pref_idx, gpu_pref_names, 2)) {
            E_RHI_GPU_PREFERENCE target_pref = (pref_idx == 1)
                ? RHI_GPU_PREFERENCE_LOW_POWER
                : RHI_GPU_PREFERENCE_HIGH_PERFORMANCE;
            if (target_pref != cur_pref) {
                engine_gpu_preference_set(target_pref);
                engine_renderer_rebuild_request();
            }
        }
        gui_tooltip("Switch between High Performance (discrete GPU) and Low Power (integrated GPU) on Vulkan/WebGPU and rebuild renderer");
    }
    gui_row_begin();
    if (gui_button("Rebuild (R)##gfx_rebuild")) {
        engine_renderer_rebuild_request();
    }
    gui_tooltip("Tear down and rebuild the active renderer backend mid-game");
    if (gui_button("Test rebuild 10x##gfx_rebuild_10")) {
        engine_renderer_rebuild_test_request(10);
    }
    gui_tooltip("Run 10 consecutive mid-game renderer rebuilds and report leaks");
    gui_row_end();
    u32 rb_count = 0, rb_fail = 0;
    u64 rb_leaked = 0;
    if (engine_renderer_last_rebuild_status(&rb_count, &rb_fail, &rb_leaked)) {
        char rb_label[96];
        string_format(
            rb_label,
            "Last rebuild: %ux %s (%llu B leaked)",
            rb_count,
            rb_fail == 0 ? "OK" : "FAIL",
            (unsigned long long)rb_leaked);
        gui_label(rb_label);
    }
#endif

    if (gui_checkbox("Directional shadows", &gfx.shadows_enabled)) {
        changed = true;
    }
    gui_tooltip("Toggle 4-cascade 2048x2048 PCF shadow atlas pass");

    if (gui_checkbox("Debug shadow cascades", &gfx.debug_shadow_cascades)) {
        changed = true;
    }
    gui_tooltip("Tint shadow cascades (green, blue, yellow, red)");

    char sun_az_label[64];
    string_format(sun_az_label, "Sun azimuth: %.0f deg", state->sun_azimuth_deg);
    gui_label(sun_az_label);
    gui_slider("##gfx_sun_azimuth", &state->sun_azimuth_deg, 0.0f, 360.0f);

    char sun_el_label[64];
    string_format(sun_el_label, "Sun elevation: %.0f deg", state->sun_elevation_deg);
    gui_label(sun_el_label);
    gui_slider("##gfx_sun_elevation", &state->sun_elevation_deg, 5.0f, 88.0f);

    gui_checkbox("Auto-rotate sun", &state->sun_auto_rotate);
    gui_tooltip("Continuously orbit the directional sun light");

    if (gui_checkbox("HDR bloom", &gfx.bloom_enabled)) {
        changed = true;
    }
    gui_tooltip("Toggle the glow around bright parts of the picture");

    if (gui_checkbox("PBR shading (Cook-Torrance)", &gfx.pbr_enabled)) {
        changed = true;
    }
    gui_tooltip("Toggle metallic-roughness Cook-Torrance PBR vs Blinn-Phong");

    if (gui_checkbox("Image-based lighting (IBL)", &gfx.ibl_enabled)) {
        changed = true;
    }
    gui_tooltip("Toggle skybox-driven diffuse irradiance and specular reflections");

    gui_label("Culling");
    const char* cull_modes[4] = {"Automatic", "CPU", "GPU", "GPU + Hi-Z"};
    i32 cull_idx = gfx.culling_auto ? 0 : (!gfx.gpu_culling_enabled ? 1 : (gfx.hiz_occlusion_enabled ? 3 : 2));
    if (gui_dropdown("##gfx_culling", &cull_idx, cull_modes, 4)) {
        gfx.culling_auto = cull_idx <= 0;
        gfx.gpu_culling_enabled = cull_idx >= 2;
        gfx.hiz_occlusion_enabled = cull_idx == 3;
        changed = true;
    }
    gui_tooltip("Automatic picks from the loaded scene. GPU culls in a compute shader. Hi-Z also skips objects hidden behind others");
    if (gfx.culling_auto) {
        SCENE_ANALYSIS scene = renderer_scene_analysis_get();
        char cull_label[96];
        string_format(
            cull_label,
            "Using %s for %u objects",
            gfx.gpu_culling_enabled ? "GPU + Hi-Z" : "CPU",
            scene.geometry_count + gfx.cube_stress_count);
        gui_label(cull_label);
    }

    if (gui_checkbox("Bindless Multi-Draw Indirect (Vulkan)", &gfx.bindless_mdi_enabled)) {
        changed = true;
    }
    gui_tooltip("Render all opaque world meshes in a single indirect draw call using bindless textures");

    gui_label("Cube stress scene (1 draw)");
    const char* cube_labels[5] = {"Off", "10,000", "100,000", "500,000", "1,000,000"};
    const u32 cube_counts[5] = {0u, 10000u, 100000u, 500000u, 1000000u};
    i32 cube_idx = 0;
    for (i32 k = 0; k < 5; ++k) {
        if (gfx.cube_stress_count == cube_counts[k]) {
            cube_idx = k;
            break;
        }
    }
    if (gui_dropdown("##gfx_cube_stress", &cube_idx, cube_labels, 5)) {
        gfx.cube_stress_count = cube_counts[(cube_idx >= 0 && cube_idx < 5) ? cube_idx : 0];
        changed = true;
    }
    gui_tooltip("GPU-driven instanced 3D cube lattice — toggle GPU frustum culling to benchmark CPU vs Compute");

    char ibl_label[64];
    string_format(ibl_label, "IBL intensity: %.2f", gfx.ibl_intensity);
    gui_label(ibl_label);
    if (gui_slider("##gfx_ibl_intensity", &gfx.ibl_intensity, 0.0f, 2.0f)) {
        changed = true;
    }

    gui_label("Tone mapping");
    const char* tm_modes[3] = {"ACES Filmic", "Reinhard", "Off (Passthrough)"};
    i32 tm_idx = gfx.tonemap_mode <= 2 ? (i32)gfx.tonemap_mode : 0;
    if (gui_dropdown("##tonemap_mode", &tm_idx, tm_modes, 3)) {
        gfx.tonemap_mode = (u32)(tm_idx >= 0 ? tm_idx : 0);
        changed = true;
    }

    char exp_label[64];
    string_format(exp_label, "Exposure: %.2f", gfx.tonemap_exposure);
    gui_label(exp_label);
    if (gui_slider("##gfx_exposure", &gfx.tonemap_exposure, 0.2f, 3.0f)) {
        changed = true;
    }

    char bi_label[64];
    string_format(bi_label, "Bloom intensity: %.2f", gfx.bloom_intensity);
    gui_label(bi_label);
    if (gui_slider("##gfx_bloom_intensity", &gfx.bloom_intensity, 0.0f, 1.5f)) {
        changed = true;
    }

    char bt_label[64];
    string_format(bt_label, "Bloom threshold: %.2f", gfx.bloom_threshold);
    gui_label(bt_label);
    if (gui_slider("##gfx_bloom_threshold", &gfx.bloom_threshold, 0.2f, 2.5f)) {
        changed = true;
    }

    if (gui_button("Reset defaults##gfx_reset")) {
        gfx = renderer_graphics_settings_default();
        state->sun_azimuth_deg = 45.0f;
        state->sun_elevation_deg = 35.264f;
        state->sun_auto_rotate = false;
        changed = true;
    }

    if (changed) {
        renderer_graphics_settings_set(&gfx);
    }
}

#ifdef YUI_YWMAA
// 1,000 solid boxes in one floating panel: they should draw in a handful of batches.
static void stress_test_build(void) {
    // Always engine-drawn, also on web, next to the HTML settings panel.
    UI_BOX* panel = ui_panel_begin("stress_test", &(UI_PANEL_CONFIG){.backend = UI_BACKEND_RENDERED});
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{480.0f, 24.0f}}};
    panel->layout.gap = 2.0f;
    for (u32 row = 0; row < 25; ++row) {
        UI_BOX* line = ui_box_begin(0, 0);
        line->layout.axis = UI_AXIS_X;
        line->layout.gap = 2.0f;
        for (u32 column = 0; column < 40; ++column) {
            UI_BOX* cell = ui_box_make(0, 0);
            cell->size[UI_AXIS_X] = UI_FIXED(8);
            cell->size[UI_AXIS_Y] = UI_FIXED(8);
            cell->style.corner_radius = 2.0f;
            cell->style.background = (Color){{{(f32)column / 40.0f, (f32)row / 25.0f, 0.8f, 1.0f}}};
        }
        ui_box_end();
    }
    ui_panel_end();
}

static void hud_build(TESTBED_GAME_STATE* state) {
    f32 height = state->height / ui_system_scale_get();
    // Not in ui_overlay_begin: windows and panels should cover it.
    UI_BOX* hud = ui_box_begin("hud", UI_BOX_FLAG_FLOATING);
    hud->layout.float_offset = (Vector2){{{20.0f, height - 104.0f}}};
    UI_BOX* status = ui_label(state->hud_text);
    status->aria = UI_ARIA_HIDDEN;  // it changes all the time
    status->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    ui_box_end();
}

// Files dragged from a file manager onto the window.
static void dropped_files_build(void) {
    char text[512];
    f32 x, y;
    if (platform_file_drag_get(&x, &y)) {
        string_format(text, "Files at %.0f, %.0f: let go to drop them", x, y);
        ui_label(text);
        return;
    }
    const u32 count = platform_dropped_file_count();
    if (!count) return;
    string_format(text, "%u dropped:", count);
    ui_label(text);
    for (u32 i = 0; i < count && i < 3; ++i) {
        const char* path = platform_dropped_file_get(i);
        FILE_HANDLE file;
        u64 size = 0;
        if (filesystem_open(path, FILE_MODE_READ, true, &file)) {
            filesystem_size(&file, &size);
            filesystem_close(&file);
        }
        string_format(text, "%.400s (%llu bytes)", path, (unsigned long long)size);
        ui_push_id_u64(i);
        ui_paragraph(text);
        ui_pop_id();
    }
}

static void settings_panel_build(TESTBED_GAME_STATE* state) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{24.0f, 24.0f}}};
    panel->size[UI_AXIS_X] = UI_FIXED(440);
    ui_scroll_to_fit(panel);

    UI_BOX* header = ui_row_begin("header");
    header->layout.cross_align = UI_ALIGN_CENTER;
    ui_image("logo", ui_system_image_get("ywmaastudioicon.png", 48.0f), "assets/textures/ywmaastudioicon.png", 48.0f, 48.0f);
    UI_BOX* title = ui_label("Settings");
    title->style.font_size = 26.0f;
    ui_row_end();

    // Same as the L/U keys. Loading runs in the background, so the scene counts as loaded right away.
    b8 scene_loaded = render_scene_is_world_loaded(state->scene);
    b8 scene_loading = scene_loaded && !job_system_is_idle();
    ui_row_begin("scene_row");
    if (scene_loading) {
        ui_label("Loading scene...");
    } else if (ui_button(scene_loaded ? "Unload scene##scene" : "Load scene##scene")) {
        event_fire(scene_loaded ? EVENT_CODE_DEBUG2 : EVENT_CODE_DEBUG1, 0, (EVENT_CONTEXT){0});
    }
    if (ui_button(state->panels.open ? "Hide world panels##panels" : "World panels##panels")) state->panels.open = !state->panels.open;
    ui_row_end();

    const char* tabs[4] = {"General", "Graphics", "Widgets", "Tree"};
    ui_tabs("settings_tabs", &state->ui_tab, tabs, 4);

    if (state->ui_tab == 0) {
        ui_paragraph("This panel is laid out by the engine's UI system: boxes, rows and columns, "
                     "with text that wraps to the panel's width.");
        ui_paragraph("\xD9\x87\xD8\xB0\xD8\xA7 \xD9\x86\xD8\xB5 \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A \xD9\x8A\xD9\x84\xD8\xAA\xD9\x81 "
                     "\xD8\xAD\xD8\xB3\xD8\xA8 \xD8\xB9\xD8\xB1\xD8\xB6 \xD8\xA7\xD9\x84\xD9\x84\xD9\x88\xD8\xAD\xD8\xA9 "
                     "\xD9\x88\xD9\x8A\xD8\xA8\xD8\xAF\xD8\xA3 \xD9\x85\xD9\x86 \xD8\xA7\xD9\x84\xD9\x8A\xD9\x85\xD9\x8A\xD9\x86.");
        ui_paragraph("Mixed: the UI \xD9\x8A\xD8\xAF\xD8\xB9\xD9\x85 \xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9 "
                     "and English \xD9\x81\xD9\x8A \xD9\x86\xD9\x81\xD8\xB3 \xD8\xA7\xD9\x84\xD8\xB3\xD8\xB7\xD8\xB1 2026.");

        if (state->touch_controls.visible && !input_xr_active()) {
            ui_paragraph("Outside the panel, drag on the left half of the screen to move and on the right half to look.");
        }

        ui_label("Name");
        if (ui_text_input("name", state->ui_name, sizeof(state->ui_name)) & UI_TEXT_INPUT_SUBMITTED) {
            state->ui_name_submits++;
        }
        if (state->ui_name[0]) {
            char greeting[128];
            string_format(greeting, "Hello, %s! (Enter pressed %u times)", state->ui_name, state->ui_name_submits);
            ui_paragraph(greeting);
        }

        dropped_files_build();

        if (ui_checkbox("Dark theme", &state->ui_dark_theme)) {
            UI_THEME theme = state->ui_dark_theme ? ui_theme_default_dark() : ui_theme_default_light();
            ui_theme_set(&theme);
        }

        ui_row_begin("buttons");
        if (ui_button("Apply")) {
            state->ui_apply_count++;
        }
        ui_tooltip("Increment apply counter");
        if (ui_button(state->ui_stress_test ? "Hide stress test##stress" : "Stress test##stress")) {
            state->ui_stress_test = !state->ui_stress_test;
        }
        if (ui_button(state->notes.open ? "Hide notes##notes" : "Notes##notes")) {
            state->notes.open = !state->notes.open;
        }
        if (ui_button(state->gestures.open ? "Hide gestures##gestures" : "Gestures##gestures")) {
            state->gestures.open = !state->gestures.open;
        }
        ui_row_end();

        ui_row_begin("buttons_tools");
        if (ui_button(state->ui_window_open ? "Hide window##win" : "Window##win")) {
            state->ui_window_open = !state->ui_window_open;
        }
        if (ui_button(state->editor_mockup.open ? "Hide editor##ed" : "Editor mockup##ed")) {
            state->editor_mockup.open = !state->editor_mockup.open;
        }
        if (ui_button(state->ui_color_picker_open ? "Hide color##cp" : "Color picker##cp")) {
            state->ui_color_picker_open = !state->ui_color_picker_open;
        }
        ui_row_end();
    } else if (state->ui_tab == 1) {
        gui_target_push("ywmaa_ui");
        game_graphics_settings_build(state);
        gui_target_pop();
    } else if (state->ui_tab == 2) {
        if (ui_button(state->widgets.open ? "Hide more widgets##widgets" : "More widgets##widgets")) state->widgets.open = !state->widgets.open;
        ui_checkbox("Enable feature", &state->ui_checkbox_val);
        ui_tooltip("Toggle this option on or off");

        char slider_label[64];
        string_format(slider_label, "Volume: %.2f", state->ui_slider_val);
        ui_label(slider_label);
        ui_slider("volume", &state->ui_slider_val, 0.0f, 1.0f);

        ui_label("Quality");
        const char* qualities[3] = {"Low", "Medium", "High"};
        ui_dropdown("quality", &state->ui_dropdown_idx, qualities, 3);

        ui_label("Virtualised list (1,000 items)");
        UI_VLIST_RANGE range = ui_vlist_begin("demo_vlist", 1000, 22.0f, 120.0f);
        for (u32 i = range.first; i < range.last; ++i) {
            ui_push_id_u64(i);
            char row_buf[48];
            string_format(row_buf, "Item #%u", i);
            UI_BOX* row = ui_label(row_buf);
            if (row) row->size[UI_AXIS_Y] = UI_FIXED(22.0f);
            ui_pop_id();
        }
        ui_vlist_end();
    } else {
        if (ui_tree_item_begin("Scene Root", &state->ui_tree_root_open, false)) {
            if (ui_tree_item_begin("Lighting", &state->ui_tree_child_open, false)) {
                ui_tree_item_begin("Directional Light", 0, true);
                ui_tree_item_begin("Point Light 1", 0, true);
                ui_tree_item_end();
            }
            ui_tree_item_begin("Camera", 0, true);
            ui_tree_item_begin("Sponza Mesh", 0, true);
            ui_tree_item_end();
        }
    }

    char status[128];
    const UI_DRAW_LIST* list = ui_system_draw_list_get();
    string_format(status, "Applied %u times. Last frame: %u quads in %u draws.", state->ui_apply_count, list ? list->quad_count : 0, list ? list->batch_count : 0);
    ui_paragraph(status);
    ui_panel_end();

    if (state->ui_window_open) {
        Vector2 win_size = {{{280.0f, 0.0f}}};
        if (ui_window_begin("Inspector", &state->ui_window_pos, &win_size, &state->ui_window_open)) {
            ui_label("Draggable window");
            char vol[64];
            string_format(vol, "Gain: %.2f", state->ui_slider_val);
            ui_label(vol);
            ui_slider("win_volume", &state->ui_slider_val, 0.0f, 1.0f);
            ui_window_end();
        }
    }

    game_notes_build(&state->notes);
    game_widgets_build(&state->widgets);
    game_gestures_build(&state->gestures, state->delta_time);

    if (state->ui_color_picker_open) {
        ui_color_picker_window("Color Picker##settings_cp", &state->ui_color_picker_pos, &state->ui_color_picker_open, &state->ui_demo_color, &state->ui_color_picker, true);
    }

    if (state->ui_stress_test) {
        stress_test_build();
    }

    if (state->editor_mockup.open) {
        game_editor_mockup_build(&state->editor_mockup);
    }
}
#endif  // YUI_YWMAA

#ifdef YUI_IMGUI
// The same settings in a Dear ImGui window, with some of its own widgets in the middle.
static void imgui_window_build(TESTBED_GAME_STATE* state) {
    gui_target_push("imgui_ui");
    GUI_WINDOW_CONFIG window = {.position = {{{800.0f, 60.0f}}}, .size = {{{420.0f, 560.0f}}}};
    if (gui_window_begin("Graphics (Dear ImGui)", &window, 0)) {
        gui_checkbox("Dear ImGui demo window", &state->imgui_demo_open);
        igSeparatorText("Graphics");
        game_graphics_settings_build(state);
    }
    gui_window_end();
    if (state->imgui_demo_open) igShowDemoWindow(&state->imgui_demo_open);
    gui_target_pop();
}
#endif

// The Back button (View, Create or Select) switches gamepads between the camera and the UIs.
static void gamepad_focus_update(void) {
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (input_is_gamepad_button_just_pressed(i, GAMEPAD_BUTTON_BACK)) ui_host_nav_next();
    }
}

void game_sun_apply(TESTBED_GAME_STATE* state) {
    if (state->scene) {
        f32 az = deg_to_rad(state->sun_azimuth_deg);
        f32 el = deg_to_rad(state->sun_elevation_deg);
        f32 cos_el = ycos(el);
        Vector4 dir = (Vector4){{{
            -cos_el * ycos(az),
            -ysin(el),
            -cos_el * ysin(az),
            0.0f
        }}};
        render_scene_directional_light_direction_set(state->scene, dir);
    }
}

void game_ui_build(TESTBED_GAME_STATE* state) {
    gamepad_focus_update();
    if (!state->ui_state_initialized) {
        state->ui_slider_val = 0.5f;
        state->ui_dropdown_idx = 1;
        state->ui_tree_root_open = true;
        state->ui_dark_theme = true;
        state->ui_window_pos = (Vector2){{{500.0f, 120.0f}}};
        state->ui_color_picker_pos = (Vector2){{{520.0f, 100.0f}}};
#ifdef YUI_YWMAA
        state->ui_demo_color = (Color){{{0.36f, 0.68f, 1.0f, 1.0f}}};
        ui_color_picker_init(&state->ui_color_picker, state->ui_demo_color);
#endif
        state->sun_azimuth_deg = 45.0f;
        state->sun_elevation_deg = 35.264f;
        state->sun_auto_rotate = false;
        state->ui_state_initialized = true;
    }

    if (state->sun_auto_rotate) {
        state->sun_azimuth_deg += state->delta_time * 15.0f;
        while (state->sun_azimuth_deg >= 360.0f) {
            state->sun_azimuth_deg -= 360.0f;
        }
    }
    game_sun_apply(state);

#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
    // In a headset the windows of the screen would cover the panels in the world.
    b8 windows_shown = !(input_xr_active() && state->panels.open);
#endif
#ifdef YUI_YWMAA
    // Built in, but --ui= may have left it out.
    if (windows_shown && ui_host_plugin_get("ywmaa_ui")) {
        hud_build(state);
        settings_panel_build(state);
    }
#endif
#ifdef YUI_IMGUI
    if (windows_shown && imgui_ui_running()) imgui_window_build(state);
#endif
    game_panels_build(state);
#if !defined(YUI_YWMAA) && !defined(YUI_IMGUI)
    game_graphics_settings_build(state);  // builds nothing, and shows that gui_* needs no UI
#endif
}
