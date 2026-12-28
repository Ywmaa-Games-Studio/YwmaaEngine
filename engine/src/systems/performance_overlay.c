#include "performance_overlay.h"

#include "core/thread_profiler.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"
#include "ui/gui.h"
#include "ui/ui_host.h"

#include <stdio.h>

#define FRAMES_MAX 480   // for the slowest ones: 8 seconds at 60 Hz
#define GRAPH_FRAMES 120
#define LINES_MAX 24
#define REFRESH_SECONDS 0.5f  // faster can't be read
#define GOOD_MS (1000.0f / 60.0f)
#define GRAPH_MS (GOOD_MS * 3.0f)  // always the same, so that bars don't change their height afterwards

static const char* const names[PERFORMANCE_OVERLAY_COUNT] = {"hidden", "fps", "detailed"};

// Sums since the texts were last made.
typedef struct SUMS {
    f32 seconds;
    u32 frames;
    f64 game_ms;
    u32 game_count;
    f64 drawing_ms;
    f64 gpu_ms[RHI_GPU_TIMING_SCOPE_COUNT];
    u32 gpu_count;
} SUMS;

static struct {
    E_PERFORMANCE_OVERLAY mode;
    b8 has_own_key;
    E_KEYS key;
    b8 has_own_corner;
    E_UI_COMMON_CORNER corner;
    b8 is_built;  // by the program, in this frame

    f32 frames[FRAMES_MAX];  // in ms
    u32 frame_next, frame_count;
    f32 waiting;  // since the last picture of the main window
    b8 has_begun;
    SUMS sums;

    PERFORMANCE_TIMES times;
    char texts[LINES_MAX][96];
    UI_COMMON_OVERLAY_LINE lines[LINES_MAX];
    u32 line_count;
    f32 graph[GRAPH_FRAMES];
    THREAD_PROFILER_SNAPSHOT threads;
} state;

//START Choosing
static void measuring_restart(void) {
    state.frame_next = state.frame_count = state.line_count = 0;
    state.waiting = 0.0f;
    state.has_begun = false;
    state.sums = (SUMS){0};
    state.times = (PERFORMANCE_TIMES){0};
}

void performance_overlay_set(E_PERFORMANCE_OVERLAY mode) {
    if (mode < 0 || mode >= PERFORMANCE_OVERLAY_COUNT || mode == state.mode) return;
    if (state.mode == PERFORMANCE_OVERLAY_HIDDEN) measuring_restart();
    state.mode = mode;
    state.line_count = 0;  // the lines are others now
    state.sums = (SUMS){0};
}

E_PERFORMANCE_OVERLAY performance_overlay_get(void) { return state.mode; }

void performance_overlay_next(void) { performance_overlay_set((E_PERFORMANCE_OVERLAY)((state.mode + 1) % PERFORMANCE_OVERLAY_COUNT)); }

b8 performance_overlay_set_by_name(const char* name) {
    for (u32 i = 0; name && i < PERFORMANCE_OVERLAY_COUNT; ++i) {
        if (!strings_equal(name, names[i])) continue;
        performance_overlay_set((E_PERFORMANCE_OVERLAY)i);
        return true;
    }
    return false;
}

const char* performance_overlay_name(E_PERFORMANCE_OVERLAY mode) { return mode >= 0 && mode < PERFORMANCE_OVERLAY_COUNT ? names[mode] : names[0]; }

void performance_overlay_key_set(E_KEYS key) {
    state.has_own_key = true;
    state.key = key;
}

void performance_overlay_corner_set(E_UI_COMMON_CORNER corner) {
    state.has_own_corner = true;
    state.corner = corner;
}
//END Choosing

//START Measuring
static void frame_add(f32 seconds) {
    state.frames[state.frame_next] = seconds * 1000.0f;
    state.frame_next = (state.frame_next + 1) % FRAMES_MAX;
    if (state.frame_count < FRAMES_MAX) state.frame_count++;
    state.sums.seconds += seconds;
    state.sums.frames++;
    if (state.mode != PERFORMANCE_OVERLAY_DETAILED) return;
    // Of the frame before.
    RENDERER_FRAME_STATS stats;
    renderer_frame_stats_get(&stats);
    state.sums.drawing_ms += stats.cpu_render_views_ms;
    if (!stats.gpu_timing_valid) return;
    const f64 gpu[RHI_GPU_TIMING_SCOPE_COUNT] = {stats.gpu_frame_ms, stats.gpu_shadow_ms, stats.gpu_world_ms, stats.gpu_post_ms, stats.gpu_ui_ms};
    for (u32 i = 0; i < RHI_GPU_TIMING_SCOPE_COUNT; ++i) state.sums.gpu_ms[i] += gpu[i];
    state.sums.gpu_count++;
}

static void times_update(void) {
    // The slowest hundredth, at least one.
    f32 slowest[FRAMES_MAX / 100 + 1] = {0};
    const u32 wanted = YMAX(state.frame_count / 100, 1u);
    for (u32 i = 0; i < state.frame_count; ++i) {
        f32 ms = state.frames[i];
        for (u32 k = 0; k < wanted; ++k) {
            if (ms <= slowest[k]) continue;
            const f32 other = slowest[k];
            slowest[k] = ms;
            ms = other;
        }
    }
    f32 sum = 0.0f;
    for (u32 k = 0; k < wanted; ++k) sum += slowest[k];
    const f32 average = state.sums.seconds / (f32)state.sums.frames;
    state.times = (PERFORMANCE_TIMES){
        .fps = average > 0.0f ? 1.0f / average : 0.0f,
        .frame_ms = average * 1000.0f,
        .low_fps = sum > 0.0f ? 1000.0f * (f32)wanted / sum : 0.0f,
        .slowest_ms = slowest[0]};
}

PERFORMANCE_TIMES performance_overlay_times_get(void) { return state.times; }

void performance_overlay_game_time_add(f64 seconds) {
    if (state.mode == PERFORMANCE_OVERLAY_HIDDEN) return;
    state.sums.game_ms += seconds * 1000.0;
    state.sums.game_count++;
}
//END Measuring

//START Texts
static const Color quiet = {{{0.66f, 0.71f, 0.78f, 1.0f}}};

static Color fps_color(f32 fps) {
    return fps >= 55.0f ? (Color){{{0.45f, 0.92f, 0.60f, 1.0f}}} : fps >= 28.0f ? (Color){{{0.98f, 0.80f, 0.35f, 1.0f}}} : (Color){{{1.0f, 0.45f, 0.40f, 1.0f}}};
}

// Returns where its value goes, or its label if that is 0.
static char* line_add(const char* label, Color color) {
    if (state.line_count == LINES_MAX) state.line_count--;
    char* text = state.texts[state.line_count];
    text[0] = 0;
    state.lines[state.line_count++] = (UI_COMMON_OVERLAY_LINE){.label = label ? label : text, .value = label ? text : 0, .color = color};
    return text;
}
#define LINE(label, color, ...) snprintf(line_add(label, color), sizeof(state.texts[0]), __VA_ARGS__)

static void count_write(char text[32], u64 count) {
    if (count >= 10000000) snprintf(text, 32, "%.0f M", (f64)count / 1.0e6);
    else if (count >= 1000000) snprintf(text, 32, "%.1f M", (f64)count / 1.0e6);
    else if (count >= 10000) snprintf(text, 32, "%.0f k", (f64)count / 1.0e3);
    else snprintf(text, 32, "%llu", (unsigned long long)count);
}

// Always the same lines, so that nothing moves while one reads. What isn't known, or didn't happen, has a dash.
#define NOTHING "-"
static void details_write(void) {
    const Color normal = {0};
    const SUMS* sums = &state.sums;
    LINE("Frame", normal, "%.1f ms", state.times.frame_ms);
    LINE("Slowest", normal, "%.1f ms", state.times.slowest_ms);
    LINE("1% low", normal, "%.0f FPS", state.times.low_fps);
    LINE("CPU: game and UI", normal, "%.2f ms", sums->game_ms / YMAX(sums->game_count, 1u));
    LINE("CPU: drawing", normal, "%.2f ms", sums->drawing_ms / sums->frames);
    thread_profiler_snapshot(&state.threads);
    LINE("CPU: other threads", normal, "%.0f %%", state.threads.frame_avg_util_pct);
    static const char* const labels[RHI_GPU_TIMING_SCOPE_COUNT] = {"GPU", "   Shadows", "   World", "   Effects", "   UI"};
    for (u32 i = 0; i < RHI_GPU_TIMING_SCOPE_COUNT; ++i) {
        // Not every picture is measured in parts, such as that of the editor's Viewport.
        if (sums->gpu_ms[i] > 0.0) LINE(labels[i], i ? quiet : normal, "%.2f ms", sums->gpu_ms[i] / sums->gpu_count);
        else LINE(labels[i], i ? quiet : normal, NOTHING);
    }

    RENDERER_FRAME_STATS stats;
    renderer_frame_stats_get(&stats);
    char count[32];
    LINE("Draw calls", normal, "%u", stats.draw_calls);
    count_write(count, stats.triangles);
    LINE("Triangles", normal, "%s", count);

    MEMORY_HEAP_STATS heap;
    ymemory_heap_stats(&heap);
    LINE("Memory", normal, "%.0f MiB", (f64)heap.used / MEBIBYTES(1));
    RHI_VRAM_BUDGET video = {0};
    if (renderer_vram_budget_get(&video) && video.valid) LINE("Video memory", normal, "%.0f of %.0f MiB", (f64)video.usage_bytes / MEBIBYTES(1), (f64)video.budget_bytes / MEBIBYTES(1));
    else LINE("Video memory", normal, NOTHING);

    const UI_HOST* host = ui_host_get_current();
    if (host) LINE("Window", quiet, "%.0f x %.0f", host->frame.width, host->frame.height);
    LINE(renderer_get_backend_api() == RENDERER_BACKEND_API_WEBGPU ? "WebGPU" : "Vulkan", quiet, renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) ? "VSync on" : "VSync off");
    const RHI_CAPABILITIES* device = renderer_device_capabilities_get();
    if (device && device->device_name[0]) LINE(0, quiet, "%s", device->device_name);
}

static void lines_update(void) {
    const b8 is_due = state.sums.seconds >= REFRESH_SECONDS || state.line_count == 0;
    if (!is_due || !state.sums.frames) return;
    times_update();
    state.line_count = 0;
    LINE("FPS", fps_color(state.times.fps), "%.0f", state.times.fps);
    state.lines[0].is_large = true;
    if (state.mode == PERFORMANCE_OVERLAY_DETAILED) details_write();
    state.sums = (SUMS){0};
}
//END Texts

//START Every frame
void performance_overlay_frame_begin(f64 seconds, b8 draws_main) {
    // Here, because the program may use other input states in its update.
    const E_KEYS key = state.has_own_key ? state.key : KEY_F3;
    if (key && input_is_key_just_pressed(key)) performance_overlay_next();
    state.is_built = false;
    if (state.mode == PERFORMANCE_OVERLAY_HIDDEN) return;
    state.waiting += (f32)seconds;
    if (!draws_main) return;
    // The first one began before it was shown.
    if (state.has_begun) frame_add(state.waiting);
    state.has_begun = true;
    state.waiting = 0.0f;
}

static void build(b8 is_inside) {
    if (state.mode == PERFORMANCE_OVERLAY_HIDDEN) return;
    lines_update();
    if (!state.line_count) return;
    UI_COMMON_OVERLAY overlay = {
        .key = "performance_overlay", .corner = state.has_own_corner ? state.corner : UI_COMMON_CORNER_TOP_RIGHT, .is_inside = is_inside, .width = 8.0f, .lines = state.lines, .line_count = state.line_count};
    if (state.mode == PERFORMANCE_OVERLAY_DETAILED) {
        // The newest at the right; at first the left is empty.
        const u32 count = YMIN(state.frame_count, GRAPH_FRAMES);
        yzero_memory(state.graph, sizeof(state.graph));
        for (u32 i = 0; i < count; ++i) {
            state.graph[GRAPH_FRAMES - 1 - i] = state.frames[(state.frame_next + FRAMES_MAX - 1 - i) % FRAMES_MAX];
        }
        overlay.width = 19.0f;
        overlay.graph = state.graph;
        overlay.graph_count = GRAPH_FRAMES;
        overlay.graph_max = GRAPH_MS;
        overlay.graph_good = GOOD_MS;
    }
    gui_overlay(&overlay);
}

void performance_overlay_build(void) {
    if (state.is_built) return;
    state.is_built = true;
    build(true);
}

void performance_overlay_frame_build(void) {
    if (!state.is_built) build(false);
}
//END Every frame
