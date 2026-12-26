// Unit, concurrency, cycle-detection, hot-reload rebuild, determinism, zero-steady-alloc,
// and Debug access-check tests for core/plugin_schedule.{h,c}.

#include "plugin_schedule_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/plugin_schedule.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ythread.h>
#include <memory/yheap.h>
#include <platform/platform.h>
#include <scene/yworld.h>
#include <scene/yworld_jobs.h>
#include <systems/job_system.h>
#include <string.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include <stdatomic.h>
#define YPS_TEST_THREADED 1
#define YPS_ATOMIC_U32 _Atomic u32
#define YPS_ATOMIC_U64 _Atomic u64
#define yps_load_u32(p) atomic_load_explicit((p), memory_order_acquire)
#define yps_store_u32(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define yps_add_u32(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
#define yps_sub_u32(p, v) atomic_fetch_sub_explicit((p), (v), memory_order_acq_rel)
#define yps_load_u64(p) atomic_load_explicit((p), memory_order_acquire)
#define yps_store_u64(p, v) atomic_store_explicit((p), (v), memory_order_release)
#else
#define YPS_TEST_THREADED 0
#define YPS_ATOMIC_U32 u32
#define YPS_ATOMIC_U64 u64
#define yps_load_u32(p) (*(p))
#define yps_store_u32(p, v) (*(p) = (v))
#define yps_load_u64(p) (*(p))
#define yps_store_u64(p, v) (*(p) = (v))
static inline u32 yps_add_u32(u32* p, u32 v) { u32 old = *p; *p = old + v; return old; }
static inline u32 yps_sub_u32(u32* p, u32 v) { u32 old = *p; *p = old - v; return old; }
#endif

// ---- Test components ----

typedef struct PS_POS {
    f32 x, y, z;
} PS_POS;

typedef struct PS_VEL {
    f32 x, y, z;
} PS_VEL;

typedef struct PS_HP {
    i32 value;
    u32 hits;
} PS_HP;

typedef struct PS_SCRATCH {
    u32 data;
} PS_SCRATCH;

// ---- Helpers ----

static b8 ps_jobs_start(u8 frame_workers, b8 single_threaded, void** out_state) {
    JOB_SYSTEM_CONFIG cfg = {
        .frame_worker_count = frame_workers,
        .io_worker_count = 1,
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

static void ps_jobs_stop(void* state) {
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

// ============================================================================
// Test 1: Stages, explicit before/after ordering (strings + yname), validation
// ============================================================================

typedef struct ORDER_LOG {
    u32 ids[32];
    u32 count;
} ORDER_LOG;

typedef struct ORDER_ITEM {
    ORDER_LOG* log;
    u32 id;
} ORDER_ITEM;

static void order_record_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    ORDER_ITEM* item = user_data;
    if (item->log->count < 32U) {
        item->log->ids[item->log->count++] = item->id;
    }
}

static u8 ps_test_stages_ordering_and_validation(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){.single_threaded = true});
    expect_to_be_true(sched != 0);

    // Invalid registration rejections.
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, 0)));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "", .stage = STAGE_INPUT, .fn = order_record_sys,
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "bad_stage", .stage = STAGE_COUNT, .fn = order_record_sys,
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "null_fn", .stage = STAGE_INPUT, .fn = 0,
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "bad_flags", .stage = STAGE_INPUT, .fn = order_record_sys, .flags = 0x8000U,
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "bad_comp_id", .stage = STAGE_INPUT, .fn = order_record_sys, .reads = {YWORLD_MAX_COMPONENTS + 1U},
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "comp_overlap", .stage = STAGE_INPUT, .fn = order_record_sys, .reads = {1}, .writes = {1},
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "comp_dup_write", .stage = STAGE_INPUT, .fn = order_record_sys, .writes = {2, 2},
    })));
    const yname res_a = yname_hash("RES_A");
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "res_overlap", .stage = STAGE_INPUT, .fn = order_record_sys,
        .resource_reads = {res_a}, .resource_writes = {res_a},
    })));
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "res_dup_write", .stage = STAGE_INPUT, .fn = order_record_sys,
        .resource_writes = {res_a, res_a},
    })));

    ORDER_LOG log = {0};
    ORDER_ITEM items[9];
    for (u32 i = 0; i < 9; ++i) items[i] = (ORDER_ITEM){.log = &log, .id = i + 1U};

    // Within STAGE_PRE_PHYSICS: C after B, A before B (string + yname), plus missing optional target ignored.
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "C", .stage = STAGE_PRE_PHYSICS, .fn = order_record_sys, .user_data = &items[2],
        .after_names = {yname_hash("B")}, .before = {"OPTIONAL_MISSING"},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "B", .stage = STAGE_PRE_PHYSICS, .fn = order_record_sys, .user_data = &items[1],
        .after = {"ALSO_MISSING"},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "A", .stage = STAGE_PRE_PHYSICS, .fn = order_record_sys, .user_data = &items[0],
        .before = {"B"},
    })));

    // Duplicate active name in same stage rejected; same name in different stage allowed.
    expect_to_be_false(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "A", .stage = STAGE_PRE_PHYSICS, .fn = order_record_sys, .user_data = &items[0],
    })));

    // One system in each remaining stage to verify STAGE_INPUT -> STAGE_RENDER_EXTRACT order.
    const E_PLUGIN_SCHEDULE_STAGE rest[6] = {
        STAGE_INPUT, STAGE_PHYSICS, STAGE_POST_PHYSICS, STAGE_TRANSFORM, STAGE_PRE_RENDER, STAGE_RENDER_EXTRACT,
    };
    for (u32 i = 0; i < 6; ++i) {
        expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
            .name = "A", .stage = rest[i], .fn = order_record_sys, .user_data = &items[3 + i],
        })));
    }

    expect_should_be(9U, plugin_schedule_system_count(sched));
    expect_to_be_true(plugin_schedule_build(sched));
    expect_to_be_true(plugin_schedule_run_frame(sched, 0));

    // Expected: [4(INPUT), 1(A), 2(B), 3(C), 5(PHYSICS), 6(POST), 7(TRANSFORM), 8(PRE_RENDER), 9(EXTRACT)]
    const u32 expected[9] = {4, 1, 2, 3, 5, 6, 7, 8, 9};
    expect_should_be(9U, log.count);
    for (u32 i = 0; i < 9; ++i) expect_should_be(expected[i], log.ids[i]);

    plugin_schedule_destroy(sched);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_stages_ordering_and_validation"));
    return true;
}

// ============================================================================
// Test 2: Conflict DAG, transitive reduction, true concurrency & exclusion
// ============================================================================

typedef struct RENDEZVOUS_CTX {
    YPS_ATOMIC_U32 arrived;
    YPS_ATOMIC_U32 both_seen;
} RENDEZVOUS_CTX;

static void rendezvous_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    RENDEZVOUS_CTX* r = user_data;
#if YPS_TEST_THREADED
    yps_add_u32(&r->arrived, 1U);
    const f64 start = platform_get_absolute_time();
    while (yps_load_u32(&r->arrived) < 2U && (platform_get_absolute_time() - start) < 0.2) {
        platform_sleep(0);
    }
    if (yps_load_u32(&r->arrived) >= 2U) {
        yps_add_u32(&r->both_seen, 1U);
    }
#else
    yps_add_u32(&r->arrived, 1U);
    yps_add_u32(&r->both_seen, 1U);
#endif
}

typedef struct EXCL_CTX {
    YPS_ATOMIC_U32 in_flight;
    YPS_ATOMIC_U32 max_in_flight;
} EXCL_CTX;

static void excl_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    EXCL_CTX* e = user_data;
    const u32 cur = yps_add_u32(&e->in_flight, 1U) + 1U;
    if (cur > yps_load_u32(&e->max_in_flight)) yps_store_u32(&e->max_in_flight, cur);
#if YPS_TEST_THREADED
    platform_sleep(2);
#endif
    yps_sub_u32(&e->in_flight, 1U);
}

static u8 ps_test_conflict_dag_and_parallelism(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(ps_jobs_start(4, false, &job_state));

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(0);
    expect_to_be_true(sched != 0);

    // 1) Transitive reduction check: W(1) -> W(1) -> W(1) has 2 edges (not 3), 3 waves, parallelism=1.
    EXCL_CTX excl = {0};
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "w0", .stage = STAGE_INPUT, .fn = excl_sys, .user_data = &excl, .writes = {1},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "w1", .stage = STAGE_INPUT, .fn = excl_sys, .user_data = &excl, .writes = {1},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "w2", .stage = STAGE_INPUT, .fn = excl_sys, .user_data = &excl, .writes = {1},
    })));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_INPUT));

    PLUGIN_SCHEDULE_STAGE_STATS st;
    expect_to_be_true(plugin_schedule_stage_stats(sched, STAGE_INPUT, &st));
    expect_should_be(3U, st.system_count);
    expect_should_be(2U, st.edge_count);
    expect_should_be(3U, st.wave_count);
    expect_should_be(1U, st.max_parallelism);
    expect_to_be_false(st.has_worker_parallelism);

    // 2) Two readers sharing component 1 + resource R, writing disjoint components 2 and 3 => truly concurrent!
    const yname res_shared = yname_hash("SHARED_TABLE");
    RENDEZVOUS_CTX rctx = {0};
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "par_a", .stage = STAGE_PHYSICS, .fn = rendezvous_sys, .user_data = &rctx,
        .reads = {1}, .writes = {2}, .resource_reads = {res_shared},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "par_b", .stage = STAGE_PHYSICS, .fn = rendezvous_sys, .user_data = &rctx,
        .reads = {1}, .writes = {3}, .resource_reads = {res_shared},
    })));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_PHYSICS));
    expect_to_be_true(plugin_schedule_stage_stats(sched, STAGE_PHYSICS, &st));
    expect_should_be(0U, st.edge_count);
    expect_should_be(2U, st.max_parallelism);
    expect_to_be_true(st.has_worker_parallelism);
    expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_PHYSICS, 0));
    expect_should_be(2U, yps_load_u32(&rctx.arrived));
    expect_should_be(2U, yps_load_u32(&rctx.both_seen));

    // 3) Resource conflict (W vs R) + EXCLUSIVE_WORLD serialize strictly (max_in_flight == 1).
    const yname res_mut = yname_hash("MUT_SERVICE");
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "res_w", .stage = STAGE_POST_PHYSICS, .fn = excl_sys, .user_data = &excl,
        .resource_writes = {res_mut},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "res_r", .stage = STAGE_POST_PHYSICS, .fn = excl_sys, .user_data = &excl,
        .resource_reads = {res_mut},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "exclusive", .stage = STAGE_POST_PHYSICS, .fn = excl_sys, .user_data = &excl,
        .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD,
    })));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_POST_PHYSICS));
    expect_to_be_true(plugin_schedule_stage_stats(sched, STAGE_POST_PHYSICS, &st));
    expect_should_be(2U, st.edge_count);
    expect_should_be(3U, st.wave_count);
    expect_to_be_false(st.has_worker_parallelism);

    expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_POST_PHYSICS, 0));
    expect_should_be(1U, yps_load_u32(&excl.max_in_flight));

    plugin_schedule_destroy(sched);
    ps_jobs_stop(job_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_conflict_dag_and_parallelism"));
    return true;
}

// ============================================================================
// Test 3: MAIN_THREAD_ONLY pinning, W -> M -> W chains & 1-worker no-deadlock
// ============================================================================

typedef struct MAIN_CHECK_CTX {
    u64 main_tid;
    YPS_ATOMIC_U32 step;
    b8 ok;
} MAIN_CHECK_CTX;

static void main_w1_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    MAIN_CHECK_CTX* m = user_data;
    if (yps_add_u32(&m->step, 1U) != 0U) m->ok = false;
}

static void main_only_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    MAIN_CHECK_CTX* m = user_data;
#if YPS_TEST_THREADED
    if (platform_current_thread_id() != m->main_tid) m->ok = false;
#endif
    if (ctx->worker_index != 0U) m->ok = false;
    if (yps_add_u32(&m->step, 1U) != 1U) m->ok = false;
}

static void main_w2_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    MAIN_CHECK_CTX* m = user_data;
    if (yps_add_u32(&m->step, 1U) != 2U) m->ok = false;
}

static void main_side_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    (void)user_data;
}

static u8 ps_test_main_thread_only(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* job_state = 0;
    // Test with 1 worker thread to verify zero deadlock on mixed W -> M -> W chains.
    expect_to_be_true(ps_jobs_start(1, false, &job_state));

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(0);
    expect_to_be_true(sched != 0);

    MAIN_CHECK_CTX m = {
        .main_tid = 0,
        .ok = true,
    };
#if YPS_TEST_THREADED
    m.main_tid = platform_current_thread_id();
#endif
    yps_store_u32(&m.step, 0U);

    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "w1", .stage = STAGE_INPUT, .fn = main_w1_sys, .user_data = &m, .before = {"m"},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "m", .stage = STAGE_INPUT, .fn = main_only_sys, .user_data = &m,
        .flags = PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY, .before = {"w2"},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "w2", .stage = STAGE_INPUT, .fn = main_w2_sys, .user_data = &m,
    })));
    // Independent worker system guarantees has_worker_parallelism == true so parallel DAG path executes.
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "side", .stage = STAGE_INPUT, .fn = main_side_sys, .user_data = 0,
    })));

    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_INPUT));
    PLUGIN_SCHEDULE_STAGE_STATS st;
    expect_to_be_true(plugin_schedule_stage_stats(sched, STAGE_INPUT, &st));
    expect_should_be(1U, st.main_thread_only_count);
    expect_to_be_true(st.has_worker_parallelism);

    for (u32 i = 0; i < 10; ++i) {
        yps_store_u32(&m.step, 0U);
        expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_INPUT, 0));
        expect_should_be(3U, yps_load_u32(&m.step));
        expect_to_be_true(m.ok);
    }

    plugin_schedule_destroy(sched);
    ps_jobs_stop(job_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_main_thread_only"));
    return true;
}

// ============================================================================
// Test 4: Cycle detection (self, 2-node, 3-node) & recovery with zero leaks
// ============================================================================

static void noop_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    (void)user_data;
}

static u8 ps_test_cycle_detection_and_recovery(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    PLUGIN_SCHEDULE* sched = plugin_schedule_create(0);
    expect_to_be_true(sched != 0);

    // Self-cycle.
    PLUGIN_SCHEDULE_HANDLE h_self = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "self", .stage = STAGE_INPUT, .fn = noop_sys, .before = {"self"},
    });
    expect_to_be_false(plugin_schedule_stage_build(sched, STAGE_INPUT));
    expect_to_be_true(plugin_schedule_remove(sched, h_self));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_INPUT));

    // 2-node cycle.
    PLUGIN_SCHEDULE_HANDLE h_a = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "a", .stage = STAGE_PRE_PHYSICS, .fn = noop_sys, .before = {"b"},
    });
    PLUGIN_SCHEDULE_HANDLE h_b = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "b", .stage = STAGE_PRE_PHYSICS, .fn = noop_sys, .before = {"a"},
    });
    expect_to_be_false(plugin_schedule_stage_build(sched, STAGE_PRE_PHYSICS));
    expect_to_be_true(plugin_schedule_remove(sched, h_b));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_PRE_PHYSICS));
    expect_to_be_true(plugin_schedule_remove(sched, h_a));

    // 3-node mixed before/after cycle.
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "x", .stage = STAGE_PHYSICS, .fn = noop_sys, .before = {"y"},
    })));
    expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "y", .stage = STAGE_PHYSICS, .fn = noop_sys, .after = {"x"}, .before = {"z"},
    })));
    PLUGIN_SCHEDULE_HANDLE h_z = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "z", .stage = STAGE_PHYSICS, .fn = noop_sys, .before = {"x"},
    });
    expect_to_be_false(plugin_schedule_stage_build(sched, STAGE_PHYSICS));
    expect_to_be_false(plugin_schedule_run_stage(sched, STAGE_PHYSICS, 0));

    // Remove one edge to break cycle -> builds & runs cleanly.
    expect_to_be_true(plugin_schedule_remove(sched, h_z));
    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_PHYSICS));
    expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_PHYSICS, 0));

    plugin_schedule_destroy(sched);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_cycle_detection_and_recovery"));
    return true;
}

// ============================================================================
// Test 5: Bit-exact 1-thread vs 2-thread vs 4-thread determinism
// ============================================================================

typedef struct DET_PS_WORLD {
    YWORLD* world;
    COMPONENT_ID pos, vel, hp, scratch, tag_a, tag_b;
    ENTITY_HANDLE anchor;
} DET_PS_WORLD;

static b8 det_ps_world_init(DET_PS_WORLD* d, ALLOCATOR alloc, u32 count) {
    d->world = yworld_create(&(YWORLD_CONFIG){.allocator = alloc, .chunk_size = 2048});
    if (!d->world) return false;
    d->pos = yworld_component_register(d->world, &COMPONENT_DESC_OF(PS_POS));
    d->vel = yworld_component_register(d->world, &COMPONENT_DESC_OF(PS_VEL));
    d->hp = yworld_component_register(d->world, &COMPONENT_DESC_OF(PS_HP));
    d->scratch = yworld_component_register(d->world, &COMPONENT_DESC_OF(PS_SCRATCH));
    d->tag_a = yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(PS_TAG_A));
    d->tag_b = yworld_component_register(d->world, &COMPONENT_DESC_SPARSE_TAG(PS_TAG_B));
    for (u32 i = 0; i < count; ++i) {
        const PS_POS p = {(f32)(i % 64), (f32)(i / 64), 0.5f};
        const PS_VEL v = {0.25f + (f32)(i % 5) * 0.125f, -0.5f, 0.25f};
        const PS_HP h = {100 + (i32)(i % 30U), i};
        const PS_SCRATCH s = {i * 3U + 1U};
        ENTITY_HANDLE e = yworld_spawn(d->world, (COMPONENT_VALUE[]){
            {d->pos, &p}, {d->vel, &v}, {d->hp, &h}, {d->scratch, &s},
        }, 4);
        if (!entity_handle_is_valid(e)) return false;
        if (i == 0) d->anchor = e;
        if ((i % 7U) == 0U) yworld_add(d->world, e, d->tag_a, 0);
    }
    return true;
}

static void det_move_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    DET_PS_WORLD* d = user_data;
    PS_POS* pos = yquery_chunk_column_write(chunk, d->pos);
    const PS_VEL* vel = yquery_chunk_column_read(chunk, d->vel);
    for (u32 i = 0; i < chunk->count; ++i) {
        pos[i].x += vel[i].x * 0.016f;
        pos[i].y += vel[i].y * 0.016f;
        pos[i].z += vel[i].z * 0.016f;
        if ((chunk->entities[i].index & 3U) == 0U) {
            yworld_add(d->world, chunk->entities[i], d->tag_b, 0);
        }
    }
}

static void sys_move_pquery(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    yworld_query_parallel(ctx->world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d->pos, d->vel}},
        .reads = {d->vel},
        .writes = {d->pos},
    }, det_move_chunk, d);
}

static void sys_hp_and_spawn(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->hp}});
    u32 spawned = 0;
    while (yquery_next(&q)) {
        PS_HP* hps = yquery_column(&q, d->hp);
        for (u32 i = 0; i < q.count; ++i) {
            hps[i].hits += (u32)(ctx->frame_index + 1ULL);
            hps[i].value -= (hps[i].hits & 1U) ? 1 : 0;
            if (spawned < 2U && (q.entities[i].index % 97U) == (u32)(ctx->frame_index % 97ULL)) {
                const PS_POS np = {(f32)ctx->frame_index, 1.0f, 2.0f};
                const PS_VEL nv = {1.0f, 0.0f, 0.0f};
                const ENTITY_HANDLE ph = yworld_spawn(ctx->world, (COMPONENT_VALUE[]){{d->pos, &np}, {d->vel, &nv}}, 2);
                const PS_HP nh = {50, (u32)ctx->frame_index};
                yworld_add(ctx->world, ph, d->hp, &nh);
                yworld_add(ctx->world, ph, d->tag_a, 0);
                ++spawned;
            }
        }
    }
    // Deferred command spawn chained with cmd_add.
    const PS_POS cp = {3.0f, (f32)ctx->frame_index, 4.0f};
    const ENTITY_HANDLE cph = yworld_cmd_spawn(ctx->world, &(COMPONENT_VALUE){d->pos, &cp}, 1);
    const PS_SCRATCH cs = {(u32)ctx->frame_index + 99U};
    yworld_cmd_add(ctx->world, cph, d->scratch, &cs);
}

static void sys_scratch_update(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->scratch}});
    while (yquery_next(&q)) {
        PS_SCRATCH* sc = yquery_column(&q, d->scratch);
        for (u32 i = 0; i < q.count; ++i) {
            sc[i].data = sc[i].data * 1664525U + 1013904223U + (u32)ctx->frame_index;
        }
    }
}

static void sys_barrier_check(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    // Runs in STAGE_POST_PHYSICS after STAGE_PHYSICS barrier merged spawns & flushed commands.
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->pos}});
    u32 total = 0;
    while (yquery_next(&q)) total += q.count;
    PS_SCRATCH* anchor_sc = yworld_get(ctx->world, d->anchor, d->scratch);
    if (anchor_sc) anchor_sc->data ^= total;
}

static u64 det_ps_checksum(DET_PS_WORLD* d) {
    u64 hash = 0xCBF29CE484222325ULL;
    YWORLD_STATS st;
    yworld_stats(d->world, &st);
    fnv_u32(&hash, st.entity_count);
    fnv_u32(&hash, st.archetype_count);
    YQUERY q = yquery_begin(d->world, &(YQUERY_DESC){0});
    while (yquery_next(&q)) {
        const PS_POS* p = yquery_column(&q, d->pos);
        const PS_HP* h = yquery_column(&q, d->hp);
        const PS_SCRATCH* s = yquery_column(&q, d->scratch);
        for (u32 i = 0; i < q.count; ++i) {
            fnv_u32(&hash, q.entities[i].index);
            fnv_u32(&hash, q.entities[i].generation);
            if (p) fnv_mix(&hash, &p[i], sizeof(*p));
            if (h) fnv_mix(&hash, &h[i], sizeof(*h));
            if (s) fnv_mix(&hash, &s[i], sizeof(*s));
            fnv_u32(&hash, (u32)yworld_has(d->world, q.entities[i], d->tag_a));
            fnv_u32(&hash, (u32)yworld_has(d->world, q.entities[i], d->tag_b));
        }
    }
    return hash;
}

static b8 run_det_schedule(u8 workers, b8 single_threaded, u32 frames, u64* out_checksum) {
    void* job_state = 0;
    if (!ps_jobs_start(workers, single_threaded, &job_state)) return false;

    DET_PS_WORLD d;
    if (!det_ps_world_init(&d, (ALLOCATOR){0}, 512)) {
        ps_jobs_stop(job_state);
        return false;
    }

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){.single_threaded = single_threaded});
    if (!sched) {
        yworld_destroy(d.world);
        ps_jobs_stop(job_state);
        return false;
    }

    // Three disjoint systems in STAGE_PHYSICS (parallel!), plus barrier check in STAGE_POST_PHYSICS.
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "move", .stage = STAGE_PHYSICS, .fn = sys_move_pquery, .user_data = &d,
        .reads = {d.vel}, .writes = {d.pos},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "hp_spawn", .stage = STAGE_PHYSICS, .fn = sys_hp_and_spawn, .user_data = &d,
        .writes = {d.hp},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "scratch", .stage = STAGE_PHYSICS, .fn = sys_scratch_update, .user_data = &d,
        .writes = {d.scratch},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "barrier_check", .stage = STAGE_POST_PHYSICS, .fn = sys_barrier_check, .user_data = &d,
        .reads = {d.pos}, .writes = {d.scratch},
    });

    b8 ok = plugin_schedule_build(sched);
    for (u32 f = 0; f < frames && ok; ++f) {
        PLUGIN_SCHEDULE_RUN_PARAMS rp = {.world = d.world, .delta_time = 0.016, .frame_index = f};
        ok = plugin_schedule_run_frame(sched, &rp);
    }

    *out_checksum = det_ps_checksum(&d);
    plugin_schedule_destroy(sched);
    yworld_destroy(d.world);
    ps_jobs_stop(job_state);
    return ok;
}

static u8 ps_test_determinism_1_vs_n(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    u64 c1 = 0, c2 = 0, c4 = 0;
    expect_to_be_true(run_det_schedule(0, true, 10, &c1));
    expect_to_be_true(run_det_schedule(2, false, 10, &c2));
    expect_to_be_true(run_det_schedule(4, false, 10, &c4));
    expect_should_be(c1, c2);
    expect_should_be(c1, c4);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_determinism_1_vs_n"));
    return true;
}

// ============================================================================
// Test 6: Hot-reload remove_by_owner partial rebuild & zero leaks
// ============================================================================

static u8 ps_test_hot_reload_partial_rebuild(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    YHEAP heap;
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "ps_reload", .initial_size = MEBIBYTES(2)}, &heap));
    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){
        .allocator = allocator_yheap(&heap, 0),
    });
    expect_to_be_true(sched != 0);

    const u32 OWNER_CORE = 0x1001U;
    const u32 OWNER_PLUGIN = 0x2002U;

    PLUGIN_SCHEDULE_HANDLE h_core_input = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "core_input", .stage = STAGE_INPUT, .fn = noop_sys, .owner_tag = OWNER_CORE,
    });
    PLUGIN_SCHEDULE_HANDLE h_core_phys = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "core_phys", .stage = STAGE_PHYSICS, .fn = noop_sys, .owner_tag = OWNER_CORE,
    });
    expect_to_be_true(plugin_schedule_handle_is_valid(h_core_input));
    expect_to_be_true(plugin_schedule_handle_is_valid(h_core_phys));
    expect_to_be_true(plugin_schedule_build(sched));

    PLUGIN_SCHEDULE_STAGE_STATS st_in0, st_ph0, st_pr0;
    plugin_schedule_stage_stats(sched, STAGE_INPUT, &st_in0);
    plugin_schedule_stage_stats(sched, STAGE_PHYSICS, &st_ph0);
    plugin_schedule_stage_stats(sched, STAGE_PRE_RENDER, &st_pr0);

    for (u32 gen = 0; gen < 20; ++gen) {
        PLUGIN_SCHEDULE_HANDLE hp1 = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
            .name = "plug_phys", .stage = STAGE_PHYSICS, .fn = noop_sys, .writes = {1}, .owner_tag = OWNER_PLUGIN,
        });
        PLUGIN_SCHEDULE_HANDLE hp2 = plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
            .name = "plug_pre_render", .stage = STAGE_PRE_RENDER, .fn = noop_sys, .reads = {1}, .owner_tag = OWNER_PLUGIN,
        });
        expect_to_be_true(plugin_schedule_handle_is_valid(hp1));
        expect_to_be_true(plugin_schedule_handle_is_valid(hp2));
        expect_to_be_true(plugin_schedule_build(sched));
        expect_to_be_true(plugin_schedule_run_frame(sched, 0));

        // owner_tag == 0 is ignored.
        expect_should_be(0U, plugin_schedule_remove_by_owner(sched, 0U));
        // Remove only OWNER_PLUGIN.
        expect_should_be(2U, plugin_schedule_remove_by_owner(sched, OWNER_PLUGIN));
        // Stale handles rejected.
        expect_to_be_false(plugin_schedule_remove(sched, hp1));
        expect_to_be_false(plugin_schedule_remove(sched, hp2));
        expect_to_be_true(plugin_schedule_build(sched));
    }

    PLUGIN_SCHEDULE_STAGE_STATS st_in1, st_ph1, st_pr1;
    plugin_schedule_stage_stats(sched, STAGE_INPUT, &st_in1);
    plugin_schedule_stage_stats(sched, STAGE_PHYSICS, &st_ph1);
    plugin_schedule_stage_stats(sched, STAGE_PRE_RENDER, &st_pr1);

    // STAGE_INPUT was never touched by OWNER_PLUGIN, so its build_generation stays unchanged.
    expect_should_be(st_in0.build_generation, st_in1.build_generation);
    expect_to_be_true(st_ph1.build_generation > st_ph0.build_generation);
    expect_to_be_true(st_pr1.build_generation > st_pr0.build_generation);
    expect_should_be(2U, plugin_schedule_system_count(sched));

    plugin_schedule_destroy(sched);
    YHEAP_STATS hs;
    yheap_stats(&heap, &hs);
    expect_should_be(0U, hs.used);
    expect_should_be(0U, hs.alloc_count);
    expect_to_be_true(yheap_check(&heap));
    yheap_destroy(&heap);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_hot_reload_partial_rebuild"));
    return true;
}

// ============================================================================
// Test 7: Zero steady-state heap allocations (locked engine + schedule + world heaps)
// ============================================================================

static void sys_steady_move(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->pos, d->vel}});
    while (yquery_next(&q)) {
        PS_POS* p = yquery_column(&q, d->pos);
        const PS_VEL* v = yquery_column(&q, d->vel);
        for (u32 i = 0; i < q.count; ++i) p[i].x += v[i].x * (f32)ctx->delta_time;
    }
}

static void sys_steady_hp(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->hp}});
    while (yquery_next(&q)) {
        PS_HP* h = yquery_column(&q, d->hp);
        for (u32 i = 0; i < q.count; ++i) {
            h[i].hits += 1U;
            if ((i & 7U) == 0U) {
                if (ctx->frame_index & 1ULL) yworld_add(ctx->world, q.entities[i], d->tag_a, 0);
                else yworld_remove(ctx->world, q.entities[i], d->tag_a);
            }
        }
    }
}

static void sys_steady_scratch(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->scratch}});
    while (yquery_next(&q)) {
        PS_SCRATCH* s = yquery_column(&q, d->scratch);
        for (u32 i = 0; i < q.count; ++i) s[i].data += 1U;
    }
}

static u8 ps_test_zero_steady_allocs(void) {
    YMEMORY_CHECKPOINT cp_life = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(ps_jobs_start(4, false, &job_state));

    YHEAP sched_heap, world_heap;
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "ps_sched", .initial_size = MEBIBYTES(2)}, &sched_heap));
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "ps_world", .initial_size = MEBIBYTES(4)}, &world_heap));

    DET_PS_WORLD d;
    expect_to_be_true(det_ps_world_init(&d, allocator_yheap(&world_heap, 0), 1024));

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){
        .allocator = allocator_yheap(&sched_heap, 0),
    });
    expect_to_be_true(sched != 0);

    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "move", .stage = STAGE_PHYSICS, .fn = sys_steady_move, .user_data = &d,
        .reads = {d.vel}, .writes = {d.pos},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "hp", .stage = STAGE_PHYSICS, .fn = sys_steady_hp, .user_data = &d,
        .writes = {d.hp},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "scratch", .stage = STAGE_PHYSICS, .fn = sys_steady_scratch, .user_data = &d,
        .writes = {d.scratch},
    });
    expect_to_be_true(plugin_schedule_build(sched));

    // Warm up lazy schedule staging buffers once.
    for (u32 f = 0; f < 4; ++f) {
        PLUGIN_SCHEDULE_RUN_PARAMS rp = {.world = d.world, .delta_time = 0.016, .frame_index = f};
        expect_to_be_true(plugin_schedule_run_frame(sched, &rp));
    }

    MEMORY_HEAP_STATS hbefore, hafter;
    ymemory_heap_stats(&hbefore);
    YMEMORY_CHECKPOINT cp_hot = ymemory_checkpoint_begin();
    memory_system_lock(true);
    yheap_lock(&sched_heap, true);
    yheap_lock(&world_heap, true);

    for (u32 f = 4; f < 54; ++f) {
        PLUGIN_SCHEDULE_RUN_PARAMS rp = {.world = d.world, .delta_time = 0.016, .frame_index = f};
        expect_to_be_true(plugin_schedule_run_frame(sched, &rp));
    }

    yheap_lock(&world_heap, false);
    yheap_lock(&sched_heap, false);
    memory_system_lock(false);
    ymemory_heap_stats(&hafter);

    expect_should_be(hbefore.total_allocations, hafter.total_allocations);
    expect_to_be_true(ymemory_checkpoint_end(&cp_hot, "ps_test_zero_steady_allocs hot"));

    plugin_schedule_destroy(sched);
    yworld_destroy(d.world);
    yheap_destroy(&world_heap);
    yheap_destroy(&sched_heap);
    ps_jobs_stop(job_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp_life, "ps_test_zero_steady_allocs"));
    return true;
}

// ============================================================================
// Test 8: Debug undeclared component & resource access detection
// ============================================================================

typedef struct VIOLATION_LOG {
    u32 count;
    u32 comp_reads;
    u32 comp_writes;
    u32 res_reads;
    u32 res_writes;
} VIOLATION_LOG;

static void record_violation(const PLUGIN_SCHEDULE_VIOLATION* v, void* user_data) {
    VIOLATION_LOG* log = user_data;
    ++log->count;
    if (v->kind == PSCHED_VIOLATION_COMPONENT) {
        if (v->is_write) ++log->comp_writes;
        else ++log->comp_reads;
    } else {
        if (v->is_write) ++log->res_writes;
        else ++log->res_reads;
    }
}

static void bad_pquery_cb(YQUERY_CHUNK* chunk, void* user_data) {
    (void)chunk;
    (void)user_data;
}

static void bad_access_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    DET_PS_WORLD* d = user_data;
    // Declared: reads={pos}, resource_reads={RES_OK}.
    // Valid accesses (0 violations):
    (void)yworld_get(ctx->world, d->anchor, d->pos);
    (void)yworld_has(ctx->world, d->anchor, d->pos);
    plugin_schedule_check_component_read(d->pos);
    plugin_schedule_check_resource_read(yname_hash("RES_OK"));

    // Undeclared accesses (should trigger violations in Debug builds):
    (void)yworld_get(ctx->world, d->anchor, d->vel);                // comp read #1
    (void)yworld_has(ctx->world, d->anchor, d->hp);                 // comp read #2
    YQUERY q = yquery_begin(ctx->world, &(YQUERY_DESC){.with = {d->scratch}});
    if (yquery_next(&q)) {
        (void)yquery_column(&q, d->scratch);                        // comp read #3
        yquery_end(&q);
    }
    yworld_query_parallel(ctx->world, &(YQUERY_PARALLEL_DESC){
        .query = {.with = {d->pos}},
        .writes = {d->pos},                                         // comp write #1 (only read declared!)
    }, bad_pquery_cb, 0);
    plugin_schedule_check_component_write(d->vel);                  // comp write #2
    plugin_schedule_check_resource_read(yname_hash("RES_UNDECL"));  // res read #1
    plugin_schedule_check_resource_write(yname_hash("RES_OK"));     // res write #1 (only read declared!)
}

static u8 ps_test_debug_access_violations(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    DET_PS_WORLD d;
    expect_to_be_true(det_ps_world_init(&d, (ALLOCATOR){0}, 16));

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){.single_threaded = true});
    VIOLATION_LOG vlog = {0};
    plugin_schedule_set_violation_handler(sched, record_violation, &vlog);

    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "bad_sys", .stage = STAGE_INPUT, .fn = bad_access_sys, .user_data = &d,
        .reads = {d.pos}, .resource_reads = {yname_hash("RES_OK")},
    });
    expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_INPUT, &(PLUGIN_SCHEDULE_RUN_PARAMS){.world = d.world}));

#if YPSCHED_DEBUG_CHECKS
    expect_should_be(3U, vlog.comp_reads);
    expect_should_be(2U, vlog.comp_writes);
    expect_should_be(1U, vlog.res_reads);
    expect_should_be(1U, vlog.res_writes);
    expect_should_be(7U, vlog.count);
#else
    expect_should_be(0U, vlog.count);
#endif

    plugin_schedule_destroy(sched);
    yworld_destroy(d.world);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_debug_access_violations"));
    return true;
}

// ============================================================================
// Test 9: Single-threaded / uninitialized job_system & NULL world fallback
// ============================================================================

static void res_only_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    u32* count = user_data;
    if (ctx->world == 0 && ctx->worker_index == 0U) ++(*count);
}

static u8 ps_test_fallbacks(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    // job_system intentionally NOT initialized here.
    PLUGIN_SCHEDULE* sched = plugin_schedule_create(0);
    u32 count = 0;
    const yname r1 = yname_hash("R1");
    const yname r2 = yname_hash("R2");
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "r1", .stage = STAGE_RENDER_EXTRACT, .fn = res_only_sys, .user_data = &count, .resource_writes = {r1},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "r2", .stage = STAGE_RENDER_EXTRACT, .fn = res_only_sys, .user_data = &count, .resource_writes = {r2},
    });
    expect_to_be_true(plugin_schedule_run_frame(sched, 0));
    expect_should_be(2U, count);

    plugin_schedule_destroy(sched);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_fallbacks"));
    return true;
}

// ============================================================================
// Test 10: High-contention 24-system DAG concurrency stress (TSan target)
// ============================================================================

typedef struct STRESS_CTX {
    YPS_ATOMIC_U32 ran;
    u32 buckets[24];
} STRESS_CTX;

typedef struct STRESS_NODE_CTX {
    STRESS_CTX* s;
    u32 slot;
} STRESS_NODE_CTX;

static void stress_node_sys(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    STRESS_NODE_CTX* nc = user_data;
    nc->s->buckets[nc->slot] += 1U;
    yps_add_u32(&nc->s->ran, 1U);
}

static u8 ps_test_concurrency_stress(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(ps_jobs_start(4, false, &job_state));

    PLUGIN_SCHEDULE* sched = plugin_schedule_create(0);
    STRESS_CTX stress = {0};
    STRESS_NODE_CTX nctx[24];
    char names[24][16];

    for (u32 i = 0; i < 24; ++i) {
        nctx[i] = (STRESS_NODE_CTX){.s = &stress, .slot = i};
        names[i][0] = 's';
        names[i][1] = (char)('0' + (i / 10));
        names[i][2] = (char)('0' + (i % 10));
        names[i][3] = '\0';

        PLUGIN_SCHEDULE_SYSTEM_DESC desc = {
            .name = names[i],
            .stage = STAGE_PRE_RENDER,
            .fn = stress_node_sys,
            .user_data = &nctx[i],
            // Disjoint component writes in groups of 6, mixed with shared reads and MAIN_THREAD_ONLY nodes.
            .writes = {(COMPONENT_ID)(1U + (i % 6U))},
            .reads = {(COMPONENT_ID)(10U + (i % 2U))},
        };
        if (i == 5 || i == 17) desc.flags = PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY;
        if (i >= 6) desc.after[0] = names[i - 6];
        expect_to_be_true(plugin_schedule_handle_is_valid(plugin_schedule_add(sched, &desc)));
    }

    expect_to_be_true(plugin_schedule_stage_build(sched, STAGE_PRE_RENDER));
    for (u32 f = 0; f < 100; ++f) {
        expect_to_be_true(plugin_schedule_run_stage(sched, STAGE_PRE_RENDER, 0));
    }

    expect_should_be(2400U, yps_load_u32(&stress.ran));
    for (u32 i = 0; i < 24; ++i) expect_should_be(100U, stress.buckets[i]);

    plugin_schedule_destroy(sched);
    ps_jobs_stop(job_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ps_test_concurrency_stress"));
    return true;
}

void plugin_schedule_register_tests(void) {
    test_manager_register_test(ps_test_stages_ordering_and_validation, "Schedule: stages, ordering & validation");
    test_manager_register_test(ps_test_conflict_dag_and_parallelism, "Schedule: conflict DAG, reduction & parallelism");
    test_manager_register_test(ps_test_main_thread_only, "Schedule: MAIN_THREAD_ONLY & 1-worker no-deadlock");
    test_manager_register_test(ps_test_cycle_detection_and_recovery, "Schedule: cycle detection & recovery");
    test_manager_register_test(ps_test_determinism_1_vs_n, "Schedule: 1-thread vs N-thread determinism");
    test_manager_register_test(ps_test_hot_reload_partial_rebuild, "Schedule: hot-reload partial rebuild");
    test_manager_register_test(ps_test_zero_steady_allocs, "Schedule: zero steady-state heap allocations");
    test_manager_register_test(ps_test_debug_access_violations, "Schedule: Debug undeclared access detection");
    test_manager_register_test(ps_test_fallbacks, "Schedule: uninitialized/single-thread/NULL world fallback");
    test_manager_register_test(ps_test_concurrency_stress, "Schedule: 24-system DAG concurrency stress");
}
