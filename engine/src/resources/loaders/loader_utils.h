#pragma once

#include "defines.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "resources/resource_types.h"

struct RESOURCE_LOADER;
struct ASSET_LOAD;

/**
 * @brief Finds the path of a resource: res://<the type's folder>/<name><extension>, or the same in engine:// if only that
 * exists. A name that already begins with a mount only gets the extension, if it doesn't have it yet, and "asset://<ID>" becomes
 * the file with that ID.
 * @param out_path At least VFS_PATH_MAX bytes.
 * @returns False, with an error in the log, if the path is wrong or too long. The file may still be missing.
 */
b8 resource_path_find(const struct RESOURCE_LOADER* self, const char* name, const char* extension, char* out_path);

/**
 * @brief Finds the file of a model or a picture, and in programs that only load what was cooked before, the cooked file.
 * @param extensions In the order in which they win if there are several.
 * @param out_path At least VFS_PATH_MAX bytes. The file may be missing if there is a cooked one.
 * @param out_cooked_path The same. "" if the cooker (resource_system_cooker()) has to be asked.
 * @returns False, without an error in the log, if there is neither.
 */
b8 resource_source_find(const struct RESOURCE_LOADER* self, const char* name, const char* const* extensions, u32 extension_count, char* out_path, char* out_cooked_path);

/**
 * @brief The name that loads a file: "paving" for "res://textures/paving.png", and the path without its extension for files
 * in other folders.
 * @param type_path The folder of the loader.
 */
b8 resource_name_from_path(const char* type_path, const char* path, char* out_name, u64 size);

/**
 * @brief What to load an asset by that a text file refers to: "asset://<ID>" if it is a file that has one, so that it doesn't
 * matter where it is, or else as resource_name_from_path().
 * @returns False if it is unknown.
 */
b8 resource_name_from_asset(const char* type_path, YTEXT_ASSET asset, char* out_name, u64 size);

/**
 * @brief Tells the asset system which files an asset is made of, so that it is loaded again when one changes: the file and its
 * .import file, and what is written in the cooked file.
 * @param cooked_path Can be 0.
 */
void resource_sources_add(struct ASSET_LOAD* load, const char* path, const char* cooked_path);

/**
 * @brief The path of a file beside another one, with the same name and another extension.
 * @param extension What path ends with, which is replaced.
 * @param out_path At least VFS_PATH_MAX bytes.
 */
b8 resource_path_with_extension(const char* path, const char* extension, const char* new_extension, char* out_path);

b8 resource_unload(struct RESOURCE_LOADER* self, RESOURCE* resource, E_MEMORY_TAG tag);
