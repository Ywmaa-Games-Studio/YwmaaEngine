#include "game_pictures.h"
#include "game_state.h"
#include "game_ui.h"

#include <core/engine.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <renderer/render_scene.h>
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

// What can put the shadows out of date. Seen from outside, where a box above the roof casts a shadow on it.
typedef enum PICTURE_CHANGE {
    PICTURE_CHANGE_SUN_TURNED,
    PICTURE_CHANGE_BOX_ADDED,
    PICTURE_CHANGE_BOX_MOVED,
    PICTURE_CHANGE_BOX_HIDDEN,
    PICTURE_CHANGE_BOX_SHOWN,
    PICTURE_CHANGE_BOX_REMOVED,
    PICTURE_CHANGE_SHADOWS_OFF,
    PICTURE_CHANGE_SHADOWS_ON,
    PICTURE_CHANGE_RESIZED,
    PICTURE_CHANGE_REBUILT,
    PICTURE_CHANGE_COUNT
} PICTURE_CHANGE;

// Also in test/pictures/main.zig.
static const char* change_names[PICTURE_CHANGE_COUNT] = {
    "sun-turned", "box-added", "box-moved", "box-hidden", "box-shown", "box-removed", "shadows-off", "shadows-on", "resized", "rebuilt",
};
#define CHANGE_VIEWPOINT 1
// Hi-Z is left out: what a removed object hid only appears a frame later.
#define CHANGE_CULLING_COUNT 2

typedef enum PICTURES_STEP {
    PICTURES_STEP_LOAD,
    // For every culling and viewpoint: set it up, wait until all has settled, save.
    PICTURES_STEP_STILL_SET_UP,
    PICTURES_STEP_STILL_SETTLE,
    PICTURES_STEP_STILL_SAVE,
    // For every change: save the first frame that has it, then one with shadows that were drawn anew.
    PICTURES_STEP_CHANGE,
    PICTURES_STEP_CHANGE_LOAD,
    PICTURES_STEP_CHANGE_SAVE,
    PICTURES_STEP_CHANGE_LOOK_AWAY,
    PICTURES_STEP_CHANGE_SAVE_REDRAWN,
    PICTURES_STEP_DONE,
} PICTURES_STEP;

static PICTURES_STEP step;
static u32 loaded_frames;
static u32 picture_index;
static u32 change_index;
static u64 step_at_frame;
static f64 started_at;
static RENDER_INSTANCE_HANDLE box;

b8 game_pictures_active(void) {
    return engine_pictures_get() != 0;
}

static void step_set(PICTURES_STEP next) {
    step = next;
    step_at_frame = renderer_frames_presented_get();
    loaded_frames = 0;
    started_at = platform_get_absolute_time();
}

static void quit(void) {
    step = PICTURES_STEP_DONE;
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
}

static void camera_place(Camera* camera, const PICTURE_VIEWPOINT* viewpoint) {
    // The characters' scene places the camera itself.
    if (engine_character_stress_get() > 0) {
        return;
    }
    camera_position_set(camera, viewpoint->position);
    camera_rotation_euler_set(camera, (Vector3){{{deg_to_rad(viewpoint->pitch_deg), deg_to_rad(viewpoint->yaw_deg), 0.0f}}});
}

static void culling_set(const PICTURE_CULLING* culling) {
    RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
    settings.culling_auto = false;
    settings.gpu_culling_enabled = culling->gpu;
    settings.hiz_occlusion_enabled = culling->hiz;
    renderer_graphics_settings_set(&settings);
}

static void shadows_set(b8 enabled) {
    RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
    settings.shadows_enabled = enabled;
    renderer_graphics_settings_set(&settings);
}

static void sun_turn(TESTBED_GAME_STATE* state, f32 azimuth_deg) {
    state->sun_azimuth_deg = azimuth_deg;
    game_sun_apply(state);
}

static Transform box_transform(f32 x) {
    return transform_from_position_rotation_scale((Vector3){{{x, 90.0f, 25.0f}}}, Quaternion_identity(), (Vector3){{{12.0f, 12.0f, 12.0f}}});
}

static b8 is_loaded(const TESTBED_GAME_STATE* state) {
    b8 is_idle = render_scene_is_world_loaded(state->scene) && job_system_is_idle();
    loaded_frames = is_idle ? loaded_frames + 1 : 0;
    if (platform_get_absolute_time() - started_at > LOADING_MAX_SECONDS) {
        PRINT_ERROR("Pictures: the scene didn't finish loading.");
        quit();
        return false;
    }
    return loaded_frames >= LOADED_FRAMES;
}

static void picture_save(const char* prefix, const char* name, const char* culling, const char* suffix) {
    char path[320];
    string_format(path, "%s/%s%s-%s%s", engine_pictures_get(), prefix, name, culling, suffix);
    renderer_picture_save(path);
}

// Returns true if something has to load before the change can be seen.
static b8 change_make(TESTBED_GAME_STATE* state, PICTURE_CHANGE change) {
    switch (change) {
        case PICTURE_CHANGE_SUN_TURNED:
            sun_turn(state, 100.0f);
            return false;
        case PICTURE_CHANGE_BOX_ADDED:
            box = render_scene_instance_add(state->scene, "pictures_box", RENDER_SCENE_BOX_RESOURCE_NAME, 0, box_transform(-20.0f));
            return true;
        case PICTURE_CHANGE_BOX_MOVED:
            render_scene_instance_transform_set(state->scene, box, box_transform(10.0f));
            return false;
        case PICTURE_CHANGE_BOX_HIDDEN:
        case PICTURE_CHANGE_BOX_SHOWN:
            render_scene_instance_visible_set(state->scene, box, change == PICTURE_CHANGE_BOX_SHOWN);
            return false;
        case PICTURE_CHANGE_BOX_REMOVED:
            render_scene_instance_remove(state->scene, box);
            return false;
        case PICTURE_CHANGE_SHADOWS_OFF:
            shadows_set(false);
            return false;
        case PICTURE_CHANGE_SHADOWS_ON:
            // The sun turned while nothing drew the shadows.
            sun_turn(state, 45.0f);
            shadows_set(true);
            return false;
        case PICTURE_CHANGE_RESIZED:
            // The same size, but everything that depends on it is created again.
            renderer_on_resized(state->width, state->height);
            return true;
        case PICTURE_CHANGE_REBUILT:
            engine_renderer_rebuild_request();
            return true;
        default:
            return false;
    }
}

void game_pictures_update(struct APPLICATION* game_instance) {
    if (!game_pictures_active() || step == PICTURES_STEP_DONE) {
        return;
    }
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    const u64 frames_since_step = renderer_frames_presented_get() - step_at_frame;
    const PICTURE_CULLING* culling = &cullings[step < PICTURES_STEP_CHANGE ? picture_index / VIEWPOINT_COUNT : change_index / PICTURE_CHANGE_COUNT];
    const PICTURE_VIEWPOINT* viewpoint = &viewpoints[step < PICTURES_STEP_CHANGE ? picture_index % VIEWPOINT_COUNT : CHANGE_VIEWPOINT];
    const char* change_name = change_names[change_index % PICTURE_CHANGE_COUNT];

    RENDERER_FRAME_STATS stats;
    renderer_frame_stats_get(&stats);
    if (stats.shadow_draws > 1) {
        PRINT_ERROR("Pictures: the shadows were drawn %u times in one frame.", stats.shadow_draws);
        quit();
        return;
    }

    switch (step) {
        case PICTURES_STEP_LOAD:
            camera_place(state->world_camera, viewpoint);
            if (started_at == 0.0) {
                started_at = platform_get_absolute_time();
            }
            if (is_loaded(state)) {
                step_set(PICTURES_STEP_STILL_SET_UP);
            }
            break;

        case PICTURES_STEP_STILL_SET_UP:
            camera_place(state->world_camera, viewpoint);
            culling_set(culling);
            step_set(PICTURES_STEP_STILL_SETTLE);
            break;

        case PICTURES_STEP_STILL_SETTLE:
            if (frames_since_step < SETTLE_FRAMES) {
                break;
            }
            if (stats.shadow_draws != 0) {
                PRINT_ERROR("Pictures: the shadows were drawn again, although nothing moves.");
                quit();
                break;
            }
            picture_save("", viewpoint->name, culling->name, "");
            step_set(PICTURES_STEP_STILL_SAVE);
            break;

        case PICTURES_STEP_STILL_SAVE:
            if (!renderer_picture_is_pending()) {
                b8 is_last = ++picture_index == VIEWPOINT_COUNT * CULLING_COUNT;
                step_set(is_last ? PICTURES_STEP_CHANGE : PICTURES_STEP_STILL_SET_UP);
            }
            break;

        case PICTURES_STEP_CHANGE:
            culling_set(culling);
            if (change_make(state, (PICTURE_CHANGE)(change_index % PICTURE_CHANGE_COUNT))) {
                step_set(PICTURES_STEP_CHANGE_LOAD);
                break;
            }
            picture_save("change-", change_name, culling->name, "");
            step_set(PICTURES_STEP_CHANGE_SAVE);
            break;

        case PICTURES_STEP_CHANGE_LOAD:
            if (is_loaded(state) && frames_since_step >= SETTLE_FRAMES) {
                picture_save("change-", change_name, culling->name, "");
                step_set(PICTURES_STEP_CHANGE_SAVE);
            }
            break;

        case PICTURES_STEP_CHANGE_SAVE:
            if (!renderer_picture_is_pending()) {
                // Other shadows are needed from there, so those from before can't be used afterwards.
                PICTURE_VIEWPOINT away = *viewpoint;
                away.position.x += 60.0f;
                camera_place(state->world_camera, &away);
                step_set(PICTURES_STEP_CHANGE_LOOK_AWAY);
            }
            break;

        case PICTURES_STEP_CHANGE_LOOK_AWAY:
            if (frames_since_step >= 1) {
                camera_place(state->world_camera, viewpoint);
                picture_save("change-", change_name, culling->name, "-redrawn");
                step_set(PICTURES_STEP_CHANGE_SAVE_REDRAWN);
            }
            break;

        case PICTURES_STEP_CHANGE_SAVE_REDRAWN:
            if (!renderer_picture_is_pending()) {
                if (++change_index == PICTURE_CHANGE_COUNT * CHANGE_CULLING_COUNT) {
                    quit();
                } else {
                    step_set(PICTURES_STEP_CHANGE);
                }
            }
            break;

        default:
            break;
    }
}
