// Benchmark: 10,000-entity CoW YWORLD_SNAPSHOT_RING (0%, 1% clustered, 1% scattered, 10%, 100% dirty).

#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ysim_math.h>
#include <platform/platform.h>
#include <scene/yecs.h>
#include <scene/yworld.h>
#include <scene/yworld_snapshot.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BENCH_ENTITIES 10000U
#define BENCH_RING_SLOTS 64U
#define BENCH_ITERS 64U

typedef struct BENCH_STATE {
    f32 px, py, pz;
    f32 vx, vy, vz;
    f32 hp;
    u32 flags;
} BENCH_STATE;

static int cmp_f64(const void* a, const void* b) {
    const f64 da = *(const f64*)a;
    const f64 db = *(const f64*)b;
    return (da > db) - (da < db);
}

static void run_case(const char* label, u32 dirty_pct, b8 scattered) {
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.rng_seed = 42ULL});
    const COMPONENT_ID comp = yworld_component_register(world, &COMPONENT_DESC_OF(BENCH_STATE));
    ENTITY_HANDLE* ents = yallocate(sizeof(ENTITY_HANDLE) * BENCH_ENTITIES, MEMORY_TAG_ARRAY);

    for (u32 i = 0; i < BENCH_ENTITIES; ++i) {
        BENCH_STATE s = {.px = (f32)i, .py = 1.0f, .pz = 2.0f, .vx = 0.5f, .hp = 100.0f};
        ents[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{comp, &s}}, 1);
    }

    YWORLD_STATS ws;
    yworld_stats(world, &ws);

    // Prewarm generously so steady-state ring wrap-around performs 0 heap allocations.
    const u32 prewarm = ws.chunk_count * BENCH_RING_SLOTS + 64U;
    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){
        .slot_count = BENCH_RING_SLOTS,
        .prewarm_chunks = prewarm,
    });

    // Warm up the entire ring + blob pool + seen_chunks hash set before locking the heap.
    YWORLD_SNAPSHOT_STATS last_stats = {0};
    for (u32 t = 0; t < BENCH_RING_SLOTS; ++t) {
        yworld_snapshot_ring_save(ring, t, (t + 1U == BENCH_RING_SLOTS) ? &last_stats : 0);
        if (t > 0U && (t & 1U)) yworld_snapshot_ring_restore(ring, t);
    }
    // Also warm up slot_version churn so every ring slot can hold its own distinct slots_blob.
    for (u32 t = BENCH_RING_SLOTS; t < BENCH_RING_SLOTS * 2U; ++t) {
        yworld_snapshot_ring_save(ring, t, (t + 1U == BENCH_RING_SLOTS * 2U) ? &last_stats : 0);
        yworld_snapshot_ring_restore(ring, t);
    }

    const u32 mutate_count = (BENCH_ENTITIES * dirty_pct) / 100U;
    const u32 stride = (mutate_count && scattered) ? (BENCH_ENTITIES / mutate_count) : 1U;

    f64 save_us[BENCH_ITERS];
    f64 restore_us[BENCH_ITERS];
    f64 hash_us[BENCH_ITERS];

    MEMORY_HEAP_STATS hb, ha;
    ymemory_heap_stats(&hb);
    memory_system_lock(true);

    b8 ok = true;
    for (u32 i = 0; i < BENCH_ITERS && ok; ++i) {
        const u64 tick = BENCH_RING_SLOTS * 2U + i;
        if (mutate_count) {
            for (u32 k = 0; k < mutate_count; ++k) {
                const u32 idx = scattered ? ((k * stride + i) % BENCH_ENTITIES) : (k % BENCH_ENTITIES);
                BENCH_STATE* s = (BENCH_STATE*)yworld_get(world, ents[idx], comp);
                if (!s) { ok = false; break; }
                s->px += 0.1f;
                s->flags = i;
            }
            if (!ok) break;
        }

        const f64 t0 = platform_get_absolute_time();
        ok = ok && yworld_snapshot_ring_save(ring, tick, (i + 1U == BENCH_ITERS) ? &last_stats : 0);
        const f64 t1 = platform_get_absolute_time();
        save_us[i] = (t1 - t0) * 1e6;

        const f64 t2 = platform_get_absolute_time();
        ok = ok && yworld_snapshot_ring_restore(ring, tick);
        const f64 t3 = platform_get_absolute_time();
        restore_us[i] = (t3 - t2) * 1e6;

        YWORLD_HASH h;
        const f64 t4 = platform_get_absolute_time();
        yworld_hash(world, ring, &h);
        const f64 t5 = platform_get_absolute_time();
        hash_us[i] = (t5 - t4) * 1e6;
    }

    memory_system_lock(false);
    ymemory_heap_stats(&ha);

    qsort(save_us, BENCH_ITERS, sizeof(f64), cmp_f64);
    qsort(restore_us, BENCH_ITERS, sizeof(f64), cmp_f64);
    qsort(hash_us, BENCH_ITERS, sizeof(f64), cmp_f64);

    const u64 allocs = ha.total_allocations - hb.total_allocations;
    printf("%-16s | chunks %2u/%2u dirty | delta %7.1f KiB | ring %6.2f MiB | save %6.1f/%6.1f us | restore %5.1f us | hash %6.1f us | allocs=%llu ok=%d\n",
           label, last_stats.dirty_chunks, last_stats.total_chunks,
           (f64)(last_stats.chunk_delta_bytes + last_stats.meta_delta_bytes) / 1024.0,
           (f64)last_stats.ring_bytes / (1024.0 * 1024.0),
           save_us[BENCH_ITERS / 2], save_us[(BENCH_ITERS * 99) / 100],
           restore_us[BENCH_ITERS / 2], hash_us[BENCH_ITERS / 2],
           (unsigned long long)allocs, (int)ok);

    yworld_snapshot_ring_destroy(ring);
    yfree(ents);
    yworld_destroy(world);
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    printf("=== CoW YWORLD_SNAPSHOT_RING Benchmark (10,000 entities, 64-slot ring, ReleaseFast) ===\n");
    run_case("0% dirty", 0U, false);
    run_case("1% clustered", 1U, false);
    run_case("1% scattered", 1U, true);
    run_case("10% clustered", 10U, false);
    run_case("10% scattered", 10U, true);
    run_case("100% dirty", 100U, false);
    yname_system_shutdown();
    memory_system_shutdown(0);
    return 0;
}
