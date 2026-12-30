// Cross-architecture determinism hash probe (x86_64 vs ARM64 vs WebAssembly).
// Exercises every ysim_math function, YSIM_RNG, and a multi-tick YWORLD simulation
// with snapshot/restore/replay. Compiled standalone with -DYMEMORY_NO_THREADS -ffp-contract=off.

#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ysim_math.h>
#include <scene/yworld.h>
#include <scene/yworld_snapshot.h>
#include <stdio.h>
#include <string.h>

static u64 fnv_bytes(u64 h, const void* data, u64 n) {
    const u8* p = (const u8*)data;
    for (u64 i = 0; i < n; ++i) {
        h ^= (u64)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static u64 fnv_f32(u64 h, f32 x) {
    u32 u;
    memcpy(&u, &x, sizeof(u));
    return fnv_bytes(h, &u, 4);
}

static u64 fnv_u32(u64 h, u32 x) {
    return fnv_bytes(h, &x, 4);
}

typedef struct PROBE_BODY {
    f32 x, y, z;
    f32 vx, vy, vz;
    f32 angle;
} PROBE_BODY;

#define PROBE_BODY_DEFAULT ((PROBE_BODY){0})
YPROPERTY_STRUCT(PROBE_BODY, PROBE_BODY_DEFAULT,
    YPROPERTY_F32(PROBE_BODY, x, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, y, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, z, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, vx, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, vy, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, vz, YPROP_ALL),
    YPROPERTY_F32(PROBE_BODY, angle, YPROP_ALL));

static void step_sim(YWORLD* world, COMPONENT_ID body_id, u64 tick) {
    const f32 dt = 1.0f / 60.0f;
    YQUERY q = yquery_begin(world, &(YQUERY_DESC){.with = {body_id}});
    while (yquery_next(&q)) {
        PROBE_BODY* b = (PROBE_BODY*)yquery_column(&q, body_id);
        for (u32 i = 0; i < q.count; ++i) {
            const f32 t = (f32)tick * dt + (f32)i * 0.13f;
            f32 s = 0.0f, c = 1.0f;
            ysim_sincos(t + b[i].angle, &s, &c);
            b[i].vx += c * dt * 2.0f;
            b[i].vy += s * dt * 1.5f;
            b[i].vz += ysim_atan2(s, c) * dt * 0.5f;
            b[i].x += b[i].vx * dt;
            b[i].y += b[i].vy * dt;
            b[i].z += b[i].vz * dt;
            b[i].angle = ysim_fmod(b[i].angle + dt * 0.7f, 6.2831853f);
        }
    }
    const f32 kick = ysim_sqrt(ysim_abs(ysim_sin((f32)tick * 0.37f))) + yworld_rand_f32(world) * 0.01f;
    (void)kick;
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;

    // 1. Math hash across all ysim_math functions.
    u64 math_h = 14695981039346656037ULL;
    const f32 inputs[] = {
        0.0f, -0.0f, 1e-6f, 0.123456f, 0.5f, 0.78539816f, 1.0f, 1.57079633f,
        2.7182818f, 3.14159265f, -1.2345f, -10.5f, 100.25f, 1e6f, -1e6f, 1e18f,
    };
    for (u32 i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i) {
        const f32 x = inputs[i];
        f32 s = 0.0f, c = 0.0f;
        ysim_sincos(x, &s, &c);
        math_h = fnv_f32(math_h, ysim_abs(x));
        math_h = fnv_f32(math_h, ysim_floor(x));
        math_h = fnv_f32(math_h, ysim_ceil(x));
        math_h = fnv_f32(math_h, ysim_trunc(x));
        math_h = fnv_f32(math_h, ysim_round(x));
        math_h = fnv_f32(math_h, ysim_fmod(x, 1.7f));
        math_h = fnv_f32(math_h, ysim_sqrt(ysim_abs(x)));
        math_h = fnv_f32(math_h, s);
        math_h = fnv_f32(math_h, c);
        math_h = fnv_f32(math_h, ysim_tan(x));
        math_h = fnv_f32(math_h, ysim_atan(x));
        math_h = fnv_f32(math_h, ysim_atan2(x, 1.25f));
        if (x >= -1.0f && x <= 1.0f) {
            math_h = fnv_f32(math_h, ysim_asin(x));
            math_h = fnv_f32(math_h, ysim_acos(x));
        }
        if (x >= -20.0f && x <= 20.0f) {
            math_h = fnv_f32(math_h, ysim_exp2(x));
            math_h = fnv_f32(math_h, ysim_exp(x));
        }
        if (x > 0.0f) {
            math_h = fnv_f32(math_h, ysim_log2(x));
            math_h = fnv_f32(math_h, ysim_log(x));
            math_h = fnv_f32(math_h, ysim_pow(x, 0.37f));
        }
    }
    const Vector3 vn = ysim_vec3_normalize((Vector3){{{3.0f, 4.0f, 5.0f}}});
    math_h = fnv_f32(math_h, vn.x);
    math_h = fnv_f32(math_h, vn.y);
    math_h = fnv_f32(math_h, vn.z);
    const Quaternion q0 = ysim_quat_from_axis_angle((Vector3){{{1.0f, 2.0f, 3.0f}}}, 0.7f);
    const Quaternion q1 = ysim_quat_from_axis_angle((Vector3){{{-2.0f, 1.0f, 0.5f}}}, 2.1f);
    const Quaternion qs = ysim_quat_slerp(q0, q1, 0.42f);
    math_h = fnv_f32(math_h, qs.x);
    math_h = fnv_f32(math_h, qs.y);
    math_h = fnv_f32(math_h, qs.z);
    math_h = fnv_f32(math_h, qs.w);

    // 2. RNG hash.
    YSIM_RNG rng;
    ysim_rng_seed(&rng, 0x123456789ABCDEF0ULL, 7ULL);
    u64 rng_h = 14695981039346656037ULL;
    for (u32 i = 0; i < 64; ++i) {
        rng_h = fnv_u32(rng_h, ysim_rng_u32(&rng));
        rng_h = fnv_f32(rng_h, ysim_rng_f32(&rng));
        const Vector3 rv = ysim_rng_unit_vec3(&rng);
        rng_h = fnv_f32(rng_h, rv.x);
        rng_h = fnv_f32(rng_h, rv.y);
        rng_h = fnv_f32(rng_h, rv.z);
    }

    // 3. YWORLD simulation with snapshot/restore/replay.
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.rng_seed = 0xCAFEBABEULL});
    const COMPONENT_ID body_id = yworld_component_register(world, &COMPONENT_DESC_OF(PROBE_BODY, .properties = YSTRUCT_OF(PROBE_BODY)));
    for (u32 i = 0; i < 64; ++i) {
        PROBE_BODY init = {.x = (f32)i * 0.5f, .y = yworld_rand_range_f32(world, -2.0f, 2.0f), .angle = yworld_rand_f32(world) * 3.0f};
        yworld_spawn(world, (COMPONENT_VALUE[]){{body_id, &init}}, 1);
    }
    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 4U});
    for (u64 t = 0; t < 20; ++t) step_sim(world, body_id, t);
    yworld_snapshot_ring_save(ring, 20ULL, 0);
    for (u64 t = 20; t < 60; ++t) step_sim(world, body_id, t);
    YWORLD_HASH h1;
    yworld_hash(world, ring, &h1);

    yworld_snapshot_ring_restore(ring, 20ULL);
    for (u64 t = 20; t < 60; ++t) step_sim(world, body_id, t);
    YWORLD_HASH h2;
    yworld_hash(world, ring, &h2);
    const int replay_ok = (h1.total == h2.total) ? 1 : 0;

    u64 combined = 14695981039346656037ULL;
    combined = fnv_bytes(combined, &math_h, 8);
    combined = fnv_bytes(combined, &rng_h, 8);
    combined = fnv_bytes(combined, &h1.total, 8);

    printf("math_hash=%016llx rng_hash=%016llx world_hash=%016llx combined_hash=%016llx replay_ok=%d\n",
           (unsigned long long)math_h,
           (unsigned long long)rng_h,
           (unsigned long long)h1.total,
           (unsigned long long)combined,
           replay_ok);

    yworld_snapshot_ring_destroy(ring);
    yworld_destroy(world);
    yname_system_shutdown();
    memory_system_shutdown(0);
    return replay_ok ? 0 : 1;
}
