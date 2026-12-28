#include "panel_profiler.h"

#include "editor_theme.h"

#include <core/metrics.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <platform/cpu_topology.h>
#include <renderer/renderer_frontend.h>
#include <systems/job_system.h>
#include <ui/gui.h>

#ifdef YUI_YWMAA
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>
#endif
#ifdef YUI_IMGUI
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#endif

void panel_profiler_init(PANEL_PROFILER_STATE* state) {
    if (!state) {
        return;
    }
    yzero_memory(state, sizeof(*state));
}

static const char* core_class_tag(E_CPU_CORE_CLASS cls) {
    switch (cls) {
        case CPU_CORE_CLASS_PERFORMANCE: return "P";
        case CPU_CORE_CLASS_EFFICIENCY: return "E";
        default: return "A";
    }
}

#ifdef YUI_YWMAA
static Color track_color(E_THREAD_TRACK_KIND kind) {
    switch (kind) {
        case THREAD_TRACK_KIND_MAIN: return (Color){{{0.30f, 0.65f, 1.00f, 1.0f}}};
        case THREAD_TRACK_KIND_RENDER: return (Color){{{0.72f, 0.45f, 1.00f, 1.0f}}};
        case THREAD_TRACK_KIND_FRAME_WORKER: return (Color){{{0.30f, 0.85f, 0.50f, 1.0f}}};
        case THREAD_TRACK_KIND_IO_WORKER: return (Color){{{0.95f, 0.70f, 0.25f, 1.0f}}};
        default: return (Color){{{0.60f, 0.65f, 0.72f, 1.0f}}};
    }
}
#endif

static void draw_timeline_canvas(PANEL_PROFILER_STATE* state) {
    const THREAD_PROFILER_SNAPSHOT* snap = &state->snapshot;
    u32 active_count = snap->active_track_count;
    if (active_count == 0U) {
        gui_label("No thread profiler tracks active yet.");
        return;
    }

#ifdef YUI_YWMAA
    if (gui_is("ywmaa_ui")) {
        const f32 scale = editor_tool_scale();
        const f32 w = 480.0f * scale;
        const f32 lane_h = 18.0f * scale;
        const f32 lane_gap = 3.0f * scale;
        const f32 pad = 6.0f * scale;
        const f32 label_w = 104.0f * scale;
        const f32 stats_w = 96.0f * scale;
        const f32 chart_w = w - label_w - stats_w - pad * 2.0f;
        const f32 h = pad * 2.0f + (f32)active_count * (lane_h + lane_gap);
        u32 cmd_cap = 16U + active_count * (6U + THREAD_PROFILER_HISTORY_FRAMES);
        UI_PAINT_LIST* paint = ui_paint_list_begin(cmd_cap);
        if (paint) {
            const UI_THEME* theme = ui_theme_get();
            Color bg = {{{0.08f, 0.09f, 0.12f, 0.96f}}};
            Color lane_bg = {{{0.13f, 0.15f, 0.20f, 1.0f}}};
            Color text_col = theme ? theme->text : (Color){{{0.92f, 0.94f, 0.98f, 1.0f}}};
            Color dim_col = {{{0.65f, 0.70f, 0.78f, 1.0f}}};
            if (theme && theme->font_size_small > 0.0f) {
                bg = theme->input;
                lane_bg = theme->button;
                dim_col = theme->text_muted;
            }

            ui_paint_rect(paint, 0.0f, 0.0f, w, h, 4.0f, bg);

            u32 hist_n = snap->history_count;
            u32 row = 0U;
            for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
                const THREAD_TRACK_SNAPSHOT* tr = &snap->tracks[i];
                if (!tr->active) {
                    continue;
                }
                f32 y = pad + (f32)row * (lane_h + lane_gap);
                f32 x_chart = pad + label_w;
                Color col = track_color(tr->kind);

                char lbl[40];
                string_format(lbl, "%s [%s]", tr->name, core_class_tag(tr->core_class));
                ui_paint_text(paint, pad, y + 2.0f * scale, 11.0f * scale, text_col, lbl);

                ui_paint_rect(paint, x_chart, y, chart_w, lane_h, 2.0f, lane_bg);
                if (hist_n > 0U) {
                    f32 bar_w = chart_w / (f32)THREAD_PROFILER_HISTORY_FRAMES;
                    if (bar_w < 1.0f) bar_w = 1.0f;
                    u32 start_slot = THREAD_PROFILER_HISTORY_FRAMES - hist_n;
                    for (u32 s = 0U; s < hist_n; ++s) {
                        f32 util = tr->util_history[s] * 0.01f;
                        if (util <= 0.005f) {
                            continue;
                        }
                        if (util > 1.0f) util = 1.0f;
                        f32 bh = util * (lane_h - 2.0f);
                        if (bh < 1.0f) bh = 1.0f;
                        f32 bx = x_chart + (f32)(start_slot + s) * (chart_w / (f32)THREAD_PROFILER_HISTORY_FRAMES);
                        f32 by = y + lane_h - 1.0f - bh;
                        ui_paint_rect(paint, bx, by, bar_w, bh, 0.0f, col);
                    }
                } else if (tr->util_pct > 0.0f) {
                    f32 fill = (tr->util_pct * 0.01f) * chart_w;
                    if (fill > chart_w) fill = chart_w;
                    ui_paint_rect(paint, x_chart, y + 1.0f, fill, lane_h - 2.0f, 1.0f, col);
                }

                char stat[40];
                string_format(stat, "%.1f%% p:%.0f%%", tr->util_pct, tr->park_pct);
                ui_paint_text(paint, x_chart + chart_w + 6.0f * scale, y + 2.0f * scale, 10.5f * scale, dim_col, stat);
                row++;
            }

            ui_custom_canvas("thread_profiler_timeline", "Thread Timeline", w, h, paint);
            return;
        }
    }
#endif
#ifdef YUI_IMGUI
    if (gui_is("imgui_ui")) {
        for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
            const THREAD_TRACK_SNAPSHOT* tr = &snap->tracks[i];
            if (!tr->active) {
                continue;
            }
            char lbl[64];
            string_format(lbl, "%s [%s] %.1f%% (park %.0f%%)", tr->name, core_class_tag(tr->core_class), tr->util_pct, tr->park_pct);
            u32 count = snap->history_count > 0U ? snap->history_count : 1U;
            if (snap->history_count > 0U) {
                for (u32 s = 0U; s < snap->history_count; ++s) {
                    state->plot_scratch[s] = tr->util_history[s];
                }
            } else {
                state->plot_scratch[0] = tr->util_pct;
            }
            igPlotLines_FloatPtr(tr->name, state->plot_scratch, (int)count, 0, lbl, 0.0f, 100.0f, (ImVec2_c){0.0f, 34.0f}, (int)sizeof(f32));
        }
        return;
    }
#endif
    gui_label("Thread timeline ready (see numeric breakdown below).");
}

static void texts_update(PANEL_PROFILER_STATE* state) {
    const CPU_TOPOLOGY* topo = cpu_topology_get();
    METRICS_FRAME_STATS ms;
    metrics_frame_stats(&ms);
    RENDERER_FRAME_STATS rs;
    renderer_frame_stats_get(&rs);
    string_format(
        state->machine,
        "CPU: %u cores (%uP + %uE, %s, clusters=%u) | Frame: %u | I/O: %u | Render: %s",
        topo->total_core_count,
        topo->p_core_count,
        topo->e_core_count,
        topo->is_heterogeneous ? "Hybrid" : "Uniform",
        topo->cluster_count,
        job_system_worker_count(),
        job_system_io_worker_count(),
        renderer_render_thread_is_overlapped() ? "1-frame" : "0-lag");
    char gpu[32] = "";
    if (rs.gpu_timing_valid) string_format(gpu, " | GPU %.2f ms", rs.gpu_frame_ms);
    string_format(
        state->frames,
        "FPS: %.1f | avg %.2f p50 %.2f p95 %.2f p99 %.2f ms%s | Idle Park %.1f%%",
        ms.fps, ms.avg_ms, ms.p50_ms, ms.p95_ms, ms.p99_ms, gpu,
        state->snapshot.idle_park_ratio_pct);
}

void panel_profiler_draw_contents(PANEL_PROFILER_STATE* state) {
    if (!state) {
        return;
    }
    if (!state->paused) {
        thread_profiler_snapshot(&state->snapshot);
        texts_update(state);
    }
    gui_label(state->machine);
    gui_label(state->frames);

    gui_row_begin();
    if (gui_button_key("prof_pause", state->paused ? "Resume" : "Pause")) {
        state->paused = !state->paused;
    }
    if (gui_button_key("prof_reset", "Reset")) {
        thread_profiler_reset();
        thread_profiler_snapshot(&state->snapshot);
    }
    if (gui_button_key("prof_log", "Log [PERF]")) {
        renderer_frame_stats_log();
    }
    gui_row_end();

    gui_separator();
    draw_timeline_canvas(state);
    gui_separator();

    char line[256];
    gui_label("Threads (busy / util / park / jobs / steals):");
    gui_scroll_begin("prof_track_list", 180.0f * editor_tool_scale());
    for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
        const THREAD_TRACK_SNAPSHOT* tr = &state->snapshot.tracks[i];
        if (!tr->active) {
            continue;
        }
        string_format(
            line,
            "%-12s [%s]  %5.2f ms  %5.1f%%  park %5.1f%%  jobs %llu  steals %llu",
            tr->name,
            core_class_tag(tr->core_class),
            tr->busy_ms,
            tr->util_pct,
            tr->park_pct,
            (unsigned long long)tr->jobs_last_frame,
            (unsigned long long)tr->steals_last_frame);
        gui_label(line);
    }
    gui_scroll_end();
}

void panel_profiler_overlay_build(PANEL_PROFILER_STATE* state) {
    if (!state || !state->open) {
        return;
    }
    const f32 scale = editor_tool_scale();
    GUI_WINDOW_CONFIG cfg = {.position = {{{500.0f, 24.0f}}}, .size = {{{520.0f * scale, 470.0f * scale}}}};
    if (!gui_window_begin_key("thread_profiler", "Thread Profiler##thread_profiler", &cfg, &state->open)) {
        gui_window_end();
        return;
    }
    panel_profiler_draw_contents(state);
    gui_window_end();
}
