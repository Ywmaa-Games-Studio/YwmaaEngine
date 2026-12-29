// Physics Step 7 benchmark: 512-box stack throughput, snapshot save/restore/hash latency & size,
// and 100 parallel headless RL/robotics worlds resetting rapidly on job_system.

#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <physics/yphysics.h>
#include <physics_jolt_plugin_main.h>
#include <platform/platform.h>
#include <systems/job_system.h>

#include <stdio.h>
#include <stdlib.h>

#define STEP_DT (1.0f / 60.0f)
#define WORLD_COUNT 100U
#define RL_EPISODES 50U
#define RL_STEPS_PER_EPISODE 60U
#define RL_WARMUP_STEPS 10U

static int cmp_f64(const void* a, const void* b) {
    const f64 da = *(const f64*)a;
    const f64 db = *(const f64*)b;
    return (da > db) - (da < db);
}

static f64 median_f64(f64* values, u32 count) {
    qsort(values, count, sizeof(f64), cmp_f64);
    if (count & 1U) return values[count / 2];
    return 0.5 * (values[count / 2 - 1] + values[count / 2]);
}

static f64 mean_f64(const f64* values, u32 count) {
    f64 sum = 0.0;
    for (u32 i = 0; i < count; ++i) sum += values[i];
    return sum / (f64)count;
}

static void* jobs_start(u8 frame_workers, u8 io_workers) {
    JOB_SYSTEM_CONFIG config = {
        .max_job_thread_count = (u8)(frame_workers + io_workers),
        .frame_worker_count = frame_workers,
        .io_worker_count = io_workers,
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

static void jobs_stop(void* state) {
    if (!state) return;
    job_system_shutdown(state);
    yfree(state);
}

static b8 build_box_stacks_world(u32 box_count, b8 single_threaded, YPHYSICS_WORLD* out_world) {
    const u32 max_bodies = box_count + 16U;
    YPHYSICS_WORLD_CONFIG cfg = {
        .max_bodies = max_bodies,
        .max_shapes = 16U,
        .max_body_pairs = max_bodies * 8U,
        .max_contact_constraints = max_bodies * 4U,
        .single_threaded = single_threaded,
    };
    if (!yphysics_world_create(&cfg, out_world)) return false;

    const YPHYS_SHAPE_DESC floor_desc = {
        .type = YPHYS_SHAPE_TYPE_BOX,
        .half_extents = {.x = 100.0f, .y = 1.0f, .z = 100.0f},
    };
    YPHYS_SHAPE_HANDLE floor_shape = {0};
    YPHYS_BODY_HANDLE floor_body = {0};
    if (!yphysics_shape_create(*out_world, &floor_desc, &floor_shape)) return false;
    const YPHYS_BODY_DESC floor_body_desc = {
        .type = YPHYS_BODY_TYPE_STATIC,
        .shape = floor_shape,
        .position = {.x = 0.0f, .y = -1.0f, .z = 0.0f},
        .friction = 0.6f,
    };
    if (!yphysics_body_create(*out_world, &floor_body_desc, &floor_body)) return false;
    yphysics_shape_destroy(*out_world, floor_shape);

    const YPHYS_SHAPE_DESC box_desc = {
        .type = YPHYS_SHAPE_TYPE_BOX,
        .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f},
    };
    YPHYS_SHAPE_HANDLE box_shape = {0};
    if (!yphysics_shape_create(*out_world, &box_desc, &box_shape)) return false;

    const u32 stack_height = 4U;
    const u32 stacks = (box_count + stack_height - 1U) / stack_height;
    u32 side = 1U;
    while (side * side < stacks) ++side;

    u32 placed = 0;
    for (u32 s = 0; s < stacks && placed < box_count; ++s) {
        const f32 gx = (f32)(s % side) * 1.5f - (f32)side * 0.75f;
        const f32 gz = (f32)(s / side) * 1.5f - (f32)side * 0.75f;
        for (u32 h = 0; h < stack_height && placed < box_count; ++h) {
            const YPHYS_BODY_DESC bdesc = {
                .type = YPHYS_BODY_TYPE_DYNAMIC,
                .shape = box_shape,
                .position = {.x = gx, .y = 0.55f + (f32)h * 1.02f, .z = gz},
                .friction = 0.5f,
                .never_sleeps = true,
                .user_data = (u64)placed + 1U,
            };
            YPHYS_BODY_HANDLE bh = {0};
            if (!yphysics_body_create(*out_world, &bdesc, &bh)) return false;
            ++placed;
        }
    }
    yphysics_shape_destroy(*out_world, box_shape);
    return true;
}

static b8 bench_512_boxes(b8 single_threaded, const char* label) {
    YPHYSICS_WORLD world = {0};
    if (!build_box_stacks_world(512U, single_threaded, &world)) {
        printf("ERROR: failed to create 512-box world (%s)\n", label);
        return false;
    }

    const u32 step_count = 60U;
    f64 times_ms[60];
    for (u32 i = 0; i < step_count; ++i) {
        const f64 t0 = platform_get_absolute_time();
        const u32 flags = yphysics_world_step(world, STEP_DT, 1U);
        const f64 t1 = platform_get_absolute_time();
        if (flags != YPHYSICS_STEP_OK) {
            printf("ERROR: 512-box step %u failed flags=%u\n", i, flags);
            yphysics_world_destroy(world);
            return false;
        }
        times_ms[i] = (t1 - t0) * 1000.0;
    }

    u64 hash = 0;
    yphysics_world_snapshot_hash(world, &hash);
    YPHYSICS_WORLD_STATS stats = {0};
    yphysics_world_stats(world, &stats);
    const f64 mean_ms = mean_f64(times_ms, step_count);
    const f64 med_ms = median_f64(times_ms, step_count);
    printf("  512 boxes (%-14s): median = %.4f ms/step, mean = %.4f ms/step, overflow = %u, hash = 0x%016llx\n",
           label, med_ms, mean_ms, stats.scratch_overflow_count, (unsigned long long)hash);

    yphysics_world_destroy(world);
    return stats.scratch_overflow_count == 0;
}

static b8 bench_snapshots(void) {
    const u32 counts[3] = {16U, 128U, 512U};
    const u32 iters = 200U;
    f64 times_us[200];

    printf("\n[Snapshot Save / Restore / Hash Latency & Size]\n");
    for (u32 ci = 0; ci < 3; ++ci) {
        const u32 box_count = counts[ci];
        YPHYSICS_WORLD world = {0};
        if (!build_box_stacks_world(box_count, true, &world)) return false;

        for (u32 s = 0; s < 20U; ++s) {
            if (yphysics_world_step(world, STEP_DT, 1U) != YPHYSICS_STEP_OK) {
                yphysics_world_destroy(world);
                return false;
            }
        }

        u64 snap_size = 0;
        if (!yphysics_world_snapshot_save(world, 0, 0, &snap_size) || snap_size == 0) {
            yphysics_world_destroy(world);
            return false;
        }
        u8* buffer = yallocate_aligned(snap_size, 16, MEMORY_TAG_PHYSICS);
        if (!buffer) {
            yphysics_world_destroy(world);
            return false;
        }

        // Warmup.
        u64 written = 0;
        u64 hash = 0;
        if (!yphysics_world_snapshot_save(world, buffer, snap_size, &written) || written != snap_size) {
            yfree(buffer);
            yphysics_world_destroy(world);
            return false;
        }
        if (!yphysics_world_snapshot_restore(world, buffer, written)) {
            yfree(buffer);
            yphysics_world_destroy(world);
            return false;
        }
        if (!yphysics_world_snapshot_hash(world, &hash)) {
            yfree(buffer);
            yphysics_world_destroy(world);
            return false;
        }

        for (u32 i = 0; i < iters; ++i) {
            const f64 t0 = platform_get_absolute_time();
            yphysics_world_snapshot_save(world, buffer, snap_size, &written);
            times_us[i] = (platform_get_absolute_time() - t0) * 1e6;
        }
        const f64 save_med = median_f64(times_us, iters);

        for (u32 i = 0; i < iters; ++i) {
            const f64 t0 = platform_get_absolute_time();
            yphysics_world_snapshot_restore(world, buffer, written);
            times_us[i] = (platform_get_absolute_time() - t0) * 1e6;
        }
        const f64 restore_med = median_f64(times_us, iters);

        for (u32 i = 0; i < iters; ++i) {
            const f64 t0 = platform_get_absolute_time();
            yphysics_world_snapshot_hash(world, &hash);
            times_us[i] = (platform_get_absolute_time() - t0) * 1e6;
        }
        const f64 hash_med = median_f64(times_us, iters);

        YPHYSICS_WORLD_STATS stats = {0};
        yphysics_world_stats(world, &stats);
        printf("  %3u dynamic boxes: %6llu B (%.1f B/body) | save = %6.2f us | restore = %6.2f us | hash = %6.2f us | overflow = %u\n",
               box_count,
               (unsigned long long)snap_size,
               (f64)snap_size / (f64)stats.body_count,
               save_med,
               restore_med,
               hash_med,
               stats.scratch_overflow_count);

        yfree(buffer);
        yphysics_world_destroy(world);
        if (stats.scratch_overflow_count != 0) return false;
    }
    return true;
}

typedef struct RL_WORLD {
    YPHYSICS_WORLD world;
    YPHYS_CHARACTER_HANDLE character;
    u8* snapshot;
    u64 snapshot_size;
    u64 final_hash;
    u32 overflow_count;
    b8 ok;
} RL_WORLD;

typedef struct RL_BATCH_CTX {
    RL_WORLD* worlds;
} RL_BATCH_CTX;

static void rl_episode_job(u32 start, u32 end, void* context, u32 worker_index) {
    (void)worker_index;
    RL_BATCH_CTX* ctx = (RL_BATCH_CTX*)context;
    const YPHYS_CHARACTER_MOVE move = {
        .velocity = {.x = 1.5f, .y = 0.0f, .z = 0.5f},
        .gravity = {.x = 0.0f, .y = -9.81f, .z = 0.0f},
    };
    for (u32 wi = start; wi < end; ++wi) {
        RL_WORLD* rw = &ctx->worlds[wi];
        b8 ok = true;
        for (u32 ep = 0; ep < RL_EPISODES && ok; ++ep) {
            ok = yphysics_world_snapshot_restore(rw->world, rw->snapshot, rw->snapshot_size);
            for (u32 step = 0; step < RL_STEPS_PER_EPISODE && ok; ++step) {
                YPHYS_CHARACTER_MOVE m = move;
                if (step == 15U) m.velocity.y = 4.5f;
                ok = yphysics_character_move(rw->world, rw->character, &m, STEP_DT, 0);
                if (ok) ok = (yphysics_world_step(rw->world, STEP_DT, 1U) == YPHYSICS_STEP_OK);
            }
        }
        YPHYSICS_WORLD_STATS stats = {0};
        yphysics_world_stats(rw->world, &stats);
        rw->overflow_count = stats.scratch_overflow_count;
        if (ok) ok = yphysics_world_snapshot_hash(rw->world, &rw->final_hash);
        rw->ok = ok;
    }
}

static b8 bench_100_worlds(void) {
    printf("\n[100 Parallel Headless Worlds (RL/Robotics Reset Benchmark)]\n");
    RL_WORLD* worlds = yallocate(sizeof(RL_WORLD) * WORLD_COUNT, MEMORY_TAG_PHYSICS);
    if (!worlds) return false;
    yzero_memory(worlds, sizeof(RL_WORLD) * WORLD_COUNT);

    u64 total_snap_bytes = 0;
    b8 ok = true;
    for (u32 wi = 0; wi < WORLD_COUNT && ok; ++wi) {
        YPHYSICS_WORLD_CONFIG cfg = {
            .max_bodies = 64U,
            .max_shapes = 16U,
            .max_body_pairs = 256U,
            .max_contact_constraints = 128U,
            .single_threaded = true,
        };
        if (!yphysics_world_create(&cfg, &worlds[wi].world)) {
            ok = false;
            break;
        }
        const YPHYSICS_WORLD w = worlds[wi].world;

        const YPHYS_SHAPE_DESC floor_desc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 20.0f, .y = 1.0f, .z = 20.0f}};
        const YPHYS_SHAPE_DESC box_desc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {.x = 0.5f, .y = 0.5f, .z = 0.5f}};
        YPHYS_SHAPE_HANDLE floor_shape = {0}, box_shape = {0};
        YPHYS_BODY_HANDLE floor_body = {0};
        ok = yphysics_shape_create(w, &floor_desc, &floor_shape) &&
             yphysics_shape_create(w, &box_desc, &box_shape) &&
             yphysics_body_create(w, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = floor_shape, .position = {.y = -1.0f}, .friction = 0.6f}, &floor_body);
        yphysics_shape_destroy(w, floor_shape);

        for (u32 x = 0; x < 4U && ok; ++x) {
            for (u32 y = 0; y < 4U && ok; ++y) {
                YPHYS_BODY_HANDLE bh = {0};
                ok = yphysics_body_create(w, &(YPHYS_BODY_DESC){
                    .type = YPHYS_BODY_TYPE_DYNAMIC,
                    .shape = box_shape,
                    .position = {.x = (f32)x * 1.15f + 2.0f, .y = 0.55f + (f32)y * 1.02f, .z = 0.0f},
                    .friction = 0.5f,
                    .user_data = (u64)(x * 4U + y + 1U),
                }, &bh);
            }
        }
        yphysics_shape_destroy(w, box_shape);

        const YPHYS_CHARACTER_DESC cdesc = {
            .position = {.x = -1.0f, .y = 0.0f, .z = 0.0f},
            .height = 1.8f,
            .radius = 0.35f,
            .slope_limit = 0.78f,
            .step_height = 0.35f,
            .mass = 70.0f,
            .push_force = 250.0f,
            .is_solid = true,
            .user_data = 1000U,
        };
        if (ok) ok = yphysics_character_create(w, &cdesc, &worlds[wi].character);

        const YPHYS_CHARACTER_MOVE warm_move = {.velocity = {.x = 0.0f, .y = 0.0f, .z = 0.0f}, .gravity = {.x = 0.0f, .y = -9.81f, .z = 0.0f}};
        for (u32 s = 0; s < RL_WARMUP_STEPS && ok; ++s) {
            ok = yphysics_character_move(w, worlds[wi].character, &warm_move, STEP_DT, 0) &&
                 yphysics_world_step(w, STEP_DT, 1U) == YPHYSICS_STEP_OK;
        }

        u64 snap_size = 0;
        if (ok) ok = yphysics_world_snapshot_save(w, 0, 0, &snap_size) && snap_size > 0;
        if (ok) {
            worlds[wi].snapshot = yallocate_aligned(snap_size, 16, MEMORY_TAG_PHYSICS);
            ok = worlds[wi].snapshot != 0;
        }
        if (ok) {
            u64 written = 0;
            ok = yphysics_world_snapshot_save(w, worlds[wi].snapshot, snap_size, &written) && written == snap_size;
            worlds[wi].snapshot_size = written;
            total_snap_bytes += written;
        }
    }

    if (ok) {
        RL_BATCH_CTX ctx = {.worlds = worlds};
        const f64 t0 = platform_get_absolute_time();
        job_parallel_for(WORLD_COUNT, 1U, rl_episode_job, &ctx, YJOB_OWNER_NONE);
        const f64 elapsed_ms = (platform_get_absolute_time() - t0) * 1000.0;

        u32 total_overflow = 0;
        const u64 ref_hash = worlds[0].final_hash;
        b8 hashes_match = true;
        for (u32 wi = 0; wi < WORLD_COUNT; ++wi) {
            if (!worlds[wi].ok) ok = false;
            total_overflow += worlds[wi].overflow_count;
            if (worlds[wi].final_hash != ref_hash) hashes_match = false;
        }

        const f64 total_steps = (f64)WORLD_COUNT * (f64)RL_EPISODES * (f64)RL_STEPS_PER_EPISODE;
        const f64 total_resets = (f64)WORLD_COUNT * (f64)RL_EPISODES;
        const f64 elapsed_s = elapsed_ms / 1000.0;
        const u64 peak_phys = ymemory_get_tag_peak(MEMORY_TAG_PHYSICS);

        printf("  workers = %u, worlds = %u, episodes = %u, steps/ep = %u\n",
               job_system_worker_count(), WORLD_COUNT, RL_EPISODES, RL_STEPS_PER_EPISODE);
        printf("  wall = %.2f ms | %.0f world-steps/s (%.2f us/step) | %.0f resets/s (%.2f us/reset)\n",
               elapsed_ms, total_steps / elapsed_s, (elapsed_ms * 1000.0) / total_steps,
               total_resets / elapsed_s, (elapsed_ms * 1000.0) / total_resets);
        printf("  snapshot = %llu B/world (%.1f KiB total) | peak MEMORY_TAG_PHYSICS = %.2f MiB\n",
               (unsigned long long)worlds[0].snapshot_size,
               (f64)total_snap_bytes / 1024.0,
               (f64)peak_phys / (1024.0 * 1024.0));
        printf("  overflow = %u | all 100 hashes equal = %s (0x%016llx)\n",
               total_overflow, hashes_match ? "YES" : "NO", (unsigned long long)ref_hash);

        if (total_overflow != 0 || !hashes_match) ok = false;
    }

    for (u32 wi = 0; wi < WORLD_COUNT; ++wi) {
        if (worlds[wi].snapshot) yfree(worlds[wi].snapshot);
        if (yphysics_world_is_valid(worlds[wi].world)) yphysics_world_destroy(worlds[wi].world);
    }
    yfree(worlds);
    return ok;
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    plugin_builtin_register("physics_jolt", physics_jolt_create);

    const i32 cpus = platform_get_processor_count();
    const u8 frame_workers = cpus > 2 ? (u8)(cpus - 1 > 8 ? 8 : cpus - 1) : 1U;
    void* jobs = jobs_start(frame_workers, 1U);
    if (!jobs) {
        memory_system_shutdown(0);
        return 1;
    }

    printf("=== Physics Step 7 Benchmark ===\n");
    printf("deterministic = %s | frame_workers = %u | cpus = %d\n\n",
           yphysics_is_deterministic() ? "ON (JPH_CROSS_PLATFORM_DETERMINISTIC)" : "OFF",
           job_system_worker_count(), cpus);

    printf("[512-Box Stack Throughput]\n");
    b8 ok = true;
    ok = bench_512_boxes(false, "multi-threaded") && ok;
    ok = bench_512_boxes(true, "single-thread") && ok;
    ok = bench_snapshots() && ok;
    ok = bench_100_worlds() && ok;

    jobs_stop(jobs);
    const u64 leaked = ymemory_get_tag_usage(MEMORY_TAG_PHYSICS);
    printf("\nfinal MEMORY_TAG_PHYSICS usage = %llu B\n", (unsigned long long)leaked);
    memory_system_shutdown(0);
    return (ok && leaked == 0) ? 0 : 1;
}

// The plugin is linked statically into the benchmark, so the loader never needs these.
b8 platform_dynamic_library_load(const char* name, DYNAMIC_LIBRARY* out_library) {
    (void)name;
    (void)out_library;
    return false;
}

b8 platform_dynamic_library_load_function(const char* name, DYNAMIC_LIBRARY* library) {
    (void)name;
    (void)library;
    return false;
}

b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY* library) {
    (void)library;
    return false;
}
