#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "job_system_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <platform/platform.h>
#include <systems/job_system.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE) && !(defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define YJOB_TEST_THREADED 1
#include <stdatomic.h>
#include <stdlib.h>
#define YJT_ATOMIC_U32 _Atomic u32
#define YJT_ATOMIC_U64 _Atomic u64
#define yjt_load_u32(p) atomic_load_explicit((p), memory_order_acquire)
#define yjt_store_u32(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define yjt_add_u32(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
#define yjt_add_u64(p, v) atomic_fetch_add_explicit((p), (v), memory_order_relaxed)
#define yjt_load_u64(p) atomic_load_explicit((p), memory_order_acquire)
#define yjt_store_u64(p, v) atomic_store_explicit((p), (v), memory_order_release)
#else
#define YJOB_TEST_THREADED 0
#define YJT_ATOMIC_U32 u32
#define YJT_ATOMIC_U64 u64
#define yjt_load_u32(p) (*(p))
#define yjt_store_u32(p, v) (*(p) = (v))
#define yjt_load_u64(p) (*(p))
#define yjt_store_u64(p, v) (*(p) = (v))
static inline u32 yjt_add_u32(u32* p, u32 v) { u32 old = *p; *p = old + v; return old; }
static inline u64 yjt_add_u64(u64* p, u64 v) { u64 old = *p; *p = old + v; return old; }
#endif

#if YJOB_TEST_THREADED && defined(YPLATFORM_LINUX)
#include <time.h>
#endif

#define OWNER_ALPHA 0xA1F40001U
#define OWNER_BETA 0xB2E50002U
#define OWNER_GAMMA 0xC3D60003U

static b8 test_job_init_pool(u8 frame_workers, u8 io_workers, b8 single_threaded, void** out_state) {
    JOB_SYSTEM_CONFIG cfg = {0};
    cfg.frame_worker_count = frame_workers;
    cfg.io_worker_count = io_workers;
    cfg.single_threaded = single_threaded;
    u64 mem_req = 0;
    if (!job_system_init(&mem_req, 0, &cfg)) {
        return false;
    }
    void* state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
    if (!state) {
        return false;
    }
    if (!job_system_init(&mem_req, state, &cfg)) {
        yfree(state);
        return false;
    }
    *out_state = state;
    return true;
}

static void test_job_shutdown_pool(void* state) {
    job_system_shutdown(state);
    yfree(state);
}

// ============================================================================
// Test 1: Basic dispatch, inline 32-byte payload, and YJOB_COUNTER
// ============================================================================

typedef struct INLINE_TEST_PAYLOAD {
    u64 a;
    u64 b;
    u64 c;
    YJT_ATOMIC_U64* out_sum;
} INLINE_TEST_PAYLOAD;

STATIC_ASSERT(sizeof(INLINE_TEST_PAYLOAD) == YJOB_INLINE_MAX_BYTES, "Inline test payload should be exactly 32 bytes.");

static void basic_add_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    YJT_ATOMIC_U64* sum = (YJT_ATOMIC_U64*)ctx;
    yjt_add_u64(sum, 1ULL);
}

static void basic_inline_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    INLINE_TEST_PAYLOAD* p = (INLINE_TEST_PAYLOAD*)ctx;
    yjt_add_u64(p->out_sum, p->a + p->b + p->c);
}

static u8 job_test_basic_dispatch_and_inline(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 1, false, &state));

    YJT_ATOMIC_U64 sum;
    yjt_store_u64(&sum, 0ULL);

    YJOB_COUNTER counter;
    job_counter_init(&counter);

    const u32 count = 256;
    for (u32 i = 0; i < count; ++i) {
        job_dispatch(basic_add_job, &sum, &counter, YJOB_OWNER_NONE);
    }

    YJT_ATOMIC_U64 inline_sum;
    yjt_store_u64(&inline_sum, 0ULL);
    for (u32 i = 1; i <= 100; ++i) {
        INLINE_TEST_PAYLOAD payload = { i, i * 2ULL, i * 3ULL, &inline_sum };
        job_dispatch_inline(basic_inline_job, &payload, sizeof(payload), &counter, YJOB_OWNER_NONE);
    }

    job_counter_wait(&counter);
    expect_should_be(0, job_counter_value(&counter));
    expect_should_be(count, yjt_load_u64(&sum));
    expect_should_be(6ULL * 5050ULL, yjt_load_u64(&inline_sum));
    expect_to_be_true(job_system_is_idle());

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_basic_dispatch_and_inline"));
    return true;
}

// ============================================================================
// Test 2: 10,000 tiny fork-join jobs + job_parallel_for with ZERO heap allocs
// ============================================================================

typedef struct PFOR_SUM_CTX {
    u64* out_values;
    YJT_ATOMIC_U64 total;
} PFOR_SUM_CTX;

static void pfor_sum_range(u32 start, u32 end, void* ctx, u32 worker_index) {
    (void)worker_index;
    PFOR_SUM_CTX* s = (PFOR_SUM_CTX*)ctx;
    u64 local = 0;
    for (u32 i = start; i < end; ++i) {
        s->out_values[i] = (u64)(i + 1U);
        local += (u64)(i + 1U);
    }
    yjt_add_u64(&s->total, local);
}

static u8 job_test_zero_alloc_10k_fork_join_and_pfor(void) {
    YMEMORY_CHECKPOINT cp_life = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(4, 1, false, &state));

    const u32 n = 10000U;
    u64* values = yallocate_aligned(sizeof(u64) * n, 64, MEMORY_TAG_ARRAY);
    expect_to_be_true(values != 0);

    // Warm up workers and queues once.
    {
        YJOB_COUNTER warm;
        job_counter_init(&warm);
        YJT_ATOMIC_U64 warm_sum;
        yjt_store_u64(&warm_sum, 0ULL);
        for (u32 i = 0; i < 64; ++i) {
            job_dispatch(basic_add_job, &warm_sum, &warm, YJOB_OWNER_NONE);
        }
        job_counter_wait(&warm);
        PFOR_SUM_CTX pctx = { values, 0 };
        yjt_store_u64(&pctx.total, 0ULL);
        job_parallel_for(256, 16, pfor_sum_range, &pctx, YJOB_OWNER_NONE);
    }

    // Strict zero-allocation gate: lock the heap AND compare total_allocations + checkpoint.
    YMEMORY_CHECKPOINT cp_hot = ymemory_checkpoint_begin();
    MEMORY_HEAP_STATS before;
    ymemory_heap_stats(&before);
    memory_system_lock(true);

    f64 t0 = platform_get_absolute_time();
    YJT_ATOMIC_U64 fj_sum;
    yjt_store_u64(&fj_sum, 0ULL);
    YJOB_COUNTER fj_counter;
    job_counter_init(&fj_counter);
    for (u32 i = 0; i < n; ++i) {
        job_dispatch(basic_add_job, &fj_sum, &fj_counter, OWNER_ALPHA);
    }
    job_counter_wait(&fj_counter);
    f64 t1 = platform_get_absolute_time();

    PFOR_SUM_CTX pctx1 = { values, 0 };
    yjt_store_u64(&pctx1.total, 0ULL);
    f64 t2 = platform_get_absolute_time();
    job_parallel_for(n, 16, pfor_sum_range, &pctx1, OWNER_ALPHA);
    f64 t3 = platform_get_absolute_time();

    PFOR_SUM_CTX pctx2 = { values, 0 };
    yjt_store_u64(&pctx2.total, 0ULL);
    job_parallel_for(n, 1, pfor_sum_range, &pctx2, OWNER_ALPHA);

    memory_system_lock(false);
    MEMORY_HEAP_STATS after;
    ymemory_heap_stats(&after);

    u64 expected_sum = ((u64)n * (u64)(n + 1U)) / 2ULL;
    expect_should_be(n, yjt_load_u64(&fj_sum));
    expect_should_be(expected_sum, yjt_load_u64(&pctx1.total));
    expect_should_be(expected_sum, yjt_load_u64(&pctx2.total));
    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be(before.failed_count, after.failed_count);
    expect_to_be_true(ymemory_checkpoint_end(&cp_hot, "job_test_zero_alloc_hot_path"));

    PRINT_INFO("[JOB BENCH] 10,000 fork-join: %.3f ms (0 allocs), parallel_for(10000,16): %.3f ms (0 allocs), workers=%u/%u",
               (t1 - t0) * 1000.0, (t3 - t2) * 1000.0, job_system_worker_count(), job_system_io_worker_count());

    yfree(values);
    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp_life, "job_test_zero_alloc_lifecycle"));
    return true;
}

// ============================================================================
// Test 3: Nested YJOB_COUNTER wait-while-helping (no deadlock with 1 worker)
// ============================================================================

typedef struct NESTED_CTX {
    u32 depth;
    u32 fanout;
    YJT_ATOMIC_U64* leaf_count;
} NESTED_CTX;

static void nested_job_fn(void* ctx, u32 worker_index) {
    (void)worker_index;
    NESTED_CTX* n = (NESTED_CTX*)ctx;
    if (n->depth == 0) {
        yjt_add_u64(n->leaf_count, 1ULL);
        return;
    }
    NESTED_CTX child = { n->depth - 1U, n->fanout, n->leaf_count };
    YJOB_COUNTER local_counter;
    job_counter_init(&local_counter);
    for (u32 i = 0; i < n->fanout; ++i) {
        job_dispatch(nested_job_fn, &child, &local_counter, YJOB_OWNER_NONE);
    }
    // Wait on stack-local counter while helping execute children (proves no deadlock & no stack UAR).
    job_counter_wait(&local_counter);
}

static u8 job_test_nested_counter_single_worker(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(1, 1, false, &state));

    YJT_ATOMIC_U64 leaves;
    yjt_store_u64(&leaves, 0ULL);

    // 4 levels deep, fanout 4 => 4^4 = 256 leaf jobs.
    NESTED_CTX root = { 4, 4, &leaves };
    YJOB_COUNTER counter;
    job_counter_init(&counter);
    job_dispatch(nested_job_fn, &root, &counter, YJOB_OWNER_NONE);
    job_counter_wait(&counter);

    expect_should_be(256ULL, yjt_load_u64(&leaves));
    expect_to_be_true(job_system_is_idle());

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_nested_counter_single_worker"));
    return true;
}

// ============================================================================
// Test 4: Work-stealing & overflow stress (>20,000 jobs)
// ============================================================================

typedef struct SPAWN_STRESS_CTX {
    u32 children;
    YJT_ATOMIC_U64* total;
} SPAWN_STRESS_CTX;

static void spawn_child_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    YJT_ATOMIC_U64* total = (YJT_ATOMIC_U64*)ctx;
    yjt_add_u64(total, 1ULL);
}

static void spawn_parent_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    SPAWN_STRESS_CTX* s = (SPAWN_STRESS_CTX*)ctx;
    YJOB_COUNTER local;
    job_counter_init(&local);
    for (u32 i = 0; i < s->children; ++i) {
        job_dispatch(spawn_child_job, s->total, &local, YJOB_OWNER_NONE);
    }
    job_counter_wait(&local);
}

static u8 job_test_work_stealing_stress(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(4, 1, false, &state));

    YJT_ATOMIC_U64 total;
    yjt_store_u64(&total, 0ULL);

    // 100 parents x 250 children = 25,000 jobs (exceeds single worker deque capacity of 2048).
    SPAWN_STRESS_CTX ctx = { 250, &total };
    YJOB_COUNTER root_counter;
    job_counter_init(&root_counter);
    for (u32 i = 0; i < 100; ++i) {
        job_dispatch(spawn_parent_job, &ctx, &root_counter, YJOB_OWNER_NONE);
    }
    job_counter_wait(&root_counter);

    expect_should_be(25000ULL, yjt_load_u64(&total));
    expect_to_be_true(job_system_is_idle());

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_work_stealing_stress"));
    return true;
}

// ============================================================================
// Test 5: Slow Background/I/O job does NOT block Frame-Compute parallel_for
// ============================================================================

#if YJOB_TEST_THREADED
typedef struct IO_GATE_CTX {
    YJT_ATOMIC_U32 started;
    YJT_ATOMIC_U32 release;
    YJT_ATOMIC_U32 finished;
} IO_GATE_CTX;

static void blocking_io_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    IO_GATE_CTX* g = (IO_GATE_CTX*)ctx;
    yjt_add_u32(&g->started, 1U);
    while (yjt_load_u32(&g->release) == 0U) {
        platform_sleep(1);
    }
    yjt_add_u32(&g->finished, 1U);
}

static u8 job_test_io_pool_isolation(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 2, false, &state));

    IO_GATE_CTX gate;
    yjt_store_u32(&gate.started, 0U);
    yjt_store_u32(&gate.release, 0U);
    yjt_store_u32(&gate.finished, 0U);

    YJOB_COUNTER io_counter;
    job_counter_init(&io_counter);
    job_dispatch_io(blocking_io_job, &gate, &io_counter, OWNER_ALPHA);
    job_dispatch_io(blocking_io_job, &gate, &io_counter, OWNER_ALPHA);

    // Wait until both IO workers are actively blocked inside blocking_io_job.
    f64 wait_start = platform_get_absolute_time();
    while (yjt_load_u32(&gate.started) < 2U) {
        if (platform_get_absolute_time() - wait_start > 2.0) {
            yjt_store_u32(&gate.release, 1U);
            job_counter_wait(&io_counter);
            test_job_shutdown_pool(state);
            expect_to_be_true(false);
        }
        platform_sleep(1);
    }

    // While all IO workers are saturated and blocked, Frame-Compute parallel_for must finish immediately.
    const u32 n = 4096;
    u64* vals = yallocate_aligned(sizeof(u64) * n, 64, MEMORY_TAG_ARRAY);
    PFOR_SUM_CTX pctx = { vals, 0 };
    yjt_store_u64(&pctx.total, 0ULL);

    f64 p0 = platform_get_absolute_time();
    job_parallel_for(n, 32, pfor_sum_range, &pctx, OWNER_BETA);
    f64 p1 = platform_get_absolute_time();

    expect_should_be(((u64)n * (u64)(n + 1U)) / 2ULL, yjt_load_u64(&pctx.total));
    expect_should_be(0U, yjt_load_u32(&gate.finished));
    expect_to_be_true((p1 - p0) < 0.05);

    // Release IO gate and drain.
    yjt_store_u32(&gate.release, 1U);
    job_counter_wait(&io_counter);
    expect_should_be(2U, yjt_load_u32(&gate.finished));

    yfree(vals);
    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_io_pool_isolation"));
    return true;
}

// ============================================================================
// Test 6: Scoped job_system_quiesce(owner_tag) drains only tagged owner
// ============================================================================

typedef struct LEGACY_TAG_PARAM {
    u32 add;
    YJT_ATOMIC_U32* worker_ran;
} LEGACY_TAG_PARAM;

static YJT_ATOMIC_U32 g_legacy_cb_beta;
static YJT_ATOMIC_U32 g_legacy_cb_gamma;

static b8 legacy_tag_start(void* params, void* result) {
    LEGACY_TAG_PARAM* p = (LEGACY_TAG_PARAM*)params;
    yjt_add_u32(p->worker_ran, p->add);
    *(u32*)result = p->add;
    return true;
}

static void legacy_cb_beta(void* result) {
    yjt_add_u32(&g_legacy_cb_beta, *(u32*)result);
}

static void legacy_cb_gamma(void* result) {
    yjt_add_u32(&g_legacy_cb_gamma, *(u32*)result);
}

// After a quiesce of the only owner, nothing may be left that counts as running, whichever kind of job came last.
static u8 job_test_idle_after_quiesce(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 2, false, &state));
    YJT_ATOMIC_U64 sum;
    yjt_store_u64(&sum, 0ULL);
    YJT_ATOMIC_U32 ran;
    yjt_store_u32(&ran, 0U);
    u32 not_idle = 0;
    for (u32 round = 0; round < 6000; ++round) {
        LEGACY_TAG_PARAM param = { 1, &ran };
        switch (round % 3) {
            case 0: job_dispatch(basic_add_job, &sum, 0, OWNER_ALPHA); break;
            case 1: job_dispatch_io(basic_add_job, &sum, 0, OWNER_ALPHA); break;
            default:
                job_system_submit(job_create_tagged(legacy_tag_start, 0, 0, &param, sizeof(param), sizeof(u32),
                    JOB_TYPE_RESOURCE_LOAD, JOB_PRIORITY_NORMAL, OWNER_ALPHA));
                break;
        }
        job_system_quiesce(OWNER_ALPHA);
        if (!job_system_is_idle()) ++not_idle;
    }
    // The pool goes first: a failed expectation leaves the function, and its workers use the variables above.
    test_job_shutdown_pool(state);
    expect_should_be(0U, not_idle);
    expect_should_be(4000ULL, yjt_load_u64(&sum));
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_idle_after_quiesce"));
    return true;
}

static u8 job_test_owner_tag_quiesce(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 2, false, &state));

    IO_GATE_CTX gate_a;
    yjt_store_u32(&gate_a.started, 0U);
    yjt_store_u32(&gate_a.release, 0U);
    yjt_store_u32(&gate_a.finished, 0U);

    // Block OWNER_ALPHA on one IO worker (leaving the other IO worker free for OWNER_BETA).
    job_dispatch_io(blocking_io_job, &gate_a, 0, OWNER_ALPHA);
    f64 t0 = platform_get_absolute_time();
    while (yjt_load_u32(&gate_a.started) < 1U && (platform_get_absolute_time() - t0) < 2.0) {
        platform_sleep(1);
    }
    expect_should_be(1U, yjt_load_u32(&gate_a.started));

    // Dispatch mixed Frame + IO + Legacy jobs under OWNER_BETA and a legacy job under OWNER_GAMMA.
    YJT_ATOMIC_U64 beta_frame_sum;
    YJT_ATOMIC_U64 beta_io_sum;
    YJT_ATOMIC_U32 beta_legacy_ran;
    YJT_ATOMIC_U32 gamma_legacy_ran;
    yjt_store_u64(&beta_frame_sum, 0ULL);
    yjt_store_u64(&beta_io_sum, 0ULL);
    yjt_store_u32(&beta_legacy_ran, 0U);
    yjt_store_u32(&gamma_legacy_ran, 0U);
    yjt_store_u32(&g_legacy_cb_beta, 0U);
    yjt_store_u32(&g_legacy_cb_gamma, 0U);

    for (u32 i = 0; i < 64; ++i) {
        job_dispatch(basic_add_job, &beta_frame_sum, 0, OWNER_BETA);
    }
    for (u32 i = 0; i < 8; ++i) {
        job_dispatch_io(basic_add_job, &beta_io_sum, 0, OWNER_BETA);
    }
    LEGACY_TAG_PARAM bp = { 42, &beta_legacy_ran };
    job_system_submit(job_create_tagged(
        legacy_tag_start, legacy_cb_beta, 0, &bp, sizeof(bp), sizeof(u32),
        JOB_TYPE_RESOURCE_LOAD, JOB_PRIORITY_NORMAL, OWNER_BETA));

    LEGACY_TAG_PARAM gp = { 7, &gamma_legacy_ran };
    job_system_submit(job_create_tagged(
        legacy_tag_start, legacy_cb_gamma, 0, &gp, sizeof(gp), sizeof(u32),
        JOB_TYPE_RESOURCE_LOAD, JOB_PRIORITY_NORMAL, OWNER_GAMMA));

    // Quiesce ONLY OWNER_BETA: must finish all BETA work + callback while ALPHA stays blocked!
    job_system_quiesce(OWNER_BETA);
    expect_should_be(64ULL, yjt_load_u64(&beta_frame_sum));
    expect_should_be(8ULL, yjt_load_u64(&beta_io_sum));
    expect_should_be(42U, yjt_load_u32(&beta_legacy_ran));
    expect_should_be(42U, yjt_load_u32(&g_legacy_cb_beta));
    expect_should_be(0U, yjt_load_u32(&gate_a.finished));
    expect_should_be(0U, yjt_load_u32(&g_legacy_cb_gamma));

    // Quiesce OWNER_GAMMA separately.
    job_system_quiesce(OWNER_GAMMA);
    expect_should_be(7U, yjt_load_u32(&gamma_legacy_ran));
    expect_should_be(7U, yjt_load_u32(&g_legacy_cb_gamma));
    expect_should_be(0U, yjt_load_u32(&gate_a.finished));

    // Finally unblock OWNER_ALPHA and quiesce it.
    yjt_store_u32(&gate_a.release, 1U);
    job_system_quiesce(OWNER_ALPHA);
    expect_should_be(1U, yjt_load_u32(&gate_a.finished));
    expect_to_be_true(job_system_is_idle());

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_owner_tag_quiesce"));
    return true;
}

// ============================================================================
// Test 8: Idle wakeup latency (< 1 ms, no 10 ms sleep lag) & zero idle spin
// ============================================================================

static int cmp_f64(const void* a, const void* b) {
    f64 da = *(const f64*)a;
    f64 db = *(const f64*)b;
    return (da > db) - (da < db);
}

static u8 job_test_idle_wakeup_and_zero_spin(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 1, false, &state));

    // Allow workers to park cleanly.
    platform_sleep(10);

    f64 latencies_us[20];
    YJT_ATOMIC_U64 sink;
    yjt_store_u64(&sink, 0ULL);

    for (u32 i = 0; i < 20; ++i) {
        platform_sleep(2);
        YJOB_COUNTER c;
        job_counter_init(&c);
        f64 t0 = platform_get_absolute_time();
        job_dispatch(basic_add_job, &sink, &c, YJOB_OWNER_NONE);
        job_counter_wait(&c);
        f64 t1 = platform_get_absolute_time();
        latencies_us[i] = (t1 - t0) * 1000000.0;
    }

    qsort(latencies_us, 20, sizeof(f64), cmp_f64);
    f64 median_us = latencies_us[10];
    f64 p95_us = latencies_us[19];
    PRINT_INFO("[JOB BENCH] Idle wakeup latency: median=%.1f us, max=%.1f us (old polling: ~5000-10000 us)",
               median_us, p95_us);
    expect_should_be(20ULL, yjt_load_u64(&sink));
    expect_to_be_true(median_us < 1000.0);

#if defined(YPLATFORM_LINUX)
    // Verify zero busy-spin across 50 ms idle window.
    platform_sleep(5);
    struct timespec cpu_before = {0}, cpu_after = {0};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_before);
    platform_sleep(50);
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_after);
    f64 cpu_ms = (f64)(cpu_after.tv_sec - cpu_before.tv_sec) * 1000.0 +
                 (f64)(cpu_after.tv_nsec - cpu_before.tv_nsec) / 1000000.0;
    PRINT_INFO("[JOB BENCH] Idle CPU time over 50 ms wall: %.3f ms (all threads)", cpu_ms);
    expect_to_be_true(cpu_ms < 10.0);
#endif

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_idle_wakeup_and_zero_spin"));
    return true;
}
#endif

// ============================================================================
// Test 7: Legacy API compatibility (priority, success/fail, drain, stop)
// ============================================================================

typedef struct LEGACY_COMPAT_PARAM {
    b8 should_succeed;
    u32 value;
} LEGACY_COMPAT_PARAM;

static YJT_ATOMIC_U32 g_legacy_ok_sum;
static YJT_ATOMIC_U32 g_legacy_fail_sum;

static b8 legacy_compat_start(void* params, void* result) {
    LEGACY_COMPAT_PARAM* p = (LEGACY_COMPAT_PARAM*)params;
    *(u32*)result = p->value;
    return p->should_succeed;
}

static void legacy_compat_ok(void* result) {
    yjt_add_u32(&g_legacy_ok_sum, *(u32*)result);
}

static void legacy_compat_fail(void* result) {
    yjt_add_u32(&g_legacy_fail_sum, *(u32*)result);
}

static u8 job_test_legacy_compatibility(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(2, 1, false, &state));

    yjt_store_u32(&g_legacy_ok_sum, 0U);
    yjt_store_u32(&g_legacy_fail_sum, 0U);

    LEGACY_COMPAT_PARAM p1 = { true, 10 };
    LEGACY_COMPAT_PARAM p2 = { false, 5 };
    LEGACY_COMPAT_PARAM p3 = { true, 20 };

    job_system_submit(job_create(legacy_compat_start, legacy_compat_ok, legacy_compat_fail, &p1, sizeof(p1), sizeof(u32)));
    job_system_submit(job_create_type(legacy_compat_start, legacy_compat_ok, legacy_compat_fail, &p2, sizeof(p2), sizeof(u32), JOB_TYPE_RESOURCE_LOAD));
    job_system_submit(job_create_priority(legacy_compat_start, legacy_compat_ok, legacy_compat_fail, &p3, sizeof(p3), sizeof(u32), JOB_TYPE_GPU_RESOURCE, JOB_PRIORITY_HIGH));

    job_system_drain();
    expect_should_be(30U, yjt_load_u32(&g_legacy_ok_sum));
    expect_should_be(5U, yjt_load_u32(&g_legacy_fail_sum));
    expect_to_be_true(job_system_is_idle());

    // Stop drops subsequent submissions cleanly without leaking param_data/result_data.
    job_system_stop();
    job_system_submit(job_create(legacy_compat_start, legacy_compat_ok, legacy_compat_fail, &p1, sizeof(p1), sizeof(u32)));
    expect_should_be(30U, yjt_load_u32(&g_legacy_ok_sum));

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_legacy_compatibility"));
    return true;
}

// ============================================================================
// Test 9: Runtime single_threaded = true mode
// ============================================================================

static u8 job_test_single_threaded_mode(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* state = 0;
    expect_to_be_true(test_job_init_pool(0, 0, true, &state));

    expect_to_be_true(job_system_is_single_threaded());
    expect_should_be(0U, job_system_worker_count());
    expect_should_be(0U, job_system_io_worker_count());
    expect_should_be(0U, job_system_worker_index());

    YJT_ATOMIC_U64 sum;
    yjt_store_u64(&sum, 0ULL);
    YJOB_COUNTER c;
    job_counter_init(&c);
    for (u32 i = 0; i < 100; ++i) {
        job_dispatch(basic_add_job, &sum, &c, OWNER_ALPHA);
        job_dispatch_io(basic_add_job, &sum, &c, OWNER_ALPHA);
    }
    job_counter_wait(&c);
    expect_should_be(200ULL, yjt_load_u64(&sum));

    u64 vals[64];
    PFOR_SUM_CTX pctx = { vals, 0 };
    yjt_store_u64(&pctx.total, 0ULL);
    job_parallel_for(64, 4, pfor_sum_range, &pctx, OWNER_ALPHA);
    expect_should_be((64ULL * 65ULL) / 2ULL, yjt_load_u64(&pctx.total));

    yjt_store_u32(&g_legacy_ok_sum, 0U);
    LEGACY_COMPAT_PARAM p = { true, 99 };
    job_system_submit(job_create_tagged(legacy_compat_start, legacy_compat_ok, 0, &p, sizeof(p), sizeof(u32), JOB_TYPE_RESOURCE_LOAD, JOB_PRIORITY_NORMAL, OWNER_BETA));
    expect_to_be_false(job_system_is_idle());
    job_system_quiesce(OWNER_BETA);
    expect_should_be(99U, yjt_load_u32(&g_legacy_ok_sum));
    expect_to_be_true(job_system_is_idle());

    test_job_shutdown_pool(state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "job_test_single_threaded_mode"));
    return true;
}

void job_system_register_tests(void) {
    test_manager_register_test(job_test_basic_dispatch_and_inline, "job_system: basic dispatch, inline 32B payload, and counter");
    test_manager_register_test(job_test_zero_alloc_10k_fork_join_and_pfor, "job_system: 10k fork-join + parallel_for zero heap allocs");
    test_manager_register_test(job_test_nested_counter_single_worker, "job_system: nested YJOB_COUNTER wait-while-helping (1 worker)");
    test_manager_register_test(job_test_work_stealing_stress, "job_system: work-stealing & overflow stress (25k jobs)");
#if YJOB_TEST_THREADED
    test_manager_register_test(job_test_io_pool_isolation, "job_system: Background/I/O isolation from Frame-Compute");
    test_manager_register_test(job_test_owner_tag_quiesce, "job_system: owner_tag scoped job_system_quiesce");
    test_manager_register_test(job_test_idle_after_quiesce, "job_system: idle right after job_system_quiesce");
    test_manager_register_test(job_test_idle_wakeup_and_zero_spin, "job_system: idle wakeup latency and zero idle spin");
#endif
    test_manager_register_test(job_test_legacy_compatibility, "job_system: legacy API compatibility and stop drop");
    test_manager_register_test(job_test_single_threaded_mode, "job_system: runtime single_threaded inline mode");
}
