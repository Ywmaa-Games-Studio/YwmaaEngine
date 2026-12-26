#pragma once

#include "assets/asset_cooked.h"
#include "assets/asset_plugin.h"
#include "assets/asset_registry.h"
#include "core/uuid.h"
#include "defines.h"

/**
 * Makes of source files what the engine loads (assets/asset_cooked.h), and only if something changed. The same code runs in
 * `zig build assets`, in `ywmaa cook`, and in the engine when something is loaded that isn't cooked yet.
 *
 * These are models (.glb, .gltf and .obj, with their materials and the pictures inside them) and textures (.png, .jpg, .tga and
 * .bmp). Programs built with `-Druntime-importers=false` have none of this, and load only what was cooked before.
 *
 * What a model's .import file can say (assets/asset_import.h):
 *
 *     [settings]
 *     import_animations = true  # glTF only
 *     scale = 1.0
 *     separate_parts = false    # each mesh, skeleton and animation as a file of its own
 *
 *     [sub_asset_overrides]
 *     mat:Fur.material = @ext(1)  # in place of the one in the model. Or "res://materials/fur.y_material"
 *
 * And that of a picture:
 *
 *     [settings]
 *     usage = "picture"  # for the UI and fonts: as it is, not compressed. Those of a sky are it by themselves.
 */

typedef struct ASSET_COOKER ASSET_COOKER;

typedef struct ASSET_COOKER_CONFIG {
    /** @brief Knows the IDs, and is told what was cooked. Has to stay. Can be 0: the .import files are read then. */
    ASSET_REGISTRY* registry;
    E_ASSET_TARGET target;
    /** @brief This is such an app: what is there counts as right, without looking at the sources. */
    b8 is_app;
} ASSET_COOKER_CONFIG;

typedef struct ASSET_COOK_RESULT {
    /** @brief Models and textures that were made. */
    u32 cooked_count;
    /** @brief Those that were still right. */
    u32 unchanged_count;
    u32 failed_count;
    /** @brief The file of the last one. "" after asset_cook_all() if there were only textures. */
    char path[VFS_PATH_MAX];
} ASSET_COOK_RESULT;

/** @brief Has the importers that are built in. cooked:// has to be mounted before something is cooked. */
YAPI ASSET_COOKER* asset_cooker_create(const ASSET_COOKER_CONFIG* config);
YAPI void asset_cooker_destroy(ASSET_COOKER* cooker);

/**
 * @brief Adds an importer, or replaces the one with its name. Not while something is cooked.
 * @param plugin Has to stay.
 * @returns False, with an error in the log, if it is for another version of the engine or there are too many.
 */
YAPI b8 asset_cooker_importer_add(ASSET_COOKER* cooker, const ASSET_IMPORTER_PLUGIN* plugin);

/**
 * @brief Cooks a model or a texture if that is necessary. Several threads can call it. Models wait for each other, textures don't.
 * @param id The asset, or a part of a model, which cooks all of it. Needs the registry.
 * @param result Is added to. Can be 0.
 * @returns False, with an error in the log, if it failed. An older cooked file stays then.
 */
YAPI b8 asset_cook(ASSET_COOKER* cooker, ASSET_ID id, ASSET_COOK_RESULT* result);
/** @brief The same by the path, "res://models/fox.glb". It doesn't need an ID: without one it gets one from its path. */
YAPI b8 asset_cook_path(ASSET_COOKER* cooker, const char* path, ASSET_COOK_RESULT* result);
/** @brief All models and textures in the registry, textures on several threads. Goes on after a mistake. @returns False if one failed. */
YAPI b8 asset_cook_all(ASSET_COOKER* cooker, ASSET_COOK_RESULT* result);

/** @brief `ywmaa cook`: asset_cook_folder() for a project, without a running engine. @returns What the program should. */
YAPI i32 asset_cook_project(const char* project_path, const char* target_name);

/** @brief What `zig build assets` and `ywmaa cook` do: gives new files their IDs, cooks everything, and tells it in the log. */
YAPI b8 asset_cook_folder(const char* assets_folder, const char* cooked_folder, E_ASSET_TARGET target);
