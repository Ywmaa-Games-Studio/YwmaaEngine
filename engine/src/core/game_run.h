#pragma once
// Runs a scene as a game: loads it, and calls the project's own code (core/game_lib.h). `ywmaa --run` does this with a window.
// It needs no window and no GPU, so it can also run on a server or in a test.
//
//     GAME_RUN run;
//     if (game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .library = &library})) {
//         while (!run.game.quits) game_run_update(&run, seconds);
//         game_run_stop(&run);
//     }
//
// A frame:
// 1. The library's `update`, the on_update of the scripts that entities have, and the systems of STAGE_INPUT and STAGE_PRE_PHYSICS.
// 2. The physics, as many steps as the time needs, which can be none. Each step: the library's `fixed_update`, the on_fixed_update
//    of the scripts, the systems of game->fixed_schedule for these two stages, the bodies move, and then its other systems.
// 3. The systems up to STAGE_TRANSFORM. Everything that moved is brought to where it is drawn.
// 4. Animations, which tell their events to the next `update`.
// 5. The systems of the last stages.
// 6. Sounds, from where everything is now.
//
// Scripts need no library: `.yscript` and `.wasm` assets that Script components name (scripting/script_host.h) run in
// every game, also from a `.ypak`. They wait while game->is_paused, and files that change are loaded again while the game runs.

#include "assets/asset_memory_analyzer.h"
#include "core/game_lib.h"
#include "memory/linear_allocator.h"
#include "scene/scene_animation.h"
#include "scene/scene_audio.h"
#include "scene/scene_physics.h"
#include "scene/scene_surroundings.h"
#include "scripting/script_host.h"

typedef struct GAME_RUN_CONFIG {
    /** @brief The scene to start with. */
    const char* scene_path;
    /** @brief The game's code. It has to stay until game_run_stop. 0: there is none. */
    const GAME_LIB* library;
    /** @brief Where it is drawn, and by which camera. Both can be 0. */
    struct RENDER_SCENE* render_scene;
    struct Camera* camera;
    /** @brief Optional: gravity, steps_per_second, max_bodies and single_threaded. The rest is filled in. */
    SCENE_PHYSICS_CONFIG physics;
    /** @brief As in SCENE_AUDIO_CONFIG. */
    b8 leaves_audio_output_closed;
    /** @brief Optional: what scripts read as input actions (they have to stay until game_run_stop), and where script assets are. 0: the resource system's. */
    const INPUT_ACTION_MAP* input_map;
    const INPUT_ACTION_SNAPSHOT* input_snapshot;
    PFN_script_host_resolve script_resolve;
    void* script_resolve_user;
} GAME_RUN_CONFIG;

typedef struct GAME_RUN {
    GAME game;
    const GAME_LIB* library;
    SCENE_SURROUNDINGS surroundings;  // of game.scene
    SCRIPT_HOST* scripts;             // the Script components of game.scene
    LINEAR_ALLOCATOR level_arena;
    b8 has_level_arena;
    LEVEL_MEMORY_MANIFEST level_manifest;
} GAME_RUN;

/** @brief `run` has to stay where it is until game_run_stop. False, with the reason in the log and nothing left behind, if the scene can't be loaded or the game doesn't want to start. */
YAPI b8 game_run_start(GAME_RUN* run, const GAME_RUN_CONFIG* config);
/** @brief One frame. run->game.quits tells whether the game wants to go on. */
YAPI void game_run_update(GAME_RUN* run, f32 delta_time);
/** @brief Exactly one step, without `update` and without drawing: for a server that has its own clock, or for learning. Animations move on too, and the next `fixed_update` can read their events. */
YAPI void game_run_step(GAME_RUN* run);
/** @brief Can be called twice. */
YAPI void game_run_stop(GAME_RUN* run);
/** @brief Whether one of the scene's cameras is active. If not, whoever shows the game has to move its camera. */
YAPI b8 game_run_has_camera(const GAME_RUN* run);
