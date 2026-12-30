#include "yworld_snapshot_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/clock.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <math/ysim_math.h>
#include <platform/platform.h>
#include <scene/yecs.h>
#include <scene/yworld.h>
#include <scene/yworld_internal.h>
#include <scene/yworld_jobs.h>
#include <scene/yworld_snapshot.h>
#include <systems/job_system.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static u64 fnv_u32_local(u64 h, u32 v) {
    for (u32 i = 0; i < 4; ++i) {
        h ^= (u64)((v >> (i * 8)) & 0xFFU);
        h *= 1099511628211ULL;
    }
    return h;
}

static u64 fnv_f32_local(u64 h, f32 x) {
    u32 u;
    memcpy(&u, &x, sizeof(u));
    return fnv_u32_local(h, u);
}

static u32 f32_bits(f32 x) {
    u32 u;
    memcpy(&u, &x, sizeof(u));
    return u;
}

static b8 near_rel(f32 got, f32 expected, f32 abs_tol, f32 rel_tol) {
    if (isnan(expected)) return f32_bits(got) == 0x7FC00000U;
    if (isinf(expected)) return isinf(got) && (signbit(got) == signbit(expected));
    const f32 diff = fabsf(got - expected);
    const f32 tol = abs_tol + rel_tol * fabsf(expected);
    if (diff <= tol) return true;
    printf("ysim_math mismatch: got %.9g (0x%08x), expected %.9g (0x%08x), diff=%.3g > tol=%.3g\n",
           (double)got, f32_bits(got), (double)expected, f32_bits(expected), (double)diff, (double)tol);
    return false;
}

// ============================================================================
// Test 1: ysim_math accuracy, edge cases, canonical NaN, and golden hash
// ============================================================================

static u8 test_ysim_math_accuracy_and_edges(void) {
    const f32 qnan = NAN;
    const f32 pinf = INFINITY;
    const f32 ninf = -INFINITY;
    const f32 nzero = -0.0f;

    // Canonical NaN & -0.0.
    expect_should_be(0x7FC00000U, f32_bits(ysim_canonicalize_f32(qnan)));
    expect_should_be(0x00000000U, f32_bits(ysim_canonicalize_f32(nzero)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_sqrt(-1.0f)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_sin(pinf)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_cos(ninf)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_acos(1.5f)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_asin(-1.5f)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_log(-2.0f)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_pow(-2.0f, 0.5f)));
    expect_should_be(0x7FC00000U, f32_bits(ysim_fmod(1.0f, 0.0f)));

    // Exact rounding sweep.
    const f32 round_vals[] = {0.0f, -0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.5f, -0.25f, -0.5f, -0.75f, -1.5f, -2.5f, 1e8f, -1e8f};
    for (u32 i = 0; i < sizeof(round_vals) / sizeof(round_vals[0]); ++i) {
        const f32 x = round_vals[i];
        expect_should_be(f32_bits(floorf(x)), f32_bits(ysim_floor(x)));
        expect_should_be(f32_bits(ceilf(x)), f32_bits(ysim_ceil(x)));
        expect_should_be(f32_bits(truncf(x)), f32_bits(ysim_trunc(x)));
        expect_should_be(f32_bits(roundf(x)), f32_bits(ysim_round(x)));
        expect_should_be(f32_bits(fabsf(x)), f32_bits(ysim_abs(x)));
    }

    // Exact sqrt bit-equality (including subnormals!).
    const f32 sqrt_vals[] = {0.0f, -0.0f, 1e-40f, 1e-30f, 0.25f, 1.0f, 2.0f, 3.0f, 4.0f, 100.0f, 12345.6789f, 1e20f, pinf};
    for (u32 i = 0; i < sizeof(sqrt_vals) / sizeof(sqrt_vals[0]); ++i) {
        const f32 x = sqrt_vals[i];
        expect_should_be(f32_bits(sqrtf(x)), f32_bits(ysim_sqrt(x)));
    }

    // Sweep trig, atan, exp, log, fmod, pow across small, normal, and huge values (Payne-Hanek path!).
    const f32 trig_vals[] = {
        0.0f, 1e-6f, 0.1f, 0.5f, 0.78539816f, 1.0f, 1.57079633f, 2.5f, 3.14159265f,
        -0.5f, -1.2345f, -3.14159265f, 10.0f, 100.0f, 10000.0f, 1e6f, -1e6f, 1e12f, 1e20f,
    };
    for (u32 i = 0; i < sizeof(trig_vals) / sizeof(trig_vals[0]); ++i) {
        const f32 x = trig_vals[i];
        f32 s = 0.0f, c = 0.0f;
        ysim_sincos(x, &s, &c);
        expect_to_be_true(near_rel(s, (f32)sin((f64)x), 2e-7f, 2e-7f));
        expect_to_be_true(near_rel(c, (f32)cos((f64)x), 2e-7f, 2e-7f));
        expect_to_be_true(near_rel(ysim_sin(x), s, 0.0f, 0.0f));
        expect_to_be_true(near_rel(ysim_cos(x), c, 0.0f, 0.0f));
        if (fabsf(c) > 1e-3f) {
            expect_to_be_true(near_rel(ysim_tan(x), (f32)tan((f64)x), 2e-6f, 2e-6f));
        }
        expect_to_be_true(near_rel(ysim_atan(x), (f32)atan((f64)x), 2e-7f, 2e-7f));
    }

    // asin/acos on [-1, 1].
    for (i32 i = -20; i <= 20; ++i) {
        const f32 x = (f32)i * 0.05f;
        expect_to_be_true(near_rel(ysim_asin(x), (f32)asin((f64)x), 2e-7f, 2e-7f));
        expect_to_be_true(near_rel(ysim_acos(x), (f32)acos((f64)x), 2e-7f, 2e-7f));
    }

    // atan2 quadrants.
    const f32 qvals[] = {-3.0f, -0.5f, 0.0f, 0.5f, 3.0f};
    for (u32 i = 0; i < 5; ++i) {
        for (u32 j = 0; j < 5; ++j) {
            expect_to_be_true(near_rel(ysim_atan2(qvals[i], qvals[j]), (f32)atan2((f64)qvals[i], (f64)qvals[j]), 2e-7f, 2e-7f));
        }
    }

    // exp / exp2 / log / log2 / pow / fmod.
    const f32 evals[] = {-20.0f, -5.0f, -1.0f, -0.25f, 0.0f, 0.25f, 1.0f, 3.5f, 10.0f, 50.0f};
    for (u32 i = 0; i < sizeof(evals) / sizeof(evals[0]); ++i) {
        const f32 x = evals[i];
        expect_to_be_true(near_rel(ysim_exp2(x), (f32)exp2((f64)x), 1e-7f, 5e-7f));
        expect_to_be_true(near_rel(ysim_exp(x), (f32)exp((f64)x), 1e-7f, 5e-7f));
    }
    const f32 lvals[] = {1e-20f, 1e-5f, 0.1f, 0.5f, 1.0f, 1.414f, 2.0f, 2.7182818f, 10.0f, 1e10f};
    for (u32 i = 0; i < sizeof(lvals) / sizeof(lvals[0]); ++i) {
        const f32 x = lvals[i];
        expect_to_be_true(near_rel(ysim_log2(x), (f32)log2((f64)x), 2e-7f, 2e-7f));
        expect_to_be_true(near_rel(ysim_log(x), (f32)log((f64)x), 2e-7f, 2e-7f));
    }
    expect_to_be_true(near_rel(ysim_pow(2.0f, 10.0f), 1024.0f, 0.0f, 1e-6f));
    expect_to_be_true(near_rel(ysim_pow(-2.0f, 3.0f), -8.0f, 0.0f, 1e-6f));
    expect_to_be_true(near_rel(ysim_pow(-2.0f, 4.0f), 16.0f, 0.0f, 1e-6f));
    expect_to_be_true(near_rel(ysim_pow(3.5f, 2.7f), (f32)pow(3.5, 2.7), 1e-6f, 2e-6f));
    expect_should_be(f32_bits(fmodf(7.5f, 2.25f)), f32_bits(ysim_fmod(7.5f, 2.25f)));
    expect_should_be(f32_bits(fmodf(-7.5f, 2.25f)), f32_bits(ysim_fmod(-7.5f, 2.25f)));
    expect_should_be(f32_bits(fmodf(1000.5f, 0.3f)), f32_bits(ysim_fmod(1000.5f, 0.3f)));

    // Vector & quaternion helpers.
    const Vector3 vn = ysim_vec3_normalize((Vector3){{{3.0f, 4.0f, 0.0f}}});
    expect_to_be_true(near_rel(vn.x, 0.6f, 1e-6f, 1e-6f) && near_rel(vn.y, 0.8f, 1e-6f, 1e-6f));
    const Quaternion q0 = ysim_quat_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, 0.0f);
    const Quaternion q1 = ysim_quat_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, 1.57079632f);
    const Quaternion qm = ysim_quat_slerp(q0, q1, 0.5f);
    expect_to_be_true(near_rel(qm.w, (f32)cos(0.39269908), 2e-6f, 2e-6f));
    expect_to_be_true(near_rel(qm.y, (f32)sin(0.39269908), 2e-6f, 2e-6f));

    // Cross-platform golden hash verified identically on x86_64, ARM64 (qemu-aarch64), and wasm32-wasi (Node.js).
    u64 math_h = 14695981039346656037ULL;
    const f32 inputs[] = {
        0.0f, -0.0f, 1e-6f, 0.123456f, 0.5f, 0.78539816f, 1.0f, 1.57079633f,
        2.7182818f, 3.14159265f, -1.2345f, -10.5f, 100.25f, 1e6f, -1e6f, 1e18f,
    };
    for (u32 i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i) {
        const f32 x = inputs[i];
        f32 s = 0.0f, c = 0.0f;
        ysim_sincos(x, &s, &c);
        math_h = fnv_f32_local(math_h, ysim_abs(x));
        math_h = fnv_f32_local(math_h, ysim_floor(x));
        math_h = fnv_f32_local(math_h, ysim_ceil(x));
        math_h = fnv_f32_local(math_h, ysim_trunc(x));
        math_h = fnv_f32_local(math_h, ysim_round(x));
        math_h = fnv_f32_local(math_h, ysim_fmod(x, 1.7f));
        math_h = fnv_f32_local(math_h, ysim_sqrt(ysim_abs(x)));
        math_h = fnv_f32_local(math_h, s);
        math_h = fnv_f32_local(math_h, c);
        math_h = fnv_f32_local(math_h, ysim_tan(x));
        math_h = fnv_f32_local(math_h, ysim_atan(x));
        math_h = fnv_f32_local(math_h, ysim_atan2(x, 1.25f));
        if (x >= -1.0f && x <= 1.0f) {
            math_h = fnv_f32_local(math_h, ysim_asin(x));
            math_h = fnv_f32_local(math_h, ysim_acos(x));
        }
        if (x >= -20.0f && x <= 20.0f) {
            math_h = fnv_f32_local(math_h, ysim_exp2(x));
            math_h = fnv_f32_local(math_h, ysim_exp(x));
        }
        if (x > 0.0f) {
            math_h = fnv_f32_local(math_h, ysim_log2(x));
            math_h = fnv_f32_local(math_h, ysim_log(x));
            math_h = fnv_f32_local(math_h, ysim_pow(x, 0.37f));
        }
    }
    const Vector3 vnp = ysim_vec3_normalize((Vector3){{{3.0f, 4.0f, 5.0f}}});
    math_h = fnv_f32_local(math_h, vnp.x);
    math_h = fnv_f32_local(math_h, vnp.y);
    math_h = fnv_f32_local(math_h, vnp.z);
    const Quaternion qp0 = ysim_quat_from_axis_angle((Vector3){{{1.0f, 2.0f, 3.0f}}}, 0.7f);
    const Quaternion qp1 = ysim_quat_from_axis_angle((Vector3){{{-2.0f, 1.0f, 0.5f}}}, 2.1f);
    const Quaternion qps = ysim_quat_slerp(qp0, qp1, 0.42f);
    math_h = fnv_f32_local(math_h, qps.x);
    math_h = fnv_f32_local(math_h, qps.y);
    math_h = fnv_f32_local(math_h, qps.z);
    math_h = fnv_f32_local(math_h, qps.w);
    expect_should_be(0x7a32620a7943cf3fULL, math_h);
    return true;
}

// ============================================================================
// Test 2: YSIM_RNG & per-YWORLD RNG snapshot/restore
// ============================================================================

static u8 test_yworld_rng_snapshot(void) {
    YWORLD* wa = yworld_create(&(YWORLD_CONFIG){.rng_seed = 42ULL});
    YWORLD* wb = yworld_create(&(YWORLD_CONFIG){.rng_seed = 42ULL});
    expect_to_be_true(wa && wb);
    for (u32 i = 0; i < 32; ++i) {
        expect_should_be(yworld_rand_u32(wa), yworld_rand_u32(wb));
    }

    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(wa, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 4U});
    expect_to_be_true(ring != 0);
    expect_to_be_true(yworld_snapshot_ring_save(ring, 10ULL, 0));

    u32 seq[16];
    for (u32 i = 0; i < 16; ++i) seq[i] = yworld_rand_u32(wa);

    expect_to_be_true(yworld_snapshot_ring_restore(ring, 10ULL));
    for (u32 i = 0; i < 16; ++i) {
        expect_should_be(seq[i], yworld_rand_u32(wa));
    }

    yworld_snapshot_ring_destroy(ring);
    yworld_destroy(wa);
    yworld_destroy(wb);
    return true;
}

// ============================================================================
// Test 3: Debug forbidden-calls guard
// ============================================================================

#if defined(_DEBUG) || YMEMORY_DEBUG
static u32 s_guard_cb_hits = 0U;
static char s_guard_last_name[64];
static char s_guard_last_repl[128];

static void guard_cb(const char* name, const char* repl, void* user_data) {
    (void)user_data;
    ++s_guard_cb_hits;
    snprintf(s_guard_last_name, sizeof(s_guard_last_name), "%s", name ? name : "");
    snprintf(s_guard_last_repl, sizeof(s_guard_last_repl), "%s", repl ? repl : "");
}

static u8 test_forbidden_calls_guard(void) {
    s_guard_cb_hits = 0U;
    ysim_tick_guard_reset_violations();
    ysim_tick_guard_set_callback(guard_cb, 0);

    // Outside guard: allowed, 0 violations.
    (void)yrandom();
    (void)platform_get_absolute_time();
    expect_should_be(0ULL, ysim_tick_guard_violation_count());
    expect_should_be(0U, s_guard_cb_hits);

    ysim_tick_guard_begin();

    // Suspended: allowed.
    ysim_tick_guard_suspend();
    (void)platform_get_absolute_time();
    ysim_tick_guard_resume();
    expect_should_be(0ULL, ysim_tick_guard_violation_count());

    (void)yrandom();
    expect_should_be(1U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "yrandom") == 0);
    expect_to_be_true(strstr(s_guard_last_repl, "yworld_rand") != 0 || strstr(s_guard_last_repl, "YSIM_RNG") != 0);

    (void)yrandom_in_range(0, 10);
    expect_should_be(2U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "yrandom_in_range") == 0);

    (void)fyrandom();
    expect_should_be(3U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "fyrandom") == 0);

    (void)fyrandom_in_range(0.0f, 1.0f);
    expect_should_be(4U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "fyrandom_in_range") == 0);

    native_clock clk = {0};
    clock_start(&clk);
    expect_should_be(5U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "clock_start") == 0);
    expect_to_be_true(strstr(s_guard_last_repl, "fixed") != 0 || strstr(s_guard_last_repl, "tick") != 0);

    clock_update(&clk);
    expect_should_be(6U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "clock_update") == 0);

    (void)platform_get_absolute_time();
    expect_should_be(7U, s_guard_cb_hits);
    expect_to_be_true(strcmp(s_guard_last_name, "platform_get_absolute_time") == 0);

    ysim_tick_guard_end();
    ysim_tick_guard_set_callback(0, 0);
    expect_should_be(7ULL, ysim_tick_guard_violation_count());
    return true;
}
#endif

// ============================================================================
// Test 4: CoW chunk sharing, dirty tracking, repeated restore, zero steady allocs
// ============================================================================

typedef struct SNAP_STATS_SUB {
    i32 mana;
    f32 stamina;
} SNAP_STATS_SUB;
#define SNAP_STATS_SUB_DEFAULT ((SNAP_STATS_SUB){0})
YPROPERTY_STRUCT(SNAP_STATS_SUB, SNAP_STATS_SUB_DEFAULT,
    YPROPERTY_I32(SNAP_STATS_SUB, mana, YPROP_ALL),
    YPROPERTY_F32(SNAP_STATS_SUB, stamina, YPROP_ALL));

typedef struct SNAP_UNIT {
    f32 x;
    f32 y;
    f32 health;
    u32 worker_id;
    SNAP_STATS_SUB stats;
} SNAP_UNIT;
#define SNAP_UNIT_DEFAULT ((SNAP_UNIT){.health = 100.0f})
YPROPERTY_STRUCT(SNAP_UNIT, SNAP_UNIT_DEFAULT,
    YPROPERTY_F32(SNAP_UNIT, x, YPROP_ALL),
    YPROPERTY_F32(SNAP_UNIT, y, YPROP_ALL),
    YPROPERTY_F32(SNAP_UNIT, health, YPROP_ALL),
    YPROPERTY_U32(SNAP_UNIT, worker_id, YPROP_ALL),
    YPROPERTY_NESTED(SNAP_UNIT, stats, SNAP_STATS_SUB, YPROP_ALL));

typedef struct SNAP_RAW_HANDLE {
    u64 gpu_handle;
    u32 restored_count;
} SNAP_RAW_HANDLE;

static u32 s_post_restore_calls = 0U;
static void custom_post_restore(YWORLD* world, ENTITY_HANDLE entity, void* comp, void* user_data) {
    (void)world;
    (void)entity;
    (void)user_data;
    ((SNAP_RAW_HANDLE*)comp)->restored_count++;
    ++s_post_restore_calls;
}

static u8 test_cow_snapshot_sharing_and_zero_allocs(void) {
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.rng_seed = 7ULL});
    const COMPONENT_ID unit_id = yworld_component_register(world, &COMPONENT_DESC_OF(SNAP_UNIT, .properties = YSTRUCT_OF(SNAP_UNIT)));
    const COMPONENT_ID tag_id = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SnapFlag));
    const COMPONENT_ID gpu_id = yworld_component_register(world, &COMPONENT_DESC_OF(SNAP_RAW_HANDLE));

    const u32 count = 2048U;
    ENTITY_HANDLE ents[2048];
    for (u32 i = 0; i < count; ++i) {
        SNAP_UNIT u = {.x = (f32)i, .y = 0.0f, .health = 100.0f, .stats = {.mana = (i32)i, .stamina = 10.0f}};
        ents[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{unit_id, &u}}, 1);
        if ((i & 7U) == 0U) yworld_add(world, ents[i], tag_id, 0);
    }

    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 8U, .prewarm_chunks = 64U});
    expect_to_be_true(ring != 0);

    // Excluded GPU handle component shouldn't affect world hash.
    expect_to_be_true(yworld_snapshot_ring_set_component_policy(ring, gpu_id, &(YWORLD_SNAP_COMP_POLICY){.mode = YWORLD_SNAP_COMP_EXCLUDE}));

    YWORLD_SNAPSHOT_STATS st0 = {0}, st1 = {0}, st2 = {0};
    expect_to_be_true(yworld_snapshot_ring_save(ring, 0ULL, &st0));
    expect_to_be_true(st0.total_chunks >= 4U);
    expect_should_be(0U, st0.shared_chunks);
    expect_should_be(st0.total_chunks, st0.dirty_chunks);

    YWORLD_HASH h0;
    expect_to_be_true(yworld_hash(world, ring, &h0));

    // Read-only const accesses must NOT trigger CoW or dirty chunks!
    const SNAP_UNIT* uc = (const SNAP_UNIT*)yworld_get_const(world, ents[0], unit_id);
    expect_to_be_true(uc != 0);
    YQUERY rq = yquery_begin(world, &(YQUERY_DESC){.with = {unit_id}});
    while (yquery_next(&rq)) {
        const SNAP_UNIT* col = (const SNAP_UNIT*)yquery_column_const(&rq, unit_id);
        expect_to_be_true(col != 0);
    }
    expect_to_be_true(yworld_snapshot_ring_save(ring, 1ULL, &st1));
    expect_should_be(st1.total_chunks, st1.shared_chunks);
    expect_should_be(0U, st1.dirty_chunks);
    expect_should_be(0ULL, st1.chunk_delta_bytes);
    expect_should_be(0ULL, st1.meta_delta_bytes);

    // Mutate only entity 0 (single chunk).
    SNAP_UNIT* u0 = (SNAP_UNIT*)yworld_get(world, ents[0], unit_id);
    u0->health = 50.0f;
    yworld_add(world, ents[1], tag_id, 0);
    expect_to_be_true(yworld_snapshot_ring_save(ring, 2ULL, &st2));
    expect_should_be(1U, st2.dirty_chunks);
    expect_should_be(st2.total_chunks - 1U, st2.shared_chunks);

    // Hash at tick 0 must still be restored identically — twice in a row!
    YWORLD_HASH h_after_restore;
    expect_to_be_true(yworld_snapshot_ring_restore(ring, 0ULL));
    expect_to_be_true(yworld_hash(world, ring, &h_after_restore));
    expect_should_be(h0.total, h_after_restore.total);
    expect_should_be(100.0f, ((const SNAP_UNIT*)yworld_get_const(world, ents[0], unit_id))->health);
    expect_to_be_false(yworld_has(world, ents[1], tag_id));

    // Mutate again, restore tick 0 a second time.
    ((SNAP_UNIT*)yworld_get(world, ents[0], unit_id))->health = 12.0f;
    expect_to_be_true(yworld_snapshot_ring_restore(ring, 0ULL));
    expect_to_be_true(yworld_hash(world, ring, &h_after_restore));
    expect_should_be(h0.total, h_after_restore.total);

    // Warm up the ring across all 8 slots (including slot_version changes from restores), then lock heap!
    for (u64 t = 10; t < 20; ++t) {
        ((SNAP_UNIT*)yworld_get(world, ents[0], unit_id))->x += 1.0f;
        expect_to_be_true(yworld_snapshot_ring_save(ring, t, 0));
        if (t >= 12) {
            expect_to_be_true(yworld_snapshot_ring_restore(ring, t));
        }
    }
    MEMORY_HEAP_STATS hb, ha;
    ymemory_heap_stats(&hb);
    memory_system_lock(true);
    b8 steady_ok = true;
    for (u64 t = 20; t < 52; ++t) {
        SNAP_UNIT* um = (SNAP_UNIT*)yworld_get(world, ents[0], unit_id);
        um->x += 1.0f;
        steady_ok = steady_ok && yworld_snapshot_ring_save(ring, t, 0);
        if ((t & 3ULL) == 0ULL) {
            steady_ok = steady_ok && yworld_snapshot_ring_restore(ring, t - 2ULL);
        }
    }
    memory_system_lock(false);
    ymemory_heap_stats(&ha);
    expect_to_be_true(steady_ok);
    expect_should_be(hb.total_allocations, ha.total_allocations);

    // Test EXCLUDE and CUSTOM post-restore policy.
    yworld_add(world, ents[0], gpu_id, &(SNAP_RAW_HANDLE){.gpu_handle = 0xAA});
    YWORLD_HASH ha1, ha2;
    expect_to_be_true(yworld_hash(world, ring, &ha1));
    ((SNAP_RAW_HANDLE*)yworld_get(world, ents[0], gpu_id))->gpu_handle = 0xBB;
    expect_to_be_true(yworld_hash(world, ring, &ha2));
    expect_should_be(ha1.total, ha2.total);

    s_post_restore_calls = 0U;
    expect_to_be_true(yworld_snapshot_ring_set_component_policy(ring, gpu_id, &(YWORLD_SNAP_COMP_POLICY){
        .mode = YWORLD_SNAP_COMP_CUSTOM,
        .on_post_restore = custom_post_restore,
    }));
    expect_to_be_true(yworld_snapshot_ring_save(ring, 100ULL, 0));
    expect_to_be_true(yworld_snapshot_ring_restore(ring, 100ULL));
    expect_should_be(1U, s_post_restore_calls);

    yworld_snapshot_ring_destroy(ring);
    yworld_destroy(world);
    return true;
}

// ============================================================================
// Test 5: Debug silent-mutation integrity detection
// ============================================================================

#if defined(_DEBUG) || YMEMORY_DEBUG
static u8 test_snapshot_debug_integrity_detects_silent_mutation(void) {
    YWORLD* world = yworld_create(0);
    const COMPONENT_ID unit_id = yworld_component_register(world, &COMPONENT_DESC_OF(SNAP_UNIT, .properties = YSTRUCT_OF(SNAP_UNIT)));
    const ENTITY_HANDLE e = yworld_spawn(world, (COMPONENT_VALUE[]){{unit_id, &(SNAP_UNIT){.health = 77.0f}}}, 1);

    // Grab raw mutable pointer BEFORE taking snapshot (simulating a user caching a stale pointer).
    SNAP_UNIT* stale = (SNAP_UNIT*)yworld_get(world, e, unit_id);
    expect_to_be_true(stale != 0);

    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 4U});
    expect_to_be_true(yworld_snapshot_ring_save(ring, 1ULL, 0));
    expect_to_be_true(yworld_snapshot_ring_verify_integrity(ring, 1ULL));

    // Corrupt through stale pointer (bypasses CoW detach!).
    stale->health = 999.0f;
    expect_to_be_false(yworld_snapshot_ring_verify_integrity(ring, 1ULL));
    expect_to_be_false(yworld_snapshot_ring_restore(ring, 1ULL));

    stale->health = 77.0f;
    yworld_snapshot_ring_destroy(ring);
    yworld_destroy(world);
    return true;
}
#endif

// ============================================================================
// Test 6: Run-each-tick-twice determinism checker (incl. intentional bugs)
// ============================================================================

typedef struct DET_TEST_CTX {
    COMPONENT_ID unit_id;
    COMPONENT_ID tag_id;
    ENTITY_HANDLE ents[64];
    u32 call_count;
    i32 bug_mode;  // 0=clean, 1=health, 2=nested mana, 3=rng, 4=spawn, 5=tag, 6=external, 7=worker_id
    u64 bug_tick;
    u64 ext_val;
} DET_TEST_CTX;

static b8 mock_ext_save(void* ud, void* buf, u64 cap, u64* out_size) {
    DET_TEST_CTX* c = ud;
    *out_size = sizeof(u64);
    if (!buf || cap < sizeof(u64)) return false;
    memcpy(buf, &c->ext_val, sizeof(u64));
    return true;
}

static b8 mock_ext_restore(void* ud, const void* buf, u64 size) {
    DET_TEST_CTX* c = ud;
    if (!buf || size != sizeof(u64)) return false;
    memcpy(&c->ext_val, buf, sizeof(u64));
    return true;
}

static void det_parallel_bug_cb(YQUERY_CHUNK* chunk, void* ud) {
    DET_TEST_CTX* c = ud;
    SNAP_UNIT* u = (SNAP_UNIT*)yquery_chunk_column_write(chunk, c->unit_id);
    for (u32 i = 0; i < chunk->count; ++i) {
        u[i].x += 1.0f;
        if (c->bug_mode == 7) {
            u[i].worker_id = chunk->worker_index;
        }
    }
}

static void det_test_step(YWORLD* world, u64 tick, void* ud) {
    DET_TEST_CTX* c = ud;
    ++c->call_count;
    const b8 is_second = (c->call_count & 1U) == 0U;

    YQUERY q = yquery_begin(world, &(YQUERY_DESC){.with = {c->unit_id}});
    while (yquery_next(&q)) {
        SNAP_UNIT* u = (SNAP_UNIT*)yquery_column(&q, c->unit_id);
        for (u32 i = 0; i < q.count; ++i) {
            u[i].x += ysim_sin((f32)tick * 0.1f + (f32)i * 0.05f);
        }
    }
    const u32 r = yworld_rand_u32(world);
    (void)r;

    if (c->bug_mode == 7) {
        YQUERY_PARALLEL_DESC pd = {0};
        pd.query.with[0] = c->unit_id;
        pd.writes[0] = c->unit_id;
        pd.grain = 1U;
        yworld_query_parallel(world, &pd, det_parallel_bug_cb, c);
    }

    if (tick == c->bug_tick && is_second) {
        if (c->bug_mode == 1) {
            ((SNAP_UNIT*)yworld_get(world, c->ents[5], c->unit_id))->health -= 1.0f;
        } else if (c->bug_mode == 2) {
            ((SNAP_UNIT*)yworld_get(world, c->ents[3], c->unit_id))->stats.mana += 42;
        } else if (c->bug_mode == 3) {
            (void)yworld_rand_u32(world);
        } else if (c->bug_mode == 4) {
            yworld_spawn(world, (COMPONENT_VALUE[]){{c->unit_id, 0}}, 1);
        } else if (c->bug_mode == 5) {
            yworld_add(world, c->ents[2], c->tag_id, 0);
        } else if (c->bug_mode == 6) {
            c->ext_val += 99ULL;
        }
    }
}

static u8 test_det_checker_reports_exact_property(void) {
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.chunk_size = 1024U, .rng_seed = 99ULL});
    const COMPONENT_ID unit_id = yworld_component_register(world, &COMPONENT_DESC_OF(SNAP_UNIT, .properties = YSTRUCT_OF(SNAP_UNIT)));
    const COMPONENT_ID tag_id = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SnapDetTag));

    DET_TEST_CTX ctx = {.unit_id = unit_id, .tag_id = tag_id, .bug_tick = 7ULL, .ext_val = 123ULL};
    for (u32 i = 0; i < 64; ++i) {
        ctx.ents[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{unit_id, &(SNAP_UNIT){.health = 100.0f, .stats = {.mana = (i32)i}}}}, 1);
    }

    YWORLD_DET_CHECKER* checker = yworld_det_checker_create(world, &(YWORLD_DET_CHECK_CONFIG){.enabled = true});
    expect_to_be_true(checker != 0);
    expect_to_be_true(yworld_det_checker_add_hook(checker, &(YWORLD_SNAPSHOT_HOOK){
        .name = "mock_script",
        .user_data = &ctx,
        .save = mock_ext_save,
        .restore = mock_ext_restore,
    }));

    YWORLD_DET_MISMATCH mm = {0};

    // 1. Clean run over 10 ticks.
    for (u64 t = 0; t < 10; ++t) {
        expect_to_be_true(yworld_det_checker_step(checker, t, det_test_step, &ctx, &mm));
        expect_to_be_false(mm.found);
    }

    // 2. Intentional bug on reflected property "health" at tick 7.
    ctx.bug_mode = 1;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_to_be_true(mm.found);
    expect_should_be(7ULL, mm.tick);
    expect_should_be(YWORLD_DET_DIFF_COMPONENT_PROPERTY, mm.kind);
    expect_to_be_true(entity_handle_equals(mm.entity, ctx.ents[5]));
    expect_to_be_true(strcmp(mm.component_name, "SNAP_UNIT") == 0);
    expect_to_be_true(strcmp(mm.property_path, "health") == 0);

    // 3. Intentional bug on nested struct property "stats.mana".
    ctx.bug_mode = 2;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_should_be(YWORLD_DET_DIFF_COMPONENT_PROPERTY, mm.kind);
    expect_to_be_true(entity_handle_equals(mm.entity, ctx.ents[3]));
    expect_to_be_true(strcmp(mm.property_path, "stats.mana") == 0);

    // 4. Intentional RNG divergence.
    ctx.bug_mode = 3;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_should_be(YWORLD_DET_DIFF_RNG, mm.kind);

    // 5. Intentional entity set divergence.
    ctx.bug_mode = 4;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_should_be(YWORLD_DET_DIFF_ENTITY_SET, mm.kind);

    // 6. Intentional sparse tag divergence.
    ctx.bug_mode = 5;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_should_be(YWORLD_DET_DIFF_SPARSE_TAG, mm.kind);
    expect_to_be_true(entity_handle_equals(mm.entity, ctx.ents[2]));

    // 7. Intentional external hook divergence.
    ctx.bug_mode = 6;
    ctx.call_count = 0U;
    expect_to_be_false(yworld_det_checker_step(checker, 7ULL, det_test_step, &ctx, &mm));
    expect_should_be(YWORLD_DET_DIFF_EXTERNAL, mm.kind);
    expect_to_be_true(strcmp(mm.external_name, "mock_script") == 0);

    yworld_det_checker_destroy(checker);
    yworld_destroy(world);
    return true;
}

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
static u8 test_det_checker_catches_thread_count_bug(void) {
    JOB_SYSTEM_CONFIG jcfg = {.frame_worker_count = 4U, .io_worker_count = 1U};
    u64 jsize = 0ULL;
    expect_to_be_true(job_system_init(&jsize, 0, &jcfg));
    void* jstate = yallocate_aligned(jsize, 64, MEMORY_TAG_JOB);
    expect_to_be_true(job_system_init(&jsize, jstate, &jcfg));

    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.chunk_size = 512U, .rng_seed = 123ULL});
    const COMPONENT_ID unit_id = yworld_component_register(world, &COMPONENT_DESC_OF(SNAP_UNIT, .properties = YSTRUCT_OF(SNAP_UNIT)));

    DET_TEST_CTX ctx = {.unit_id = unit_id, .bug_mode = 7};
    for (u32 i = 0; i < 256; ++i) {
        yworld_spawn(world, (COMPONENT_VALUE[]){{unit_id, &(SNAP_UNIT){.worker_id = 0U}}}, 1);
    }

    YWORLD_DET_CHECKER* checker = yworld_det_checker_create(world, &(YWORLD_DET_CHECK_CONFIG){
        .enabled = true,
        .alternate_single_threaded = true,
    });
    expect_to_be_true(checker != 0);

    // Run until worker threads pick up a chunk (worker_index > 0) vs forced single-threaded (worker_index == 0).
    YWORLD_DET_MISMATCH mm = {0};
    b8 caught = false;
    for (u64 t = 0; t < 20 && !caught; ++t) {
        if (!yworld_det_checker_step(checker, t, det_test_step, &ctx, &mm)) {
            caught = true;
        }
    }
    expect_to_be_true(caught);
    expect_should_be(YWORLD_DET_DIFF_COMPONENT_PROPERTY, mm.kind);
    expect_to_be_true(strcmp(mm.property_path, "worker_id") == 0);

    yworld_det_checker_destroy(checker);
    yworld_destroy(world);
    job_system_shutdown(jstate);
    yfree(jstate);
    return true;
}
#endif

void yworld_snapshot_register_tests(void) {
    test_manager_register_test(test_ysim_math_accuracy_and_edges, "SimMath: accuracy, edge cases, canonical NaN");
    test_manager_register_test(test_yworld_rng_snapshot, "WorldSnapshot: per-world PCG32 RNG save/restore");
#if defined(_DEBUG) || YMEMORY_DEBUG
    test_manager_register_test(test_forbidden_calls_guard, "SimMath: Debug forbidden-call guard");
    test_manager_register_test(test_snapshot_debug_integrity_detects_silent_mutation, "WorldSnapshot: Debug integrity detects silent mutation");
#endif
    test_manager_register_test(test_cow_snapshot_sharing_and_zero_allocs, "WorldSnapshot: CoW sharing, repeated restore, zero allocs");
    test_manager_register_test(test_det_checker_reports_exact_property, "DetChecker: reports exact tick/entity/component/property");
#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
    test_manager_register_test(test_det_checker_catches_thread_count_bug, "DetChecker: catches thread-count dependence (NT vs 1T)");
#endif
}
