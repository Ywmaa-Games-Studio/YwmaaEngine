#include "game_run.h"

#include "core/logger.h"
#include "core/plugin_schedule.h"
#include "scene/scene_file.h"
#include "scene/scene_switch.h"
#include "scene/scene_tree.h"

#include <stdio.h>

static void clear(GAME_RUN* run) {
    if (run->game.schedule) plugin_schedule_destroy(run->game.schedule);
    if (run->game.fixed_schedule) plugin_schedule_destroy(run->game.fixed_schedule);
    scene_animation_destroy(run->game.animation);
    scene_audio_destroy(run->game.audio);
    scene_physics_destroy(run->game.physics);
    scene_surroundings_destroy(&run->surroundings);
    if (run->game.tree) scene_tree_destroy(run->game.tree);
    *run = (GAME_RUN){0};
}

static void stages_run(GAME* game, struct PLUGIN_SCHEDULE* schedule, u32 first, u32 last) {
    const PLUGIN_SCHEDULE_RUN_PARAMS params = {.world = game->tree->world, .delta_time = game->is_paused ? 0.0f : game->delta_time, .frame_index = schedule == game->schedule ? game->frame : game->step, .frame_user_data = game};
    for (u32 stage = first; stage <= last; ++stage) {
        if (plugin_schedule_run_stage(schedule, (E_PLUGIN_SCHEDULE_STAGE)stage, &params)) continue;
        // Such as two systems that both have to be before the other. It would be the same in every frame.
        PRINT_ERROR("The game's systems of the stage %s can't run. The game ends.", plugin_schedule_stage_name((E_PLUGIN_SCHEDULE_STAGE)stage));
        game->quits = true;
        return;
    }
}

static void step_begin(SCENE_PHYSICS* physics, void* user_data) {
    GAME_RUN* run = user_data;
    GAME* game = &run->game;
    if (game->quits) return;
    game->delta_time = scene_physics_step_time(physics);
    if (run->library->fixed_update) run->library->fixed_update(game);
    stages_run(game, game->fixed_schedule, STAGE_INPUT, STAGE_PRE_PHYSICS);
}

static void step_end(SCENE_PHYSICS* physics, void* user_data) {
    GAME_RUN* run = user_data;
    GAME* game = &run->game;
    (void)physics;
    if (!game->quits) stages_run(game, game->fixed_schedule, STAGE_PHYSICS, STAGE_RENDER_EXTRACT);
    ++game->step;
}

b8 game_run_start(GAME_RUN* run, const GAME_RUN_CONFIG* config) {
    static const GAME_LIB none = {0};
    *run = (GAME_RUN){.library = config->library ? config->library : &none};
    GAME* game = &run->game;
    game->render_scene = config->render_scene;
    game->camera = config->camera;
    game->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = config->render_scene, .camera = config->camera});
    game->schedule = plugin_schedule_create(0);
    game->fixed_schedule = plugin_schedule_create(0);
    SCENE_PHYSICS_CONFIG physics = config->physics;
    physics.tree = game->tree;
    physics.before_step = step_begin;
    physics.after_step = step_end;
    physics.user_data = run;
    if (game->tree) game->physics = scene_physics_create(&physics);
    if (game->tree) game->audio = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = game->tree, .camera = config->camera, .leaves_output_closed = config->leaves_audio_output_closed});
    if (game->tree) game->animation = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = game->tree, .render_scene = config->render_scene, .audio = game->audio, .camera = config->camera});
    const char* problem = 0;
    if (!game->physics || !game->audio || !game->animation || !game->schedule || !game->fixed_schedule) problem = "there is no memory";
    // First, so that the scene's components have their types.
    else if (run->library->types_register && !run->library->types_register(game->tree->world)) problem = "its library couldn't register its component types";
    if (!problem) {
        game->scene = scene_file_load(game->tree, config->scene_path, ENTITY_HANDLE_INVALID);
        if (!entity_handle_is_valid(game->scene)) problem = "its scene couldn't be loaded";
    }
    if (!problem) {
        snprintf(game->scene_path, sizeof(game->scene_path), "%s", config->scene_path);
        // `start` can already ask where things are.
        scene_tree_update(game->tree);
        if (run->library->start && !run->library->start(game)) problem = "its library's start said no";
    }
    if (!problem) return true;
    PRINT_ERROR("The game can't start: %s.", problem);
    clear(run);
    return false;
}

void game_run_update(GAME_RUN* run, f32 delta_time) {
    GAME* game = &run->game;
    if (!game->tree) return;
    game->delta_time = delta_time;
    game->time += delta_time;
    if (run->library->update) run->library->update(game);
    stages_run(game, game->schedule, STAGE_INPUT, STAGE_PRE_PHYSICS);
    scene_physics_update(game->physics, game->is_paused ? 0.0f : delta_time);
    game->delta_time = delta_time;
    stages_run(game, game->schedule, STAGE_PHYSICS, STAGE_TRANSFORM);
    scene_switches_update(game->tree, game->physics);
    scene_tree_update(game->tree);
    scene_animation_update(game->animation, game->is_paused ? 0.0f : delta_time);
    scene_surroundings_update(&run->surroundings, game->tree, game->scene, game->render_scene);
    stages_run(game, game->schedule, STAGE_PRE_RENDER, STAGE_RENDER_EXTRACT);
    scene_audio_update(game->audio, delta_time);
    ++game->frame;
}

b8 game_scene_change(GAME* game, const char* path) {
    char wanted[VFS_PATH_MAX];
    snprintf(wanted, sizeof(wanted), "%s", path ? path : game->scene_path);
    const ENTITY_HANDLE scene = scene_file_load(game->tree, wanted, ENTITY_HANDLE_INVALID);
    if (!entity_handle_is_valid(scene)) return false;
    if (yworld_is_alive(game->tree->world, game->scene)) yworld_despawn(game->tree->world, game->scene);
    game->scene = scene;
    snprintf(game->scene_path, sizeof(game->scene_path), "%s", wanted);
    // As in `start`: where things are can be asked right away.
    scene_tree_update(game->tree);
    return true;
}

void game_run_step(GAME_RUN* run) {
    GAME* game = &run->game;
    if (!game->tree) return;
    scene_physics_step(game->physics);
    scene_switches_update(game->tree, game->physics);
    scene_animation_update(game->animation, scene_physics_step_time(game->physics));
    game->time += (f64)scene_physics_step_time(game->physics);
}

void game_run_stop(GAME_RUN* run) {
    if (!run->game.tree) return;
    if (run->library->stop) run->library->stop(&run->game);
    clear(run);
}

b8 game_run_has_camera(const GAME_RUN* run) {
    const SCENE_TREE* tree = run->game.tree;
    if (!tree) return false;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->camera, tree->world_transform}});
    while (yquery_next(&query)) {
        const CAMERA_COMP* cameras = yquery_column(&query, tree->camera);
        for (u32 i = 0; i < query.count; ++i) {
            if (!cameras[i].is_active) continue;
            yquery_end(&query);
            return true;
        }
    }
    return false;
}
