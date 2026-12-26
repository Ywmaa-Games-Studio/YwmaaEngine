// `ywmaa cook`. Apart from asset_cooker.c, as asset_tool has no projects.
#include "asset_cooker.h"

#include "core/logger.h"
#include "core/project.h"
#include "core/ymemory.h"

i32 asset_cook_project(const char* project_path_or_folder, const char* target_name) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    E_ASSET_TARGET target = ASSET_TARGET_PC;
    PROJECT project;
    char assets[VFS_PATH_MAX], cooked[VFS_PATH_MAX];
    b8 ok = asset_target_from_name(target_name, &target);
    if (!ok) PRINT_ERROR("There is no target '%s', only pc, android, quest, web and headless.", target_name);
    ok = ok && project_load(project_path_or_folder, &project) && project_path(&project, "assets", assets) && project_path(&project, ".ywmaa/cache/assets", cooked) &&
         asset_cook_folder(assets, cooked, target);
    memory_system_shutdown(0);
    return ok ? 0 : 1;
}
