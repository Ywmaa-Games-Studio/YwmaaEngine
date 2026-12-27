# Characters

A player or an enemy that walks. A [CharacterController](reference/components/CharacterController.md) goes up stairs and slopes, slides along walls and rides on platforms. Your code only says how fast it should go.

A RigidBody would fall over, roll and bounce. A CharacterController always stands upright and does exactly what your code says.

## A player that walks, jumps and crouches

You need the project of [First steps](first-steps.md), with its light and its camera, and the floor of [Physics](physics.md#a-box-that-falls-without-code): a **Mesh** with a **Collider** and a `scale` of 10, 1, 10.

1. In the Scene Tree, click `main`, press **+**, choose **Empty**, and name it `Player`. Set its `position` to 0, 1, 0.
2. In the Inspector, press **Add Component** and choose **CharacterController**. Green lines show how large it is. The entity is at its feet.
3. So that you can see it: click `Player`, press **+** and choose **Mesh**. Set its `position` to 0, 0.9, 0 and its `scale` to 0.5, 1.8, 0.5. This one gets no Collider.
4. Add things to walk on: more Meshes with a **Collider**, such as steps that are 0.3 high.
5. Copy this, press **Ctrl+B**, and then **F5**.

**W A S D** walks, **Q** and **E** turn, **Space** jumps, twice if you like, and **C** crouches. The box doesn't get lower then, as it is only a picture, but the player fits under low things. From an entity with the name `Trampoline`, it jumps higher.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "input/input.h"
#include "math/ymath.h"
#include "scene/scene_physics.h"
#include "scene/scene_tree.h"

static b8 jump_pressed;
static u32 jumps;  // Since it stood on something.

// In every frame. Turning is seen at once.
static void update(GAME* game) {
    // A frame can be without a step, so it is remembered until the next one.
    if (input_is_key_just_pressed(KEY_SPACE)) jump_pressed = true;

    SCENE_TREE* tree = game->tree;
    const f32 turn = (f32)input_is_key_pressed(KEY_Q) - (f32)input_is_key_pressed(KEY_E);
    if (turn == 0.0f) return;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->character_controller, tree->transform}});
    while (yquery_next(&query)) {
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            const Quaternion more = Quaternion_from_axis_angle((Vector3){0.0f, 1.0f, 0.0f}, turn * 3.0f * game->delta_time, true);
            transforms[i].rotation = Quaternion_multiply(more, transforms[i].rotation);
        }
        yquery_tag_add(&query, tree->dirty);
    }
}

// Whether it stands on an entity with this name.
static b8 stands_on(const GAME* game, ENTITY_HANDLE character, const char* name) {
    PHYSICS_CHARACTER_GROUND ground;
    if (!scene_physics_character_ground(game->physics, character, &ground)) return false;
    const NAME_COMP* found = yworld_get(game->tree->world, ground.entity, game->tree->name);
    return found && found->name == yname_create(name);
}

static void walk(const GAME* game, ENTITY_HANDLE entity, CHARACTER_CONTROLLER_COMP* c, const TRANSFORM_COMP* transform) {
    // Forward is -Z, and turned as the player is.
    const Vector3 direction = {(f32)input_is_key_pressed(KEY_D) - (f32)input_is_key_pressed(KEY_A), 0.0f, (f32)input_is_key_pressed(KEY_S) - (f32)input_is_key_pressed(KEY_W)};
    const Vector3 turned = Vector3_transform(direction, Quaternion_to_Matrice4(transform->rotation));
    const b8 crouches = input_is_key_pressed(KEY_C);
    const f32 speed = crouches ? 2.0f : 4.0f;
    c->velocity.x = turned.x * speed;
    c->velocity.z = turned.z * speed;
    c->height = crouches ? 1.0f : 1.8f;

    if (c->is_on_ground) jumps = 0;
    else if (jumps == 0 && c->air_time > 0.1f) jumps = 1;  // It walked over an edge: for 0.1 seconds, it can still jump.
    if (jump_pressed && jumps < 2) {
        c->velocity.y = stands_on(game, entity, "Trampoline") ? 10.0f : 5.0f;
        ++jumps;
    }
}

// In every step of the physics.
static void fixed_update(GAME* game) {
    SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->character_controller, tree->transform}});
    while (yquery_next(&query)) {
        CHARACTER_CONTROLLER_COMP* characters = yquery_column(&query, tree->character_controller);
        const TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) walk(game, query.entities[i], &characters[i], &transforms[i]);
    }
    jump_pressed = false;
}

static b8 start(GAME* game) {
    (void)game;
    jump_pressed = false;
    jumps = 0;
    return true;
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update, .fixed_update = fixed_update};
    return true;
}
```

Every character in the scene does what the keys say. With enemies, give the player a component of its own, as in [Input](input.md#a-player-that-moves), and ask for that one too.

To see through its eyes, drag the camera onto `Player` in the Scene Tree, and set its `position` to 0, 1.6, 0.

## `velocity`

In each step, your code writes how fast it should go, and the engine moves it. Afterwards, `velocity` has what is left: after a wall stopped it, that direction is 0.

- **Write it in every step.** If nobody does, it keeps its speed and never stops: there is no friction.
- **`x` and `z` are yours.** `y` is the engine's: it makes it fall. Only write it for a jump.
- **On something that moves,** it is how fast it walks *on* it. With 0, it stays where it is on a platform, a lift or a turning disc. If it jumps off, it keeps the platform's speed.
- **You don't have to set `tree->dirty`** for this component. For the Transform you do, as always.
- **To put it somewhere else,** change its Transform. It is there at once.

## Choose what the engine does

| You want | Do this |
|---|---|
| Your own falling, such as a slow glide | `gravity_factor` = 0, and write `velocity.y` too |
| Fly, swim, or float in space | `motion` = `floating`. It goes where `velocity` points, and walls stop it |
| Walk on a wall or around a planet | `up`: where its head is. Gravity pulls it the other way |
| It doesn't push boxes away | `push_force` = 0. More pushes harder |
| Others can walk through it | `is_solid` = false. Areas still notice it |
| It walks through some things | Take their layers out of `mask` |
| It can't walk up this hill | `slope_limit`, in degrees |
| It doesn't turn with a turning platform | `turns_with_ground` = false |

These can change at any time. A dash is a high `velocity` for a few steps. It is fast, but it doesn't go through walls.

## Crouch

Write a smaller `height`. It shrinks at once, and its feet stay where they are. Write the larger one to stand up again: it waits until there is room above it. How high it is right now: `scene_physics_character_height`.

## What does it stand on?

`is_on_ground` tells whether it stands, and `air_time` how long ago it did. The rest is one question away:

```c
// Whether it stands on an entity with this name.
static b8 stands_on(const GAME* game, ENTITY_HANDLE character, const char* name) {
    PHYSICS_CHARACTER_GROUND ground;
    if (!scene_physics_character_ground(game->physics, character, &ground)) return false;
    const NAME_COMP* found = yworld_get(game->tree->world, ground.entity, game->tree->name);
    return found && found->name == yname_create(name);
}
```

It also has the point, the direction of the ground (`normal`), and how fast the ground moves.

## Platforms

A platform is an entity with a **Collider** and a **RigidBody** with `type` = `kinematic`. Change its Transform in `fixed_update`. Moved in `update`, what stands on it would tremble.

## Many characters

One character costs about 3 microseconds per step on a fast PC: 240 of them 0.7 ms, and 1,000 of them 3.2 ms, all on one core. A phone or a headset needs more; that wasn't measured yet. The switches above change little of that. Those that stand still cost 40% less.

So players, enemies and a group of soldiers can all be characters. For thousands, such as in a strategy game, write a [system](systems.md#systems-in-each-step) that moves them on all cores with simpler rules. When the player takes over one of them, add a CharacterController to that one, and remove it later.

## Good to know

- **It needs no Collider and no RigidBody.** Its shape is always the capsule. For a shield or a sword, add an entity below it with a Collider and a kinematic RigidBody. The character itself isn't stopped by what is below it.
- **It does nothing:** does somebody write `velocity`? Does it have a Transform?
- **It doesn't go up the stairs:** the steps are higher than `step_height`.
- **It gets larger with the entity's scale.** The green lines show it.
- **A TriggerArea notices it** like a body, and `scene_physics_area_events` names the entity with the CharacterController.

More: [Physics](reference/physics.md) has all functions.

Next: [Systems on several cores](systems.md).
