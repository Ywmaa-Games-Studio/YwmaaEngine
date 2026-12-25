#pragma once
// Where the UI's memory comes from (UISystem.md, "Sizes and memory"). Three ways, chosen in UI_MEMORY_CONFIG:
//   - nothing set: the engine's memory, or malloc in a program without the engine
//   - block: everything comes out of one array of the program
//   - allocate and free: the program's own functions
//
//     static u8 block[48 * 1024];
//     UI_MEMORY memory;
//     ui_memory_create(&(UI_MEMORY_CONFIG){.block = block, .block_size = sizeof(block)}, &memory);
//     // Give &memory to ui_context_create, ui_fonts_create and ui_draw_list_create_in, and build everything once.
//     ui_memory_lock(&memory, true);  // from here on, nothing can be allocated
//
// Wherever a UI_MEMORY* is asked for, 0 also means the engine's memory, without counting or locking.
// One UI_MEMORY must not be used by two threads at the same time.

#include "defines.h"
#include "memory/tlsf.h"

typedef struct LINEAR_ALLOCATOR LINEAR_ALLOCATOR;

typedef struct UI_MEMORY_CONFIG {
    void* block;  // used if it isn't 0
    u64 block_size;
    // Otherwise these, if both are there. The memory has to be aligned like malloc's. 0: there is none left.
    void* (*allocate)(void* user_data, u64 size);
    void (*free)(void* user_data, void* memory);
    void* user_data;
} UI_MEMORY_CONFIG;

typedef struct UI_MEMORY {
    UI_MEMORY_CONFIG config;
    TLSF_HEAP heap;
    b8 is_locked;
    u64 used;   // bytes, with 8 (block/32-bit) or 16 (64-bit external) of its own for each allocation
    u64 peak;   // the most it was. With a block: how big the block has to be
    u32 allocation_count;  // so far, also those that are freed again
    u32 refused_count;     // there was no room, or it was locked. Logged the 1st, 2nd, 4th, 8th... time
} UI_MEMORY;

// False if the block is too small for anything. What the config points to must stay.
YAPI b8 ui_memory_create(const UI_MEMORY_CONFIG* config, UI_MEMORY* out_memory);
// While it is locked, every allocation fails: the UI logs it and does without. Freeing still works.
YAPI void ui_memory_lock(UI_MEMORY* memory, b8 is_locked);
YAPI b8 ui_memory_is_locked(const UI_MEMORY* memory);
// Zeroed, and aligned for all types of the UI. 0 if there is no room.
YAPI void* ui_memory_allocate(UI_MEMORY* memory, u64 size);
YAPI void ui_memory_free(UI_MEMORY* memory, void* allocation);
// A linear allocator that can't grow, such as UI_DRAW_CONFIG.text_arena. Free its memory with ui_memory_free.
YAPI b8 ui_memory_arena_create(UI_MEMORY* memory, u64 size, LINEAR_ALLOCATOR* out_arena);
