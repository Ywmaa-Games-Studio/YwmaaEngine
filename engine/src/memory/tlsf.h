#pragma once
// A heap in memory that the caller provides, after "TLSF: a New Dynamic Memory Allocator for Real-Time Systems"
// (Masmano, Ripoll, Crespo, Real 2004). Allocating and freeing take the same few steps however many blocks there are:
// free blocks are in lists by size, and two levels of bitmaps say which lists have any.
//
// It manages one or more regions, needs 8 bytes per block, never asks anyone for memory and never logs.
// Not thread safe. ymemory.h is the engine's heap on top of it, with a lock, tags and growth.

#include "defines.h"
#include <stdint.h>

// Every block starts at a multiple of this: like malloc's.
#if UINTPTR_MAX > 0xffffffffu
#define TLSF_ALIGNMENT_LOG2 4
#define TLSF_DEFAULT_MAX_SIZE_LOG2 40
#else
#define TLSF_ALIGNMENT_LOG2 3
#define TLSF_DEFAULT_MAX_SIZE_LOG2 31
#endif
#define TLSF_ALIGNMENT (1U << TLSF_ALIGNMENT_LOG2)

// Lists per power of two, as a power of two itself. Fewer need less memory in TLSF_HEAP and waste more in blocks.
#ifndef TLSF_LISTS_LOG2
#define TLSF_LISTS_LOG2 5
#endif
#define TLSF_LISTS (1U << TLSF_LISTS_LOG2)

// Blocks are smaller than 2 to the power of this. Smaller values make TLSF_HEAP smaller.
#ifndef TLSF_MAX_SIZE_LOG2
#define TLSF_MAX_SIZE_LOG2 TLSF_DEFAULT_MAX_SIZE_LOG2
#endif
#define TLSF_SMALL_SIZE_LOG2 (TLSF_LISTS_LOG2 + TLSF_ALIGNMENT_LOG2)
#define TLSF_CLASSES (TLSF_MAX_SIZE_LOG2 > TLSF_SMALL_SIZE_LOG2 ? (TLSF_MAX_SIZE_LOG2 - TLSF_SMALL_SIZE_LOG2 + 1) : 1)

struct TLSF_BLOCK;

typedef struct TLSF_HEAP {
    u64 class_bits;                // which classes have free blocks
    u32 list_bits[TLSF_CLASSES];   // and which lists of each class
    struct TLSF_BLOCK* lists[TLSF_CLASSES][TLSF_LISTS];
} TLSF_HEAP;

typedef struct TLSF_FREE_RESULT {
    u64 size;            // what the block had, as tlsf_block_size
    u8 tag;
    void* empty_region;  // the region it was in, if nothing is left in there. It may be removed.
} TLSF_FREE_RESULT;

YAPI void tlsf_create(TLSF_HEAP* out_heap);

// Adds memory of any alignment. False if it is too small for anything.
YAPI b8 tlsf_add_region(TLSF_HEAP* heap, void* memory, u64 size);
// How big a region has to be so that this allocation fits into it for certain. 0: too big for any.
YAPI u64 tlsf_region_size_for(u64 size, u64 alignment);
// False if something in it is still allocated. The memory is the caller's again after that.
YAPI b8 tlsf_remove_region(TLSF_HEAP* heap, void* memory);

// True if nothing in this region is allocated.
YAPI b8 tlsf_region_is_empty(const void* memory);

// The memory isn't cleared. alignment is a power of two; anything up to TLSF_ALIGNMENT costs nothing extra.
// tag is kept with the block. 0 if there is no room.
YAPI void* tlsf_allocate(TLSF_HEAP* heap, u64 size, u64 alignment, u8 tag);
// Grows or shrinks the block where it is. False if that isn't possible; nothing has changed then.
YAPI b8 tlsf_resize_in_place(TLSF_HEAP* heap, void* memory, u64 new_size);
// False if it is free already. memory has to be from this heap.
YAPI b8 tlsf_free(TLSF_HEAP* heap, void* memory, TLSF_FREE_RESULT* out_result);

// Can be more than what was asked for. The caller may use all of it.
YAPI u64 tlsf_block_size(const void* memory);
YAPI u8 tlsf_block_tag(const void* memory);

typedef struct TLSF_REGION_STATS {
    u64 used;          // bytes in allocated blocks
    u64 free;          // bytes in free ones
    u64 largest_free;
    u32 used_count;
    u32 free_count;
} TLSF_REGION_STATS;

// These two go through every block: for tests, reports and finding damage, not for every frame.
// False if the bookkeeping is damaged, usually because something wrote past the end of its block.
YAPI b8 tlsf_check_region(const TLSF_HEAP* heap, const void* memory, TLSF_REGION_STATS* out_stats);
YAPI void tlsf_visit_region(const void* memory, void (*visit)(void* user, void* block, u64 size, u8 tag), void* user);
