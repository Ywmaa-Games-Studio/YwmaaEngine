#include "job_system.h"

#include "core/frame_data.h"
#include "core/logger.h"
#include "core/thread_profiler.h"
#include "core/ymemory.h"
#include "core/ythread_park.h"
#include "data_structures/ring_queue.h"

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define YJOB_SINGLE_THREADED_ONLY 1
#endif

#define YJOB_MAX_FRAME_WORKERS 16U
#define YJOB_MAX_IO_WORKERS 4U
#define YJOB_DEQUE_CAPACITY 2048U
#define YJOB_DEQUE_MASK (YJOB_DEQUE_CAPACITY - 1U)
#define YJOB_FRAME_INJECT_CAPACITY 16384U
#define YJOB_IO_QUEUE_CAPACITY 4096U
#define YJOB_LEGACY_QUEUE_CAPACITY 8192U
#define YJOB_MAX_RESULTS 4096U
#define YJOB_OWNER_TABLE_SIZE 512U
#define YJOB_OWNER_TABLE_MASK (YJOB_OWNER_TABLE_SIZE - 1U)
#define YJOB_OWNER_PROBE_LIMIT 64U

#define YJOB_COUNTER_COUNT_MASK 0x7FFFFFFFU
#define YJOB_COUNTER_WAITER_BIT 0x80000000U

#define YJOB_FLAG_NONE 0U
#define YJOB_FLAG_RANGE 1U
#define YJOB_FLAG_INLINE_DATA 2U
#define YJOB_FLAG_PFOR_SPLIT 4U

typedef union YJOB_ENTRY {
    PFN_JOB_FUNC func;
    PFN_JOB_RANGE range;
} YJOB_ENTRY;

typedef struct YJOB_PFOR_INLINE {
    PFN_JOB_RANGE fn;
    void* ctx;
    u32 grain;
    u32 pad;
} YJOB_PFOR_INLINE;

STATIC_ASSERT(sizeof(YJOB_PFOR_INLINE) <= YJOB_INLINE_MAX_BYTES, "YJOB_PFOR_INLINE must fit inside YJOB_DESC inline_data.");

typedef struct YJOB_DESC {
    YJOB_ENTRY entry;
    YJOB_COUNTER* counter;
    u32 owner_tag;
    u32 range_start;
    u32 range_end;
    u16 flags;
    u16 inline_size;
    union {
        void* ctx;
        u8 inline_data[YJOB_INLINE_MAX_BYTES];
    } payload;
} YJOB_DESC;

STATIC_ASSERT(sizeof(YJOB_DESC) <= 64, "YJOB_DESC must fit in a 64-byte cache line.");

typedef struct JOB_RESULT_ENTRY {
    b8 occupied;
    u32 owner_tag;
    PFN_JOB_ON_COMPLETE callback;
    u32 param_size;
    void* params;
} JOB_RESULT_ENTRY;

static void job_drop_legacy(JOB_INFO* info) {
    if (info->param_data) {
        yfree(info->param_data);
        info->param_data = 0;
    }
    if (info->result_data) {
        yfree(info->result_data);
        info->result_data = 0;
    }
}

#if defined(YJOB_SINGLE_THREADED_ONLY)

// ============================================================================
// Compile-time single-threaded fallback (no atomics, no threads, no mutexes)
// ============================================================================

typedef struct YJOB_ST_OWNER_SLOT {
    u32 tag;
    u32 active;
} YJOB_ST_OWNER_SLOT;

typedef struct JOB_SYSTEM_STATE {
    b8 running;
    b8 stopping;
    u32 legacy_active;
    u32 result_count;
    RING_QUEUE low_priority_queue;
    RING_QUEUE normal_priority_queue;
    RING_QUEUE high_priority_queue;
    JOB_RESULT_ENTRY* pending_results;
    YJOB_ST_OWNER_SLOT owner_table[YJOB_OWNER_TABLE_SIZE];
    u32 overflow_active;
} JOB_SYSTEM_STATE;

static JOB_SYSTEM_STATE* state_ptr;

static YJOB_ST_OWNER_SLOT* st_owner_find_or_create(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return 0;
    }
    u32 idx = (tag * 2654435761U) & YJOB_OWNER_TABLE_MASK;
    for (u32 probe = 0; probe < YJOB_OWNER_PROBE_LIMIT; ++probe) {
        YJOB_ST_OWNER_SLOT* s = &state_ptr->owner_table[(idx + probe) & YJOB_OWNER_TABLE_MASK];
        if (s->tag == tag) {
            return s;
        }
        if (s->tag == YJOB_OWNER_NONE) {
            s->tag = tag;
            return s;
        }
    }
    return 0;
}

static void st_owner_inc(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return;
    }
    YJOB_ST_OWNER_SLOT* s = st_owner_find_or_create(tag);
    if (s) {
        s->active++;
    } else {
        state_ptr->overflow_active++;
    }
}

static void st_owner_dec(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return;
    }
    YJOB_ST_OWNER_SLOT* s = st_owner_find_or_create(tag);
    if (s) {
        if (s->active > 0) {
            s->active--;
        }
    } else if (state_ptr->overflow_active > 0) {
        state_ptr->overflow_active--;
    }
}

static u32 st_owner_active(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return 0;
    }
    u32 idx = (tag * 2654435761U) & YJOB_OWNER_TABLE_MASK;
    for (u32 probe = 0; probe < YJOB_OWNER_PROBE_LIMIT; ++probe) {
        YJOB_ST_OWNER_SLOT* s = &state_ptr->owner_table[(idx + probe) & YJOB_OWNER_TABLE_MASK];
        if (s->tag == tag) {
            return s->active;
        }
        if (s->tag == YJOB_OWNER_NONE) {
            return 0;
        }
    }
    return state_ptr->overflow_active;
}

static void st_store_result(PFN_JOB_ON_COMPLETE callback, u32 param_size, void* params, u32 owner_tag) {
    for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
        if (!state_ptr->pending_results[i].occupied) {
            JOB_RESULT_ENTRY* slot = &state_ptr->pending_results[i];
            slot->occupied = true;
            slot->owner_tag = owner_tag;
            slot->callback = callback;
            slot->param_size = param_size;
            if (param_size > 0 && params) {
                slot->params = yallocate_aligned(param_size, 8, MEMORY_TAG_JOB);
                if (slot->params) {
                    ycopy_memory(slot->params, params, param_size);
                } else {
                    slot->param_size = 0;
                }
            } else {
                slot->params = 0;
            }
            state_ptr->result_count++;
            return;
        }
    }
    PRINT_ERROR("job_system: pending_results ring full; dropping legacy completion callback.");
    if (state_ptr->legacy_active > 0) {
        state_ptr->legacy_active--;
    }
    st_owner_dec(owner_tag);
}

static void st_execute_legacy(JOB_INFO* info) {
    b8 ok = info->entry_point ? info->entry_point(info->param_data, info->result_data) : false;
    PFN_JOB_ON_COMPLETE cb = ok ? info->on_success : info->on_fail;
    if (cb) {
        st_store_result(cb, info->result_data_size, info->result_data, info->owner_tag);
    } else {
        if (state_ptr->legacy_active > 0) {
            state_ptr->legacy_active--;
        }
        st_owner_dec(info->owner_tag);
    }
    job_drop_legacy(info);
}

static b8 st_dequeue_legacy_matching(RING_QUEUE* queue, u32 owner_tag, b8 match_all, JOB_INFO* out_info) {
    u32 len = queue->length;
    for (u32 i = 0; i < len; ++i) {
        JOB_INFO item;
        if (!ring_queue_dequeue(queue, &item)) {
            break;
        }
        if (match_all || item.owner_tag == owner_tag) {
            *out_info = item;
            return true;
        }
        ring_queue_enqueue(queue, &item);
    }
    return false;
}

static void st_flush_results(u32 owner_tag, b8 match_all) {
    if (!state_ptr || state_ptr->result_count == 0) {
        return;
    }
    for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
        JOB_RESULT_ENTRY* slot = &state_ptr->pending_results[i];
        if (!slot->occupied) {
            continue;
        }
        if (!match_all && slot->owner_tag != owner_tag) {
            continue;
        }
        JOB_RESULT_ENTRY entry = *slot;
        slot->occupied = false;
        slot->owner_tag = 0;
        slot->callback = 0;
        slot->param_size = 0;
        slot->params = 0;
        if (state_ptr->result_count > 0) {
            state_ptr->result_count--;
        }
        if (entry.callback) {
            entry.callback(entry.params);
        }
        if (entry.params) {
            yfree(entry.params);
        }
        if (state_ptr->legacy_active > 0) {
            state_ptr->legacy_active--;
        }
        st_owner_dec(entry.owner_tag);
    }
}

void job_counter_init(YJOB_COUNTER* counter) {
    if (counter) {
        counter->value = 0;
    }
}

u32 job_counter_value(const YJOB_COUNTER* counter) {
    return counter ? (counter->value & YJOB_COUNTER_COUNT_MASK) : 0;
}

void job_counter_wait(YJOB_COUNTER* counter) {
    (void)counter;
}

void job_dispatch(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag) {
    (void)counter;
    (void)owner_tag;
    if (fn) {
        fn(ctx, 0);
    }
}

void job_dispatch_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag) {
    (void)counter;
    (void)owner_tag;
    if (!fn) {
        return;
    }
    u8 buf[YJOB_INLINE_MAX_BYTES];
    u16 n = inline_size > YJOB_INLINE_MAX_BYTES ? YJOB_INLINE_MAX_BYTES : inline_size;
    if (n > 0 && inline_data) {
        ycopy_memory(buf, inline_data, n);
    }
    fn(n > 0 ? (void*)buf : 0, 0);
}

void job_dispatch_io(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag) {
    job_dispatch(fn, ctx, counter, owner_tag);
}

void job_dispatch_io_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag) {
    job_dispatch_inline(fn, inline_data, inline_size, counter, owner_tag);
}

void job_parallel_for(u32 count, u32 grain, PFN_JOB_RANGE fn, void* ctx, u32 owner_tag) {
    (void)grain;
    (void)owner_tag;
    if (count > 0 && fn) {
        fn(0, count, ctx, 0);
    }
}

u32 job_system_worker_count(void) {
    return 0;
}

u32 job_system_io_worker_count(void) {
    return 0;
}

u32 job_system_worker_index(void) {
    return 0;
}

b8 job_system_is_single_threaded(void) {
    return true;
}

b8 job_system_set_force_single_threaded(b8 force_single_threaded) {
    (void)force_single_threaded;
    return true;
}

b8 job_system_init(u64* job_system_memory_requirement, void* state, void* config) {
    (void)config;
    *job_system_memory_requirement = sizeof(JOB_SYSTEM_STATE);
    if (!state) {
        return true;
    }
    yzero_memory(state, sizeof(JOB_SYSTEM_STATE));
    state_ptr = (JOB_SYSTEM_STATE*)state;
    state_ptr->running = true;

    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->low_priority_queue);
    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->normal_priority_queue);
    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->high_priority_queue);
    state_ptr->pending_results = yallocate_aligned(sizeof(JOB_RESULT_ENTRY) * YJOB_MAX_RESULTS, 8, MEMORY_TAG_JOB);
    if (!state_ptr->pending_results) {
        return false;
    }
    return true;
}

void job_system_shutdown(void* state) {
    (void)state;
    if (!state_ptr) {
        return;
    }
    state_ptr->running = false;
    JOB_INFO info;
    while (st_dequeue_legacy_matching(&state_ptr->high_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
    }
    while (st_dequeue_legacy_matching(&state_ptr->normal_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
    }
    while (st_dequeue_legacy_matching(&state_ptr->low_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
    }
    if (state_ptr->pending_results) {
        for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
            if (state_ptr->pending_results[i].occupied && state_ptr->pending_results[i].params) {
                yfree(state_ptr->pending_results[i].params);
            }
        }
        yfree(state_ptr->pending_results);
        state_ptr->pending_results = 0;
    }
    ring_queue_destroy(&state_ptr->low_priority_queue);
    ring_queue_destroy(&state_ptr->normal_priority_queue);
    ring_queue_destroy(&state_ptr->high_priority_queue);
    state_ptr = 0;
}

b8 job_system_update(void* state, const struct FRAME_DATA* p_frame_data) {
    (void)state;
    (void)p_frame_data;
    if (!state_ptr || !state_ptr->running) {
        return false;
    }
    JOB_INFO info;
    while (st_dequeue_legacy_matching(&state_ptr->high_priority_queue, 0, true, &info)) {
        st_execute_legacy(&info);
    }
    while (st_dequeue_legacy_matching(&state_ptr->normal_priority_queue, 0, true, &info)) {
        st_execute_legacy(&info);
    }
    while (st_dequeue_legacy_matching(&state_ptr->low_priority_queue, 0, true, &info)) {
        st_execute_legacy(&info);
    }
    st_flush_results(0, true);
    return true;
}

b8 job_system_is_idle(void) {
    if (!state_ptr || !state_ptr->running) {
        return true;
    }
    return state_ptr->legacy_active == 0 && state_ptr->result_count == 0;
}

void job_system_drain(void) {
    if (!state_ptr || !state_ptr->running) {
        return;
    }
    while (!job_system_is_idle()) {
        job_system_update(state_ptr, 0);
    }
}

void job_system_quiesce(u32 owner_tag) {
    if (!state_ptr || !state_ptr->running) {
        return;
    }
    if (owner_tag == YJOB_OWNER_NONE) {
        job_system_drain();
        return;
    }
    while (st_owner_active(owner_tag) > 0) {
        b8 did_work = false;
        JOB_INFO info;
        while (st_dequeue_legacy_matching(&state_ptr->high_priority_queue, owner_tag, false, &info)) {
            st_execute_legacy(&info);
            did_work = true;
        }
        while (st_dequeue_legacy_matching(&state_ptr->normal_priority_queue, owner_tag, false, &info)) {
            st_execute_legacy(&info);
            did_work = true;
        }
        while (st_dequeue_legacy_matching(&state_ptr->low_priority_queue, owner_tag, false, &info)) {
            st_execute_legacy(&info);
            did_work = true;
        }
        st_flush_results(owner_tag, false);
        if (!did_work && st_owner_active(owner_tag) > 0) {
            break;
        }
    }
}

void job_system_stop(void) {
    if (!state_ptr || !state_ptr->running) {
        return;
    }
    state_ptr->stopping = true;
    JOB_INFO info;
    while (st_dequeue_legacy_matching(&state_ptr->high_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
        if (state_ptr->legacy_active > 0) state_ptr->legacy_active--;
        st_owner_dec(info.owner_tag);
    }
    while (st_dequeue_legacy_matching(&state_ptr->normal_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
        if (state_ptr->legacy_active > 0) state_ptr->legacy_active--;
        st_owner_dec(info.owner_tag);
    }
    while (st_dequeue_legacy_matching(&state_ptr->low_priority_queue, 0, true, &info)) {
        job_drop_legacy(&info);
        if (state_ptr->legacy_active > 0) state_ptr->legacy_active--;
        st_owner_dec(info.owner_tag);
    }
    job_system_drain();
}

void job_system_submit(JOB_INFO info) {
    if (!state_ptr || state_ptr->stopping) {
        job_drop_legacy(&info);
        return;
    }
    RING_QUEUE* queue = &state_ptr->normal_priority_queue;
    if (info.priority == JOB_PRIORITY_HIGH) {
        queue = &state_ptr->high_priority_queue;
    } else if (info.priority == JOB_PRIORITY_LOW) {
        queue = &state_ptr->low_priority_queue;
    }
    state_ptr->legacy_active++;
    st_owner_inc(info.owner_tag);
    ring_queue_enqueue(queue, &info);
}

#else

// ============================================================================
// Multi-threaded Zero-Alloc Work-Stealing Implementation
// ============================================================================

#include "core/ymutex.h"
#include "core/ythread.h"
#include <stdatomic.h>

#if defined(YPLATFORM_LINUX)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(YPLATFORM_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(YPLATFORM_APPLE)
#include <pthread/qos.h>
#endif

// --- Lock-free Vyukov Bounded MPMC Queue ---

typedef struct YJOB_MPMC_SLOT {
    _Alignas(64) _Atomic u64 sequence;
    YJOB_DESC desc;
} YJOB_MPMC_SLOT;

typedef struct YJOB_MPMC_QUEUE {
    YJOB_MPMC_SLOT* slots;
    u64 mask;
    u32 capacity;
    _Alignas(64) _Atomic u64 enqueue_pos;
    _Alignas(64) _Atomic u64 dequeue_pos;
} YJOB_MPMC_QUEUE;

static b8 mpmc_init(YJOB_MPMC_QUEUE* q, u32 capacity) {
    q->capacity = capacity;
    q->mask = (u64)(capacity - 1U);
    q->slots = yallocate_aligned(sizeof(YJOB_MPMC_SLOT) * capacity, 64, MEMORY_TAG_JOB);
    if (!q->slots) {
        return false;
    }
    for (u32 i = 0; i < capacity; ++i) {
        atomic_init(&q->slots[i].sequence, (u64)i);
    }
    atomic_init(&q->enqueue_pos, 0ULL);
    atomic_init(&q->dequeue_pos, 0ULL);
    return true;
}

static void mpmc_destroy(YJOB_MPMC_QUEUE* q) {
    if (q->slots) {
        yfree(q->slots);
        q->slots = 0;
    }
    q->capacity = 0;
    q->mask = 0;
}

static b8 mpmc_push(YJOB_MPMC_QUEUE* q, const YJOB_DESC* desc) {
    u64 pos = atomic_load_explicit(&q->enqueue_pos, memory_order_relaxed);
    for (;;) {
        YJOB_MPMC_SLOT* slot = &q->slots[pos & q->mask];
        u64 seq = atomic_load_explicit(&slot->sequence, memory_order_acquire);
        i64 diff = (i64)seq - (i64)pos;
        if (diff == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &q->enqueue_pos, &pos, pos + 1ULL, memory_order_relaxed, memory_order_relaxed)) {
                slot->desc = *desc;
                atomic_store_explicit(&slot->sequence, pos + 1ULL, memory_order_release);
                return true;
            }
        } else if (diff < 0) {
            return false;
        } else {
            pos = atomic_load_explicit(&q->enqueue_pos, memory_order_relaxed);
        }
    }
}

static b8 mpmc_pop(YJOB_MPMC_QUEUE* q, YJOB_DESC* out_desc) {
    u64 pos = atomic_load_explicit(&q->dequeue_pos, memory_order_relaxed);
    for (;;) {
        YJOB_MPMC_SLOT* slot = &q->slots[pos & q->mask];
        u64 seq = atomic_load_explicit(&slot->sequence, memory_order_acquire);
        i64 diff = (i64)seq - (i64)(pos + 1ULL);
        if (diff == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &q->dequeue_pos, &pos, pos + 1ULL, memory_order_relaxed, memory_order_relaxed)) {
                *out_desc = slot->desc;
                atomic_store_explicit(&slot->sequence, pos + q->mask + 1ULL, memory_order_release);
                return true;
            }
        } else if (diff < 0) {
            return false;
        } else {
            pos = atomic_load_explicit(&q->dequeue_pos, memory_order_relaxed);
        }
    }
}

static b8 mpmc_is_empty(const YJOB_MPMC_QUEUE* q) {
    u64 pos = atomic_load_explicit(&q->dequeue_pos, memory_order_relaxed);
    const YJOB_MPMC_SLOT* slot = &q->slots[pos & q->mask];
    u64 seq = atomic_load_explicit(&slot->sequence, memory_order_acquire);
    return ((i64)seq - (i64)(pos + 1ULL)) < 0;
}

// --- Chase-Lev Work-Stealing Deque with Pre-Allocated 64B Descriptor Slab ---

typedef struct YJOB_WORKER_DEQUE {
    _Alignas(64) _Atomic i64 top;
    _Alignas(64) _Atomic i64 bottom;
    _Alignas(64) _Atomic u32 remote_free_head;
    _Atomic u32* slots;
    YJOB_DESC* slab;
    u32* next_free;
    u32 local_free_head;
    u32 rng_state;
} YJOB_WORKER_DEQUE;

static b8 deque_init(YJOB_WORKER_DEQUE* d, u32 seed) {
    atomic_init(&d->top, 0);
    atomic_init(&d->bottom, 0);
    atomic_init(&d->remote_free_head, INVALID_ID);
    d->slots = yallocate_aligned(sizeof(_Atomic u32) * YJOB_DEQUE_CAPACITY, 64, MEMORY_TAG_JOB);
    d->slab = yallocate_aligned(sizeof(YJOB_DESC) * YJOB_DEQUE_CAPACITY, 64, MEMORY_TAG_JOB);
    d->next_free = yallocate_aligned(sizeof(u32) * YJOB_DEQUE_CAPACITY, 64, MEMORY_TAG_JOB);
    if (!d->slots || !d->slab || !d->next_free) {
        if (d->slots) yfree(d->slots);
        if (d->slab) yfree(d->slab);
        if (d->next_free) yfree(d->next_free);
        d->slots = 0;
        d->slab = 0;
        d->next_free = 0;
        return false;
    }
    for (u32 i = 0; i < YJOB_DEQUE_CAPACITY; ++i) {
        atomic_init(&d->slots[i], INVALID_ID);
        d->next_free[i] = (i + 1U < YJOB_DEQUE_CAPACITY) ? (i + 1U) : INVALID_ID;
    }
    d->local_free_head = 0U;
    d->rng_state = seed ? seed : 0x9E3779B9U;
    return true;
}

static void deque_destroy(YJOB_WORKER_DEQUE* d) {
    if (d->slots) {
        yfree(d->slots);
        d->slots = 0;
    }
    if (d->slab) {
        yfree(d->slab);
        d->slab = 0;
    }
    if (d->next_free) {
        yfree(d->next_free);
        d->next_free = 0;
    }
}

static u32 deque_alloc_slot(YJOB_WORKER_DEQUE* d) {
    if (d->local_free_head == INVALID_ID) {
        u32 remote = atomic_exchange_explicit(&d->remote_free_head, INVALID_ID, memory_order_acquire);
        d->local_free_head = remote;
    }
    u32 idx = d->local_free_head;
    if (idx != INVALID_ID) {
        d->local_free_head = d->next_free[idx];
    }
    return idx;
}

static void deque_free_local(YJOB_WORKER_DEQUE* d, u32 idx) {
    d->next_free[idx] = d->local_free_head;
    d->local_free_head = idx;
}

static void deque_free_remote(YJOB_WORKER_DEQUE* d, u32 idx) {
    u32 head = atomic_load_explicit(&d->remote_free_head, memory_order_relaxed);
    do {
        d->next_free[idx] = head;
    } while (!atomic_compare_exchange_weak_explicit(
        &d->remote_free_head, &head, idx, memory_order_release, memory_order_relaxed));
}

static b8 deque_push(YJOB_WORKER_DEQUE* d, const YJOB_DESC* desc) {
    i64 b = atomic_load_explicit(&d->bottom, memory_order_relaxed);
    i64 t = atomic_load_explicit(&d->top, memory_order_acquire);
    if (b - t >= (i64)YJOB_DEQUE_CAPACITY) {
        return false;
    }
    u32 idx = deque_alloc_slot(d);
    if (idx == INVALID_ID) {
        return false;
    }
    d->slab[idx] = *desc;
    atomic_store_explicit(&d->slots[(u64)b & YJOB_DEQUE_MASK], idx, memory_order_relaxed);
    atomic_store_explicit(&d->bottom, b + 1, memory_order_release);
    return true;
}

static b8 deque_pop(YJOB_WORKER_DEQUE* d, YJOB_DESC* out_desc) {
    i64 b = atomic_load_explicit(&d->bottom, memory_order_relaxed) - 1;
    atomic_store_explicit(&d->bottom, b, memory_order_seq_cst);
    i64 t = atomic_load_explicit(&d->top, memory_order_seq_cst);
    if (t <= b) {
        u32 idx = atomic_load_explicit(&d->slots[(u64)b & YJOB_DEQUE_MASK], memory_order_relaxed);
        if (t == b) {
            if (!atomic_compare_exchange_strong_explicit(
                    &d->top, &t, t + 1, memory_order_seq_cst, memory_order_relaxed)) {
                atomic_store_explicit(&d->bottom, b + 1, memory_order_relaxed);
                return false;
            }
            atomic_store_explicit(&d->bottom, b + 1, memory_order_relaxed);
        }
        *out_desc = d->slab[idx];
        deque_free_local(d, idx);
        return true;
    }
    atomic_store_explicit(&d->bottom, b + 1, memory_order_relaxed);
    return false;
}

static b8 deque_steal(YJOB_WORKER_DEQUE* d, YJOB_DESC* out_desc) {
    i64 t = atomic_load_explicit(&d->top, memory_order_seq_cst);
    i64 b = atomic_load_explicit(&d->bottom, memory_order_acquire);
    if (t < b) {
        u32 idx = atomic_load_explicit(&d->slots[(u64)t & YJOB_DEQUE_MASK], memory_order_relaxed);
        if (atomic_compare_exchange_strong_explicit(
                &d->top, &t, t + 1, memory_order_seq_cst, memory_order_relaxed)) {
            *out_desc = d->slab[idx];
            deque_free_remote(d, idx);
            return true;
        }
    }
    return false;
}

static b8 deque_has_work(const YJOB_WORKER_DEQUE* d) {
    i64 t = atomic_load_explicit(&d->top, memory_order_relaxed);
    i64 b = atomic_load_explicit(&d->bottom, memory_order_acquire);
    return t < b;
}

static u32 xorshift32(u32* state) {
    u32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

// --- Owner Tag Table & Worker Structs ---

typedef struct YJOB_OWNER_SLOT {
    _Atomic u32 tag;
    _Atomic u32 active;
    _Atomic u32 waiters;
} YJOB_OWNER_SLOT;

typedef struct YJOB_WORKER_THREAD {
    u8 index;
    YTHREAD thread;
    YJOB_WORKER_DEQUE deque;
} YJOB_WORKER_THREAD;

typedef struct YJOB_IO_THREAD {
    u8 index;
    YTHREAD thread;
} YJOB_IO_THREAD;

typedef struct JOB_SYSTEM_STATE {
    _Atomic b8 running;
    _Atomic b8 stopping;
    b8 single_threaded;

    u8 frame_worker_count;
    u8 io_worker_count;
    b8 pin_frame_workers;
    b8 pin_io_workers;
    CPU_AFFINITY_MASK frame_affinity;
    CPU_AFFINITY_MASK io_affinity;

    YJOB_WORKER_THREAD frame_workers[YJOB_MAX_FRAME_WORKERS];
    YJOB_IO_THREAD io_workers[YJOB_MAX_IO_WORKERS];

    // Isolated lock-free MPMC queues
    YJOB_MPMC_QUEUE frame_inject;
    YJOB_MPMC_QUEUE io_queue;

    // OS park/unpark primitives (zero busy-spin)
    YTHREAD_PARK frame_park;
    YTHREAD_PARK io_park;
    YTHREAD_PARK counter_park;

    _Alignas(64) _Atomic u32 frame_sleeping;
    _Alignas(64) _Atomic u32 io_sleeping;
    _Alignas(64) _Atomic u32 frame_active;
    _Alignas(64) _Atomic u32 io_active;
    _Alignas(64) _Atomic u32 legacy_active;
    _Alignas(64) _Atomic u32 drain_waiters;
    _Alignas(64) _Atomic u32 result_count;

    // Legacy priority queues (drained exclusively by Background/I/O pool)
    RING_QUEUE low_priority_queue;
    RING_QUEUE normal_priority_queue;
    RING_QUEUE high_priority_queue;
    YMUTEX low_pri_queue_mutex;
    YMUTEX normal_pri_queue_mutex;
    YMUTEX high_pri_queue_mutex;

    // Legacy main-thread completion callbacks (allocated once in init)
    JOB_RESULT_ENTRY* pending_results;
    YMUTEX result_mutex;

    // Fixed open-addressed owner_tag table for scoped quiesce
    YJOB_OWNER_SLOT owner_table[YJOB_OWNER_TABLE_SIZE];
    _Atomic u32 overflow_active;
    _Atomic u32 overflow_waiters;
} JOB_SYSTEM_STATE;

static JOB_SYSTEM_STATE* state_ptr;
static _Thread_local i32 tls_frame_worker_slot = -1;
static _Thread_local u32 tls_external_rng = 0xA341316CU;

// --- Owner Tag Helpers ---

static YJOB_OWNER_SLOT* owner_find_or_create(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return 0;
    }
    u32 idx = (tag * 2654435761U) & YJOB_OWNER_TABLE_MASK;
    for (u32 probe = 0; probe < YJOB_OWNER_PROBE_LIMIT; ++probe) {
        YJOB_OWNER_SLOT* s = &state_ptr->owner_table[(idx + probe) & YJOB_OWNER_TABLE_MASK];
        u32 existing = atomic_load_explicit(&s->tag, memory_order_acquire);
        if (existing == tag) {
            return s;
        }
        if (existing == YJOB_OWNER_NONE) {
            u32 expected = YJOB_OWNER_NONE;
            if (atomic_compare_exchange_strong_explicit(
                    &s->tag, &expected, tag, memory_order_acq_rel, memory_order_acquire) ||
                expected == tag) {
                return s;
            }
        }
    }
    return 0;
}

static YJOB_OWNER_SLOT* owner_find(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return 0;
    }
    u32 idx = (tag * 2654435761U) & YJOB_OWNER_TABLE_MASK;
    for (u32 probe = 0; probe < YJOB_OWNER_PROBE_LIMIT; ++probe) {
        YJOB_OWNER_SLOT* s = &state_ptr->owner_table[(idx + probe) & YJOB_OWNER_TABLE_MASK];
        u32 existing = atomic_load_explicit(&s->tag, memory_order_acquire);
        if (existing == tag) {
            return s;
        }
        if (existing == YJOB_OWNER_NONE) {
            return 0;
        }
    }
    return 0;
}

static void owner_inc(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return;
    }
    YJOB_OWNER_SLOT* s = owner_find_or_create(tag);
    if (s) {
        atomic_fetch_add_explicit(&s->active, 1U, memory_order_relaxed);
    } else {
        atomic_fetch_add_explicit(&state_ptr->overflow_active, 1U, memory_order_relaxed);
    }
}

// The last thing done for a finished job: job_system_quiesce can return right after it. Its caller may ask
// job_system_is_idle then, or free the job's counter.
static void owner_dec(u32 tag) {
    if (!state_ptr || tag == YJOB_OWNER_NONE) {
        return;
    }
    YJOB_OWNER_SLOT* s = owner_find(tag);
    if (s) {
        u32 prev = atomic_fetch_sub_explicit(&s->active, 1U, memory_order_seq_cst);
        if (prev == 1U && atomic_load_explicit(&s->waiters, memory_order_seq_cst) > 0U) {
            ythread_park_wake_all(&state_ptr->counter_park);
        }
    } else {
        u32 prev = atomic_fetch_sub_explicit(&state_ptr->overflow_active, 1U, memory_order_seq_cst);
        if (prev == 1U && atomic_load_explicit(&state_ptr->overflow_waiters, memory_order_seq_cst) > 0U) {
            ythread_park_wake_all(&state_ptr->counter_park);
        }
    }
}

static void maybe_wake_drain_waiters(void) {
    if (atomic_load_explicit(&state_ptr->drain_waiters, memory_order_seq_cst) > 0U) {
        if (atomic_load_explicit(&state_ptr->frame_active, memory_order_acquire) == 0U &&
            atomic_load_explicit(&state_ptr->io_active, memory_order_acquire) == 0U &&
            atomic_load_explicit(&state_ptr->legacy_active, memory_order_acquire) == 0U) {
            ythread_park_wake_all(&state_ptr->counter_park);
        }
    }
}

static void wake_frame_one(void) {
    atomic_thread_fence(memory_order_seq_cst);
    if (atomic_load_explicit(&state_ptr->frame_sleeping, memory_order_seq_cst) > 0U) {
        ythread_park_wake_one(&state_ptr->frame_park);
    }
}

static void wake_frame_all(void) {
    atomic_thread_fence(memory_order_seq_cst);
    if (atomic_load_explicit(&state_ptr->frame_sleeping, memory_order_seq_cst) > 0U) {
        ythread_park_wake_all(&state_ptr->frame_park);
    }
}

static void wake_io_one(void) {
    atomic_thread_fence(memory_order_seq_cst);
    if (atomic_load_explicit(&state_ptr->io_sleeping, memory_order_seq_cst) > 0U) {
        ythread_park_wake_one(&state_ptr->io_park);
    }
}

static void counter_inc(YJOB_COUNTER* counter) {
    if (counter) {
        atomic_fetch_add_explicit(&counter->value, 1U, memory_order_relaxed);
    }
}

// Decrements counter and NEVER dereferences `counter` after fetch_sub
// so stack-allocated counters cannot trigger use-after-return.
static void counter_dec(YJOB_COUNTER* counter) {
    if (!counter) {
        return;
    }
    u32 prev = atomic_fetch_sub_explicit(&counter->value, 1U, memory_order_acq_rel);
    if (prev == (1U | YJOB_COUNTER_WAITER_BIT)) {
        ythread_park_wake_all(&state_ptr->counter_park);
    }
}

static b8 frame_any_deque_has_work(void) {
    for (u8 i = 0; i < state_ptr->frame_worker_count; ++i) {
        if (deque_has_work(&state_ptr->frame_workers[i].deque)) {
            return true;
        }
    }
    return false;
}

static b8 frame_has_any_work(void) {
    if (!mpmc_is_empty(&state_ptr->frame_inject)) {
        return true;
    }
    return frame_any_deque_has_work();
}

static void frame_submit_desc(const YJOB_DESC* desc);

static void execute_pfor_split(const YJOB_DESC* split_desc, u32 worker_index) {
    YJOB_PFOR_INLINE pfor;
    ycopy_memory(&pfor, split_desc->payload.inline_data, sizeof(YJOB_PFOR_INLINE));

    u32 start = split_desc->range_start;
    u32 end = split_desc->range_end;
    u32 grain = pfor.grain ? pfor.grain : 1U;

    while ((end - start) > grain) {
        u32 mid = start + ((end - start) >> 1);
        YJOB_DESC right;
        yzero_memory(&right, sizeof(YJOB_DESC));
        right.entry.range = pfor.fn;
        right.counter = split_desc->counter;
        right.owner_tag = split_desc->owner_tag;
        right.range_start = mid;
        right.range_end = end;
        right.flags = YJOB_FLAG_PFOR_SPLIT | YJOB_FLAG_INLINE_DATA;
        right.inline_size = sizeof(YJOB_PFOR_INLINE);
        ycopy_memory(right.payload.inline_data, &pfor, sizeof(YJOB_PFOR_INLINE));
        frame_submit_desc(&right);
        end = mid;
    }

    if (end > start && pfor.fn) {
        pfor.fn(start, end, pfor.ctx, worker_index);
    }
}

static void execute_desc(YJOB_DESC* desc, u32 worker_index) {
    if (desc->flags & YJOB_FLAG_PFOR_SPLIT) {
        execute_pfor_split(desc, worker_index);
    } else if (desc->flags & YJOB_FLAG_RANGE) {
        if (desc->entry.range) {
            desc->entry.range(desc->range_start, desc->range_end, desc->payload.ctx, worker_index);
        }
    } else if (desc->flags & YJOB_FLAG_INLINE_DATA) {
        if (desc->entry.func) {
            desc->entry.func(desc->inline_size > 0 ? (void*)desc->payload.inline_data : 0, worker_index);
        }
    } else {
        if (desc->entry.func) {
            desc->entry.func(desc->payload.ctx, worker_index);
        }
    }
}

static void complete_frame_desc(const YJOB_DESC* desc) {
    atomic_fetch_sub_explicit(&state_ptr->frame_active, 1U, memory_order_seq_cst);
    counter_dec(desc->counter);
    owner_dec(desc->owner_tag);
    maybe_wake_drain_waiters();
}

static void complete_io_desc(const YJOB_DESC* desc) {
    atomic_fetch_sub_explicit(&state_ptr->io_active, 1U, memory_order_seq_cst);
    counter_dec(desc->counter);
    owner_dec(desc->owner_tag);
    maybe_wake_drain_waiters();
}

static _Atomic u32 s_force_single_threaded = 0U;

static void frame_submit_desc(const YJOB_DESC* desc) {
    if (job_system_is_single_threaded()) {
        YJOB_DESC local = *desc;
        execute_desc(&local, 0);
        return;
    }

    counter_inc(desc->counter);
    owner_inc(desc->owner_tag);
    atomic_fetch_add_explicit(&state_ptr->frame_active, 1U, memory_order_relaxed);

    i32 slot = tls_frame_worker_slot;
    if (slot >= 0 && (u32)slot < state_ptr->frame_worker_count) {
        if (deque_push(&state_ptr->frame_workers[slot].deque, desc)) {
            wake_frame_one();
            return;
        }
    }

    if (mpmc_push(&state_ptr->frame_inject, desc)) {
        wake_frame_one();
        return;
    }

    // Both local deque and global injection queue are full: run inline so nothing is dropped.
    YJOB_DESC local = *desc;
    execute_desc(&local, job_system_worker_index());
    complete_frame_desc(&local);
}

static void io_submit_desc(const YJOB_DESC* desc) {
    if (!state_ptr || state_ptr->single_threaded) {
        YJOB_DESC local = *desc;
        execute_desc(&local, 0);
        return;
    }

    counter_inc(desc->counter);
    owner_inc(desc->owner_tag);
    atomic_fetch_add_explicit(&state_ptr->io_active, 1U, memory_order_relaxed);

    if (mpmc_push(&state_ptr->io_queue, desc)) {
        wake_io_one();
        return;
    }

    // IO queue full: execute inline rather than dropping.
    YJOB_DESC local = *desc;
    execute_desc(&local, 0);
    complete_io_desc(&local);
}

static b8 frame_try_steal(i32 self_slot, YJOB_DESC* out_desc) {
    u32 count = state_ptr->frame_worker_count;
    if (count == 0) {
        return false;
    }
    u32* rng = (self_slot >= 0 && (u32)self_slot < count)
        ? &state_ptr->frame_workers[self_slot].deque.rng_state
        : &tls_external_rng;
    u32 start = xorshift32(rng) % count;
    for (u32 i = 0; i < count; ++i) {
        u32 victim = (start + i) % count;
        if ((i32)victim == self_slot) {
            continue;
        }
        if (deque_steal(&state_ptr->frame_workers[victim].deque, out_desc)) {
            return true;
        }
    }
    return false;
}

static b8 frame_try_pop_work_ex(i32 self_slot, u32* local_pop_streak, YJOB_DESC* out_desc, b8* out_stolen) {
    if (out_stolen) {
        *out_stolen = false;
    }
    // Anti-starvation: check global injection queue every 32 local pops.
    if (self_slot >= 0 && local_pop_streak && *local_pop_streak >= 32U) {
        *local_pop_streak = 0;
        if (mpmc_pop(&state_ptr->frame_inject, out_desc)) {
            return true;
        }
    }
    if (self_slot >= 0 && (u32)self_slot < state_ptr->frame_worker_count) {
        if (deque_pop(&state_ptr->frame_workers[self_slot].deque, out_desc)) {
            if (local_pop_streak) {
                (*local_pop_streak)++;
            }
            return true;
        }
    }
    if (local_pop_streak) {
        *local_pop_streak = 0;
    }
    if (mpmc_pop(&state_ptr->frame_inject, out_desc)) {
        return true;
    }
    if (frame_try_steal(self_slot, out_desc)) {
        if (out_stolen) {
            *out_stolen = true;
        }
        return true;
    }
    return false;
}

static b8 frame_try_pop_work(i32 self_slot, u32* local_pop_streak, YJOB_DESC* out_desc) {
    return frame_try_pop_work_ex(self_slot, local_pop_streak, out_desc, 0);
}

static void lower_current_thread_priority(void) {
#if defined(YPLATFORM_LINUX)
    pid_t tid = (pid_t)syscall(SYS_gettid);
    setpriority(PRIO_PROCESS, (id_t)tid, 5);
#elif defined(YPLATFORM_WINDOWS)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(YPLATFORM_APPLE)
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
}

static void store_legacy_result(PFN_JOB_ON_COMPLETE callback, u32 param_size, void* params, u32 owner_tag) {
    void* copy = 0;
    u32 stored_size = 0;
    if (param_size > 0 && params) {
        copy = yallocate_aligned(param_size, 8, MEMORY_TAG_JOB);
        if (copy) {
            ycopy_memory(copy, params, param_size);
            stored_size = param_size;
        }
    }

    b8 stored = false;
    ymutex_lock(&state_ptr->result_mutex);
    for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
        if (!state_ptr->pending_results[i].occupied) {
            JOB_RESULT_ENTRY* slot = &state_ptr->pending_results[i];
            slot->occupied = true;
            slot->owner_tag = owner_tag;
            slot->callback = callback;
            slot->param_size = stored_size;
            slot->params = copy;
            atomic_fetch_add_explicit(&state_ptr->result_count, 1U, memory_order_release);
            stored = true;
            break;
        }
    }
    ymutex_unlock(&state_ptr->result_mutex);

    if (stored) {
        if (atomic_load_explicit(&state_ptr->drain_waiters, memory_order_seq_cst) > 0U) {
            ythread_park_wake_all(&state_ptr->counter_park);
        } else if (owner_tag != YJOB_OWNER_NONE) {
            YJOB_OWNER_SLOT* s = owner_find(owner_tag);
            if ((s && atomic_load_explicit(&s->waiters, memory_order_seq_cst) > 0U) ||
                atomic_load_explicit(&state_ptr->overflow_waiters, memory_order_seq_cst) > 0U) {
                ythread_park_wake_all(&state_ptr->counter_park);
            }
        }
        return;
    }

    PRINT_ERROR("job_system: pending_results ring full; dropping legacy completion callback.");
    if (copy) {
        yfree(copy);
    }
    atomic_fetch_sub_explicit(&state_ptr->legacy_active, 1U, memory_order_seq_cst);
    owner_dec(owner_tag);
    maybe_wake_drain_waiters();
}

static b8 dequeue_legacy_queue(RING_QUEUE* queue, YMUTEX* mutex, JOB_INFO* out_info) {
    b8 got = false;
    ymutex_lock(mutex);
    if (queue->length > 0) {
        got = ring_queue_dequeue(queue, out_info);
    }
    ymutex_unlock(mutex);
    return got;
}

static b8 dequeue_any_legacy_job(JOB_INFO* out_info) {
    if (dequeue_legacy_queue(&state_ptr->high_priority_queue, &state_ptr->high_pri_queue_mutex, out_info)) {
        return true;
    }
    if (dequeue_legacy_queue(&state_ptr->normal_priority_queue, &state_ptr->normal_pri_queue_mutex, out_info)) {
        return true;
    }
    if (dequeue_legacy_queue(&state_ptr->low_priority_queue, &state_ptr->low_pri_queue_mutex, out_info)) {
        return true;
    }
    return false;
}

static b8 legacy_queues_have_work(void) {
    b8 has = false;
    ymutex_lock(&state_ptr->high_pri_queue_mutex);
    has = state_ptr->high_priority_queue.length > 0;
    ymutex_unlock(&state_ptr->high_pri_queue_mutex);
    if (has) return true;

    ymutex_lock(&state_ptr->normal_pri_queue_mutex);
    has = state_ptr->normal_priority_queue.length > 0;
    ymutex_unlock(&state_ptr->normal_pri_queue_mutex);
    if (has) return true;

    ymutex_lock(&state_ptr->low_pri_queue_mutex);
    has = state_ptr->low_priority_queue.length > 0;
    ymutex_unlock(&state_ptr->low_pri_queue_mutex);
    return has;
}

static void execute_legacy_job_worker(JOB_INFO* info) {
    b8 result = info->entry_point ? info->entry_point(info->param_data, info->result_data) : false;
    PFN_JOB_ON_COMPLETE cb = result ? info->on_success : info->on_fail;
    if (cb) {
        store_legacy_result(cb, info->result_data_size, info->result_data, info->owner_tag);
    } else {
        atomic_fetch_sub_explicit(&state_ptr->legacy_active, 1U, memory_order_seq_cst);
        owner_dec(info->owner_tag);
        maybe_wake_drain_waiters();
    }
    job_drop_legacy(info);
}

static void process_pending_results(u32 owner_tag, b8 match_all) {
    if (!state_ptr || atomic_load_explicit(&state_ptr->result_count, memory_order_acquire) == 0U) {
        return;
    }
    for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
        JOB_RESULT_ENTRY entry = {0};
        b8 grabbed = false;

        ymutex_lock(&state_ptr->result_mutex);
        JOB_RESULT_ENTRY* slot = &state_ptr->pending_results[i];
        if (slot->occupied && (match_all || slot->owner_tag == owner_tag)) {
            entry = *slot;
            slot->occupied = false;
            slot->owner_tag = 0;
            slot->callback = 0;
            slot->param_size = 0;
            slot->params = 0;
            atomic_fetch_sub_explicit(&state_ptr->result_count, 1U, memory_order_release);
            grabbed = true;
        }
        ymutex_unlock(&state_ptr->result_mutex);

        if (grabbed) {
            if (entry.callback) {
                entry.callback(entry.params);
            }
            if (entry.params) {
                yfree(entry.params);
            }
            atomic_fetch_sub_explicit(&state_ptr->legacy_active, 1U, memory_order_seq_cst);
            owner_dec(entry.owner_tag);
            maybe_wake_drain_waiters();
        }
    }
}

static void drop_legacy_queue(RING_QUEUE* queue, YMUTEX* mutex) {
    ymutex_lock(mutex);
    JOB_INFO info;
    while (queue->length > 0 && ring_queue_dequeue(queue, &info)) {
        job_drop_legacy(&info);
        atomic_fetch_sub_explicit(&state_ptr->legacy_active, 1U, memory_order_seq_cst);
        owner_dec(info.owner_tag);
    }
    ymutex_unlock(mutex);
    maybe_wake_drain_waiters();
}

static b8 dequeue_legacy_matching_st(RING_QUEUE* queue, YMUTEX* mutex, u32 owner_tag, JOB_INFO* out_info) {
    b8 found = false;
    ymutex_lock(mutex);
    u32 len = queue->length;
    for (u32 i = 0; i < len; ++i) {
        JOB_INFO item;
        if (!ring_queue_dequeue(queue, &item)) {
            break;
        }
        if (!found && item.owner_tag == owner_tag) {
            *out_info = item;
            found = true;
        } else {
            ring_queue_enqueue(queue, &item);
        }
    }
    ymutex_unlock(mutex);
    return found;
}

static u32 frame_worker_main(void* params) {
    u32 index = *(u8*)params;
    tls_frame_worker_slot = (i32)index;
    u32 worker_index = index + 1U;
    u32 track_id = THREAD_TRACK_FRAME_BASE + index;
    u32 local_pop_streak = 0;
    b8 in_burst = false;
    u64 burst_jobs = 0ULL;
    u64 burst_steals = 0ULL;

    if (state_ptr->pin_frame_workers) {
        cpu_topology_set_current_thread_affinity(&state_ptr->frame_affinity);
    }
    cpu_topology_set_current_thread_qos(CPU_CORE_CLASS_PERFORMANCE);

    while (atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        YJOB_DESC desc;
        b8 stolen = false;
        if (frame_try_pop_work_ex((i32)index, &local_pop_streak, &desc, &stolen)) {
            if (!in_burst) {
                thread_profiler_work_begin(track_id);
                in_burst = true;
            }
            execute_desc(&desc, worker_index);
            complete_frame_desc(&desc);
            burst_jobs++;
            if (stolen) {
                burst_steals++;
            }
            if (burst_jobs >= 32ULL) {
                thread_profiler_work_checkpoint(track_id, burst_jobs, burst_steals);
                burst_jobs = 0ULL;
                burst_steals = 0ULL;
            }
            continue;
        }

        if (in_burst) {
            thread_profiler_work_end(track_id, burst_jobs, burst_steals);
            in_burst = false;
            burst_jobs = 0ULL;
            burst_steals = 0ULL;
        }

        // Dekker park protocol: load epoch BEFORE publishing sleeping flag.
        u32 epoch = ythread_park_load(&state_ptr->frame_park);
        atomic_fetch_add_explicit(&state_ptr->frame_sleeping, 1U, memory_order_seq_cst);

        if (!atomic_load_explicit(&state_ptr->running, memory_order_acquire) || frame_has_any_work()) {
            atomic_fetch_sub_explicit(&state_ptr->frame_sleeping, 1U, memory_order_relaxed);
            continue;
        }

        thread_profiler_park_begin(track_id);
        ythread_park_wait(&state_ptr->frame_park, epoch);
        thread_profiler_park_end(track_id);
        atomic_fetch_sub_explicit(&state_ptr->frame_sleeping, 1U, memory_order_relaxed);
    }

    if (in_burst) {
        thread_profiler_work_end(track_id, burst_jobs, burst_steals);
    }

    tls_frame_worker_slot = -1;
    return 0;
}

static u32 io_worker_main(void* params) {
    u32 index = *(u8*)params;
    u32 track_id = THREAD_TRACK_IO_BASE + index;
    b8 in_burst = false;
    u64 burst_jobs = 0ULL;

    lower_current_thread_priority();
    cpu_topology_set_current_thread_qos(CPU_CORE_CLASS_EFFICIENCY);
    if (state_ptr->pin_io_workers) {
        cpu_topology_set_current_thread_affinity(&state_ptr->io_affinity);
    }

    while (atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        YJOB_DESC io_desc;
        if (mpmc_pop(&state_ptr->io_queue, &io_desc)) {
            if (!in_burst) {
                thread_profiler_work_begin(track_id);
                in_burst = true;
            }
            execute_desc(&io_desc, 0);
            complete_io_desc(&io_desc);
            burst_jobs++;
            if (burst_jobs >= 8ULL) {
                thread_profiler_work_checkpoint(track_id, burst_jobs, 0ULL);
                burst_jobs = 0ULL;
            }
            continue;
        }

        JOB_INFO legacy_info;
        if (dequeue_any_legacy_job(&legacy_info)) {
            if (!in_burst) {
                thread_profiler_work_begin(track_id);
                in_burst = true;
            }
            execute_legacy_job_worker(&legacy_info);
            burst_jobs++;
            if (burst_jobs >= 8ULL) {
                thread_profiler_work_checkpoint(track_id, burst_jobs, 0ULL);
                burst_jobs = 0ULL;
            }
            continue;
        }

        if (in_burst) {
            thread_profiler_work_end(track_id, burst_jobs, 0ULL);
            in_burst = false;
            burst_jobs = 0ULL;
        }

        // Dekker park protocol: load epoch BEFORE publishing sleeping flag.
        u32 epoch = ythread_park_load(&state_ptr->io_park);
        atomic_fetch_add_explicit(&state_ptr->io_sleeping, 1U, memory_order_seq_cst);

        if (!atomic_load_explicit(&state_ptr->running, memory_order_acquire) ||
            !mpmc_is_empty(&state_ptr->io_queue) ||
            legacy_queues_have_work()) {
            atomic_fetch_sub_explicit(&state_ptr->io_sleeping, 1U, memory_order_relaxed);
            continue;
        }

        thread_profiler_park_begin(track_id);
        ythread_park_wait(&state_ptr->io_park, epoch);
        thread_profiler_park_end(track_id);
        atomic_fetch_sub_explicit(&state_ptr->io_sleeping, 1U, memory_order_relaxed);
    }

    if (in_burst) {
        thread_profiler_work_end(track_id, burst_jobs, 0ULL);
    }

    return 0;
}

// --- Public v2 API ---

void job_counter_init(YJOB_COUNTER* counter) {
    if (counter) {
        atomic_init(&counter->value, 0U);
    }
}

u32 job_counter_value(const YJOB_COUNTER* counter) {
    if (!counter) {
        return 0;
    }
    return atomic_load_explicit(&counter->value, memory_order_acquire) & YJOB_COUNTER_COUNT_MASK;
}

void job_counter_wait(YJOB_COUNTER* counter) {
    if (!counter) {
        return;
    }
    if ((atomic_load_explicit(&counter->value, memory_order_acquire) & YJOB_COUNTER_COUNT_MASK) == 0U) {
        return;
    }
    if (!state_ptr || state_ptr->single_threaded) {
        return;
    }

    i32 self_slot = tls_frame_worker_slot;
    u32 worker_index = self_slot >= 0 ? (u32)(self_slot + 1) : 0U;
    u32 local_pop_streak = 0;

    for (;;) {
        if ((atomic_load_explicit(&counter->value, memory_order_acquire) & YJOB_COUNTER_COUNT_MASK) == 0U) {
            return;
        }

        YJOB_DESC desc;
        if (frame_try_pop_work(self_slot, &local_pop_streak, &desc)) {
            execute_desc(&desc, worker_index);
            complete_frame_desc(&desc);
            continue;
        }

        u32 epoch = ythread_park_load(&state_ptr->counter_park);
        u32 prev = atomic_fetch_or_explicit(&counter->value, YJOB_COUNTER_WAITER_BIT, memory_order_seq_cst);
        if ((prev & YJOB_COUNTER_COUNT_MASK) == 0U) {
            return;
        }

        // Re-check for stealable Frame-Compute work before parking.
        if (frame_has_any_work()) {
            continue;
        }

        ythread_park_wait(&state_ptr->counter_park, epoch);
    }
}

void job_dispatch(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag) {
    if (!fn) {
        return;
    }
    YJOB_DESC desc;
    yzero_memory(&desc, sizeof(YJOB_DESC));
    desc.entry.func = fn;
    desc.counter = counter;
    desc.owner_tag = owner_tag;
    desc.flags = YJOB_FLAG_NONE;
    desc.payload.ctx = ctx;
    frame_submit_desc(&desc);
}

void job_dispatch_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag) {
    if (!fn) {
        return;
    }
    YJOB_DESC desc;
    yzero_memory(&desc, sizeof(YJOB_DESC));
    desc.entry.func = fn;
    desc.counter = counter;
    desc.owner_tag = owner_tag;
    desc.flags = YJOB_FLAG_INLINE_DATA;
    u16 n = inline_size > YJOB_INLINE_MAX_BYTES ? YJOB_INLINE_MAX_BYTES : inline_size;
    desc.inline_size = n;
    if (n > 0 && inline_data) {
        ycopy_memory(desc.payload.inline_data, inline_data, n);
    }
    frame_submit_desc(&desc);
}

void job_dispatch_io(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag) {
    if (!fn) {
        return;
    }
    YJOB_DESC desc;
    yzero_memory(&desc, sizeof(YJOB_DESC));
    desc.entry.func = fn;
    desc.counter = counter;
    desc.owner_tag = owner_tag;
    desc.flags = YJOB_FLAG_NONE;
    desc.payload.ctx = ctx;
    io_submit_desc(&desc);
}

void job_dispatch_io_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag) {
    if (!fn) {
        return;
    }
    YJOB_DESC desc;
    yzero_memory(&desc, sizeof(YJOB_DESC));
    desc.entry.func = fn;
    desc.counter = counter;
    desc.owner_tag = owner_tag;
    desc.flags = YJOB_FLAG_INLINE_DATA;
    u16 n = inline_size > YJOB_INLINE_MAX_BYTES ? YJOB_INLINE_MAX_BYTES : inline_size;
    desc.inline_size = n;
    if (n > 0 && inline_data) {
        ycopy_memory(desc.payload.inline_data, inline_data, n);
    }
    io_submit_desc(&desc);
}

void job_parallel_for(u32 count, u32 grain, PFN_JOB_RANGE fn, void* ctx, u32 owner_tag) {
    if (count == 0 || !fn) {
        return;
    }
    u32 g = grain ? grain : 1U;
    if (count <= g || job_system_is_single_threaded() ||
        atomic_load_explicit(&state_ptr->stopping, memory_order_acquire)) {
        fn(0, count, ctx, job_system_worker_index());
        return;
    }

    YJOB_COUNTER counter;
    job_counter_init(&counter);
    // Hold +1 for the calling thread's leaf execution so counter never reaches 0 prematurely.
    counter_inc(&counter);

    YJOB_PFOR_INLINE pfor;
    pfor.fn = fn;
    pfor.ctx = ctx;
    pfor.grain = g;
    pfor.pad = 0;

    u32 start = 0;
    u32 end = count;
    while ((end - start) > g) {
        u32 mid = start + ((end - start) >> 1);
        YJOB_DESC right;
        yzero_memory(&right, sizeof(YJOB_DESC));
        right.entry.range = fn;
        right.counter = &counter;
        right.owner_tag = owner_tag;
        right.range_start = mid;
        right.range_end = end;
        right.flags = YJOB_FLAG_PFOR_SPLIT | YJOB_FLAG_INLINE_DATA;
        right.inline_size = sizeof(YJOB_PFOR_INLINE);
        ycopy_memory(right.payload.inline_data, &pfor, sizeof(YJOB_PFOR_INLINE));
        frame_submit_desc(&right);
        end = mid;
    }

    wake_frame_all();

    if (end > start) {
        fn(start, end, ctx, job_system_worker_index());
    }

    counter_dec(&counter);
    job_counter_wait(&counter);
}

u32 job_system_worker_count(void) {
    if (job_system_is_single_threaded()) return 0U;
    return state_ptr ? state_ptr->frame_worker_count : 0U;
}

u32 job_system_io_worker_count(void) {
    return state_ptr ? state_ptr->io_worker_count : 0U;
}

u32 job_system_worker_index(void) {
    i32 slot = tls_frame_worker_slot;
    return slot >= 0 ? (u32)(slot + 1) : 0U;
}

b8 job_system_is_single_threaded(void) {
    return !state_ptr || state_ptr->single_threaded || atomic_load_explicit(&s_force_single_threaded, memory_order_acquire) != 0U;
}

b8 job_system_set_force_single_threaded(b8 force_single_threaded) {
    return atomic_exchange_explicit(&s_force_single_threaded, force_single_threaded ? 1U : 0U, memory_order_acq_rel) != 0U;
}

// --- Lifecycle & Legacy API ---

static void determine_pool_sizes(const JOB_SYSTEM_CONFIG* cfg, u8* out_frame, u8* out_io, b8* out_single) {
    if (!cfg || cfg->single_threaded) {
        *out_frame = 0;
        *out_io = 0;
        *out_single = true;
        return;
    }

    if (cfg->frame_worker_count > 0 || cfg->io_worker_count > 0) {
        u8 f = cfg->frame_worker_count;
        u8 io = cfg->io_worker_count;
        if (f > YJOB_MAX_FRAME_WORKERS) f = YJOB_MAX_FRAME_WORKERS;
        if (io > YJOB_MAX_IO_WORKERS) io = YJOB_MAX_IO_WORKERS;
        *out_frame = f;
        *out_io = io;
        *out_single = (f == 0 && io == 0);
        return;
    }

    if (cfg->max_job_thread_count == 0) {
        *out_frame = 0;
        *out_io = 0;
        *out_single = true;
        return;
    }

    u8 total = cfg->max_job_thread_count;
    u8 io = (total >= 4U) ? 2U : 1U;
    u8 f = (total > io) ? (u8)(total - io) : 1U;
    if (f > YJOB_MAX_FRAME_WORKERS) f = YJOB_MAX_FRAME_WORKERS;
    if (io > YJOB_MAX_IO_WORKERS) io = YJOB_MAX_IO_WORKERS;
    *out_frame = f;
    *out_io = io;
    *out_single = false;
}

static void format_worker_track_name(char out[THREAD_PROFILER_NAME_MAX], const char* prefix, u32 idx) {
    u32 pos = 0U;
    while (prefix[pos] && pos + 1U < THREAD_PROFILER_NAME_MAX) {
        out[pos] = prefix[pos];
        pos++;
    }
    char digits[12];
    u32 n = 0U;
    u32 v = idx;
    do {
        digits[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0U && n < sizeof(digits));
    while (n > 0U && pos + 1U < THREAD_PROFILER_NAME_MAX) {
        out[pos++] = digits[--n];
    }
    out[pos] = '\0';
}

b8 job_system_init(u64* job_system_memory_requirement, void* state, void* config) {
    *job_system_memory_requirement = sizeof(JOB_SYSTEM_STATE);
    if (!state) {
        return true;
    }

    yzero_memory(state, sizeof(JOB_SYSTEM_STATE));
    state_ptr = (JOB_SYSTEM_STATE*)state;

    JOB_SYSTEM_CONFIG* typed_config = (JOB_SYSTEM_CONFIG*)config;
    u8 frame_count = 0;
    u8 io_count = 0;
    b8 single_threaded = false;
    determine_pool_sizes(typed_config, &frame_count, &io_count, &single_threaded);

    state_ptr->frame_worker_count = frame_count;
    state_ptr->io_worker_count = io_count;
    state_ptr->single_threaded = single_threaded;
    if (typed_config) {
        state_ptr->pin_frame_workers = typed_config->pin_frame_workers && !cpu_affinity_mask_is_empty(&typed_config->frame_affinity);
        state_ptr->pin_io_workers = typed_config->pin_io_workers && !cpu_affinity_mask_is_empty(&typed_config->io_affinity);
        state_ptr->frame_affinity = typed_config->frame_affinity;
        state_ptr->io_affinity = typed_config->io_affinity;
    }
    atomic_init(&state_ptr->running, true);
    atomic_init(&state_ptr->stopping, false);
    atomic_init(&state_ptr->frame_sleeping, 0U);
    atomic_init(&state_ptr->io_sleeping, 0U);
    atomic_init(&state_ptr->frame_active, 0U);
    atomic_init(&state_ptr->io_active, 0U);
    atomic_init(&state_ptr->legacy_active, 0U);
    atomic_init(&state_ptr->drain_waiters, 0U);
    atomic_init(&state_ptr->result_count, 0U);
    atomic_init(&state_ptr->overflow_active, 0U);
    atomic_init(&state_ptr->overflow_waiters, 0U);

    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->low_priority_queue);
    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->normal_priority_queue);
    ring_queue_create(sizeof(JOB_INFO), YJOB_LEGACY_QUEUE_CAPACITY, 0, &state_ptr->high_priority_queue);

    state_ptr->pending_results = yallocate_aligned(sizeof(JOB_RESULT_ENTRY) * YJOB_MAX_RESULTS, 64, MEMORY_TAG_JOB);
    if (!state_ptr->pending_results) {
        PRINT_ERROR("job_system_init: failed to allocate pending_results buffer.");
        return false;
    }

    if (!ymutex_create(&state_ptr->result_mutex) ||
        !ymutex_create(&state_ptr->low_pri_queue_mutex) ||
        !ymutex_create(&state_ptr->normal_pri_queue_mutex) ||
        !ymutex_create(&state_ptr->high_pri_queue_mutex)) {
        PRINT_ERROR("job_system_init: failed to create legacy queue mutexes.");
        return false;
    }

    if (single_threaded) {
        PRINT_DEBUG("job_system v2 initialized in single-threaded inline mode.");
        return true;
    }

    if (!ythread_park_init(&state_ptr->frame_park, 0U) ||
        !ythread_park_init(&state_ptr->io_park, 0U) ||
        !ythread_park_init(&state_ptr->counter_park, 0U)) {
        PRINT_ERROR("job_system_init: failed to initialize OS park primitives.");
        return false;
    }

    if (frame_count > 0) {
        if (!mpmc_init(&state_ptr->frame_inject, YJOB_FRAME_INJECT_CAPACITY)) {
            PRINT_ERROR("job_system_init: failed to allocate frame_inject MPMC queue.");
            return false;
        }
        for (u8 i = 0; i < frame_count; ++i) {
            state_ptr->frame_workers[i].index = i;
            if (!deque_init(&state_ptr->frame_workers[i].deque, 0x9E3779B9U + (u32)i * 2654435761U)) {
                PRINT_ERROR("job_system_init: failed to allocate Frame-Compute deque #%u.", i);
                return false;
            }
        }
    }

    if (io_count > 0) {
        if (!mpmc_init(&state_ptr->io_queue, YJOB_IO_QUEUE_CAPACITY)) {
            PRINT_ERROR("job_system_init: failed to allocate io_queue MPMC queue.");
            return false;
        }
    }

    PRINT_DEBUG("job_system v2 initialized: %u Frame-Compute worker(s), %u Background/I/O worker(s).", frame_count, io_count);

    for (u8 i = 0; i < frame_count; ++i) {
        char track_name[THREAD_PROFILER_NAME_MAX];
        format_worker_track_name(track_name, "Frame W", (u32)i);
        thread_profiler_track_register(
            THREAD_TRACK_FRAME_BASE + (u32)i,
            THREAD_TRACK_KIND_FRAME_WORKER,
            state_ptr->pin_frame_workers ? CPU_CORE_CLASS_PERFORMANCE : CPU_CORE_CLASS_UNKNOWN,
            false,
            track_name);
        if (!ythread_create(frame_worker_main, &state_ptr->frame_workers[i].index, false, &state_ptr->frame_workers[i].thread)) {
            thread_profiler_track_unregister(THREAD_TRACK_FRAME_BASE + (u32)i);
            PRINT_ERROR("job_system_init: failed to spawn Frame-Compute worker #%u.", i);
            return false;
        }
    }

    for (u8 i = 0; i < io_count; ++i) {
        state_ptr->io_workers[i].index = i;
        char track_name[THREAD_PROFILER_NAME_MAX];
        format_worker_track_name(track_name, "I/O W", (u32)i);
        thread_profiler_track_register(
            THREAD_TRACK_IO_BASE + (u32)i,
            THREAD_TRACK_KIND_IO_WORKER,
            state_ptr->pin_io_workers ? CPU_CORE_CLASS_EFFICIENCY : CPU_CORE_CLASS_UNKNOWN,
            false,
            track_name);
        if (!ythread_create(io_worker_main, &state_ptr->io_workers[i].index, false, &state_ptr->io_workers[i].thread)) {
            thread_profiler_track_unregister(THREAD_TRACK_IO_BASE + (u32)i);
            PRINT_ERROR("job_system_init: failed to spawn Background/I/O worker #%u.", i);
            return false;
        }
    }

    return true;
}

void job_system_shutdown(void* state) {
    (void)state;
    if (!state_ptr) {
        return;
    }

    atomic_store_explicit(&state_ptr->running, false, memory_order_release);

    if (!state_ptr->single_threaded) {
        ythread_park_wake_all(&state_ptr->frame_park);
        ythread_park_wake_all(&state_ptr->io_park);
        ythread_park_wake_all(&state_ptr->counter_park);

        for (u8 i = 0; i < state_ptr->frame_worker_count; ++i) {
            if (state_ptr->frame_workers[i].thread.internal_data) {
                ythread_join(&state_ptr->frame_workers[i].thread);
            }
            thread_profiler_track_unregister(THREAD_TRACK_FRAME_BASE + (u32)i);
            deque_destroy(&state_ptr->frame_workers[i].deque);
        }
        for (u8 i = 0; i < state_ptr->io_worker_count; ++i) {
            if (state_ptr->io_workers[i].thread.internal_data) {
                ythread_join(&state_ptr->io_workers[i].thread);
            }
            thread_profiler_track_unregister(THREAD_TRACK_IO_BASE + (u32)i);
        }

        mpmc_destroy(&state_ptr->frame_inject);
        mpmc_destroy(&state_ptr->io_queue);
        ythread_park_destroy(&state_ptr->frame_park);
        ythread_park_destroy(&state_ptr->io_park);
        ythread_park_destroy(&state_ptr->counter_park);
    }

    drop_legacy_queue(&state_ptr->high_priority_queue, &state_ptr->high_pri_queue_mutex);
    drop_legacy_queue(&state_ptr->normal_priority_queue, &state_ptr->normal_pri_queue_mutex);
    drop_legacy_queue(&state_ptr->low_priority_queue, &state_ptr->low_pri_queue_mutex);

    if (state_ptr->pending_results) {
        ymutex_lock(&state_ptr->result_mutex);
        for (u32 i = 0; i < YJOB_MAX_RESULTS; ++i) {
            if (state_ptr->pending_results[i].occupied && state_ptr->pending_results[i].params) {
                yfree(state_ptr->pending_results[i].params);
                state_ptr->pending_results[i].params = 0;
                state_ptr->pending_results[i].occupied = false;
            }
        }
        ymutex_unlock(&state_ptr->result_mutex);
        yfree(state_ptr->pending_results);
        state_ptr->pending_results = 0;
    }

    ring_queue_destroy(&state_ptr->low_priority_queue);
    ring_queue_destroy(&state_ptr->normal_priority_queue);
    ring_queue_destroy(&state_ptr->high_priority_queue);

    ymutex_destroy(&state_ptr->result_mutex);
    ymutex_destroy(&state_ptr->low_pri_queue_mutex);
    ymutex_destroy(&state_ptr->normal_pri_queue_mutex);
    ymutex_destroy(&state_ptr->high_pri_queue_mutex);

    state_ptr = 0;
}

b8 job_system_update(void* state, const struct FRAME_DATA* p_frame_data) {
    (void)state;
    (void)p_frame_data;
    if (!state_ptr || !atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        return false;
    }
    if (state_ptr->single_threaded || state_ptr->io_worker_count == 0) {
        JOB_INFO info;
        while (dequeue_any_legacy_job(&info)) {
            execute_legacy_job_worker(&info);
        }
    }
    process_pending_results(0, true);
    return true;
}

b8 job_system_is_idle(void) {
    if (!state_ptr || !atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        return true;
    }
    return atomic_load_explicit(&state_ptr->frame_active, memory_order_acquire) == 0U &&
           atomic_load_explicit(&state_ptr->io_active, memory_order_acquire) == 0U &&
           atomic_load_explicit(&state_ptr->legacy_active, memory_order_acquire) == 0U &&
           atomic_load_explicit(&state_ptr->result_count, memory_order_acquire) == 0U;
}

void job_system_drain(void) {
    if (!state_ptr || !atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        return;
    }

    i32 self_slot = tls_frame_worker_slot;
    u32 worker_index = self_slot >= 0 ? (u32)(self_slot + 1) : 0U;
    u32 local_pop_streak = 0;

    for (;;) {
        job_system_update(state_ptr, 0);
        if (job_system_is_idle()) {
            return;
        }

        if (!state_ptr->single_threaded) {
            YJOB_DESC desc;
            if (frame_try_pop_work(self_slot, &local_pop_streak, &desc)) {
                execute_desc(&desc, worker_index);
                complete_frame_desc(&desc);
                continue;
            }

            if (state_ptr->io_worker_count > 0) {
                u32 epoch = ythread_park_load(&state_ptr->counter_park);
                atomic_fetch_add_explicit(&state_ptr->drain_waiters, 1U, memory_order_seq_cst);

                if (job_system_is_idle() ||
                    atomic_load_explicit(&state_ptr->result_count, memory_order_acquire) > 0U ||
                    frame_has_any_work()) {
                    atomic_fetch_sub_explicit(&state_ptr->drain_waiters, 1U, memory_order_relaxed);
                    continue;
                }

                ythread_park_wait(&state_ptr->counter_park, epoch);
                atomic_fetch_sub_explicit(&state_ptr->drain_waiters, 1U, memory_order_relaxed);
            }
        }
    }
}

void job_system_quiesce(u32 owner_tag) {
    if (!state_ptr || !atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        return;
    }
    if (owner_tag == YJOB_OWNER_NONE) {
        job_system_drain();
        return;
    }

    YJOB_OWNER_SLOT* s = owner_find(owner_tag);
    _Atomic u32* active_ptr = s ? &s->active : &state_ptr->overflow_active;
    _Atomic u32* waiters_ptr = s ? &s->waiters : &state_ptr->overflow_waiters;

    if (atomic_load_explicit(active_ptr, memory_order_acquire) == 0U) {
        return;
    }

    i32 self_slot = tls_frame_worker_slot;
    u32 worker_index = self_slot >= 0 ? (u32)(self_slot + 1) : 0U;
    u32 local_pop_streak = 0;

    for (;;) {
        if (state_ptr->single_threaded || state_ptr->io_worker_count == 0) {
            JOB_INFO info;
            while (dequeue_legacy_matching_st(&state_ptr->high_priority_queue, &state_ptr->high_pri_queue_mutex, owner_tag, &info) ||
                   dequeue_legacy_matching_st(&state_ptr->normal_priority_queue, &state_ptr->normal_pri_queue_mutex, owner_tag, &info) ||
                   dequeue_legacy_matching_st(&state_ptr->low_priority_queue, &state_ptr->low_pri_queue_mutex, owner_tag, &info)) {
                execute_legacy_job_worker(&info);
            }
        }

        process_pending_results(owner_tag, false);

        if (atomic_load_explicit(active_ptr, memory_order_acquire) == 0U) {
            return;
        }

        if (!state_ptr->single_threaded) {
            YJOB_DESC desc;
            if (frame_try_pop_work(self_slot, &local_pop_streak, &desc)) {
                execute_desc(&desc, worker_index);
                complete_frame_desc(&desc);
                continue;
            }

            if (state_ptr->io_worker_count > 0) {
                u32 epoch = ythread_park_load(&state_ptr->counter_park);
                atomic_fetch_add_explicit(waiters_ptr, 1U, memory_order_seq_cst);

                if (atomic_load_explicit(active_ptr, memory_order_seq_cst) == 0U ||
                    atomic_load_explicit(&state_ptr->result_count, memory_order_acquire) > 0U ||
                    frame_has_any_work()) {
                    atomic_fetch_sub_explicit(waiters_ptr, 1U, memory_order_relaxed);
                    continue;
                }

                ythread_park_wait(&state_ptr->counter_park, epoch);
                atomic_fetch_sub_explicit(waiters_ptr, 1U, memory_order_relaxed);
            }
        }
    }
}

void job_system_stop(void) {
    if (!state_ptr || !atomic_load_explicit(&state_ptr->running, memory_order_acquire)) {
        return;
    }
    atomic_store_explicit(&state_ptr->stopping, true, memory_order_release);
    drop_legacy_queue(&state_ptr->high_priority_queue, &state_ptr->high_pri_queue_mutex);
    drop_legacy_queue(&state_ptr->normal_priority_queue, &state_ptr->normal_pri_queue_mutex);
    drop_legacy_queue(&state_ptr->low_priority_queue, &state_ptr->low_pri_queue_mutex);
    job_system_drain();
}

void job_system_submit(JOB_INFO info) {
    if (!state_ptr || atomic_load_explicit(&state_ptr->stopping, memory_order_acquire)) {
        job_drop_legacy(&info);
        return;
    }

    RING_QUEUE* queue = &state_ptr->normal_priority_queue;
    YMUTEX* queue_mutex = &state_ptr->normal_pri_queue_mutex;
    if (info.priority == JOB_PRIORITY_HIGH) {
        queue = &state_ptr->high_priority_queue;
        queue_mutex = &state_ptr->high_pri_queue_mutex;
    } else if (info.priority == JOB_PRIORITY_LOW) {
        queue = &state_ptr->low_priority_queue;
        queue_mutex = &state_ptr->low_pri_queue_mutex;
    }

    owner_inc(info.owner_tag);
    atomic_fetch_add_explicit(&state_ptr->legacy_active, 1U, memory_order_relaxed);

    ymutex_lock(queue_mutex);
    ring_queue_enqueue(queue, &info);
    ymutex_unlock(queue_mutex);

    if (!state_ptr->single_threaded) {
        wake_io_one();
    }
}

#endif

// ============================================================================
// Shared Legacy Job Constructors
// ============================================================================

JOB_INFO job_create(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size) {
    return job_create_tagged(entry_point, on_success, on_fail, param_data, param_data_size, result_data_size, JOB_TYPE_GENERAL, JOB_PRIORITY_NORMAL, YJOB_OWNER_NONE);
}

JOB_INFO job_create_type(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type) {
    return job_create_tagged(entry_point, on_success, on_fail, param_data, param_data_size, result_data_size, type, JOB_PRIORITY_NORMAL, YJOB_OWNER_NONE);
}

JOB_INFO job_create_priority(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type, JOB_PRIORITY priority) {
    return job_create_tagged(entry_point, on_success, on_fail, param_data, param_data_size, result_data_size, type, priority, YJOB_OWNER_NONE);
}

JOB_INFO job_create_tagged(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type, JOB_PRIORITY priority, u32 owner_tag) {
    JOB_INFO job;
    job.entry_point = entry_point;
    job.on_success = on_success;
    job.on_fail = on_fail;
    job.type = type;
    job.priority = priority;
    job.owner_tag = owner_tag;

    job.param_data_size = param_data_size;
    if (param_data_size) {
        job.param_data = yallocate_aligned(param_data_size, 8, MEMORY_TAG_JOB);
        ycopy_memory(job.param_data, param_data, param_data_size);
    } else {
        job.param_data = 0;
    }

    job.result_data_size = result_data_size;
    if (result_data_size) {
        job.result_data = yallocate_aligned(result_data_size, 8, MEMORY_TAG_JOB);
    } else {
        job.result_data = 0;
    }

    return job;
}
