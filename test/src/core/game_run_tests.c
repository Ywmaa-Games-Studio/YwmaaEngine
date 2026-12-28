// A scene that is played with the project's own code, without a window.
#include "game_run_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/game_run.h>
#include <core/plugin_schedule.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math/ymath.h>
#include <physics/yphysics.h>
#include <scene/scene_physics.h>
#include <scene/scene_tree.h>
#include <string.h>

#define FOLDER ".zig-cache/game_run_test"
#define SCENE "res://run.y_scene"

static const char scene_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000001\"\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Runner\" parent=\"1\"]\n"
    "Transform = { position = [1.0, 0.0, 0.0] }\n"
    "RUNNER = { speed = 2.0 }\n\n"
    "[entity id=\"3\" name=\"Eye\" parent=\"2\"]\n"
    "Camera = { is_active = true }\n"
    "Transform = {}\n";

typedef struct RUNNER {
    f32 speed;
} RUNNER;
YPROPERTY_STRUCT(RUNNER, ((RUNNER){.speed = 1.0f}), YPROPERTY_F32(RUNNER, speed, YPROP_ALL));

//START A game
static COMPONENT_ID runner;
static u32 starts, updates, systems, late_systems, stops;
static b8 start_says_no, start_makes_circle;
static f32 seen_late;  // where the runner is drawn, as the last stages see it

static b8 types_register(struct YWORLD* world) {
    runner = yworld_component_register(world, &COMPONENT_DESC_OF(RUNNER, .properties = YSTRUCT_OF(RUNNER)));
    return runner != COMPONENT_ID_INVALID;
}

static f32* runner_place(const GAME* game, b8 is_drawn) {
    f32* result = 0;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {runner, game->tree->transform, game->tree->world_transform}});
    while (yquery_next(&query)) {
        TRANSFORM_COMP* places = yquery_column(&query, game->tree->transform);
        WORLD_TRANSFORM_COMP* drawn = yquery_column(&query, game->tree->world_transform);
        if (query.count) result = is_drawn ? &drawn[0].matrix.data[12] : &places[0].position.x;
        if (!is_drawn) yquery_tag_add(&query, game->tree->dirty);
    }
    return result;
}

static void runners_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    const GAME* game = context->frame_user_data;
    ++systems;
    *runner_place(game, false) += 100.0f * context->delta_time;
}

static void late_look(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    ++late_systems;
    seen_late = *runner_place(context->frame_user_data, true);
}

static b8 start(GAME* game) {
    ++starts;
    if (start_says_no) return false;
    game->state = &starts;
    plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "late_look", .stage = STAGE_PRE_RENDER, .fn = late_look, .reads = {runner, game->tree->world_transform}, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD});
    if (start_makes_circle) {
        plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "one", .stage = STAGE_PRE_PHYSICS, .fn = runners_run, .before = {"two"}, .after = {"two"}, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD});
    }
    return plugin_schedule_handle_is_valid(plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "two", .stage = STAGE_PRE_PHYSICS, .fn = runners_run, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
}

static void update(GAME* game) {
    ++updates;
    *runner_place(game, false) += game->delta_time;
    if (game->state != &starts || game->frame == 9) game->quits = true;
}

static void stop(GAME* game) {
    if (entity_handle_is_valid(game->scene) && game->tree) ++stops;
}

static const GAME_LIB library = {.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .start = start, .update = update, .stop = stop};
//END A game

static b8 begin(void) {
    starts = updates = systems = late_systems = stops = 0;
    start_says_no = start_makes_circle = false;
    return yname_system_init() && filesystem_create_parent_folders(FOLDER "/assets/x") && vfs_mount("res", FOLDER "/assets", false) &&
           filesystem_write_file(SCENE, scene_text, strlen(scene_text));
}

static u8 games_run(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(starts == 1 && updates == 0 && game_run_has_camera(&run));
    game_run_update(&run, 0.5f);
    // What update and the systems moved is where it is drawn in the same frame: 1 + 0.5 + 50.
    expect_float_to_be(51.5f, seen_late);
    expect_float_to_be(51.5f, *runner_place(&run.game, true));
    while (!run.game.quits) game_run_update(&run, 0.5f);
    expect_to_be_true(updates == 10 && systems == 10 && late_systems == 10 && run.game.frame == 10 && run.game.time == 5.0);
    game_run_stop(&run);
    game_run_stop(&run);
    game_run_update(&run, 0.5f);
    expect_to_be_true(stops == 1 && updates == 10 && !game_run_has_camera(&run));
    // Again, from the file.
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(run.game.frame == 0 && !run.game.quits && *runner_place(&run.game, true) == 1.0f);
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

static u8 games_without_code_run(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE}));
    for (u32 i = 0; i < 3; ++i) game_run_update(&run, 0.1f);
    expect_to_be_true(run.game.frame == 3 && !run.game.quits && updates == 0);
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

static u8 games_that_cannot_start(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    start_says_no = true;
    expect_to_be_false(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(starts == 1 && stops == 0 && !run.game.tree);
    start_says_no = false;
    expect_to_be_false(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://nothing.y_scene", .library = &library}));
    expect_to_be_true(starts == 1 && !run.game.tree);
    // Systems that wait for each other end the game, and don't write an error in every frame.
    start_makes_circle = true;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    game_run_update(&run, 0.1f);
    expect_to_be_true(run.game.quits && systems == 0);
    game_run_stop(&run);
    expect_to_be_true(stops == 1);
    vfs_unmount("res");
    return true;
}

//START A game with physics
static const char fall_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000002\"\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Floor\" parent=\"1\"]\n"
    "Collider = { size = [20.0, 1.0, 20.0] }\n"
    "Transform = { position = [0.0, -0.5, 0.0] }\n\n"
    "[entity id=\"3\" name=\"Box\" parent=\"1\"]\n"
    "Collider = {}\n"
    "RigidBody = {}\n"
    "Transform = { position = [0.0, 3.0, 0.0] }\n\n"
    "[entity id=\"4\" name=\"Door\" parent=\"1\"]\n"
    "Collider = { size = [1.0, 1.0, 1.0] }\n"
    "Transform = { position = [0.0, 1.0, 0.0] }\n"
    "TriggerArea = {}\n";

static u32 fixed_updates, fixed_before, fixed_after, frames_before, frames_after, enters_in_steps, enters_in_frames;
static b8 is_in_order;
static f32 height_before;

static ENTITY_HANDLE box_find(const GAME* game) {
    ENTITY_HANDLE box = ENTITY_HANDLE_INVALID;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {game->tree->rigid_body}});
    while (yquery_next(&query)) box = query.entities[0];
    return box;
}

static f32 box_height(const GAME* game) {
    return ((const TRANSFORM_COMP*)yworld_get(game->tree->world, box_find(game), game->tree->transform))->position.y;
}

static u32 enters_count(const GAME* game) {
    u32 count, enters = 0;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) enters += events[i].kind == PHYSICS_EVENT_ENTER && entity_handle_equals(events[i].body, box_find(game));
    return enters;
}

static void before_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    const GAME* game = context->frame_user_data;
    if (user_data) {
        ++frames_before;
        is_in_order &= frames_before == frames_after + 1 && context->delta_time == 0.05f;
        return;
    }
    ++fixed_before;
    height_before = box_height(game);
    is_in_order &= fixed_before == fixed_updates && fixed_after == fixed_before - 1 && context->delta_time > 0.0166f && context->delta_time < 0.0167f;
}

static void after_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    const GAME* game = context->frame_user_data;
    if (user_data) {
        ++frames_after;
        is_in_order &= frames_before == frames_after && context->delta_time == 0.05f;
        return;
    }
    ++fixed_after;
    is_in_order &= fixed_after == fixed_before && (fixed_after > 20 || box_height(game) < height_before || !yphysics_is_available());
}

static b8 fall_start(GAME* game) {
    fixed_updates = fixed_before = fixed_after = frames_before = frames_after = enters_in_steps = enters_in_frames = 0;
    is_in_order = true;
    b8 ok = true;
    for (u32 i = 0; i < 2; ++i) {
        struct PLUGIN_SCHEDULE* schedule = i ? game->schedule : game->fixed_schedule;
        void* is_frame = i ? &is_in_order : 0;
        ok &= plugin_schedule_handle_is_valid(plugin_schedule_add(schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "before", .stage = STAGE_PRE_PHYSICS, .fn = before_run, .user_data = is_frame, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
        ok &= plugin_schedule_handle_is_valid(plugin_schedule_add(schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "after", .stage = STAGE_POST_PHYSICS, .fn = after_run, .user_data = is_frame, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
    }
    return ok;
}

static void fall_fixed_update(GAME* game) {
    ++fixed_updates;
    enters_in_steps += enters_count(game);
    is_in_order &= game->step == fixed_updates - 1 && game->delta_time == scene_physics_step_time(game->physics);
}

static void fall_update(GAME* game) {
    enters_in_frames += enters_count(game);
    is_in_order &= game->delta_time == 0.05f;
}

static u8 games_with_physics_run(void) {
    static const GAME_LIB fall = {.api_version = GAME_LIB_API_VERSION, .start = fall_start, .update = fall_update, .fixed_update = fall_fixed_update};
    expect_to_be_true(begin() && filesystem_write_file(SCENE, fall_text, strlen(fall_text)));
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &fall}));
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(is_in_order && fixed_updates >= 119 && fixed_updates <= 120 && run.game.step == fixed_updates && fixed_after == fixed_updates && frames_after == 40);
    if (yphysics_is_available()) {
        expect_to_be_true(yabs(box_height(&run.game) - 0.5f) < 0.03f);
        expect_to_be_true(enters_in_steps == 1 && enters_in_frames == 1);
    }
    // Only a step: nobody's `update`.
    game_run_step(&run);
    expect_to_be_true(frames_after == 40 && fixed_updates == run.game.step && fixed_after == run.game.step);
    game_run_stop(&run);
    // On the moon, with other steps.
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .physics = {.has_gravity = true, .gravity = {{{0, 1, 0}}}, .steps_per_second = 100}}));
    for (u32 i = 0; i < 20; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(run.game.step == 100 && (!yphysics_is_available() || box_height(&run.game) > 3.4f));
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

// The next level, the same one again, and one that isn't there.
static u8 scenes_change(void) {
    expect_to_be_true(begin() && filesystem_write_file("res://next.y_scene", fall_text, strlen(fall_text)));
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE}));
    GAME* game = &run.game;
    const ENTITY_HANDLE first = game->scene;
    YWORLD_STATS stats;
    yworld_stats(game->tree->world, &stats);
    const u32 count = stats.entity_count;
    expect_to_be_false(game_scene_change(game, "res://nothing.y_scene"));
    expect_to_be_true(entity_handle_equals(game->scene, first) && !strcmp(game->scene_path, SCENE));
    expect_to_be_true(game_scene_change(game, 0));
    expect_to_be_true(!yworld_is_alive(game->tree->world, first) && game_run_has_camera(&run));
    yworld_stats(game->tree->world, &stats);
    expect_to_be_true(stats.entity_count == count);
    game_run_update(&run, 0.1f);
    expect_to_be_true(game_scene_change(game, "res://next.y_scene"));
    expect_to_be_true(!game_run_has_camera(&run) && !strcmp(game->scene_path, "res://next.y_scene"));
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(!yphysics_is_available() || yabs(box_height(game) - 0.5f) < 0.03f);
    // The box is above again, with nothing left of its fall.
    expect_to_be_true(game_scene_change(game, 0) && box_height(game) == 3.0f);
    // While it is paused, nothing falls, nobody steps and no old events are told.
    game->is_paused = true;
    const u64 step = game->step;
    for (u32 i = 0; i < 20; ++i) {
        game_run_update(&run, 0.05f);
        expect_to_be_true(enters_count(game) == 0);
    }
    expect_to_be_true(game->step == step && box_height(game) == 3.0f && game->frame == 61);
    game->is_paused = false;
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(game->step > step && (!yphysics_is_available() || yabs(box_height(game) - 0.5f) < 0.03f));
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}
//END A game with physics

void game_run_register_tests(void) {
    test_manager_register_test(scenes_change, "Game: another scene in the place of the first, the same again, and a pause");
    test_manager_register_test(games_with_physics_run, "Game: bodies fall, with fixed_update and both schedules in their order");
    test_manager_register_test(games_run, "Game: a scene is played with start, update, systems and stop");
    test_manager_register_test(games_without_code_run, "Game: a scene is played without a library");
    test_manager_register_test(games_that_cannot_start, "Game: one that can't start leaves nothing behind");
}
