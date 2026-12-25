#pragma once

#include <defines.h>
#include <core/ymemory.h>
#include <renderer/render_device.h>

#define GAME_MEMORY_OVERLAY_MAX_SAMPLES (YMEMORY_HISTORY_CAPACITY > 0 ? YMEMORY_HISTORY_CAPACITY : 1U)

typedef struct GAME_MEMORY_OVERLAY_STATE {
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
    YMEMORY_SNAPSHOT snapshots[GAME_MEMORY_OVERLAY_MAX_SAMPLES];
    f32 plot_values[GAME_MEMORY_OVERLAY_MAX_SAMPLES];
} GAME_MEMORY_OVERLAY_STATE;

void game_memory_overlay_init(GAME_MEMORY_OVERLAY_STATE* overlay);
void game_memory_overlay_build(GAME_MEMORY_OVERLAY_STATE* overlay);
