# Physics

Things fall, bump into each other and roll away, without code. A Collider and a RigidBody do that. For somebody who walks there is another one, with [a page of its own](characters.md). Your code pushes them, and hears who comes into an area.

| Component | What it makes of an entity |
|---|---|
| [Collider](reference/components/Collider.md) | Something that others bump into. On its own it stands still: a floor, a wall |
| [RigidBody](reference/components/RigidBody.md), with a Collider | Something that falls and is pushed: a box, a ball |
| [TriggerArea](reference/components/TriggerArea.md), with a Collider | An area that tells your code who comes in and goes out: a door, water, a goal |
| [AreaSwitch](reference/components/AreaSwitch.md), with a TriggerArea | Switches something on or off while a character is in the area, [without code](scenes.md#switch-something-on-when-somebody-comes) |

## A box that falls, without code

You need the project of [First steps](first-steps.md), with its light and its camera.

1. In the Scene Tree, click `main`, press **+**, choose **Mesh**, and name it `Floor`. Set its `scale` to 10, 1, 10.
2. In the Inspector, press **Add Component** and choose **Collider**. It is a box and gets larger with the entity, so it fits already.
3. Click `main` again, add another **Mesh**, name it `Box`, and lift it: the middle number of `position`, to `4`.
4. Give it a **Collider** and a **RigidBody**.
5. Press **F5**. The box falls and lands on the floor.

In the editor nothing falls. It shows the Collider of what is selected in green, and that of an area in violet.

## An example with code

Move the box aside: the first number of its `position`, to `3`. Then add an area: below `main`, an **Empty** named `Goal` in the middle, at 0, 1, 0, with a **TriggerArea** and a **Collider**.

- **Space** drops a ball from above.
- What comes into the area is thrown up again. The Console counts.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"
#include "input/input.h"
#include "scene/scene_physics.h"
#include "scene/scene_tree.h"

static u32 goals;

static void ball_drop(GAME* game) {
    SCENE_TREE* tree = game->tree;
    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    transform.position.y = 5.0f;
    RIGID_BODY_COMP body = RIGID_BODY_COMP_DEFAULT;
    body.mass = 1.0f;
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.shape = COLLIDER_SPHERE;
    collider.radius = 0.5f;
    const MESH_INSTANCE_COMP mesh = {.mesh = SCENE_BOX_MESH};  // There is no ball without a file, so it looks like a box.
    const COMPONENT_VALUE values[] = {
        {tree->transform, &transform},
        {tree->rigid_body, &body},
        {tree->collider, &collider},
        {tree->mesh_instance, &mesh},
    };
    const ENTITY_HANDLE ball = yworld_spawn(tree->world, values, 4);
    scene_tree_parent_set(tree, ball, game->scene);
}

// Looks from 8 m down to 4 m, where the next ball would appear.
static b8 place_is_free(const GAME* game) {
    PHYSICS_RAY_HIT hit;
    const Vector3 from = {0.0f, 8.0f, 0.0f}, down = {0.0f, -1.0f, 0.0f};
    return !scene_physics_ray_cast(game->physics, from, down, 4.0f, 0, &hit);
}

// In every frame.
static void update(GAME* game) {
    if (input_is_key_just_pressed(KEY_SPACE) && place_is_free(game)) ball_drop(game);
}

// In every step of the physics, 60 times per second on every computer.
static void fixed_update(GAME* game) {
    u32 count = 0;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].kind != PHYSICS_EVENT_ENTER) continue;
        ++goals;
        PRINT_INFO("Goal number %u!", goals);
        // It weighs 1 kg, so 15 makes it faster by 15 m/s.
        scene_physics_impulse_add(game->physics, events[i].body, (Vector3){0.0f, 15.0f, 0.0f});
    }
}

static b8 start(GAME* game) {
    (void)game;
    goals = 0;
    return true;
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update, .fixed_update = fixed_update};
    return true;
}
```

## `update` or `fixed_update`?

The physics always makes steps of the same length, 60 per second. A slow frame has several, and a fast one can have none. `fixed_update` runs before each step.

| In `update` | In `fixed_update` |
|---|---|
| Keys that were just pressed: a frame without a step would miss them | Forces, and everything else that pushes for a while |
| The camera, menus, sounds | What came into an area, and what touched |
| What only has to look right | What decides who wins |

To jump with a key, remember in `update` that it was pressed, and jump in the next `fixed_update`. What is drawn moves smoothly at any frame rate.

`game->delta_time` is right in both: in `fixed_update` it is the length of a step. For thousands of things there are [systems](systems.md#systems-in-each-step) for steps too.

## Move a body

| You want | Do this |
|---|---|
| Push it all the time, such as an engine | `scene_physics_force_add`, in each `fixed_update` |
| Hit it once, such as a jump | `scene_physics_impulse_add` |
| Give it a certain speed | `scene_physics_velocity_set`, or change `linear_velocity` of its RigidBody |
| Put it somewhere else | Change its Transform. It keeps its speed and doesn't bump into anything on the way |
| Let a platform or a door move, and push others | `type` = `kinematic`, and change its Transform in each `fixed_update` |
| Put a kinematic one somewhere else, without pushing | Change its Transform, then `scene_physics_teleport` |

As always, [tell the engine what you changed](scenes.md#tell-the-engine-what-you-changed).

## Shapes

- **One body, several colliders:** put more Colliders on entities below the one with the RigidBody. Together they are one body, such as a table with four legs.
- **Things that move:** box, sphere, capsule, cylinder, or `hull` for a model. A hull is the model without its hollows.
- **Things that stay:** also `mesh`, which has every triangle of the model.
- **Not everything should bump into everything:** give them different `layer`s, and take those out of `mask` that they should pass through. Both sides have to want it.

## Look around

`scene_physics_ray_cast` finds the first thing on a line, such as what a shot hits or whether there is ground below. In the example, a ball is only dropped if there is room for it:

```c
// Looks from 8 m down to 4 m, where the next ball would appear.
static b8 place_is_free(const GAME* game) {
    PHYSICS_RAY_HIT hit;
    const Vector3 from = {0.0f, 8.0f, 0.0f}, down = {0.0f, -1.0f, 0.0f};
    return !scene_physics_ray_cast(game->physics, from, down, 4.0f, 0, &hit);
}
```

What it found is in `hit`: the entity, where, and how far away.

`scene_physics_area_bodies` lists who is in an area right now.

## Good to know

- **It falls through the floor:** does the floor have a Collider? Is the thing small and very fast? Then switch on `Continuous` in its RigidBody.
- **Nothing comes into the area:** areas only see bodies that can move, unless `detects_static` is on. An area doesn't see other areas.
- **What was touched:** switch on `reports_contacts` in a RigidBody, and read `scene_physics_contact_events`.
- **Who left may be gone:** when something is removed inside an area, that counts as going out. Check it with `yworld_is_alive` before you use it.
- **Gravity and steps per second** are in the file `project.yproj`: a section `[physics]` with `gravity = [0.0, -9.81, 0.0]` and `steps_per_second = 120`.

More: [Physics](reference/physics.md) has all functions.

Next: [Characters](characters.md).
