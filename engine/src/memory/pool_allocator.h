#pragma once
// Paged pool allocator for fixed-size objects with generational handles.
//
// Pointer stability vs. iteration tradeoff:
//   - Paged storage guarantees stable T* pointers across growth: allocating a new page
//     only grows the small `pages[]` pointer directory, never moving existing pages.
//   - Allocation, freeing, and handle lookup are O(1) using power-of-two shift/mask
//     indexing (no integer division).
//   - Tradeoff: freed slots leave holes inside pages, so iteration is not strictly
//     contiguous like a packed sparse-set. Iteration skips empty pages (live_count == 0)
//     and scans 64-bit `occupied_bits` masks via count-trailing-zeros. Freeing the
//     current element while iterating is safe.
//
// Handles:
//   - Generation 0 is reserved invalid (POOL_HANDLE_INVALID).
//   - 32-bit generation counters wrap from UINT32_MAX to 1, preventing ABA bugs.

#include "defines.h"
#include "memory/allocator.h"

typedef struct POOL_HANDLE {
    u32 index;
    u32 generation;
} POOL_HANDLE;

#define POOL_HANDLE_INVALID ((POOL_HANDLE){0, 0})

static inline b8 pool_handle_is_valid(POOL_HANDLE handle) {
    return handle.generation != 0;
}

static inline b8 pool_handle_equals(POOL_HANDLE a, POOL_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}

struct POOL_PAGE;

typedef struct POOL_ALLOCATOR_CONFIG {
    u64 element_size;       // Required, > 0.
    u64 element_alignment;  // 0 => default (16 on 64-bit, 8 on 32-bit). Must be a power of two.
    u32 page_capacity;      // 0 => default 256. Rounded up to the next power of two (min 1).
    u32 max_pages;          // 0 => unlimited.
    ALLOCATOR allocator;    // Zero-initialized => engine heap with MEMORY_TAG_POOL.
} POOL_ALLOCATOR_CONFIG;

typedef struct POOL_ALLOCATOR {
    ALLOCATOR allocator;
    struct POOL_PAGE** pages;
    u32 page_count;
    u32 page_dir_capacity;
    u32 max_pages;
    u32 page_capacity;
    u32 page_shift;
    u32 page_mask;
    u32 words_per_page;
    u64 element_size;
    u64 element_stride;
    u64 element_alignment;
    u64 page_alloc_size;
    u32 allocated_slots;
    u32 free_head;
    u32 live_count;
    u32 peak_count;
} POOL_ALLOCATOR;

typedef struct POOL_ITER {
    const POOL_ALLOCATOR* pool;
    u32 page_index;
    u32 word_index;
    u64 word_bits;
} POOL_ITER;

YAPI b8 pool_allocator_create(const POOL_ALLOCATOR_CONFIG* config, POOL_ALLOCATOR* out_pool);
YAPI void pool_allocator_destroy(POOL_ALLOCATOR* pool);

// Allocates a zeroed slot. Returns POOL_HANDLE_INVALID on failure (e.g. max_pages reached or OOM).
YAPI POOL_HANDLE pool_allocator_allocate(POOL_ALLOCATOR* pool, void** out_ptr);
// Returns false if handle is invalid, stale, or already freed.
YAPI b8 pool_allocator_free(POOL_ALLOCATOR* pool, POOL_HANDLE handle);

// Returns pointer to live object, or 0 if handle is invalid or stale.
YAPI void* pool_allocator_get(const POOL_ALLOCATOR* pool, POOL_HANDLE handle);
YAPI b8 pool_allocator_is_valid(const POOL_ALLOCATOR* pool, POOL_HANDLE handle);

// Invalidates all live handles (bumping their generations) and resets slot allocation, keeping pages allocated.
YAPI void pool_allocator_clear(POOL_ALLOCATOR* pool);

YAPI u32 pool_allocator_count(const POOL_ALLOCATOR* pool);
YAPI u32 pool_allocator_peak(const POOL_ALLOCATOR* pool);
YAPI u32 pool_allocator_capacity(const POOL_ALLOCATOR* pool);

// Iteration over live objects. Freeing the returned handle before the next call is safe.
YAPI POOL_ITER pool_allocator_iter_begin(const POOL_ALLOCATOR* pool);
YAPI b8 pool_allocator_iter_next(POOL_ITER* iter, POOL_HANDLE* out_handle, void** out_ptr);
