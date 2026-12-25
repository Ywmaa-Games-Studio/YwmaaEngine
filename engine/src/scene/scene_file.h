#pragma once
// Scenes as text files (.y_scene, in the format of core/ytext.h). A scene is an entity with everything below it.
//
//     ENTITY_HANDLE house = scene_file_load(tree, "res://scenes/house.y_scene", ENTITY_HANDLE_INVALID);
//     ...
//     scene_file_save(tree, house, "res://scenes/house.y_scene", 0);
//
//     !version = 1
//     id = "9b2a4c10-7e31-4f8a-9c12-3d4e5f607182"
//
//     [ext_resource]
//     1 = { id = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", path = "res://models/fox.glb" }
//
//     [entity id="e101" name="Player"]
//     MeshInstance = { mesh = @ext(1) }
//     Transform = { position = [0.0, 1.0, 0.0] }
//
//     [entity id="e102" name="Lamp" parent="e101"]
//     Enemy = true                         # A tag.
//     Follow = { target = @entity(e101) }  # An ENTITY_HANDLE.
//     PointLight = {}                      # Everything as it is by default.
//
// - In files are the components with `properties` (core/yreflect.h), of those the YPROP_SERIALIZE ones that aren't at their
//   default, and tags. Sparse tags aren't. Children have the order of the file.
// - Entities keep their IDs, and assets their numbers. So saving a scene that nobody changed gives the same bytes.
// - What isn't understood stays with the entity and is saved again, such as the components of a plugin that isn't
//   loaded. The log tells about it once per component or field.

#include "scene_tree.h"

/**
 * @brief Adds the scene in a file to the tree. Not while a query runs.
 * @param parent Where to put it, as the last child. ENTITY_HANDLE_INVALID: it becomes a root.
 * @returns The scene's first entity. ENTITY_HANDLE_INVALID, with an error in the log and nothing added, if the file can't
 * be read or there is no memory.
 */
YAPI ENTITY_HANDLE scene_file_load(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent);
/** @brief The same for a text. @param source_name Named in the log. */
YAPI ENTITY_HANDLE scene_file_read(SCENE_TREE* tree, const char* text, u64 length, const char* source_name, ENTITY_HANDLE parent);

/**
 * @brief Saves an entity and everything below it. Not while a query runs. New entities get their IDs here, so pointers to
 * components aren't valid afterwards. A file that has the same bytes already isn't touched.
 * @param out_changed Whether the file was written. Can be 0.
 */
YAPI b8 scene_file_save(SCENE_TREE* tree, ENTITY_HANDLE root, const char* path, b8* out_changed);
/** @brief The same as a text. Free it with yfree. 0 if it isn't possible. */
YAPI char* scene_file_write(SCENE_TREE* tree, ENTITY_HANDLE root, u64* out_length);

/** @brief The ID of the file that the entity is the root of. ASSET_ID_NONE if it was never loaded or saved. */
YAPI ASSET_ID scene_file_id_get(const SCENE_TREE* tree, ENTITY_HANDLE root);
/** @brief Another ID, for "save as": two files can't have the same one. ASSET_ID_NONE: a new one is made when saving. */
YAPI b8 scene_file_id_set(SCENE_TREE* tree, ENTITY_HANDLE root, ASSET_ID id);

/** @brief For scene_tree.c: registers the two components below. */
b8 scene_file_components_register(SCENE_TREE* tree);
