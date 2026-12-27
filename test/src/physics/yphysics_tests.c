#include "yphysics_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <physics/yphysics.h>
#include <systems/job_system.h>

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#ifdef YPHYSICS_NONE

static u8 yphysics_should_do_nothing_without_a_backend(void) {
    YPHYSICS_WORLD world = {1, 1};
    expect_to_be_false(yphysics_is_available());
    expect_to_be_false(yphysics_world_create(0, &world));
    expect_should_be(0U, world.generation);
    expect_to_be_false(yphysics_world_is_valid(world));
    expect_should_be((u32)YPHYSICS_STEP_FAILED, yphysics_world_step(world, 1.0f / 60.0f, 1));
    yphysics_world_destroy(world);
    return true;
}

void yphysics_register_tests(void) {
    test_manager_register_test(yphysics_should_do_nothing_without_a_backend, "Physics: does nothing without a backend");
}

#else

#include <physics_jolt_plugin_main.h>

#define STEP (1.0f / 60.0f)

// Jolt gets some of its blocks when they are first needed, in the first steps. After that, a step only allocates what it
// frees again, for rebuilding the tree of what moved.
#define WARM_UP_STEPS 20U

static void* jobs_start(void) {
    JOB_SYSTEM_CONFIG config = {.max_job_thread_count = 5, .frame_worker_count = 4, .io_worker_count = 1};
    u64 size = 0;
    if (!job_system_init(&size, 0, &config)) return 0;
    void* state = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    if (state && !job_system_init(&size, state, &config)) {
        yfree(state);
        return 0;
    }
    return state;
}

static void jobs_stop(void* state) {
    if (!state) return;
    job_system_shutdown(state);
    yfree(state);
}

static b8 box_add(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, E_YPHYS_BODY_TYPE type, f32 x, f32 y, f32 z, YPHYS_BODY_HANDLE* out_body) {
    const YPHYS_BODY_DESC desc = {.type = type, .shape = shape, .position = {.x = x, .y = y, .z = z}, .friction = 0.5f};
    return yphysics_body_create(world, &desc, out_body);
}

// A floor whose top is at 0.
static b8 floor_add(YPHYSICS_WORLD world) {
    const YPHYS_SHAPE_DESC desc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 50.0f, .y = 1.0f, .z = 50.0f}};
    YPHYS_SHAPE_HANDLE shape;
    YPHYS_BODY_HANDLE body;
    return yphysics_shape_create(world, &desc, &shape) && box_add(world, shape, YPHYS_BODY_TYPE_STATIC, 0.0f, -1.0f, 0.0f, &body) &&
           yphysics_shape_destroy(world, shape);  // the body keeps it
}

static b8 cube_shape_add(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE* out_shape) {
    const YPHYS_SHAPE_DESC desc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}};
    return yphysics_shape_create(world, &desc, out_shape);
}

static u8 yphysics_should_let_a_box_fall_and_rest(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube;
    YPHYS_BODY_HANDLE box;
    expect_to_be_true(yphysics_is_available());
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(floor_add(world));
    expect_to_be_true(cube_shape_add(world, &cube));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 5.0f, 0.0f, &box));

    // Half a second of free fall: 5 - 9.81 / 2 * 0.5², a little more because of steps and damping.
    u64 allocations = 0;
    for (u32 i = 0; i < 30; ++i) {
        if (i == WARM_UP_STEPS) allocations = get_memory_alloc_count();
        expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, STEP, 1));
    }
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(world, box, &state));
    expect_to_be_true(yabs(state.position.y - 3.77f) < 0.1f);
    expect_to_be_true(yabs(state.linear_velocity.y + 4.9f) < 0.1f);
    expect_to_be_true(state.is_awake);

    for (u32 i = 0; i < 270; ++i) expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, STEP, 1));
    expect_should_be(allocations, get_memory_alloc_count());
    expect_to_be_true(yphysics_body_state_get(world, box, &state));
    expect_to_be_true(yabs(state.position.y - 0.5f) < 0.03f);
    expect_to_be_true(yabs(state.position.x) < 0.01f && yabs(state.position.z) < 0.01f);
    expect_to_be_false(state.is_awake);  // it went to sleep

    // Moving it wakes it up again.
    expect_to_be_true(yphysics_body_transform_set(world, box, (Vector3){.x = 1.0f, .y = 3.0f, .z = 0.0f}, (Quaternion){0}));
    expect_to_be_true(yphysics_body_state_get(world, box, &state));
    expect_to_be_true(state.is_awake);
    expect_float_to_be(3.0f, state.position.y);
    expect_float_to_be(1.0f, state.rotation.w);
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_reject_old_handles(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube, other_shape;
    YPHYS_BODY_HANDLE body, other_body;
    YPHYS_BODY_STATE state;
    expect_to_be_false(yphysics_world_is_valid((YPHYSICS_WORLD){0}));
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(cube_shape_add(world, &cube));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_false(yphysics_body_is_valid(world, (YPHYS_BODY_HANDLE){0}));
    expect_to_be_false(yphysics_body_is_valid(world, (YPHYS_BODY_HANDLE){1000000U, 1U}));

    // More often than Jolt's own IDs can tell apart (8 bits).
    const YPHYS_BODY_HANDLE first = body;
    for (u32 i = 0; i < 600; ++i) {
        expect_to_be_true(yphysics_body_destroy(world, body));
        expect_to_be_false(yphysics_body_destroy(world, body));
        expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &other_body));
        expect_to_be_false(yphysics_body_is_valid(world, body));
        expect_to_be_false(yphysics_body_is_valid(world, first));
        body = other_body;
    }
    expect_to_be_false(yphysics_body_state_get(world, first, &state));
    expect_to_be_true(yphysics_body_state_get(world, body, &state));

    expect_to_be_true(yphysics_shape_destroy(world, cube));
    expect_to_be_false(yphysics_shape_destroy(world, cube));
    expect_to_be_true(cube_shape_add(world, &other_shape));
    expect_should_be(cube.index, other_shape.index);
    expect_to_be_false(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &other_body));

    const YPHYSICS_WORLD old = world;
    yphysics_world_destroy(world);
    expect_to_be_false(yphysics_world_is_valid(old));
    expect_to_be_false(yphysics_body_is_valid(old, body));
    expect_should_be((u32)YPHYSICS_STEP_FAILED, yphysics_world_step(old, STEP, 1));
    yphysics_world_destroy(old);
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_should_be(old.index, world.index);
    expect_to_be_false(yphysics_world_is_valid(old));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_reject_wrong_input(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE shape;
    YPHYS_BODY_HANDLE body;
    const YPHYSICS_PLUGIN old_plugin = {.version = YPHYSICS_PLUGIN_VERSION + 1U, .name = "old"};
    expect_to_be_false(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.plugin = &old_plugin}, &world));
    expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.max_bodies = 2, .max_shapes = 1}, &world));
    expect_to_be_false(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX}, &shape));
    expect_to_be_false(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = -1.0f}, &shape));
    expect_to_be_true(cube_shape_add(world, &shape));
    YPHYS_SHAPE_HANDLE second;
    expect_to_be_false(cube_shape_add(world, &second));
    expect_should_be((u32)YPHYSICS_STEP_FAILED, yphysics_world_step(world, 0.0f, 1));

    // Full after two.
    expect_to_be_true(box_add(world, shape, YPHYS_BODY_TYPE_STATIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_false(yphysics_body_velocity_set(world, body, (Vector3){0}, (Vector3){0}));
    expect_to_be_true(box_add(world, shape, YPHYS_BODY_TYPE_STATIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_false(box_add(world, shape, YPHYS_BODY_TYPE_STATIC, 0.0f, 0.0f, 0.0f, &body));
    YPHYSICS_WORLD_STATS stats;
    expect_to_be_true(yphysics_world_stats(world, &stats));
    expect_should_be(2U, stats.body_count);
    expect_should_be(1U, stats.shape_count);
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_move_bodies_by_velocity_and_gravity(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE sphere;
    YPHYS_BODY_HANDLE kinematic, dynamic;
    YPHYS_BODY_STATE state;
    u64 user_data = 0;
    expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.has_gravity = true}, &world));  // of zero
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.5f}, &sphere));
    expect_to_be_true(box_add(world, sphere, YPHYS_BODY_TYPE_KINEMATIC, 0.0f, 0.0f, 0.0f, &kinematic));
    const YPHYS_BODY_DESC desc = {.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = sphere, .position = {.x = 10.0f}, .user_data = 0x123456789ABCULL};
    expect_to_be_true(yphysics_body_create(world, &desc, &dynamic));
    expect_to_be_true(yphysics_body_user_data_get(world, dynamic, &user_data));
    expect_should_be(0x123456789ABCULL, user_data);

    expect_to_be_true(yphysics_body_velocity_set(world, kinematic, (Vector3){.x = 2.0f}, (Vector3){0}));
    for (u32 i = 0; i < 60; ++i) yphysics_world_step(world, STEP, 1);
    expect_to_be_true(yphysics_body_state_get(world, kinematic, &state));
    expect_to_be_true(yabs(state.position.x - 2.0f) < 0.01f);
    expect_to_be_true(yphysics_body_state_get(world, dynamic, &state));
    expect_float_to_be(0.0f, state.position.y);

    expect_to_be_true(yphysics_body_transform_set(world, dynamic, (Vector3){.x = 10.0f}, (Quaternion){0}));  // awake again
    expect_to_be_true(yphysics_world_gravity_set(world, (Vector3){.y = 1.0f}));
    for (u32 i = 0; i < 60; ++i) yphysics_world_step(world, STEP, 1);
    expect_to_be_true(yphysics_body_state_get(world, dynamic, &state));
    expect_to_be_true(yabs(state.position.y - 0.5f) < 0.05f);
    yphysics_world_destroy(world);
    return true;
}

#define PILE_COUNT 512U

// Towers of boxes that fall onto the floor and each other. The bodies' states after `steps` steps.
static b8 pile_run(b8 single_threaded, u64 scratch_size, u32 steps, YPHYS_BODY_STATE* out_states, YPHYSICS_WORLD_STATS* out_stats) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube;
    static YPHYS_BODY_HANDLE bodies[PILE_COUNT];
    b8 ok = yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.single_threaded = single_threaded, .scratch_size = scratch_size}, &world);
    if (!ok) return false;
    ok = floor_add(world) && cube_shape_add(world, &cube);
    for (u32 i = 0; ok && i < PILE_COUNT; ++i) {
        const u32 layer = i / 64U;
        ok = box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, (f32)(i % 8U) * 1.1f + (f32)layer * 0.2f, 1.0f + (f32)layer * 1.2f, (f32)(i / 8U % 8U) * 1.1f, &bodies[i]);
    }
    u64 allocations = 0;
    for (u32 i = 0; ok && i < steps; ++i) {
        if (i == steps / 2U) allocations = get_memory_alloc_count();  // more boxes touch each other at first
        ok = yphysics_world_step(world, STEP, 1) == YPHYSICS_STEP_OK;
    }
    if (ok && !scratch_size && get_memory_alloc_count() != allocations) {
        PRINT_ERROR("Steps kept memory.");
        ok = false;
    }
    for (u32 i = 0; ok && i < PILE_COUNT; ++i) ok = yphysics_body_state_get(world, bodies[i], &out_states[i]);
    ok = ok && yphysics_world_stats(world, out_stats);
    yphysics_world_destroy(world);
    return ok;
}

static u8 yphysics_should_give_the_same_with_and_without_jobs(void) {
    static YPHYS_BODY_STATE alone[PILE_COUNT], with_jobs[PILE_COUNT], small_scratch[PILE_COUNT];
    YPHYSICS_WORLD_STATS stats, small_stats;
    memset(alone, 0, sizeof(alone));
    memset(with_jobs, 0, sizeof(with_jobs));
    memset(small_scratch, 0, sizeof(small_scratch));
    expect_to_be_true(pile_run(true, 0, 120, alone, &stats));
    expect_should_be(PILE_COUNT + 1U, stats.body_count);
    expect_should_be(0U, stats.scratch_overflow_count);
    expect_to_be_true(stats.scratch_peak > 0 && stats.scratch_peak < stats.scratch_size);
    for (u32 i = 0; i < PILE_COUNT; ++i) expect_to_be_true(alone[i].position.y > 0.4f);

    void* jobs = jobs_start();
    expect_to_be_true(jobs != 0);
    const b8 ok = pile_run(false, 0, 120, with_jobs, &stats) && pile_run(false, 4096, 120, small_scratch, &small_stats);
    jobs_stop(jobs);
    expect_to_be_true(ok);
    expect_should_be(0U, stats.scratch_overflow_count);
    expect_to_be_true(small_stats.scratch_overflow_count > 0);
    expect_to_be_true(memcmp(alone, with_jobs, sizeof(alone)) == 0);
    expect_to_be_true(memcmp(alone, small_scratch, sizeof(alone)) == 0);
    return true;
}

#define WORLD_COUNT 100U

typedef struct MANY_WORLDS {
    YPHYSICS_WORLD worlds[WORLD_COUNT];
    YPHYS_BODY_HANDLE bodies[WORLD_COUNT];
    b8 single_threaded;
    b8 created[WORLD_COUNT];
    u32 flags[WORLD_COUNT];
} MANY_WORLDS;

static void many_worlds_create(u32 start, u32 end, void* context, u32 worker_index) {
    (void)worker_index;
    MANY_WORLDS* many = context;
    for (u32 i = start; i < end; ++i) {
        const YPHYSICS_WORLD_CONFIG config = {
            .max_bodies = 16,
            .single_threaded = many->single_threaded,
            .has_gravity = true,
            .gravity = {.y = -(f32)(i + 20U) * 0.1f},
        };
        YPHYS_SHAPE_HANDLE cube;
        many->created[i] = yphysics_world_create(&config, &many->worlds[i]) && cube_shape_add(many->worlds[i], &cube) &&
                           box_add(many->worlds[i], cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &many->bodies[i]);
    }
}

static void many_worlds_step(u32 start, u32 end, void* context, u32 worker_index) {
    (void)worker_index;
    MANY_WORLDS* many = context;
    for (u32 i = start; i < end; ++i) {
        for (u32 step = 0; step < 60; ++step) many->flags[i] |= yphysics_world_step(many->worlds[i], STEP, 1);
    }
}

// Worlds are made and stepped within jobs, whose own jobs may need the same threads.
static b8 many_worlds_run(b8 single_threaded) {
    static MANY_WORLDS many;
    memset(&many, 0, sizeof(many));
    many.single_threaded = single_threaded;
    job_parallel_for(WORLD_COUNT, 1, many_worlds_create, &many, 0);
    job_parallel_for(WORLD_COUNT, 1, many_worlds_step, &many, 0);
    b8 ok = true;
    for (u32 i = 0; i < WORLD_COUNT; ++i) {
        YPHYS_BODY_STATE state;
        ok = ok && many.created[i] && many.flags[i] == YPHYSICS_STEP_OK && yphysics_body_state_get(many.worlds[i], many.bodies[i], &state);
        const f32 expected = -(f32)(i + 20U) * 0.05f;  // each its own gravity
        ok = ok && yabs(state.position.y - expected) < 0.01f + yabs(expected) * 0.06f;
        yphysics_world_destroy(many.worlds[i]);
    }
    return ok;
}

static u8 yphysics_should_run_many_worlds_at_once(void) {
    void* jobs = jobs_start();
    expect_to_be_true(jobs != 0);
    const b8 alone = many_worlds_run(true);
    const b8 with_jobs = many_worlds_run(false);
    jobs_stop(jobs);
    expect_to_be_true(alone);
    expect_to_be_true(with_jobs);
    return true;
}

static Vector3 vec(f32 x, f32 y, f32 z) {
    return (Vector3){.x = x, .y = y, .z = z};
}

static b8 is_near(f32 a, f32 b, f32 tolerance) {
    return yabs(a - b) <= tolerance;
}

static b8 steps_run(YPHYSICS_WORLD world, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        if (yphysics_world_step(world, STEP, 1) != YPHYSICS_STEP_OK) return false;
    }
    return true;
}

static f32 height_of(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) {
    YPHYS_BODY_STATE state = {.position = {.y = -1000.0f}};
    yphysics_body_state_get(world, body, &state);
    return state.position.y;
}

static Vector3 velocity_of(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) {
    YPHYS_BODY_STATE state = {0};
    yphysics_body_state_get(world, body, &state);
    return state.linear_velocity;
}

static const Vector3 cube_points[8] = {
    {.x = -0.5f, .y = -0.5f, .z = -0.5f}, {.x = 0.5f, .y = -0.5f, .z = -0.5f}, {.x = -0.5f, .y = 0.5f, .z = -0.5f}, {.x = 0.5f, .y = 0.5f, .z = -0.5f},
    {.x = -0.5f, .y = -0.5f, .z = 0.5f},  {.x = 0.5f, .y = -0.5f, .z = 0.5f},  {.x = -0.5f, .y = 0.5f, .z = 0.5f},  {.x = 0.5f, .y = 0.5f, .z = 0.5f},
};

// Two triangles at height 0 whose front is up.
static const Vector3 plane_points[4] = {{.x = -20.0f, .z = -20.0f}, {.x = -20.0f, .z = 20.0f}, {.x = 20.0f, .z = 20.0f}, {.x = 20.0f, .z = -20.0f}};
static const u32 plane_indices[6] = {0, 1, 2, 0, 2, 3};
static const YPHYS_SHAPE_DESC plane_desc = {.type = YPHYS_SHAPE_TYPE_MESH, .points = plane_points, .point_count = 4, .indices = plane_indices, .index_count = 6};

static u8 yphysics_should_let_all_shapes_rest_on_a_mesh(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE plane, shapes[6];
    YPHYS_BODY_HANDLE ground, bodies[6];
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(yphysics_shape_create(world, &plane_desc, &plane));
    expect_to_be_true(box_add(world, plane, YPHYS_BODY_TYPE_STATIC, 0.0f, 0.0f, 0.0f, &ground));

    const f32 pi = 3.14159265f;
    const struct {
        YPHYS_SHAPE_DESC desc;
        f32 rest_height;
        f32 volume;
    } cases[5] = {
        {{.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.25f, .z = 0.5f}}, 0.25f, 0.5f},
        {{.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.5f}, 0.5f, pi / 6.0f},
        {{.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 0.3f, .half_height = 0.5f}, 0.8f, pi * 0.09f + pi * 4.0f / 3.0f * 0.027f},
        {{.type = YPHYS_SHAPE_TYPE_CYLINDER, .radius = 0.5f, .half_height = 0.4f}, 0.4f, pi * 0.2f},
        {{.type = YPHYS_SHAPE_TYPE_HULL, .points = cube_points, .point_count = 8}, 0.5f, 1.0f},
    };
    for (u32 i = 0; i < 5; ++i) {
        expect_to_be_true(yphysics_shape_create(world, &cases[i].desc, &shapes[i]));
        expect_to_be_true(box_add(world, shapes[i], YPHYS_BODY_TYPE_DYNAMIC, (f32)i * 3.0f - 7.0f, cases[i].rest_height + 0.2f, 0.0f, &bodies[i]));
        // An impulse tells the mass: that of water.
        expect_to_be_true(yphysics_body_impulse_add(world, bodies[i], vec(0.0f, -1000.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
        expect_to_be_true(is_near(velocity_of(world, bodies[i]).y * cases[i].volume, -1.0f, 0.02f));
        expect_to_be_true(yphysics_body_velocity_set(world, bodies[i], vec(0.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
    }

    // A dumbbell: two boxes side by side, whose shapes may go after.
    const YPHYS_SHAPE_CHILD children[2] = {{.shape = shapes[4], .position = {.x = -1.0f}}, {.shape = shapes[0], .position = {.x = 1.0f, .y = -0.25f}}};
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 2}, &shapes[5]));
    expect_to_be_true(box_add(world, shapes[5], YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.7f, 5.0f, &bodies[5]));
    for (u32 i = 0; i < 6; ++i) expect_to_be_true(yphysics_shape_destroy(world, shapes[i]));

    expect_to_be_true(steps_run(world, 60));
    for (u32 i = 0; i < 5; ++i) expect_to_be_true(is_near(height_of(world, bodies[i]), cases[i].rest_height, 0.03f));
    expect_to_be_true(is_near(height_of(world, bodies[5]), 0.5f, 0.03f));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_reject_wrong_shapes(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE shape, mesh;
    YPHYS_BODY_HANDLE body;
    YPHYS_HIT hit;
    expect_to_be_true(yphysics_world_create(0, &world));
    const Vector3 flat[4] = {{.x = 0.0f}, {.x = 0.0f}, {.x = 0.0f}, {.x = 0.0f}};
    const Vector3 not_numbers[4] = {{.x = 0.0f}, {.x = 1.0f}, {.y = 0.0f / (f32)(world.index * 0U)}, {.z = 1.0f}};
    const u32 too_high[3] = {0, 1, 4};
    const YPHYS_SHAPE_CHILD no_child[1] = {{.shape = {.index = 3, .generation = 1}}};
    const YPHYS_SHAPE_DESC wrong[] = {
        {.type = YPHYS_SHAPE_TYPE_CAPSULE, .half_height = 1.0f},
        {.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 1.0f, .half_height = -1.0f},
        {.type = YPHYS_SHAPE_TYPE_CYLINDER, .radius = 1.0f},
        {.type = YPHYS_SHAPE_TYPE_HULL},
        {.type = YPHYS_SHAPE_TYPE_HULL, .points = cube_points, .point_count = 3},
        {.type = YPHYS_SHAPE_TYPE_HULL, .points = flat, .point_count = 4},
        {.type = YPHYS_SHAPE_TYPE_HULL, .points = not_numbers, .point_count = 4},
        {.type = YPHYS_SHAPE_TYPE_MESH, .points = plane_points, .point_count = 4},
        {.type = YPHYS_SHAPE_TYPE_MESH, .points = plane_points, .point_count = 4, .indices = plane_indices, .index_count = 5},
        {.type = YPHYS_SHAPE_TYPE_MESH, .points = plane_points, .point_count = 4, .indices = too_high, .index_count = 3},
        {.type = YPHYS_SHAPE_TYPE_MESH, .points = flat, .point_count = 4, .indices = plane_indices, .index_count = 6},
        {.type = YPHYS_SHAPE_TYPE_COMPOUND},
        {.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = no_child, .child_count = 1},
        {.type = (E_YPHYS_SHAPE_TYPE)7},
    };
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        expect_to_be_false(yphysics_shape_create(world, &wrong[i], &shape));
        expect_should_be(0U, shape.generation);
    }
    // A capsule without a middle is a sphere.
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 1.0f}, &shape));

    // Meshes don't fall and aren't moved through the world, also as a part of something. Kinematic ones are fine.
    expect_to_be_true(yphysics_shape_create(world, &plane_desc, &mesh));
    const YPHYS_SHAPE_CHILD children[2] = {{.shape = shape}, {.shape = mesh}};
    YPHYS_SHAPE_HANDLE compound;
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 2}, &compound));
    expect_to_be_false(box_add(world, mesh, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_false(box_add(world, compound, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_true(box_add(world, mesh, YPHYS_BODY_TYPE_KINEMATIC, 0.0f, 0.0f, 0.0f, &body));
    expect_should_be(0U, yphysics_overlap(world, mesh, vec(0.0f, 0.0f, 0.0f), (Quaternion){0}, 0, &hit, 1));
    expect_should_be(0U, yphysics_shape_cast(world, compound, vec(0.0f, 5.0f, 0.0f), (Quaternion){0}, vec(0.0f, -1.0f, 0.0f), 10.0f, 0, &hit, 1));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_bounce_slide_and_slow_down(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE sphere, cube;
    YPHYS_BODY_HANDLE bouncy, dull, icy, rough, light, heavy, floating, rising, damped;
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(floor_add(world));
    expect_to_be_true(cube_shape_add(world, &cube));
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.5f}, &sphere));
    YPHYS_BODY_DESC desc = {.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = sphere, .position = vec(0.0f, 3.0f, 0.0f), .restitution = 0.9f};
    expect_to_be_true(yphysics_body_create(world, &desc, &bouncy));
    desc.position.x = 3.0f;
    desc.restitution = 0.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &dull));

    desc = (YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = vec(0.0f, 0.5f, 5.0f), .linear_velocity = {.x = 3.0f}};
    expect_to_be_true(yphysics_body_create(world, &desc, &icy));
    desc.position.z = 8.0f;
    desc.friction = 1.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &rough));

    desc = (YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = vec(0.0f, 20.0f, 0.0f), .mass = 2.0f, .has_gravity_factor = true};
    expect_to_be_true(yphysics_body_create(world, &desc, &light));
    desc.position.x = 5.0f;
    desc.mass = 8.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &heavy));
    desc.position.x = 10.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &floating));
    desc.position.x = 15.0f;
    desc.gravity_factor = -1.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &rising));
    desc.position.x = 20.0f;
    desc.gravity_factor = 0.0f;
    desc.linear_velocity = vec(0.0f, 0.0f, 10.0f);
    desc.linear_damping = 1.0f;
    expect_to_be_true(yphysics_body_create(world, &desc, &damped));

    // 2.5 m down take 0.71 s, so at 1.2 s one is on its way up or near the top.
    f32 highest = 0.0f, highest_dull = 0.0f;
    for (u32 i = 0; i < 90; ++i) {
        // 4 N on 2 and 8 kg.
        expect_to_be_true(yphysics_body_force_add(world, light, vec(4.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
        expect_to_be_true(yphysics_body_force_add(world, heavy, vec(4.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
        expect_to_be_true(steps_run(world, 1));
        if (i > 50) {
            highest = YMAX(highest, height_of(world, bouncy));
            highest_dull = YMAX(highest_dull, height_of(world, dull));
        }
        if (i == 59) {
            expect_to_be_true(is_near(velocity_of(world, light).x, 2.0f, 0.02f));
            expect_to_be_true(is_near(velocity_of(world, heavy).x, 0.5f, 0.01f));
            expect_to_be_true(is_near(height_of(world, floating), 20.0f, 0.001f));
            expect_to_be_true(is_near(height_of(world, rising), 24.9f, 0.15f));
            expect_to_be_true(is_near(velocity_of(world, damped).z, 3.68f, 0.1f));  // 10 / e
        }
    }
    expect_to_be_true(highest > 2.2f && highest < 2.9f);
    expect_to_be_true(highest_dull < 0.6f);
    expect_to_be_true(is_near(velocity_of(world, icy).x, 3.0f, 0.05f));
    expect_to_be_true(is_near(velocity_of(world, rough).x, 0.0f, 0.05f));

    // At its edge, an impulse also turns it.
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_impulse_add_at(world, floating, vec(0.0f, 0.0f, 8.0f), vec(10.5f, 20.0f, 0.0f)));
    expect_to_be_true(yphysics_body_state_get(world, floating, &state));
    expect_to_be_true(is_near(state.linear_velocity.z, 1.0f, 0.001f));
    expect_to_be_true(state.angular_velocity.y < -1.0f);
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_stop_bullets_and_sleep(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE wall, bullet, cube;
    YPHYS_BODY_HANDLE body, fast, continuous, sleeper, restless;
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.02f, .y = 5.0f, .z = 5.0f}}, &wall));
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.05f}, &bullet));
    expect_to_be_true(box_add(world, wall, YPHYS_BODY_TYPE_STATIC, 5.0f, 100.0f, 0.0f, &body));
    YPHYS_BODY_DESC desc = {.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = bullet, .position = vec(0.0f, 100.0f, -1.0f), .linear_velocity = {.x = 200.0f}};
    expect_to_be_true(yphysics_body_create(world, &desc, &fast));
    desc.position.z = 1.0f;
    desc.is_continuous = true;
    expect_to_be_true(yphysics_body_create(world, &desc, &continuous));
    expect_to_be_true(steps_run(world, 10));
    expect_to_be_true(yphysics_body_state_get(world, fast, &state));
    expect_to_be_true(state.position.x > 20.0f);
    expect_to_be_true(yphysics_body_state_get(world, continuous, &state));
    expect_to_be_true(state.position.x < 5.0f);

    expect_to_be_true(floor_add(world));
    expect_to_be_true(cube_shape_add(world, &cube));
    desc = (YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = vec(-10.0f, 0.5f, 0.0f), .friction = 0.5f, .never_sleeps = true};
    expect_to_be_true(yphysics_body_create(world, &desc, &restless));
    // Asleep in the air until something wakes it up.
    desc.position = vec(-15.0f, 3.0f, 0.0f);
    desc.never_sleeps = false;
    desc.starts_asleep = true;
    expect_to_be_true(yphysics_body_create(world, &desc, &sleeper));
    expect_to_be_true(steps_run(world, 120));
    expect_to_be_true(yphysics_body_state_get(world, restless, &state));
    expect_to_be_true(state.is_awake);
    expect_to_be_true(yphysics_body_state_get(world, sleeper, &state));
    expect_to_be_false(state.is_awake);
    expect_float_to_be(3.0f, state.position.y);
    expect_to_be_true(yphysics_body_awake_set(world, sleeper, true));
    expect_to_be_true(steps_run(world, 60));
    expect_to_be_true(is_near(height_of(world, sleeper), 0.5f, 0.05f));
    expect_to_be_true(yphysics_body_awake_set(world, sleeper, false));
    expect_to_be_true(yphysics_body_state_get(world, sleeper, &state));
    expect_to_be_false(state.is_awake);
    expect_to_be_false(yphysics_body_awake_set(world, body, true));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_move_what_stands_on_kinematic_bodies(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE plate, cube;
    YPHYS_BODY_HANDLE platform, box;
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(cube_shape_add(world, &cube));
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 2.0f, .y = 0.5f, .z = 2.0f}}, &plate));
    expect_to_be_true(box_add(world, plate, YPHYS_BODY_TYPE_KINEMATIC, 0.0f, -0.5f, 0.0f, &platform));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.5f, 0.0f, &box));
    for (u32 i = 1; i <= 120; ++i) {
        expect_to_be_true(yphysics_body_move_to(world, platform, vec((f32)i * 0.02f, -0.5f + (f32)i * 0.01f, 0.0f), (Quaternion){0}, STEP));
        expect_to_be_true(steps_run(world, 1));
    }
    expect_to_be_true(yphysics_body_state_get(world, platform, &state));
    expect_to_be_true(is_near(state.position.x, 2.4f, 0.001f) && is_near(state.position.y, 0.7f, 0.001f));
    expect_to_be_true(yphysics_body_state_get(world, box, &state));
    expect_to_be_true(is_near(state.position.x, 2.4f, 0.15f) && is_near(state.position.y, 1.7f, 0.05f));

    // Each function is for its own type of body.
    expect_to_be_false(yphysics_body_move_to(world, box, vec(0.0f, 0.0f, 0.0f), (Quaternion){0}, STEP));
    expect_to_be_false(yphysics_body_move_to(world, platform, vec(0.0f, 0.0f, 0.0f), (Quaternion){0}, 0.0f));
    expect_to_be_false(yphysics_body_force_add(world, platform, vec(1.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
    expect_to_be_false(yphysics_body_impulse_add(world, platform, vec(1.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
    expect_to_be_false(yphysics_body_impulse_add_at(world, platform, vec(1.0f, 0.0f, 0.0f), vec(0.0f, 0.0f, 0.0f)));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_collide_by_layers(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube, slab;
    YPHYS_BODY_HANDLE ground, falls, stays, one_sided, normal;
    expect_to_be_true(yphysics_world_create(0, &world));
    expect_to_be_true(cube_shape_add(world, &cube));
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 50.0f, .y = 1.0f, .z = 50.0f}}, &slab));
    const u32 top = 1U << 31;  // the highest layer works like the others
    YPHYS_BODY_DESC desc = {.type = YPHYS_BODY_TYPE_STATIC, .shape = slab, .position = vec(0.0f, -1.0f, 0.0f), .has_layers = true, .layer = top, .mask = top | 1U};
    expect_to_be_true(yphysics_body_create(world, &desc, &ground));
    desc = (YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = vec(0.0f, 0.5f, 0.0f), .has_layers = true, .layer = 1U, .mask = 1U};
    expect_to_be_true(yphysics_body_create(world, &desc, &falls));  // it doesn't want the ground
    desc.position.x = 5.0f;
    desc.mask = top;
    expect_to_be_true(yphysics_body_create(world, &desc, &stays));
    desc.position.x = 10.0f;
    desc.layer = 2U;
    expect_to_be_true(yphysics_body_create(world, &desc, &one_sided));  // the ground doesn't want it
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 15.0f, 0.5f, 0.0f, &normal));
    expect_to_be_true(steps_run(world, 120));
    expect_to_be_true(height_of(world, falls) < -5.0f);
    expect_to_be_true(height_of(world, one_sided) < -5.0f);
    expect_to_be_true(is_near(height_of(world, stays), 0.5f, 0.03f));
    expect_to_be_true(is_near(height_of(world, normal), 0.5f, 0.03f));

    // The ground changes under two that sleep.
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(world, stays, &state));
    expect_to_be_false(state.is_awake);
    expect_to_be_true(yphysics_body_layers_set(world, ground, 4U, ~0U));
    expect_to_be_true(steps_run(world, 60));
    expect_to_be_true(height_of(world, stays) < -1.0f);
    expect_to_be_true(is_near(height_of(world, normal), 0.5f, 0.03f));
    expect_to_be_true(yphysics_body_layers_set(world, normal, 1U, 0U));  // with nothing at all
    expect_to_be_true(steps_run(world, 60));
    expect_to_be_true(height_of(world, normal) < -1.0f);
    expect_to_be_false(yphysics_body_layers_set(world, (YPHYS_BODY_HANDLE){0}, 1U, 1U));

    // Far more different masks over time than there is room for at once.
    for (u32 i = 0; i < 100000; ++i) expect_to_be_true(yphysics_body_layers_set(world, normal, 1U, i));
    yphysics_world_destroy(world);
    return true;
}

// Three boxes in a row along x at 5, 10 and 15, and a mesh whose front looks at the start, at 20.
static b8 row_create(YPHYSICS_WORLD* out_world, YPHYS_BODY_HANDLE* out_bodies) {
    static const Vector3 wall_points[4] = {{.x = 0.0f, .y = -5.0f, .z = -5.0f}, {.x = 0.0f, .y = -5.0f, .z = 5.0f}, {.x = 0.0f, .y = 5.0f, .z = 5.0f}, {.x = 0.0f, .y = 5.0f, .z = -5.0f}};
    YPHYS_SHAPE_HANDLE cube, wall;
    const YPHYS_SHAPE_DESC wall_desc = {.type = YPHYS_SHAPE_TYPE_MESH, .points = wall_points, .point_count = 4, .indices = plane_indices, .index_count = 6};
    if (!yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.has_gravity = true}, out_world)) return false;
    if (!cube_shape_add(*out_world, &cube) || !yphysics_shape_create(*out_world, &wall_desc, &wall)) return false;
    for (u32 i = 0; i < 4; ++i) {
        const YPHYS_BODY_DESC desc = {
            .type = i == 1 ? YPHYS_BODY_TYPE_DYNAMIC : YPHYS_BODY_TYPE_STATIC,
            .shape = i == 3 ? wall : cube,
            .position = vec(5.0f + (f32)i * 5.0f, 0.0f, 0.0f),
            .user_data = 100U + i,
            .has_layers = true,
            .layer = 1U << i,
            .mask = ~0U,
        };
        if (!yphysics_body_create(*out_world, &desc, &out_bodies[i])) return false;
    }
    return true;
}

static b8 body_is(YPHYS_BODY_HANDLE a, YPHYS_BODY_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}

static u64 allocations_ever(void) {
    MEMORY_HEAP_STATS stats;
    ymemory_heap_stats(&stats);
    return stats.total_allocations;
}

static u8 yphysics_should_find_bodies_with_rays(void) {
    YPHYSICS_WORLD world;
    YPHYS_BODY_HANDLE bodies[4];
    YPHYS_HIT hits[8];
    const Vector3 start = {0}, along = {.x = 3.0f};  // any length
    expect_to_be_true(row_create(&world, bodies));
    const u64 allocations = allocations_ever();
    expect_should_be(4U, yphysics_ray_cast(world, start, along, 100.0f, 0, hits, 8));
    for (u32 i = 0; i < 4; ++i) {
        const f32 expected = i == 3 ? 20.0f : 4.5f + (f32)i * 5.0f;
        expect_to_be_true(body_is(hits[i].body, bodies[i]));
        expect_should_be(100U + i, hits[i].user_data);
        expect_to_be_true(is_near(hits[i].distance, expected, 0.001f) && is_near(hits[i].position.x, expected, 0.001f));
        expect_to_be_true(is_near(hits[i].fraction, expected / 100.0f, 0.0001f));
        expect_to_be_true(is_near(hits[i].normal.x, -1.0f, 0.001f));
    }
    // Fewer than there are: the nearest.
    expect_should_be(1U, yphysics_ray_cast(world, start, along, 100.0f, 0, hits, 1));
    expect_to_be_true(body_is(hits[0].body, bodies[0]));
    expect_should_be(2U, yphysics_ray_cast(world, start, along, 100.0f, 0, hits, 2));
    expect_to_be_true(body_is(hits[1].body, bodies[1]));
    expect_should_be(1U, yphysics_ray_cast(world, start, along, 7.0f, 0, hits, 8));
    expect_should_be(0U, yphysics_ray_cast(world, start, vec(0.0f, 1.0f, 0.0f), 100.0f, 0, hits, 8));

    const YPHYS_QUERY_FILTER by_mask = {.has_mask = true, .mask = 4U | 8U};
    expect_should_be(2U, yphysics_ray_cast(world, start, along, 100.0f, &by_mask, hits, 8));
    expect_to_be_true(body_is(hits[0].body, bodies[2]));
    const YPHYS_QUERY_FILTER nothing = {.has_mask = true};
    expect_should_be(0U, yphysics_ray_cast(world, start, along, 100.0f, &nothing, hits, 8));
    const YPHYS_QUERY_FILTER moving = {.skip_static = true}, still = {.skip_moving = true};
    expect_should_be(1U, yphysics_ray_cast(world, start, along, 100.0f, &moving, hits, 8));
    expect_to_be_true(body_is(hits[0].body, bodies[1]));
    expect_should_be(3U, yphysics_ray_cast(world, start, along, 100.0f, &still, hits, 8));
    const YPHYS_QUERY_FILTER without = {.ignored = bodies, .ignored_count = 2};
    expect_should_be(1U, yphysics_ray_cast(world, start, along, 100.0f, &without, hits, 1));
    expect_to_be_true(body_is(hits[0].body, bodies[2]));

    // From behind, the mesh is only there if asked for. From inside of a box, it is hit at once.
    const YPHYS_QUERY_FILTER mesh_only = {.has_mask = true, .mask = 8U}, mesh_back = {.has_mask = true, .mask = 8U, .hits_back_faces = true};
    expect_should_be(0U, yphysics_ray_cast(world, vec(25.0f, 0.1f, 0.0f), vec(-1.0f, 0.0f, 0.0f), 100.0f, &mesh_only, hits, 8));
    expect_should_be(1U, yphysics_ray_cast(world, vec(25.0f, 0.1f, 0.0f), vec(-1.0f, 0.0f, 0.0f), 100.0f, &mesh_back, hits, 8));
    expect_to_be_true(is_near(hits[0].distance, 5.0f, 0.001f) && is_near(hits[0].normal.x, 1.0f, 0.001f));
    expect_should_be(1U, yphysics_ray_cast(world, vec(5.0f, 0.0f, 0.0f), along, 1.0f, 0, hits, 8));
    expect_float_to_be(0.0f, hits[0].distance);
    expect_to_be_true(is_near(hits[0].normal.x, -1.0f, 0.001f));

    const f32 not_a_number = 0.0f / (f32)(world.index * 0U);
    expect_should_be(0U, yphysics_ray_cast(world, start, vec(0.0f, 0.0f, 0.0f), 100.0f, 0, hits, 8));
    expect_should_be(0U, yphysics_ray_cast(world, start, vec(not_a_number, 0.0f, 0.0f), 100.0f, 0, hits, 8));
    expect_should_be(0U, yphysics_ray_cast(world, start, along, 0.0f, 0, hits, 8));
    expect_should_be(0U, yphysics_ray_cast(world, start, along, not_a_number, 0, hits, 8));
    expect_should_be(0U, yphysics_ray_cast(world, start, along, 100.0f, 0, hits, 0));
    expect_should_be(0U, yphysics_ray_cast((YPHYSICS_WORLD){0}, start, along, 100.0f, 0, hits, 8));
    expect_should_be(allocations, allocations_ever());
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_find_bodies_with_shapes(void) {
    YPHYSICS_WORLD world;
    YPHYS_BODY_HANDLE bodies[4], group;
    YPHYS_SHAPE_HANDLE probes[4], compound;
    YPHYS_HIT hits[8];
    expect_to_be_true(row_create(&world, bodies));
    // All half a meter wide in each direction along x.
    const YPHYS_SHAPE_DESC descs[4] = {
        {.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.5f},
        {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}},
        {.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 0.5f, .half_height = 0.5f},
        {.type = YPHYS_SHAPE_TYPE_HULL, .points = cube_points, .point_count = 8},
    };
    for (u32 i = 0; i < 4; ++i) expect_to_be_true(yphysics_shape_create(world, &descs[i], &probes[i]));
    const YPHYS_SHAPE_CHILD children[3] = {{.shape = probes[0]}, {.shape = probes[0], .position = {.z = 3.0f}}, {.shape = probes[1], .position = {.z = 6.0f}}};
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 3}, &compound));
    expect_to_be_true(box_add(world, compound, YPHYS_BODY_TYPE_STATIC, 0.0f, 50.0f, 0.0f, &group));

    const u64 allocations = allocations_ever();
    const Vector3 along = {.x = 1.0f};
    for (u32 i = 0; i < 4; ++i) {
        expect_should_be(4U, yphysics_shape_cast(world, probes[i], vec(0.0f, 0.1f, 0.0f), (Quaternion){0}, along, 50.0f, 0, hits, 8));
        for (u32 k = 0; k < 4; ++k) {
            expect_to_be_true(body_is(hits[k].body, bodies[k]));
            expect_to_be_true(is_near(hits[k].distance, k == 3 ? 19.5f : 4.0f + (f32)k * 5.0f, 0.01f));
            expect_to_be_true(is_near(hits[k].normal.x, -1.0f, 0.01f));
            expect_float_to_be(0.0f, hits[k].penetration);
        }
        expect_should_be(1U, yphysics_shape_cast(world, probes[i], vec(0.0f, 0.0f, 0.0f), (Quaternion){0}, along, 50.0f, 0, hits, 1));
        expect_to_be_true(body_is(hits[0].body, bodies[0]));
        // A ray would miss here.
        expect_should_be(3U, yphysics_shape_cast(world, probes[i], vec(0.0f, 0.0f, 0.9f), (Quaternion){0}, along, 17.0f, 0, hits, 8));

        expect_should_be(1U, yphysics_overlap(world, probes[i], vec(5.9f, 0.0f, 0.0f), (Quaternion){0}, 0, hits, 8));
        expect_to_be_true(body_is(hits[0].body, bodies[0]));
        expect_to_be_true(is_near(hits[0].penetration, 0.1f, 0.01f) && is_near(hits[0].normal.x, 1.0f, 0.01f));
        expect_should_be(0U, yphysics_overlap(world, probes[i], vec(6.1f, 0.0f, 0.0f), (Quaternion){0}, 0, hits, 8));
    }
    // Starting inside: found also on the way out, with how deep.
    expect_should_be(1U, yphysics_shape_cast(world, probes[1], vec(5.8f, 0.0f, 0.0f), (Quaternion){0}, along, 1.0f, 0, hits, 8));
    expect_float_to_be(0.0f, hits[0].distance);
    expect_to_be_true(is_near(hits[0].penetration, 0.2f, 0.01f));

    // The deepest first, also if only one fits. Turned, the box reaches farther.
    YPHYS_BODY_HANDLE near_one, deep_one;
    expect_to_be_true(box_add(world, probes[1], YPHYS_BODY_TYPE_STATIC, 0.9f, -50.0f, 0.0f, &near_one));
    expect_to_be_true(box_add(world, probes[1], YPHYS_BODY_TYPE_STATIC, -0.6f, -50.0f, 0.0f, &deep_one));
    expect_should_be(2U, yphysics_overlap(world, probes[1], vec(0.0f, -50.0f, 0.0f), (Quaternion){0}, 0, hits, 8));
    expect_to_be_true(body_is(hits[0].body, deep_one) && body_is(hits[1].body, near_one));
    expect_should_be(1U, yphysics_overlap(world, probes[1], vec(0.0f, -50.0f, 0.0f), (Quaternion){0}, 0, hits, 1));
    expect_to_be_true(body_is(hits[0].body, deep_one));
    const Quaternion eighth = {.y = 0.3826834f, .w = 0.9238795f};
    expect_should_be(1U, yphysics_overlap(world, probes[1], vec(2.05f, -50.0f, 0.0f), eighth, 0, hits, 8));
    expect_should_be(0U, yphysics_overlap(world, probes[1], vec(2.05f, -50.0f, 0.0f), (Quaternion){0}, 0, hits, 8));

    // One hit for a compound, and which part it was.
    expect_should_be(1U, yphysics_ray_cast(world, vec(0.0f, 50.0f, 10.0f), vec(0.0f, 0.0f, -1.0f), 20.0f, 0, hits, 8));
    expect_to_be_true(body_is(hits[0].body, group));
    expect_should_be(2U, hits[0].child);
    expect_should_be(1U, yphysics_shape_cast(world, probes[0], vec(0.0f, 55.0f, 3.0f), (Quaternion){0}, vec(0.0f, -1.0f, 0.0f), 20.0f, 0, hits, 8));
    expect_should_be(1U, hits[0].child);
    expect_should_be(1U, yphysics_overlap(world, compound, vec(0.0f, 50.0f, 6.2f), (Quaternion){0}, 0, hits, 8));
    expect_should_be(2U, hits[0].child);
    // Only the two bodies were added meanwhile, which take no blocks of their own.
    const u64 before = allocations_ever();
    expect_should_be(1U, yphysics_shape_cast(world, compound, vec(0.0f, 60.0f, 0.0f), (Quaternion){0}, vec(0.0f, -1.0f, 0.0f), 20.0f, 0, hits, 8));
    expect_should_be(before, allocations_ever());
    expect_to_be_true(before - allocations < 8);
    expect_should_be(0U, yphysics_overlap(world, (YPHYS_SHAPE_HANDLE){0}, vec(0.0f, 0.0f, 0.0f), (Quaternion){0}, 0, hits, 8));
    yphysics_world_destroy(world);
    return true;
}

typedef struct MANY_RAYS {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE sphere;
    _Atomic u32 wrong;
} MANY_RAYS;

#define GRID_SIZE 32U

static void many_rays_cast(u32 start, u32 end, void* context, u32 worker_index) {
    (void)worker_index;
    MANY_RAYS* many = context;
    for (u32 i = start; i < end; ++i) {
        const u32 body = i % (GRID_SIZE * GRID_SIZE);
        const Vector3 above = vec((f32)(body % GRID_SIZE) * 2.0f, 10.0f, (f32)(body / GRID_SIZE) * 2.0f);
        YPHYS_HIT ray, sweep;
        const b8 ok = yphysics_ray_cast(many->world, above, vec(0.0f, -1.0f, 0.0f), 20.0f, 0, &ray, 1) == 1 && ray.user_data == body &&
                      yphysics_shape_cast(many->world, many->sphere, above, (Quaternion){0}, vec(0.0f, -1.0f, 0.0f), 20.0f, 0, &sweep, 1) == 1 &&
                      sweep.user_data == body && is_near(sweep.distance, 9.25f, 0.01f);
        if (!ok) ++many->wrong;
    }
}

static u8 yphysics_should_answer_many_threads_at_once(void) {
    void* jobs = jobs_start();
    expect_to_be_true(jobs != 0);
    static MANY_RAYS many;
    memset(&many, 0, sizeof(many));
    YPHYS_SHAPE_HANDLE cube;
    b8 ok = yphysics_world_create(0, &many.world) && cube_shape_add(many.world, &cube) &&
            yphysics_shape_create(many.world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.25f}, &many.sphere);
    for (u32 i = 0; ok && i < GRID_SIZE * GRID_SIZE; ++i) {
        const YPHYS_BODY_DESC desc = {.shape = cube, .position = vec((f32)(i % GRID_SIZE) * 2.0f, 0.0f, (f32)(i / GRID_SIZE) * 2.0f), .user_data = i};
        YPHYS_BODY_HANDLE body;
        ok = yphysics_body_create(many.world, &desc, &body);
    }
    if (ok) job_parallel_for(GRID_SIZE * GRID_SIZE * 4U, 16, many_rays_cast, &many, 0);
    yphysics_world_destroy(many.world);
    jobs_stop(jobs);
    expect_to_be_true(ok);
    expect_should_be(0U, many.wrong);
    return true;
}

typedef struct LINES_SEEN {
    u32 count;
    u32 kinds[YPHYS_LINE_KIND_COUNT];
    Vector3 min, max;
} LINES_SEEN;

static void line_see(void* context, Vector3 from, Vector3 to, E_YPHYS_LINE_KIND kind) {
    LINES_SEEN* seen = context;
    const Vector3 ends[2] = {from, to};
    for (u32 i = 0; i < 2; ++i) {
        if (!seen->count && !i) seen->min = seen->max = from;
        seen->min = vec(YMIN(seen->min.x, ends[i].x), YMIN(seen->min.y, ends[i].y), YMIN(seen->min.z, ends[i].z));
        seen->max = vec(YMAX(seen->max.x, ends[i].x), YMAX(seen->max.y, ends[i].y), YMAX(seen->max.z, ends[i].z));
    }
    ++seen->count;
    ++seen->kinds[kind];
}

static u8 yphysics_should_show_shapes_as_lines(void) {
    YPHYSICS_WORLD world;
    expect_to_be_true(yphysics_world_create(0, &world));
    YPHYS_SHAPE_HANDLE cube;
    expect_to_be_true(cube_shape_add(world, &cube));
    const YPHYS_SHAPE_CHILD children[2] = {{.shape = cube, .position = {.x = -1.0f}}, {.shape = cube, .position = {.x = 1.0f}}};
    const struct {
        YPHYS_SHAPE_DESC desc;
        u32 count;
        Vector3 half;
    } cases[] = {
        {{.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 1.0f, .y = 2.0f, .z = 3.0f}}, 12, {.x = 1.0f, .y = 2.0f, .z = 3.0f}},
        {{.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 2.0f}, 72, {.x = 2.0f, .y = 2.0f, .z = 2.0f}},
        {{.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 1.0f, .half_height = 2.0f}, 100, {.x = 1.0f, .y = 3.0f, .z = 1.0f}},
        {{.type = YPHYS_SHAPE_TYPE_CYLINDER, .radius = 1.0f, .half_height = 2.0f}, 52, {.x = 1.0f, .y = 2.0f, .z = 1.0f}},
        {{.type = YPHYS_SHAPE_TYPE_HULL, .points = cube_points, .point_count = 8}, 12, {.x = 0.5f, .y = 0.5f, .z = 0.5f}},
        {plane_desc, 6, {.x = 20.0f, .y = 0.0f, .z = 20.0f}},
        {{.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 2}, 24, {.x = 1.5f, .y = 0.5f, .z = 0.5f}},
    };
    for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        YPHYS_SHAPE_HANDLE shape;
        YPHYS_BODY_HANDLE body;
        LINES_SEEN seen = {0};
        expect_to_be_true(yphysics_shape_create(world, &cases[i].desc, &shape));
        expect_to_be_true(box_add(world, shape, YPHYS_BODY_TYPE_STATIC, 100.0f, 10.0f, 0.0f, &body));
        yphysics_world_lines_get(world, 0, line_see, &seen);
        expect_should_be(cases[i].count, seen.count);
        expect_should_be(cases[i].count, seen.kinds[YPHYS_LINE_KIND_STATIC]);
        const Vector3 half = cases[i].half;
        expect_to_be_true(is_near(seen.min.x, 100.0f - half.x, 0.01f) && is_near(seen.min.y, 10.0f - half.y, 0.01f) && is_near(seen.min.z, -half.z, 0.01f));
        expect_to_be_true(is_near(seen.max.x, 100.0f + half.x, 0.01f) && is_near(seen.max.y, 10.0f + half.y, 0.01f) && is_near(seen.max.z, half.z, 0.01f));
        // The same without a body.
        LINES_SEEN alone = {0};
        yphysics_shape_lines_get(world, shape, vec(100.0f, 10.0f, 0.0f), (Quaternion){0}, 0, line_see, &alone);
        expect_should_be(seen.count, alone.count);
        expect_to_be_true(memcmp(&seen.min, &alone.min, sizeof(seen.min)) == 0 && memcmp(&seen.max, &alone.max, sizeof(seen.max)) == 0);
        // Not near the box that was asked for.
        seen = (LINES_SEEN){0};
        yphysics_world_lines_get(world, &(Extents3D){.min = vec(-5.0f, -5.0f, -5.0f), .max = vec(5.0f, 5.0f, 5.0f)}, line_see, &seen);
        expect_should_be(0U, seen.count);
        expect_to_be_true(yphysics_body_destroy(world, body));
    }

    YPHYS_BODY_HANDLE body;
    LINES_SEEN seen = {0};
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_KINEMATIC, 0.0f, 0.0f, 0.0f, &body));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 5.0f, 0.0f, 0.0f, &body));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 10.0f, 0.0f, 0.0f, &body));
    expect_to_be_true(yphysics_body_awake_set(world, body, false));
    yphysics_world_lines_get(world, 0, line_see, &seen);
    expect_should_be(12U, seen.kinds[YPHYS_LINE_KIND_KINEMATIC]);
    expect_should_be(12U, seen.kinds[YPHYS_LINE_KIND_AWAKE]);
    expect_should_be(12U, seen.kinds[YPHYS_LINE_KIND_ASLEEP]);
    yphysics_world_destroy(world);
    return true;
}

static b8 steps_make(YPHYSICS_WORLD world, u32 count) {
    for (u32 i = 0; i < count; ++i) if (yphysics_world_step(world, STEP, 1) != YPHYSICS_STEP_OK) return false;
    return true;
}

static f32 height_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) {
    YPHYS_BODY_STATE state = {0};
    yphysics_body_state_get(world, body, &state);
    return state.position.y;
}

static u8 yphysics_should_change_living_bodies(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube;
    YPHYS_BODY_HANDLE box, wall;
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_world_create(0, &world) && floor_add(world) && cube_shape_add(world, &cube));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.5f, 0.0f, &box));
    expect_to_be_true(box_add(world, cube, YPHYS_BODY_TYPE_STATIC, 20.0f, 0.5f, 0.0f, &wall));

    // Asleep, and then without gravity: it wakes up, and a push up isn't taken back.
    expect_to_be_true(steps_make(world, 120));
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && !state.is_awake);
    expect_to_be_true(yphysics_body_gravity_factor_set(world, box, -1.0f));
    expect_to_be_true(steps_make(world, 60));
    expect_to_be_true(height_get(world, box) > 4.0f);
    expect_to_be_true(yphysics_body_gravity_factor_set(world, box, 0.0f));

    // The same impulse for half the mass is twice the speed.
    for (u32 i = 1; i <= 2; ++i) {
        expect_to_be_true(yphysics_body_mass_set(world, box, 10.0f / (f32)i));
        expect_to_be_true(yphysics_body_velocity_set(world, box, (Vector3){0}, (Vector3){0}));
        expect_to_be_true(yphysics_body_impulse_add(world, box, vec(0.0f, 10.0f, 0.0f), (Vector3){0}));
        expect_to_be_true(yphysics_body_state_get(world, box, &state) && is_near(state.linear_velocity.y, (f32)i, 0.001f));
    }
    // Without damping, it keeps its speed. With a lot, not.
    expect_to_be_true(yphysics_body_damping_set(world, box, 0.0f, 0.0f) && steps_make(world, 30));
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && is_near(state.linear_velocity.y, 2.0f, 0.001f));
    expect_to_be_true(yphysics_body_damping_set(world, box, 5.0f, 0.0f) && steps_make(world, 60));
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && state.linear_velocity.y < 0.1f);

    // It doesn't sleep while it may not.
    expect_to_be_true(yphysics_body_never_sleeps_set(world, box, true) && steps_make(world, 120));
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && state.is_awake);
    expect_to_be_true(yphysics_body_never_sleeps_set(world, box, false) && steps_make(world, 240));
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && !state.is_awake);

    // Ice, and then rubber.
    expect_to_be_true(yphysics_body_damping_set(world, box, 0.0f, 0.0f) && yphysics_body_gravity_factor_set(world, box, 1.0f));
    f32 ways[2];
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(yphysics_body_material_set(world, box, i ? 1.0f : 0.0f, 0.0f));
        expect_to_be_true(yphysics_body_transform_set(world, box, vec(0.0f, 0.5f, 0.0f), (Quaternion){0}));
        expect_to_be_true(yphysics_body_velocity_set(world, box, vec(0.0f, 0.0f, 3.0f), (Vector3){0}) && steps_make(world, 60));
        expect_to_be_true(yphysics_body_state_get(world, box, &state));
        ways[i] = state.position.z;
    }
    expect_to_be_true(ways[0] > 2.8f && ways[1] < 1.5f);

    // A bullet passes a thin wall, until it is continuous.
    YPHYS_SHAPE_HANDLE small;
    YPHYS_BODY_HANDLE bullet;
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.05f}, &small));
    expect_to_be_true(box_add(world, small, YPHYS_BODY_TYPE_DYNAMIC, 0.0f, 0.5f, 0.0f, &bullet));
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(yphysics_body_continuous_set(world, bullet, i == 1));
        expect_to_be_true(yphysics_body_transform_set(world, bullet, vec(17.0f, 0.5f, 0.0f), (Quaternion){0}));
        expect_to_be_true(yphysics_body_velocity_set(world, bullet, vec(300.0f, 0.0f, 0.0f), (Vector3){0}) && steps_make(world, 2));
        expect_to_be_true(yphysics_body_state_get(world, bullet, &state) && (state.position.x > 21.0f) == (i == 0));
    }

    // What can't be.
    const f32 bad = NAN;
    expect_to_be_false(yphysics_body_damping_set(world, wall, 0.1f, 0.1f) || yphysics_body_gravity_factor_set(world, wall, 1.0f) || yphysics_body_mass_set(world, wall, 1.0f));
    expect_to_be_false(yphysics_body_mass_set(world, box, bad) || yphysics_body_damping_set(world, box, bad, 0.0f) || yphysics_body_gravity_factor_set(world, box, bad) || yphysics_body_material_set(world, box, bad, 0.0f));
    expect_to_be_true(yphysics_body_material_set(world, wall, 0.2f, 0.2f) && yphysics_body_destroy(world, box));
    expect_to_be_false(yphysics_body_material_set(world, box, 0.2f, 0.2f) || yphysics_body_never_sleeps_set(world, box, true) || yphysics_body_reports_contacts_set(world, box, true) || yphysics_body_continuous_set(world, box, true));
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_should_tell_what_touches(void) {
    YPHYSICS_WORLD world;
    YPHYS_SHAPE_HANDLE cube;
    YPHYS_BODY_HANDLE box, sensor;
    const YPHYS_CONTACT* contacts = 0;
    expect_to_be_true(yphysics_world_create(0, &world) && floor_add(world) && cube_shape_add(world, &cube));
    YPHYS_BODY_DESC desc = {.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = vec(0.0f, 4.0f, 0.0f), .friction = 0.5f, .user_data = 7};
    expect_to_be_true(yphysics_body_create(world, &desc, &box));
    desc = (YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = cube, .position = vec(0.0f, 0.5f, 0.0f), .is_sensor = true, .user_data = 8};
    expect_to_be_true(yphysics_body_create(world, &desc, &sensor));

    // Nobody asked for the floor, and a sensor doesn't see what is static.
    expect_to_be_true(steps_make(world, 10));
    expect_should_be(0U, yphysics_contacts_get(world, &contacts));
    // The box falls into the sensor, which doesn't hold it, and sleeps there. It is still found.
    expect_to_be_true(steps_make(world, 290));
    expect_to_be_true(is_near(height_get(world, box), 0.5f, 0.03f));
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(world, box, &state) && !state.is_awake);
    expect_should_be(1U, yphysics_contacts_get(world, &contacts));
    expect_to_be_true(contacts[0].user_data_a + contacts[0].user_data_b == 15 && contacts[0].a.index < contacts[0].b.index);
    YPHYS_AWAKE_BODY awake[4];
    expect_should_be(0U, yphysics_awake_bodies_get(world, 0, awake, 4));

    // Rays pass sensors, unless they ask for them.
    YPHYS_HIT hit;
    expect_should_be(1U, yphysics_ray_cast(world, vec(0.0f, 5.0f, 0.0f), vec(0.0f, -1.0f, 0.0f), 10.0f, 0, &hit, 1));
    expect_should_be(7U, hit.user_data);
    expect_to_be_true(yphysics_body_transform_set(world, box, vec(5.0f, 3.0f, 0.0f), (Quaternion){0}));
    expect_to_be_true(yphysics_ray_cast(world, vec(0.0f, 5.0f, 0.0f), vec(0.0f, -1.0f, 0.0f), 10.0f, &(YPHYS_QUERY_FILTER){.hits_sensors = true}, &hit, 1) == 1 && hit.user_data == 8);

    // It left, and is awake. Then it tells about the floor.
    expect_to_be_true(yphysics_body_reports_contacts_set(world, box, true) && steps_make(world, 1));
    expect_should_be(0U, yphysics_contacts_get(world, &contacts));
    expect_should_be(1U, yphysics_awake_bodies_get(world, 0, awake, 4));
    expect_to_be_true(awake[0].user_data == 7 && awake[0].body.index == box.index && is_near(awake[0].state.position.x, 5.0f, 0.001f));
    expect_should_be(0U, yphysics_awake_bodies_get(world, 1, awake, 4));
    expect_to_be_true(steps_make(world, 60));
    expect_should_be(1U, yphysics_contacts_get(world, &contacts));
    // From a to b, and the floor was made first.
    expect_to_be_true(is_near(contacts[0].normal.y, 1.0f, 0.01f) && is_near(contacts[0].position.y, 0.0f, 0.03f) && contacts[0].user_data_b == 7);
    yphysics_world_destroy(world);
    return true;
}

void yphysics_register_tests(void) {
    plugin_builtin_register("physics_jolt", physics_jolt_create);
    test_manager_register_test(yphysics_should_let_a_box_fall_and_rest, "Physics: a box falls, rests and sleeps, and steps keep no memory");
    test_manager_register_test(yphysics_should_reject_old_handles, "Physics: handles of what is gone stay invalid");
    test_manager_register_test(yphysics_should_reject_wrong_input, "Physics: wrong input and full worlds are refused");
    test_manager_register_test(yphysics_should_move_bodies_by_velocity_and_gravity, "Physics: velocity, gravity and user data");
    test_manager_register_test(yphysics_should_give_the_same_with_and_without_jobs, "Physics: 512 boxes end up the same with and without jobs");
    test_manager_register_test(yphysics_should_run_many_worlds_at_once, "Physics: 100 independent worlds at once");
    test_manager_register_test(yphysics_should_let_all_shapes_rest_on_a_mesh, "Physics: all shapes have the right mass and rest on a mesh");
    test_manager_register_test(yphysics_should_reject_wrong_shapes, "Physics: wrong shapes are refused");
    test_manager_register_test(yphysics_should_bounce_slide_and_slow_down, "Physics: restitution, friction, mass, forces, gravity factor and damping");
    test_manager_register_test(yphysics_should_stop_bullets_and_sleep, "Physics: continuous bodies don't pass thin walls, and sleeping can be controlled");
    test_manager_register_test(yphysics_should_move_what_stands_on_kinematic_bodies, "Physics: moving platforms carry what stands on them");
    test_manager_register_test(yphysics_should_collide_by_layers, "Physics: 32 layers and masks");
    test_manager_register_test(yphysics_should_find_bodies_with_rays, "Physics: rays, their order and their filters, without allocations");
    test_manager_register_test(yphysics_should_find_bodies_with_shapes, "Physics: sweeps and overlaps");
    test_manager_register_test(yphysics_should_answer_many_threads_at_once, "Physics: queries from many threads at once");
    test_manager_register_test(yphysics_should_change_living_bodies, "Physics: what a body is made of can change while it lives");
    test_manager_register_test(yphysics_should_tell_what_touches, "Physics: contacts, sensors and what is awake");
    test_manager_register_test(yphysics_should_show_shapes_as_lines, "Physics: all shapes as lines");
}

#endif
