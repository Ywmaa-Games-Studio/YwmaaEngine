#include "yphysics_snapshot_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <math/ymath.h>
#include <physics/yphysics.h>
#include <systems/job_system.h>

#include <stdint.h>
#include <string.h>

#ifdef YPHYSICS_NONE

static u8 yphysics_snapshot_none_backend(void) {
    YPHYSICS_WORLD world = {1U, 1U};
    u64 size = 99U;
    u64 hash = 99U;
    u8 buf[64] = {0};
    YPHYS_SNAPSHOT_RING ring = {0};
    const void* found_ptr = 0;
    u64 found_size = 99U;

    expect_to_be_false(yphysics_is_deterministic());
    expect_to_be_false(yphysics_world_snapshot_save(world, 0, 0, &size));
    expect_should_be(0U, size);
    expect_to_be_false(yphysics_world_snapshot_save(world, buf, sizeof(buf), &size));
    expect_to_be_false(yphysics_world_snapshot_restore(world, buf, sizeof(buf)));
    expect_to_be_false(yphysics_world_snapshot_hash(world, &hash));
    expect_should_be(0U, hash);
    expect_to_be_false(yphysics_snapshot_ring_create(4U, 64U, &ring));
    expect_to_be_false(yphysics_snapshot_ring_save(&ring, world, 0U, &size));
    expect_to_be_false(yphysics_snapshot_ring_find(&ring, 0U, &found_ptr, &found_size));
    expect_to_be_false(yphysics_snapshot_ring_restore(&ring, world, 0U));
    yphysics_snapshot_ring_destroy(&ring);
    return true;
}

void yphysics_snapshot_register_tests(void) {
    test_manager_register_test(yphysics_snapshot_none_backend, "Physics snapshot: no-op without backend");
}

#else

#include <physics_jolt_plugin_main.h>

#define SNAP_STEP (1.0f / 60.0f)

static b8 bits_eq_f32(f32 a, f32 b) {
    return memcmp(&a, &b, sizeof(f32)) == 0;
}

static b8 bits_eq_vec3(Vector3 a, Vector3 b) {
    return bits_eq_f32(a.x, b.x) && bits_eq_f32(a.y, b.y) && bits_eq_f32(a.z, b.z);
}

static b8 bits_eq_quat(Quaternion a, Quaternion b) {
    return bits_eq_f32(a.x, b.x) && bits_eq_f32(a.y, b.y) && bits_eq_f32(a.z, b.z) && bits_eq_f32(a.w, b.w);
}

static b8 bits_eq_body_state(const YPHYS_BODY_STATE* a, const YPHYS_BODY_STATE* b) {
    return bits_eq_vec3(a->position, b->position) &&
           bits_eq_quat(a->rotation, b->rotation) &&
           bits_eq_vec3(a->linear_velocity, b->linear_velocity) &&
           bits_eq_vec3(a->angular_velocity, b->angular_velocity) &&
           a->is_awake == b->is_awake;
}

static b8 bits_eq_contact(const YPHYS_CONTACT* a, const YPHYS_CONTACT* b) {
    return a->a.index == b->a.index && a->a.generation == b->a.generation &&
           a->b.index == b->b.index && a->b.generation == b->b.generation &&
           a->user_data_a == b->user_data_a && a->user_data_b == b->user_data_b &&
           bits_eq_vec3(a->position, b->position) &&
           bits_eq_vec3(a->normal, b->normal) &&
           bits_eq_f32(a->depth, b->depth);
}

static b8 bits_eq_char_state(const YPHYS_CHARACTER_STATE* a, const YPHYS_CHARACTER_STATE* b) {
    return bits_eq_vec3(a->position, b->position) &&
           bits_eq_vec3(a->velocity, b->velocity) &&
           bits_eq_vec3(a->carried_velocity, b->carried_velocity) &&
           bits_eq_f32(a->height, b->height) &&
           bits_eq_f32(a->turn, b->turn) &&
           a->is_floating == b->is_floating &&
           a->is_on_ground == b->is_on_ground &&
           a->is_sliding == b->is_sliding &&
           a->ground.index == b->ground.index &&
           a->ground.generation == b->ground.generation &&
           a->ground_user_data == b->ground_user_data &&
           bits_eq_vec3(a->ground_position, b->ground_position) &&
           bits_eq_vec3(a->ground_normal, b->ground_normal) &&
           bits_eq_vec3(a->ground_velocity, b->ground_velocity);
}

static void write_le_u32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
}

static void write_le_u64(u8* p, u64 v) {
    write_le_u32(p, (u32)(v & 0xFFFFFFFFULL));
    write_le_u32(p + 4, (u32)(v >> 32));
}

static u64 read_le_u64(const u8* p) {
    const u64 lo = (u64)p[0] | ((u64)p[1] << 8) | ((u64)p[2] << 16) | ((u64)p[3] << 24);
    const u64 hi = (u64)p[4] | ((u64)p[5] << 8) | ((u64)p[6] << 16) | ((u64)p[7] << 24);
    return lo | (hi << 32);
}

#ifndef YMEMORY_NO_THREADS
static void* snap_jobs_start(u8 workers) {
    JOB_SYSTEM_CONFIG config = {
        .max_job_thread_count = (u8)(workers + 1U),
        .frame_worker_count = workers,
        .io_worker_count = 1U,
    };
    u64 size = 0;
    if (!job_system_init(&size, 0, &config)) return 0;
    void* state = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    if (state && !job_system_init(&size, state, &config)) {
        yfree(state);
        return 0;
    }
    return state;
}

static void snap_jobs_stop(void* state) {
    if (!state) return;
    job_system_shutdown(state);
    yfree(state);
}
#endif

static b8 snap_floor_mesh_add(YPHYSICS_WORLD world) {
    const Vector3 verts[4] = {
        {.x = -40.0f, .y = 0.0f, .z = -40.0f},
        {.x = -40.0f, .y = 0.0f, .z = 40.0f},
        {.x = 40.0f, .y = 0.0f, .z = 40.0f},
        {.x = 40.0f, .y = 0.0f, .z = -40.0f},
    };
    const u32 indices[6] = {0, 1, 2, 0, 2, 3};
    const YPHYS_SHAPE_DESC sdesc = {
        .type = YPHYS_SHAPE_TYPE_MESH,
        .points = verts,
        .point_count = 4U,
        .indices = indices,
        .index_count = 6U,
    };
    YPHYS_SHAPE_HANDLE shape = {0};
    YPHYS_BODY_HANDLE body = {0};
    const b8 ok = yphysics_shape_create(world, &sdesc, &shape) &&
                  yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = shape, .friction = 0.6f, .user_data = 1U}, &body);
    yphysics_shape_destroy(world, shape);
    return ok;
}

static b8 snap_floor_box_add(YPHYSICS_WORLD world) {
    const YPHYS_SHAPE_DESC sdesc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 40.0f, .y = 1.0f, .z = 40.0f}};
    YPHYS_SHAPE_HANDLE shape = {0};
    YPHYS_BODY_HANDLE body = {0};
    const b8 ok = yphysics_shape_create(world, &sdesc, &shape) &&
                  yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = shape, .position = {.y = -1.0f}, .friction = 0.6f, .user_data = 1U}, &body);
    yphysics_shape_destroy(world, shape);
    return ok;
}

static u8 yphysics_snapshot_size_and_validation(void) {
    YPHYSICS_WORLD world = {0};
    expect_to_be_true(yphysics_is_deterministic());
    expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.single_threaded = true}, &world));
    expect_to_be_true(snap_floor_box_add(world));

    YPHYS_SHAPE_HANDLE cube = {0};
    YPHYS_BODY_HANDLE box = {0};
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}}, &cube));
    expect_to_be_true(yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = {.y = 3.0f}, .user_data = 10U}, &box));

    YPHYS_CHARACTER_HANDLE ch = {0};
    expect_to_be_true(yphysics_character_create(world, &(YPHYS_CHARACTER_DESC){
        .position = {.x = -3.0f, .y = 0.0f, .z = 0.0f},
        .height = 1.8f,
        .radius = 0.35f,
        .slope_limit = 0.78f,
        .step_height = 0.3f,
        .mass = 70.0f,
        .push_force = 200.0f,
        .is_solid = true,
        .user_data = 20U,
    }, &ch));

    for (u32 i = 0; i < 10U; ++i) {
        expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));
    }

    // Size query + undersized buffer + exact-sized buffer.
    u64 required = 0;
    expect_to_be_true(yphysics_world_snapshot_save(world, 0, 0, &required));
    expect_to_be_true(required > 56U);

    u8* snap = yallocate_aligned(required + 16U, 16, MEMORY_TAG_PHYSICS);
    u8* bad = yallocate_aligned(required + 16U, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(snap != 0);
    expect_to_be_true(bad != 0);

    u64 reported = 0;
    expect_to_be_false(yphysics_world_snapshot_save(world, snap, required - 1U, &reported));
    expect_should_be(required, reported);

    expect_to_be_true(yphysics_world_snapshot_save(world, snap, required, &reported));
    expect_should_be(required, reported);

    u64 hash_orig = 0, hash_after = 0;
    expect_to_be_true(yphysics_world_snapshot_hash(world, &hash_orig));
    expect_to_be_true(hash_orig != 0ULL);

    // Null / zero / truncated / extra byte.
    expect_to_be_false(yphysics_world_snapshot_restore(world, 0, required));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, 0U));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, required - 1U));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, required + 1U));

    // Flipped magic.
    memcpy(bad, snap, required);
    bad[0] ^= 0xFFU;
    expect_to_be_false(yphysics_world_snapshot_restore(world, bad, required));

    // Wrong format version.
    memcpy(bad, snap, required);
    write_le_u32(bad + 4, 999U);
    expect_to_be_false(yphysics_world_snapshot_restore(world, bad, required));

    // Wrong Jolt version ID.
    memcpy(bad, snap, required);
    write_le_u64(bad + 8, read_le_u64(snap + 8) ^ 1ULL);
    expect_to_be_false(yphysics_world_snapshot_restore(world, bad, required));

    // Corrupt section sizes (overflowing total_size).
    memcpy(bad, snap, required);
    write_le_u64(bad + 32, read_le_u64(snap + 32) + 8ULL);
    expect_to_be_false(yphysics_world_snapshot_restore(world, bad, required));

    memcpy(bad, snap, required);
    write_le_u64(bad + 40, UINT64_MAX - 16ULL);
    expect_to_be_false(yphysics_world_snapshot_restore(world, bad, required));

    expect_to_be_true(yphysics_world_snapshot_hash(world, &hash_after));
    expect_should_be(hash_orig, hash_after);

    // Extra body added after snapshot.
    YPHYS_BODY_HANDLE extra = {0};
    expect_to_be_true(yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = {.x = 5.0f, .y = 3.0f}}, &extra));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, required));
    expect_to_be_true(yphysics_body_destroy(world, extra));
    // Back to matching topology: restore succeeds.
    expect_to_be_true(yphysics_world_snapshot_restore(world, snap, required));

    // Body destroyed after snapshot.
    expect_to_be_true(yphysics_body_destroy(world, box));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, required));
    // Body recreated at same index with new generation -> still rejected!
    YPHYS_BODY_HANDLE box2 = {0};
    expect_to_be_true(yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = {.y = 3.0f}, .user_data = 10U}, &box2));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap, required));

    // Character destroyed and recreated with new generation -> rejected.
    u64 snap2_size = 0;
    expect_to_be_true(yphysics_world_snapshot_save(world, 0, 0, &snap2_size));
    u8* snap2 = yallocate_aligned(snap2_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(world, snap2, snap2_size, &snap2_size));
    expect_to_be_true(yphysics_character_destroy(world, ch));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap2, snap2_size));
    YPHYS_CHARACTER_HANDLE ch2 = {0};
    expect_to_be_true(yphysics_character_create(world, &(YPHYS_CHARACTER_DESC){
        .position = {.x = -3.0f, .y = 0.0f, .z = 0.0f},
        .height = 1.8f,
        .radius = 0.35f,
        .slope_limit = 0.78f,
        .step_height = 0.3f,
        .mass = 70.0f,
        .push_force = 200.0f,
        .is_solid = true,
        .user_data = 20U,
    }, &ch2));
    expect_to_be_false(yphysics_world_snapshot_restore(world, snap2, snap2_size));

    yfree(snap2);
    yfree(bad);
    yfree(snap);
    yphysics_shape_destroy(world, cube);
    yphysics_world_destroy(world);
    return true;
}

typedef struct COMPLEX_WORLD {
    YPHYSICS_WORLD world;
    YPHYS_BODY_HANDLE platform;
    YPHYS_BODY_HANDLE sensor;
    YPHYS_BODY_HANDLE bodies[10];
    u32 body_count;
} COMPLEX_WORLD;

static b8 build_complex_world(b8 single_threaded, COMPLEX_WORLD* out) {
    memset(out, 0, sizeof(*out));
    if (!yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){
            .max_bodies = 128U,
            .max_shapes = 32U,
            .max_body_pairs = 512U,
            .max_contact_constraints = 256U,
            .single_threaded = single_threaded,
        }, &out->world)) return false;

    const YPHYSICS_WORLD w = out->world;
    if (!snap_floor_mesh_add(w)) return false;

    // Shapes: box, sphere, capsule, cylinder, hull, compound.
    YPHYS_SHAPE_HANDLE box = {0}, sphere = {0}, capsule = {0}, cylinder = {0}, hull = {0}, compound = {0}, plat_shape = {0};
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}}, &box)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_SPHERE, .radius = 0.5f}, &sphere)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_CAPSULE, .radius = 0.35f, .half_height = 0.4f}, &capsule)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_CYLINDER, .radius = 0.45f, .half_height = 0.5f}, &cylinder)) return false;

    const Vector3 hull_pts[8] = {
        {.x = -0.4f, .y = -0.4f, .z = -0.4f}, {.x = 0.4f, .y = -0.4f, .z = -0.4f},
        {.x = -0.4f, .y = 0.5f, .z = -0.3f},  {.x = 0.3f, .y = 0.5f, .z = -0.3f},
        {.x = -0.4f, .y = -0.4f, .z = 0.4f},  {.x = 0.4f, .y = -0.4f, .z = 0.4f},
        {.x = -0.3f, .y = 0.45f, .z = 0.4f},  {.x = 0.4f, .y = 0.45f, .z = 0.35f},
    };
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_HULL, .points = hull_pts, .point_count = 8U}, &hull)) return false;

    const YPHYS_SHAPE_CHILD children[2] = {
        {.shape = box, .position = {.x = -0.4f}},
        {.shape = sphere, .position = {.x = 0.4f}},
    };
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = 2U}, &compound)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 2.0f, .y = 0.25f, .z = 2.0f}}, &plat_shape)) return false;

    // Kinematic platform & trigger sensor.
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = plat_shape, .position = {.x = -4.0f, .y = 0.5f}, .friction = 0.7f, .user_data = 2U}, &out->platform)) return false;
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = plat_shape, .position = {.x = 0.0f, .y = 0.5f}, .is_sensor = true, .user_data = 3U}, &out->sensor)) return false;

    const YPHYS_SHAPE_HANDLE dyn_shapes[10] = {box, sphere, capsule, cylinder, hull, compound, box, box, box, sphere};
    const Vector3 dyn_pos[10] = {
        {.x = 0.0f, .y = 2.0f, .z = 0.0f},
        {.x = 1.2f, .y = 2.5f, .z = 0.2f},
        {.x = 2.4f, .y = 2.2f, .z = -0.1f},
        {.x = -1.2f, .y = 2.8f, .z = 0.3f},
        {.x = 0.3f, .y = 4.0f, .z = -0.2f},
        {.x = -4.0f, .y = 2.0f, .z = 0.0f},
        {.x = 5.0f, .y = 0.5f, .z = 0.0f},  // resting/sleeping stack base
        {.x = 5.0f, .y = 1.52f, .z = 0.0f},
        {.x = 5.0f, .y = 2.54f, .z = 0.0f},
        {.x = -4.0f, .y = 3.5f, .z = 0.2f},
    };
    for (u32 i = 0; i < 10U; ++i) {
        if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){
                .type = YPHYS_BODY_TYPE_DYNAMIC,
                .shape = dyn_shapes[i],
                .position = dyn_pos[i],
                .friction = 0.5f,
                .restitution = (i == 1U || i == 9U) ? 0.5f : 0.1f,
                .reports_contacts = (i < 6U),
                .user_data = 100U + i,
            }, &out->bodies[i])) return false;
    }
    out->body_count = 10U;

    yphysics_shape_destroy(w, plat_shape);
    yphysics_shape_destroy(w, compound);
    yphysics_shape_destroy(w, hull);
    yphysics_shape_destroy(w, cylinder);
    yphysics_shape_destroy(w, capsule);
    yphysics_shape_destroy(w, sphere);
    yphysics_shape_destroy(w, box);
    return true;
}

static b8 step_complex_world(COMPLEX_WORLD* cw, u32 start_tick, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        const u32 tick = start_tick + i;
        const Vector3 plat_pos = {.x = -4.0f + (f32)(tick % 60U) * 0.02f, .y = 0.5f + (f32)tick * 0.005f, .z = 0.0f};
        const Quaternion plat_rot = Quaternion_from_axis_angle((Vector3){.y = 1.0f}, (f32)tick * 0.01f, true);
        if (!yphysics_body_move_to(cw->world, cw->platform, plat_pos, plat_rot, SNAP_STEP)) return false;
        if (tick == 40U) {
            if (!yphysics_body_impulse_add(cw->world, cw->bodies[0], (Vector3){.x = 3.0f, .y = 4.0f, .z = -1.0f}, (Vector3){.y = 1.5f})) return false;
        }
        if (tick >= 45U && tick < 55U) {
            if (!yphysics_body_force_add(cw->world, cw->bodies[2], (Vector3){.x = -12.0f, .y = 0.0f, .z = 5.0f}, (Vector3){0})) return false;
        }
        if (yphysics_world_step(cw->world, SNAP_STEP, 1U) != YPHYSICS_STEP_OK) return false;
    }
    return true;
}

static u8 yphysics_snapshot_rollback_bit_exact(void) {
    COMPLEX_WORLD cw = {0};
    expect_to_be_true(build_complex_world(true, &cw));
    expect_to_be_true(step_complex_world(&cw, 0U, 30U));

    // Save S0, H0, and C0 at tick 30.
    u64 s0_size = 0, h0 = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s0_size));
    u8* s0 = yallocate_aligned(s0_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s0, s0_size, &s0_size));
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h0));

    const YPHYS_CONTACT* c_ptr = 0;
    const u32 c0_count = yphysics_contacts_get(cw.world, &c_ptr);
    YPHYS_CONTACT c0[64];
    expect_to_be_true(c0_count > 0 && c0_count <= 64U);
    memcpy(c0, c_ptr, c0_count * sizeof(YPHYS_CONTACT));

    // Step 60 more ticks -> record S1, H1, body states, C1.
    expect_to_be_true(step_complex_world(&cw, 30U, 60U));
    YPHYS_BODY_STATE states1[10];
    for (u32 i = 0; i < cw.body_count; ++i) {
        expect_to_be_true(yphysics_body_state_get(cw.world, cw.bodies[i], &states1[i]));
    }
    const u32 c1_count = yphysics_contacts_get(cw.world, &c_ptr);
    YPHYS_CONTACT c1[64];
    expect_to_be_true(c1_count <= 64U);
    if (c1_count) memcpy(c1, c_ptr, c1_count * sizeof(YPHYS_CONTACT));

    u64 s1_size = 0, h1 = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s1_size));
    u8* s1 = yallocate_aligned(s1_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s1, s1_size, &s1_size));
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h1));
    expect_to_be_true(h0 != h1);

    // Restore S0 -> verify H0 and C0 match bit-for-bit.
    expect_to_be_true(yphysics_world_snapshot_restore(cw.world, s0, s0_size));
    u64 h0_restored = 0;
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h0_restored));
    expect_should_be(h0, h0_restored);
    const u32 c0_restored_count = yphysics_contacts_get(cw.world, &c_ptr);
    expect_should_be(c0_count, c0_restored_count);
    for (u32 i = 0; i < c0_count; ++i) {
        expect_to_be_true(bits_eq_contact(&c0[i], &c_ptr[i]));
    }

    // Re-step the exact same 60 ticks -> bit-exact match!
    expect_to_be_true(step_complex_world(&cw, 30U, 60U));
    for (u32 i = 0; i < cw.body_count; ++i) {
        YPHYS_BODY_STATE st = {0};
        expect_to_be_true(yphysics_body_state_get(cw.world, cw.bodies[i], &st));
        expect_to_be_true(bits_eq_body_state(&states1[i], &st));
    }
    const u32 c1_replay_count = yphysics_contacts_get(cw.world, &c_ptr);
    expect_should_be(c1_count, c1_replay_count);
    for (u32 i = 0; i < c1_count; ++i) {
        expect_to_be_true(bits_eq_contact(&c1[i], &c_ptr[i]));
    }

    u64 s1_replay_size = 0, h1_replay = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s1_replay_size));
    expect_should_be(s1_size, s1_replay_size);
    u8* s1_replay = yallocate_aligned(s1_replay_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s1_replay, s1_replay_size, &s1_replay_size));
    expect_to_be_true(memcmp(s1, s1_replay, s1_size) == 0);
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h1_replay));
    expect_should_be(h1, h1_replay);

    YPHYSICS_WORLD_STATS stats = {0};
    expect_to_be_true(yphysics_world_stats(cw.world, &stats));
    expect_should_be(0U, stats.scratch_overflow_count);

    yfree(s1_replay);
    yfree(s1);
    yfree(s0);
    yphysics_world_destroy(cw.world);
    return true;
}

typedef struct CHAR_WORLD {
    YPHYSICS_WORLD world;
    YPHYS_BODY_HANDLE platform;
    YPHYS_BODY_HANDLE boxes[2];
    YPHYS_CHARACTER_HANDLE chars[2];
} CHAR_WORLD;

static b8 build_char_world(b8 single_threaded, CHAR_WORLD* out) {
    memset(out, 0, sizeof(*out));
    if (!yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){
            .max_bodies = 64U,
            .max_shapes = 16U,
            .max_body_pairs = 256U,
            .max_contact_constraints = 128U,
            .single_threaded = single_threaded,
        }, &out->world)) return false;

    const YPHYSICS_WORLD w = out->world;
    if (!snap_floor_box_add(w)) return false;

    // Stairs, low ceiling beam (height 1.3m clearance), and moving/rotating platform.
    YPHYS_SHAPE_HANDLE step_s = {0}, beam_s = {0}, plat_s = {0}, box_s = {0};
    YPHYS_BODY_HANDLE tmp = {0};
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 1.0f, .y = 0.1f, .z = 2.0f}}, &step_s)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 2.0f, .y = 0.5f, .z = 1.0f}}, &beam_s)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 2.5f, .y = 0.2f, .z = 2.5f}}, &plat_s)) return false;
    if (!yphysics_shape_create(w, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.45f, .y = 0.45f, .z = 0.45f}}, &box_s)) return false;

    for (u32 i = 0; i < 3U; ++i) {
        if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = step_s, .position = {.x = 3.0f + (f32)i * 0.8f, .y = 0.1f + (f32)i * 0.2f}}, &tmp)) return false;
    }
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = beam_s, .position = {.x = 0.0f, .y = 1.8f, .z = 3.0f}}, &tmp)) return false;
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = plat_s, .position = {.x = -4.0f, .y = 0.2f}, .user_data = 50U}, &out->platform)) return false;
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = box_s, .position = {.x = 1.5f, .y = 0.5f, .z = 0.0f}, .friction = 0.5f, .user_data = 60U}, &out->boxes[0])) return false;
    if (!yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = box_s, .position = {.x = 2.0f, .y = 1.5f, .z = 0.0f}, .friction = 0.5f, .user_data = 61U}, &out->boxes[1])) return false;

    const YPHYS_CHARACTER_DESC cd0 = {
        .position = {.x = 0.0f, .y = 0.0f, .z = 0.0f},
        .height = 1.8f, .radius = 0.35f, .slope_limit = 0.78f, .step_height = 0.35f,
        .mass = 70.0f, .push_force = 300.0f, .is_solid = true, .user_data = 70U,
    };
    const YPHYS_CHARACTER_DESC cd1 = {
        .position = {.x = -4.0f, .y = 0.4f, .z = 0.0f},
        .height = 1.8f, .radius = 0.35f, .slope_limit = 0.78f, .step_height = 0.35f,
        .mass = 70.0f, .push_force = 300.0f, .is_solid = true, .user_data = 71U,
    };
    if (!yphysics_character_create(w, &cd0, &out->chars[0])) return false;
    if (!yphysics_character_create(w, &cd1, &out->chars[1])) return false;

    yphysics_shape_destroy(w, box_s);
    yphysics_shape_destroy(w, plat_s);
    yphysics_shape_destroy(w, beam_s);
    yphysics_shape_destroy(w, step_s);
    return true;
}

static b8 step_char_world(CHAR_WORLD* cw, u32 start_tick, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        const u32 tick = start_tick + i;
        const Vector3 plat_pos = {.x = -4.0f + (f32)tick * 0.015f, .y = 0.2f + (f32)tick * 0.008f, .z = 0.0f};
        const Quaternion plat_rot = Quaternion_from_axis_angle((Vector3){.y = 1.0f}, (f32)tick * 0.015f, true);
        if (!yphysics_body_move_to(cw->world, cw->platform, plat_pos, plat_rot, SNAP_STEP)) return false;

        // Character 0: walk toward boxes, crouch under beam at tick 25..45, then try to stand up.
        YPHYS_CHARACTER_DESC cdesc = {
            .height = (tick >= 25U && tick < 45U) ? 1.1f : 1.8f,
            .radius = 0.35f, .slope_limit = 0.78f, .step_height = 0.35f,
            .mass = 70.0f, .push_force = 300.0f, .is_solid = true,
        };
        if (!yphysics_character_settings_set(cw->world, cw->chars[0], &cdesc)) return false;
        const YPHYS_CHARACTER_MOVE m0 = {
            .velocity = {.x = (tick < 25U) ? 2.5f : 0.0f, .y = (tick == 48U) ? 4.0f : 0.0f, .z = (tick >= 25U) ? 2.0f : 0.0f},
            .gravity = {.y = -9.81f},
        };
        const YPHYS_CHARACTER_MOVE m1 = {
            .velocity = {.x = 0.5f, .y = (tick == 32U) ? 3.5f : 0.0f, .z = 0.0f},
            .gravity = {.y = -9.81f},
        };
        if (!yphysics_character_move(cw->world, cw->chars[0], &m0, SNAP_STEP, 0)) return false;
        if (!yphysics_character_move(cw->world, cw->chars[1], &m1, SNAP_STEP, 0)) return false;
        if (yphysics_world_step(cw->world, SNAP_STEP, 1U) != YPHYSICS_STEP_OK) return false;
    }
    return true;
}

static u8 yphysics_snapshot_rollback_characters(void) {
    CHAR_WORLD cw = {0};
    expect_to_be_true(build_char_world(true, &cw));
    expect_to_be_true(step_char_world(&cw, 0U, 20U));

    u64 s0_size = 0, h0 = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s0_size));
    u8* s0 = yallocate_aligned(s0_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s0, s0_size, &s0_size));
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h0));

    // Step 40 ticks (crouching changes char[0] shape height from 1.8 -> 1.1 and back).
    expect_to_be_true(step_char_world(&cw, 20U, 40U));
    YPHYS_CHARACTER_STATE cs1[2] = {0};
    YPHYS_BODY_STATE bs1[2] = {0};
    expect_to_be_true(yphysics_character_state_get(cw.world, cw.chars[0], &cs1[0]));
    expect_to_be_true(yphysics_character_state_get(cw.world, cw.chars[1], &cs1[1]));
    expect_to_be_true(yphysics_body_state_get(cw.world, cw.boxes[0], &bs1[0]));
    expect_to_be_true(yphysics_body_state_get(cw.world, cw.boxes[1], &bs1[1]));

    u64 s1_size = 0, h1 = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s1_size));
    u8* s1 = yallocate_aligned(s1_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s1, s1_size, &s1_size));
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h1));

    // Also test restoring standing S0 while char[0] is currently crouched!
    expect_to_be_true(yphysics_world_snapshot_restore(cw.world, s0, s0_size));
    expect_to_be_true(step_char_world(&cw, 20U, 15U));
    YPHYS_CHARACTER_STATE crouched = {0};
    expect_to_be_true(yphysics_character_state_get(cw.world, cw.chars[0], &crouched));
    expect_to_be_true(crouched.height < 1.2f);
    expect_to_be_true(yphysics_world_snapshot_restore(cw.world, s0, s0_size));
    YPHYS_CHARACTER_STATE restored0 = {0};
    expect_to_be_true(yphysics_character_state_get(cw.world, cw.chars[0], &restored0));
    expect_to_be_true(bits_eq_f32(restored0.height, 1.8f));

    u64 h0_restored = 0;
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h0_restored));
    expect_should_be(h0, h0_restored);

    // Re-step 40 ticks -> bit-exact match!
    expect_to_be_true(step_char_world(&cw, 20U, 40U));
    for (u32 i = 0; i < 2U; ++i) {
        YPHYS_CHARACTER_STATE cs = {0};
        YPHYS_BODY_STATE bs = {0};
        expect_to_be_true(yphysics_character_state_get(cw.world, cw.chars[i], &cs));
        expect_to_be_true(yphysics_body_state_get(cw.world, cw.boxes[i], &bs));
        expect_to_be_true(bits_eq_char_state(&cs1[i], &cs));
        expect_to_be_true(bits_eq_body_state(&bs1[i], &bs));
    }
    u64 s1_replay_size = 0, h1_replay = 0;
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, 0, 0, &s1_replay_size));
    expect_should_be(s1_size, s1_replay_size);
    u8* s1_replay = yallocate_aligned(s1_replay_size, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(cw.world, s1_replay, s1_replay_size, &s1_replay_size));
    expect_to_be_true(memcmp(s1, s1_replay, s1_size) == 0);
    expect_to_be_true(yphysics_world_snapshot_hash(cw.world, &h1_replay));
    expect_should_be(h1, h1_replay);

    yfree(s1_replay);
    yfree(s1);
    yfree(s0);
    yphysics_world_destroy(cw.world);
    return true;
}

static u8 yphysics_snapshot_ring_and_multibranch(void) {
    YPHYSICS_WORLD world = {0};
    expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.single_threaded = true}, &world));
    expect_to_be_true(snap_floor_box_add(world));

    YPHYS_SHAPE_HANDLE cube = {0};
    YPHYS_BODY_HANDLE box = {0};
    expect_to_be_true(yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}}, &cube));
    expect_to_be_true(yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_DYNAMIC, .shape = cube, .position = {.y = 2.0f}}, &box));

    u64 cap = 0;
    expect_to_be_true(yphysics_world_snapshot_save(world, 0, 0, &cap));
    cap += 1024U;

    YPHYS_SNAPSHOT_RING ring = {0};
    expect_to_be_true(yphysics_snapshot_ring_create(16U, cap, &ring));

    // Warm up Jolt allocations before asserting zero persistent allocs across ring saves/restores.
    for (u32 i = 0; i < 10U; ++i) expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));

    const YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    for (u64 t = 0; t < 40U; ++t) {
        u64 sz = 0;
        expect_to_be_true(yphysics_snapshot_ring_save(&ring, world, t, &sz));
        expect_to_be_true(sz > 56U && sz <= cap);
        expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));
    }
    expect_to_be_true(ymemory_checkpoint_end(&cp, "snapshot ring save loop"));

    const void* found = 0;
    u64 found_sz = 0;
    for (u64 t = 0; t < 24U; ++t) {
        expect_to_be_false(yphysics_snapshot_ring_find(&ring, t, &found, &found_sz));
        expect_to_be_false(yphysics_snapshot_ring_restore(&ring, world, t));
    }
    for (u64 t = 24U; t < 40U; ++t) {
        expect_to_be_true(yphysics_snapshot_ring_find(&ring, t, &found, &found_sz));
        expect_to_be_true(found != 0);
        expect_to_be_true(found_sz > 56U && found_sz <= cap);
    }

    // Multi-branch GGPO/RL test from tick 30.
    u64 h_a = 0, h_b = 0, h_a2 = 0;
    expect_to_be_true(yphysics_snapshot_ring_restore(&ring, world, 30U));
    expect_to_be_true(yphysics_body_impulse_add(world, box, (Vector3){.x = 5.0f, .y = 3.0f}, (Vector3){0}));
    for (u32 i = 0; i < 20U; ++i) expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));
    expect_to_be_true(yphysics_world_snapshot_hash(world, &h_a));

    expect_to_be_true(yphysics_snapshot_ring_restore(&ring, world, 30U));
    expect_to_be_true(yphysics_body_impulse_add(world, box, (Vector3){.x = -5.0f, .y = 1.0f}, (Vector3){0}));
    for (u32 i = 0; i < 20U; ++i) expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));
    expect_to_be_true(yphysics_world_snapshot_hash(world, &h_b));
    expect_to_be_true(h_a != h_b);

    expect_to_be_true(yphysics_snapshot_ring_restore(&ring, world, 30U));
    expect_to_be_true(yphysics_body_impulse_add(world, box, (Vector3){.x = 5.0f, .y = 3.0f}, (Vector3){0}));
    for (u32 i = 0; i < 20U; ++i) expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(world, SNAP_STEP, 1U));
    expect_to_be_true(yphysics_world_snapshot_hash(world, &h_a2));
    expect_should_be(h_a, h_a2);

    yphysics_snapshot_ring_destroy(&ring);
    yphysics_shape_destroy(world, cube);
    yphysics_world_destroy(world);
    return true;
}

static u8 yphysics_snapshot_1t_vs_nt_determinism(void) {
#ifdef YMEMORY_NO_THREADS
    return true;
#else
    void* jobs = snap_jobs_start(4U);
    expect_to_be_true(jobs != 0);

    COMPLEX_WORLD w1 = {0}, wn = {0};
    expect_to_be_true(build_complex_world(true, &w1));
    expect_to_be_true(build_complex_world(false, &wn));
    expect_to_be_true(step_complex_world(&w1, 0U, 30U));
    expect_to_be_true(step_complex_world(&wn, 0U, 30U));

    u64 s0_1_sz = 0, s0_n_sz = 0, h0_1 = 0, h0_n = 0;
    expect_to_be_true(yphysics_world_snapshot_save(w1.world, 0, 0, &s0_1_sz));
    expect_to_be_true(yphysics_world_snapshot_save(wn.world, 0, 0, &s0_n_sz));
    expect_should_be(s0_1_sz, s0_n_sz);
    u8* s0_1 = yallocate_aligned(s0_1_sz, 16, MEMORY_TAG_PHYSICS);
    u8* s0_n = yallocate_aligned(s0_n_sz, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(w1.world, s0_1, s0_1_sz, &s0_1_sz));
    expect_to_be_true(yphysics_world_snapshot_save(wn.world, s0_n, s0_n_sz, &s0_n_sz));
    expect_to_be_true(memcmp(s0_1, s0_n, s0_1_sz) == 0);
    expect_to_be_true(yphysics_world_snapshot_hash(w1.world, &h0_1));
    expect_to_be_true(yphysics_world_snapshot_hash(wn.world, &h0_n));
    expect_should_be(h0_1, h0_n);

    expect_to_be_true(step_complex_world(&w1, 30U, 40U));
    expect_to_be_true(step_complex_world(&wn, 30U, 40U));
    expect_to_be_true(yphysics_world_snapshot_restore(w1.world, s0_1, s0_1_sz));
    expect_to_be_true(yphysics_world_snapshot_restore(wn.world, s0_n, s0_n_sz));
    expect_to_be_true(step_complex_world(&w1, 30U, 40U));
    expect_to_be_true(step_complex_world(&wn, 30U, 40U));

    u64 s1_1_sz = 0, s1_n_sz = 0, h1_1 = 0, h1_n = 0;
    expect_to_be_true(yphysics_world_snapshot_save(w1.world, 0, 0, &s1_1_sz));
    expect_to_be_true(yphysics_world_snapshot_save(wn.world, 0, 0, &s1_n_sz));
    expect_should_be(s1_1_sz, s1_n_sz);
    u8* s1_1 = yallocate_aligned(s1_1_sz, 16, MEMORY_TAG_PHYSICS);
    u8* s1_n = yallocate_aligned(s1_n_sz, 16, MEMORY_TAG_PHYSICS);
    expect_to_be_true(yphysics_world_snapshot_save(w1.world, s1_1, s1_1_sz, &s1_1_sz));
    expect_to_be_true(yphysics_world_snapshot_save(wn.world, s1_n, s1_n_sz, &s1_n_sz));
    expect_to_be_true(memcmp(s1_1, s1_n, s1_1_sz) == 0);
    expect_to_be_true(yphysics_world_snapshot_hash(w1.world, &h1_1));
    expect_to_be_true(yphysics_world_snapshot_hash(wn.world, &h1_n));
    expect_should_be(h1_1, h1_n);

    for (u32 i = 0; i < w1.body_count; ++i) {
        YPHYS_BODY_STATE a = {0}, b = {0};
        expect_to_be_true(yphysics_body_state_get(w1.world, w1.bodies[i], &a));
        expect_to_be_true(yphysics_body_state_get(wn.world, wn.bodies[i], &b));
        expect_to_be_true(bits_eq_body_state(&a, &b));
    }

    yfree(s1_n);
    yfree(s1_1);
    yfree(s0_n);
    yfree(s0_1);
    yphysics_world_destroy(wn.world);
    yphysics_world_destroy(w1.world);
    snap_jobs_stop(jobs);
    return true;
#endif
}

typedef struct PAR_WORLD_ITEM {
    YPHYSICS_WORLD world;
    YPHYS_CHARACTER_HANDLE ch;
    u8* snap;
    u64 snap_size;
    u64 final_hash;
    b8 ok;
} PAR_WORLD_ITEM;

static void par_world_run(u32 start, u32 end, void* context, u32 worker_index) {
    (void)worker_index;
    PAR_WORLD_ITEM* items = (PAR_WORLD_ITEM*)context;
    const YPHYS_CHARACTER_MOVE move = {.velocity = {.x = 1.0f}, .gravity = {.y = -9.81f}};
    for (u32 i = start; i < end; ++i) {
        PAR_WORLD_ITEM* it = &items[i];
        b8 ok = true;
        for (u32 ep = 0; ep < 3U && ok; ++ep) {
            ok = yphysics_world_snapshot_restore(it->world, it->snap, it->snap_size);
            for (u32 s = 0; s < 20U && ok; ++s) {
                ok = yphysics_character_move(it->world, it->ch, &move, SNAP_STEP, 0) &&
                     yphysics_world_step(it->world, SNAP_STEP, 1U) == YPHYSICS_STEP_OK;
            }
        }
        if (ok) ok = yphysics_world_snapshot_hash(it->world, &it->final_hash);
        it->ok = ok;
    }
}

static u8 yphysics_snapshot_parallel_100_worlds(void) {
    const u32 count = 100U;
    PAR_WORLD_ITEM* items = yallocate(sizeof(PAR_WORLD_ITEM) * count, MEMORY_TAG_PHYSICS);
    expect_to_be_true(items != 0);
    yzero_memory(items, sizeof(PAR_WORLD_ITEM) * count);

    for (u32 i = 0; i < count; ++i) {
        expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){
            .max_bodies = 32U,
            .max_shapes = 8U,
            .max_body_pairs = 128U,
            .max_contact_constraints = 64U,
            .single_threaded = true,
        }, &items[i].world));
        expect_to_be_true(snap_floor_box_add(items[i].world));
        YPHYS_SHAPE_HANDLE box_s = {0};
        expect_to_be_true(yphysics_shape_create(items[i].world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}}, &box_s));
        for (u32 b = 0; b < 4U; ++b) {
            YPHYS_BODY_HANDLE bh = {0};
            expect_to_be_true(yphysics_body_create(items[i].world, &(YPHYS_BODY_DESC){
                .type = YPHYS_BODY_TYPE_DYNAMIC, .shape = box_s, .position = {.x = 2.0f, .y = 0.55f + (f32)b * 1.05f}, .user_data = b + 1U,
            }, &bh));
        }
        yphysics_shape_destroy(items[i].world, box_s);
        expect_to_be_true(yphysics_character_create(items[i].world, &(YPHYS_CHARACTER_DESC){
            .position = {.x = -1.0f}, .height = 1.8f, .radius = 0.35f, .slope_limit = 0.78f, .step_height = 0.3f, .mass = 70.0f, .push_force = 200.0f, .is_solid = true,
        }, &items[i].ch));
        for (u32 s = 0; s < 5U; ++s) {
            expect_should_be((u32)YPHYSICS_STEP_OK, yphysics_world_step(items[i].world, SNAP_STEP, 1U));
        }
        u64 sz = 0;
        expect_to_be_true(yphysics_world_snapshot_save(items[i].world, 0, 0, &sz));
        items[i].snap = yallocate_aligned(sz, 16, MEMORY_TAG_PHYSICS);
        expect_to_be_true(yphysics_world_snapshot_save(items[i].world, items[i].snap, sz, &items[i].snap_size));
    }

#ifdef YMEMORY_NO_THREADS
    par_world_run(0U, count, items, 0U);
#else
    void* jobs = snap_jobs_start(4U);
    expect_to_be_true(jobs != 0);
    job_parallel_for(count, 1U, par_world_run, items, YJOB_OWNER_NONE);
    snap_jobs_stop(jobs);
#endif

    const u64 ref_hash = items[0].final_hash;
    for (u32 i = 0; i < count; ++i) {
        expect_to_be_true(items[i].ok);
        expect_should_be(ref_hash, items[i].final_hash);
        yfree(items[i].snap);
        yphysics_world_destroy(items[i].world);
    }
    yfree(items);
    return true;
}

void yphysics_snapshot_register_tests(void) {
    plugin_builtin_register("physics_jolt", physics_jolt_create);
    test_manager_register_test(yphysics_snapshot_size_and_validation, "Physics snapshot: size query and corrupt/mismatched validation");
    test_manager_register_test(yphysics_snapshot_rollback_bit_exact, "Physics snapshot: complex world rollback is bit-exact");
    test_manager_register_test(yphysics_snapshot_rollback_characters, "Physics snapshot: character crouch/platform rollback is bit-exact");
    test_manager_register_test(yphysics_snapshot_ring_and_multibranch, "Physics snapshot: ring wrap-around and multi-branch replay");
    test_manager_register_test(yphysics_snapshot_1t_vs_nt_determinism, "Physics snapshot: 1-thread vs 4-worker snapshots match bit-for-bit");
    test_manager_register_test(yphysics_snapshot_parallel_100_worlds, "Physics snapshot: 100 parallel worlds restore and step identically");
}

#endif
