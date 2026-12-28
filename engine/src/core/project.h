#pragma once

#include "core/uuid.h"
#include "defines.h"
#include "io/vfs.h"
#include "math/math_types.h"

/**
 * A project: a folder with a project.yproj, which says what the game is called, where it starts and what it needs.
 *
 *     my_game/
 *       project.yproj    in source control
 *       assets/          res://
 *       .ywmaa/          not in source control: cache/ (cache://), and local.cfg with what belongs to this computer
 *
 * The file is text (core/ytext.h):
 *
 *     !version = 1
 *     id = "4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c"
 *     name = "My game"
 *
 *     [ext_resource]
 *     1 = { id = "9b2a4c10-7e31-4f8a-9c12-3d4e5f607182", path = "res://scenes/main.y_scene" }
 *
 *     [app]
 *     entry_scene = @ext(1)
 *     renderer = "VULKAN"
 *
 *     [memory]
 *     initial_size_mib = 64
 *
 *     [physics]
 *     gravity = [0.0, -9.81, 0.0]
 *     max_bodies = 20000
 *     steps_per_second = 120
 *
 *     [plugins]
 *     game_lib = "my_game_lib"
 */

#define PROJECT_FILE_NAME "project.yproj"
#define PROJECT_NAME_MAX 128

typedef struct PROJECT {
    /** @brief Where it is: the folder without a slash at its end, and project.yproj in it. */
    char folder[VFS_PATH_MAX];
    char path[VFS_PATH_MAX];

    ASSET_ID id;
    char name[PROJECT_NAME_MAX];
    /** @brief The scene the game starts with. ASSET_ID_NONE: none. The path is where it was when the file was written. */
    ASSET_ID entry_scene;
    char entry_scene_path[VFS_PATH_MAX];
    /** @brief "VULKAN" or "WEBGPU". */
    char renderer[16];
    /** @brief MEMORY_SYSTEM_CONFIG.initial_size in MiB. 0: the engine's default. */
    u32 initial_size_mib;
    /** @brief The library with the game's code, without prefix and extension. Empty: there is none. */
    char game_lib[64];
    /** @brief For the bodies of the game's scenes (scene/scene_physics.h). In m/s². */
    b8 has_gravity;
    Vector3 gravity;
    /** @brief 0: the engine's default, for both. */
    u32 physics_steps_per_second;
    u32 physics_max_bodies;
} PROJECT;

/**
 * @brief Reads a project.
 * @param path Its folder, or the .yproj file.
 * @returns False, with an error in the log, if there is none or it has a mistake. out_project isn't changed then.
 */
YAPI b8 project_load(const char* path, PROJECT* out_project);

/**
 * @brief Writes a project's values. Everything else in the file stays, also what was changed there since it was loaded.
 * @returns False, with an error in the log, if it can't be written, or the file that is there can't be read.
 */
YAPI b8 project_save(const PROJECT* project);

/**
 * @brief Makes a project with an empty scene. Files that are in the folder already stay as they are.
 * @param folder Has to exist.
 * @param name 0: the folder's name.
 * @returns False, with an error in the log, if it has a project already or can't be written.
 */
YAPI b8 project_create(const char* folder, const char* name, PROJECT* out_project);
/** @brief Makes a scene file with one entity. If there is one already, it stays as it is. @param out_id Its ID. */
YAPI b8 project_scene_create(const char* path, ASSET_ID* out_id);

/** @brief Whether a folder has a project.yproj. */
YAPI b8 project_exists(const char* folder);

/** @brief The path of something in a project's folder, such as ".ywmaa/local.cfg". False if it is too long. */
YAPI b8 project_path(const PROJECT* project, const char* name, char out_path[VFS_PATH_MAX]);
