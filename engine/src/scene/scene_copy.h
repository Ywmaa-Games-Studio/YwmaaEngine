#pragma once
// Copies of entities, for an editor's copy and paste, or for a program that needs many of something.
//
//     SCENE_COPY* copy = scene_copy_create(tree, level, selected, selected_count);
//     ...
//     ENTITY_HANDLE* pasted = ...; // room for scene_copy_count(copy)
//     scene_copy_paste(copy, tree, level, ENTITY_HANDLE_INVALID, pasted);
//     scene_copy_destroy(copy);
//
// - A copy is a text like that of a scene file, so it stays when the entities, the scene or the tree are gone, and can be put into
//   another tree. Instances of other scenes stay instances, and what isn't understood is copied too.
// - Entities that refer to each other are copied so that the new ones do. In the same tree, references to others stay as they are.
// - A part of an instance without the entity that is the instance becomes entities of their own.
// - Undo doesn't know about it: call scene_undo_spawned for each pasted one.

#include "scene_tree.h"

typedef struct SCENE_COPY SCENE_COPY;

/**
 * @brief Copies entities with everything below them. Not while a query runs.
 * @param root The first entity of the scene that they are in.
 * @param entities What is below another one of them comes with that. What is gone is left out. Pasted in the order of the scene.
 * @returns 0 if there is nothing to copy, or no memory.
 */
YAPI SCENE_COPY* scene_copy_create(SCENE_TREE* tree, ENTITY_HANDLE root, const ENTITY_HANDLE* entities, u32 count);
YAPI void scene_copy_destroy(SCENE_COPY* copy);
/** @brief How many scene_copy_paste makes, without those below them. */
YAPI u32 scene_copy_count(const SCENE_COPY* copy);
/** @brief Forgets the references to other entities. Before the tree is destroyed, if the copy stays. */
YAPI void scene_copy_tree_forget(SCENE_COPY* copy);
/**
 * @brief Puts them into a tree, with the transforms that they had relative to their parents. Not while a query runs.
 * @param parent ENTITY_HANDLE_INVALID: they become roots.
 * @param before The child of the parent that they come before, or ENTITY_HANDLE_INVALID: at the end.
 * @param out_entities Room for scene_copy_count() of them.
 * @returns False, and nothing is added, if there is no memory.
 */
YAPI b8 scene_copy_paste(const SCENE_COPY* copy, SCENE_TREE* tree, ENTITY_HANDLE parent, ENTITY_HANDLE before, ENTITY_HANDLE* out_entities);
