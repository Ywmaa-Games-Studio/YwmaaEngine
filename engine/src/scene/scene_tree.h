#pragma once
// The running world of a game, an editor's preview or a simulation: a YWORLD whose entities can be below each other, and
// that is drawn. A scene is an entity with everything below it, so scenes can be put into scenes, and removing the entity
// removes all of it. There can be many trees at once. A tree belongs to one thread at a time.
//
//     SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = render_scene});
//     TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
//     place.position.z = -5.0f;
//     ENTITY_HANDLE house = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
//         {tree->transform, &place}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = house_id}}}, 2);
//     ENTITY_HANDLE lamp = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->point_light, 0}}, 2);
//     scene_tree_parent_set(tree, lamp, house);
//
//     // Every frame, after the game's systems:
//     scene_tree_update(tree);
//
// What needs telling: writing to a component through a pointer. Then set the tag tree->dirty, with yworld_add for one
// entity or yquery_tag_add for a query's group. Everything else is noticed: new entities, yworld_add with another value,
// yworld_property_set, removed components, other parents, and that children move with their parents.
//
// Entities don't have to be in the tree. Without the Hierarchy component they cost less, such as the units of a large battle.

#include "builtin_components.h"
#include "renderer/render_scene.h"

struct Camera;

typedef struct SCENE_TREE_CONFIG {
    /** @brief Where all of the tree's memory comes from. Zero: the engine's heap. It has to outlive the tree. */
    ALLOCATOR allocator;
    /** @brief Where the tree is drawn. It has to outlive the tree. 0, or one without a GPU: nothing is drawn, such as on a server. */
    struct RENDER_SCENE* render_scene;
    /** @brief Follows the active Camera component, if there is one. Can be 0. */
    struct Camera* camera;
} SCENE_TREE_CONFIG;

typedef struct SCENE_TREE {
    /** @brief All yworld_ functions work on it, except yworld_destroy. */
    YWORLD* world;
    // The component types, see builtin_components.h.
    COMPONENT_ID transform;
    COMPONENT_ID world_transform;
    COMPONENT_ID hierarchy;
    COMPONENT_ID name;
    COMPONENT_ID mesh_instance;
    COMPONENT_ID directional_light;
    COMPONENT_ID point_light;
    COMPONENT_ID camera;
    COMPONENT_ID sky;
    COMPONENT_ID surroundings;
    COMPONENT_ID picture_effect;
    COMPONENT_ID mesh_materials;
    /** @brief A sparse tag for entities whose components changed since the last update. */
    COMPONENT_ID dirty;
    // For scene_file.h.
    COMPONENT_ID scene_entity;
    struct SCENE_SOURCES* scene_sources;
    u32 engine_component_count;  // Types up to here are the engine's.
    struct SCENE_UNDO* undo;  // scene_undo.h. 0: nobody asked for it.
    struct SCENE_TREE_STATE* state;  // For the tree itself.
    // New members go to the end: libraries of games that were compiled before read the ones above (GAME_LIB_API_VERSION).
    COMPONENT_ID rigid_body;
    COMPONENT_ID collider;
    COMPONENT_ID trigger_area;
    // For scene_physics.h.
    COMPONENT_ID drawn_transform;
    COMPONENT_ID physics_body;
    COMPONENT_ID physics_collider;
    COMPONENT_ID unseen;  // A sparse tag: was dirty, and the physics haven't looked at it yet.
    COMPONENT_ID moved;   // A sparse tag: as dirty, but the physics know of it.
    struct SCENE_PHYSICS* physics;
    COMPONENT_ID character_controller;
    COMPONENT_ID audio_source;
    COMPONENT_ID audio_listener;
    COMPONENT_ID audio_seen;  // For scene_audio.h: a sparse tag for each AudioSource that it knows.
    COMPONENT_ID animator;
    struct SCENE_ANIMATION* animation;  // scene_animation.h. 0: there is none.
    COMPONENT_ID text;
    COMPONENT_ID area_switch;
    COMPONENT_ID off;  // A sparse tag: scene_tree_off_set. What is below such an entity doesn't have it.
    COMPONENT_ID switched_off;  // For scene_switch.h: a sparse tag for those that an AreaSwitch has switched off.
    COMPONENT_ID joint_attachment;
    COMPONENT_ID timeline_player;
    COMPONENT_ID script;  // SCRIPT_COMP (scripting/script_components.h)
} SCENE_TREE;

/** @brief 0 if there is no memory. */
YAPI SCENE_TREE* scene_tree_create(const SCENE_TREE_CONFIG* config);
/** @brief Destroys the world, and takes everything of it out of the RENDER_SCENE. */
YAPI void scene_tree_destroy(SCENE_TREE* tree);

/**
 * @brief Moves everything whose own or parent's Transform changed, and brings the RENDER_SCENE up to date. What didn't
 * change costs nothing. Not while a query runs.
 */
YAPI void scene_tree_update(SCENE_TREE* tree);

/**
 * @brief Puts an entity and everything below it under another one, as its last child. It keeps its Transform, which is now
 * relative to the new parent. Like yworld_add, it waits while a query runs.
 *
 * Children are removed with their parent, however it is removed. To keep them, give them another parent before. Only if
 * the Hierarchy component is removed from an entity that stays, its children become roots.
 *
 * @param parent ENTITY_HANDLE_INVALID to make it a root.
 * @returns False if an entity is gone, or the parent is the entity itself or below it. If it has to wait, only the log
 * tells about the second one.
 */
YAPI b8 scene_tree_parent_set(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent);
/** @brief The same, but before one of the parent's children. */
YAPI b8 scene_tree_parent_set_before(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE sibling);
/** @brief Like scene_tree_parent_set, but always waits for yworld_flush. */
YAPI b8 scene_tree_cmd_parent_set(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent);

/**
 * @brief Goes through an entity and everything below it, parents before their children, children in their order:
 *
 *     for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity))
 */
YAPI ENTITY_HANDLE scene_tree_next(const SCENE_TREE* tree, ENTITY_HANDLE root, ENTITY_HANDLE entity);

/**
 * @brief Where an entity is in the world now, from its Transform and those above it. WorldTransform is where it was drawn last:
 * that is older, and a body of the physics is drawn between two steps. False if the entity is gone.
 */
YAPI b8 scene_tree_world_matrix_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, Matrice4* out_matrix);
/** @brief Overrides an entity's WorldTransform (e.g. for JointAttachment), propagates through its descendants, and syncs render handles immediately without modifying its local Transform. */
YAPI void scene_tree_entity_world_override(SCENE_TREE* tree, ENTITY_HANDLE entity, const Matrice4* world_matrix);

/**
 * @brief Switches an entity and everything below it off or on: what is off isn't drawn, gives no light, changes no picture and plays
 * no animation. It isn't saved. Bodies of the physics and sounds don't know of it.
 */
YAPI void scene_tree_off_set(SCENE_TREE* tree, ENTITY_HANDLE entity, b8 is_off);
/** @brief Whether the entity, or one above it, is switched off. */
YAPI b8 scene_tree_is_off(const SCENE_TREE* tree, ENTITY_HANDLE entity);

/** @brief The instance that shows the entity's MeshInstance. An Animator (scene_animation.h) plays its animations. Invalid before the next update, and if nothing is drawn. */
YAPI RENDER_INSTANCE_HANDLE scene_tree_render_instance_get(const SCENE_TREE* tree, ENTITY_HANDLE entity);
/**
 * @brief Shows an entity with another material, such as while one is dragged over it. The entity itself doesn't change, so
 * nothing of it is saved. It ends with the next call for the entity, or when its materials change.
 * @param slot Only for this material of the model (MESH_MATERIAL_SLOT). YNAME_NONE: for all of it.
 * @param material ASSET_ID_NONE: ends it.
 */
YAPI void scene_tree_material_preview(SCENE_TREE* tree, ENTITY_HANDLE entity, yname slot, ASSET_ID material);
/** @brief The other way round, such as for what was clicked. ENTITY_HANDLE_INVALID if the tree has no such instance. */
YAPI ENTITY_HANDLE scene_tree_entity_from_instance(const SCENE_TREE* tree, RENDER_INSTANCE_HANDLE instance);
