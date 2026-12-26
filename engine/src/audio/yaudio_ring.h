#pragma once
// Ring between exactly one writing and one reading thread, without locks. It never allocates: its memory comes from outside.

#include "defines.h"

#include <stdatomic.h>

typedef struct YAUDIO_RING {
    u8* items;
    u32 item_size;
    u32 mask;  // capacity - 1
    // On cache lines of their own, so the two threads don't slow each other down.
    _Alignas(64) _Atomic u32 write_count;  // only the writer changes it
    _Alignas(64) _Atomic u32 read_count;   // only the reader changes it
} YAUDIO_RING;

/** @brief The next power of two, at least 2. */
u32 yaudio_ring_capacity(u32 wanted);

/** @brief `memory` has capacity * item_size bytes. The capacity has to be a power of two. */
void yaudio_ring_init(YAUDIO_RING* ring, void* memory, u32 item_size, u32 capacity);

/** @brief False if it is full. Only for the writing thread. */
b8 yaudio_ring_push(YAUDIO_RING* ring, const void* item);

/** @brief False if it is empty. Only for the reading thread. */
b8 yaudio_ring_pop(YAUDIO_RING* ring, void* out_item);
