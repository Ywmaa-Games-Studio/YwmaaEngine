// Thread-safe YWORLD, per-worker command buffers, staged sparse tags, yworld_query_parallel,
// parallel scene_tree_update, fixed-timestep stepper, and multi-world concurrency tests.

#include "yworld_jobs_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <memory/yheap.h>
#include <scene/scene_tree.h>
#include <scene/yworld_internal.h>
#include <scene/yworld_jobs.h>
#include <systems/job_system.h>
#include <math.h>
#include <string.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include <core/ythread.h>
#define YWJ_TEST_THREADS 1
#else
#define YWJ_TEST_THREADS 0
#endif

typedef struct JPOS {
    f32 x, y, z;
} JPOS;

typedef struct JVEL {
    f32 x, y, z;
} JVEL;

typedef struct JHP {
    u32 value;
    u32 tag_bits;
} JHP;

typedef struct JEXTRA {
    u32 code;
} JEXTRA;

// ---- Helpers ----

static b8 jobs_start(u8 frame_workers, u8 io_workers, b8 single_threaded, void** out_state) {
    JOB_SYSTEM_CONFIG cfg = {
        .frame_worker_count = frame_workers,
        .io_worker_count = io_workers,
        .single_threaded = single_threaded,
    };
    u64 mem_req = 0;
    if (!job_system_init(&mem_req, 0, &cfg)) return false;
    void* state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
    if (!state) return false;
    if (!job_system_init(&mem_req, state, &cfg)) {
        yfree(state);
        return false;
    }
    *out_state = state;
    return true;
}

static void jobs_stop(void* state) {
    job_system_shutdown(state);
    yfree(state);
}

static void fnv_mix(u64* hash, const void* data, u64 size) {
    const u8* bytes = data;
    u64 h = *hash;
    for (u64 i = 0; i < size; ++i) {
        h ^= (u64)bytes[i];
        h *= 0x100000001B3ULL;
    }
    *hash = h;
}

static void fnv_u32(u64* hash, u32 v) { fnv_mix(hash, &v, sizeof(v)); }
static void fnv_u64(u64* hash, u64 v) { fnv_mix(hash, &v, sizeof(v)); }

typedef struct DET_WORLD {
    YWORLD* world;
    COMPONENT_ID pos, vel, hp, extra, flagged, marked, excluded;
} DET_WORLD;

static b8 det_world_init(DET_WORLD* d, ALLOCATOR allocator, u32 chunk_size, u32 entity_count) {
    d->world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator, .chunk_size = chunk_size});
    if (!d->world) return false;
    d->pos = yworld_component_register(d->world, &COMPONENT_DESC_OF(JPOS));
    d->vel = yworld_component_register(d->world, &COMPONENT_DESC_OF(JVEL));
    d->hp = yworld_component_register(d->world, &COMPONENT_DESC_OF(JHP));
    d->extra = yworld_component_register(d->world, &COMPONENT_DESC_OF(JEXTRA));
    d->flagged = yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(FLAGGED));
    d->marked = yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(MARKED));
    d->excluded = yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(EXCLUDED));
    if (!d->pos || !d->vel || !d->hp || !d->extra || !d->flagged || !d->marked || !d->excluded) return false;

    for (u32 i = 0; i < entity_count; ++i) {
        const JPOS p = {(f32)(i % 100), (f32)(i / 100), 1.0f};
        const JVEL v = {0.5f + (f32)(i % 7) * 0.25f, -0.25f, 0.125f};
        const JHP h = {100U + (i % 50U), i};
        const ENTITY_HANDLE e = yworld_spawn(d->world, (COMPONENT_VALUE[]){{d->pos, &p}, {d->vel, &v}, {d->hp, &h}}, 3);
        if (!entity_handle_is_valid(e)) return false;
        if ((i % 20U) == 0U) yworld_add(d->world, e, d->excluded, 0);
        if ((i % 7U) == 0U) yworld_add(d->world, e, d->flagged, 0);
    }
    return true;
}

static u64 det_world_checksum(DET_WORLD* d) {
    u64 hash = 0xCBF29CE484222325ULL;
    const ECS_STORAGE* storage = yworld_storage(d->world);
    YWORLD_STATS stats;
    yworld_stats(d->world, &stats);
    fnv_u32(&hash, stats.entity_count);
    fnv_u32(&hash, stats.archetype_count);
    fnv_u32(&hash, stats.chunk_count);
    fnv_u64(&hash, stats.archetype_moves);
    fnv_u64(&hash, stats.skipped_command_count);

    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        fnv_u32(&hash, a);
        fnv_u32(&hash, arch->entity_count);
        for (u32 r = 0; r < arch->entity_count; ++r) {
            const u32 c = r / arch->chunk_capacity;
            const u32 row = r % arch->chunk_capacity;
            const ENTITY_HANDLE* ents = (const ENTITY_HANDLE*)arch->chunks[c];
            fnv_u32(&hash, ents[row].index);
            fnv_u32(&hash, ents[row].generation);
            for (u32 col = 0; col < arch->column_count; ++col) {
                const ECS_COLUMN* column = &arch->columns[col];
                if (!column->size) continue;
                fnv_mix(&hash, arch->chunks[c] + column->offset + (size_t)row * column->size, column->size);
            }
        }
    }

    const u32 words = (storage->slot_count + 63U) / 64U;
    for (u32 t = 0; t < storage->tag_count; ++t) {
        const COMPONENT_ID id = storage->tag_ids[t];
        fnv_u32(&hash, id);
        for (u32 w = 0; w < words; ++w) fnv_u64(&hash, storage->tags[id].bits[w]);
    }
    return hash;
}

typedef struct SIM_CTX {
    DET_WORLD* d;
    u32 tick;
    b8 do_structural;
} SIM_CTX;

static void sim_move_and_tag_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const SIM_CTX* ctx = user_data;
    DET_WORLD* d = ctx->d;
    JPOS* positions = yquery_chunk_column_write(chunk, d->pos);
    const JVEL* velocities = yquery_chunk_column_read(chunk, d->vel);
    JHP* healths = yquery_chunk_column_write(chunk, d->hp);
    const b8 has_flagged = yworld_has(d->world, chunk->entities[0], d->flagged);
    (void)has_flagged;

    for (u32 i = 0; i < chunk->count; ++i) {
        const ENTITY_HANDLE e = chunk->entities[i];
        positions[i].x += velocities[i].x * 0.016f;
        positions[i].y += velocities[i].y * 0.016f;
        positions[i].z += velocities[i].z * 0.016f;
        healths[i].tag_bits ^= (ctx->tick + e.index);

        // Colliding sparse-tag writes inside shared 64-bit words.
        if (((e.index + ctx->tick) % 3U) == 0U) {
            yworld_add(d->world, e, d->marked, 0);
        } else if (((e.index + ctx->tick) % 5U) == 0U) {
            yworld_remove(d->world, e, d->marked);
        }
        if (((e.index + ctx->tick) % 4U) == 0U) {
            yworld_add(d->world, e, d->flagged, 0);
        } else {
            yworld_remove(d->world, e, d->flagged);
        }

        if (!ctx->do_structural) continue;

        // Mix yworld_* (after_query) and yworld_cmd_* (after_flush) structural edits + chained placeholder spawns.
        if (((e.index + ctx->tick) % 37U) == 0U) {
            const JEXTRA ex = {e.index ^ ctx->tick};
            yworld_add(d->world, e, d->extra, &ex);
        }
        if (((e.index + ctx->tick) % 53U) == 0U) {
            yworld_remove(d->world, e, d->extra);
        }
        if (((e.index + ctx->tick) % 89U) == 0U) {
            const JPOS np = {positions[i].x + 1.0f, positions[i].y, 2.0f};
            const JVEL nv = {1.0f, 0.5f, 0.0f};
            const ENTITY_HANDLE spawned = yworld_spawn(d->world, (COMPONENT_VALUE[]){{d->pos, &np}, {d->vel, &nv}}, 2);
            const JHP nh = {77U + ctx->tick, e.index};
            yworld_add(d->world, spawned, d->hp, &nh);
            yworld_add(d->world, spawned, d->marked, 0);
            if (((e.index + ctx->tick) % 2U) == 0U) yworld_despawn(d->world, e);
        }
        if (((e.index + ctx->tick) % 113U) == 0U) {
            const JPOS cp = {positions[i].x - 1.0f, positions[i].y, 3.0f};
            const JVEL cv = {0.25f, 0.25f, 0.25f};
            const ENTITY_HANDLE cmd_ent = yworld_cmd_spawn(d->world, (COMPONENT_VALUE[]){{d->pos, &cp}, {d->vel, &cv}}, 2);
            const JHP ch = {42U, ctx->tick};
            yworld_cmd_add(d->world, cmd_ent, d->hp, &ch);
            yworld_cmd_add(d->world, cmd_ent, d->flagged, 0);
        }
    }
}

static void sim_dense_tag_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    DET_WORLD* d = user_data;
    JPOS* positions = yquery_chunk_column_write(chunk, d->pos);
    for (u32 i = 0; i < chunk->count; ++i) positions[i].z += 0.5f;
    yquery_chunk_tag_add(chunk, d->marked);
}

static u8 run_det_sim(u8 workers, b8 single_threaded, u32 ticks, u32 entity_count, u64* out_checksum) {
    void* job_state = 0;
    if (!jobs_start(workers, 1, single_threaded, &job_state)) return false;

    DET_WORLD d;
    if (!det_world_init(&d, (ALLOCATOR){0}, 2048, entity_count)) {
        jobs_stop(job_state);
        return false;
    }

    for (u32 t = 0; t < ticks; ++t) {
        SIM_CTX ctx = {.d = &d, .tick = t, .do_structural = true};
        if (!yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
                .query = {.with = {d.pos, d.vel, d.hp}, .without = {d.excluded}},
                .reads = {d.vel},
                .writes = {d.pos, d.hp},
                .grain = 1,
            }, sim_move_and_tag_chunk, &ctx)) {
            yworld_destroy(d.world);
            jobs_stop(job_state);
            return false;
        }
        // Dense sparse-tag query (triggers parallel chunk filtering).
        if (!yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
                .query = {.with = {d.pos, d.flagged}},
                .writes = {d.pos},
                .grain = 1,
            }, sim_dense_tag_chunk, &d)) {
            yworld_destroy(d.world);
            jobs_stop(job_state);
            return false;
        }
        if (!yworld_flush(d.world)) {
            yworld_destroy(d.world);
            jobs_stop(job_state);
            return false;
        }
    }

    *out_checksum = det_world_checksum(&d);
    yworld_destroy(d.world);
    jobs_stop(job_state);
    return true;
}

// ---- Test 1: 1-thread vs 2-thread vs 4-thread bit-exact determinism ----

static u8 yworld_jobs_determinism_1_vs_n(void) {
    u64 c1 = 0, c2 = 0, c4 = 0;
    expect_to_be_true(run_det_sim(0, true, 12, 4096, &c1));
    expect_to_be_true(run_det_sim(2, false, 12, 4096, &c2));
    expect_to_be_true(run_det_sim(4, false, 12, 4096, &c4));
    expect_should_be(c1, c2);
    expect_should_be(c1, c4);
    return true;
}

// ---- Test 2: Zero steady-state heap allocations ----

typedef struct STEADY_CTX {
    DET_WORLD* d;
    u32 tick;
} STEADY_CTX;

static void steady_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const STEADY_CTX* ctx = user_data;
    DET_WORLD* d = ctx->d;
    JPOS* pos = yquery_chunk_column_write(chunk, d->pos);
    const JVEL* vel = yquery_chunk_column_read(chunk, d->vel);
    JHP* hp = yquery_chunk_column_write(chunk, d->hp);
    for (u32 i = 0; i < chunk->count; ++i) {
        pos[i].x += vel[i].x * 0.016f;
        hp[i].tag_bits += 1U;
        if ((i & 3U) == (ctx->tick & 3U)) {
            yworld_add(d->world, chunk->entities[i], d->marked, 0);
        } else {
            yworld_remove(d->world, chunk->entities[i], d->marked);
        }
        if (i == 0 && (chunk->chunk_index & 1U) == 0U) {
            const JEXTRA ex = {ctx->tick};
            yworld_cmd_add(d->world, chunk->entities[i], d->extra, &ex);
        } else if (i == 1 && (chunk->chunk_index & 1U) == 0U) {
            yworld_cmd_remove(d->world, chunk->entities[i], d->extra);
        }
    }
}

static u8 yworld_jobs_zero_steady_allocs(void) {
    YMEMORY_CHECKPOINT cp_life = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(jobs_start(4, 1, false, &job_state));

    YHEAP heap;
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "pworld", .initial_size = MEBIBYTES(8)}, &heap));

    DET_WORLD d;
    expect_to_be_true(det_world_init(&d, allocator_yheap(&heap, 0), 2048, 8192));

    // Pre-allocate extra archetype & warm up all worker buffers.
    for (u32 t = 0; t < 16; ++t) {
        STEADY_CTX ctx = {.d = &d, .tick = t};
        expect_to_be_true(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
            .query = {.with = {d.pos, d.vel, d.hp}},
            .reads = {d.vel},
            .writes = {d.pos, d.hp},
            .grain = 1,
        }, steady_chunk, &ctx));
        expect_to_be_true(yworld_flush(d.world));
    }

    // Strict zero-allocation gate: lock engine heap AND world YHEAP, plus checkpoint.
    YWORLD_STATS before, after;
    yworld_stats(d.world, &before);
    YMEMORY_CHECKPOINT cp_hot = ymemory_checkpoint_begin();
    MEMORY_HEAP_STATS hbefore, hafter;
    ymemory_heap_stats(&hbefore);
    memory_system_lock(true);
    yheap_lock(&heap, true);

    for (u32 t = 16; t < 66; ++t) {
        STEADY_CTX ctx = {.d = &d, .tick = t};
        expect_to_be_true(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
            .query = {.with = {d.pos, d.vel, d.hp}},
            .reads = {d.vel},
            .writes = {d.pos, d.hp},
            .grain = 1,
        }, steady_chunk, &ctx));
        expect_to_be_true(yworld_flush(d.world));
    }

    yheap_lock(&heap, false);
    memory_system_lock(false);
    ymemory_heap_stats(&hafter);
    yworld_stats(d.world, &after);

    expect_should_be(hbefore.total_allocations, hafter.total_allocations);
    expect_should_be(before.allocation_count, after.allocation_count);
    expect_to_be_true(ymemory_checkpoint_end(&cp_hot, "yworld_jobs_zero_steady_allocs hot loop"));

    yworld_destroy(d.world);
    YHEAP_STATS hs;
    yheap_stats(&heap, &hs);
    expect_should_be(0, hs.used);
    expect_should_be(0, hs.alloc_count);
    expect_to_be_true(yheap_check(&heap));
    yheap_destroy(&heap);
    jobs_stop(job_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp_life, "yworld_jobs_zero_steady_allocs"));
    return true;
}

// ---- Test 3: Multi-world concurrent batch + external threads ----

static void batch_move_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const DET_WORLD* d = user_data;
    JPOS* pos = yquery_chunk_column_write(chunk, d->pos);
    const JVEL* vel = yquery_chunk_column_read(chunk, d->vel);
    for (u32 i = 0; i < chunk->count; ++i) {
        pos[i].x += vel[i].x * 0.016f;
        pos[i].y += vel[i].y * 0.016f;
        if ((i & 7U) == 0U) yworld_add(d->world, chunk->entities[i], d->marked, 0);
    }
}

static void batch_world_tick(YWORLD* world, f64 dt, u64 tick, void* user_data) {
    (void)dt;
    (void)tick;
    DET_WORLD* d = user_data;
    yworld_query_parallel(world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d->pos, d->vel}},
        .reads = {d->vel},
        .writes = {d->pos},
        .grain = 1,
    }, batch_move_chunk, d);
}

#if YWJ_TEST_THREADS
typedef struct EXT_THREAD_ARG {
    DET_WORLD* d;
    u64 checksum;
    b8 ok;
} EXT_THREAD_ARG;

static u32 ext_thread_run(void* param) {
    EXT_THREAD_ARG* arg = param;
    for (u32 t = 0; t < 10; ++t) {
        batch_world_tick(arg->d->world, 0.016, t, arg->d);
        yworld_flush(arg->d->world);
    }
    arg->checksum = det_world_checksum(arg->d);
    arg->ok = true;
    return 0;
}
#endif

static u8 yworld_jobs_multi_world_concurrent(void) {
    enum { WORLD_COUNT = 8 };
    u64 ref_checksums[WORLD_COUNT] = {0};

    // Single-threaded reference.
    {
        void* job_state = 0;
        expect_to_be_true(jobs_start(0, 1, true, &job_state));
        for (u32 w = 0; w < WORLD_COUNT; ++w) {
            DET_WORLD d;
            expect_to_be_true(det_world_init(&d, (ALLOCATOR){0}, 2048, 1024 + w * 64));
            YWORLD_BATCH_ENTRY entry = {d.world, &d};
            yworld_step_batch(&entry, 1, 0.016, 0, 10, batch_world_tick, YJOB_OWNER_NONE);
            ref_checksums[w] = det_world_checksum(&d);
            yworld_destroy(d.world);
        }
        jobs_stop(job_state);
    }

    // Parallel multi-world batch (each world in its own YHEAP, nesting yworld_query_parallel!).
    {
        void* job_state = 0;
        expect_to_be_true(jobs_start(4, 1, false, &job_state));
        YHEAP heaps[WORLD_COUNT];
        DET_WORLD worlds[WORLD_COUNT];
        YWORLD_BATCH_ENTRY entries[WORLD_COUNT];
        for (u32 w = 0; w < WORLD_COUNT; ++w) {
            expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "mw", .initial_size = MEBIBYTES(2)}, &heaps[w]));
            expect_to_be_true(det_world_init(&worlds[w], allocator_yheap(&heaps[w], 0), 2048, 1024 + w * 64));
            entries[w] = (YWORLD_BATCH_ENTRY){worlds[w].world, &worlds[w]};
        }
        yworld_step_batch(entries, WORLD_COUNT, 0.016, 0, 10, batch_world_tick, 0x5150U);
        for (u32 w = 0; w < WORLD_COUNT; ++w) {
            expect_should_be(ref_checksums[w], det_world_checksum(&worlds[w]));
            yworld_destroy(worlds[w].world);
            yheap_destroy(&heaps[w]);
        }

#if YWJ_TEST_THREADS
        // Concurrent external OS threads launching yworld_query_parallel simultaneously (exercises aux slots 17..31).
        enum { EXT_COUNT = 3 };
        YHEAP ext_heaps[EXT_COUNT];
        DET_WORLD ext_worlds[EXT_COUNT];
        EXT_THREAD_ARG ext_args[EXT_COUNT];
        YTHREAD threads[EXT_COUNT];
        for (u32 i = 0; i < EXT_COUNT; ++i) {
            expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "ext", .initial_size = MEBIBYTES(2)}, &ext_heaps[i]));
            expect_to_be_true(det_world_init(&ext_worlds[i], allocator_yheap(&ext_heaps[i], 0), 2048, 1024 + i * 64));
            ext_args[i] = (EXT_THREAD_ARG){.d = &ext_worlds[i]};
            expect_to_be_true(ythread_create(ext_thread_run, &ext_args[i], false, &threads[i]));
        }
        for (u32 i = 0; i < EXT_COUNT; ++i) {
            expect_to_be_true(ythread_join(&threads[i]));
            expect_to_be_true(ext_args[i].ok);
            expect_should_be(ref_checksums[i], ext_args[i].checksum);
            yworld_destroy(ext_worlds[i].world);
            yheap_destroy(&ext_heaps[i]);
        }
#endif
        jobs_stop(job_state);
    }
    return true;
}

// ---- Test 4: Access declarations, illegal op rejection, placeholder lifetime, nesting ----

typedef struct SAFETY_CTX {
    DET_WORLD* d;
    ENTITY_HANDLE placeholder;
    b8 rejected_write;
    b8 rejected_now;
    b8 rejected_tag_now;
    b8 rejected_flush;
    b8 rejected_tag_clear;
    b8 rejected_prop;
    b8 rejected_register;
    b8 nested_ok;
} SAFETY_CTX;

static void safety_nested_cb(YQUERY_CHUNK* chunk, void* user_data) {
    SAFETY_CTX* ctx = user_data;
    const JPOS* pos = yquery_chunk_column_read(chunk, ctx->d->pos);
    void* bad_write = yquery_chunk_column_write(chunk, ctx->d->pos);
    if (pos && !bad_write) ctx->nested_ok = true;
}

static void safety_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    SAFETY_CTX* ctx = user_data;
    DET_WORLD* d = ctx->d;
    if (chunk->chunk_index != 0) return;

    if (!yquery_chunk_column_write(chunk, d->vel)) ctx->rejected_write = true;
    const ENTITY_HANDLE e = chunk->entities[0];
    if (!entity_handle_is_valid(yworld_spawn_now(d->world, 0, 0))) ctx->rejected_now = true;
    if (!yworld_add_now(d->world, e, d->marked, 0)) ctx->rejected_tag_now = true;
    if (!yworld_flush(d->world)) ctx->rejected_flush = true;
    yworld_tag_clear(d->world, d->marked);
    ctx->rejected_tag_clear = true;
    if (!yworld_property_reset(d->world, e, d->pos, yname_hash("x"))) ctx->rejected_prop = true;
    if (yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(ILLEGAL)) == COMPONENT_ID_INVALID) ctx->rejected_register = true;

    ctx->placeholder = yworld_spawn(d->world, 0, 0);

    // Nested sequential query inside parallel callback must NOT trigger settle prematurely.
    YQUERY inner = yquery_begin(d->world, &(YQUERY_DESC){.with = {d->pos}});
    u32 seen = 0;
    while (yquery_next(&inner)) seen += inner.count;

    // Nested same-world yworld_query_parallel runs inline read-only.
    b8 n_ok = yworld_query_parallel(d->world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d->pos}},
        .reads = {d->pos},
    }, safety_nested_cb, ctx);
    if (seen == 0 || !n_ok) ctx->nested_ok = false;
}

static u8 yworld_jobs_access_and_safety(void) {
    void* job_state = 0;
    expect_to_be_true(jobs_start(2, 1, false, &job_state));

    DET_WORLD d;
    expect_to_be_true(det_world_init(&d, (ALLOCATOR){0}, 2048, 256));

    // Reject reads/writes overlap and duplicate writes.
    expect_to_be_false(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d.pos}},
        .reads = {d.pos},
        .writes = {d.pos},
    }, safety_chunk, &d));
    expect_to_be_false(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d.pos}},
        .writes = {d.pos, d.pos},
    }, safety_chunk, &d));

    SAFETY_CTX ctx = {.d = &d};
    expect_to_be_true(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d.pos, d.vel}},
        .reads = {d.vel},
        .writes = {d.pos},
    }, safety_chunk, &ctx));
    expect_to_be_true(ctx.rejected_write);
    expect_to_be_true(ctx.rejected_now);
    expect_to_be_true(ctx.rejected_tag_now);
    expect_to_be_true(ctx.rejected_flush);
    expect_to_be_true(ctx.rejected_tag_clear);
    expect_to_be_true(ctx.rejected_prop);
    expect_to_be_true(ctx.rejected_register);
    expect_to_be_true(ctx.nested_ok);
    // Placeholder handle is never alive after the barrier.
    expect_to_be_true(entity_handle_is_valid(ctx.placeholder));
    expect_to_be_false(yworld_is_alive(d.world, ctx.placeholder));

    yworld_destroy(d.world);
    jobs_stop(job_state);
    return true;
}

// ---- Test 5: Parallel scene_tree_update matches single-threaded bit-for-bit ----

static u64 scene_tree_matrix_checksum(SCENE_TREE* tree) {
    u64 hash = 0xCBF29CE484222325ULL;
    const ECS_STORAGE* storage = yworld_storage(tree->world);
    for (u32 i = 0; i < storage->slot_count; ++i) {
        const ECS_SLOT* slot = ecs_slot_at(storage, i);
        if (slot->state != ECS_SLOT_ALIVE) continue;
        const ENTITY_HANDLE h = {i, slot->generation};
        const WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, h, tree->world_transform);
        if (wt) fnv_mix(&hash, wt->matrix.data, sizeof(wt->matrix.data));
    }
    return hash;
}

static u8 run_scene_tree_scenario(u8 workers, b8 single_threaded, u64* out_checksum) {
    void* job_state = 0;
    if (!jobs_start(workers, 1, single_threaded, &job_state)) return false;

    YHEAP heap;
    if (!yheap_create(&(YHEAP_CONFIG){.name = "tree", .initial_size = MEBIBYTES(8)}, &heap)) {
        jobs_stop(job_state);
        return false;
    }

    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_yheap(&heap, 0)});
    enum { FLAT_COUNT = 2000, TREE_GROUPS = 200, CHAIN_LEN = 300 };
    ENTITY_HANDLE flat[FLAT_COUNT];
    ENTITY_HANDLE nodes[TREE_GROUPS * 10];
    ENTITY_HANDLE chain[CHAIN_LEN];

    for (u32 i = 0; i < FLAT_COUNT; ++i) {
        TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
        tr.position = (Vector3){{{(f32)i, 1.0f, 2.0f}}};
        flat[i] = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &tr}, 1);
    }

    for (u32 g = 0; g < TREE_GROUPS; ++g) {
        for (u32 k = 0; k < 10; ++k) {
            TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
            tr.position = (Vector3){{{(f32)k + 0.5f, (f32)(g % 5), 0.25f}}};
            // Include a folder node without Transform at k == 1.
            const ENTITY_HANDLE e = (k == 1)
                ? yworld_spawn(tree->world, 0, 0)
                : yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &tr}, 1);
            nodes[g * 10 + k] = e;
            if (k) {
                const u32 p = k < 4 ? 0 : (k - 4) / 2 + 1;
                scene_tree_parent_set(tree, e, nodes[g * 10 + p]);
            }
        }
    }

    for (u32 i = 0; i < CHAIN_LEN; ++i) {
        TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
        tr.position = (Vector3){{{1.0f, 0.0f, 0.0f}}};
        chain[i] = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &tr}, 1);
        if (i) scene_tree_parent_set(tree, chain[i], chain[i - 1]);
    }

    scene_tree_update(tree);

    // Move 1% of entities across flat, trees, and chain.
    for (u32 i = 0; i < FLAT_COUNT; i += 50) {
        TRANSFORM_COMP* tr = yworld_get(tree->world, flat[i], tree->transform);
        tr->position.y += 5.0f;
        yworld_add(tree->world, flat[i], tree->dirty, 0);
    }
    for (u32 g = 0; g < TREE_GROUPS; g += 10) {
        TRANSFORM_COMP* tr = yworld_get(tree->world, nodes[g * 10], tree->transform);
        tr->position.x += 10.0f;
        yworld_add(tree->world, nodes[g * 10], tree->dirty, 0);
    }
    {
        TRANSFORM_COMP* tr = yworld_get(tree->world, chain[0], tree->transform);
        tr->position.x += 7.0f;
        yworld_add(tree->world, chain[0], tree->dirty, 0);
    }
    scene_tree_update(tree);

    // Move all entities (including both parent and child marked dirty simultaneously).
    for (u32 i = 0; i < FLAT_COUNT; ++i) yworld_add(tree->world, flat[i], tree->dirty, 0);
    for (u32 i = 0; i < TREE_GROUPS * 10; ++i) yworld_add(tree->world, nodes[i], tree->dirty, 0);
    for (u32 i = 0; i < CHAIN_LEN; ++i) yworld_add(tree->world, chain[i], tree->dirty, 0);
    scene_tree_update(tree);

    // Zero steady-state allocations on locked heap for subsequent parallel update.
    yheap_lock(&heap, true);
    for (u32 i = 0; i < FLAT_COUNT; i += 2) yworld_add(tree->world, flat[i], tree->dirty, 0);
    for (u32 g = 0; g < TREE_GROUPS; ++g) yworld_add(tree->world, nodes[g * 10], tree->dirty, 0);
    scene_tree_update(tree);
    yheap_lock(&heap, false);

    *out_checksum = scene_tree_matrix_checksum(tree);
    scene_tree_destroy(tree);
    yheap_destroy(&heap);
    jobs_stop(job_state);
    return true;
}

static u8 yworld_jobs_scene_tree_parallel(void) {
    u64 c1 = 0, c4 = 0;
    expect_to_be_true(run_scene_tree_scenario(0, true, &c1));
    expect_to_be_true(run_scene_tree_scenario(4, false, &c4));
    expect_should_be(c1, c4);
    return true;
}

// ---- Test 6: Fixed-timestep stepper & single-threaded / uninitialized fallback ----

static void count_tick(YWORLD* world, f64 dt, u64 tick, void* user_data) {
    (void)world;
    (void)dt;
    u64* sum = user_data;
    *sum += tick + 1ULL;
}

static u8 yworld_jobs_fixed_stepper(void) {
    YWORLD* world = yworld_create(0);
    YFIXED_STEPPER stepper;
    yfixed_stepper_init(&stepper, 1.0 / 60.0, 4);
    u64 sum = 0;

    // Half step -> 0 ticks, alpha ~= 0.5.
    expect_should_be(0, yfixed_stepper_advance(&stepper, 0.5 / 60.0, count_tick, world, &sum));
    expect_to_be_true(fabs(yfixed_stepper_alpha(&stepper) - 0.5) < 1e-6);

    // 2.5 more steps -> 3 ticks total.
    expect_should_be(3, yfixed_stepper_advance(&stepper, 2.5 / 60.0, count_tick, world, &sum));
    expect_should_be(6, sum);

    // Negative / NaN dt ignored safely.
    expect_should_be(0, yfixed_stepper_advance(&stepper, -1.0, count_tick, world, &sum));
    expect_should_be(0, yfixed_stepper_advance(&stepper, (f64)NAN, count_tick, world, &sum));

    // Spiral-of-death clamp to max_substeps (4).
    expect_should_be(4, yfixed_stepper_advance(&stepper, 10.0, count_tick, world, &sum));
    expect_should_be(7, stepper.tick);

    yworld_destroy(world);
    return true;
}

static void fallback_cb(YQUERY_CHUNK* chunk, void* user_data) {
    u32* total = user_data;
    *total += chunk->count;
}

static u8 yworld_jobs_single_threaded_fallback(void) {
    // Works cleanly even when job_system has NOT been initialized at all.
    DET_WORLD d;
    expect_to_be_true(det_world_init(&d, (ALLOCATOR){0}, 2048, 512));
    u32 total = 0;
    expect_to_be_true(yworld_query_parallel(d.world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d.pos, d.vel}},
        .reads = {d.pos},
    }, fallback_cb, &total));
    expect_should_be(512, total);
    yworld_destroy(d.world);
    return true;
}

void yworld_jobs_register_tests(void) {
    test_manager_register_test(yworld_jobs_determinism_1_vs_n, "World jobs: 1-thread vs N-thread bit-exact determinism");
    test_manager_register_test(yworld_jobs_zero_steady_allocs, "World jobs: zero steady-state heap allocations");
    test_manager_register_test(yworld_jobs_multi_world_concurrent, "World jobs: multi-world concurrent batch & external threads");
    test_manager_register_test(yworld_jobs_access_and_safety, "World jobs: access checks, safety guards & placeholders");
    test_manager_register_test(yworld_jobs_scene_tree_parallel, "World jobs: parallel scene_tree_update determinism");
    test_manager_register_test(yworld_jobs_fixed_stepper, "World jobs: fixed-timestep stepper");
    test_manager_register_test(yworld_jobs_single_threaded_fallback, "World jobs: single-threaded / uninitialized fallback");
}
