#pragma once

#include "defines.h"
#include "platform/cpu_topology.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Fixed per-thread telemetry track slots (zero heap allocations). */
#define THREAD_PROFILER_MAX_FRAME_TRACKS 16U
#define THREAD_PROFILER_MAX_IO_TRACKS 4U
#define THREAD_PROFILER_MAX_TRACKS (2U + THREAD_PROFILER_MAX_FRAME_TRACKS + THREAD_PROFILER_MAX_IO_TRACKS)
#define THREAD_PROFILER_HISTORY_FRAMES 120U
#define THREAD_PROFILER_NAME_MAX 24U

#define THREAD_TRACK_MAIN 0U
#define THREAD_TRACK_RENDER 1U
#define THREAD_TRACK_FRAME_BASE 2U
#define THREAD_TRACK_IO_BASE (THREAD_TRACK_FRAME_BASE + THREAD_PROFILER_MAX_FRAME_TRACKS)

typedef enum E_THREAD_TRACK_KIND {
    THREAD_TRACK_KIND_NONE = 0,
    THREAD_TRACK_KIND_MAIN = 1,
    THREAD_TRACK_KIND_RENDER = 2,
    THREAD_TRACK_KIND_FRAME_WORKER = 3,
    THREAD_TRACK_KIND_IO_WORKER = 4,
} E_THREAD_TRACK_KIND;

typedef struct THREAD_TRACK_SNAPSHOT {
    u32 track_id;
    E_THREAD_TRACK_KIND kind;
    E_CPU_CORE_CLASS core_class;
    b8 active;
    b8 is_inline;
    char name[THREAD_PROFILER_NAME_MAX];
    f32 busy_ms;           // Active time during the most recent frame window
    f32 parked_ms;         // Parked/sleeping time during the most recent frame window
    f32 util_pct;          // 0..100 active / window
    f32 park_pct;          // 0..100 parked / window
    u64 jobs_last_frame;
    u64 steals_last_frame;
    u64 wakeups_last_frame;
    u64 total_jobs;
    u64 total_steals;
    u64 total_wakeups;
    f32 util_history[THREAD_PROFILER_HISTORY_FRAMES];  // Chronological oldest..newest (0..100)
} THREAD_TRACK_SNAPSHOT;

typedef struct THREAD_PROFILER_SNAPSHOT {
    u32 active_track_count;
    u32 history_count;
    u64 frame_count;
    f32 last_frame_ms;
    f32 main_util_pct;
    f32 render_util_pct;
    f32 frame_avg_util_pct;
    f32 io_avg_util_pct;
    f32 idle_park_ratio_pct;  // Average park% across dedicated worker + overlapped render tracks
    f32 frame_ms_history[THREAD_PROFILER_HISTORY_FRAMES];
    THREAD_TRACK_SNAPSHOT tracks[THREAD_PROFILER_MAX_TRACKS];
} THREAD_PROFILER_SNAPSHOT;

/** @brief Resets all counters, history, and registrations? No: keeps registered tracks, clears counters/history. */
YAPI void thread_profiler_reset(void);

/** @brief Registers a thread/worker telemetry slot (safe to call from init threads). */
YAPI void thread_profiler_track_register(
    u32 track_id,
    E_THREAD_TRACK_KIND kind,
    E_CPU_CORE_CLASS core_class,
    b8 is_inline,
    const char* name);

/** @brief Unregisters a thread/worker telemetry slot (safe after thread join). */
YAPI void thread_profiler_track_unregister(u32 track_id);

/** @brief Marks the beginning of an active work burst on `track_id`. */
YAPI void thread_profiler_work_begin(u32 track_id);

/** @brief Flushes elapsed active time and job/steal deltas mid-burst (resets burst anchor to now). */
YAPI void thread_profiler_work_checkpoint(u32 track_id, u64 jobs_delta, u64 steals_delta);

/** @brief Marks the end of an active work burst on `track_id`. */
YAPI void thread_profiler_work_end(u32 track_id, u64 jobs_delta, u64 steals_delta);

/** @brief Marks entry into an OS park/sleep wait (zero-spin idle telemetry). */
YAPI void thread_profiler_park_begin(u32 track_id);

/** @brief Marks wakeup from an OS park/sleep wait. */
YAPI void thread_profiler_park_end(u32 track_id);

/** @brief Advances the rolling 120-frame window (called once per frame on Main Thread). */
YAPI void thread_profiler_frame_end(f64 frame_elapsed_seconds);

/** @brief Copies the latest per-thread telemetry snapshot and history into `out_snapshot`. */
YAPI void thread_profiler_snapshot(THREAD_PROFILER_SNAPSHOT* out_snapshot);

#ifdef __cplusplus
}
#endif
