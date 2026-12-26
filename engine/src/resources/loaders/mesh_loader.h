#pragma once

#include "systems/resource_system.h"

struct GEOMETRY_CONFIG;

/**
 * @brief Creates and returns a mesh resource loader. Loading takes optional MESH_RESOURCE_PARAMS,
 * to get the skeleton of a skinned mesh.
 *
 * @return The newly created resource loader.
 */
YAPI RESOURCE_LOADER mesh_resource_loader_create(void);

/**
 * @brief Finds the file of a model, and its cooked file, which is made if it is missing or old.
 * @param out_path At least VFS_PATH_MAX bytes, as out_cooked_path.
 * @returns False, with an error in the log, if there is none or it can't be cooked. out_path is "" if there is none.
 */
b8 mesh_loader_file_find(const char* name, char* out_path, char* out_cooked_path);
/** @brief As asset_cooked_model_load(), and finds out what the engine has to know about each geometry. */
b8 mesh_loader_file_load(const char* cooked_path, struct GEOMETRY_CONFIG** out_geometries, SKELETON** out_skeleton);
