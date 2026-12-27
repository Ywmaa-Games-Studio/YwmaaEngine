#include "run.h"

#include <application_types.h>
#include <assets/asset_registry.h>
#include <core/event.h>
#include <core/frame_data.h>
#include <core/game_run.h>
#include <core/logger.h>
#include <core/project.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <math/ymath.h>
#include <platform/platform_process.h>
#include <renderer/camera.h>
#include <renderer/render_scene.h>
#include <systems/camera_system.h>
#include <systems/resource_system.h>
#include <systems/ui_host_system.h>

#include <stdio.h>

typedef struct RUN {
    b8 is_wanted;
    PROJECT project;
    char scene[VFS_PATH_MAX];
    char view[256];

    struct RENDER_SCENE* render_scene;
    Camera* camera;
    b8 has_library;
    GAME_LIB_LOADED library;
    GAME_RUN run;
    b8 has_told_camera;
    f32 aspect;
} RUN;

static RUN state;

//START Before the engine
i32 run_prepare(const char* project, const char* scene, const char* view) {
    // Somebody may read what is printed while the game runs, and a crash must not swallow the last lines.
#ifdef _WIN32
    setvbuf(stdout, 0, _IONBF, 0);
#else
    setvbuf(stdout, 0, _IOLBF, BUFSIZ);
#endif
    platform_process_quit_listen();
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return -1;
    const b8 is_loaded = project_load(project, &state.project);
    // Not where the editor writes its own.
    char log[VFS_PATH_MAX];
    if (is_loaded && project_path(&state.project, ".ywmaa/play.log", log) && filesystem_create_parent_folders(log)) logging_file_set(log);
    memory_system_shutdown(0);
    if (!is_loaded) return -1;
    snprintf(state.scene, sizeof(state.scene), "%s", scene);
    snprintf(state.view, sizeof(state.view), "%s", view);
    state.is_wanted = true;
    return strings_equal(state.project.renderer, "WEBGPU") ? RENDERER_BACKEND_API_WEBGPU : RENDERER_BACKEND_API_VULKAN;
}

b8 run_is_wanted(void) {
    return state.is_wanted;
}
//END Before the engine

//START Starting
static b8 boot(APPLICATION* application) {
    ui_configure(application);
    return true;
}

static b8 assets_show(void) {
    char assets[VFS_PATH_MAX], cache[VFS_PATH_MAX];
    return project_path(&state.project, "assets", assets) && project_path(&state.project, ".ywmaa/cache", cache) && vfs_mount("cache", cache, false) &&
           resource_system_assets_folder_set(assets);
}

static b8 scene_find(char out_path[VFS_PATH_MAX]) {
    const char* wanted = state.scene;
    ASSET_ID id = state.project.entry_scene;
    if (strncmp(wanted, "res://", 6) == 0) {
        snprintf(out_path, VFS_PATH_MAX, "%s", wanted);
        return true;
    }
    if (wanted[0] && !asset_id_from_string(wanted, &id)) {
        PRINT_ERROR("'%s' is neither the ID of a scene nor a res:// path.", wanted);
        return false;
    }
    ASSET_INFO info;
    if (asset_id_is_valid(id) && asset_registry_get(resource_system_registry(), id, &info) && info.path[0]) {
        snprintf(out_path, VFS_PATH_MAX, "%s", info.path);
        return true;
    }
    if (wanted[0]) {
        PRINT_ERROR("There is no scene with the ID %s in the project.", wanted);
        return false;
    }
    snprintf(out_path, VFS_PATH_MAX, "%s", state.project.entry_scene_path);
    if (!out_path[0]) PRINT_ERROR("The project '%s' has no entry scene.", state.project.name);
    return out_path[0] != 0;
}

static void library_load(void) {
    const char* name = state.project.game_lib;
    if (!name[0]) return;
    char path[VFS_PATH_MAX], problem[384];
    game_lib_copies_clean(&state.project, name);
    // The scene can still be looked at without it.
    if (!game_lib_find(&state.project, name, path)) {
        PRINT_ERROR("The game library '%s' isn't built, so the game runs without its code.", name);
    } else if (!game_lib_load(&state.project, name, path, &state.library, problem, sizeof(problem))) {
        PRINT_ERROR("The game library '%s' can't be used, so the game runs without its code: %s.", name, problem);
    } else {
        state.has_library = true;
    }
}

static void library_unload(void) {
    if (state.has_library && state.library.functions.unload) state.library.functions.unload();
    if (state.has_library) game_lib_unload(&state.library);
    state.has_library = false;
}

static void camera_place(void) {
    Vector3 position = {{{0.0f, 2.0f, 8.0f}}}, turned = {0};
    f32 v[5];
    if (sscanf(state.view, "%f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) {
        position = (Vector3){{{v[0], v[1], v[2]}}};
        turned = (Vector3){{{v[3], v[4], 0.0f}}};
    }
    camera_position_set(state.camera, position);
    camera_rotation_euler_set(state.camera, turned);
}

static b8 init(APPLICATION* application) {
    (void)application;
    char scene[VFS_PATH_MAX];
    if (!assets_show() || !scene_find(scene)) return false;
    state.render_scene = render_scene_create(true);
    state.camera = camera_system_get_default();
    if (!state.render_scene) return false;
    camera_place();
    library_load();
    const GAME_RUN_CONFIG config = {.scene_path = scene, .library = state.has_library ? &state.library.functions : 0, .render_scene = state.render_scene, .camera = state.camera,
                                    .physics = {.has_gravity = state.project.has_gravity, .gravity = state.project.gravity, .steps_per_second = (f32)state.project.physics_steps_per_second, .max_bodies = state.project.physics_max_bodies}};
    if (!game_run_start(&state.run, &config)) {
        library_unload();
        return false;
    }
    PRINT_INFO("Playing '%s' of '%s'.", scene, state.project.name);
    return true;
}
//END Starting

//START Every frame
// For scenes without a camera: hold the right mouse button to look, W A S D and Q E to move, as in the editor.
static void camera_fly(f32 seconds) {
    if (!input_is_button_pressed(BUTTON_RIGHT)) return;
    f32 x, y;
    input_get_mouse_motion(&x, &y);
    if (x != 0.0f) camera_yaw(state.camera, -x * 0.004f);
    if (y != 0.0f) camera_pitch(state.camera, -y * 0.004f);
    const f32 way = seconds * (input_is_key_pressed(KEY_LSHIFT) ? 20.0f : 5.0f);
    if (input_is_key_pressed(KEY_W)) camera_move_forward(state.camera, way);
    if (input_is_key_pressed(KEY_S)) camera_move_backward(state.camera, way);
    if (input_is_key_pressed(KEY_A)) camera_move_left(state.camera, way);
    if (input_is_key_pressed(KEY_D)) camera_move_right(state.camera, way);
    if (input_is_key_pressed(KEY_E)) camera_move_up(state.camera, way);
    if (input_is_key_pressed(KEY_Q)) camera_move_down(state.camera, way);
}

static b8 update(APPLICATION* application, struct FRAME_DATA* frame) {
    (void)application;
    render_scene_update(state.render_scene, frame->delta_time);
    game_run_update(&state.run, frame->delta_time);
    if (!game_run_has_camera(&state.run)) {
        if (!state.has_told_camera) PRINT_WARNING("The scene has no active Camera. Hold the right mouse button and use W A S D to look around.");
        state.has_told_camera = true;
        camera_fly(frame->delta_time);
    }
    // As in the editor, where the same keys stop it.
    const b8 is_stopped = input_is_key_just_pressed(KEY_F5) && (input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT));
    if (state.run.game.quits || is_stopped) event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
    return true;
}

static b8 render(APPLICATION* application, struct RENDER_PACKET* packet, struct FRAME_DATA* frame) {
    (void)application;
    return render_scene_build_packet(state.render_scene, state.camera, state.aspect, ui_host_draw_layers_get(), frame, packet);
}

static void on_resize(APPLICATION* application, u32 width, u32 height) {
    (void)application;
    state.aspect = height ? (f32)width / (f32)height : 1.0f;
}

static void shutdown(APPLICATION* application) {
    (void)application;
    game_run_stop(&state.run);
    library_unload();
    if (state.render_scene) render_scene_destroy(state.render_scene);
    state.render_scene = 0;
}
//END Every frame

void run_application_set(APPLICATION* application) {
    // Also the name of the folder behind user://, so every game has its own.
    application->app_config.name = state.project.name;
    application->app_config.memory.initial_size = MEBIBYTES((u64)state.project.initial_size_mib);
    application->boot = boot;
    application->init = init;
    application->update = update;
    application->render = render;
    application->on_resize = on_resize;
    application->shutdown = shutdown;
}
