#pragma once
// Colliders as shapes of the physics, for scene_physics.c and collider_lines.c.

#include "builtin_components.h"
#include "physics/yphysics.h"
#include "scene_tree.h"

/** @brief A Collider as a part of a body, with all scales in it. */
typedef struct COLLIDER_PIECE {
    E_COLLIDER_SHAPE shape;
    /** @brief Box: half of it. Sphere, capsule and cylinder: x is the radius, y half the height (capsule: without the round ends). Hull and mesh: the scale, below 0 if mirrored. */
    Vector3 size;
    f32 density;
    ASSET_ID mesh;
    Vector3 position;  // In the body.
    Quaternion rotation;
} COLLIDER_PIECE;

typedef enum E_COLLIDER_PIECE_FLAGS {
    COLLIDER_PIECE_MESH_AS_HULL = 1 << 0,  // Its triangles can't be used, as the body moves freely.
    COLLIDER_PIECE_SHEARED = 1 << 1,       // It is turned in something that is larger in one direction. No shape is like that.
} E_COLLIDER_PIECE_FLAGS;

/** @brief One shape for all bodies that have the same pieces. */
typedef struct COLLIDER_SHAPE {
    YPHYS_SHAPE_HANDLE shape;  // Invalid if it can't be made.
    COLLIDER_PIECE* pieces;
    u32 piece_count;
    u32 use_count;
    u32 hash;
    struct COLLIDER_SHAPE* next;
} COLLIDER_SHAPE;

#define COLLIDER_SHAPE_BUCKETS 1024U

typedef struct COLLIDER_SHAPES {
    YPHYSICS_WORLD world;
    COLLIDER_SHAPE* buckets[COLLIDER_SHAPE_BUCKETS];
} COLLIDER_SHAPES;

/** @brief A matrix as position, turn and size. A mirrored one has a scale.x below 0. */
typedef struct PLACE_PARTS {
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
    b8 is_sheared;
} PLACE_PARTS;

PLACE_PARTS place_parts_get(const Matrice4* matrix);

/**
 * @param instance The entity's MeshInstance, or 0.
 * @param place The entity's place in the body.
 * @param has_no_meshes A mesh becomes a hull.
 * @param out_flags E_COLLIDER_PIECE_FLAGS.
 * @returns False if it has no shape: a hull or a mesh without a model.
 */
b8 collider_piece_create(const COLLIDER_COMP* collider, const MESH_INSTANCE_COMP* instance, const Matrice4* place, b8 has_no_meshes, COLLIDER_PIECE* out_piece, u32* out_flags);

/** @brief How large a CharacterController is. @param place Its place or only its scale. */
void character_size_get(const CHARACTER_CONTROLLER_COMP* character, const Matrice4* place, f32* out_height, f32* out_radius);
/** @brief Where its head is, length 1. */
Vector3 character_up_get(const CHARACTER_CONTROLLER_COMP* character);

/** @brief Whether the Colliders of an entity and below it belong to it: it has a RigidBody, a TriggerArea or a CharacterController. */
b8 collider_is_group(const SCENE_TREE* tree, ENTITY_HANDLE entity);
/** @brief The entity whose body a Collider is a part of: itself, or the nearest one above that is a group. Those of a CharacterController aren't used. */
ENTITY_HANDLE collider_owner_get(const SCENE_TREE* tree, ENTITY_HANDLE entity);

/** @brief Whether they are the same, but for rounding. */
b8 collider_pieces_equal(const COLLIDER_PIECE* a, u32 a_count, const COLLIDER_PIECE* b, u32 b_count);

/** @brief 0 only without memory. It is released as often as it was taken. */
COLLIDER_SHAPE* collider_shape_take(COLLIDER_SHAPES* shapes, const COLLIDER_PIECE* pieces, u32 count);
void collider_shape_release(COLLIDER_SHAPES* shapes, COLLIDER_SHAPE* shape);
