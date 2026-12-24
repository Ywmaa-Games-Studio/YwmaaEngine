#include "game_pictures.h"
#include "game_state.h"

#include <core/engine.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <renderer/renderer_frontend.h>
#include <renderer/renderer_picture.h>
#include <systems/job_system.h>

// Loading is done when nothing was loading for this many frames: finished meshes start loading their textures.
#define LOADED_FRAMES 10
// Hi-Z uses the depth of the frame before, and each swapchain image has resources of its own.
#define SETTLE_FRAMES 8
// Seconds if the models were imported before. The first start of a Debug build has to do that, which takes minutes.
#define LOADING_MAX_SECONDS 300.0

typedef struct PICTURE_VIEWPOINT {
    const char* name;
    Vector3 position;
    f32 yaw_deg, pitch_deg;
} PICTURE_VIEWPOINT;

typedef struct PICTURE_CULLING {
    const char* name;
    b8 gpu, hiz;
} PICTURE_CULLING;

static const PICTURE_VIEWPOINT viewpoints[] = {
    {"inside", {{{60.0f, 12.0f, 3.0f}}}, 90.0f, 8.0f},
    {"outside", {{{-130.0f, 90.0f, 90.0f}}}, -55.0f, -18.0f},
};
static const PICTURE_CULLING cullings[] = {
    {"cpu", false, false},
    {"gpu", true, false},
    {"hiz", true, true},
};
#define VIEWPOINT_COUNT (sizeof(viewpoints) / sizeof(viewpoints[0]))
#define CULLING_COUNT (sizeof(cullings) / sizeof(cullings[0]))

static u32 loaded_frames;
static u32 picture_index;
static b8 is_set_up;       // the current picture's camera and settings are in use
static b8 is_requested;    // waiting for the current picture to be saved
static u64 set_up_at_frame;
static f64 started_at;

b8 game_pictures_active(void) {
    return engine_pictures_get() != 0;
}

static void quit(void) {
    picture_index = VIEWPOINT_COUNT * CULLING_COUNT;
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
}

static void camera_place(Camera* camera, const PICTURE_VIEWPOINT* viewpoint) {
    camera_position_set(camera, viewpoint->position);
    camera_rotation_euler_set(camera, (Vector3){{{deg_to_rad(viewpoint->pitch_deg), deg_to_rad(viewpoint->yaw_deg), 0.0f}}});
}

void game_pictures_update(struct APPLICATION* game_instance) {
    if (!game_pictures_active() || picture_index >= VIEWPOINT_COUNT * CULLING_COUNT) {
        return;
    }
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    const PICTURE_VIEWPOINT* viewpoint = &viewpoints[picture_index % VIEWPOINT_COUNT];
    const PICTURE_CULLING* culling = &cullings[picture_index / VIEWPOINT_COUNT];
    camera_place(state->world_camera, viewpoint);

    if (loaded_frames < LOADED_FRAMES) {
        if (started_at == 0.0) {
            started_at = platform_get_absolute_time();
        }
        b8 is_loaded = render_scene_is_world_loaded(state->scene) && job_system_is_idle();
        loaded_frames = is_loaded ? loaded_frames + 1 : 0;
        if (platform_get_absolute_time() - started_at > LOADING_MAX_SECONDS) {
            PRINT_ERROR("Pictures: the scene didn't finish loading.");
            quit();
        }
        return;
    }

    if (!is_set_up) {
        RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
        settings.culling_auto = false;
        settings.gpu_culling_enabled = culling->gpu;
        settings.hiz_occlusion_enabled = culling->hiz;
        renderer_graphics_settings_set(&settings);
        set_up_at_frame = renderer_frames_presented_get();
        is_set_up = true;
        return;
    }

    if (!is_requested) {
        if (renderer_frames_presented_get() >= set_up_at_frame + SETTLE_FRAMES) {
            char path[320];
            string_format(path, "%s/%s-%s", engine_pictures_get(), viewpoint->name, culling->name);
            is_requested = renderer_picture_save(path);
        }
        return;
    }

    if (!renderer_picture_is_pending()) {
        is_set_up = false;
        is_requested = false;
        if (++picture_index == VIEWPOINT_COUNT * CULLING_COUNT) {
            quit();
        }
    }
}
