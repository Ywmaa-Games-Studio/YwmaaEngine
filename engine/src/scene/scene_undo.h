#pragma once
// Undo and redo for the entities of a scene tree, for an editor or an app. The journal is core/yundo.h: groups, dragging,
// the limit, and what is saved are explained there, and an app can put its own changes into the same one.
//
//     YUNDO* journal = yundo_create(0);
//     SCENE_UNDO* undo = scene_undo_create(tree, journal);
//
//     // The functions here make a change and note how to take it back. One group is one Ctrl+Z:
//     yundo_group_begin(journal, "Move");
//     for (u32 i = 0; i < selected_count; ++i)
//         scene_undo_property_set(undo, selected[i], tree->transform, yname_hash("position"), &positions[i]);
//     yundo_group_end(journal);
//
//     // While something is dragged, the group stays open, and only the values from before it are kept:
//     if (edit_started) yundo_group_begin(journal, "Range");
//     scene_undo_property_set(undo, lamp, tree->point_light, yname_hash("range"), &range);
//     if (edit_committed) yundo_group_end(journal);
//
//     // For code that writes to components itself, such as a gizmo, a plugin or a tool. The group finds what is different:
//     yundo_group_begin(journal, "Scatter");
//     scene_undo_watch(undo, entity);
//     ((TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->transform))->position.y = height;
//     yworld_add(tree->world, entity, tree->dirty, 0);
//     yundo_group_end(journal);
//
//     // Anything new, however it was made:
//     scene_undo_spawned(undo, scene_file_load(tree, "res://scenes/guard.y_scene", level));
//
//     yundo_undo(journal);
//
// - An entity that was removed comes back with everything below it, its IDs in the scene's file, its place, and what is
//   different from the scene that it comes from. So saving after an undo gives the same bytes as before the change.
// - It gets a new ENTITY_HANDLE. The journal knows, and the ENTITY_HANDLE properties of all entities are corrected. For
//   handles elsewhere, such as the selection, ask scene_undo_entity_now after each undo and redo.
// - What comes back is what files can have: tags, and components with `properties`. Fields that aren't in them have their
//   default, and sparse tags are gone. Changing other components can't be undone.
// - If a component type gets other fields (yworld_component_register), older changes are converted like the components. A
//   change to a field that is gone, or can't be converted, is skipped. So is one to an entity that the program removed itself.
// - Saving isn't a change. Call yundo_saved_set after it.
//
// Not while a query runs. If there is no memory, the functions return false and change nothing. Only what is left of
// scene_undo_instance_revert can be there, and be undone. A change that is larger than
// the journal's limit is made, but can't be undone (yundo_is_lost).

#include "core/yundo.h"
#include "scene_tree.h"

typedef struct SCENE_UNDO SCENE_UNDO;

/**
 * @brief For a tree that has none yet. 0 if there is no memory. scene_tree_destroy destroys it too, and the journal has to
 * be there until then.
 */
YAPI SCENE_UNDO* scene_undo_create(SCENE_TREE* tree, YUNDO* journal);
/** @brief Takes its changes out of the journal. */
YAPI void scene_undo_destroy(SCENE_UNDO* undo);
YAPI YUNDO* scene_undo_journal(const SCENE_UNDO* undo);
YAPI SCENE_TREE* scene_undo_tree(const SCENE_UNDO* undo);

/** @brief Like yworld_property_set. */
YAPI b8 scene_undo_property_set(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, yname property, const void* value);
/** @brief Like yworld_property_reset. */
YAPI b8 scene_undo_property_reset(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, yname property);
/** @brief Like yworld_add. False for components without `properties`, and sparse tags. */
YAPI b8 scene_undo_component_add(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value);
/** @brief Like yworld_remove. */
YAPI b8 scene_undo_component_remove(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component);

/** @brief Like scene_tree_parent_set. */
YAPI b8 scene_undo_parent_set(SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent);
/** @brief Like scene_tree_parent_set_before. */
YAPI b8 scene_undo_parent_set_before(SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE sibling);

/** @brief Tells that an entity is new, with everything below it. After making it and putting it in its place. */
YAPI b8 scene_undo_spawned(SCENE_UNDO* undo, ENTITY_HANDLE root);
/** @brief Removes an entity and everything below it. */
YAPI b8 scene_undo_despawn(SCENE_UNDO* undo, ENTITY_HANDLE root);

/** @brief Like scene_property_revert (scene_inherit.h). */
YAPI b8 scene_undo_property_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property);
/** @brief Like scene_component_revert. */
YAPI b8 scene_undo_component_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component);
/** @brief Like scene_instance_revert. */
YAPI b8 scene_undo_instance_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE root);

/**
 * @brief Notes the components of an entity, before other code changes, adds or removes some. What is different when the group
 * ends becomes a part of it. Only in a group. For other parents and removed entities use the functions above.
 */
YAPI b8 scene_undo_watch(SCENE_UNDO* undo, ENTITY_HANDLE entity);

/**
 * @brief What an entity is called now, which was removed and came back. The handle itself if it is there, and
 * ENTITY_HANDLE_INVALID if the entity isn't. Handles from more than four removals ago aren't known.
 */
YAPI ENTITY_HANDLE scene_undo_entity_now(const SCENE_UNDO* undo, ENTITY_HANDLE entity);
