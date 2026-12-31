#pragma once

#include "assets/asset_cooked.h"
#include "core/uuid.h"
#include "core/version.h"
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
 *     engine_version = "0.1.0"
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

typedef enum E_EXPORT_TARGET {
    EXPORT_TARGET_LINUX = 0,
    EXPORT_TARGET_WINDOWS,
    EXPORT_TARGET_WEB,
    EXPORT_TARGET_ANDROID,
    EXPORT_TARGET_QUEST,
    EXPORT_TARGET_COUNT
} E_EXPORT_TARGET;

typedef enum E_EXPORT_AOT_MODE {
    EXPORT_AOT_AUTO = 0,
    EXPORT_AOT_C = 1,
    EXPORT_AOT_ZIG = 2,
    EXPORT_AOT_OFF = 3,
    EXPORT_AOT_ON = EXPORT_AOT_C,  // Legacy alias for "c".
} E_EXPORT_AOT_MODE;

typedef struct PROJECT_EXPORT_PRESET {
    /** @brief True when [export.<target>] exists in project.yproj or was enabled/edited. */
    b8 enabled;
    /** @brief Target output file or bundle directory. Empty: default under .ywmaa/export/<target>/. */
    char output_path[VFS_PATH_MAX];
    /** @brief Default true: omit raw source models/images from game.ypak. */
    b8 cooked_only;
    /** @brief Default true: LZ4-compress .ypak entries when smaller. */
    b8 compress_pak;
    /** @brief Default false: embed editor_lib when building with Tier 2 zig. */
    b8 embed_editor;
    /** @brief Default EXPORT_AOT_AUTO. */
    E_EXPORT_AOT_MODE aot_on_export;
    /** @brief Android/Quest applicationId / package name. Empty: derived from project name. */
    char package_name[128];
    /** @brief Display label for Android/Quest/Web. Empty: project name. */
    char app_label[128];
    /** @brief Android/Quest versionCode (0 = default 1). */
    u32 version_code;
    /** @brief Android/Quest versionName. Empty: default "1.0.0". */
    char version_name[32];
    /** @brief Optional launcher icon asset (res://... PNG). */
    ASSET_ID icon;
    char icon_path[VFS_PATH_MAX];
    /** @brief Android/Quest: keep original uncompressed images alongside ASTC textures. */
    b8 keep_original_images;
    /** @brief Optional signing key file path for Android/Quest APK v2 signing. */
    char keystore_path[VFS_PATH_MAX];
} PROJECT_EXPORT_PRESET;

typedef struct PROJECT {
    /** @brief Where it is: the folder without a slash at its end, and project.yproj in it. */
    char folder[VFS_PATH_MAX];
    char path[VFS_PATH_MAX];

    ASSET_ID id;
    char name[PROJECT_NAME_MAX];
    /** @brief SemVer string of the Ywmaa Engine version this project targets (empty for legacy/unrecorded projects). */
    char engine_version[YVERSION_STRING_MAX];
    /** @brief The scene the game starts with. ASSET_ID_NONE: none. The path is where it was when the file was written. */
    ASSET_ID entry_scene;
    char entry_scene_path[VFS_PATH_MAX];
    /** @brief "VULKAN" or "WEBGPU". */
    char renderer[16];
    /** @brief MEMORY_SYSTEM_CONFIG.initial_size in MiB. 0: the engine's default. */
    u32 initial_size_mib;
    /** @brief The library with the game's code, without prefix and extension. Empty: there is none. */
    char game_lib[64];
    /** @brief [scripting] settings for YScript AOT transpilation on export. */
    E_EXPORT_AOT_MODE scripting_aot_on_export;
    b8 scripting_strip_interpreter_when_aot;
    /** @brief For the bodies of the game's scenes (scene/scene_physics.h). In m/s². */
    b8 has_gravity;
    Vector3 gravity;
    /** @brief 0: the engine's default, for both. */
    u32 physics_steps_per_second;
    u32 physics_max_bodies;
    /** @brief Per-target export presets stored in [export.<target>]. */
    PROJECT_EXPORT_PRESET exports[EXPORT_TARGET_COUNT];
} PROJECT;

/**
 * @brief Reads a project.
 * @param path Its folder, or the .yproj file.
 * @returns False, with an error in the log, if there is none or it has a mistake. out_project isn't changed then.
 */
YAPI b8 project_load(const char* path, PROJECT* out_project);

/** @brief Parses a project.yproj already in memory (e.g. embedded inside game.ypak). */
YAPI b8 project_load_memory(const char* text, u64 size, const char* virtual_folder, PROJECT* out_project);

/** @brief Peeks and parses "project.yproj" directly from a `.ypak` archive. */
YAPI b8 project_load_from_pak(const char* pak_path, PROJECT* out_project);

/** @brief Writes a project's values. Everything else in the file stays, also what was changed there since it was loaded. */
YAPI b8 project_save(const PROJECT* project);

/** @brief Compares project->engine_version against the running engine version. */
YAPI E_YVERSION_COMPAT project_engine_version_check(const PROJECT* project);

/** @brief Migrates project->engine_version to the running engine version and saves project.yproj. */
YAPI b8 project_migrate_to_current_engine(PROJECT* project);

YAPI const char* export_target_name(E_EXPORT_TARGET target);
YAPI b8 export_target_from_name(const char* name, E_EXPORT_TARGET* out_target);
YAPI E_ASSET_TARGET export_target_asset_target(E_EXPORT_TARGET target);
YAPI void project_export_preset_defaults(PROJECT_EXPORT_PRESET* out_preset);
YAPI void project_export_default_package_name(const PROJECT* project, char out_pkg[128]);
/** @brief Returns the effective AOT mode for `preset` (falling back to project->scripting_aot_on_export when auto). */
YAPI E_EXPORT_AOT_MODE project_effective_aot_mode(const PROJECT* project, const PROJECT_EXPORT_PRESET* preset);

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
