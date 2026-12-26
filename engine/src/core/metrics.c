#include "metrics.h"
#include "core/ymemory.h"

#define METRICS_SAMPLE_COUNT 120

typedef struct METRICS_STATE {
    u32 frame_avg_counter;
    u32 sample_count;
    u64 total_frames;
    f64 ms_times[METRICS_SAMPLE_COUNT];
    f64 ms_avg;
    i32 frames;
    f64 accumulated_frame_ms;
    f64 fps;
} METRICS_STATE;

static METRICS_STATE* state_ptr = 0;

void metrics_init(void) {
    if (!state_ptr) {
        state_ptr = yallocate(sizeof(METRICS_STATE), MEMORY_TAG_ENGINE);
        yzero_memory(state_ptr, sizeof(METRICS_STATE));
    }
}

void metrics_shutdown(void) {
    if (state_ptr) yfree(state_ptr);
    state_ptr = 0;
}

void metrics_update(f64 frame_elapsed_time) {
    if (!state_ptr) {
        return;
    }

    f64 frame_ms = (frame_elapsed_time * 1000.0);
    state_ptr->ms_times[state_ptr->frame_avg_counter] = frame_ms;
    state_ptr->frame_avg_counter = (state_ptr->frame_avg_counter + 1) % METRICS_SAMPLE_COUNT;
    if (state_ptr->sample_count < METRICS_SAMPLE_COUNT) {
        state_ptr->sample_count++;
    }
    state_ptr->total_frames++;

    f64 sum = 0.0;
    for (u32 i = 0; i < state_ptr->sample_count; ++i) {
        sum += state_ptr->ms_times[i];
    }
    state_ptr->ms_avg = sum / (f64)state_ptr->sample_count;

    // Calculate frames per second.
    state_ptr->accumulated_frame_ms += frame_ms;
    if (state_ptr->accumulated_frame_ms > 1000.0) {
        state_ptr->fps = (f64)state_ptr->frames;
        state_ptr->accumulated_frame_ms -= 1000.0;
        state_ptr->frames = 0;
    }

    // Count all frames.
    state_ptr->frames++;
}

f64 metrics_fps(void) {
    if (!state_ptr) {
        return 0;
    }

    return state_ptr->fps;
}

f64 metrics_frame_time(void) {
    if (!state_ptr) {
        return 0;
    }

    return state_ptr->ms_avg;
}

void metrics_frame(f64* out_fps, f64* out_frame_ms) {
    if (!state_ptr) {
        *out_fps = 0;
        *out_frame_ms = 0;
        return;
    }

    *out_fps = state_ptr->fps;
    *out_frame_ms = state_ptr->ms_avg;
}

void metrics_frame_stats(METRICS_FRAME_STATS* out_stats) {
    if (!out_stats) {
        return;
    }
    yzero_memory(out_stats, sizeof(METRICS_FRAME_STATS));
    if (!state_ptr || state_ptr->sample_count == 0) {
        return;
    }

    u32 count = state_ptr->sample_count;
    f64 sorted[METRICS_SAMPLE_COUNT];
    for (u32 i = 0; i < count; ++i) {
        sorted[i] = state_ptr->ms_times[i];
    }
    // Simple insertion sort (window <= 120).
    for (u32 i = 1; i < count; ++i) {
        f64 key = sorted[i];
        u32 j = i;
        while (j > 0 && sorted[j - 1] > key) {
            sorted[j] = sorted[j - 1];
            j--;
        }
        sorted[j] = key;
    }

    out_stats->sample_count = count;
    out_stats->total_frames = state_ptr->total_frames;
    out_stats->avg_ms = state_ptr->ms_avg;
    out_stats->min_ms = sorted[0];
    out_stats->max_ms = sorted[count - 1];
    out_stats->p50_ms = sorted[((count - 1) * 50) / 100];
    out_stats->p95_ms = sorted[((count - 1) * 95) / 100];
    out_stats->p99_ms = sorted[((count - 1) * 99) / 100];
    out_stats->fps = state_ptr->fps > 0.0
        ? state_ptr->fps
        : (state_ptr->ms_avg > 0.0 ? 1000.0 / state_ptr->ms_avg : 0.0);
}
