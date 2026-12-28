#pragma once
// The game as a program of its own (`ywmaa --run <project>`): a window, the scene, and the project's code (core/game_run.h).

#include <defines.h>

struct APPLICATION;

/**
 * @brief Before engine_main: reads the project, because it says which renderer and how much memory the game starts with.
 * @param scene An ID or a res:// path. "": the entry scene.
 * @param view "x y z pitch yaw", the camera of scenes without one. "": from the front.
 * @returns The project's renderer (E_RENDERER_BACKEND_API), or -1 with an error in the log.
 */
i32 run_prepare(const char* project, const char* scene, const char* view);
/**
 * @brief Prepares running strictly from a `.ypak` archive (and optional bundle dir holding `lib/`).
 * @returns The project's renderer (E_RENDERER_BACKEND_API), or -1 with an error in the log.
 */
i32 run_prepare_pak(const char* pak_path, const char* bundle_dir, const char* scene, const char* view);
b8 run_is_wanted(void);
void run_application_set(struct APPLICATION* application);

/** @brief The UI that both programs have. In entry.c. */
void ui_configure(struct APPLICATION* application);
