#pragma once

#include "defines.h"

/** @brief How the engine's heap starts and grows. All zero is fine: it starts small and grows as needed. */
typedef struct MEMORY_SYSTEM_CONFIG {
    /** @brief Bytes it has from the start. 0: MEMORY_DEFAULT_INITIAL_SIZE. Growing less often is all a better number brings. */
    u64 initial_size;
    /** @brief The least it grows by. 0: MEMORY_DEFAULT_GROWTH_SIZE. A quarter of what it has already is taken if that is more. */
    u64 growth_size;
    /** @brief It never has more than this. 0: no limit. The same as initial_size: it never grows. */
    u64 max_size;
    /** @brief Memory of the program with initial_size bytes, used instead of asking the platform. It has to stay. It only grows beyond this if max_size is set. */
    void* block;
    /** @brief Skip mutex creation/locking and small-block caches (no thread synchronization). Automatically true when built with YMEMORY_NO_THREADS or YPLATFORM_NONE. */
    b8 single_threaded;
} MEMORY_SYSTEM_CONFIG;

#define MEMORY_DEFAULT_INITIAL_SIZE MEBIBYTES(64)
#define MEMORY_DEFAULT_GROWTH_SIZE MEBIBYTES(16)

/** @brief The heap's numbers. Not what is only reported (yallocate_report), such as memory of the GPU. */
typedef struct MEMORY_HEAP_STATS {
    u64 used;       // bytes in allocated blocks
    u64 used_peak;  // the most it was: a good initial_size is a little more
    u64 reserved;   // bytes taken from the platform
    u64 reserved_peak;
    u32 region_count;  // pieces that is in
    u32 growth_count;  // how often it had to ask for more, so far
    u32 failed_count;  // allocations that got nothing, so far
    u64 total_allocations;  // monotonic count of successful heap allocations
} MEMORY_HEAP_STATS;

typedef struct FRAME_ALLOCATOR_INT {
    void* (*allocate)(u64 size);
    void (*free)(void* block, u64 size);
    void (*free_all)(void);
} FRAME_ALLOCATOR_INT;


typedef enum E_MEMORY_TAG {
    // For temporary use. Should be assigned one of the below or have a new tag created.
    MEMORY_TAG_UNKNOWN,
    MEMORY_TAG_ARRAY,
    MEMORY_TAG_LINEAR_ALLOCATOR,
    MEMORY_TAG_DARRAY,
    MEMORY_TAG_DICT,
    MEMORY_TAG_RING_QUEUE,
    MEMORY_TAG_BST,
    MEMORY_TAG_STRING,
    MEMORY_TAG_ROPE,
    MEMORY_TAG_ENGINE,
    MEMORY_TAG_JOB,
    MEMORY_TAG_TEXTURE,
    MEMORY_TAG_MATERIAL_INSTANCE,
    MEMORY_TAG_RENDERER,
    MEMORY_TAG_GAME,
    MEMORY_TAG_TRANSFORM,
    MEMORY_TAG_ENTITY,
    MEMORY_TAG_ENTITY_NODE,
    MEMORY_TAG_SCENE,
    MEMORY_TAG_RESOURCE,
    MEMORY_TAG_VULKAN,
    // "External" vulkan allocations, for reporting purposes only.
    MEMORY_TAG_VULKAN_EXT,
    MEMORY_TAG_WEBGPU,
    // Representation of GPU-local/vram
    MEMORY_TAG_GPU_LOCAL,

    MEMORY_TAG_SYSTEM_FONT,
    MEMORY_TAG_KEYMAP,
    MEMORY_TAG_HASHTABLE,
    MEMORY_TAG_UI,
    MEMORY_TAG_POOL,
    MEMORY_TAG_AUDIO,
    MEMORY_TAG_PHYSICS,
    MEMORY_TAG_NET,

    MEMORY_TAG_MAX_TAGS
} E_MEMORY_TAG;

b8 memory_system_init(MEMORY_SYSTEM_CONFIG config);
void memory_system_shutdown(void* state);

// While locked, every allocation/reallocation fails (returns 0) and logs cleanly (rate-limited). Frees still work.
YAPI void memory_system_lock(b8 is_locked);
YAPI b8 memory_system_is_locked(void);

// Optional byte cap per tag. 0 removes the cap (unlimited).
YAPI void ymemory_set_tag_budget(E_MEMORY_TAG tag, u64 max_bytes);
YAPI u64 ymemory_get_tag_budget(E_MEMORY_TAG tag);

#ifndef YMEMORY_DEBUG
#if defined(_DEBUG) && !defined(YPLATFORM_NONE)
#define YMEMORY_DEBUG 1
#else
#define YMEMORY_DEBUG 0
#endif
#endif

#ifndef YMEMORY_HISTORY_CAPACITY
#ifdef YPLATFORM_NONE
#define YMEMORY_HISTORY_CAPACITY 0U
#else
#define YMEMORY_HISTORY_CAPACITY 120U
#endif
#endif

typedef struct YMEMORY_LEAK_ENTRY {
    void* block;
    u64 size;
    const char* file;
    u32 line;
    u8 tag;
} YMEMORY_LEAK_ENTRY;

typedef struct YMEMORY_LEAK_SUMMARY {
    u64 leak_count;
    u64 leak_bytes;
    u64 tag_bytes[MEMORY_TAG_MAX_TAGS];
    u32 tag_counts[MEMORY_TAG_MAX_TAGS];
} YMEMORY_LEAK_SUMMARY;

typedef struct YMEMORY_CHECKPOINT {
    u32 seq;
    u64 alloc_count;
    u64 used_bytes;
} YMEMORY_CHECKPOINT;

typedef struct YMEMORY_SNAPSHOT {
    u64 total_used;
    u64 total_peak;
    u64 total_reserved;
    u64 tag_used[MEMORY_TAG_MAX_TAGS];
} YMEMORY_SNAPSHOT;

// Memory is always cleared, and aligned like malloc's (16 bytes on 64-bit, 8 on 32-bit) or as asked for.
// 0 if there is none left.
YAPI void* yallocate(u64 size, E_MEMORY_TAG tag);

YAPI void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag);

// Grows or shrinks the block where it is if possible. What is new is cleared. 0 leaves the old block as it was.
YAPI void* yreallocate(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag);

YAPI void* yreallocate_aligned(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag);

// Always exported for ABI stability across debug/release and shared libraries.
YAPI void* yallocate_debug(u64 size, E_MEMORY_TAG tag, const char* file, u32 line);
YAPI void* yallocate_aligned_debug(u64 size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line);
YAPI void* yreallocate_debug(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag, const char* file, u32 line);
YAPI void* yreallocate_aligned_debug(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line);

#if YMEMORY_DEBUG && !defined(YMEMORY_NO_DEBUG_MACROS)
#define yallocate(size, tag) yallocate_debug((size), (tag), __FILE__, (u32)__LINE__)
#define yallocate_aligned(size, alignment, tag) yallocate_aligned_debug((size), (alignment), (tag), __FILE__, (u32)__LINE__)
#define yreallocate(block, old_size, new_size, tag) yreallocate_debug((block), (old_size), (new_size), (tag), __FILE__, (u32)__LINE__)
#define yreallocate_aligned(block, old_size, new_size, alignment, tag) yreallocate_aligned_debug((block), (old_size), (new_size), (alignment), (tag), __FILE__, (u32)__LINE__)
#endif

// 0 is allowed.
YAPI void yfree(void* block);

// Only for the numbers: memory that comes from somewhere else.
YAPI void yallocate_report(u64 size, E_MEMORY_TAG tag);

YAPI void yreallocate_report(u64 old_size, u64 new_size, E_MEMORY_TAG tag);

YAPI void yfree_report(u64 size, E_MEMORY_TAG tag);

// The size can be more than what was asked for. False if the block isn't from this heap.
YAPI b8 ymemory_get_size(void* block, u64* out_size, u8* out_tag);

YAPI void ymemory_heap_stats(MEMORY_HEAP_STATS* out_stats);

// Goes through the whole heap. False if something wrote where it shouldn't.
YAPI b8 ymemory_check(void);

// In Debug (YMEMORY_DEBUG), walks live allocations (TLSF + small_blocks, or malloc list),
// fills out_summary and up to max_entries entries, and returns entries written.
// In Release (!YMEMORY_DEBUG), fills out_summary from aggregate stats and returns 0.
YAPI u32 ymemory_collect_leaks(YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries);

// Leak checkpoints: capture current allocation sequence and diff surviving blocks allocated afterwards.
YAPI YMEMORY_CHECKPOINT ymemory_checkpoint_begin(void);
YAPI u32 ymemory_checkpoint_diff(const YMEMORY_CHECKPOINT* checkpoint, YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries);
YAPI b8 ymemory_checkpoint_end(const YMEMORY_CHECKPOINT* checkpoint, const char* label);

// Debug UAF poison (0xDD) and bounded quarantine ring controls (no-op in Release).
YAPI void ymemory_quarantine_flush(void);
YAPI void ymemory_set_quarantine_enabled(b8 enabled);
YAPI b8 ymemory_is_quarantine_enabled(void);

YAPI const char* ymemory_tag_name(E_MEMORY_TAG tag);
YAPI u64 ymemory_get_tag_peak(E_MEMORY_TAG tag);

// Lightweight fixed-size ring buffer of per-tag and total heap snapshots (zero heap allocations).
YAPI void ymemory_history_record(void);
YAPI void ymemory_history_clear(void);
YAPI u32 ymemory_history_count(void);
YAPI u32 ymemory_history_capacity(void);
YAPI b8 ymemory_history_get(u32 index, YMEMORY_SNAPSHOT* out_snapshot);
YAPI u32 ymemory_history_copy(YMEMORY_SNAPSHOT* out_snapshots, u32 max_count);

YAPI void* yzero_memory(void* block, u64 size);

YAPI void* ycopy_memory(void* dest, const void* source, u64 size);

YAPI void* yset_memory(void* dest, i32 value, u64 size);

YAPI char* get_memory_usage_str(void);

YAPI u64 get_memory_alloc_count(void);

YAPI u64 ymemory_get_tag_usage(E_MEMORY_TAG tag);

YAPI u64 ymemory_get_renderer_usage(void);
