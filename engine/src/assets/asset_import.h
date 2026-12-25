#pragma once

#include "core/uuid.h"
#include "core/ytext.h"
#include "defines.h"

/**
 * The IDs of assets, where they are kept:
 * - The engine's own text files (materials, scenes, prefabs) have `id = "..."` inside.
 * - Images, models, fonts and shaders have a file beside them, "fox.glb.import":
 *
 *     !version = 1
 *     id = "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c"
 *     importer = "gltf"
 *     type = "model"
 *
 *     [settings]             # how to import it. Missing ones have their defaults
 *     scale = 2.0
 *
 *     [sub_assets]           # the IDs of what is in it (assets/asset_model.h)
 *     mesh:Fox = "2c3d4e5f-6071-4892-a3b4-c5d6e7e8f90a"
 *
 *     [sub_asset_overrides]  # changes to a part that stay when the model is exported again
 *     anim:Run.loop = false
 *
 * Both belong into source control, and are moved together with their file. Nothing in them depends on the computer or on
 * what is in the file apart from its parts, so an edited image or model leaves them as they are.
 */

#define ASSET_IMPORT_EXTENSION ".import"

/** @brief The path of the file with the ID of an asset, "res://models/fox.glb.import". @param out_path At least VFS_PATH_MAX bytes. */
YAPI b8 asset_import_path(const char* asset_path, char* out_path);

/**
 * @brief Gives an asset its ID if it has none, and new parts of a model theirs. IDs that are there never change. Those of
 * parts that are gone are kept, for when they come back.
 * @param out_changed Whether a file was written. Can be 0.
 * @returns False, with an error in the log, if a file is broken. It is left alone then.
 */
YAPI b8 asset_id_ensure(const char* asset_path, b8* out_changed);

/** @brief Gives an asset and its parts new IDs, for a copy of another one. What refers to the old IDs then means the other. */
YAPI b8 asset_id_renew(const char* asset_path);
