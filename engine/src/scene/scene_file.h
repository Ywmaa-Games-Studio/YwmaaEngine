#pragma once
// Scenes as text files (.y_scene, in the format of core/ytext.h). A scene is an entity with everything below it.
//
//     ENTITY_HANDLE house = scene_file_load(tree, "res://scenes/house.y_scene", ENTITY_HANDLE_INVALID);
//     ...
//     scene_file_save(tree, house, "res://scenes/house.y_scene", 0);
//
// What is in such a file:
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
//
// A scene can refer to another one, or to a model, and only says what is different (scene_inherit.h). IDs like "e5/2" are
// those of entities in it, "e5/7/3" of one in a scene in it:
//
//     [ext_resource]
//     1 = { id = "...", path = "res://scenes/enemy.y_scene" }
//
//     # Changes to its first entity are written right here. The first [entity] of a file can be such an instance too.
//     [entity id="e5" name="Boss" parent="1" instance=@ext(1)]
//     Transform = { position = [4.0, 0.0, 0.0] }
//
//     [entity id="e5/2"]
//     Burning = false                    # A component that was removed.
//     PointLight = { range = 20.0 }      # Everything else of it is as in the enemy.
//
//     [entity id="e5/3" removed=true]    # With everything below it.
//     [entity id="e5/4" parent="e5"]     # It is elsewhere.
//
//     [entity id="e9" name="Flag" parent="e5/2"]  # One that was added.
//
// - Children have the order of their own scene, then come those that this file adds. `before="e5/2"` puts one before another.
// - What a file has stays there, also if the other scene gets the same value, until it is reverted (scene_inherit.h).
// - If the other scene can't be read, everything about it stays in the file. A scene can't be in itself.
// - Saving a scene that has another one in it, loaded with scene_file_load, makes it such an instance.

#include "scene_tree.h"

/**
 * @brief Adds the scene in a file to the tree, or a model. Not while a query runs. The tree keeps what it read, so that more
 * copies don't need the file again.
 * @param parent Where to put it, as the last child. ENTITY_HANDLE_INVALID: it becomes a root.
 * @returns The scene's first entity. ENTITY_HANDLE_INVALID, with an error in the log and nothing added, if the file can't
 * be read or there is no memory.
 */
YAPI ENTITY_HANDLE scene_file_load(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent);
/**
 * @brief The same, but nothing of the file stays in memory besides the entities. For large levels that are loaded once. If
 * it is put into another scene, all of it is saved there.
 */
YAPI ENTITY_HANDLE scene_file_load_once(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent);
/** @brief The same for a text. @param source_name Named in the log. */
YAPI ENTITY_HANDLE scene_file_read(SCENE_TREE* tree, const char* text, u64 length, const char* source_name, ENTITY_HANDLE parent);

/**
 * @brief The next scene_file_load reads the file again, and all that refer to it, such as after another program changed it.
 * What was read stays in memory as long as there are copies. @param path 0: all files.
 */
YAPI void scene_file_forget(SCENE_TREE* tree, const char* path);
/**
 * @brief Tells the tree that a file was moved or renamed, or a folder with everything in it, so that what came from it still knows its
 * file. Entities stay as they are.
 */
YAPI void scene_file_moved(SCENE_TREE* tree, const char* from, const char* to);

/**
 * @brief Saves an entity and everything below it. Not while a query runs. New entities get their IDs here, so pointers to
 * components aren't valid afterwards. A file that has the same bytes already isn't touched.
 * @param out_changed Whether the file was written. Can be 0.
 */
YAPI b8 scene_file_save(SCENE_TREE* tree, ENTITY_HANDLE root, const char* path, b8* out_changed);
/**
 * @brief The same as a text. Free it with yfree. 0 if it isn't possible. For an entity that is only a part of a scene, the
 * text has no ID, and the scene stays as it is.
 */
YAPI char* scene_file_write(SCENE_TREE* tree, ENTITY_HANDLE root, u64* out_length);

/** @brief The ID of the file that the entity is the root of. ASSET_ID_NONE if it was never loaded or saved. */
YAPI ASSET_ID scene_file_id_get(const SCENE_TREE* tree, ENTITY_HANDLE root);
/** @brief Another ID, for "save as": two files can't have the same one. ASSET_ID_NONE: a new one is made when saving. */
YAPI b8 scene_file_id_set(SCENE_TREE* tree, ENTITY_HANDLE root, ASSET_ID id);

/**
 * @brief A number for an entity of a scene that stays the same when the scene is loaded again, also from scene_file_write's
 * text: for what an editor keeps about it, such as the selection. 0 if it was never loaded or saved.
 * @param root The scene's first entity.
 */
YAPI u64 scene_file_key_get(const SCENE_TREE* tree, ENTITY_HANDLE root, ENTITY_HANDLE entity);
/** @brief The entity with this number. ENTITY_HANDLE_INVALID if there is none. */
YAPI ENTITY_HANDLE scene_file_key_find(const SCENE_TREE* tree, ENTITY_HANDLE root, u64 key);

/** @brief Calls the function for each scene file that something in the tree comes from, also for those that can't be read. No models. */
YAPI void scene_file_used_visit(const SCENE_TREE* tree, void (*function)(const char* path, void* user), void* user);
/**
 * @brief Calls the function for everything that files say and nobody understands, such as the components of a library that
 * isn't there. It stays in the files. To know whether loading the scene again would bring something, after registering types.
 * @param entity Only what is kept for this one. ENTITY_HANDLE_INVALID: all, also of the files that the scene refers to.
 * @param function `field` is 0 if all of the component is unknown.
 */
YAPI void scene_file_unknown_visit(SCENE_TREE* tree, ENTITY_HANDLE entity, void (*function)(const char* component, const char* field, void* user), void* user);
