#pragma once
// Thread & CPU topology profiler panel (Main, Render, Frame-Compute, Background/I/O tracks,
// utilization/idle-park timelines). Zero heap allocations; works with ywmaa_ui, imgui_ui, or no UI.

#include <defines.h>
#include <core/thread_profiler.h>

typedef struct PANEL_PROFILER_STATE {
    b8 open;
    b8 paused;
    THREAD_PROFILER_SNAPSHOT snapshot;
    char machine[256], frames[256];  // the texts above the timeline. While it is paused, they stay, too
    f32 plot_scratch[THREAD_PROFILER_HISTORY_FRAMES];
} PANEL_PROFILER_STATE;

void panel_profiler_init(PANEL_PROFILER_STATE* state);
void panel_profiler_draw_contents(PANEL_PROFILER_STATE* state);
void panel_profiler_overlay_build(PANEL_PROFILER_STATE* state);
