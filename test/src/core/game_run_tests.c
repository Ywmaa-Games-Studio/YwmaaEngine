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

void game_run_register_tests(void) {
    test_manager_register_test(games_run, "Game: a scene is played with start, update, systems and stop");
    test_manager_register_test(games_without_code_run, "Game: a scene is played without a library");
    test_manager_register_test(games_that_cannot_start, "Game: one that can't start leaves nothing behind");
}
