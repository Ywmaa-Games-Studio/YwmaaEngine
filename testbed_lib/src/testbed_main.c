#include "testbed_main.h"
#include "game_state.h"

#include <core/logger.h>
#include <core/ystring.h>
#include <input/input.h>
#include <core/event.h>
#include <core/engine.h>
#include <core/metrics.h>
#include <core/clock.h>
#include <core/console.h>
#include <core/frame_data.h>

#include <data_structures/darray.h>
#include <memory/linear_allocator.h>

#include <math/ymath.h>
#include <renderer/renderer_frontend.h>
#include <renderer/render_scene.h>

// TODO: temp
#include <math/transform.h>
#include <resources/ui_text.h>
#include <systems/layers_system.h>
#include "debug_console.h"
#include "game_commands.h"
#include "game_keybinds.h"
#include "game_xr_controls.h"
#include "game_ui.h"
#include <systems/ui_host_system.h>
#include <systems/ui_system.h>
// TODO: end temp

void application_register_events(struct APPLICATION* application_instance);
void application_unregister_events(struct APPLICATION* application_instance);
static b8 load_main_scene(struct APPLICATION* application_instance);

b8 application_on_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    APPLICATION* application_instance = (APPLICATION*)listener_inst;
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    switch (code) {
        case EVENT_CODE_OBJECT_HOVER_ID_CHANGED: {
            state->hovered_object_id = context.data.u32[0];
            return true;
        }
    }

    return false;
}

b8 application_on_debug_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT data) {
    APPLICATION* application_instance = (APPLICATION*)listener_inst;
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    if (code == EVENT_CODE_DEBUG0) {
        const char* names[3] = {
            "cobblestone",
            "paving",
            "paving2"};
        static i8 choice = 2;

        choice++;
        choice %= 3;

        // Swap out the material override on the first world instance if it exists.
        RENDER_INSTANCE_HANDLE first = render_scene_instance_first(state->scene);
        if (render_instance_handle_is_valid(first)) {
            render_scene_instance_material_override_set(state->scene, first, names[choice]);
        }
        return true;
    } else if (code == EVENT_CODE_DEBUG1) {
        if (!render_scene_is_world_loaded(state->scene)) {
            PRINT_DEBUG("Loading main scene...");
            if (!load_main_scene(application_instance)) {
                PRINT_ERROR("Error loading main scene");
            }
        }
        return true;
    } else if (code == EVENT_CODE_DEBUG2) {
        if (render_scene_is_world_loaded(state->scene)) {
            PRINT_DEBUG("Unloading scene...");

            render_scene_unload_world_deferred(state->scene);
            state->p_light_1 = RENDER_LIGHT_HANDLE_INVALID;

            PRINT_DEBUG("Done.");
        }
        return true;
    }

    return false;
}

b8 application_on_key(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    // if (code == EVENT_CODE_KEY_PRESSED) {
    //     u16 key_code = context.data.u16[0];
    //     if (key_code == KEY_A) {
    //         // Example on checking for a key
    //         KDEBUG("Explicit - A key pressed!");
    //     } else {
    //         // KTRACE("'%s' key pressed in window.", input_keycode_str(key_code));
    //     }
    // } else if (code == EVENT_CODE_KEY_RELEASED) {
    //     u16 key_code = context.data.u16[0];
    //     if (key_code == KEY_B) {
    //         // Example on checking for a key
    //         KDEBUG("Explicit - B key released!");
    //     } else {
    //         // KTRACE("'%s' key released in window.", input_keycode_str(key_code));
    //     }
    // }
    return false;
}

b8 application_boot(struct APPLICATION* application_instance) {
    PRINT_INFO("Booting testbed...");

    // Allocate the game state.
    application_instance->state = yallocate_aligned(sizeof(TESTBED_GAME_STATE), 8, MEMORY_TAG_GAME);

    debug_console_create(&((TESTBED_GAME_STATE*)application_instance->state)->debug_console);

    APPLICATION_CONFIG* config = &application_instance->app_config;

    config->frame_allocator_size = MEBIBYTES(64);
    config->app_frame_data_size = sizeof(TESTBED_APPLICATION_FRAME_DATA);

    // Configure fonts.
    config->font_config.auto_release = false;
    config->font_config.default_bitmap_font_count = 3;

    BITMAP_FONT_CONFIG* bmp_font_config = yallocate_aligned(sizeof(BITMAP_FONT_CONFIG) * 3, 8, MEMORY_TAG_ARRAY);
    // UbuntuMono21px NotoSans21px
    bmp_font_config[0].name = "Ubuntu Mono 21px";
    bmp_font_config[0].resource_name = "UbuntuMono21px";
    bmp_font_config[0].size = 21;

    bmp_font_config[1].name = "JetBrainsMono";
    bmp_font_config[1].resource_name = "JetBrainsMono";
    bmp_font_config[1].size = 22;

    bmp_font_config[2].name = "NotoSansArabic";
    bmp_font_config[2].resource_name = "NotoSansArabic";
    bmp_font_config[2].size = 40;
    config->font_config.bitmap_font_configs = bmp_font_config;

    SYSTEM_FONT_CONFIG sys_font_config;
    sys_font_config.default_size = 20;
    sys_font_config.name = "Noto Sans";
    sys_font_config.resource_name = "NotoSansCJK";

    // Latin, Arabic and the presentation forms in one face: the UI system's font.
    SYSTEM_FONT_CONFIG ui_font_config;
    ui_font_config.default_size = 18;
    ui_font_config.name = "Noto Sans Arabic";
    ui_font_config.resource_name = "NotoSansArabic";

    config->font_config.default_system_font_count = 2;
    config->font_config.system_font_configs = yallocate_aligned(sizeof(SYSTEM_FONT_CONFIG) * 2, 8, MEMORY_TAG_ARRAY);
    config->font_config.system_font_configs[0] = sys_font_config;
    config->font_config.system_font_configs[1] = ui_font_config;

    static const UI_SYSTEM_CONFIG ui_config = {.font_name = "Noto Sans Arabic", .font_type = FONT_TYPE_SYSTEM};
    config->ui_config.plugins[0] = (UI_PLUGIN_CONFIG){.name = "ywmaa_ui", .config = &ui_config};
    config->ui_config.plugin_count = 1;

    config->font_config.max_bitmap_font_count = 64;
    config->font_config.max_system_font_count = 64;

    // Leave config->render_views = 0 so the engine creates its default skybox/world/ui/pick views.
    config->render_views = 0;

    // Keymaps
    game_setup_keymaps(application_instance);
    game_actions_setup(application_instance);
    // Console commands
    game_setup_commands(application_instance);

    return true;
}

void layer3_init(void) {
    PRINT_INFO("LAYER3 init!")
}

void layer3_update(f32 delta_time) {
    //PRINT_INFO("LAYER3 update! delta %f", delta_time)
}

void layer3_render(f32 delta_time) {
    //PRINT_INFO("LAYER3 render! delta %f", delta_time)
}

void layer3_on_event(u16 code, void* sender, EVENT_CONTEXT data) {
    //PRINT_INFO("LAYER3 event! code %d", code)
}


void layer3_destroy(void) {
    PRINT_INFO("LAYER3 destroy!")
}


void layer1_init(void) {
    PRINT_INFO("LAYER1 init!")
}

void layer2_init(void) {
    PRINT_INFO("LAYER2 init!")
}

void layer1_update(f32 delta_time) {
    PRINT_INFO("LAYER1 update! delta %f", delta_time)
    LAYER layer3 = {0};
    layer3.init = layer3_init;
    layer3.update = layer3_update;
    layer3.render = layer3_render;
    layer3.destroy = layer3_destroy;
    layer3.on_event = layer3_on_event;
    layers_system_transition(1, &layer3);
}

void layer2_update(f32 delta_time) {
    //PRINT_INFO("LAYER2 update! delta %f", delta_time)
}


void layer1_destroy(void) {
    PRINT_INFO("LAYER1 destroy!")
}

void layer2_destroy(void) {
    PRINT_INFO("LAYER2 destroy!")
}

b8 application_init(APPLICATION* application_instance) {
    PRINT_DEBUG("application_init() called!");

    application_register_events(application_instance);

    debug_console_load(&((TESTBED_GAME_STATE*)application_instance->state)->debug_console);

    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    // Create the decoupled render scene.
    state->scene = render_scene_create(true);
    state->p_light_1 = RENDER_LIGHT_HANDLE_INVALID;
    state->logo_quad = RENDER_UI_QUAD_HANDLE_INVALID;

    // Create test ui text objects
    if (!ui_text_create(UI_TEXT_TYPE_BITMAP, "Ubuntu Mono 21px", 21, "Some test text 123,\n\tyo!", &state->test_text)) {
        PRINT_ERROR("Failed to load basic ui bitmap text.");
        return false;
    }
    // Move debug text to new bottom of screen.
    ui_text_position_set(&state->test_text, Vector3_create(20, application_instance->app_config.start_height - 75, 0));

    if(!ui_text_create(UI_TEXT_TYPE_BITMAP, "JetBrainsMono", 22, "و الشويه كلاااااام و كلام و الكلام العربى فى سطر لا جديد ههههه", &state->test_sys_text)) {
        PRINT_ERROR("Failed to load basic ui system text.");
        return false;
    }
    ui_text_position_set(&state->test_sys_text, Vector3_create(500, 550, 0));

    game_touch_controls_create(application_instance);

    // Load up some test UI geometry via opaque scene handle.
    Transform logo_transform = transform_create();
    transform_translate(&logo_transform, (Vector3){650, 5, 0});
    state->logo_quad = render_scene_ui_quad_add(state->scene, "test_ui_geometry", "test_ui_material", 128.0f, 32.0f, logo_transform);

    // TODO: end temp load/prepare stuff

    state->world_camera = camera_system_get_default();
    camera_position_set(state->world_camera, (Vector3){10.5f, 5.0f, 9.5f});

    //yzero_memory(&application_instance->frame_data, sizeof(APP_FRAME_DATA));

    yzero_memory(&state->update_clock, sizeof(native_clock));
    yzero_memory(&state->render_clock, sizeof(native_clock));
    LAYER layer1 = {0};
    LAYER layer2 = {0};
    layer1.init = layer1_init;
    layer1.update = layer1_update;
    layer1.destroy = layer1_destroy;
    layer2.init = layer2_init;
    layer2.update = layer2_update;
    layer2.destroy = layer2_destroy;
    layers_system_push(&layer2);
    layers_system_push(&layer1);

    if (engine_autoload_scene_get()) {
        event_fire(EVENT_CODE_DEBUG1, application_instance, (EVENT_CONTEXT){0});
    }

    return true;
}

void application_shutdown(APPLICATION* application_instance) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    if (state->scene) {
        PRINT_DEBUG("Destroying render scene...");
        render_scene_destroy(state->scene);
        state->scene = 0;
        PRINT_DEBUG("Done.");
    }

    // TODO: Temp

    // Destroy ui texts
    ui_text_destroy(&state->test_text);
    ui_text_destroy(&state->test_sys_text);

    debug_console_unload(&state->debug_console);
}

b8 application_update(APPLICATION* application_instance, struct FRAME_DATA* p_frame_data) {

    TESTBED_APPLICATION_FRAME_DATA* app_frame_data = (TESTBED_APPLICATION_FRAME_DATA*)p_frame_data->application_frame_data;
    if (!app_frame_data) {
        return true;
    }

    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    clock_start(&state->update_clock);

    render_scene_update(state->scene);

    if (render_scene_is_world_loaded(state->scene) && render_light_handle_is_valid(state->p_light_1)) {
        RENDER_POINT_LIGHT_DESC desc = {0};
        if (render_scene_point_light_get(state->scene, state->p_light_1, &desc)) {
            desc.color = (Vector4){
                (ysin(p_frame_data->total_time + 0.0f) + 1.0f) * 0.5f,
                (ysin(p_frame_data->total_time + 0.3f) + 1.0f) * 0.5f,
                (ysin(p_frame_data->total_time + 0.6f) + 1.0f) * 0.5f,
                1.0f};
            desc.position.x = ysin(p_frame_data->total_time);
            render_scene_point_light_update(state->scene, state->p_light_1, desc);
        }
    }

    // Track allocation differences.
    state->prev_alloc_count = state->alloc_count;
    state->alloc_count = get_memory_alloc_count();

    // Update the bitmap text with camera position. NOTE: just using the default camera for now.
    Camera* world_camera = camera_system_get_default();
    Vector3 pos = camera_position_get(world_camera);
    Vector3 rot = camera_rotation_euler_get(world_camera);

    // Also tack on current mouse state.
    b8 left_down = input_is_button_pressed(BUTTON_LEFT);
    b8 right_down = input_is_button_pressed(BUTTON_RIGHT);
    i32 mouse_x, mouse_y;
    input_get_mouse_position(&mouse_x, &mouse_y);

    // Convert to NDC
    f32 mouse_x_ndc = range_convert_f32((f32)mouse_x, 0.0f, (f32)state->width, -1.0f, 1.0f);
    f32 mouse_y_ndc = range_convert_f32((f32)mouse_y, 0.0f, (f32)state->height, -1.0f, 1.0f);

    METRICS_FRAME_STATS mstats;
    metrics_frame_stats(&mstats);
    RENDERER_FRAME_STATS rstats;
    renderer_frame_stats_get(&rstats);

    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    const char* api_name = renderer_get_backend_api() == RENDERER_BACKEND_API_WEBGPU ? "WebGPU" : "Vulkan";
    const char* gpu_type_name = "Unknown";
    if (caps) {
        switch (caps->device_type) {
            case RHI_GPU_TYPE_INTEGRATED: gpu_type_name = "Integrated"; break;
            case RHI_GPU_TYPE_DISCRETE: gpu_type_name = "Discrete"; break;
            case RHI_GPU_TYPE_VIRTUAL: gpu_type_name = "Virtual"; break;
            case RHI_GPU_TYPE_CPU: gpu_type_name = "CPU"; break;
            default: break;
        }
    }
    const char* gpu_name = (caps && caps->device_name[0]) ? caps->device_name : "Unknown";

    char gpu_time_buf[96];
    if (rstats.gpu_timing_valid) {
        string_format(
            gpu_time_buf,
            "GPU: %.2fms (sh:%.2f w:%.2f p:%.2f ui:%.2f)",
            rstats.gpu_frame_ms,
            rstats.gpu_shadow_ms,
            rstats.gpu_world_ms,
            rstats.gpu_post_ms,
            rstats.gpu_ui_ms);
    } else {
        string_format(gpu_time_buf, "GPU: n/a");
    }

    char* vsync_text = renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) ? "YES" : " NO";
    char text_buffer[2048];
    string_format(
        text_buffer,
        "\
FPS: %5.1f(%4.1fms)        Pos=[%7.3f %7.3f %7.3f] Rot=[%7.3f, %7.3f, %7.3f]\n\
Upd: %8.3fus, Rend: %8.3fus Mouse: X=%-5d Y=%-5d   L=%s R=%s   NDC: X=%.6f, Y=%.6f\n\
VSync: %s Drawn: %-5u Hovered: %s%u  API: %s  GPU: %s (%s)\n\
p50/95/99: %.1f/%.1f/%.1fms  Passes: %u Draws: %u Tris: %llu  Shaders: %u Inst: %u Unif: %u  RendCPU: %.2fms (b:%.2f v:%.2f e:%.2f)  %s",
        mstats.fps,
        mstats.avg_ms,
        pos.x, pos.y, pos.z,
        rad_to_deg(rot.x), rad_to_deg(rot.y), rad_to_deg(rot.z),
        state->last_update_elapsed * Y_SEC_TO_US_MULTIPLIER,
        state->render_clock.elapsed * Y_SEC_TO_US_MULTIPLIER,
        mouse_x, mouse_y,
        left_down ? "Y" : "N",
        right_down ? "Y" : "N",
        mouse_x_ndc,
        mouse_y_ndc,
        vsync_text,
        p_frame_data->drawn_mesh_count,
        state->hovered_object_id == INVALID_ID ? "none" : "",
        state->hovered_object_id == INVALID_ID ? 0 : state->hovered_object_id,
        api_name,
        gpu_name,
        gpu_type_name,
        mstats.p50_ms, mstats.p95_ms, mstats.p99_ms,
        rstats.render_passes, rstats.draw_calls, (unsigned long long)rstats.triangles,
        rstats.shader_binds, rstats.shader_instance_applies, rstats.uniform_sets,
        rstats.cpu_total_render_ms, rstats.cpu_frame_begin_ms, rstats.cpu_render_views_ms, rstats.cpu_frame_end_ms,
        gpu_time_buf);
    ui_text_text_set(&state->test_text, text_buffer);

    debug_console_update(&((TESTBED_GAME_STATE*)application_instance->state)->debug_console);

    // Allow ` to close the debug console even while its text input has keyboard focus.
    if (debug_console_visible(&state->debug_console) && input_keymaps_suspended() && input_is_key_just_pressed(KEY_GRAVE)) {
        debug_console_visible_set(&state->debug_console, false);
        input_keymap_pop();
    }

    game_ui_build(state);
    b8 console_was_open = debug_console_visible(&state->debug_console);
    debug_console_build_ui(&state->debug_console);
    if (console_was_open && !debug_console_visible(&state->debug_console)) {
        input_keymap_pop();
    }

    game_actions_update(application_instance, p_frame_data->delta_time);
    game_touch_controls_update(application_instance, p_frame_data->delta_time);
    game_xr_controls_update(application_instance, p_frame_data->delta_time);

    clock_update(&state->update_clock);
    state->last_update_elapsed = state->update_clock.elapsed;

    return true;
}

b8 application_render(APPLICATION* application_instance, struct RENDER_PACKET* packet, struct FRAME_DATA* p_frame_data) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;
    //TESTBED_APPLICATION_FRAME_DATA* app_frame_data = (TESTBED_APPLICATION_FRAME_DATA*)p_frame_data->application_frame_data;

    clock_start(&state->render_clock);

    // TODO: temp
    u32 text_count = 2;
    UI_TEXT** texts = linear_allocator_allocate(p_frame_data->frame_allocator, sizeof(UI_TEXT*) * text_count);
    texts[0] = &state->test_text;
    texts[1] = &state->test_sys_text;

    f32 aspect = state->height > 0 ? (f32)state->width / (f32)state->height : 1.0f;
    if (!render_scene_build_packet(state->scene, state->world_camera, aspect, texts, text_count, ui_host_draw_layers_get(), p_frame_data, packet)) {
        PRINT_ERROR("Failed to build render packet from scene.");
        return false;
    }
    // TODO: end temp

    clock_update(&state->render_clock);

    return true;
}

void application_on_resize(APPLICATION* application_instance, u32 width, u32 height) {
    if (!application_instance->state) {
        return;
    }

    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    state->width = width;
    state->height = height;

    // TODO: temp
    // Move debug text to new bottom of screen.
    ui_text_position_set(&state->test_text, Vector3_create(20, state->height - 75, 0));
    // TODO: end temp
}

void application_lib_on_unload(struct APPLICATION* application_instance) {
    application_unregister_events(application_instance);
    debug_console_on_lib_unload(&((TESTBED_GAME_STATE*)application_instance->state)->debug_console);
    game_remove_commands(application_instance);
    game_remove_keymaps(application_instance);
}

void application_lib_on_load(struct APPLICATION* application_instance) {
    application_register_events(application_instance);
    if ((TESTBED_GAME_STATE*)application_instance->state) {
        debug_console_on_lib_load(&((TESTBED_GAME_STATE*)application_instance->state)->debug_console, application_instance->stage >= APPLICATION_STAGE_BOOT_COMPLETE);
    }
    if (application_instance->stage >= APPLICATION_STAGE_BOOT_COMPLETE) {
        game_setup_commands(application_instance);
        game_setup_keymaps(application_instance);
        game_actions_setup(application_instance);
    }
}

static void toggle_vsync(void) {
    b8 vsync_enabled = renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT);
    vsync_enabled = !vsync_enabled;
    renderer_flag_enabled_set(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT, vsync_enabled);
}

static b8 application_on_yvar_changed(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT data) {
    if (code == EVENT_CODE_YVAR_CHANGED && strings_equali(data.data.c, "vsync")) {
        toggle_vsync();
    }
    return false;
}

void application_register_events(struct APPLICATION* application_instance) {
    if (application_instance->stage >= APPLICATION_STAGE_BOOT_COMPLETE) {
        // TODO: temp
        event_register(EVENT_CODE_DEBUG0, application_instance, application_on_debug_event);
        event_register(EVENT_CODE_DEBUG1, application_instance, application_on_debug_event);
        event_register(EVENT_CODE_DEBUG2, application_instance, application_on_debug_event);
        event_register(EVENT_CODE_OBJECT_HOVER_ID_CHANGED, application_instance, application_on_event);
        // TODO: end temp

        event_register(EVENT_CODE_KEY_PRESSED, application_instance, application_on_key);
        event_register(EVENT_CODE_KEY_RELEASED, application_instance, application_on_key);

        event_register(EVENT_CODE_YVAR_CHANGED, 0, application_on_yvar_changed);

        game_touch_controls_register_events(application_instance);
    }
}

void application_unregister_events(struct APPLICATION* application_instance) {
    event_unregister(EVENT_CODE_DEBUG0, application_instance, application_on_debug_event);
    event_unregister(EVENT_CODE_DEBUG1, application_instance, application_on_debug_event);
    event_unregister(EVENT_CODE_DEBUG2, application_instance, application_on_debug_event);
    event_unregister(EVENT_CODE_OBJECT_HOVER_ID_CHANGED, application_instance, application_on_event);
    // TODO: end temp

    event_unregister(EVENT_CODE_KEY_PRESSED, application_instance, application_on_key);
    event_unregister(EVENT_CODE_KEY_RELEASED, application_instance, application_on_key);

    event_unregister(EVENT_CODE_YVAR_CHANGED, 0, application_on_yvar_changed);

    game_touch_controls_unregister_events(application_instance);
}

static b8 load_main_scene(struct APPLICATION* application_instance) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)application_instance->state;

    if (!render_scene_load_from_resource(state->scene, "test_scene")) {
        PRINT_ERROR("Failed to load scene file, check above logs.");
        return false;
    }

    state->p_light_1 = render_scene_point_light_find(state->scene, "point_light_1");
    return true;
}
