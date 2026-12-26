#pragma once
// Scenes that refer to other scenes or models, and only keep what is different: enemies made from one file, or a boss that
// is an enemy with a crown. How that looks in a file is in scene_file.h.
//
//     // A new scene on top of another one. Saving it writes only what was changed since.
//     ENTITY_HANDLE boss = scene_inherit(tree, "res://scenes/enemy.y_scene", ENTITY_HANDLE_INVALID);
//     yworld_property_set(tree->world, boss, health, yname_hash("max"), &(f32){500});
//     scene_file_save(tree, boss, "res://scenes/boss.y_scene", 0);
//
//     // The Inspector shows what is different, and a button to go back:
//     if (scene_property_is_overridden(tree, level, entity, component, property)) ...
//     scene_property_revert(tree, level, entity, component, property);
//
// To put a scene into another one, load it with a parent: scene_file_load(tree, path, level). Also a model. Copies that are
// there don't change when the file does. They have to be loaded again, such as with the scene that they are in.
//
// `document` is the first entity of the scene that is worked on, which decides what counts as different: seen from the
// level, everything that the level's file says about an enemy, and seen from the enemy's own file, nothing. Values that are
// the same as in the other scene can be overrides too: a file that has them keeps them until they are reverted.
//
// To undo reverting, use the functions with the same names in scene_undo.h.
//
// Not while a query runs, except scene_instance_root and scene_property_is_overridden.

#include "scene_tree.h"

/** @brief Adds a scene that has a file or model as its base, and isn't saved yet. ENTITY_HANDLE_INVALID with an error in the log. */
YAPI ENTITY_HANDLE scene_inherit(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent);

/**
 * @brief The first entity of the scene or model that an entity of the document comes from. ENTITY_HANDLE_INVALID if it is
 * the document's own, or if that scene's first entity is gone.
 */
YAPI ENTITY_HANDLE scene_instance_root(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity);
/** @brief Whether a property isn't what it is in the scene that the entity comes from. Always false for the document's own entities. */
YAPI b8 scene_property_is_overridden(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property);

typedef enum E_SCENE_OVERRIDE {
    /** @brief As in the scene that the entity comes from. Also for the document's own entities, and if neither has it. */
    SCENE_OVERRIDE_NONE,
    /** @brief Some of its properties are different. */
    SCENE_OVERRIDE_CHANGED,
    /** @brief Only this entity has the component. */
    SCENE_OVERRIDE_ADDED,
    /** @brief Only the other scene has it. */
    SCENE_OVERRIDE_REMOVED,
} E_SCENE_OVERRIDE;
/**
 * @brief The same for a whole component at once.
 * @param out_properties One for each of the type's `properties`: whether it is different. Can be 0.
 */
YAPI E_SCENE_OVERRIDE scene_component_override_get(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, b8* out_properties);
/** @brief The file of the scene or model that an entity of the document comes from. 0 if it is the document's own. Valid until the tree changes. */
YAPI const char* scene_instance_path(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity);

/** @brief The property gets the value of the other scene, and follows it from now on. False if there is none. */
YAPI b8 scene_property_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property);
/** @brief The same for a whole component. One that was removed comes back, one that was added goes. */
YAPI b8 scene_component_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component);
/**
 * @brief Everything as in the other scene: values, removed and added entities, and their order. The first entity keeps its
 * name and Transform, and all that are there keep their handles.
 * @param root What scene_instance_root returned.
 */
YAPI b8 scene_instance_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE root);
