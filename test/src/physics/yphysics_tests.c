#include "yphysics_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <physics/yphysics.h>
#include <systems/job_system.h>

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

void yphysics_register_tests(void) {
    plugin_builtin_register("physics_jolt", physics_jolt_create);
    test_manager_register_test(yphysics_should_let_a_box_fall_and_rest, "Physics: a box falls, rests and sleeps, and steps keep no memory");
    test_manager_register_test(yphysics_should_reject_old_handles, "Physics: handles of what is gone stay invalid");
    test_manager_register_test(yphysics_should_reject_wrong_input, "Physics: wrong input and full worlds are refused");
    test_manager_register_test(yphysics_should_move_bodies_by_velocity_and_gravity, "Physics: velocity, gravity and user data");
    test_manager_register_test(yphysics_should_give_the_same_with_and_without_jobs, "Physics: 512 boxes end up the same with and without jobs");
    test_manager_register_test(yphysics_should_run_many_worlds_at_once, "Physics: 100 independent worlds at once");
}

#endif
