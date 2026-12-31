#pragma once

#include "assets/asset_cooked.h"
#include "assets/asset_registry.h"
#include "defines.h"
#include "io/vfs.h"

/**
 * In-process `.ypak` archive packer, compiled into both `asset_tool` (`zig build assets -- --pack`)
 * and `libengine` (`ywmaa pack` / `ywmaa export` — zero compiler required).
 */

typedef struct ASSET_PAK_CONFIG {
    const char* assets_folder;
    const char* cooked_folder;
    const char* output_path;
    /** @brief Optional engine assets folder mounted read-only as engine:// when packing external projects. */
    const char* engine_assets_folder;
    /** @brief Optional project.yproj file path to embed at the root of the archive as "project.yproj". */
    const char* project_file_path;
    E_ASSET_TARGET target;
    /** @brief Optional list of root scenes (e.g. "res://scenes/tests/test_scene.y_scene"). NULL/0 packs all scenes. */
    const char* const* scene_paths;
    u32 scene_count;
    /** @brief Default true: omit raw source images/models (ship only cooked blobs). */
    b8 cooked_only;
    /** @brief Default true: apply LZ4 block compression when it shrinks an entry by >= 5%. */
    b8 compress;
    /** @brief Default true: include engine shaders/, fonts/ (+ bitmap textures), languages/, and default fallback textures. */
    b8 include_engine_baseline;
    /** @brief Pack every registered asset in res:// instead of only those reachable from root scenes. */
    b8 pack_all_assets;
    /** @brief Omit raw `.yscript` / `.yscript.graph` sources when scripts are AOT-compiled natively. */
    b8 exclude_yscript_sources;
} ASSET_PAK_CONFIG;

typedef struct ASSET_PAK_RESULT {
    u32 entry_count;
    u32 scene_count;
    u32 compressed_count;
    u32 stored_count;
    u64 raw_bytes;
    u64 stored_bytes;
    u64 total_file_size;
} ASSET_PAK_RESULT;

/** @brief Scans, cooks, analyzes dependencies & manifests, and writes a deterministic `.ypak` archive. */
YAPI b8 asset_pak_write(const ASSET_PAK_CONFIG* config, ASSET_PAK_RESULT* out_result);

/**
 * @brief Packs an already-scanned/cooked registry on currently mounted res:// and cooked://.
 *        Useful for unit tests and in-process editor exports.
 */
YAPI b8 asset_pak_write_from_registry(
    ASSET_REGISTRY* registry,
    const ASSET_PAK_CONFIG* config,
    ASSET_PAK_RESULT* out_result);

/** @brief `ywmaa pack` / `ywmaa export` entry point (implemented in asset_pak_project.c, not linked in asset_tool). */
YAPI i32 asset_pack_project(
    const char* project_path,
    const char* target_name,
    const char* output_path,
    const char* const* scenes,
    u32 scene_count,
    b8 include_sources,
    b8 compress);
