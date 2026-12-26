#include "yaudio_ring.h"

#include <string.h>

u32 yaudio_ring_capacity(u32 wanted) {
    u32 capacity = 2;
    while (capacity < wanted && capacity < (1U << 30)) capacity <<= 1;
    return capacity;
}

void yaudio_ring_init(YAUDIO_RING* ring, void* memory, u32 item_size, u32 capacity) {
    ring->items = memory;
    ring->item_size = item_size;
    ring->mask = capacity - 1;
    atomic_init(&ring->write_count, 0);
    atomic_init(&ring->read_count, 0);
}

// The counts run on past the capacity and wrap around at 2^32, so a full ring differs from an empty one.

b8 yaudio_ring_push(YAUDIO_RING* ring, const void* item) {
    const u32 write = atomic_load_explicit(&ring->write_count, memory_order_relaxed);
    const u32 read = atomic_load_explicit(&ring->read_count, memory_order_acquire);
    if (write - read > ring->mask) return false;
    memcpy(ring->items + (u64)(write & ring->mask) * ring->item_size, item, ring->item_size);
    atomic_store_explicit(&ring->write_count, write + 1, memory_order_release);
    return true;
}

b8 yaudio_ring_pop(YAUDIO_RING* ring, void* out_item) {
    const u32 read = atomic_load_explicit(&ring->read_count, memory_order_relaxed);
    const u32 write = atomic_load_explicit(&ring->write_count, memory_order_acquire);
    if (read == write) return false;
    memcpy(out_item, ring->items + (u64)(read & ring->mask) * ring->item_size, ring->item_size);
    atomic_store_explicit(&ring->read_count, read + 1, memory_order_release);
    return true;
}
