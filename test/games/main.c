// The games of this repository, played to the end without a window: games/gem_run by a small bot that presses keys.
#include "../../games/gem_run/src/gem_run.h"
#include "../src/expect.h"

#include <core/game_run.h>
#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math/ymath.h>
#include <physics_jolt_plugin_main.h>
#include <stdio.h>
#include <systems/job_system.h>

#define STEP (1.0f / 60.0f)
#define USER_FOLDER ".zig-cache/games_test"

b8 gem_run_create(GAME_LIB* out_library);

static GAME_RUN run;

static GEM_RUN* state(void) { return run.game.state; }

static void frame(void) {
    game_run_update(&run, STEP);
    input_update(0);
}

static void key_tap(E_KEYS key) {
    input_process_key(key, true);
    frame();
    input_process_key(key, false);
    frame();
}

static Vector3 player_place(void) { return place_get(&run.game, state()->player); }

static void walk(f32 x, f32 z) {
    input_process_key(KEY_D, x > 0.1f);
    input_process_key(KEY_A, x < -0.1f);
    input_process_key(KEY_S, z > 0.1f);
    input_process_key(KEY_W, z < -0.1f);
}

// How far away, sideways, is what crosses the way at `z`.
static f32 hazard_distance(f32 x, f32 z) {
    const SCENE_TREE* tree = run.game.tree;
    f32 result = 100.0f;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {components.hazard, components.mover, tree->world_transform}});
    while (yquery_next(&query)) {
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) {
            const f32* place = &places[i].matrix.data[12];
            if (yabs(place[2] - z) < 0.6f) result = yabs(place[0] - x);
        }
    }
    return result;
}

typedef struct STOP {
    f32 x, z;
    f32 hazard_z;  // It waits in front of what crosses there until that goes away. 0: nothing does.
    b8 jumps;
} STOP;

static b8 walk_to(const STOP* stop) {
    f32 before = 0.0f;
    for (u32 i = 0; i < 60 * 15; ++i) {
        const Vector3 place = player_place();
        const f32 x = stop->x - place.x, z = stop->z - place.z;
        if ((yabs(x) < 0.15f && yabs(z) < 0.15f) || state()->screen != SCREEN_PLAY) {
            walk(0.0f, 0.0f);
            frame();
            return true;
        }
        const f32 distance = stop->hazard_z != 0.0f ? hazard_distance(place.x, stop->hazard_z) : 100.0f;
        const b8 waits = place.z > stop->hazard_z + 1.1f && place.z < stop->hazard_z + 1.7f && (distance < 1.2f || distance < before);
        before = distance;
        walk(waits ? 0.0f : x, waits ? 0.0f : z);
        input_process_key(KEY_SPACE, stop->jumps && i % 40 == 20);
        frame();
        input_process_key(KEY_SPACE, false);
    }
    walk(0.0f, 0.0f);
    printf("The bot is stuck at %.1f %.1f %.1f on its way to %.1f %.1f.\n", player_place().x, player_place().y, player_place().z, stop->x, stop->z);
    return false;
}

static b8 walk_all(const STOP* stops, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        if (!walk_to(&stops[i])) return false;
    }
    return true;
}
#define WALK_ALL(...) walk_all((const STOP[]){__VA_ARGS__}, sizeof((const STOP[]){__VA_ARGS__}) / sizeof(STOP))

static Vector3 platform_place(void) {
    const SCENE_TREE* tree = run.game.tree;
    Vector3 result = {0};
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {components.mover, tree->rigid_body, tree->world_transform}});
    while (yquery_next(&query)) {
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        if (query.count) result = (Vector3){{{places[0].matrix.data[12], places[0].matrix.data[13], places[0].matrix.data[14]}}};
    }
    return result;
}

// Until it comes there, not when it goes away from there.
static b8 platform_wait(f32 z) {
    f32 before = 0.0f;
    for (u32 i = 0; i < 60 * 15; ++i) {
        const f32 distance = yabs(platform_place().z - z);
        if (distance < 0.25f && distance < before) return true;
        before = distance;
        frame();
    }
    printf("The platform doesn't come.\n");
    return false;
}

static u8 won(void) {
    key_tap(KEY_ENTER);
    expect_to_be_true(state()->screen == SCREEN_PLAY && state()->gem_count == 11 && state()->lives == START_LIVES);
    expect_to_be_true(WALK_ALL({-3.0f, -2.0f}, {0.0f, -3.5f}, {3.0f, -2.0f}, {0.0f, -3.5f}));
    expect_to_be_true(state()->gems == 3 && state()->score == 300);
    // Around the bar.
    expect_to_be_true(WALK_ALL({0.0f, -11.5f, -9.0f}, {0.0f, -13.4f}, {-4.9f, -13.6f}, {-4.9f, -16.0f}, {-4.9f, -13.6f}, {4.9f, -13.6f}, {4.9f, -22.4f}, {0.0f, -22.4f}));
    expect_to_be_true(state()->gems == 7);
    expect_to_be_true(platform_wait(-24.7f) && WALK_ALL({0.0f, -24.7f}));
    // It takes the player along.
    expect_to_be_true(platform_wait(-29.3f));
    expect_to_be_true(yabs(platform_place().z - player_place().z) < 0.5f);
    expect_to_be_true(state()->gems == 8);
    expect_to_be_true(WALK_ALL({0.0f, -32.2f}, {4.0f, -32.2f}, {4.0f, -35.7f, -34.0f}, {-4.0f, -35.7f}, {-4.0f, -39.5f, -37.5f}, {0.0f, -40.4f}));
    expect_to_be_true(state()->gems == 10);
    expect_to_be_true(WALK_ALL({0.0f, -46.0f, 0.0f, true}));
    // The gate wants all of them.
    walk_to(&(STOP){0.0f, -49.0f});
    expect_to_be_true(state()->screen == SCREEN_PLAY && state()->message_seconds > 0.0f);
    expect_to_be_true(WALK_ALL({0.0f, -46.0f}, {-2.5f, -46.0f}, {0.0f, -46.0f}, {0.0f, -49.0f}));
    expect_to_be_true(state()->screen == SCREEN_WON && state()->gems == 11 && state()->lives == START_LIVES);
    expect_to_be_true(state()->score > 1100 + START_LIVES * LIFE_POINTS && state()->is_new_best && state()->best == state()->score);
    printf("Gem Run: the bot won after %.0f seconds with %d points.\n", state()->seconds, state()->score);
    return true;
}

static u8 paused_and_lost(void) {
    const i32 best = state()->best;
    key_tap(KEY_ENTER);
    expect_to_be_true(state()->screen == SCREEN_PLAY && state()->score == 0 && state()->gems == 0 && gems_count(&run.game) == 11);
    key_tap(KEY_ESCAPE);
    const f32 seconds = state()->seconds;
    const Vector3 place = platform_place();
    for (u32 i = 0; i < 30; ++i) frame();
    expect_to_be_true(state()->screen == SCREEN_PAUSE && state()->seconds == seconds && platform_place().z == place.z);
    key_tap(KEY_ESCAPE);
    expect_to_be_true(state()->screen == SCREEN_PLAY);
    // Over the edge, three times.
    walk(1.0f, 0.0f);
    for (u32 i = 0; i < 60 * 30 && state()->screen == SCREEN_PLAY; ++i) frame();
    walk(0.0f, 0.0f);
    expect_to_be_true(state()->screen == SCREEN_LOST && state()->lives == 0 && state()->best == best);
    // From here it goes on, too.
    key_tap(KEY_ENTER);
    expect_to_be_true(state()->screen == SCREEN_PLAY && state()->lives == START_LIVES);
    // What is red costs a life, and then nothing for a moment.
    walk_to(&(STOP){0.0f, -3.5f});
    walk(0.0f, -1.0f);
    for (u32 i = 0; i < 60 * 3 && state()->lives == START_LIVES && player_place().z > -9.0f; ++i) frame();
    walk(0.0f, 0.0f);
    for (u32 i = 0; i < 60 * 3 && state()->lives == START_LIVES; ++i) frame();
    expect_to_be_true(state()->lives == START_LIVES - 1 && player_place().y > -1.0f && state()->safe_seconds > 1.0f);
    return true;
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    JOB_SYSTEM_CONFIG jobs = {.frame_worker_count = 3, .io_worker_count = 1};
    u64 jobs_size = 0;
    if (!job_system_init(&jobs_size, 0, &jobs)) return 1;
    void* jobs_state = yallocate_aligned(jobs_size, 64, MEMORY_TAG_ENGINE);
    if (!job_system_init(&jobs_size, jobs_state, &jobs)) return 1;
    INPUT_STATE* input = input_state_create();
    input_state_set_current(input);
    input_process_focus_gained();
    plugin_builtin_register("physics_jolt", physics_jolt_create);
    PRINT_DEBUG("Nothing is drawn, so no models are loaded, and the Animator says so.");
    remove(USER_FOLDER "/best.txt");
    GAME_LIB library = {0};
    b8 ok = filesystem_create_parent_folders(USER_FOLDER "/x") && vfs_mount("user", USER_FOLDER, false) && vfs_mount("res", "games/gem_run/assets", false) && vfs_mount("engine", "assets", false) &&
            gem_run_create(&library) && game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .library = &library, .leaves_audio_output_closed = true});
    ok = ok && won() == true && paused_and_lost() == true;
    if (!ok) PRINT_ERROR("[FAILED]: Gem Run can't be played.");
    game_run_stop(&run);
    vfs_unmount("engine");
    vfs_unmount("res");
    vfs_unmount("user");
    input_state_set_current(0);
    input_state_destroy(input);
    job_system_shutdown(jobs_state);
    yfree(jobs_state);
    return ok ? 0 : 1;
}
