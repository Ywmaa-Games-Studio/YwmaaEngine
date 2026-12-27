#include "game_pictures.h"
#include "debug_lines_demo.h"
#include "game_state.h"
#include "game_ui.h"

#include <core/engine.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <input/input.h>
#include <renderer/render_scene.h>
#include <renderer/shadow_map.h>
#include <renderer/renderer_frontend.h>
#include <renderer/renderer_picture.h>
#include <renderer/views/render_view_pick.h>
#include <systems/job_system.h>
#include <systems/material_system.h>
#include <systems/render_view_system.h>

// Loading is done when nothing was loading for this many frames: finished meshes start loading their textures.
#define LOADED_FRAMES 10
// Hi-Z uses the depth of the frame before, and each swapchain image has resources of its own.
#define SETTLE_FRAMES 8
// How long the camera takes to get to where the picture is taken.
#define TRAVEL_FRAMES 60u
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
    // The color of the box's material. Nothing is loaded or created for it.
    PICTURE_CHANGE_MATERIAL_CHANGED,
    // In every frame for a while, with distant shadows that may lag. They have to catch up in time after it stops.
    PICTURE_CHANGE_BOX_MOVING,
    PICTURE_CHANGE_BOX_REMOVED,
    // A shining box with holes, also in its shadow, whose inside is seen through them.
    PICTURE_CHANGE_HOLES_ADDED,
    // Without loading anything, but its shadow has to change too.
    PICTURE_CHANGE_HOLES_FILLED,
    PICTURE_CHANGE_HOLES_REMOVED,
    // A material with a shader of its own, which has holes too.
    PICTURE_CHANGE_SHADER_ADDED,
    // Without loading anything, but its shadow has to change too.
    PICTURE_CHANGE_SHADER_CHANGED,
    // One whose shader doesn't work.
    PICTURE_CHANGE_SHADER_WRONG,
    PICTURE_CHANGE_SHADER_REMOVED,
    // An object with each look, in the sun and in the shadow of a beam.
    PICTURE_CHANGE_LOOKS_ADDED,
    PICTURE_CHANGE_LOOKS_REMOVED,
    // Flags that wave, one with holes. Their shader moves their vertices.
    PICTURE_CHANGE_FLAGS_ADDED,
    // Only the time is another one, so their shadows have to follow without anything else that changed.
    PICTURE_CHANGE_FLAGS_WAVED,
    PICTURE_CHANGE_FLAGS_REMOVED,
    // A box that isn't in the picture, but its shader moves it there, where it has to be drawn and found by the pointer.
    PICTURE_CHANGE_MOVED_ADDED,
    // Back to where it is, by a value of its material.
    PICTURE_CHANGE_MOVED_BACK,
    // Outlines of something round, of hard edges, and of waving cloth with and without holes.
    PICTURE_CHANGE_OUTLINES_ADDED,
    // Wider, with another color, by values of a material.
    PICTURE_CHANGE_OUTLINES_CHANGED,
    PICTURE_CHANGE_OUTLINES_REMOVED,
    // Effects over the whole picture: one before the bloom that reads the depth, one together with tonemapping, and a last one.
    PICTURE_CHANGE_EFFECTS_ADDED,
    // Others: two before the bloom, and one after it that reads the depth.
    PICTURE_CHANGE_EFFECTS_CHANGED,
    PICTURE_CHANGE_EFFECTS_REMOVED,
    PICTURE_CHANGE_SHADOWS_OFF,
    PICTURE_CHANGE_SHADOWS_ON,
    // Debug lines, also in all changes after this one.
    PICTURE_CHANGE_LINES_SHOWN,
    // Shapes of the physics as lines, two seconds after they started to fall. Also from here on.
    PICTURE_CHANGE_PHYSICS_SHOWN,
    PICTURE_CHANGE_RESIZED,
    PICTURE_CHANGE_REBUILT,
    // The camera comes from elsewhere, so some shadows are from before it arrived.
    PICTURE_CHANGE_CAMERA_MOVED,
    PICTURE_CHANGE_CAMERA_TURNED,
    PICTURE_CHANGE_COUNT
} PICTURE_CHANGE;

// Also in test/pictures/main.zig.
static const char* change_names[PICTURE_CHANGE_COUNT] = {
    "sun-turned", "box-added", "box-moved", "box-hidden", "box-shown", "material-changed", "box-moving", "box-removed", "holes-added", "holes-filled", "holes-removed", "shader-added", "shader-changed", "shader-wrong", "shader-removed", "looks-added", "looks-removed", "flags-added", "flags-waved", "flags-removed", "moved-added", "moved-back", "outlines-added", "outlines-changed", "outlines-removed", "effects-added", "effects-changed", "effects-removed", "shadows-off", "shadows-on", "lines-shown", "physics-shown", "resized", "rebuilt", "camera-moved", "camera-turned",
};
#define HOLES_MATERIAL "pictures_holes"
#define SHADER_MATERIAL "pictures_shader"
#define MOVED_MATERIAL "pictures_moved"
#define CHANGE_VIEWPOINT 1
// Close to walls, where all cascades are seen.
#define TRAVEL_VIEWPOINT 0
// Hi-Z is left out: what a removed object hid only appears a frame later.
#define CHANGE_CULLING_COUNT 2

// Where the pointer goes, seen from outside, and whether it has to find something there.
typedef struct PICTURE_POINT {
    const char* name;
    Vector4 viewport;  // see render_view_pick_viewport_set
    i16 x, y;
    b8 is_object;
} PICTURE_POINT;

static const PICTURE_POINT points[] = {
    {"the building", {{{0}}}, 640, 360, true},
    {"the sky", {{{0}}}, 5, 5, false},
    {"the building in a small picture", {{{100, 50, 320, 180}}}, 260, 140, true},
    {"the sky in a small picture", {{{100, 50, 320, 180}}}, 102, 52, false},
    {"the building again", {{{0}}}, 640, 360, true},
    {"beside a small picture", {{{100, 50, 320, 180}}}, 640, 360, false},
};
#define POINT_COUNT (sizeof(points) / sizeof(points[0]))
// Where the shader of PICTURE_CHANGE_MOVED_ADDED moves the box to. Only the sky is there otherwise. Not the same pixel twice:
// nothing is looked up for a pointer that stays.
static const PICTURE_POINT point_moved = {"a box that its shader moved there", {{{0}}}, 192, 108, true};
static const PICTURE_POINT point_moved_back = {"the sky where a box was", {{{0}}}, 194, 108, false};
// The answer comes a frame or two later. Until then the id is one that nothing has.
#define HOVER_MAX_FRAMES 5
#define HOVER_UNKNOWN 0x00FFFFFEu

typedef enum PICTURES_STEP {
    PICTURES_STEP_LOAD,
    // For every culling and viewpoint: set it up, wait until all has settled, save.
    PICTURES_STEP_STILL_SET_UP,
    PICTURES_STEP_STILL_SETTLE,
    PICTURES_STEP_STILL_SAVE,
    // For every point: move the pointer there, and see whether it finds the right thing.
    PICTURES_STEP_POINT,
    PICTURES_STEP_POINT_FOUND,
    // For every change: save the first frame that has it, then one with shadows that were drawn anew.
    PICTURES_STEP_CHANGE,
    PICTURES_STEP_CHANGE_TRAVEL,
    PICTURES_STEP_CHANGE_CATCH_UP,
    PICTURES_STEP_CHANGE_LOAD,
    PICTURES_STEP_CHANGE_SAVE,
    PICTURES_STEP_CHANGE_LOOK_AWAY,
    PICTURES_STEP_CHANGE_SAVE_REDRAWN,
    // Some changes also move what the pointer finds.
    PICTURES_STEP_CHANGE_POINT,
    PICTURES_STEP_DONE,
} PICTURES_STEP;

static PICTURES_STEP step;
static u32 loaded_frames;
static u32 picture_index;
static u32 change_index;
static u32 point_index;
static b8 pointer_moved_at_rebuild;
static u64 step_at_frame;
static f64 started_at;
static b8 lines_shown;
static u32 travel_frame, travel_shadow_draws, change_shadow_draws;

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

static void shadow_lag_set(b8 enabled) {
    RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
    settings.shadow_lag_enabled = enabled;
    renderer_graphics_settings_set(&settings);
}

static void sun_turn(TESTBED_GAME_STATE* state, f32 azimuth_deg) {
    state->sun_azimuth_deg = azimuth_deg;
    game_sun_apply(state);
}

static void box_place(TESTBED_GAME_STATE* state, f32 x) {
    game_world_box_place(&state->world, &state->world.pictures_box, "pictures_box", (Vector3){{{x, 90.0f, 25.0f}}}, (Vector3){{{12.0f, 12.0f, 12.0f}}});
}

static void box_hidden_set(TESTBED_GAME_STATE* state, b8 is_hidden) {
    const SCENE_TREE* tree = state->world.tree;
    yworld_add(tree->world, state->world.pictures_box, tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = SCENE_BOX_MESH, .is_hidden = is_hidden});
}

// Something in the scene shows the material, so it is loaded.
static void material_values_set(const char* material_name, const char* name, const f32* values, u32 count) {
    const MATERIAL_HANDLE handle = material_acquire(material_name);
    MATERIAL* material = material_get(handle);
    if (material) {
        material_system_value_set(material, name, values, count);
    } else {
        PRINT_ERROR("Pictures: the material '%s' isn't loaded.", material_name);
    }
    material_release(handle);
}

static void box_color_set(Vector4 color) {
    material_values_set("cobblestone", "albedo", color.elements, 4);
}

static void holes_place(TESTBED_GAME_STATE* state, const char* material) {
    game_world_box_place(&state->world, &state->world.pictures_box, "pictures_box", (Vector3){{{-22.0f, 85.0f, 45.0f}}}, (Vector3){{{24.0f, 24.0f, 24.0f}}});
    game_world_material_set(&state->world, state->world.pictures_box, material);
}

static void material_number_set(const char* material_name, const char* name, f32 number) {
    material_values_set(material_name, name, &number, 1);
}

static void box_remove(TESTBED_GAME_STATE* state) {
    yworld_despawn(state->world.tree->world, state->world.pictures_box);
    state->world.pictures_box = ENTITY_HANDLE_INVALID;
}

static b8 is_loaded(const TESTBED_GAME_STATE* state) {
    b8 is_idle = game_world_is_loaded(&state->world) && job_system_is_idle();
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

static b8 change_is_travel(u32 change) {
    return change == PICTURE_CHANGE_CAMERA_MOVED || change == PICTURE_CHANGE_CAMERA_TURNED;
}

// Of a box so far away that the nearest shadows don't show it. Not when it is removed: freeing its mesh marks all objects as
// changed.
static b8 change_is_distant_box(u32 change) {
    return change == PICTURE_CHANGE_BOX_MOVED || change == PICTURE_CHANGE_BOX_HIDDEN || change == PICTURE_CHANGE_BOX_SHOWN;
}

static void pointer_move(TESTBED_GAME_STATE* state, const PICTURE_POINT* point) {
    render_view_pick_viewport_set(render_view_system_get("pick"), point->viewport);
    state->hovered_object_id = HOVER_UNKNOWN;
    EVENT_CONTEXT context = {0};
    context.data.i16[0] = point->x;
    context.data.i16[1] = point->y;
    event_fire(EVENT_CODE_MOUSE_MOVED, 0, context);
}

// Nothing is picked in a headset, and the characters stand elsewhere.
static b8 is_picking_checked(void) {
    return !input_xr_active() && engine_character_stress_get() == 0;
}

static b8 pointer_check(const TESTBED_GAME_STATE* state, const PICTURE_POINT* point) {
    u32 id = state->hovered_object_id;
    if (id != HOVER_UNKNOWN && (id != INVALID_ID) == point->is_object) {
        return true;
    }
    PRINT_ERROR("Pictures: the pointer on %s found %s.", point->name, id == HOVER_UNKNOWN ? "no answer in time" : (id == INVALID_ID ? "nothing" : "an object"));
    quit();
    return false;
}

static const PICTURE_POINT* change_point_get(u32 change) {
    if (!is_picking_checked()) return 0;
    return change == PICTURE_CHANGE_MOVED_ADDED ? &point_moved : change == PICTURE_CHANGE_MOVED_BACK ? &point_moved_back : 0;
}

static void change_next(void) {
    if (++change_index == PICTURE_CHANGE_COUNT * CHANGE_CULLING_COUNT) {
        quit();
    } else {
        step_set(PICTURES_STEP_CHANGE);
    }
}

// Returns true if something has to load before the change can be seen.
static b8 change_make(TESTBED_GAME_STATE* state, PICTURE_CHANGE change) {
    switch (change) {
        case PICTURE_CHANGE_SUN_TURNED:
            lines_shown = false;
            physics_demo_stop(&state->physics_demo);
            sun_turn(state, 100.0f);
            return false;
        case PICTURE_CHANGE_BOX_ADDED:
            box_place(state, -20.0f);
            return true;
        case PICTURE_CHANGE_BOX_MOVED:
            box_place(state, 10.0f);
            return false;
        case PICTURE_CHANGE_BOX_HIDDEN:
        case PICTURE_CHANGE_BOX_SHOWN:
            box_hidden_set(state, change == PICTURE_CHANGE_BOX_HIDDEN);
            return false;
        case PICTURE_CHANGE_MATERIAL_CHANGED:
            box_color_set((Vector4){{{1.0f, 0.1f, 0.0f, 1.0f}}});
            return false;
        case PICTURE_CHANGE_BOX_REMOVED:
            box_color_set((Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}});
            box_remove(state);
            return false;
        case PICTURE_CHANGE_HOLES_ADDED:
            holes_place(state, HOLES_MATERIAL);
            return true;
        case PICTURE_CHANGE_HOLES_FILLED:
            material_number_set(HOLES_MATERIAL, "alpha_cutoff", 0.0f);
            return false;
        case PICTURE_CHANGE_HOLES_REMOVED:
            material_number_set(HOLES_MATERIAL, "alpha_cutoff", 0.5f);
            box_remove(state);
            return false;
        case PICTURE_CHANGE_SHADER_ADDED:
            holes_place(state, SHADER_MATERIAL);
            return true;
        case PICTURE_CHANGE_SHADER_CHANGED:
            material_number_set(SHADER_MATERIAL, "gap", 0.7f);
            return false;
        case PICTURE_CHANGE_SHADER_WRONG:
            material_number_set(SHADER_MATERIAL, "gap", 0.4f);
            holes_place(state, "pictures_wrong");
            return true;
        case PICTURE_CHANGE_SHADER_REMOVED:
            box_remove(state);
            return false;
        case PICTURE_CHANGE_LOOKS_ADDED:
            game_world_example_place(&state->world, &state->world.looks, "looks", (Vector3){{{-97.0f, 67.0f, 67.0f}}}, -55.0f, 4.5f);
            return true;
        case PICTURE_CHANGE_LOOKS_REMOVED:
            game_world_example_remove(&state->world, &state->world.looks);
            return false;
        case PICTURE_CHANGE_FLAGS_ADDED:
            game_world_example_place(&state->world, &state->world.flags, "flags", (Vector3){{{-123.5f, 85.7f, 85.5f}}}, -55.0f, 1.0f);
            return true;
        case PICTURE_CHANGE_FLAGS_WAVED:
            material_system_fixed_time_set(11.0f);
            return false;
        case PICTURE_CHANGE_FLAGS_REMOVED:
            material_system_fixed_time_set(-1.0f);
            game_world_example_remove(&state->world, &state->world.flags);
            return false;
        case PICTURE_CHANGE_MOVED_ADDED:
            game_world_box_place(&state->world, &state->world.pictures_box, "pictures_box", (Vector3){{{-91.0f, 87.7f, 218.7f}}}, (Vector3){{{12.0f, 12.0f, 12.0f}}});
            game_world_material_set(&state->world, state->world.pictures_box, MOVED_MATERIAL);
            return true;
        case PICTURE_CHANGE_MOVED_BACK:
            material_number_set(MOVED_MATERIAL, "distance", 0.0f);
            return false;
        case PICTURE_CHANGE_OUTLINES_ADDED:
            material_number_set(MOVED_MATERIAL, "distance", 200.0f);
            box_remove(state);
            game_world_example_place(&state->world, &state->world.outlines, "outlines", (Vector3){{{-97.0f, 67.0f, 67.0f}}}, -55.0f, 4.5f);
            return true;
        case PICTURE_CHANGE_OUTLINES_CHANGED:
            material_number_set("outline_toon", "outline", 0.3f);
            material_values_set("outline_toon", "outline_color", (const f32[]){0.0f, 0.5f, 0.1f}, 3);
            material_number_set("outline_box", "thickness", 0.0f);
            return false;
        case PICTURE_CHANGE_OUTLINES_REMOVED:
            material_number_set("outline_toon", "outline", 0.03f);
            material_values_set("outline_toon", "outline_color", (const f32[]){0.0f, 0.0f, 0.0f}, 3);
            material_number_set("outline_box", "thickness", 4.0f);
            game_world_example_remove(&state->world, &state->world.outlines);
            return false;
        case PICTURE_CHANGE_EFFECTS_ADDED:
            game_world_picture_effects_set(&state->world, "picture_fog,picture_grade,picture_lens");
            return true;
        case PICTURE_CHANGE_EFFECTS_CHANGED:
            material_number_set("picture_fog", "distance", 200.0f);
            game_world_picture_effects_set(&state->world, "picture_ink,picture_fog,pictures_glow");
            return true;
        case PICTURE_CHANGE_EFFECTS_REMOVED:
            material_number_set("picture_fog", "distance", 120.0f);
            game_world_picture_effects_set(&state->world, "");
            return false;
        case PICTURE_CHANGE_SHADOWS_OFF:
            shadows_set(false);
            return false;
        case PICTURE_CHANGE_SHADOWS_ON:
            // The sun turned while nothing drew the shadows.
            sun_turn(state, 45.0f);
            shadows_set(true);
            return false;
        case PICTURE_CHANGE_LINES_SHOWN:
            lines_shown = true;
            return false;
        case PICTURE_CHANGE_PHYSICS_SHOWN:
            physics_demo_start(&state->physics_demo, (Vector3){{{-88.0f, 62.0f, 60.0f}}}, false);
            physics_demo_steps_run(&state->physics_demo, 120);
            return false;
        case PICTURE_CHANGE_RESIZED:
            // The same size, but everything that depends on it is created again.
            renderer_on_resized(state->width, state->height);
            return true;
        case PICTURE_CHANGE_REBUILT:
            // The pixel under the pointer is still on its way when everything is destroyed.
            pointer_move(state, &points[0]);
            pointer_moved_at_rebuild = true;
            engine_renderer_rebuild_request();
            return true;
        default:
            return false;
    }
}

static void pictures_step(struct APPLICATION* game_instance) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    // A rebuild of the renderer starts counting again.
    step_at_frame = YMIN(step_at_frame, renderer_frames_presented_get());
    const u64 frames_since_step = renderer_frames_presented_get() - step_at_frame;
    const PICTURE_CULLING* culling = &cullings[step < PICTURES_STEP_CHANGE ? picture_index / VIEWPOINT_COUNT : change_index / PICTURE_CHANGE_COUNT];
    const u32 change = change_index % PICTURE_CHANGE_COUNT;
    const PICTURE_VIEWPOINT* viewpoint = &viewpoints[step < PICTURES_STEP_CHANGE ? picture_index % VIEWPOINT_COUNT : (change_is_travel(change) ? TRAVEL_VIEWPOINT : CHANGE_VIEWPOINT)];
    const char* change_name = change_names[change];

    RENDERER_FRAME_STATS stats;
    renderer_frame_stats_get(&stats);
    if (stats.shadow_draws > SHADOW_MAP_CASCADE_COUNT) {
        PRINT_ERROR("Pictures: %u shadow cascades were drawn in one frame, so some more than once.", stats.shadow_draws);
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
            // Only the first frame after a change shows whether the renderer noticed it.
            shadow_lag_set(false);
            step_set(PICTURES_STEP_STILL_SETTLE);
            break;

        case PICTURES_STEP_STILL_SETTLE:
            camera_place(state->world_camera, viewpoint);  // In case someone uses the keyboard or mouse meanwhile.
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
                step_set(!is_last ? PICTURES_STEP_STILL_SET_UP : (is_picking_checked() ? PICTURES_STEP_POINT : PICTURES_STEP_CHANGE));
            }
            break;

        case PICTURES_STEP_POINT:
            camera_place(state->world_camera, &viewpoints[CHANGE_VIEWPOINT]);
            pointer_move(state, &points[point_index]);
            step_set(PICTURES_STEP_POINT_FOUND);
            break;

        case PICTURES_STEP_POINT_FOUND:
            camera_place(state->world_camera, &viewpoints[CHANGE_VIEWPOINT]);
            if (state->hovered_object_id == HOVER_UNKNOWN && frames_since_step < HOVER_MAX_FRAMES) {
                break;
            }
            if (pointer_check(state, &points[point_index])) {
                PRINT_INFO("Pictures: the pointer on %s was right after %llu frames.", points[point_index].name, (unsigned long long)frames_since_step);
                step_set(++point_index == POINT_COUNT ? PICTURES_STEP_CHANGE : PICTURES_STEP_POINT);
            }
            break;

        case PICTURES_STEP_CHANGE:
            culling_set(culling);
            change_shadow_draws = 0;
            if (change == PICTURE_CHANGE_BOX_MOVING) {
                shadow_lag_set(true);
            }
            if (change_is_travel(change) || change == PICTURE_CHANGE_BOX_MOVING) {
                travel_frame = 0;
                travel_shadow_draws = 0;
                step_set(PICTURES_STEP_CHANGE_TRAVEL);
                break;
            }
            camera_place(state->world_camera, viewpoint);
            if (change_make(state, (PICTURE_CHANGE)change)) {
                step_set(PICTURES_STEP_CHANGE_LOAD);
                break;
            }
            picture_save("change-", change_name, culling->name, "");
            step_set(PICTURES_STEP_CHANGE_SAVE);
            break;

        case PICTURES_STEP_CHANGE_TRAVEL: {
            travel_shadow_draws += travel_frame > 1 ? stats.shadow_draws : 0;  // The jump to the start needs all of them.
            f32 left = 1.0f - (f32)(++travel_frame) / (f32)TRAVEL_FRAMES;
            if (change == PICTURE_CHANGE_BOX_MOVING) {
                camera_place(state->world_camera, viewpoint);
                box_place(state, -20.0f + 30.0f * left);
                if (travel_frame == TRAVEL_FRAMES) {
                    if (travel_shadow_draws == 0 || (travel_shadow_draws > TRAVEL_FRAMES * 5 / 4 && engine_character_stress_get() == 0)) {
                        PRINT_ERROR("Pictures: %u shadow cascades were drawn while a distant box moved for %u frames.", travel_shadow_draws, TRAVEL_FRAMES);
                        quit();
                        break;
                    }
                    step_set(PICTURES_STEP_CHANGE_CATCH_UP);
                }
                break;
            }
            PICTURE_VIEWPOINT on_the_way = *viewpoint;
            if (change == PICTURE_CHANGE_CAMERA_MOVED) {
                on_the_way.position.x -= 40.0f * left;
                on_the_way.position.y += 15.0f * left;
            } else {
                on_the_way.yaw_deg += 90.0f * left;
            }
            if (travel_frame < TRAVEL_FRAMES) {
                camera_place(state->world_camera, &on_the_way);
                break;
            }
            // Drawing them all in every frame would look right too. The characters' scene places the camera itself.
            if (engine_character_stress_get() == 0 && (travel_shadow_draws == 0 || travel_shadow_draws > TRAVEL_FRAMES)) {
                PRINT_ERROR("Pictures: %u shadow cascades were drawn while the camera moved for %u frames.", travel_shadow_draws, TRAVEL_FRAMES);
                quit();
                break;
            }
            camera_place(state->world_camera, viewpoint);
            picture_save("change-", change_name, culling->name, "");
            step_set(PICTURES_STEP_CHANGE_SAVE);
            break;
        }

        case PICTURES_STEP_CHANGE_CATCH_UP:
            camera_place(state->world_camera, viewpoint);
            if (frames_since_step >= SHADOW_MAP_CACHE_MAX_FRAMES_LATE) {
                picture_save("change-", change_name, culling->name, "");
                step_set(PICTURES_STEP_CHANGE_SAVE);
            }
            break;

        case PICTURES_STEP_CHANGE_LOAD:
            camera_place(state->world_camera, viewpoint);
            if (is_loaded(state) && frames_since_step >= SETTLE_FRAMES) {
                if (pointer_moved_at_rebuild && is_picking_checked() && !pointer_check(state, &points[0])) {
                    break;
                }
                pointer_moved_at_rebuild = false;
                picture_save("change-", change_name, culling->name, "");
                step_set(PICTURES_STEP_CHANGE_SAVE);
            }
            break;

        case PICTURES_STEP_CHANGE_SAVE:
            change_shadow_draws += stats.shadow_draws;
            if (!renderer_picture_is_pending()) {
                shadow_lag_set(false);
                if (change_is_distant_box(change) && engine_character_stress_get() == 0 &&
                    (change_shadow_draws == 0 || change_shadow_draws == SHADOW_MAP_CASCADE_COUNT)) {
                    PRINT_ERROR("Pictures: %u shadow cascades were drawn for %s, which only the distant ones show.", change_shadow_draws, change_name);
                    quit();
                    break;
                }
                // Other shadows are needed from there, and for that sun, so those from before can't be used afterwards.
                // Either would do. With both, not noticing one of them can't spoil the pictures to compare with, too.
                PICTURE_VIEWPOINT away = *viewpoint;
                away.position.x += 120.0f;
                camera_place(state->world_camera, &away);
                sun_turn(state, state->sun_azimuth_deg + 90.0f);
                step_set(PICTURES_STEP_CHANGE_LOOK_AWAY);
            }
            break;

        case PICTURES_STEP_CHANGE_LOOK_AWAY:
            if (frames_since_step >= 1) {
                camera_place(state->world_camera, viewpoint);
                sun_turn(state, state->sun_azimuth_deg - 90.0f);
                picture_save("change-", change_name, culling->name, "-redrawn");
                step_set(PICTURES_STEP_CHANGE_SAVE_REDRAWN);
            }
            break;

        case PICTURES_STEP_CHANGE_SAVE_REDRAWN:
            if (!renderer_picture_is_pending()) {
                const PICTURE_POINT* point = change_point_get(change);
                if (point) {
                    pointer_move(state, point);
                    step_set(PICTURES_STEP_CHANGE_POINT);
                } else {
                    change_next();
                }
            }
            break;

        case PICTURES_STEP_CHANGE_POINT:
            camera_place(state->world_camera, viewpoint);
            if (state->hovered_object_id == HOVER_UNKNOWN && frames_since_step < HOVER_MAX_FRAMES) {
                break;
            }
            if (pointer_check(state, change_point_get(change))) {
                change_next();
            }
            break;

        default:
            break;
    }
}

void game_pictures_update(struct APPLICATION* game_instance) {
    if (!game_pictures_active() || step == PICTURES_STEP_DONE) {
        return;
    }
    pictures_step(game_instance);
    if (lines_shown) {
        debug_lines_demo();
    }
}
