#include "physics_demo.h"

#include <math/ymath.h>
#include <physics/yphysics.h>
#include <physics/yphysics_debug.h>
#include <renderer/debug_lines.h>

#define STEP_SECONDS (1.0f / 60.0f)
// After a long frame it rather goes slower than to make the next one long too.
#define MAX_STEPS_PER_FRAME 4U
#define GROUND_CELLS 10U
#define GROUND_POINTS ((GROUND_CELLS + 1U) * (GROUND_CELLS + 1U))
#define GROUND_CELL_SIZE 5.0f
#define SHAPE_COUNT 6U
#define BODY_COUNT 48U
#define PLATFORM_HEIGHT 6.0f
#define RAY_LENGTH 60.0f

static Vector3 at(const PHYSICS_DEMO* demo, f32 x, f32 y, f32 z) {
    return (Vector3){{{demo->center.x + x, demo->center.y + y, demo->center.z + z}}};
}

static b8 ground_create(PHYSICS_DEMO* demo) {
    Vector3 points[GROUND_POINTS];
    u32 indices[GROUND_CELLS * GROUND_CELLS * 6U];
    u32 index_count = 0;
    const f32 half = (f32)GROUND_CELLS * GROUND_CELL_SIZE * 0.5f;
    for (u32 z = 0; z <= GROUND_CELLS; ++z) {
        for (u32 x = 0; x <= GROUND_CELLS; ++x) {
            const u32 point = z * (GROUND_CELLS + 1U) + x;
            // A bowl, so that nothing rolls away.
            const f32 px = (f32)x * GROUND_CELL_SIZE - half, pz = (f32)z * GROUND_CELL_SIZE - half;
            points[point] = (Vector3){{{px, (px * px + pz * pz) * 0.012f + ysin(px * 0.5f) * ycos(pz * 0.4f), pz}}};
            if (x == GROUND_CELLS || z == GROUND_CELLS) continue;
            const u32 next = point + GROUND_CELLS + 1U;
            const u32 corners[6] = {point, next, next + 1U, point, next + 1U, point + 1U};
            for (u32 i = 0; i < 6U; ++i) indices[index_count++] = corners[i];
        }
    }
    YPHYS_SHAPE_HANDLE shape;
    YPHYS_BODY_HANDLE body;
    const YPHYS_SHAPE_DESC desc = {.type = YPHYS_SHAPE_TYPE_MESH, .points = points, .point_count = GROUND_POINTS, .indices = indices, .index_count = index_count};
    return yphysics_shape_create(demo->world, &desc, &shape) && yphysics_body_create(demo->world, &(YPHYS_BODY_DESC){.shape = shape, .position = demo->center, .friction = 0.6f}, &body);
}

static b8 shapes_create(PHYSICS_DEMO* demo, YPHYS_SHAPE_HANDLE* out_shapes) {
    // A gem: a point below, a ring of five, and a smaller one above.
    Vector3 gem[11] = {{{{0.0f, -2.0f, 0.0f}}}};
    for (u32 i = 0; i < 5U; ++i) {
        const f32 angle = (f32)i * (2.0f * Y_PI / 5.0f);
        gem[1U + i] = (Vector3){{{ycos(angle) * 2.0f, 0.2f, ysin(angle) * 2.0f}}};
        gem[6U + i] = (Vector3){{{ycos(angle) * 1.2f, 1.2f, ysin(angle) * 1.2f}}};
    }
    const YPHYS_SHAPE_DESC descs[SHAPE_COUNT - 1U] = {
        {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {{{1.5f, 1.0f, 1.5f}}}},
        {.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 1.4f},
        {.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 0.9f, .half_height = 1.2f},
        {.type = YPHYS_SHAPE_TYPE_CYLINDER, .radius = 1.3f, .half_height = 1.2f},
        {.type = YPHYS_SHAPE_TYPE_HULL, .points = gem, .point_count = 11},
    };
    for (u32 i = 0; i < SHAPE_COUNT - 1U; ++i) {
        if (!yphysics_shape_create(demo->world, &descs[i], &out_shapes[i])) return false;
    }
    // A hammer.
    const YPHYS_SHAPE_CHILD children[2] = {{.shape = out_shapes[2]}, {.shape = out_shapes[0], .position = {{{0.0f, 2.5f, 0.0f}}}}};
    const YPHYS_SHAPE_DESC compound = {.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 2};
    return yphysics_shape_create(demo->world, &compound, &out_shapes[SHAPE_COUNT - 1U]);
}

static Vector3 platform_position(const PHYSICS_DEMO* demo, u32 step_count) {
    return at(demo, ysin((f32)step_count * STEP_SECONDS) * 12.0f, PLATFORM_HEIGHT, -8.0f);
}

static b8 bodies_create(PHYSICS_DEMO* demo) {
    YPHYS_SHAPE_HANDLE shapes[SHAPE_COUNT], plate;
    YPHYS_BODY_HANDLE body;
    if (!ground_create(demo) || !shapes_create(demo, shapes)) return false;
    if (!yphysics_shape_create(demo->world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {{{6.0f, 0.4f, 5.0f}}}}, &plate)) return false;
    const YPHYS_BODY_DESC platform = {.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = plate, .position = platform_position(demo, 0), .friction = 0.8f};
    if (!yphysics_body_create(demo->world, &platform, &demo->platform)) return false;
    for (u32 i = 0; i < BODY_COUNT; ++i) {
        const YPHYS_BODY_DESC desc = {
            .type = YPHYS_BODY_TYPE_DYNAMIC,
            .shape = shapes[i % SHAPE_COUNT],
            .position = at(demo, (f32)(i % 4U) * 6.0f - 9.0f, 14.0f + (f32)(i / 16U) * 6.0f, (f32)(i / 4U % 4U) * 6.0f - 9.0f),
            .rotation = Quaternion_from_axis_angle((Vector3){{{1.0f, 0.5f, 0.25f}}}, (f32)i, true),
            .friction = 0.5f,
            .restitution = 0.2f,
            .linear_damping = 0.05f,
            .angular_damping = 0.05f,
        };
        if (!yphysics_body_create(demo->world, &desc, &body)) return false;
    }
    return true;
}

b8 physics_demo_start(PHYSICS_DEMO* demo, Vector3 center, b8 overlay) {
    physics_demo_stop(demo);
    demo->center = center;
    demo->overlay = overlay;
    // Things ten times as large would seem to fall slowly.
    const YPHYSICS_WORLD_CONFIG config = {.has_gravity = true, .gravity = {{{0.0f, -40.0f, 0.0f}}}, .max_bodies = 128};
    if (!yphysics_is_available() || !yphysics_world_create(&config, &demo->world)) return false;
    if (bodies_create(demo)) return true;
    physics_demo_stop(demo);
    return false;
}

void physics_demo_stop(PHYSICS_DEMO* demo) {
    yphysics_world_destroy(demo->world);
    *demo = (PHYSICS_DEMO){0};
}

b8 physics_demo_is_running(const PHYSICS_DEMO* demo) {
    return yphysics_world_is_valid(demo->world);
}

void physics_demo_steps_run(PHYSICS_DEMO* demo, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        ++demo->step_count;
        yphysics_body_move_to(demo->world, demo->platform, platform_position(demo, demo->step_count), (Quaternion){0}, STEP_SECONDS);
        yphysics_world_step(demo->world, STEP_SECONDS, 1);
    }
}

// Turns around the middle and looks down.
static void ray_draw(const PHYSICS_DEMO* demo) {
    const f32 angle = (f32)demo->step_count * STEP_SECONDS * 0.7f;
    const Vector3 from = at(demo, ycos(angle) * 7.0f, 30.0f, ysin(angle) * 7.0f);
    YPHYS_HIT hit;
    const DEBUG_LINE_STYLE ray = {.color = {{{1.0f, 0.2f, 0.3f, 1.0f}}}, .width = 2.0f, .overlay = demo->overlay};
    const DEBUG_LINE_STYLE normal = {.color = {{{1.0f, 1.0f, 0.2f, 1.0f}}}, .width = 3.0f, .overlay = demo->overlay};
    if (!yphysics_ray_cast(demo->world, from, Vector3_down(), RAY_LENGTH, 0, &hit, 1)) return;
    debug_line(from, hit.position, &ray);
    debug_arrow(hit.position, Vector3_add(hit.position, Vector3_multiply_scalar(hit.normal, 4.0f)), &normal);
}

void physics_demo_update(PHYSICS_DEMO* demo, f32 delta_time) {
    if (!physics_demo_is_running(demo)) return;
    demo->leftover += delta_time;
    u32 count = (u32)(demo->leftover / STEP_SECONDS);
    demo->leftover -= (f32)count * STEP_SECONDS;
    if (count > MAX_STEPS_PER_FRAME) count = MAX_STEPS_PER_FRAME;
    physics_demo_steps_run(demo, count);
    yphysics_debug_draw(demo->world, &(YPHYSICS_DEBUG_STYLE){.overlay = demo->overlay});
    ray_draw(demo);
}
