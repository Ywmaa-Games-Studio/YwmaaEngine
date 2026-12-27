#pragma once
// What the scene tree and its physics (scene_physics.c) share. Only for the files in this folder and their tests.

#include "scene_tree.h"

/** @brief "PhysicsBody": the entity's own body. "PhysicsCollider": the body that its Collider is a part of. In no file. */
typedef struct PHYSICS_LINK_COMP {
    u32 body;    // An index in SCENE_PHYSICS.
    u32 serial;  // Another one each time the index is used again.
} PHYSICS_LINK_COMP;

// "DrawnTransform" is a TRANSFORM_COMP that is used instead of Transform for WorldTransform, if an entity has it.

/** @brief As scene_tree_world_matrix_get, or with is_drawn, where the entity is drawn. */
b8 scene_tree_matrix_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, b8 is_drawn, Matrice4* out_matrix);
Matrice4 transform_comp_matrix(const TRANSFORM_COMP* transform);
