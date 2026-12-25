#pragma once
// Size-classed allocator for small blocks (up to 256 bytes) with per-thread caches.
// Blocks come from 4 KiB pages carved out of 64 KiB slabs obtained from the caller's backing heap (TLSF).
// Same-thread allocate/free and cross-thread free avoid the global lock; only page acquisition/return,
// thread attach/exit, and abandoned-page reclamation take the mutex.
//
// Never logs (returns status codes so the caller logs outside locks) and never allocates slabs on its own.

#include "defines.h"

#include <stdatomic.h>
#include <stdint.h>

typedef struct YMUTEX YMUTEX;

#define SMALL_MAX_SIZE 256U
#define SMALL_CLASS_COUNT 12U
#define SMALL_SLAB_SIZE 65536U
#define SMALL_PAGE_SIZE 4096U
#define SMALL_PAGES_PER_SLAB 16U
#define SMALL_SLAB_BUCKET_SLOTS 8U

#if UINTPTR_MAX > 0xffffffffu
#define SMALL_SLAB_BUCKETS 512U
#else
#define SMALL_SLAB_BUCKETS 256U
#endif

// Must be >= MEMORY_TAG_MAX_TAGS; checked in ymemory.c via STATIC_ASSERT.
#ifndef SMALL_MAX_TAGS
#define SMALL_MAX_TAGS 32U
#endif

typedef enum SMALL_FREE_RESULT {
    SMALL_FREE_OK,
    SMALL_FREE_NOT_OURS,
    SMALL_FREE_TWICE,
    SMALL_FREE_INVALID,
} SMALL_FREE_RESULT;

typedef struct SMALL_STATS {
    u64 used;
    u64 alloc_count;
    u64 total_allocations;
    u64 slab_bytes;
    u32 slab_count;
    u64 tagged[SMALL_MAX_TAGS];
    u64 tag_added[SMALL_MAX_TAGS];
    u64 tag_removed[SMALL_MAX_TAGS];
} SMALL_STATS;

struct SMALL_SLAB;
struct SMALL_PAGE;
struct SMALL_THREAD;

// All callbacks are invoked with `mutex` held.
typedef void* (*SMALL_SLAB_ALLOC_FN)(void* user, u64 size, u64 alignment, u64* out_block_size);
typedef void (*SMALL_SLAB_FREE_FN)(void* user, void* slab);
typedef void (*SMALL_COMMIT_FN)(void* user);

typedef struct SMALL_BLOCKS {
    _Atomic uintptr_t buckets[SMALL_SLAB_BUCKETS][SMALL_SLAB_BUCKET_SLOTS];
    _Atomic u32 secondary_count;
    u32 generation;
    YMUTEX* mutex;
    SMALL_SLAB_ALLOC_FN alloc_slab;
    SMALL_SLAB_FREE_FN free_slab;
    SMALL_COMMIT_FN on_commit;
    void* user;

    // Protected by mutex.
    struct SMALL_SLAB* slabs_head;
    struct SMALL_PAGE* abandoned[SMALL_CLASS_COUNT];
    struct SMALL_THREAD* threads_head;
    u64 slab_bytes;
    u32 slab_count;
    // Totals from exited threads and cross-thread frees on unattached threads.
    i64 base_used;
    i64 base_alloc_count;
    u64 base_alloc_total;
    i64 base_tagged[SMALL_MAX_TAGS];
    u64 base_tag_added[SMALL_MAX_TAGS];
    u64 base_tag_removed[SMALL_MAX_TAGS];
    // Last snapshot reported by get_memory_usage_str (for delta calculation).
    u64 reported_tag_added[SMALL_MAX_TAGS];
    u64 reported_tag_removed[SMALL_MAX_TAGS];
} SMALL_BLOCKS;

YINLINE u32 small_class_of(u64 size) {
    return size <= 128U ? (u32)((size - 1U) >> 4) : 8U + (u32)((size - 129U) >> 5);
}

YINLINE u16 small_class_size(u32 class_index) {
    static const u16 sizes[SMALL_CLASS_COUNT] = {16, 32, 48, 64, 80, 96, 112, 128, 160, 192, 224, 256};
    return sizes[class_index];
}

// Initializes the allocator. `mutex` must already be created and stay valid until shutdown.
void small_blocks_init(SMALL_BLOCKS* small, YMUTEX* mutex, SMALL_SLAB_ALLOC_FN alloc_slab, SMALL_SLAB_FREE_FN free_slab, SMALL_COMMIT_FN on_commit, void* user);
// Frees all thread caches and slabs (mutex must still be valid).
void small_blocks_shutdown(SMALL_BLOCKS* small);

// Allocates an unzeroed 16-byte-aligned block for 1 <= size <= SMALL_MAX_SIZE.
// Returns 0 if no slab could be obtained (caller should fall back to TLSF).
void* small_blocks_allocate(SMALL_BLOCKS* small, u64 size, u8 tag);

// Frees a block if it belongs to a slab. Returns SMALL_FREE_NOT_OURS for foreign or interior pointers.
SMALL_FREE_RESULT small_blocks_free(SMALL_BLOCKS* small, void* block);

// Lock-free query for block size and tag. False if not an allocated small block.
b8 small_blocks_get_info(const SMALL_BLOCKS* small, const void* block, u64* out_size, u8* out_tag);

// Lock-free check whether `block` is the base address of a live 64 KiB slab owned by `small`.
b8 small_blocks_is_slab(const SMALL_BLOCKS* small, const void* block);

// Lock-free check whether `ptr` falls inside any live 64 KiB slab owned by `small`.
b8 small_blocks_contains_address(const SMALL_BLOCKS* small, const void* ptr);

// Must be called with `small->mutex` held. Invokes `visit` for every live slot across all slabs.
void small_blocks_visit(const SMALL_BLOCKS* small, void (*visit)(void* user, void* block, u64 slot_size, u8 tag), void* user);

// Must be called with `small->mutex` held. Aggregates base + all active thread deltas.
void small_blocks_stats(const SMALL_BLOCKS* small, SMALL_STATS* out_stats);
// Must be called with `small->mutex` held. Computes deltas since the previous call and advances the watermark.
void small_blocks_take_deltas(SMALL_BLOCKS* small, u64 out_added[SMALL_MAX_TAGS], u64 out_removed[SMALL_MAX_TAGS]);

// Must be called with `small->mutex` held. Walks all slabs, pages, freelists, and slot tags.
b8 small_blocks_check(const SMALL_BLOCKS* small, u64* out_small_used, u64* out_slab_tlsf_bytes);
