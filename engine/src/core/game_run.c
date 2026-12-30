#include "game_run.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/plugin_schedule.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "io/vfs_pak.h"
#include "renderer/render_commands.h"
#include "scene/scene_file.h"
#include "scene/scene_switch.h"
#include "scene/scene_tree.h"
#include "systems/resource_system.h"

#include <stdio.h>

static void clear(GAME_RUN* run) {
    // While the scene is still there: on_destroy of the scripts can look at it.
    script_host_destroy(run->scripts);
    run->scripts = 0;
    if (run->game.schedule) plugin_schedule_destroy(run->game.schedule);
    if (run->game.fixed_schedule) plugin_schedule_destroy(run->game.fixed_schedule);
    scene_animation_destroy(run->game.animation);
    scene_audio_destroy(run->game.audio);
    scene_physics_destroy(run->game.physics);
    scene_surroundings_destroy(&run->surroundings);
    if (run->game.tree) scene_tree_destroy(run->game.tree);
    if (run->has_level_arena) {
        if (run->game.render_scene) render_retired_run_all();
        linear_allocator_destroy(&run->level_arena);
        run->has_level_arena = false;
    }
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
    script_host_fixed_update(run->scripts, game->delta_time, game->time, game->step);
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

    LEVEL_MEMORY_MANIFEST manifest;
    ALLOCATOR tree_alloc = {0};
    b8 has_manifest = config->scene_path && vfs_pak_manifest_find_path(config->scene_path, &manifest);
    if (!has_manifest && config->scene_path && resource_system_registry()) {
        ASSET_INFO sinfo;
        if (asset_registry_find(resource_system_registry(), config->scene_path, "", &sinfo)) {
            has_manifest = vfs_pak_manifest_find(sinfo.id, &manifest);
        }
    }
    if (has_manifest && manifest.level_cpu_bytes > 0) {
        LEVEL_MEMORY_BUDGETS budgets;
        LEVEL_PREFLIGHT_RESULT preflight;
        asset_level_budgets_query(&budgets);
        if (!asset_level_preflight_check(&manifest, &budgets, &preflight)) {
            PRINT_ERROR("[LEVEL] Pre-flight check failed for '%s': %s", config->scene_path, preflight.message);
            clear(run);
            return false;
        }
        linear_allocator_create(manifest.level_cpu_bytes, 0, &run->level_arena);
        if (!run->level_arena.memory) {
            PRINT_ERROR("[LEVEL] Failed to allocate %llu B level arena for '%s'.", (unsigned long long)manifest.level_cpu_bytes, config->scene_path);
            clear(run);
            return false;
        }
        run->has_level_arena = true;
        run->level_manifest = manifest;
        tree_alloc = allocator_linear(&run->level_arena);
    }

    game->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = tree_alloc, .render_scene = config->render_scene, .camera = config->camera});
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
        // The scripts of entities. No library is needed for them.
        run->scripts = script_host_create(&(SCRIPT_HOST_CONFIG){.tree = game->tree, .physics = game->physics, .audio = game->audio, .input_map = config->input_map, .input_snapshot = config->input_snapshot, .resolve = config->script_resolve, .resolve_user = config->script_resolve_user});
        if (!run->scripts) problem = "its scripts can't be started";
    }
    if (!problem) {
        game->scene = scene_file_load(game->tree, config->scene_path, ENTITY_HANDLE_INVALID);
        if (!entity_handle_is_valid(game->scene)) problem = "its scene couldn't be loaded";
    }
    if (!problem) {
        snprintf(game->scene_path, sizeof(game->scene_path), "%s", config->scene_path);
        if (run->has_level_arena) {
            MEMORY_HEAP_STATS heap = {0};
            ymemory_heap_stats(&heap);
            PRINT_INFO("[LEVEL] '%s' loaded into level arena: used=%llu/%llu B, arena_growths=%u, heap_growths=%u",
                       config->scene_path,
                       (unsigned long long)linear_allocator_allocated(&run->level_arena),
                       (unsigned long long)linear_allocator_reserved(&run->level_arena),
                       run->level_arena.growth_count,
                       heap.growth_count);
        }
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
    if (!game->is_paused) script_host_update(run->scripts, delta_time, game->time, game->frame);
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
