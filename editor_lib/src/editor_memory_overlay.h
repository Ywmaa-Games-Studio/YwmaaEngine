#pragma once
// How much memory each part of the engine uses, now and over the last two minutes. Works with any UI (ui/gui.h), and without
// the rest of the editor.

#include <defines.h>
#include <core/ymemory.h>
#include <renderer/render_device.h>

#define EDITOR_MEMORY_OVERLAY_MAX_SAMPLES (YMEMORY_HISTORY_CAPACITY > 0 ? YMEMORY_HISTORY_CAPACITY : 1U)

typedef struct EDITOR_MEMORY_OVERLAY_STATE {
    b8 open;
    b8 show_all_tags;
    i32 selected_tag;  // -1 = Total Heap, 0..MEMORY_TAG_MAX_TAGS-1 = specific tag
    b8 last_check_ran;
    b8 last_check_ok;
    b8 has_checkpoint;
    YMEMORY_CHECKPOINT checkpoint;
    YMEMORY_LEAK_ENTRY checkpoint_entries[16];
    RHI_VRAM_BUDGET vram_budget;
    u32 vram_poll_counter;
    YMEMORY_SNAPSHOT snapshots[EDITOR_MEMORY_OVERLAY_MAX_SAMPLES];
    f32 plot_values[EDITOR_MEMORY_OVERLAY_MAX_SAMPLES];
} EDITOR_MEMORY_OVERLAY_STATE;

void editor_memory_overlay_init(EDITOR_MEMORY_OVERLAY_STATE* overlay);
void editor_memory_overlay_build(EDITOR_MEMORY_OVERLAY_STATE* overlay);
