// `ywmaa pack` / `ywmaa export`. Apart from asset_pak_writer.c, as asset_tool has no projects.
#include "assets/asset_pak_writer.h"

#include "core/logger.h"
#include "core/project.h"
#include "core/ymemory.h"

#include <stdio.h>

i32 asset_pack_project(
    const char* project_path_or_folder,
    const char* target_name,
    const char* output_path,
    const char* const* scenes,
    u32 scene_count,
    b8 include_sources,
    b8 compress) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    E_ASSET_TARGET target = ASSET_TARGET_PC;
    PROJECT project;
    char assets[VFS_PATH_MAX], cooked[VFS_PATH_MAX], default_out[VFS_PATH_MAX];
    const char* entry_scene = 0;

    b8 ok = asset_target_from_name(target_name, &target);
    if (!ok) PRINT_ERROR("There is no target '%s', only pc, android, quest, web and headless.", target_name);
    ok = ok && project_load(project_path_or_folder, &project) && project_path(&project, "assets", assets) && project_path(&project, ".ywmaa/cache/assets", cooked);
    if (ok) {
        if (!output_path || !output_path[0]) {
            char rel[VFS_PATH_MAX];
            snprintf(rel, sizeof(rel), ".ywmaa/export/%s.%s.ypak", project.name[0] ? project.name : "game", asset_target_name(target));
            ok = project_path(&project, rel, default_out);
            output_path = default_out;
        }
        if (!scene_count && project.entry_scene_path[0]) {
            entry_scene = project.entry_scene_path;
            scenes = &entry_scene;
            scene_count = 1;
        }
        const ASSET_PAK_CONFIG cfg = {
            .assets_folder = assets,
            .cooked_folder = cooked,
            .output_path = output_path,
            .target = target,
            .scene_paths = scenes,
            .scene_count = scene_count,
            .cooked_only = !include_sources,
            .compress = compress,
            .include_engine_baseline = true,
            .pack_all_assets = false,
        };
        ok = ok && asset_pak_write(&cfg, 0);
    }
    memory_system_shutdown(0);
    return ok ? 0 : 1;
}
