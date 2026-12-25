#include "tlsf.h"

#include <stddef.h>
#include <stdint.h>

// In front of every block's memory are the 8 bytes of `info`. `previous` belongs to the block before it: it is the
// end of that block's memory, and only means something while that block is free. The links are in the block's own
// memory, also only while it is free.
typedef struct TLSF_BLOCK {
    union {
        struct TLSF_BLOCK* previous;
        u64 previous_space;  // 8 bytes also where pointers have 4
    };
    u64 info;  // size, flags in the low bits and the tag in the top ones
    struct TLSF_BLOCK* next_free;
    struct TLSF_BLOCK* previous_free;
} TLSF_BLOCK;

#define BLOCK_FREE 1ULL
#define PREVIOUS_FREE 2ULL
#define REGION_START 4ULL
#define FLAGS (BLOCK_FREE | PREVIOUS_FREE | REGION_START)
#define TAG_SHIFT 56
#define SIZE_MASK ((~0ULL >> 8) & ~7ULL)

#define HEADER_SIZE 8
#define MEMORY_OFFSET offsetof(TLSF_BLOCK, next_free)
// A block and its header are a multiple of the alignment, so sizes are 8 less than one on 64-bit.
#define SIZE_REMAINDER (TLSF_ALIGNMENT - HEADER_SIZE)
// Room for the two links and the next block's `previous`.
#define MIN_SIZE ((u64)(sizeof(void*) == 8 ? 24 : 16))
#define MAX_SIZE (1ULL << TLSF_MAX_SIZE_LOG2)

// Below this, the lists are one alignment step apart: class 0.
#define SMALL_SIZE ((u64)TLSF_LISTS * TLSF_ALIGNMENT)

STATIC_ASSERT(MEMORY_OFFSET == 16, "The links have to start where the block's memory does.");
STATIC_ASSERT(TLSF_ALIGNMENT == sizeof(void*) * 2, "TLSF_ALIGNMENT must match twice pointer size.");
STATIC_ASSERT(TLSF_LISTS_LOG2 >= 2 && TLSF_LISTS_LOG2 <= 5, "The bits of a class's lists are in 32 bits.");
STATIC_ASSERT(TLSF_CLASSES <= 64, "class_bits has 64 bits.");
STATIC_ASSERT(TLSF_MAX_SIZE_LOG2 <= 55, "Size fits in the 56-bit size field.");

static u32 highest_bit(u64 value) {
    return 63 - (u32)__builtin_clzll(value);
}

static u64 block_size(const TLSF_BLOCK* block) {
    return block->info & SIZE_MASK;
}

static void block_set_size(TLSF_BLOCK* block, u64 size) {
    block->info = (block->info & ~SIZE_MASK) | size;
}

static TLSF_BLOCK* block_next(const TLSF_BLOCK* block) {
    return (TLSF_BLOCK*)((u8*)block + HEADER_SIZE + (size_t)block_size(block));
}

static void* block_memory(const TLSF_BLOCK* block) {
    return (u8*)block + MEMORY_OFFSET;
}

static TLSF_BLOCK* block_of(const void* memory) {
    return (TLSF_BLOCK*)((u8*)memory - MEMORY_OFFSET);
}

static u64 round_size(u64 size) {
    u64 rounded = ((size + HEADER_SIZE + TLSF_ALIGNMENT - 1) & ~(u64)(TLSF_ALIGNMENT - 1)) - HEADER_SIZE;
    return rounded < MIN_SIZE ? MIN_SIZE : rounded;
}

// The list a free block of this size is in.
static void list_of(u64 size, u32* out_class, u32* out_list) {
    if (size < SMALL_SIZE) {
        *out_class = 0;
        *out_list = (u32)(size / TLSF_ALIGNMENT);
        return;
    }
    u32 bit = highest_bit(size);
    *out_class = bit - highest_bit(SMALL_SIZE) + 1;
    *out_list = (u32)(size >> (bit - TLSF_LISTS_LOG2)) & (TLSF_LISTS - 1);
}

// The smallest size of the first list in which every block is big enough.
static u64 round_to_list(u64 size) {
    if (size < SMALL_SIZE) return size;
    return size + (1ULL << (highest_bit(size) - TLSF_LISTS_LOG2)) - 1;
}

static void list_insert(TLSF_HEAP* heap, TLSF_BLOCK* block) {
    u32 class, list;
    list_of(block_size(block), &class, &list);
    TLSF_BLOCK* first = heap->lists[class][list];
    block->next_free = first;
    block->previous_free = 0;
    if (first) first->previous_free = block;
    heap->lists[class][list] = block;
    heap->class_bits |= 1ULL << class;
    heap->list_bits[class] |= 1U << list;
}

static void list_remove(TLSF_HEAP* heap, TLSF_BLOCK* block) {
    if (block->next_free) block->next_free->previous_free = block->previous_free;
    if (block->previous_free) {
        block->previous_free->next_free = block->next_free;
        return;
    }
    u32 class, list;
    list_of(block_size(block), &class, &list);
    heap->lists[class][list] = block->next_free;
    if (block->next_free) return;
    heap->list_bits[class] &= ~(1U << list);
    if (!heap->list_bits[class]) heap->class_bits &= ~(1ULL << class);
}

static TLSF_BLOCK* find(const TLSF_HEAP* heap, u64 size) {
    u32 class, list;
    list_of(round_to_list(size), &class, &list);
    if (class >= TLSF_CLASSES) return 0;
    u32 lists = heap->list_bits[class] & (~0U << list);
    if (!lists) {
        u64 classes = heap->class_bits & (~0ULL << class << 1);
        if (!classes) return 0;
        class = (u32)__builtin_ctzll(classes);
        lists = heap->list_bits[class];
    }
    return heap->lists[class][__builtin_ctz(lists)];
}

static void mark_free(TLSF_BLOCK* block) {
    block->info |= BLOCK_FREE;
    TLSF_BLOCK* next = block_next(block);
    next->previous = block;
    next->info |= PREVIOUS_FREE;
}

static void mark_used(TLSF_BLOCK* block) {
    block->info &= ~BLOCK_FREE;
    block_next(block)->info &= ~PREVIOUS_FREE;
}

// Cuts off what is behind `size` as a block of its own, if there is enough. It isn't in a list and not marked yet.
static TLSF_BLOCK* split(TLSF_BLOCK* block, u64 size) {
    u64 old_size = block_size(block);
    if (old_size < size + HEADER_SIZE + MIN_SIZE) return 0;
    block_set_size(block, size);
    TLSF_BLOCK* rest = block_next(block);
    rest->info = old_size - size - HEADER_SIZE;
    return rest;
}

// Gives back what a used block doesn't need.
static void trim_end(TLSF_HEAP* heap, TLSF_BLOCK* block, u64 size) {
    TLSF_BLOCK* rest = split(block, size);
    if (!rest) return;
    TLSF_BLOCK* next = block_next(rest);
    if (next->info & BLOCK_FREE) {
        list_remove(heap, next);
        block_set_size(rest, block_size(rest) + HEADER_SIZE + block_size(next));
    }
    mark_free(rest);
    list_insert(heap, rest);
}

void tlsf_create(TLSF_HEAP* out_heap) {
    *out_heap = (TLSF_HEAP){0};
}

// The first block's `info` is 8 before a multiple of the alignment. Its `previous` may be outside, it is never used.
static TLSF_BLOCK* region_first_block(const void* memory) {
    uintptr_t start = ((uintptr_t)memory + HEADER_SIZE + TLSF_ALIGNMENT - 1) & ~(uintptr_t)(TLSF_ALIGNMENT - 1);
    return block_of((void*)start);
}

b8 tlsf_add_region(TLSF_HEAP* heap, void* memory, u64 size) {
    if (!memory || size > MAX_SIZE) return false;
    TLSF_BLOCK* block = region_first_block(memory);
    u64 before = (u64)((u8*)block_memory(block) - (u8*)memory);
    // Behind it is a block without memory, which is never free, so that nothing looks further.
    if (size < before + MIN_SIZE + HEADER_SIZE) return false;
    u64 room = size - before - HEADER_SIZE;
    room = ((room + HEADER_SIZE) & ~(u64)(TLSF_ALIGNMENT - 1)) - HEADER_SIZE;
    if (room < MIN_SIZE || room >= MAX_SIZE) return false;
    block->info = room | REGION_START;
    block_next(block)->info = 0;
    mark_free(block);
    list_insert(heap, block);
    return true;
}

static b8 is_whole_region(const TLSF_BLOCK* block) {
    return (block->info & REGION_START) && !block_size(block_next(block));
}

b8 tlsf_region_is_empty(const void* memory) {
    const TLSF_BLOCK* block = region_first_block(memory);
    return (block->info & BLOCK_FREE) && is_whole_region(block);
}

b8 tlsf_remove_region(TLSF_HEAP* heap, void* memory) {
    TLSF_BLOCK* block = region_first_block(memory);
    if (!(block->info & BLOCK_FREE) || !is_whole_region(block)) return false;
    list_remove(heap, block);
    block->info = 0;
    return true;
}

// With a bigger alignment, there has to be room for a free block in front of the aligned one.
static u64 search_size(u64 size, u64 alignment) {
    return alignment > TLSF_ALIGNMENT ? round_size(size + alignment + HEADER_SIZE + MIN_SIZE) : round_size(size);
}

u64 tlsf_region_size_for(u64 size, u64 alignment) {
    if (size >= MAX_SIZE / 2 || alignment >= MAX_SIZE / 4) return 0;
    return round_to_list(search_size(size, alignment)) + HEADER_SIZE * 2 + TLSF_ALIGNMENT * 3;
}

void* tlsf_allocate(TLSF_HEAP* heap, u64 size, u64 alignment, u8 tag) {
    if (!size || !alignment || size >= MAX_SIZE / 2 || alignment >= MAX_SIZE / 4 || (alignment & (alignment - 1))) return 0;
    TLSF_BLOCK* block = find(heap, search_size(size, alignment));
    if (!block) return 0;
    list_remove(heap, block);
    if (alignment > TLSF_ALIGNMENT) {
        uintptr_t start = (uintptr_t)block_memory(block);
        uintptr_t aligned = (start + (uintptr_t)alignment - 1) & ~((uintptr_t)alignment - 1);
        if (aligned != start && aligned - start < HEADER_SIZE + MIN_SIZE) {
            aligned = (start + HEADER_SIZE + (uintptr_t)MIN_SIZE + (uintptr_t)alignment - 1) & ~((uintptr_t)alignment - 1);
        }
        if (aligned != start) {
            TLSF_BLOCK* rest = split(block, aligned - start - HEADER_SIZE);
            mark_free(block);
            list_insert(heap, block);
            block = rest;
        }
    }
    mark_used(block);
    trim_end(heap, block, round_size(size));
    block->info |= (u64)tag << TAG_SHIFT;
    return block_memory(block);
}

b8 tlsf_resize_in_place(TLSF_HEAP* heap, void* memory, u64 new_size) {
    TLSF_BLOCK* block = block_of(memory);
    if (!new_size || new_size >= MAX_SIZE / 2 || (block->info & BLOCK_FREE)) return false;
    u64 size = round_size(new_size);
    if (size > block_size(block)) {
        TLSF_BLOCK* next = block_next(block);
        u64 together = block_size(block) + HEADER_SIZE + block_size(next);
        if (!(next->info & BLOCK_FREE) || together < size) return false;
        list_remove(heap, next);
        block_set_size(block, together);
        mark_used(block);
    }
    trim_end(heap, block, size);
    return true;
}

b8 tlsf_free(TLSF_HEAP* heap, void* memory, TLSF_FREE_RESULT* out_result) {
    TLSF_BLOCK* block = block_of(memory);
    if (block->info & BLOCK_FREE) return false;
    TLSF_FREE_RESULT result = {.size = block_size(block), .tag = (u8)(block->info >> TAG_SHIFT)};
    // Also marked where it was, so that freeing it again is noticed as long as nobody else got the memory.
    block->info = (block->info & (SIZE_MASK | FLAGS)) | BLOCK_FREE;
    if (block->info & PREVIOUS_FREE) {
        TLSF_BLOCK* previous = block->previous;
        list_remove(heap, previous);
        block_set_size(previous, block_size(previous) + HEADER_SIZE + block_size(block));
        block = previous;
    }
    TLSF_BLOCK* next = block_next(block);
    if (next->info & BLOCK_FREE) {
        list_remove(heap, next);
        block_set_size(block, block_size(block) + HEADER_SIZE + block_size(next));
    }
    mark_free(block);
    list_insert(heap, block);
    if (is_whole_region(block)) result.empty_region = block_memory(block);
    if (out_result) *out_result = result;
    return true;
}

u64 tlsf_block_size(const void* memory) {
    return block_size(block_of(memory));
}

u8 tlsf_block_tag(const void* memory) {
    return (u8)(block_of(memory)->info >> TAG_SHIFT);
}

b8 tlsf_check_region(const TLSF_HEAP* heap, const void* memory, TLSF_REGION_STATS* out_stats) {
    TLSF_REGION_STATS stats = {0};
    const TLSF_BLOCK* before = 0;
    const TLSF_BLOCK* block = region_first_block(memory);
    if (!(block->info & REGION_START)) return false;
    for (; block_size(block); before = block, block = block_next(block)) {
        u64 size = block_size(block);
        b8 is_free = (block->info & BLOCK_FREE) != 0;
        b8 before_is_free = before && (before->info & BLOCK_FREE);
        if (size < MIN_SIZE || size >= MAX_SIZE || (size + HEADER_SIZE) % TLSF_ALIGNMENT) return false;
        if (((block->info & PREVIOUS_FREE) != 0) != before_is_free) return false;
        if (before_is_free && (is_free || block->previous != before)) return false;
        if (!is_free) {
            stats.used += size;
            stats.used_count++;
            continue;
        }
        stats.free += size;
        stats.free_count++;
        if (size > stats.largest_free) stats.largest_free = size;
        u32 class, list;
        list_of(size, &class, &list);
        if (!(heap->class_bits & (1ULL << class)) || !(heap->list_bits[class] & (1U << list))) return false;
        if (block->next_free && block->next_free->previous_free != block) return false;
        if (block->previous_free ? block->previous_free->next_free != block : heap->lists[class][list] != block) return false;
    }
    if (block->info & BLOCK_FREE) return false;
    if (((block->info & PREVIOUS_FREE) != 0) != (before && (before->info & BLOCK_FREE))) return false;
    if (out_stats) *out_stats = stats;
    return true;
}

void tlsf_visit_region(const void* memory, void (*visit)(void* user, void* block, u64 size, u8 tag), void* user) {
    for (const TLSF_BLOCK* block = region_first_block(memory); block_size(block); block = block_next(block)) {
        if (!(block->info & BLOCK_FREE)) visit(user, block_memory(block), block_size(block), (u8)(block->info >> TAG_SHIFT));
    }
}
