#pragma once

#include "defines.h"

struct LINEAR_ALLOCATOR_CHUNK;

typedef struct LINEAR_ALLOCATOR {
    u64 total_size;
    u64 allocated;
    u64 peak;
    u64 prior_allocated;
    u64 reserved;
    u64 chunk_size;
    void* memory;
    struct LINEAR_ALLOCATOR_CHUNK* chunks_head;
    struct LINEAR_ALLOCATOR_CHUNK* current_chunk;
    u32 growth_count;
    b8 owns_memory;
    b8 can_grow;
} LINEAR_ALLOCATOR;

typedef struct LINEAR_ALLOCATOR_MARKER {
    struct LINEAR_ALLOCATOR_CHUNK* chunk;
    u64 allocated;
    u64 prior_allocated;
} LINEAR_ALLOCATOR_MARKER;

YAPI void linear_allocator_create(u64 total_size, void* memory, LINEAR_ALLOCATOR* out_allocator);
// Creates an arena that grows by chaining chunks instead of reallocating, keeping all returned pointers stable.
YAPI void linear_allocator_create_growable(u64 initial_size, u64 chunk_size, LINEAR_ALLOCATOR* out_allocator);
YAPI void linear_allocator_destroy(LINEAR_ALLOCATOR* allocator);

YAPI void* linear_allocator_allocate(LINEAR_ALLOCATOR* allocator, u64 size);
YAPI void* linear_allocator_allocate_aligned(LINEAR_ALLOCATOR* allocator, u64 size, u64 alignment);
// Grows or shrinks the most recent allocation at the top of the active chunk in place.
// Returns false if `block` is not at the top or does not fit in the current chunk.
YAPI b8 linear_allocator_resize_in_place(LINEAR_ALLOCATOR* allocator, void* block, u64 old_size, u64 new_size);

YAPI LINEAR_ALLOCATOR_MARKER linear_allocator_mark(const LINEAR_ALLOCATOR* allocator);
YAPI void linear_allocator_rewind(LINEAR_ALLOCATOR* allocator, LINEAR_ALLOCATOR_MARKER marker);
YAPI void linear_allocator_free_all(LINEAR_ALLOCATOR* allocator);

YAPI u64 linear_allocator_allocated(const LINEAR_ALLOCATOR* allocator);
YAPI u64 linear_allocator_peak(const LINEAR_ALLOCATOR* allocator);
YAPI u64 linear_allocator_reserved(const LINEAR_ALLOCATOR* allocator);
