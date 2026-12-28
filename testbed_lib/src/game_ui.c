#include "game_ui.h"
#include "editor_memory_overlay.h"
#include "game_state.h"

#include <core/language.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <core/engine.h>
#include <core/event.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <platform/platform_file_drop.h>
#include <systems/job_system.h>
#include <systems/performance_overlay.h>
#include <math/ymath.h>
#include <renderer/renderer_frontend.h>
#include <renderer/render_scene.h>
#include <ui/gui.h>
#include <ui/ui_host.h>
#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#include <ui/ui_draw.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include "game_editor.h"
#include "game_editor_mockup.h"
#endif
#ifdef YUI_IMGUI
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <imgui_ui_plugin_main.h>
#endif

static const char* gpu_type_short_label(E_RHI_GPU_TYPE type) {
    switch (type) {
        case RHI_GPU_TYPE_INTEGRATED: return text_get("renderer.integrated");
        case RHI_GPU_TYPE_DISCRETE: return text_get("renderer.discrete");
        case RHI_GPU_TYPE_VIRTUAL: return text_get("renderer.virtual");
        case RHI_GPU_TYPE_CPU: return text_get("renderer.cpu");
        default: return text_get("renderer.unknown");
    }
}

//START Graphics settings
// Built with the common widgets only, so they work in any UI. Each section returns true if it changed gfx.
static b8 graphics_renderer_build(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx) {
    (void)state;
    (void)gfx;
#ifndef YPLATFORM_WEB
    gui_label(text_get("renderer.backend"));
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
        gui_label(text_get("renderer.locked"));
    }
#endif
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    char gpu_label[192];
    gui_label(TEXT_FORMAT(gpu_label, "renderer.gpu",
                          TEXT_STRING("name", (caps && caps->device_name[0]) ? caps->device_name : text_get("renderer.unknown")),
                          TEXT_STRING("type", gpu_type_short_label(caps ? caps->device_type : RHI_GPU_TYPE_UNKNOWN))));
#ifndef YPLATFORM_WEB
    if (engine_renderer_backend_swap_supported()) {
        gui_label((caps && caps->hardware_gpu_count == 1)
            ? text_get("renderer.power_one")
            : text_get("renderer.power"));
        const char* gpu_pref_names[2] = {text_get("renderer.power_high"), text_get("renderer.power_low")};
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
        gui_tooltip(text_get("renderer.power_help"));
    }
    gui_row_begin();
    if (gui_button_key(TEXT_KEY("renderer.rebuild"))) {
        engine_renderer_rebuild_request();
    }
    gui_tooltip(text_get("renderer.rebuild_help"));
    if (gui_button_key(TEXT_KEY("renderer.rebuild_10"))) {
        engine_renderer_rebuild_test_request(10);
    }
    gui_tooltip(text_get("renderer.rebuild_10_help"));
    gui_row_end();
    u32 rb_count = 0, rb_fail = 0;
    u64 rb_leaked = 0;
    if (engine_renderer_last_rebuild_status(&rb_count, &rb_fail, &rb_leaked)) {
        char rb_label[128];
        gui_label(TEXT_FORMAT(rb_label, rb_fail == 0 ? TEXT_ID("renderer.rebuilt_good") : TEXT_ID("renderer.rebuilt_bad"),
                              TEXT_COUNT("count", rb_count), TEXT_NUMBER("bytes", rb_leaked)));
    }
#endif
    // Phones have no F3.
    gui_label(text_get("renderer.performance"));
    const char* performance_names[PERFORMANCE_OVERLAY_COUNT] = {text_get("renderer.performance_hidden"), text_get("renderer.performance_fps"), text_get("renderer.performance_detailed")};
    i32 performance = performance_overlay_get();
    if (gui_dropdown("##gfx_performance", &performance, performance_names, PERFORMANCE_OVERLAY_COUNT)) performance_overlay_set((E_PERFORMANCE_OVERLAY)performance);
    return false;
}

static b8 graphics_light_build(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx) {
    b8 changed = false;
    if (gui_checkbox_key(TEXT_KEY("light.shadows"), &gfx->shadows_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("light.shadows_help"));

    if (gui_checkbox_key(TEXT_KEY("light.lag"), &gfx->shadow_lag_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("light.lag_help"));

    if (gui_checkbox_key(TEXT_KEY("light.cascades"), &gfx->debug_shadow_cascades)) {
        changed = true;
    }
    gui_tooltip(text_get("light.cascades_help"));

    char sun_az_label[96];
    gui_label(TEXT_FORMAT(sun_az_label, "light.azimuth", TEXT_NUMBER("degrees", state->sun_azimuth_deg)));
    gui_slider("##gfx_sun_azimuth", &state->sun_azimuth_deg, 0.0f, 360.0f);

    char sun_el_label[96];
    gui_label(TEXT_FORMAT(sun_el_label, "light.elevation", TEXT_NUMBER("degrees", state->sun_elevation_deg)));
    gui_slider("##gfx_sun_elevation", &state->sun_elevation_deg, 5.0f, 88.0f);

    gui_checkbox_key(TEXT_KEY("light.rotate"), &state->sun_auto_rotate);
    gui_tooltip(text_get("light.rotate_help"));

    if (gui_checkbox_key(TEXT_KEY("light.ibl"), &gfx->ibl_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("light.ibl_help"));

    char ibl_label[96];
    gui_label(TEXT_FORMAT(ibl_label, "light.ibl_intensity", TEXT_NUMBER("value", gfx->ibl_intensity)));
    if (gui_slider("##gfx_ibl_intensity", &gfx->ibl_intensity, 0.0f, 2.0f)) {
        changed = true;
    }
    return changed;
}

static b8 graphics_picture_build(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx) {
    (void)state;
    b8 changed = false;
    gui_label(text_get("picture.tone"));
    const char* tm_modes[3] = {"ACES Filmic", "Reinhard", text_get("picture.tone_off")};
    i32 tm_idx = gfx->tonemap_mode <= 2 ? (i32)gfx->tonemap_mode : 0;
    if (gui_dropdown("##tonemap_mode", &tm_idx, tm_modes, 3)) {
        gfx->tonemap_mode = (u32)(tm_idx >= 0 ? tm_idx : 0);
        changed = true;
    }

    if (input_xr_active()) {
        gui_label(text_get("picture.foveation"));
        if (renderer_device_capabilities_get()->supports_xr_foveation) {
            const char* strengths[4] = {text_get("picture.foveation_off"), text_get("picture.foveation_low"), text_get("picture.foveation_medium"), text_get("picture.foveation_high")};
            i32 strength = (i32)gfx->xr_foveation;
            if (gui_dropdown("##gfx_foveation", &strength, strengths, 4)) {
                gfx->xr_foveation = (u32)YMAX(strength, 0);
                changed = true;
            }
            gui_tooltip(text_get("picture.foveation_help"));
        } else {
            gui_label(text_get("picture.foveation_missing"));
        }
    }

    char exp_label[96];
    gui_label(TEXT_FORMAT(exp_label, "picture.exposure", TEXT_NUMBER("value", gfx->tonemap_exposure)));
    if (gui_slider("##gfx_exposure", &gfx->tonemap_exposure, 0.2f, 3.0f)) {
        changed = true;
    }

    b8 fxaa = gfx->antialiasing == 1;
    if (gui_checkbox_key(TEXT_KEY("picture.fxaa"), &fxaa)) {
        gfx->antialiasing = fxaa ? 1 : 0;
        changed = true;
    }
    gui_tooltip(text_get("picture.fxaa_help"));
    if (gui_checkbox_key(TEXT_KEY("picture.occlusion"), &gfx->ambient_occlusion_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("picture.occlusion_help"));

    if (gui_checkbox_key(TEXT_KEY("picture.bloom"), &gfx->bloom_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("picture.bloom_help"));

    char bi_label[96];
    gui_label(TEXT_FORMAT(bi_label, "picture.bloom_intensity", TEXT_NUMBER("value", gfx->bloom_intensity)));
    if (gui_slider("##gfx_bloom_intensity", &gfx->bloom_intensity, 0.0f, 1.5f)) {
        changed = true;
    }

    char bt_label[96];
    gui_label(TEXT_FORMAT(bt_label, "picture.bloom_threshold", TEXT_NUMBER("value", gfx->bloom_threshold)));
    if (gui_slider("##gfx_bloom_threshold", &gfx->bloom_threshold, 0.2f, 2.5f)) {
        changed = true;
    }
    return changed;
}

static b8 graphics_geometry_build(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx) {
    (void)state;
    b8 changed = false;
    gui_label(text_get("geometry.culling"));
    const char* cull_modes[4] = {text_get("geometry.automatic"), "CPU", "GPU", "GPU + Hi-Z"};
    i32 cull_idx = gfx->culling_auto ? 0 : (!gfx->gpu_culling_enabled ? 1 : (gfx->hiz_occlusion_enabled ? 3 : 2));
    if (gui_dropdown("##gfx_culling", &cull_idx, cull_modes, 4)) {
        gfx->culling_auto = cull_idx <= 0;
        gfx->gpu_culling_enabled = cull_idx >= 2;
        gfx->hiz_occlusion_enabled = cull_idx == 3;
        changed = true;
    }
    gui_tooltip(text_get("geometry.culling_help"));
    if (gfx->culling_auto) {
        SCENE_ANALYSIS scene = renderer_scene_analysis_get();
        char cull_label[96];
        gui_label(TEXT_FORMAT(cull_label, "geometry.using", TEXT_STRING("method", gfx->gpu_culling_enabled ? "GPU + Hi-Z" : "CPU"),
                              TEXT_COUNT("count", scene.geometry_count + gfx->cube_stress_count)));
    }

    if (gui_checkbox_key(TEXT_KEY("geometry.bindless"), &gfx->bindless_mdi_enabled)) {
        changed = true;
    }
    gui_tooltip(text_get("geometry.bindless_help"));

    gui_label(text_get("geometry.cubes"));
    const char* cube_labels[5] = {text_get("geometry.cubes_off"), "10,000", "100,000", "500,000", "1,000,000"};
    const u32 cube_counts[5] = {0u, 10000u, 100000u, 500000u, 1000000u};
    i32 cube_idx = 0;
    for (i32 k = 0; k < 5; ++k) {
        if (gfx->cube_stress_count == cube_counts[k]) {
            cube_idx = k;
            break;
        }
    }
    if (gui_dropdown("##gfx_cube_stress", &cube_idx, cube_labels, 5)) {
        gfx->cube_stress_count = cube_counts[(cube_idx >= 0 && cube_idx < 5) ? cube_idx : 0];
        changed = true;
    }
    gui_tooltip(text_get("geometry.cubes_help"));
    return changed;
}

typedef struct GRAPHICS_SECTION {
    const char* title;  // its key
    b8 (*build)(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx);
} GRAPHICS_SECTION;

static const GRAPHICS_SECTION graphics_sections[] = {
    {TEXT_ID("graphics.light"), graphics_light_build}, {TEXT_ID("graphics.picture"), graphics_picture_build},
    {TEXT_ID("graphics.renderer"), graphics_renderer_build}, {TEXT_ID("graphics.geometry"), graphics_geometry_build}};
#define GRAPHICS_SECTION_COUNT (sizeof(graphics_sections) / sizeof(graphics_sections[0]))

static b8 graphics_reset_build(TESTBED_GAME_STATE* state, RENDERER_GRAPHICS_SETTINGS* gfx) {
    if (!gui_button_key(TEXT_KEY("graphics.reset"))) return false;
    *gfx = renderer_graphics_settings_default();
    state->sun_azimuth_deg = 45.0f;
    state->sun_elevation_deg = 35.264f;
    state->sun_auto_rotate = false;
    return true;
}

void game_graphics_settings_build(TESTBED_GAME_STATE* state) {
    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    b8 changed = false;
    for (u32 i = 0; i < GRAPHICS_SECTION_COUNT; ++i) {
        if (i) gui_separator();
        changed |= graphics_sections[i].build(state, &gfx);
    }
    changed |= graphics_reset_build(state, &gfx);
    if (changed) renderer_graphics_settings_set(&gfx);
}
//END Graphics settings

#ifdef YUI_YWMAA
static E_UI_DENSITY program_density = UI_DENSITY_NONE;

UI_THEME game_ui_theme_get(b8 is_dark) {
    UI_THEME theme = is_dark ? ui_theme_default_dark() : ui_theme_default_light();
    if (program_density != UI_DENSITY_NONE) ui_theme_density_set(&theme, program_density);
    else theme.control_height = 44.0f;  // for fingers
    return theme;
}

E_UI_DENSITY game_ui_density_get(void) { return program_density; }

void game_ui_density_choose(E_UI_DENSITY density) {
    program_density = density;
    const b8 is_dark = ui_theme_get()->text.r > 0.5f;
    const UI_THEME light = game_ui_theme_get(false), dark = game_ui_theme_get(true);
    ui_theme_set(is_dark ? &dark : &light);
    if (ui_theme_follows_system()) ui_theme_follow_system(&light, &dark);
}

void game_ui_theme_choose(TESTBED_GAME_STATE* state, b8 is_dark) {
    ui_theme_follow_stop();
    state->ui_dark_theme = is_dark;
    const UI_THEME theme = game_ui_theme_get(is_dark);
    ui_theme_set(&theme);
}

// The whole screen with a margin, for what should keep to a side of it. The pointer goes through it.
static UI_BOX* screen_begin(const char* label, E_UI_BACKEND backend) {
    UI_BOX* screen = ui_panel_begin(label, &(UI_PANEL_CONFIG){.backend = backend});
    screen->flags |= UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH;
    screen->size[UI_AXIS_X] = screen->size[UI_AXIS_Y] = UI_GROW(1);
    screen->style = (UI_STYLE){0};
    return screen;
}

static void screen_end(void) { ui_panel_end(); }

// 1,000 solid boxes in one panel: they should draw in a handful of batches.
static void stress_test_build(void) {
    // Always engine-drawn, also on web, next to the HTML settings panel.
    screen_begin("stress_screen", UI_BACKEND_RENDERED)->layout.cross_align = UI_ALIGN_END;
    UI_BOX* panel = ui_panel_begin("stress_test", &(UI_PANEL_CONFIG){.backend = UI_BACKEND_RENDERED});
    panel->size[UI_AXIS_X] = UI_GROW(1);
    panel->size[UI_AXIS_X].max = 424.0f;  // 40 of them in a row
    UI_BOX* cells = ui_grid_begin("cells", (UI_SIZE[]){UI_FIXED(8)}, 1);
    cells->layout.columns_repeat = true;
    cells->layout.gap = 2.0f;
    for (u32 i = 0; i < 1000; ++i) {
        UI_BOX* cell = ui_box_make(0, 0);
        cell->size[UI_AXIS_X] = UI_FIXED(8);
        cell->size[UI_AXIS_Y] = UI_FIXED(8);
        cell->style.corner_radius = 2.0f;
        cell->style.background = (Color){{{(f32)(i % 40) / 40.0f, (f32)(i / 40) / 25.0f, 0.8f, 1.0f}}};
    }
    ui_grid_end();
    ui_panel_end();
    screen_end();
}

static void hud_build(TESTBED_GAME_STATE* state) {
    // Not in ui_overlay_begin: windows and panels should cover it.
    UI_BOX* hud = ui_box_begin("hud", UI_BOX_FLAG_FLOATING);
    hud->layout.float_y = UI_FLOAT_BOTTOM;
    hud->layout.padding = UI_EDGES_ALL(16);
    hud->size[UI_AXIS_X] = UI_GROW(1);
    UI_BOX* status = ui_paragraph(state->hud_text);
    status->aria = UI_ARIA_HIDDEN;  // it changes all the time
    status->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    ui_box_end();
}

// Files dragged from a file manager onto the window.
static void dropped_files_build(void) {
    char text[512];
    f32 x, y;
    if (platform_file_drag_get(&x, &y)) {
        ui_label(TEXT_FORMAT(text, "general.files_over", TEXT_NUMBER("x", (i32)x), TEXT_NUMBER("y", (i32)y)));
        return;
    }
    const u32 count = platform_dropped_file_count();
    if (!count) return;
    ui_label(TEXT_FORMAT(text, "general.dropped", TEXT_COUNT("count", count)));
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

// A box that takes files itself, next to dropped_files_build, which shows them wherever they were dropped.
static void file_box_build(TESTBED_GAME_STATE* state) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_column_begin("file_box");
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->layout.padding = UI_EDGES_ALL(10);
    box->style.background = theme->button;
    box->style.corner_radius = theme->corner_radius;
    UI_FILES files;
    const u32 result = ui_file_target(box, &files);
    if ((result & UI_FILES_DROPPED) && files.count) {
        // Only the name: a path is long, and on web it is one inside the page.
        const char* name = files.paths[0];
        for (const char* c = name; *c; ++c) if ((*c == '/' || *c == '\\') && c[1]) name = c + 1;
        string_ncopy(state->ui_file_name, name, sizeof(state->ui_file_name) - 1);
        state->ui_file_count = files.count;
    }
    char text[384];
    if (result & UI_FILES_OVER) ui_paragraph(text_get("general.file_box_over"));
    else if (state->ui_file_count == 1) ui_paragraph(TEXT_FORMAT(text, "general.file_box_one", TEXT_STRING("name", state->ui_file_name)));
    else if (state->ui_file_count) ui_paragraph(TEXT_FORMAT(text, "general.file_box_more", TEXT_STRING("name", state->ui_file_name), TEXT_COUNT("count", state->ui_file_count - 1)));
    else ui_paragraph(text_get("general.file_box"));
    ui_column_end();
}

//START Settings
// Cards next to each other where there is room for it, otherwise below each other.
static void sections_begin(const char* label) {
    UI_SIZE column = UI_GROW(1);
    column.min = 240.0f;
    UI_BOX* grid = ui_grid_begin(label, &column, 1);
    grid->layout.columns_repeat = true;
    grid->layout.gap = 12.0f;
}

static void sections_end(void) { ui_grid_end(); }

// With the key of its title.
static UI_BOX* section_begin(const char* key) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* section = ui_column_begin(key);
    section->size[UI_AXIS_X] = section->size[UI_AXIS_Y] = UI_GROW(1);
    section->layout.padding = UI_EDGES_ALL(12);
    section->style.background = theme->window_title_bg;
    section->style.border_color = theme->panel_border;
    section->style.border_width = theme->border_width;
    section->style.corner_radius = theme->corner_radius;
    section->style.shadow = (UI_SHADOW){.color = theme->popup_shadow.color, .offset = {{{0.0f, 1.0f}}}, .blur = 4.0f};
    UI_BOX* heading = ui_label(text_get(key));
    heading->style.text_color = theme->text_muted;
    heading->style.font_size = theme->font_size * 0.9f;
    return section;
}

static void section_end(void) { ui_column_end(); }

static void settings_header_build(TESTBED_GAME_STATE* state) {
    UI_BOX* header = ui_row_begin("header");
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->layout.cross_align = UI_ALIGN_CENTER;
    ui_image("logo", ui_system_image_get("ywmaastudioicon.png", 48.0f), "assets/textures/ywmaastudioicon.png", 48.0f, 48.0f);
    UI_BOX* title = ui_paragraph(text_get("settings.title"));
    title->style.font_size = 26.0f;
    // The icon isn't part of the label, or it would be another button after each press.
    if (ui_button("##hide")) state->ui_settings_hidden = !state->ui_settings_hidden;
    ui_box_text_set(ui_last_box(), state->ui_settings_hidden ? UI_ICON_CHEVRON_DOWN : UI_ICON_CHEVRON_UP);
    ui_accessible_name(state->ui_settings_hidden ? text_get("settings.show") : text_get("settings.hide"));
    ui_row_end();
}

// The languages by their own names. The right-to-left switch follows, but can be changed afterwards.
static void language_dropdown_build(TESTBED_GAME_STATE* state) {
    const char* names[LANGUAGE_MAX_COUNT];
    i32 chosen = 0;
    for (u32 i = 0; i < language_count(); ++i) {
        names[i] = language_get(i)->name;
        if (language_get(i) == language_current()) chosen = (i32)i;
    }
    ui_label(text_get("general.language"));
    if (ui_dropdown("language", &chosen, names, language_count())) {
        language_set(language_get((u32)chosen)->code);
        state->ui_right_to_left = language_current()->is_rtl;
    }
}

static void general_tab(TESTBED_GAME_STATE* state) {
    sections_begin("general");
    section_begin(TEXT_ID("general.look"));
    if (ui_switch_key(TEXT_KEY("general.dark"), &state->ui_dark_theme)) game_ui_theme_choose(state, state->ui_dark_theme);
    ui_switch_key(TEXT_KEY("general.rtl"), &state->ui_right_to_left);
    language_dropdown_build(state);
    section_end();

    section_begin(TEXT_ID("general.you"));
    UI_BOX* form = ui_grid_begin("form", (UI_SIZE[]){UI_FIT(), UI_GROW(1)}, 2);
    form->layout.cross_align = UI_ALIGN_CENTER;
    ui_label(text_get("general.name"));
    if (ui_text_input("name", state->ui_name, sizeof(state->ui_name)) & UI_TEXT_INPUT_SUBMITTED) state->ui_name_submits++;
    ui_accessible_name(text_get("general.name"));
    ui_grid_end();
    if (state->ui_name[0]) {
        char greeting[192];
        ui_paragraph(TEXT_FORMAT(greeting, "general.hello", TEXT_STRING("name", state->ui_name), TEXT_COUNT("count", state->ui_name_submits)));
    }
    if (ui_button_key(TEXT_KEY("general.apply"))) state->ui_apply_count++;
    ui_tooltip(text_get("general.apply_help"));
    file_box_build(state);
    dropped_files_build();
    section_end();

    section_begin(TEXT_ID("general.windows"))->layout.column_span = UI_COLUMN_SPAN_ALL;
    UI_SIZE column = UI_GROW(1);
    column.min = 170.0f;
    ui_grid_begin("windows", &column, 1)->layout.columns_repeat = true;
    ui_switch_key(TEXT_KEY("general.notes"), &state->notes.open);
    ui_switch_key(TEXT_KEY("general.widgets"), &state->widgets.open);
    ui_switch_key(TEXT_KEY("general.density"), &state->density.open);
    ui_switch_key(TEXT_KEY("general.gestures"), &state->gestures.open);
    ui_switch_key(TEXT_KEY("general.color_picker"), &state->ui_color_picker_open);
    b8 inspector_open = ui_system_inspector_is_open();
    if (ui_switch_key(TEXT_KEY("general.inspector"), &inspector_open)) ui_system_inspector_set(inspector_open);
    ui_tooltip("F8");
    ui_switch_key(TEXT_KEY("general.memory"), &state->memory_overlay.open);
    ui_tooltip("F9");
    ui_switch_key(TEXT_KEY("general.editor"), &state->editor_mockup.open);
    if (ui_switch_key(TEXT_KEY("general.level_builder"), &state->level_builder.open) && state->level_builder.open) game_editor_close(state);  // Only one of them can have the scene's undo.
    ui_switch_key(TEXT_KEY("general.panels"), &state->panels.open);
    ui_switch_key(TEXT_KEY("general.stress"), &state->ui_stress_test);
    ui_grid_end();
    section_end();

    section_begin(TEXT_ID("general.system"))->layout.column_span = UI_COLUMN_SPAN_ALL;
    game_system_build(state);
    section_end();

    section_begin(TEXT_ID("general.text"))->layout.column_span = UI_COLUMN_SPAN_ALL;
    ui_paragraph(text_get("general.about"));
    ui_paragraph("هذا نص عربي يلتف حسب عرض اللوحة ويبدأ من اليمين.");
    ui_paragraph("Mixed: the UI يدعم العربية and English في نفس السطر 2026.");
    if (state->touch_controls.visible && !input_xr_active()) {
        ui_paragraph(text_get("general.touch"));
    }
    section_end();
    sections_end();
}

static void graphics_tab(TESTBED_GAME_STATE* state) {
    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    b8 changed = false;
    gui_target_push("ywmaa_ui");
    sections_begin("graphics");
    for (u32 i = 0; i < GRAPHICS_SECTION_COUNT; ++i) {
        section_begin(graphics_sections[i].title);
        changed |= graphics_sections[i].build(state, &gfx);
        section_end();
    }
    sections_end();
    changed |= graphics_reset_build(state, &gfx);
    gui_target_pop();
    if (changed) renderer_graphics_settings_set(&gfx);
}

static void widgets_tab(TESTBED_GAME_STATE* state) {
    sections_begin("widgets");
    section_begin(TEXT_ID("widgets.controls"));
    ui_checkbox_key(TEXT_KEY("widgets.feature"), &state->ui_checkbox_val);
    ui_tooltip(text_get("widgets.feature_help"));
    char slider_label[64];
    ui_label(TEXT_FORMAT(slider_label, "widgets.volume", TEXT_NUMBER("volume", state->ui_slider_val)));
    ui_slider("volume", &state->ui_slider_val, 0.0f, 1.0f);
    ui_label(text_get("widgets.quality"));
    const char* qualities[3] = {text_get("widgets.low"), text_get("widgets.medium"), text_get("widgets.high")};
    ui_dropdown("quality", &state->ui_dropdown_idx, qualities, 3);
    section_end();

    section_begin(TEXT_ID("widgets.list"));
    const f32 row_height = 28.0f;
    UI_VLIST_RANGE range = ui_vlist_begin("demo_vlist", 1000, row_height, row_height * 7.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        ui_push_id_u64(i);
        char row_buf[48];
        UI_BOX* row = ui_label(TEXT_FORMAT(row_buf, "widgets.item", TEXT_NUMBER("number", i)));
        if (row) row->size[UI_AXIS_Y] = UI_FIXED(row_height);
        ui_pop_id();
    }
    ui_vlist_end();
    section_end();
    sections_end();
}

static void tree_tab(TESTBED_GAME_STATE* state) {
    sections_begin("tree");
    section_begin(TEXT_ID("tree.scene"));
    if (ui_tree_item_begin_key(TEXT_KEY("tree.root"), &state->ui_tree_root_open, false)) {
        if (ui_tree_item_begin_key(TEXT_KEY("tree.lighting"), &state->ui_tree_child_open, false)) {
            ui_tree_item_begin_key(TEXT_KEY("tree.sun"), 0, true);
            char lamp[64];
            ui_tree_item_begin_key("tree.lamp", TEXT_FORMAT(lamp, "tree.lamp", TEXT_NUMBER("number", 1)), 0, true);
            ui_tree_item_end();
        }
        ui_tree_item_begin_key(TEXT_KEY("tree.camera"), 0, true);
        ui_tree_item_begin_key(TEXT_KEY("tree.sponza"), 0, true);
        ui_tree_item_end();
    }
    section_end();
    sections_end();
}

// Nothing here asks how big the screen is: the panel takes its width up to a maximum, the rows wrap, and what is
// higher than the screen scrolls.
static void settings_panel_build(TESTBED_GAME_STATE* state) {
    state->ui_dark_theme = ui_theme_get()->text.r > 0.5f;  // the Widgets window has a menu for it, too
    screen_begin("settings_screen", UI_BACKEND_AUTO);
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->flags |= UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP;
    panel->layout.padding = UI_EDGES_ALL(16);  // the scrollbar is in it
    panel->style.shadow = ui_theme_get()->window_shadow;
    panel->size[UI_AXIS_X] = UI_GROW(1);
    panel->size[UI_AXIS_X].max = state->ui_settings_hidden ? 260.0f : 680.0f;

    settings_header_build(state);
    if (!state->ui_settings_hidden) {
        // Same as the L/U keys. Loading runs in the background, so the scene counts as loaded right away.
        b8 scene_loaded = game_world_is_loaded(&state->world);
        if (scene_loaded && !job_system_is_idle()) {
            ui_label(text_get("settings.loading"));
        } else if (ui_button_key("scene", scene_loaded ? text_get("settings.unload") : text_get("settings.load"))) {
            event_fire(scene_loaded ? EVENT_CODE_DEBUG2 : EVENT_CODE_DEBUG1, 0, (EVENT_CONTEXT){0});
        }
        const char* tabs[4] = {text_get("settings.general"), text_get("settings.graphics"), text_get("settings.widgets"), text_get("settings.tree")};
        ui_tabs("settings_tabs", &state->ui_tab, tabs, 4);
        if (state->ui_tab == 0) general_tab(state);
        else if (state->ui_tab == 1) graphics_tab(state);
        else if (state->ui_tab == 2) widgets_tab(state);
        else tree_tab(state);

        char status[128];
        const UI_DRAW_LIST* list = ui_system_draw_list_get();
        ui_paragraph(TEXT_FORMAT(status, "settings.applied", TEXT_COUNT("count", state->ui_apply_count)));
        ui_paragraph(TEXT_FORMAT(status, "settings.drawn", TEXT_NUMBER("quads", list ? list->quad_count : 0), TEXT_NUMBER("draws", list ? list->batch_count : 0)));
    }
    ui_panel_end();
    screen_end();
}
//END Settings

static void windows_build(TESTBED_GAME_STATE* state) {
    game_notes_build(&state->notes);
    game_widgets_build(&state->widgets);
    game_density_build(&state->density);
    game_gestures_build(&state->gestures, state->delta_time);

    if (state->ui_color_picker_open) {
        ui_color_picker_window_key("settings_cp", text_get("ui.color_picker"), &state->ui_color_picker_pos, &state->ui_color_picker_open, &state->ui_demo_color, &state->ui_color_picker, true);
    }

    if (state->editor_mockup.open) {
        game_editor_mockup_build(&state->editor_mockup);
    }
    game_level_builder_build(&state->level_builder, state->world.is_unloading ? 0 : state->world.tree, state->world_camera);
}
#endif  // YUI_YWMAA

#ifdef YUI_IMGUI
// The same settings in a Dear ImGui window, with some of its own widgets in the middle.
static void imgui_window_build(TESTBED_GAME_STATE* state) {
    gui_target_push("imgui_ui");
    GUI_WINDOW_CONFIG window = {.position = {{{800.0f, 60.0f}}}, .size = {{{420.0f, 560.0f}}}};
    if (gui_window_begin("Graphics (Dear ImGui)", &window, 0)) {
        gui_checkbox("Dear ImGui demo window", &state->imgui_demo_open);
        gui_checkbox("Memory overlay (F9)", &state->memory_overlay.open);
        gui_checkbox("Thread profiler (F10)", &state->profiler_overlay.open);
        igSeparatorText("Graphics");
        // Dear ImGui can't join Arabic letters or lay out from right to left.
        language_push("en");
        game_graphics_settings_build(state);
        language_pop();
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
    if (game_world_is_loaded(&state->world)) {
        f32 az = deg_to_rad(state->sun_azimuth_deg);
        f32 el = deg_to_rad(state->sun_elevation_deg);
        f32 cos_el = ycos(el);
        Vector3 dir = (Vector3){{{
            -cos_el * ycos(az),
            -ysin(el),
            -cos_el * ysin(az)
        }}};
        game_world_sun_direction_set(&state->world, dir);
    }
}

void game_ui_build(TESTBED_GAME_STATE* state) {
    gamepad_focus_update();
    if (!state->ui_state_initialized) {
        state->ui_slider_val = 0.5f;
        state->ui_dropdown_idx = 1;
        state->ui_tree_root_open = true;
        state->ui_dark_theme = true;
        state->ui_color_picker_pos = (Vector2){{{980.0f, 100.0f}}};
#ifdef YUI_YWMAA
        if (ui_host_plugin_get("ywmaa_ui")) {
            UI_THEME theme = game_ui_theme_get(true);
            ui_theme_set(&theme);
        }
        state->ui_demo_color = (Color){{{0.36f, 0.68f, 1.0f, 1.0f}}};
        ui_color_picker_init(&state->ui_color_picker, state->ui_demo_color);
#endif
        state->sun_azimuth_deg = 45.0f;
        state->sun_elevation_deg = 35.264f;
        state->sun_auto_rotate = false;
        editor_memory_overlay_init(&state->memory_overlay);
        panel_profiler_init(&state->profiler_overlay);
        // Missing files aren't fatal: the keys are shown instead.
        static const char* const languages[] = {"en", "ar"};
        for (u32 i = 0; i < sizeof(languages) / sizeof(languages[0]); ++i) {
            if (!language_file_load(languages[i])) PRINT_ERROR("The language '%s' couldn't be loaded.", languages[i]);
        }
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
    b8 any_ui_running = false;
#ifdef YUI_YWMAA
    if (ui_host_plugin_get("ywmaa_ui")) any_ui_running = true;
#endif
#ifdef YUI_IMGUI
    if (imgui_ui_running()) any_ui_running = true;
#endif
    if (any_ui_running && input_is_key_just_pressed(KEY_F9)) {
        state->memory_overlay.open = !state->memory_overlay.open;
    }
    if (any_ui_running && input_is_key_just_pressed(KEY_F10)) {
        state->profiler_overlay.open = !state->profiler_overlay.open;
    }
#endif
#ifdef YUI_YWMAA
    // Built in, but --ui= may have left it out.
    ui_words_set(text_get_or);
    ui_direction_set(state->ui_right_to_left ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);
    // Not a keybind of the game: those are off while a popup is open, which may be what to look at.
    if (ui_host_plugin_get("ywmaa_ui") && input_is_key_just_pressed(KEY_F8)) ui_system_inspector_set(!ui_system_inspector_is_open());
    if (windows_shown && ui_host_plugin_get("ywmaa_ui")) {
        hud_build(state);
        if (state->ui_stress_test) stress_test_build();  // under the settings, so it can always be turned off
        settings_panel_build(state);
        windows_build(state);
    }
#endif
#ifdef YUI_IMGUI
    if (windows_shown && imgui_ui_running()) imgui_window_build(state);
#endif
#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
    if (windows_shown && any_ui_running) {
        editor_memory_overlay_build(&state->memory_overlay);
        panel_profiler_overlay_build(&state->profiler_overlay);
    }
#endif
    game_panels_build(state);
#if !defined(YUI_YWMAA) && !defined(YUI_IMGUI)
    game_graphics_settings_build(state);  // builds nothing, and shows that gui_* needs no UI
#endif
}
