#include "thread_profiler.h"
#include "math/ysim_math.h"

#include "core/ymemory.h"
#include "platform/platform.h"

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define TP_NO_THREADS 1
#else
#include <stdatomic.h>
#endif

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_NONE)
#include <time.h>
#elif defined(YPLATFORM_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(TP_NO_THREADS)
#define TP_ATOMIC_U32 u32
#define TP_ATOMIC_U64 u64
#define tp_load_u32(p) (*(p))
#define tp_store_u32(p, v) (*(p) = (v))
#define tp_load_u64(p) (*(p))
#define tp_store_u64(p, v) (*(p) = (v))
#define tp_add_u64(p, v) (*(p) += (v))
static void tp_snap_lock(u32* lock) { (void)lock; }
static void tp_snap_unlock(u32* lock) { (void)lock; }
#else
#define TP_ATOMIC_U32 _Atomic u32
#define TP_ATOMIC_U64 _Atomic u64
#define tp_load_u32(p) atomic_load_explicit((p), memory_order_acquire)
#define tp_store_u32(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define tp_load_u64(p) atomic_load_explicit((p), memory_order_relaxed)
#define tp_store_u64(p, v) atomic_store_explicit((p), (v), memory_order_relaxed)
#define tp_add_u64(p, v) atomic_fetch_add_explicit((p), (v), memory_order_relaxed)
static void tp_snap_lock(_Atomic u32* lock) {
    while (atomic_exchange_explicit(lock, 1U, memory_order_acquire) != 0U) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}
static void tp_snap_unlock(_Atomic u32* lock) {
    atomic_store_explicit(lock, 0U, memory_order_release);
}
#endif

static u64 tp_now_ns(void) {
#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_NONE)
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ULL + (u64)ts.tv_nsec;
#elif defined(YPLATFORM_WINDOWS)
    static LARGE_INTEGER freq = {0};
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    if (freq.QuadPart <= 0) {
        return 0ULL;
    }
    return (u64)(((double)counter.QuadPart * 1000000000.0) / (double)freq.QuadPart);
#else
    ysim_tick_guard_suspend();
    f64 t = platform_get_absolute_time();
    ysim_tick_guard_resume();
    return t > 0.0 ? (u64)(t * 1000000000.0) : 0ULL;
#endif
}

typedef struct TP_TRACK_STATE {
#if defined(TP_NO_THREADS)
    u32 registered;
    u32 kind;
    u32 core_class;
    u32 is_inline;
    u64 active_ns;
    u64 parked_ns;
    u64 jobs_executed;
    u64 steals;
    u64 wakeups;
    u64 active_since_ns;
    u64 park_since_ns;
#else
    _Alignas(64) _Atomic u32 registered;
    _Atomic u32 kind;
    _Atomic u32 core_class;
    _Atomic u32 is_inline;
    _Atomic u64 active_ns;
    _Atomic u64 parked_ns;
    _Atomic u64 jobs_executed;
    _Atomic u64 steals;
    _Atomic u64 wakeups;
    _Atomic u64 active_since_ns;
    _Atomic u64 park_since_ns;
#endif
    char name[THREAD_PROFILER_NAME_MAX];
} TP_TRACK_STATE;

typedef struct TP_FRAME_HISTORY {
    u64 frame_count;
    u32 history_count;
    u32 history_head;
    f32 last_frame_ms;
    u64 last_sample_ns;
    u64 prev_active_ns[THREAD_PROFILER_MAX_TRACKS];
    u64 prev_parked_ns[THREAD_PROFILER_MAX_TRACKS];
    u64 prev_jobs[THREAD_PROFILER_MAX_TRACKS];
    u64 prev_steals[THREAD_PROFILER_MAX_TRACKS];
    u64 prev_wakeups[THREAD_PROFILER_MAX_TRACKS];
    f32 last_busy_ms[THREAD_PROFILER_MAX_TRACKS];
    f32 last_parked_ms[THREAD_PROFILER_MAX_TRACKS];
    f32 last_util_pct[THREAD_PROFILER_MAX_TRACKS];
    f32 last_park_pct[THREAD_PROFILER_MAX_TRACKS];
    u64 last_jobs[THREAD_PROFILER_MAX_TRACKS];
    u64 last_steals[THREAD_PROFILER_MAX_TRACKS];
    u64 last_wakeups[THREAD_PROFILER_MAX_TRACKS];
    f32 frame_ms_ring[THREAD_PROFILER_HISTORY_FRAMES];
    u16 util_permille_ring[THREAD_PROFILER_HISTORY_FRAMES][THREAD_PROFILER_MAX_TRACKS];
} TP_FRAME_HISTORY;

static TP_TRACK_STATE g_tracks[THREAD_PROFILER_MAX_TRACKS];
static TP_FRAME_HISTORY g_history;
static TP_ATOMIC_U32 g_snap_lock;

static void copy_track_name(char dst[THREAD_PROFILER_NAME_MAX], const char* src) {
    u32 i = 0U;
    if (src) {
        while (src[i] && i + 1U < THREAD_PROFILER_NAME_MAX) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

void thread_profiler_reset(void) {
    tp_snap_lock(&g_snap_lock);
    u64 now = tp_now_ns();
    yzero_memory(&g_history, sizeof(g_history));
    g_history.last_sample_ns = now;
    for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
        TP_TRACK_STATE* t = &g_tracks[i];
        tp_store_u64(&t->active_ns, 0ULL);
        tp_store_u64(&t->parked_ns, 0ULL);
        tp_store_u64(&t->jobs_executed, 0ULL);
        tp_store_u64(&t->steals, 0ULL);
        tp_store_u64(&t->wakeups, 0ULL);
        if (tp_load_u64(&t->active_since_ns) != 0ULL) {
            tp_store_u64(&t->active_since_ns, now);
        }
        if (tp_load_u64(&t->park_since_ns) != 0ULL) {
            tp_store_u64(&t->park_since_ns, now);
        }
    }
    tp_snap_unlock(&g_snap_lock);
}

void thread_profiler_track_register(
    u32 track_id,
    E_THREAD_TRACK_KIND kind,
    E_CPU_CORE_CLASS core_class,
    b8 is_inline,
    const char* name) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    tp_snap_lock(&g_snap_lock);
    TP_TRACK_STATE* t = &g_tracks[track_id];
    copy_track_name(t->name, name);
    tp_store_u32(&t->kind, (u32)kind);
    tp_store_u32(&t->core_class, (u32)core_class);
    tp_store_u32(&t->is_inline, is_inline ? 1U : 0U);
    tp_store_u64(&t->active_ns, 0ULL);
    tp_store_u64(&t->parked_ns, 0ULL);
    tp_store_u64(&t->jobs_executed, 0ULL);
    tp_store_u64(&t->steals, 0ULL);
    tp_store_u64(&t->wakeups, 0ULL);
    tp_store_u64(&t->active_since_ns, 0ULL);
    tp_store_u64(&t->park_since_ns, 0ULL);
    g_history.prev_active_ns[track_id] = 0ULL;
    g_history.prev_parked_ns[track_id] = 0ULL;
    g_history.prev_jobs[track_id] = 0ULL;
    g_history.prev_steals[track_id] = 0ULL;
    g_history.prev_wakeups[track_id] = 0ULL;
    g_history.last_busy_ms[track_id] = 0.0f;
    g_history.last_parked_ms[track_id] = 0.0f;
    g_history.last_util_pct[track_id] = 0.0f;
    g_history.last_park_pct[track_id] = 0.0f;
    g_history.last_jobs[track_id] = 0ULL;
    g_history.last_steals[track_id] = 0ULL;
    g_history.last_wakeups[track_id] = 0ULL;
    tp_store_u32(&t->registered, 1U);
    tp_snap_unlock(&g_snap_lock);
}

void thread_profiler_track_unregister(u32 track_id) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    tp_snap_lock(&g_snap_lock);
    TP_TRACK_STATE* t = &g_tracks[track_id];
    tp_store_u32(&t->registered, 0U);
    tp_store_u64(&t->active_since_ns, 0ULL);
    tp_store_u64(&t->park_since_ns, 0ULL);
    tp_snap_unlock(&g_snap_lock);
}

void thread_profiler_work_begin(u32 track_id) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    u64 now = tp_now_ns();
    if (now == 0ULL) {
        now = 1ULL;
    }
    tp_store_u64(&g_tracks[track_id].active_since_ns, now);
}

void thread_profiler_work_checkpoint(u32 track_id, u64 jobs_delta, u64 steals_delta) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    TP_TRACK_STATE* t = &g_tracks[track_id];
    u64 now = tp_now_ns();
    u64 start = tp_load_u64(&t->active_since_ns);
    if (start != 0ULL && now > start) {
        tp_add_u64(&t->active_ns, now - start);
    }
    tp_store_u64(&t->active_since_ns, now ? now : 1ULL);
    if (jobs_delta > 0ULL) {
        tp_add_u64(&t->jobs_executed, jobs_delta);
    }
    if (steals_delta > 0ULL) {
        tp_add_u64(&t->steals, steals_delta);
    }
}

void thread_profiler_work_end(u32 track_id, u64 jobs_delta, u64 steals_delta) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    TP_TRACK_STATE* t = &g_tracks[track_id];
    u64 now = tp_now_ns();
    u64 start = tp_load_u64(&t->active_since_ns);
    if (start != 0ULL && now > start) {
        tp_add_u64(&t->active_ns, now - start);
    }
    tp_store_u64(&t->active_since_ns, 0ULL);
    if (jobs_delta > 0ULL) {
        tp_add_u64(&t->jobs_executed, jobs_delta);
    }
    if (steals_delta > 0ULL) {
        tp_add_u64(&t->steals, steals_delta);
    }
}

void thread_profiler_park_begin(u32 track_id) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    u64 now = tp_now_ns();
    if (now == 0ULL) {
        now = 1ULL;
    }
    tp_store_u64(&g_tracks[track_id].park_since_ns, now);
}

void thread_profiler_park_end(u32 track_id) {
    if (track_id >= THREAD_PROFILER_MAX_TRACKS) {
        return;
    }
    TP_TRACK_STATE* t = &g_tracks[track_id];
    u64 now = tp_now_ns();
    u64 start = tp_load_u64(&t->park_since_ns);
    if (start != 0ULL && now > start) {
        tp_add_u64(&t->parked_ns, now - start);
    }
    tp_store_u64(&t->park_since_ns, 0ULL);
    tp_add_u64(&t->wakeups, 1ULL);
}

void thread_profiler_frame_end(f64 frame_elapsed_seconds) {
    tp_snap_lock(&g_snap_lock);
    u64 now = tp_now_ns();
    u64 window_ns = 0ULL;
    if (g_history.last_sample_ns != 0ULL && now > g_history.last_sample_ns) {
        window_ns = now - g_history.last_sample_ns;
    }
    if (frame_elapsed_seconds > 0.0) {
        u64 hint_ns = (u64)(frame_elapsed_seconds * 1000000000.0);
        if (window_ns == 0ULL) {
            window_ns = hint_ns;
        }
        g_history.last_frame_ms = (f32)(frame_elapsed_seconds * 1000.0);
    } else if (window_ns > 0ULL) {
        g_history.last_frame_ms = (f32)((f64)window_ns / 1000000.0);
    }
    g_history.last_sample_ns = now;
    if (window_ns == 0ULL) {
        window_ns = 1000000ULL;
    }

    u32 slot = g_history.history_head;
    g_history.frame_ms_ring[slot] = g_history.last_frame_ms;

    for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
        const TP_TRACK_STATE* t = &g_tracks[i];
        if (!tp_load_u32(&t->registered)) {
            g_history.util_permille_ring[slot][i] = 0U;
            continue;
        }

        u64 act = tp_load_u64(&t->active_ns);
        u64 act_since = tp_load_u64(&t->active_since_ns);
        if (act_since != 0ULL && now > act_since) {
            act += (now - act_since);
        }

        u64 prk = tp_load_u64(&t->parked_ns);
        u64 prk_since = tp_load_u64(&t->park_since_ns);
        if (prk_since != 0ULL && now > prk_since) {
            prk += (now - prk_since);
        }

        u64 d_act = act >= g_history.prev_active_ns[i] ? (act - g_history.prev_active_ns[i]) : 0ULL;
        u64 d_prk = prk >= g_history.prev_parked_ns[i] ? (prk - g_history.prev_parked_ns[i]) : 0ULL;
        if (d_act > window_ns) {
            d_act = window_ns;
        }
        if (d_prk > window_ns) {
            d_prk = window_ns;
        }

        g_history.prev_active_ns[i] = act;
        g_history.prev_parked_ns[i] = prk;

        u64 jobs = tp_load_u64(&t->jobs_executed);
        u64 steals = tp_load_u64(&t->steals);
        u64 wakeups = tp_load_u64(&t->wakeups);
        g_history.last_jobs[i] = jobs >= g_history.prev_jobs[i] ? (jobs - g_history.prev_jobs[i]) : 0ULL;
        g_history.last_steals[i] = steals >= g_history.prev_steals[i] ? (steals - g_history.prev_steals[i]) : 0ULL;
        g_history.last_wakeups[i] = wakeups >= g_history.prev_wakeups[i] ? (wakeups - g_history.prev_wakeups[i]) : 0ULL;
        g_history.prev_jobs[i] = jobs;
        g_history.prev_steals[i] = steals;
        g_history.prev_wakeups[i] = wakeups;

        f32 util = (f32)(100.0 * ((f64)d_act / (f64)window_ns));
        f32 park = (f32)(100.0 * ((f64)d_prk / (f64)window_ns));
        if (util > 100.0f) util = 100.0f;
        if (park > 100.0f) park = 100.0f;

        g_history.last_busy_ms[i] = (f32)((f64)d_act / 1000000.0);
        g_history.last_parked_ms[i] = (f32)((f64)d_prk / 1000000.0);
        g_history.last_util_pct[i] = util;
        g_history.last_park_pct[i] = park;
        g_history.util_permille_ring[slot][i] = (u16)(util * 10.0f);
    }

    g_history.history_head = (slot + 1U) % THREAD_PROFILER_HISTORY_FRAMES;
    if (g_history.history_count < THREAD_PROFILER_HISTORY_FRAMES) {
        g_history.history_count++;
    }
    g_history.frame_count++;
    tp_snap_unlock(&g_snap_lock);
}

void thread_profiler_snapshot(THREAD_PROFILER_SNAPSHOT* out_snapshot) {
    if (!out_snapshot) {
        return;
    }
    yzero_memory(out_snapshot, sizeof(*out_snapshot));

    tp_snap_lock(&g_snap_lock);
    u32 hist_count = g_history.history_count;
    u32 oldest = (g_history.history_head + THREAD_PROFILER_HISTORY_FRAMES - hist_count) % THREAD_PROFILER_HISTORY_FRAMES;

    out_snapshot->history_count = hist_count;
    out_snapshot->frame_count = g_history.frame_count;
    out_snapshot->last_frame_ms = g_history.last_frame_ms;

    for (u32 h = 0U; h < hist_count; ++h) {
        u32 ring_idx = (oldest + h) % THREAD_PROFILER_HISTORY_FRAMES;
        out_snapshot->frame_ms_history[h] = g_history.frame_ms_ring[ring_idx];
    }

    f32 frame_sum = 0.0f;
    u32 frame_n = 0U;
    f32 io_sum = 0.0f;
    u32 io_n = 0U;
    f32 park_sum = 0.0f;
    u32 park_n = 0U;

    for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
        const TP_TRACK_STATE* t = &g_tracks[i];
        if (!tp_load_u32(&t->registered)) {
            continue;
        }
        THREAD_TRACK_SNAPSHOT* dst = &out_snapshot->tracks[i];
        dst->track_id = i;
        dst->kind = (E_THREAD_TRACK_KIND)tp_load_u32(&t->kind);
        dst->core_class = (E_CPU_CORE_CLASS)tp_load_u32(&t->core_class);
        dst->active = true;
        dst->is_inline = tp_load_u32(&t->is_inline) != 0U;
        copy_track_name(dst->name, t->name);
        dst->busy_ms = g_history.last_busy_ms[i];
        dst->parked_ms = g_history.last_parked_ms[i];
        dst->util_pct = g_history.last_util_pct[i];
        dst->park_pct = g_history.last_park_pct[i];
        dst->jobs_last_frame = g_history.last_jobs[i];
        dst->steals_last_frame = g_history.last_steals[i];
        dst->wakeups_last_frame = g_history.last_wakeups[i];
        dst->total_jobs = tp_load_u64(&t->jobs_executed);
        dst->total_steals = tp_load_u64(&t->steals);
        dst->total_wakeups = tp_load_u64(&t->wakeups);

        for (u32 h = 0U; h < hist_count; ++h) {
            u32 ring_idx = (oldest + h) % THREAD_PROFILER_HISTORY_FRAMES;
            dst->util_history[h] = (f32)g_history.util_permille_ring[ring_idx][i] * 0.1f;
        }

        out_snapshot->active_track_count++;
        if (dst->kind == THREAD_TRACK_KIND_MAIN) {
            out_snapshot->main_util_pct = dst->util_pct;
        } else if (dst->kind == THREAD_TRACK_KIND_RENDER) {
            out_snapshot->render_util_pct = dst->util_pct;
            if (!dst->is_inline) {
                park_sum += dst->park_pct;
                park_n++;
            }
        } else if (dst->kind == THREAD_TRACK_KIND_FRAME_WORKER) {
            frame_sum += dst->util_pct;
            frame_n++;
            park_sum += dst->park_pct;
            park_n++;
        } else if (dst->kind == THREAD_TRACK_KIND_IO_WORKER) {
            io_sum += dst->util_pct;
            io_n++;
            park_sum += dst->park_pct;
            park_n++;
        }
    }

    out_snapshot->frame_avg_util_pct = frame_n ? (frame_sum / (f32)frame_n) : 0.0f;
    out_snapshot->io_avg_util_pct = io_n ? (io_sum / (f32)io_n) : 0.0f;
    out_snapshot->idle_park_ratio_pct = park_n ? (park_sum / (f32)park_n) : 0.0f;
    tp_snap_unlock(&g_snap_lock);
}
