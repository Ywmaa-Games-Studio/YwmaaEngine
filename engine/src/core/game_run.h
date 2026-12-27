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
// A frame: the library's `update`, the systems up to STAGE_TRANSFORM, everything that moved is brought to where it is drawn,
// and then the systems of the last stages.

#include "core/game_lib.h"

typedef struct GAME_RUN_CONFIG {
    /** @brief The scene to start with. */
    const char* scene_path;
    /** @brief The game's code. It has to stay until game_run_stop. 0: there is none. */
    const GAME_LIB* library;
    /** @brief Where it is drawn, and by which camera. Both can be 0. */
    struct RENDER_SCENE* render_scene;
    struct Camera* camera;
} GAME_RUN_CONFIG;

typedef struct GAME_RUN {
    GAME game;
    const GAME_LIB* library;
} GAME_RUN;

/** @brief False, with the reason in the log and nothing left behind, if the scene can't be loaded or the game doesn't want to start. */
YAPI b8 game_run_start(GAME_RUN* run, const GAME_RUN_CONFIG* config);
/** @brief One frame. run->game.quits tells whether the game wants to go on. */
YAPI void game_run_update(GAME_RUN* run, f32 delta_time);
/** @brief Can be called twice. */
YAPI void game_run_stop(GAME_RUN* run);
/** @brief Whether one of the scene's cameras is active. If not, whoever shows the game has to move its camera. */
YAPI b8 game_run_has_camera(const GAME_RUN* run);
