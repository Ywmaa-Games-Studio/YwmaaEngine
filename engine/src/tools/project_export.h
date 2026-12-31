#pragma once

#include "assets/asset_memory_analyzer.h"
#include "assets/asset_pak_writer.h"
#include "core/project.h"
#include "defines.h"

/**
 * Unified project export engine (Tier 1 Zero-Compiler Export Templates + Tier 2 optional `zig`).
 * Used by both `ywmaa export` CLI and `editor_lib/src/panel_export.c`.
 * Compiled out when `-Druntime-importers=false` (listed in `isImporterFile()` in `build.zig`).
 */

typedef struct EXPORT_RUN_CONFIG {
    /** @brief Project folder or project.yproj path. Required unless `project_in_memory` is non-NULL. */
    const char* project_path;
    /** @brief Optional already-loaded project struct (e.g. from the Editor). */
    const PROJECT* project_in_memory;
    E_EXPORT_TARGET target;
    /** @brief Optional preset overriding project->exports[target]. */
    const PROJECT_EXPORT_PRESET* preset_override;
    /** @brief Optional override directory for pre-compiled Export Templates. */
    const char* templates_dir;
    /** @brief Optional explicit engine source root containing `build.zig`, overrides auto-detection. */
    const char* engine_root_override;
    /** @brief Path to running `ywmaa` executable (helps locate adjacent templates/ and assets/). */
    const char* program_path;
    /** @brief Optional explicit path to `zig` binary (Tier 2). */
    const char* zig_override;
    /** @brief Force Tier 1 (skip auto-detecting/running `zig`). */
    b8 no_zig;
    /** @brief Only cook and pack `game.ypak`; skip template lookup & packaging. */
    b8 pack_only;
    /** @brief Optional explicit root scenes (NULL/0 = project entry scene). */
    const char* const* scenes;
    u32 scene_count;
    /** @brief Pack every registered asset instead of only scene-reachable ones. */
    b8 pack_all_assets;
    /** @brief Optional progress callback invoked across export stages (0.0 .. 1.0). */
    void (*on_progress)(f32 fraction, const char* stage, void* user);
    void* user;
} EXPORT_RUN_CONFIG;

typedef struct EXPORT_RUN_RESULT {
    b8 ok;
    b8 used_zig;
    b8 game_lib_packaged;
    b8 aot_scripts_compiled;
    b8 interpreter_stripped;
    u32 aot_script_count;
    char output_path[VFS_PATH_MAX];
    char pak_path[VFS_PATH_MAX];
    char template_path[VFS_PATH_MAX];
    ASSET_PAK_RESULT pak_result;
    LEVEL_MEMORY_MANIFEST manifest;
    LEVEL_PREFLIGHT_RESULT preflight;
    char warning[384];
    char error[384];
} EXPORT_RUN_RESULT;

/** @brief Locates a pre-compiled export template for `target`. */
YAPI b8 export_template_find(
    E_EXPORT_TARGET target,
    b8 cooked_only,
    const char* templates_override,
    const char* program_path,
    char out_path[VFS_PATH_MAX]);

/** @brief Locates engine baseline assets folder (containing `shaders/`). */
YAPI b8 export_engine_assets_find(const char* program_path, char out_folder[VFS_PATH_MAX]);

/** @brief Locates engine source checkout (containing `build.zig` and `engine/src/core/game_lib.h`) for Tier 2 `zig build export-template`. */
YAPI b8 export_engine_source_find(
    const PROJECT* project,
    const char* engine_root_override,
    const char* program_path,
    char out_root[VFS_PATH_MAX]);

/** @brief Detects Tier 2 `zig` binary (override, `YWMAA_ZIG`, `.ywmaa/local.cfg`, `.ywmaa/toolchain/`, engine toolchain, `PATH`). */
YAPI b8 export_zig_find_ex(
    const PROJECT* project,
    const char* zig_override,
    const char* program_path,
    const char* engine_root_override,
    char out_zig[VFS_PATH_MAX]);

/** @brief Detects Tier 2 `zig` binary (override, `.ywmaa/local.cfg`, `.ywmaa/toolchain/`, `PATH`). */
YAPI b8 export_zig_find(const PROJECT* project, const char* zig_override, char out_zig[VFS_PATH_MAX]);

/** @brief Computes the target's LEVEL_MEMORY_MANIFEST and pre-flight check for the Export UI. */
YAPI b8 export_analyze_project(
    const PROJECT* project,
    ASSET_REGISTRY* registry,
    E_EXPORT_TARGET target,
    LEVEL_MEMORY_MANIFEST* out_manifest,
    LEVEL_PREFLIGHT_RESULT* out_preflight);

/** @brief Sanitizes a project name into a filesystem-safe executable/bundle slug. */
YAPI void export_slug_from_name(const char* name, char out_slug[64]);

/** @brief Runs the full Tier 1 / Tier 2 export pipeline synchronously. */
YAPI b8 export_project_run(const EXPORT_RUN_CONFIG* config, EXPORT_RUN_RESULT* out_result);

/** @brief CLI entry point invoked by `ywmaa export` in `editor/src/main.zig`. */
YAPI i32 project_export_cli(
    const char* project_path,
    const char* target_name,
    const char* output_path,
    const char* templates_dir,
    const char* program_path,
    const char* zig_override,
    const char* const* scenes,
    u32 scene_count,
    b8 pack_all_assets,
    i32 cooked_only_override,  // -1 = preset default, 0 = false, 1 = true
    b8 compress_pak,
    const char* package_name,
    const char* app_label,
    i32 keep_original_override,  // -1 = preset default, 0 = false, 1 = true
    b8 no_zig,
    b8 pack_only);
