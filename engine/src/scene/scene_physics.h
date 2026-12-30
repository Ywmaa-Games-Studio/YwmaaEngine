#pragma once
// The physics of a SCENE_TREE: its RigidBody, Collider, TriggerArea and CharacterController components come to life (builtin_components.h). It is
// beside the tree, and whoever runs the tree also runs this: core/game_run.h does it for a game. An editor has none.
//
//     SCENE_PHYSICS* physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = tree});
//
//     // Every frame, before scene_tree_update. It makes as many steps as the time needs, and what is drawn moves smoothly.
//     scene_physics_update(physics, delta_time);
//     scene_tree_update(tree);
//
//     // Or without frames, such as on a server, in a test or for learning: exactly one step.
//     scene_physics_step(physics);
//
// The components are how to talk to it. Written through a pointer, they need the tag tree->dirty, as always.
// - A Transform of a dynamic body that was written puts it there, without giving it speed. That of a kinematic one is where it
//   goes in the next step, pushing others out of its way.
// - After a step, Transform and the velocities of a RigidBody have what the physics made of them.
// - Characters are moved in each step, before the bodies. Their components are read each time, without the tag. A Transform that
//   was written puts a character there. Only turned, it is drawn like that at once, so a player's view can turn in every frame.
// - Transform is where a body really is. It is drawn a bit behind, between the last two steps: that is WorldTransform.
//
// Built with -Dphysics=none, everything here works, and nothing moves.

#include "physics/yphysics.h"
#include "scene_tree.h"
#include "yworld_snapshot.h"

typedef struct SCENE_PHYSICS SCENE_PHYSICS;

typedef void (*PFN_SCENE_PHYSICS_STEP)(SCENE_PHYSICS* physics, void* user_data);

typedef struct SCENE_PHYSICS_CONFIG {
    /** @brief It has to outlive the physics, and can have only one. */
    SCENE_TREE* tree;
    /** @brief Whether gravity is used. Without, it is 9.81 m/s² down. */
    b8 has_gravity;
    Vector3 gravity;
    /** @brief 0: 60. More is more exact, and costs more. */
    f32 steps_per_second;
    /** @brief 0: 4096, or twice as many as there are at the start. They can't become more later. */
    u32 max_bodies;
    /** @brief Steps run on the calling thread alone. For many small trees at once. */
    b8 single_threaded;
    /** @brief Optional: around each step, also in scene_physics_update. What they change counts at once. */
    PFN_SCENE_PHYSICS_STEP before_step;
    PFN_SCENE_PHYSICS_STEP after_step;
    void* user_data;
} SCENE_PHYSICS_CONFIG;

/** @brief 0 if there is no memory, or the tree has one already. */
YAPI SCENE_PHYSICS* scene_physics_create(const SCENE_PHYSICS_CONFIG* config);
/** @brief Before scene_tree_destroy. The entities stay as they are. */
YAPI void scene_physics_destroy(SCENE_PHYSICS* physics);

/** @brief One frame. After a long one, at most 8 steps are made and the rest is left out, so that it can't take longer and longer. */
YAPI void scene_physics_update(SCENE_PHYSICS* physics, f32 delta_time);
/** @brief Exactly one step. Not while a query runs. */
YAPI void scene_physics_step(SCENE_PHYSICS* physics);
/** @brief Seconds per step. */
YAPI f32 scene_physics_step_time(const SCENE_PHYSICS* physics);
/** @brief How many steps there have been. */
YAPI u64 scene_physics_step_count(const SCENE_PHYSICS* physics);
YAPI void scene_physics_gravity_set(SCENE_PHYSICS* physics, Vector3 gravity);

//START Events
// In before_step (a game's fixed_update) and after_step, they are those of the last step that was made. Otherwise, all of the
// last scene_physics_update. They are in the same order each time, however many cores there are.

typedef enum E_PHYSICS_EVENT {
    PHYSICS_EVENT_ENTER,
    PHYSICS_EVENT_STAY,  // Only if reports_stay is on: once per step, from the second one.
    PHYSICS_EVENT_EXIT,  // Also when one of the two is removed. Its handle is then of an entity that is gone.
} E_PHYSICS_EVENT;

/** @brief Something in a TriggerArea. */
typedef struct PHYSICS_AREA_EVENT {
    E_PHYSICS_EVENT kind;
    ENTITY_HANDLE area;
    /** @brief The entity with the RigidBody or the CharacterController, or with the Collider if it has none. */
    ENTITY_HANDLE body;
} PHYSICS_AREA_EVENT;

/** @brief Two bodies, of which at least one has reports_contacts. */
typedef struct PHYSICS_CONTACT_EVENT {
    E_PHYSICS_EVENT kind;
    ENTITY_HANDLE a;
    ENTITY_HANDLE b;
    // Of the last step in which they touched.
    Vector3 position;
    Vector3 normal;  // From a to b, length 1.
} PHYSICS_CONTACT_EVENT;

/** @brief Valid until the next step. */
YAPI const PHYSICS_AREA_EVENT* scene_physics_area_events(const SCENE_PHYSICS* physics, u32* out_count);
YAPI const PHYSICS_CONTACT_EVENT* scene_physics_contact_events(const SCENE_PHYSICS* physics, u32* out_count);
/** @brief What is in an area after the last step. @returns How many there are, which can be more than max_count. */
YAPI u32 scene_physics_area_bodies(const SCENE_PHYSICS* physics, ENTITY_HANDLE area, ENTITY_HANDLE* out_bodies, u32 max_count);

//END Events

//START Pushing and asking
// `entity` has a RigidBody, or a Collider that belongs to one. These are false if it isn't dynamic. Not from several threads at once.

/** @brief In newtons, for the next step only: call it in each one. See also RigidBody's constant_force. */
YAPI b8 scene_physics_force_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 force);
/** @brief The same for turning, in newton meters. */
YAPI b8 scene_physics_torque_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 torque);
/** @brief Changes its speed at once, such as a jump or a hit: kg times m/s. */
YAPI b8 scene_physics_impulse_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse);
/** @brief At a point of the world, so that it also turns. */
YAPI b8 scene_physics_impulse_add_at(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse, Vector3 point);
YAPI b8 scene_physics_velocity_set(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular);
/** @brief For a kinematic body whose Transform was just written: it is there at once, and pushes nothing on the way. */
YAPI b8 scene_physics_teleport(SCENE_PHYSICS* physics, ENTITY_HANDLE entity);

/** @brief What a CharacterController stands on, or slides down if it is too steep. */
typedef struct PHYSICS_CHARACTER_GROUND {
    /** @brief As in PHYSICS_AREA_EVENT.body. ENTITY_HANDLE_INVALID if it is gone. */
    ENTITY_HANDLE entity;
    Vector3 position;
    Vector3 normal;
    /** @brief How fast the ground moves there, in m/s. */
    Vector3 velocity;
    b8 is_too_steep;
} PHYSICS_CHARACTER_GROUND;

/** @brief False if it is in the air, floats, or there was no step yet. */
YAPI b8 scene_physics_character_ground(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity, PHYSICS_CHARACTER_GROUND* out_ground);
/** @brief How high it is now, in meters with the entity's scale. More than its component says: there is no room to stand up. 0 if it isn't a character. */
YAPI f32 scene_physics_character_height(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity);

typedef struct PHYSICS_RAY_HIT {
    /** @brief As in PHYSICS_AREA_EVENT.body. */
    ENTITY_HANDLE entity;
    Vector3 position;
    Vector3 normal;
    f32 distance;
} PHYSICS_RAY_HIT;

/** @brief The nearest thing on a line. @param filter Can be 0. For more than that: the yphysics_ functions with the two below. */
YAPI b8 scene_physics_ray_cast(const SCENE_PHYSICS* physics, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, PHYSICS_RAY_HIT* out_hit);

/** @brief For physics/yphysics.h. All zero before there is a body, or without a backend. Don't destroy bodies of it. */
YAPI YPHYSICS_WORLD scene_physics_world_get(const SCENE_PHYSICS* physics);
/** @brief The entity's body, or the one that its Collider is a part of. All zero if there is none. */
YAPI YPHYS_BODY_HANDLE scene_physics_body_get(SCENE_PHYSICS* physics, ENTITY_HANDLE entity);
/** @brief Whose body it is, from YPHYS_HIT.user_data. */
YAPI ENTITY_HANDLE scene_physics_entity_get(const SCENE_PHYSICS* physics, u64 user_data);

// ---- Deterministic snapshot / restore / hash ----

YAPI b8 scene_physics_snapshot_save(const SCENE_PHYSICS* physics, void* out_buffer, u64 buffer_capacity, u64* out_size);
YAPI b8 scene_physics_snapshot_restore(SCENE_PHYSICS* physics, const void* buffer, u64 size);
YAPI b8 scene_physics_snapshot_hash(const SCENE_PHYSICS* physics, u64* out_hash);
YAPI YWORLD_SNAPSHOT_HOOK scene_physics_snapshot_hook(SCENE_PHYSICS* physics);

//END Pushing and asking
