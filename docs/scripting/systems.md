# Systems on several cores

`update` runs on one core of the processor. That is enough for most games, so begin with it. When you have thousands of things that move or think, there are two ways to use all cores:

| | Good for | How |
|---|---|---|
| **Systems** | Many different jobs, such as turning, healing and thinking | Several functions run at the same time |
| **A shared query** | One job for very many entities | One function runs for many groups of entities at the same time |

## An example with both

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/plugin_schedule.h"
#include "math/ymath.h"
#include "scene/scene_tree.h"
#include "scene/yworld_jobs.h"

typedef struct SPINNER {
    f32 speed;
} SPINNER;
YPROPERTY_STRUCT(SPINNER, ((SPINNER){.speed = 90.0f}), YPROPERTY_F32(SPINNER, speed, YPROP_ALL));

typedef struct HEALTH {
    f32 now, most, per_second;
} HEALTH;
YPROPERTY_STRUCT(HEALTH, ((HEALTH){.now = 50.0f, .most = 100.0f, .per_second = 5.0f}),
    YPROPERTY_F32(HEALTH, now, YPROP_ALL),
    YPROPERTY_F32(HEALTH, most, YPROP_ALL),
    YPROPERTY_F32(HEALTH, per_second, YPROP_ALL));

typedef struct DRIFT {
    Vector3 speed;
} DRIFT;
YPROPERTY_STRUCT(DRIFT, ((DRIFT){.speed = {0.5f, 0.0f, 0.0f}}), YPROPERTY_VEC3(DRIFT, speed, YPROP_ALL));

static COMPONENT_ID spinner, health, drift;

static b8 types_register(struct YWORLD* world) {
    spinner = yworld_component_register(world, &COMPONENT_DESC_OF(SPINNER, .properties = YSTRUCT_OF(SPINNER)));
    health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH, .properties = YSTRUCT_OF(HEALTH)));
    drift = yworld_component_register(world, &COMPONENT_DESC_OF(DRIFT, .properties = YSTRUCT_OF(DRIFT)));
    return spinner != COMPONENT_ID_INVALID && health != COMPONENT_ID_INVALID && drift != COMPONENT_ID_INVALID;
}

// A system: reads SPINNER, changes Transform.
static void spinners_turn(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    const SCENE_TREE* tree = ((const GAME*)context->frame_user_data)->tree;
    YQUERY query = yquery_begin(context->world, &(YQUERY_DESC){.with = {spinner, tree->transform}});
    while (yquery_next(&query)) {
        const SPINNER* spinners = yquery_column(&query, spinner);
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            const f32 angle = deg_to_rad(spinners[i].speed * (f32)context->delta_time);
            transforms[i].rotation = Quaternion_multiply(Quaternion_from_axis_angle(Vector3_up(), angle, true), transforms[i].rotation);
        }
        yquery_tag_add(&query, tree->dirty);
    }
}

// Another one: changes only HEALTH, so it can run at the same time.
static void health_grows(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    YQUERY query = yquery_begin(context->world, &(YQUERY_DESC){.with = {health}});
    while (yquery_next(&query)) {
        HEALTH* healths = yquery_column(&query, health);
        for (u32 i = 0; i < query.count; ++i) {
            const f32 more = healths[i].now + healths[i].per_second * (f32)context->delta_time;
            healths[i].now = more < healths[i].most ? more : healths[i].most;
        }
    }
}

// One group of entities. Other cores do the other groups meanwhile.
static void group_drifts(YQUERY_CHUNK* chunk, void* user_data) {
    const GAME* game = user_data;
    const DRIFT* drifts = yquery_chunk_column_read(chunk, drift);
    TRANSFORM_COMP* transforms = yquery_chunk_column_write(chunk, game->tree->transform);
    for (u32 i = 0; i < chunk->count; ++i) {
        const Vector3 way = Vector3_multiply_scalar(drifts[i].speed, game->delta_time);
        transforms[i].position = Vector3_add(transforms[i].position, way);
    }
    yquery_chunk_tag_add(chunk, game->tree->dirty);
}

static b8 start(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    const PLUGIN_SCHEDULE_HANDLE turn = plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "spinners_turn",
        .stage = STAGE_PRE_PHYSICS,
        .fn = spinners_turn,
        .reads = {spinner},
        .writes = {tree->transform, tree->dirty},
    });
    const PLUGIN_SCHEDULE_HANDLE grow = plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "health_grows",
        .stage = STAGE_PRE_PHYSICS,
        .fn = health_grows,
        .writes = {health},
    });
    return plugin_schedule_handle_is_valid(turn) && plugin_schedule_handle_is_valid(grow);
}

static void update(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    yworld_query_parallel(tree->world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {drift, tree->transform}},
        .reads = {drift},
        .writes = {tree->transform, tree->dirty},
    }, group_drifts, game);
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .start = start, .update = update};
    return true;
}
```

Build it, add **SPINNER**, **HEALTH** and **DRIFT** to some boxes, and play. The boxes turn and drift to the right.

## Systems

A system is a function that you add once, in `start`. The engine then calls it in every frame, after `update`.

**Say what it reads and writes.** The engine needs this to know what can run at the same time:

- Two systems that only read the same component run together.
- If one writes what the other one reads or writes, they run one after the other.
- `tree->dirty` counts too. Put it into `.writes` if you call `yquery_tag_add` with it.

What you forget to list is a mistake that may show up only sometimes. An engine that was built for finding mistakes (the usual `zig build editor`) tells you about it with `undeclared component`, and stops there.

**The stage** says when it runs in the frame. For most systems `STAGE_PRE_PHYSICS` is right. The stages run one after the other, so what one stage wrote is there in the next one.

**The order in a stage:** if one system has to be first, say so: `.after = {"spinners_turn"}`.

**In a system, don't use** global variables that another system changes, and don't load scenes. Entities can be added and removed: that happens at the end of the stage. For what can only be done on the main thread, such as asking for input, set `.flags = PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY`.

## Systems in each step

Systems in `game->schedule` run once per frame. For what has to do with [physics](physics.md), add them to `game->fixed_schedule` instead. They run once per step, 60 times per second on every computer, and `context->delta_time` is the length of a step.

- `STAGE_PRE_PHYSICS`: after `fixed_update`, before the bodies move.
- `STAGE_POST_PHYSICS`: right after they moved.

The functions that push bodies, such as `scene_physics_force_add`, can't be called from several cores at once. In a system, change `constant_force` or `linear_velocity` of the RigidBody and set `tree->dirty`, or use `PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY`.

## A shared query

`yworld_query_parallel` calls your function once for each group of entities, on all cores, and returns when all are done.

- Call it from `update`. Inside a system it works too, but only on one core, because the other cores have other systems to run.
- The function only gets the components that are listed in `.reads` and `.writes`. For others, `yquery_chunk_column_read` returns 0.
- It is worth it for thousands of entities. For a few hundred, a normal query is just as fast.

## Is it worth it?

Begin with `update` and a normal query, and change it only when the game gets slow. A normal query goes through 10,000 entities in less than a millisecond, if there isn't much to do for each.

More: [Systems](reference/systems.md) and [Queries on several cores](reference/parallel-queries.md).

Next: [Finding mistakes](finding-mistakes.md).
