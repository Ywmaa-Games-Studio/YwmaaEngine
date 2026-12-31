#include "runner.h"

#include <application_types.h>
#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/event.h>
#include <core/frame_data.h>
#include <core/game_run.h>
#include <core/logger.h>
#include <core/plugin_loader.h>
#include <core/project.h>
#include <core/version.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <entry.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <renderer/camera.h>
#include <renderer/render_scene.h>
#include <renderer/renderer_frontend.h>
#include <scripting/yscript_aot.h>
#include <systems/camera_system.h>
#include <systems/resource_system.h>
#include <systems/ui_host_system.h>

#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct TEMPLATE_STATE {
    PROJECT project;
    char pak_path[VFS_PATH_MAX];
    char exe_dir[VFS_PATH_MAX];
    char scene_override[VFS_PATH_MAX];
    struct RENDER_SCENE* render_scene;
    Camera* camera;
    b8 has_library;
    DYNAMIC_LIBRARY dyn_lib;
    GAME_LIB game_lib;
    YSCRIPT_AOT_LIBRARY aot_lib;
    GAME_RUN run;
    b8 has_told_camera;
    f32 aspect;
} TEMPLATE_STATE;

static TEMPLATE_STATE g_tpl;

i32 template_run_prepare(const char* pak_path, const char* exe_dir, const char* scene_override) {
    memset(&g_tpl, 0, sizeof(g_tpl));
    if (!pak_path || !pak_path[0]) {
        PRINT_ERROR("No game.ypak archive specified.");
        return -1;
    }
    snprintf(g_tpl.pak_path, sizeof(g_tpl.pak_path), "%s", pak_path);
    snprintf(g_tpl.exe_dir, sizeof(g_tpl.exe_dir), "%s", (exe_dir && exe_dir[0]) ? exe_dir : ".");
    snprintf(g_tpl.scene_override, sizeof(g_tpl.scene_override), "%s", scene_override ? scene_override : "");
    engine_pak_set(g_tpl.pak_path);

    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return -1;
    const b8 loaded = project_load_from_pak(g_tpl.pak_path, &g_tpl.project);
    memory_system_shutdown(0);
    if (!loaded) {
        PRINT_WARNING("No embedded project.yproj in '%s'; using defaults.", g_tpl.pak_path);
        snprintf(g_tpl.project.name, sizeof(g_tpl.project.name), "Ywmaa Game");
        snprintf(g_tpl.project.renderer, sizeof(g_tpl.project.renderer), "VULKAN");
    }
    return strings_equal(g_tpl.project.renderer, "WEBGPU") ? RENDERER_BACKEND_API_WEBGPU : RENDERER_BACKEND_API_VULKAN;
}

static b8 boot(APPLICATION* application) {
#ifdef YUI_YWMAA
    plugin_builtin_register("ywmaa_ui", ywmaa_ui_create);
    static const UI_SYSTEM_CONFIG ui = {.font = "NotoSansArabic", .icon_font = {.name = "Lucide"}, .fallback_fonts = {{.name = "NotoSansCJK", .face_index = 2}}};
    UI_HOST_SYSTEM_CONFIG* config = &application->app_config.ui_config;
    config->plugins[config->plugin_count++] = (UI_PLUGIN_CONFIG){.name = "ywmaa_ui", .config = &ui};
    application->app_config.frame_allocator_size = KIBIBYTES(256);
#else
    (void)application;
#endif
    return true;
}

static b8 scene_find(char out_path[VFS_PATH_MAX]) {
    const char* wanted = g_tpl.scene_override;
    ASSET_ID id = g_tpl.project.entry_scene;
    if (wanted[0] && strncmp(wanted, "res://", 6) == 0) {
        snprintf(out_path, VFS_PATH_MAX, "%s", wanted);
        return true;
    }
    if (wanted[0] && !asset_id_from_string(wanted, &id)) {
        PRINT_ERROR("'%s' is neither a scene ID nor a res:// path.", wanted);
        return false;
    }
    ASSET_INFO info;
    if (asset_id_is_valid(id) && asset_registry_get(resource_system_registry(), id, &info) && info.path[0]) {
        snprintf(out_path, VFS_PATH_MAX, "%s", info.path);
        return true;
    }
    if (g_tpl.project.entry_scene_path[0]) {
        snprintf(out_path, VFS_PATH_MAX, "%s", g_tpl.project.entry_scene_path);
        return true;
    }
    PRINT_ERROR("No entry scene found in project.");
    return false;
}

static void template_library_load(void) {
    const char* name = g_tpl.project.game_lib;
    if (!name[0]) return;
    char candidates[3][VFS_PATH_MAX];
    u32 count = 0;
    const char* prefix = platform_dynamic_library_prefix();
    if (prefix[0] == '.' && prefix[1] == '/') prefix += 2;
#ifdef YPLATFORM_ANDROID
    snprintf(candidates[count++], VFS_PATH_MAX, "%s%s%s", prefix, name, platform_dynamic_library_extension());
#else
    snprintf(candidates[count++], VFS_PATH_MAX, "%s/lib/%s%s%s", g_tpl.exe_dir, prefix, name, platform_dynamic_library_extension());
    snprintf(candidates[count++], VFS_PATH_MAX, "%s/%s%s%s", g_tpl.exe_dir, prefix, name, platform_dynamic_library_extension());
#endif
    char reason[256] = {0};
    for (u32 i = 0; i < count; ++i) {
        if (!platform_dynamic_library_open(candidates[i], &g_tpl.dyn_lib, reason, sizeof(reason))) continue;
        char fn[128];
        snprintf(fn, sizeof(fn), "%s_create", name);
        if (!platform_dynamic_library_load_function(fn, &g_tpl.dyn_lib)) {
            platform_dynamic_library_unload(&g_tpl.dyn_lib);
            continue;
        }
        union {
            GAME_LIB functions;
            u8 room[1024];
        } made = {0};
        if (!((PFN_game_lib_create)(uintptr_t)g_tpl.dyn_lib.functions[0].pfn)(&made.functions) ||
            made.functions.api_version < GAME_LIB_API_VERSION_OLDEST ||
            made.functions.api_version > GAME_LIB_API_VERSION) {
            platform_dynamic_library_unload(&g_tpl.dyn_lib);
            continue;
        }
        g_tpl.game_lib = made.functions;
        g_tpl.has_library = true;
        PRINT_INFO("Loaded game library '%s' from '%s'.", name, candidates[i]);
        return;
    }
    PRINT_WARNING("Game library '%s' not found%s%s; running scenes only.", name, reason[0] ? ": " : "", reason);
}

static void template_library_unload(void) {
    if (g_tpl.has_library && g_tpl.game_lib.unload) g_tpl.game_lib.unload();
    if (g_tpl.has_library) platform_dynamic_library_unload(&g_tpl.dyn_lib);
    g_tpl.has_library = false;
}

static b8 init(APPLICATION* application) {
    (void)application;
    char scene[VFS_PATH_MAX];
    if (!scene_find(scene)) return false;
    g_tpl.render_scene = render_scene_create(true);
    g_tpl.camera = camera_system_get_default();
    if (!g_tpl.render_scene) return false;
    camera_position_set(g_tpl.camera, (Vector3){{{0.0f, 2.0f, 8.0f}}});
    template_library_load();
    (void)yscript_aot_library_load(g_tpl.exe_dir, &g_tpl.aot_lib);
    const GAME_RUN_CONFIG cfg = {
        .scene_path = scene,
        .library = g_tpl.has_library ? &g_tpl.game_lib : 0,
        .render_scene = g_tpl.render_scene,
        .camera = g_tpl.camera,
        .physics = {
            .has_gravity = g_tpl.project.has_gravity,
            .gravity = g_tpl.project.gravity,
            .steps_per_second = (f32)g_tpl.project.physics_steps_per_second,
            .max_bodies = g_tpl.project.physics_max_bodies,
        },
    };
    if (!game_run_start(&g_tpl.run, &cfg)) {
        yscript_aot_library_unload(&g_tpl.aot_lib);
        template_library_unload();
        return false;
    }
    PRINT_INFO("Running '%s' (%s) from '%s' (Ywmaa Engine v%s).", g_tpl.project.name, scene, g_tpl.pak_path, yengine_version_string());
    return true;
}

static void camera_fly(f32 seconds) {
    if (!input_is_button_pressed(BUTTON_RIGHT)) return;
    f32 x, y;
    input_get_mouse_motion(&x, &y);
    if (x != 0.0f) camera_yaw(g_tpl.camera, -x * 0.004f);
    if (y != 0.0f) camera_pitch(g_tpl.camera, -y * 0.004f);
    const f32 way = seconds * (input_is_key_pressed(KEY_LSHIFT) ? 20.0f : 5.0f);
    if (input_is_key_pressed(KEY_W)) camera_move_forward(g_tpl.camera, way);
    if (input_is_key_pressed(KEY_S)) camera_move_backward(g_tpl.camera, way);
    if (input_is_key_pressed(KEY_A)) camera_move_left(g_tpl.camera, way);
    if (input_is_key_pressed(KEY_D)) camera_move_right(g_tpl.camera, way);
    if (input_is_key_pressed(KEY_E)) camera_move_up(g_tpl.camera, way);
    if (input_is_key_pressed(KEY_Q)) camera_move_down(g_tpl.camera, way);
}

static b8 update(APPLICATION* application, struct FRAME_DATA* frame) {
    (void)application;
    render_scene_update(g_tpl.render_scene, frame->delta_time);
    game_run_update(&g_tpl.run, frame->delta_time);
    if (!game_run_has_camera(&g_tpl.run)) {
        if (!g_tpl.has_told_camera) PRINT_WARNING("The scene has no active Camera.");
        g_tpl.has_told_camera = true;
        camera_fly(frame->delta_time);
    }
    if (g_tpl.run.game.quits) event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
    return true;
}

static b8 render(APPLICATION* application, struct RENDER_PACKET* packet, struct FRAME_DATA* frame) {
    (void)application;
    return render_scene_build_packet(g_tpl.render_scene, g_tpl.camera, g_tpl.aspect, ui_host_draw_layers_get(), frame, packet);
}

static void on_resize(APPLICATION* application, u32 width, u32 height) {
    (void)application;
    g_tpl.aspect = height ? (f32)width / (f32)height : 1.0f;
}

static void shutdown(APPLICATION* application) {
    (void)application;
    game_run_stop(&g_tpl.run);
    yscript_aot_library_unload(&g_tpl.aot_lib);
    template_library_unload();
    if (g_tpl.render_scene) render_scene_destroy(g_tpl.render_scene);
    g_tpl.render_scene = 0;
}

b8 create_application(APPLICATION* out_application) {
    out_application->app_config.start_pos_x = 100;
    out_application->app_config.start_pos_y = 100;
    out_application->app_config.start_width = 1280;
    out_application->app_config.start_height = 720;
    out_application->app_config.name = g_tpl.project.name[0] ? g_tpl.project.name : "Ywmaa Game";
    out_application->app_config.memory.initial_size = MEBIBYTES((u64)g_tpl.project.initial_size_mib);
    out_application->boot = boot;
    out_application->init = init;
    out_application->update = update;
    out_application->render = render;
    out_application->on_resize = on_resize;
    out_application->shutdown = shutdown;

    const char* renderer = renderer_plugin_name_get(out_application->app_config.renderer_backend_api);
    if (!renderer || !plugin_create_interface(renderer, &out_application->render_plugin, sizeof(RENDERER_PLUGIN))) {
        PRINT_ERROR("Failed to create renderer plugin.");
        return false;
    }
    return true;
}

b8 init_application(APPLICATION* application) {
    (void)application;
    return true;
}
