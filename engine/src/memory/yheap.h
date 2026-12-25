#pragma once
// Named memory areas / independent TLSF heaps (e.g. fast internal SRAM vs slow external SDRAM).
// Works with a caller-provided fixed block, multiple discontiguous regions, or growable backing
// callbacks/platform allocation. Lockless by default (zero mutex creation/allocation).
//
// Plugs directly into containers (darray, pool_allocator, etc.) via allocator_yheap().

#include "defines.h"
#include "core/ymemory.h"
#include "memory/allocator.h"
#include "memory/tlsf.h"

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include "core/ymutex.h"
#define YHEAP_HAS_MUTEX 1
#endif

#ifndef YHEAP_MAX_REGIONS
#define YHEAP_MAX_REGIONS 32U
#endif

#ifndef YHEAP_NAME_MAX
#define YHEAP_NAME_MAX 32U
#endif

#ifndef YHEAP_MAX_AREAS
#define YHEAP_MAX_AREAS 16U
#endif

typedef struct YHEAP_CONFIG {
    const char* name;     // Optional name for logging and yheap_register/yheap_find
    void* block;          // Caller-owned initial block (must outlive the heap). NULL => allocate initial region
    u64 initial_size;     // Size of block, or initial region size to allocate
    u64 growth_size;      // Minimum growth chunk size. 0 => initial_size (or 64 KiB if initial_size == 0)
    u64 max_size;         // 0 => fixed at initial_size when block != NULL, else unlimited
    // Optional custom backing allocator for growth (and initial region when block == NULL).
    void* (*grow_allocate)(void* user_data, u64 size);
    void (*grow_free)(void* user_data, void* memory, u64 size);
    void* user_data;
    // False (default): lockless, zero mutex allocations. Ignored under YMEMORY_NO_THREADS / YPLATFORM_NONE.
    b8 thread_safe;
} YHEAP_CONFIG;

typedef struct YHEAP_STATS {
    u64 used;
    u64 used_peak;
    u64 reserved;
    u64 reserved_peak;
    u64 total_allocations;
    u32 region_count;
    u32 growth_count;
    u32 failed_count;
    u32 alloc_count;
} YHEAP_STATS;

typedef struct YHEAP_REGION {
    u8* start;
    u64 size;
    b8 is_owned;  // true if allocated via grow_allocate or platform_allocate
    b8 is_kept;   // initial region stays even when empty
} YHEAP_REGION;

typedef struct YHEAP {
    char name[YHEAP_NAME_MAX];
    YHEAP_CONFIG config;
    YHEAP_STATS stats;
    b8 is_initialized;
    b8 is_locked;
    u32 locked_failed_count;
    u32 oom_failed_count;
#ifdef YHEAP_HAS_MUTEX
    YMUTEX mutex;
    b8 has_mutex;
#endif
    YHEAP_REGION regions[YHEAP_MAX_REGIONS];  // sorted by address
    TLSF_HEAP tlsf;
} YHEAP;

// Initializes a YHEAP. Performs zero platform or mutex allocations when given a fixed block with thread_safe = false.
YAPI b8 yheap_create(const YHEAP_CONFIG* config, YHEAP* out_heap);
// Unregisters (if registered), frees any owned regions, destroys mutex (if created), and zeroes *heap.
YAPI void yheap_destroy(YHEAP* heap);

// Adds an extra caller-owned discontiguous memory bank to the heap (e.g. a second SRAM bank).
YAPI b8 yheap_add_region(YHEAP* heap, void* memory, u64 size);

// While locked, allocations and reallocations fail (return 0) and log cleanly (rate-limited). Frees still work.
YAPI void yheap_lock(YHEAP* heap, b8 is_locked);
YAPI b8 yheap_is_locked(const YHEAP* heap);

// Returns zeroed memory aligned to `alignment` (power of two). 0 on failure.
YAPI void* yheap_allocate(YHEAP* heap, u64 size, u64 alignment, u8 tag);
// Grows/shrinks in place if possible, or moves; newly grown bytes [old_size, new_size) are zeroed.
// Returning 0 leaves `block` untouched.
YAPI void* yheap_reallocate(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag);
// Always exported for ABI stability across debug/release and shared libraries.
YAPI void* yheap_allocate_debug(YHEAP* heap, u64 size, u64 alignment, u8 tag, const char* file, u32 line);
YAPI void* yheap_reallocate_debug(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line);
#if YMEMORY_DEBUG && !defined(YHEAP_NO_DEBUG_MACROS)
#define yheap_allocate(heap, size, alignment, tag) \
    yheap_allocate_debug((heap), (size), (alignment), (tag), __FILE__, (u32)__LINE__)
#define yheap_reallocate(heap, block, old_size, new_size, alignment, tag) \
    yheap_reallocate_debug((heap), (block), (old_size), (new_size), (alignment), (tag), __FILE__, (u32)__LINE__)
#endif
// 0 is allowed. Double-frees and foreign pointers are reported and ignored.
YAPI void yheap_free(YHEAP* heap, void* block);

YAPI b8 yheap_get_size(YHEAP* heap, const void* block, u64* out_size, u8* out_tag);
YAPI void yheap_stats(YHEAP* heap, YHEAP_STATS* out_stats);
YAPI const char* yheap_name(const YHEAP* heap);
YAPI b8 yheap_check(YHEAP* heap);
// In Debug (YMEMORY_DEBUG), walks live allocations in this heap and fills summary + up to max_entries entries.
// In Release (!YMEMORY_DEBUG), fills aggregate summary from heap->stats and returns 0.
YAPI u32 yheap_collect_leaks(YHEAP* heap, YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries);

// Named memory area registry (static fixed-size table, zero allocations).
YAPI b8 yheap_register(YHEAP* heap);
YAPI void yheap_unregister(YHEAP* heap);
YAPI YHEAP* yheap_find(const char* name);

// Wraps a YHEAP as an ALLOCATOR handle using a file-static vtable.
YAPI ALLOCATOR allocator_yheap(YHEAP* heap, E_MEMORY_TAG default_tag);
