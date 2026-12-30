# Physics

What is in an area, what touches what, pushing bodies, and rays.

```c
#include "scene/scene_physics.h"
```

The physics of a [`SCENE_TREE`](scene-tree.md#scene_tree): its RigidBody, Collider, TriggerArea and CharacterController components come to life ([`builtin_components.h`](components-in-code.md)). It is beside the tree, and whoever runs the tree also runs this: [`core/game_run.h`](running-without-a-window.md) does it for a game. An editor has none.

```c
SCENE_PHYSICS* physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = tree});

// Every frame, before scene_tree_update. It makes as many steps as the time needs, and what is drawn moves smoothly.
scene_physics_update(physics, delta_time);
scene_tree_update(tree);

// Or without frames, such as on a server, in a test or for learning: exactly one step.
scene_physics_step(physics);
```

The components are how to talk to it. Written through a pointer, they need the tag `tree->dirty`, as always.

- A Transform of a dynamic body that was written puts it there, without giving it speed. That of a kinematic one is where it goes in the next step, pushing others out of its way.
- After a step, Transform and the velocities of a RigidBody have what the physics made of them.
- Characters are moved in each step, before the bodies. Their components are read each time, without the tag. A Transform that was written puts a character there. Only turned, it is drawn like that at once, so a player's view can turn in every frame.
- Transform is where a body really is. It is drawn a bit behind, between the last two steps: that is WorldTransform.

Built with -Dphysics=none, everything here works, and nothing moves.

### scene_physics_step_time

```c
f32 scene_physics_step_time(const SCENE_PHYSICS* physics);
```

Seconds per step.

### scene_physics_step_count

```c
u64 scene_physics_step_count(const SCENE_PHYSICS* physics);
```

How many steps there have been.

### scene_physics_gravity_set

```c
void scene_physics_gravity_set(SCENE_PHYSICS* physics, Vector3 gravity);
```

## Events

In `before_step` (a game's `fixed_update`) and `after_step`, they are those of the last step that was made. Otherwise, all of the last `scene_physics_update`. They are in the same order each time, however many cores there are.

### E_PHYSICS_EVENT

```c
typedef enum E_PHYSICS_EVENT {
    PHYSICS_EVENT_ENTER,
    PHYSICS_EVENT_STAY,  // Only if reports_stay is on: once per step, from the second one.
    PHYSICS_EVENT_EXIT,  // Also when one of the two is removed. Its handle is then of an entity that is gone.
} E_PHYSICS_EVENT;
```

### PHYSICS_AREA_EVENT

```c
typedef struct PHYSICS_AREA_EVENT {
    E_PHYSICS_EVENT kind;
    ENTITY_HANDLE area;
    // The entity with the RigidBody or the CharacterController, or with the Collider if it has none.
    ENTITY_HANDLE body;
} PHYSICS_AREA_EVENT;
```

Something in a TriggerArea.

### PHYSICS_CONTACT_EVENT

```c
typedef struct PHYSICS_CONTACT_EVENT {
    E_PHYSICS_EVENT kind;
    ENTITY_HANDLE a;
    ENTITY_HANDLE b;
    // Of the last step in which they touched.
    Vector3 position;
    Vector3 normal;  // From a to b, length 1.
} PHYSICS_CONTACT_EVENT;
```

Two bodies, of which at least one has `reports_contacts`.

### scene_physics_area_events

```c
const PHYSICS_AREA_EVENT* scene_physics_area_events(const SCENE_PHYSICS* physics, u32* out_count);
```

Valid until the next step.

### scene_physics_contact_events

```c
const PHYSICS_CONTACT_EVENT* scene_physics_contact_events(const SCENE_PHYSICS* physics, u32* out_count);
```

### scene_physics_area_bodies

```c
u32 scene_physics_area_bodies(const SCENE_PHYSICS* physics, ENTITY_HANDLE area, ENTITY_HANDLE* out_bodies, u32 max_count);
```

What is in an area after the last step. @returns How many there are, which can be more than `max_count`.

## Pushing and asking

`entity` has a RigidBody, or a Collider that belongs to one. These are false if it isn't dynamic. Not from several threads at once.

### scene_physics_force_add

```c
b8 scene_physics_force_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 force);
```

In newtons, for the next step only: call it in each one. See also RigidBody's `constant_force`.

### scene_physics_torque_add

```c
b8 scene_physics_torque_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 torque);
```

The same for turning, in newton meters.

### scene_physics_impulse_add

```c
b8 scene_physics_impulse_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse);
```

Changes its speed at once, such as a jump or a hit: kg times m/s.

### scene_physics_impulse_add_at

```c
b8 scene_physics_impulse_add_at(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse, Vector3 point);
```

At a point of the world, so that it also turns.

### scene_physics_velocity_set

```c
b8 scene_physics_velocity_set(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular);
```

### scene_physics_teleport

```c
b8 scene_physics_teleport(SCENE_PHYSICS* physics, ENTITY_HANDLE entity);
```

For a kinematic body whose Transform was just written: it is there at once, and pushes nothing on the way.

### PHYSICS_CHARACTER_GROUND

```c
typedef struct PHYSICS_CHARACTER_GROUND {
    // As in PHYSICS_AREA_EVENT.body. ENTITY_HANDLE_INVALID if it is gone.
    ENTITY_HANDLE entity;
    Vector3 position;
    Vector3 normal;
    // How fast the ground moves there, in m/s.
    Vector3 velocity;
    b8 is_too_steep;
} PHYSICS_CHARACTER_GROUND;
```

What a CharacterController stands on, or slides down if it is too steep.

### scene_physics_character_ground

```c
b8 scene_physics_character_ground(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity, PHYSICS_CHARACTER_GROUND* out_ground);
```

False if it is in the air, floats, or there was no step yet.

### scene_physics_character_height

```c
f32 scene_physics_character_height(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity);
```

How high it is now, in meters with the entity's scale. More than its component says: there is no room to stand up. 0 if it isn't a character.

### PHYSICS_RAY_HIT

```c
typedef struct PHYSICS_RAY_HIT {
    // As in PHYSICS_AREA_EVENT.body.
    ENTITY_HANDLE entity;
    Vector3 position;
    Vector3 normal;
    f32 distance;
} PHYSICS_RAY_HIT;
```

### scene_physics_ray_cast

```c
b8 scene_physics_ray_cast(const SCENE_PHYSICS* physics, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, PHYSICS_RAY_HIT* out_hit);
```

The nearest thing on a line. @param filter Can be 0. For more than that: the `yphysics_` functions with the two below.

### scene_physics_world_get

```c
YPHYSICS_WORLD scene_physics_world_get(const SCENE_PHYSICS* physics);
```

For `physics/yphysics.h`. All zero before there is a body, or without a backend. Don't destroy bodies of it.

### scene_physics_body_get

```c
YPHYS_BODY_HANDLE scene_physics_body_get(SCENE_PHYSICS* physics, ENTITY_HANDLE entity);
```

The entity's body, or the one that its Collider is a part of. All zero if there is none.

### scene_physics_entity_get

```c
ENTITY_HANDLE scene_physics_entity_get(const SCENE_PHYSICS* physics, u64 user_data);
```

Whose body it is, from `YPHYS_HIT.user_data`.

## Deterministic snapshot / restore / hash

### scene_physics_snapshot_save

```c
b8 scene_physics_snapshot_save(const SCENE_PHYSICS* physics, void* out_buffer, u64 buffer_capacity, u64* out_size);
```

### scene_physics_snapshot_restore

```c
b8 scene_physics_snapshot_restore(SCENE_PHYSICS* physics, const void* buffer, u64 size);
```

### scene_physics_snapshot_hash

```c
b8 scene_physics_snapshot_hash(const SCENE_PHYSICS* physics, u64* out_hash);
```

### scene_physics_snapshot_hook

```c
YWORLD_SNAPSHOT_HOOK scene_physics_snapshot_hook(SCENE_PHYSICS* physics);
```
