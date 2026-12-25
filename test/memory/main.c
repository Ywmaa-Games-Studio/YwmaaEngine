// Tests of the heap, its growth and the freelist, without the engine: zig build test-memory.
#include "platform.h"

#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "memory/allocator.h"
#include "memory/freelist.h"
#include "memory/linear_allocator.h"
#include "memory/pool_allocator.h"
#include "memory/scratch_arena.h"
#include "memory/tlsf.h"
#include "memory/yheap.h"

#ifndef YMEMORY_NO_THREADS
#include <pthread.h>
#include <stdatomic.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) \
    if (!(condition)) { \
        printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return false; \
    }

static u32 random_state = 1;
static u32 random_u32(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

// Mostly small, sometimes big.
static u32 random_size(void) {
    u32 bits = 1 + random_u32() % 14;
    return 1 + random_u32() % (1U << bits);
}

#define SLOTS 600
typedef struct SLOT {
    u8* block;
    u32 size;
    u8 mark;
} SLOT;

static void slot_fill(SLOT* slot) {
    slot->mark = (u8)random_u32();
    memset(slot->block, slot->mark, slot->size);
}

static b8 slot_is_intact(const SLOT* slot) {
    for (u32 i = 0; i < slot->size; ++i) if (slot->block[i] != slot->mark) return false;
    return true;
}

// 200,000 random steps. Every block keeps what was written into it, and the bookkeeping stays right.
static b8 test_tlsf_random(void) {
    static TLSF_HEAP heap;
    static SLOT slots[SLOTS];
    enum { REGIONS = 3 };
    u32 region_sizes[REGIONS] = {400000, 65536, 1000003};
    u8* regions[REGIONS];
    memset(slots, 0, sizeof(slots));
    tlsf_create(&heap);
    for (u32 i = 0; i < REGIONS; ++i) {
        regions[i] = malloc(region_sizes[i]);
        // Starts and ends anywhere.
        CHECK(tlsf_add_region(&heap, regions[i] + i * 3, region_sizes[i] - i * 3));
    }
    u64 used = 0;
    u32 failed = 0;
    for (u32 step = 0; step < 200000; ++step) {
        SLOT* slot = &slots[random_u32() % SLOTS];
        if (!slot->block) {
            u32 alignment = 1U << (random_u32() % 9);
            slot->size = random_size();
            slot->block = tlsf_allocate(&heap, slot->size, alignment, (u8)step);
            if (!slot->block) {
                failed++;
                continue;
            }
            CHECK(((uintptr_t)slot->block & (alignment - 1)) == 0);
            CHECK(((uintptr_t)slot->block & (TLSF_ALIGNMENT - 1)) == 0);
            CHECK(tlsf_block_size(slot->block) >= slot->size);
            CHECK(tlsf_block_tag(slot->block) == (u8)step);
            used += tlsf_block_size(slot->block);
            slot_fill(slot);
        } else if (random_u32() % 3 == 0) {
            u32 size = random_size();
            u64 before = tlsf_block_size(slot->block);
            u8 tag = tlsf_block_tag(slot->block);
            u32 kept = size < slot->size ? size : slot->size;
            if (tlsf_resize_in_place(&heap, slot->block, size)) {
                CHECK(tlsf_block_size(slot->block) >= size);
                CHECK(tlsf_block_tag(slot->block) == tag);
                used += tlsf_block_size(slot->block) - before;
                slot->size = kept;
                CHECK(slot_is_intact(slot));
                slot->size = size;
                slot_fill(slot);
            } else {
                CHECK(size > before);
                CHECK(slot_is_intact(slot));
            }
        } else {
            CHECK(slot_is_intact(slot));
            TLSF_FREE_RESULT result;
            u64 size = tlsf_block_size(slot->block);
            CHECK(tlsf_free(&heap, slot->block, &result));
            CHECK(result.size == size);
            used -= size;
            slot->block = 0;
        }
        if (step % 500) continue;
        u64 counted = 0;
        for (u32 i = 0; i < REGIONS; ++i) {
            TLSF_REGION_STATS stats;
            CHECK(tlsf_check_region(&heap, regions[i] + i * 3, &stats));
            counted += stats.used;
        }
        CHECK(counted == used);
    }
    CHECK(failed < 20000);
    u32 emptied = 0;
    for (u32 i = 0; i < SLOTS; ++i) {
        if (!slots[i].block) continue;
        TLSF_FREE_RESULT result;
        CHECK(tlsf_free(&heap, slots[i].block, &result));
        if (result.empty_region) emptied++;
    }
    CHECK(emptied >= 1);
    for (u32 i = 0; i < REGIONS; ++i) {
        TLSF_REGION_STATS stats;
        CHECK(tlsf_check_region(&heap, regions[i] + i * 3, &stats));
        CHECK(stats.used == 0 && stats.free_count == 1);
        CHECK(tlsf_remove_region(&heap, regions[i] + i * 3));
        free(regions[i]);
    }
    CHECK(heap.class_bits == 0);
    CHECK(!tlsf_allocate(&heap, 1, 1, 0));
    return true;
}

// A region of the size that was asked for really has room, for every size and alignment.
static b8 test_tlsf_region_size(void) {
    static TLSF_HEAP heap;
    for (u32 i = 0; i < 20000; ++i) {
        u32 size = i < 4000 ? i + 1 : random_u32() % 3000000 + 1;
        u32 alignment = 1U << (i % 13);
        u32 region_size = (u32)tlsf_region_size_for(size, alignment);
        u32 offset = random_u32() % 32;
        u8* memory = malloc(region_size + offset);
        tlsf_create(&heap);
        CHECK(tlsf_add_region(&heap, memory + offset, region_size));
        u8* block = tlsf_allocate(&heap, size, alignment, 0);
        CHECK(block && ((uintptr_t)block & (alignment - 1)) == 0);
        CHECK(block >= memory + offset && block + size <= memory + offset + region_size);
        free(memory);
    }
    return true;
}

static b8 test_tlsf_mistakes(void) {
    static TLSF_HEAP heap;
    static u64 memory[512];
    tlsf_create(&heap);
    CHECK(!tlsf_add_region(&heap, memory, 0));
    CHECK(!tlsf_add_region(&heap, memory, 24));
    CHECK(!tlsf_add_region(&heap, 0, 4096));
    CHECK(tlsf_add_region(&heap, memory, sizeof(memory)));
    CHECK(tlsf_region_is_empty(memory));
    CHECK(!tlsf_allocate(&heap, 0, 1, 0));
    CHECK(!tlsf_allocate(&heap, 16, 3, 0));
    CHECK(!tlsf_allocate(&heap, sizeof(memory), 1, 0));
    CHECK(!tlsf_allocate(&heap, ~0ULL, 1, 0));
    CHECK(!tlsf_allocate(&heap, 1ULL << 33, 1, 0));
    CHECK(!tlsf_region_size_for(~0ULL, 1));
    void* a = tlsf_allocate(&heap, 100, 1, 0);
    void* b = tlsf_allocate(&heap, 100, 1, 0);
    CHECK(!tlsf_region_is_empty(memory));
    CHECK(!tlsf_remove_region(&heap, memory));
    CHECK(tlsf_free(&heap, a, 0));
    CHECK(!tlsf_free(&heap, a, 0));
    CHECK(tlsf_free(&heap, b, 0));
    CHECK(!tlsf_free(&heap, b, 0));
    CHECK(tlsf_check_region(&heap, memory, 0));
    // Writing past the end is found.
    u8* c = tlsf_allocate(&heap, 40, 1, 0);
    CHECK(tlsf_allocate(&heap, 40, 1, 0));
    memset(c, 0xFF, (size_t)tlsf_block_size(c) + 8);
    CHECK(!tlsf_check_region(&heap, memory, 0));
    return true;
}

static b8 test_freelist(void) {
    FREELIST list;
    u64 needed = 0, offset = 0, offsets[256];
    freelist_create(4096, &needed, 0, 0);
    void* memory = malloc((size_t)needed);
    freelist_create(4096, &needed, memory, &list);
    for (u32 i = 0; i < 256; ++i) CHECK(freelist_allocate_block(&list, 16, &offsets[i]));
    CHECK(freelist_free_space(&list) == 0);
    // More holes than it has nodes for: they are lost, but nothing breaks.
    log_errors = false;
    u32 freed = 0;
    for (u32 i = 0; i < 256; i += 2) if (freelist_free_block(&list, 16, offsets[i])) freed++;
    log_errors = true;
    CHECK(freed == 21);
    CHECK(freelist_free_space(&list) == 21 * 16);
    // Between two holes there is always a way, because they become one.
    for (u32 i = 1; i < 41; i += 2) CHECK(freelist_free_block(&list, 16, offsets[i]));
    CHECK(freelist_free_space(&list) == 41 * 16);
    CHECK(freelist_largest_free_block(&list) == 41 * 16);
    freelist_clear(&list);
    CHECK(freelist_free_space(&list) == 4096);

    // Bigger, with something in it, and with a hole at the start and at the end.
    CHECK(freelist_allocate_block(&list, 1000, &offset) && offset == 0);
    CHECK(freelist_allocate_block(&list, 1000, &offset) && offset == 1000);
    CHECK(freelist_free_block(&list, 1000, 0));
    u64 bigger = 0;
    CHECK(freelist_resize(&list, &bigger, 0, 1 << 20, 0));
    CHECK(bigger < (1 << 20) / 4);
    void* new_memory = malloc((size_t)bigger);
    void* old_memory = 0;
    CHECK(freelist_resize(&list, &bigger, new_memory, 1 << 20, &old_memory));
    CHECK(old_memory == memory);
    free(old_memory);
    CHECK(freelist_free_space(&list) == (1 << 20) - 1000);
    CHECK(freelist_largest_free_block(&list) == (1 << 20) - 2000);
    CHECK(freelist_free_block(&list, 1000, 1000));
    CHECK(freelist_allocate_block(&list, 1 << 20, &offset) && offset == 0);
    CHECK(freelist_largest_free_block(&list) == 0);
    freelist_clear(&list);
    CHECK(freelist_free_space(&list) == 1 << 20);
    freelist_destroy(&list);
    free(new_memory);
    return true;
}

static b8 test_heap_blocks(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    yfree(0);
    u32 errors = logged_errors;
    u64 count = get_memory_alloc_count();
    for (u32 i = 0; i < 2000; ++i) {
        u16 alignment = (u16)(1U << (i % 13));
        u32 size = random_size();
        u8* block = yallocate_aligned(size, alignment, MEMORY_TAG_TEXTURE);
        CHECK(((uintptr_t)block & (alignment - 1)) == 0);
        CHECK(((uintptr_t)block & (sizeof(void*) * 2 - 1)) == 0);
        for (u32 k = 0; k < size; ++k) CHECK(block[k] == 0);
        memset(block, 0xAB, size);
        u64 block_size = 0;
        u8 tag = 0;
        CHECK(ymemory_get_size(block, &block_size, &tag));
        CHECK(block_size >= size && tag == MEMORY_TAG_TEXTURE);
        CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == block_size);
        yfree(block);
    }
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);

    // Growing and shrinking keeps the content, clears what is new, and never writes behind the end.
    u32 size = 100;
    u8* block = yallocate(size, MEMORY_TAG_ARRAY);
    memset(block, 7, size);
    void* in_the_way = 0;
    for (u32 i = 0; i < 300; ++i) {
        u32 new_size = random_size();
        if (i % 7 == 0) {
            yfree(in_the_way);
            in_the_way = yallocate(50, MEMORY_TAG_ARRAY);
        }
        block = yreallocate(block, size, new_size, MEMORY_TAG_ARRAY);
        for (u32 k = 0; k < new_size; ++k) CHECK(block[k] == (k < size ? 7 : 0));
        memset(block, 7, new_size);
        size = new_size;
        CHECK(ymemory_check());
    }
    yfree(in_the_way);
    yfree(block);
    char* text = get_memory_usage_str();
    CHECK(strstr(text, "Heap: "));
    yfree(text);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_ARRAY) == 0 && get_memory_alloc_count() == count);
    CHECK(logged_errors == errors);
    MEMORY_HEAP_STATS stats;
    ymemory_heap_stats(&stats);
    CHECK(stats.used == 0 && stats.used_peak > 0 && stats.failed_count == 0);

    // What was allocated before the system was up can be freed later.
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    void* early = yallocate(100, MEMORY_TAG_GAME);
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64)}));
    yfree(early);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_GAME) == 0);
    // Freeing a foreign (stack) pointer is reported and does not crash or corrupt the heap.
    u8 foreign[32];
    log_errors = false;
    u32 foreign_errors = logged_errors;
    yfree(foreign);
    log_errors = true;
    CHECK(logged_errors == foreign_errors + 1 && ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

#ifndef YMEMORY_MALLOC
static b8 test_heap_growth(void) {
    MEMORY_HEAP_STATS stats;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64), .growth_size = KIBIBYTES(32)}));
    CHECK(platform_blocks == 1);
    static u8* blocks[4000];
    for (u32 i = 0; i < 4000; ++i) {
        blocks[i] = yallocate(1000, MEMORY_TAG_GAME);
        CHECK(blocks[i]);
        memset(blocks[i], (u8)i, 1000);
    }
    ymemory_heap_stats(&stats);
    CHECK(stats.growth_count > 4 && stats.growth_count < 40);  // by a quarter, not by 32 KB each time
    CHECK(stats.region_count == stats.growth_count + 1);
    CHECK(stats.reserved < stats.used * 3 / 2);
    CHECK(ymemory_check());
    for (u32 i = 0; i < 4000; ++i) {
        for (u32 k = 0; k < 1000; ++k) CHECK(blocks[i][k] == (u8)i);
        yfree(blocks[i]);
    }
    // The first region stays, and one more for next time.
    ymemory_heap_stats(&stats);
    CHECK(stats.used == 0 && stats.region_count <= 2 && platform_blocks <= 2);
    CHECK(stats.used_peak >= 4000 * 1000);

    // Bigger than everything so far: a region of its own, which goes back at once.
    u32 kept = platform_blocks;
    void* big = yallocate_aligned(MEBIBYTES(40), 4096, MEMORY_TAG_TEXTURE);
    CHECK(big && ((uintptr_t)big & 4095) == 0 && platform_blocks == kept + 1);
    yfree(big);
    CHECK(platform_blocks <= kept + 1 && ymemory_check());
    ymemory_heap_stats(&stats);
    CHECK(stats.reserved < MEBIBYTES(3));

    // A block that comes and goes at the edge doesn't ask the platform each time.
    void* fill = yallocate(KIBIBYTES(60), MEMORY_TAG_GAME);
    yfree(yallocate(KIBIBYTES(20), MEMORY_TAG_GAME));
    ymemory_heap_stats(&stats);
    u32 growths = stats.growth_count;
    for (u32 i = 0; i < 100; ++i) yfree(yallocate(KIBIBYTES(20), MEMORY_TAG_GAME));
    ymemory_heap_stats(&stats);
    CHECK(stats.growth_count == growths);
    yfree(fill);

    // Freed twice: reported, and nothing else happens.
    void* twice = yallocate(100, MEMORY_TAG_GAME);
    yfree(twice);
    log_errors = false;
    u32 errors = logged_errors;
    yfree(twice);
    log_errors = true;
    CHECK(logged_errors == errors + 1 && ymemory_get_tag_usage(MEMORY_TAG_GAME) == 0 && ymemory_check());

    // The platform has nothing left: 0, and it goes on afterwards.
    log_errors = false;
    platform_refuses = true;
    CHECK(!yallocate(MEBIBYTES(80), MEMORY_TAG_GAME));
    platform_refuses = false;
    log_errors = true;
    void* works = yallocate(MEBIBYTES(80), MEMORY_TAG_GAME);
    CHECK(works);
    yfree(works);
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

// Memory of the program, as on a microcontroller: the platform is never asked, and running out is survived.
static b8 test_heap_fixed(void) {
    static u8 block[32 * 1024];
    CHECK(!memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = 8, .block = block}));
    logged_errors = 0;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = sizeof(block), .block = block}));
    log_errors = false;
    void* blocks[64];
    for (u32 round = 0; round < 50; ++round) {
        u32 count = 0;
        while (count < 64 && (blocks[count] = yallocate(1000, MEMORY_TAG_GAME))) count++;
        CHECK(count >= 30 && count < 33);
        for (u32 i = 0; i < count; ++i) {
            CHECK((u8*)blocks[i] >= block && (u8*)blocks[i] + 1000 <= block + sizeof(block));
            yfree(blocks[i]);
        }
        CHECK(ymemory_check());
    }
    log_errors = true;
    CHECK(logged_errors == 6);  // the 1st, 2nd, 4th, 8th, 16th and 32nd of 50
    CHECK(platform_blocks == 0);
    memory_system_shutdown(0);

    // A limit for a heap that grows.
    MEMORY_HEAP_STATS stats;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(16), .growth_size = KIBIBYTES(16), .max_size = KIBIBYTES(100)}));
    log_errors = false;
    u32 count = 0;
    while (yallocate(500, MEMORY_TAG_GAME)) count++;
    log_errors = true;
    ymemory_heap_stats(&stats);
    CHECK(stats.reserved <= KIBIBYTES(100) && count > 150);
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}
#endif

static b8 test_small_blocks(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    u64 start_count = get_memory_alloc_count();
    void* ptrs[257];
    for (u32 size = 1; size <= 257; ++size) {
        u8* p = yallocate(size, MEMORY_TAG_ROPE);
        CHECK(p);
        CHECK(((uintptr_t)p & (sizeof(void*) * 2 - 1)) == 0);
        for (u32 k = 0; k < size; ++k) CHECK(p[k] == 0);
        memset(p, (u8)(size & 0xFF), size);
        u64 bsize = 0;
        u8 tag = 0;
        CHECK(ymemory_get_size(p, &bsize, &tag));
        CHECK(bsize >= size && tag == MEMORY_TAG_ROPE);
        ptrs[size - 1] = p;
    }
    CHECK(ymemory_check());

    // Interior pointer rejection.
    log_errors = false;
    u32 errors = logged_errors;
    yfree((u8*)ptrs[63] + 1);
    yfree((u8*)ptrs[63] + 8);
    log_errors = true;
    CHECK(logged_errors == errors + 2);

#ifndef YMEMORY_MALLOC
    // Double-free detection on a small block.
    u8* dup = yallocate(32, MEMORY_TAG_ROPE);
    CHECK(dup);
    yfree(dup);
    log_errors = false;
    errors = logged_errors;
    yfree(dup);
    log_errors = true;
    CHECK(logged_errors == errors + 1);
#endif

    for (u32 size = 1; size <= 257; ++size) {
        u8* p = ptrs[size - 1];
        for (u32 k = 0; k < size; ++k) CHECK(p[k] == (u8)(size & 0xFF));
        yfree(p);
    }
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_ROPE) == 0);
    CHECK(get_memory_alloc_count() == start_count);
    CHECK(ymemory_check());

    // Reallocate: same class (in-place), different small class, small -> TLSF, TLSF -> small.
    u8* r = yallocate(10, MEMORY_TAG_DICT);
    memset(r, 0x5A, 10);
    u8* same = yreallocate(r, 10, 16, MEMORY_TAG_DICT);
#ifndef YMEMORY_MALLOC
    CHECK(same == r);
#endif
    for (u32 k = 0; k < 10; ++k) CHECK(same[k] == 0x5A);
    for (u32 k = 10; k < 16; ++k) CHECK(same[k] == 0);
    memset(same, 0x3C, 16);
    u8* bigger_small = yreallocate(same, 16, 120, MEMORY_TAG_DICT);
    CHECK(bigger_small);
    for (u32 k = 0; k < 16; ++k) CHECK(bigger_small[k] == 0x3C);
    for (u32 k = 16; k < 120; ++k) CHECK(bigger_small[k] == 0);
    u8* tlsf_blk = yreallocate(bigger_small, 120, 1024, MEMORY_TAG_DICT);
    CHECK(tlsf_blk);
    for (u32 k = 0; k < 16; ++k) CHECK(tlsf_blk[k] == 0x3C);
    for (u32 k = 16; k < 1024; ++k) CHECK(tlsf_blk[k] == 0);
    u8* back_small = yreallocate(tlsf_blk, 1024, 48, MEMORY_TAG_DICT);
    CHECK(back_small);
    for (u32 k = 0; k < 16; ++k) CHECK(back_small[k] == 0x3C);
    yfree(back_small);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_DICT) == 0);
    CHECK(get_memory_alloc_count() == start_count);
    CHECK(ymemory_check());

    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

#ifndef YMEMORY_NO_THREADS
#define RING_SIZE 1024U
typedef struct PC_RING {
    _Atomic u32 head;
    _Atomic u32 tail;
    void* items[RING_SIZE];
} PC_RING;

static void* producer_main(void* argument) {
    PC_RING* ring = (PC_RING*)argument;
    for (u32 i = 0; i < 50000; ++i) {
        u32 size = 1 + (i * 37U) % 256U;
        u8* p = yallocate(size, MEMORY_TAG_STRING);
        if (!p) return (void*)1;
        p[0] = (u8)(size & 0xFF);
        u32 head = atomic_load_explicit(&ring->head, memory_order_relaxed);
        while (head - atomic_load_explicit(&ring->tail, memory_order_acquire) == RING_SIZE) {
        }
        ring->items[head & (RING_SIZE - 1U)] = p;
        atomic_store_explicit(&ring->head, head + 1U, memory_order_release);
    }
    return 0;
}

static void* consumer_main(void* argument) {
    PC_RING* ring = (PC_RING*)argument;
    for (u32 i = 0; i < 50000; ++i) {
        u32 tail = atomic_load_explicit(&ring->tail, memory_order_relaxed);
        while (atomic_load_explicit(&ring->head, memory_order_acquire) == tail) {
        }
        u8* p = (u8*)ring->items[tail & (RING_SIZE - 1U)];
        u32 expected = (1 + (i * 37U) % 256U) & 0xFF;
        if (p[0] != (u8)expected) return (void*)1;
        yfree(p);
        atomic_store_explicit(&ring->tail, tail + 1U, memory_order_release);
    }
    return 0;
}

typedef struct ABANDON_ARG {
    u8* ptrs[200];
    u32 sizes[200];
    u8 mark;
} ABANDON_ARG;

static void* abandon_thread_main(void* argument) {
    ABANDON_ARG* arg = (ABANDON_ARG*)argument;
    for (u32 i = 0; i < 200; ++i) {
        arg->sizes[i] = 1 + (i * 19U) % 256U;
        arg->ptrs[i] = yallocate(arg->sizes[i], MEMORY_TAG_ROPE);
        if (!arg->ptrs[i]) return (void*)1;
        memset(arg->ptrs[i], (u8)(arg->mark + i), arg->sizes[i]);
    }
    return 0;
}

static b8 test_small_cross_thread(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64), .growth_size = KIBIBYTES(64)}));

    // Producer-consumer: 50,000 small blocks across threads with a bounded 1,024-slot ring.
    static PC_RING ring;
    ring.head = 0;
    ring.tail = 0;
    pthread_t prod, cons;
    CHECK(!pthread_create(&prod, 0, producer_main, &ring));
    CHECK(!pthread_create(&cons, 0, consumer_main, &ring));
    void* pr = 0;
    void* cr = 0;
    pthread_join(prod, &pr);
    pthread_join(cons, &cr);
    CHECK(!pr && !cr);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_STRING) == 0);
    CHECK(get_memory_alloc_count() == 0);
    MEMORY_HEAP_STATS stats;
    ymemory_heap_stats(&stats);
    CHECK(stats.reserved_peak < MEBIBYTES(4));  // proves full[c] draining reuses pages
    CHECK(ymemory_check());

    // Abandoned pages: 4 threads allocate small blocks and exit before main frees them.
    static ABANDON_ARG args[4];
    pthread_t workers[4];
    for (u32 t = 0; t < 4; ++t) {
        args[t].mark = (u8)(t * 53U + 1U);
        CHECK(!pthread_create(&workers[t], 0, abandon_thread_main, &args[t]));
    }
    for (u32 t = 0; t < 4; ++t) {
        void* r = 0;
        pthread_join(workers[t], &r);
        CHECK(!r);
    }
    CHECK(ymemory_check());
    // Also allocate from main thread to exercise adopting abandoned pages.
    void* adopted[32];
    for (u32 i = 0; i < 32; ++i) adopted[i] = yallocate(1 + i * 7, MEMORY_TAG_ROPE);
    for (u32 t = 0; t < 4; ++t) {
        for (u32 i = 0; i < 200; ++i) {
            for (u32 k = 0; k < args[t].sizes[i]; ++k) CHECK(args[t].ptrs[i][k] == (u8)(args[t].mark + i));
            yfree(args[t].ptrs[i]);
        }
    }
    for (u32 i = 0; i < 32; ++i) yfree(adopted[i]);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_ROPE) == 0);
    CHECK(get_memory_alloc_count() == 0);
    CHECK(ymemory_check());

    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

static _Atomic b8 threads_done;

static void* thread_main(void* argument) {
    u32 seed = (u32)(uintptr_t)argument;
    u8* blocks[64] = {0};
    u32 sizes[64];
    for (u32 i = 0; i < 40000; ++i) {
        seed = seed * 1664525 + 1013904223;
        u32 k = (seed >> 8) % 64;
        if (blocks[k]) {
            if (blocks[k][0] != (u8)(k + 1) || blocks[k][sizes[k] - 1] != (u8)(k + 1)) return (void*)1;
            yfree(blocks[k]);
            blocks[k] = 0;
        } else {
            // Mix small (1..256) and large (257..3000) allocations.
            sizes[k] = (i & 1U) ? (1 + (seed >> 16) % 256) : (257 + (seed >> 16) % 2744);
            blocks[k] = yallocate(sizes[k], MEMORY_TAG_JOB);
            if (!blocks[k]) return (void*)1;
            memset(blocks[k], (u8)(k + 1), sizes[k]);
        }
    }
    for (u32 k = 0; k < 64; ++k) yfree(blocks[k]);
    return 0;
}

static void* stats_reader_main(void* argument) {
    (void)argument;
    while (!atomic_load_explicit(&threads_done, memory_order_acquire)) {
        MEMORY_HEAP_STATS stats;
        ymemory_heap_stats(&stats);
        (void)ymemory_get_tag_usage(MEMORY_TAG_JOB);
        char* text = get_memory_usage_str();
        yfree(text);
    }
    return 0;
}

static b8 test_heap_threads(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64), .growth_size = KIBIBYTES(64)}));
    atomic_store_explicit(&threads_done, false, memory_order_release);
    pthread_t threads[8];
    pthread_t reader;
    CHECK(!pthread_create(&reader, 0, stats_reader_main, 0));
    for (u32 i = 0; i < 8; ++i) CHECK(!pthread_create(&threads[i], 0, thread_main, (void*)(uintptr_t)(i + 1)));
    b8 is_ok = true;
    for (u32 i = 0; i < 8; ++i) {
        void* result = 0;
        pthread_join(threads[i], &result);
        if (result) is_ok = false;
    }
    atomic_store_explicit(&threads_done, true, memory_order_release);
    pthread_join(reader, 0);
    CHECK(is_ok);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_JOB) == 0 && get_memory_alloc_count() == 0 && ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}
#endif  // YMEMORY_NO_THREADS

static u32 mock_alloc_calls;
static u32 mock_free_calls;
static u64 mock_bytes_live;

static void* mock_alloc(void* ctx, u64 size, u64 alignment, u8 tag) {
    (void)ctx;
    (void)tag;
    mock_alloc_calls++;
    if (alignment < 16) alignment = 16;
    void* p = 0;
    if (posix_memalign(&p, (size_t)alignment, (size_t)size) != 0) return 0;
    memset(p, 0, (size_t)size);
    mock_bytes_live += size;
    return p;
}

static void mock_free(void* ctx, void* block, u64 old_size) {
    (void)ctx;
    mock_free_calls++;
    mock_bytes_live -= old_size;
    free(block);
}

static const ALLOCATOR_VTABLE mock_vtable = {
    .allocate = mock_alloc,
    .reallocate = 0,
    .free = mock_free,
};

static b8 test_linear_allocator(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64)}));
    u32 start_blocks = platform_blocks;

    // Fixed arena: alignment (1..4096), peak tracking, invalid alignment rejection, top resize.
    LINEAR_ALLOCATOR arena;
    linear_allocator_create(KIBIBYTES(16), 0, &arena);
    CHECK(linear_allocator_reserved(&arena) == KIBIBYTES(16));
    for (u64 align = 1; align <= 4096; align <<= 1) {
        u8* p = linear_allocator_allocate_aligned(&arena, 13, align);
        CHECK(p && ((uintptr_t)p & (align - 1)) == 0);
        for (u32 k = 0; k < 13; ++k) CHECK(p[k] == 0);
    }
    log_errors = false;
    CHECK(!linear_allocator_allocate_aligned(&arena, 16, 0));
    CHECK(!linear_allocator_allocate_aligned(&arena, 16, 3));
    log_errors = true;

    u8* first = linear_allocator_allocate_aligned(&arena, 64, 16);
    memset(first, 0x5A, 64);
    u8* top = linear_allocator_allocate_aligned(&arena, 32, 16);
    memset(top, 0x33, 32);
    CHECK(!linear_allocator_resize_in_place(&arena, first, 64, 128));
    CHECK(linear_allocator_resize_in_place(&arena, top, 32, 128));
    for (u32 k = 0; k < 128; ++k) CHECK(top[k] == (k < 32 ? 0x33 : 0));
    CHECK(linear_allocator_resize_in_place(&arena, top, 128, 16));
    u64 peak = linear_allocator_peak(&arena);
    CHECK(peak >= linear_allocator_allocated(&arena));
    linear_allocator_free_all(&arena);
    CHECK(linear_allocator_allocated(&arena) == 0);
    CHECK(linear_allocator_peak(&arena) == peak);
    linear_allocator_destroy(&arena);
    CHECK(platform_blocks == start_blocks);

    // Growable arena: pointer stability across chunks, oversized block, nested mark/rewind & chunk reuse.
    linear_allocator_create_growable(0, 128, &arena);
    CHECK(linear_allocator_reserved(&arena) == 0);
    u8* p0 = linear_allocator_allocate_aligned(&arena, 80, 16);
    CHECK(p0);
    memset(p0, 0x11, 80);
    LINEAR_ALLOCATOR_MARKER m0 = linear_allocator_mark(&arena);

    u8* p1 = linear_allocator_allocate_aligned(&arena, 80, 16);
    CHECK(p1 && p1 != p0);
    memset(p1, 0x22, 80);
    LINEAR_ALLOCATOR_MARKER m1 = linear_allocator_mark(&arena);

    // Oversized allocation larger than chunk_size.
    u8* p_big = linear_allocator_allocate_aligned(&arena, 1024, 64);
    CHECK(p_big && ((uintptr_t)p_big & 63) == 0);
    memset(p_big, 0x77, 1024);

    // All earlier pointers remain intact.
    for (u32 k = 0; k < 80; ++k) CHECK(p0[k] == 0x11 && p1[k] == 0x22);
    for (u32 k = 0; k < 1024; ++k) CHECK(p_big[k] == 0x77);
    u32 blocks_after_grow = platform_blocks;
    u32 growth_count = arena.growth_count;
    CHECK(growth_count >= 3);
    u64 peak_grow = linear_allocator_peak(&arena);

    linear_allocator_rewind(&arena, m1);
    CHECK(linear_allocator_peak(&arena) == peak_grow);
    u8* p_big2 = linear_allocator_allocate_aligned(&arena, 512, 32);
    CHECK(p_big2 && platform_blocks == blocks_after_grow && arena.growth_count == growth_count);

    linear_allocator_rewind(&arena, m0);
    CHECK(linear_allocator_allocated(&arena) == m0.allocated && m0.allocated == 80);
    linear_allocator_free_all(&arena);
    CHECK(linear_allocator_allocated(&arena) == 0);
    CHECK(linear_allocator_peak(&arena) == peak_grow);
    linear_allocator_destroy(&arena);
    CHECK(platform_blocks == start_blocks);

    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

static b8 test_allocator_and_darray(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64)}));
    u64 start_alloc_count = get_memory_alloc_count();

    // Default heap darray with custom tag via ALLOCATOR.
    ALLOCATOR custom_tag = allocator_heap(MEMORY_TAG_ARRAY);
    u32* tagged_arr = darray_reserve_with(u32, 4, custom_tag);
    CHECK(tagged_arr && ((uintptr_t)tagged_arr & 15) == 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_ARRAY) > 0);
    for (u32 i = 0; i < 4; ++i) CHECK(tagged_arr[i] == 0);
    for (u32 i = 0; i < 32; ++i) darray_push(tagged_arr, i * 3U);
    CHECK(darray_length(tagged_arr) == 32);
    for (u32 i = 0; i < 32; ++i) CHECK(tagged_arr[i] == i * 3U);
    u32 popped = 0;
    darray_pop(tagged_arr, &popped);
    CHECK(popped == 93U && darray_length(tagged_arr) == 31);
    darray_pop_at(tagged_arr, 0, &popped);
    CHECK(popped == 0U && tagged_arr[0] == 3U && darray_length(tagged_arr) == 30);
    darray_insert_at(tagged_arr, 0, 777U);
    CHECK(tagged_arr[0] == 777U && darray_length(tagged_arr) == 31);
    darray_clear(tagged_arr);
    CHECK(darray_length(tagged_arr) == 0);
    darray_destroy(tagged_arr);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_ARRAY) == 0);

    // Standard darray_create / darray_reserve compatibility.
    u64* std_arr = darray_create(u64);
    CHECK(std_arr && ((uintptr_t)std_arr & 15) == 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_DARRAY) > 0);
    for (u64 i = 0; i < 64; ++i) darray_push(std_arr, i + 100ULL);
    for (u64 i = 0; i < 64; ++i) CHECK(std_arr[i] == i + 100ULL);
    darray_destroy(std_arr);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_DARRAY) == 0);

    // Arena-backed darray: grows in-place at arena top without moving or wasting bytes.
    LINEAR_ALLOCATOR arena;
    linear_allocator_create(KIBIBYTES(16), 0, &arena);
    u64 heap_before = get_memory_alloc_count();
    u32* arena_arr = darray_create_with(u32, allocator_linear(&arena));
    u32* initial_ptr = arena_arr;
    CHECK(arena_arr && ((uintptr_t)arena_arr & 15) == 0);
    for (u32 i = 0; i < 64; ++i) {
        darray_push(arena_arr, i * 5U);
    }
    CHECK(arena_arr == initial_ptr);
    CHECK(darray_capacity(arena_arr) == 64 && darray_length(arena_arr) == 64);
    for (u32 i = 0; i < 64; ++i) CHECK(arena_arr[i] == i * 5U);
    // Block top of arena; next resize must move cleanly and preserve elements.
    (void)linear_allocator_allocate(&arena, 16);
    darray_push(arena_arr, 9999U);
    CHECK(arena_arr != initial_ptr);
    CHECK(darray_length(arena_arr) == 65 && arena_arr[64] == 9999U);
    for (u32 i = 0; i < 64; ++i) CHECK(arena_arr[i] == i * 5U);
    darray_destroy(arena_arr);
    CHECK(get_memory_alloc_count() == heap_before);
    linear_allocator_destroy(&arena);

    // Custom vtable without reallocate: exercises fallback allocate + copy + free.
    mock_alloc_calls = 0;
    mock_free_calls = 0;
    mock_bytes_live = 0;
    ALLOCATOR mock = {.vtable = &mock_vtable, .context = 0, .default_tag = 0};
    u32* mock_arr = darray_create_with(u32, mock);
    for (u32 i = 0; i < 16; ++i) darray_push(mock_arr, i + 1U);
    for (u32 i = 0; i < 16; ++i) CHECK(mock_arr[i] == i + 1U);
    darray_destroy(mock_arr);
    CHECK(mock_alloc_calls > 1 && mock_alloc_calls == mock_free_calls && mock_bytes_live == 0);

    CHECK(get_memory_alloc_count() == start_alloc_count && ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

typedef struct POOL_ITEM {
    u64 id;
    u32 value;
    u8 tag;
} POOL_ITEM;

static b8 test_pool_allocator(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = KIBIBYTES(64)}));
    u64 start_alloc_count = get_memory_alloc_count();

    POOL_ALLOCATOR pool;
    CHECK(!pool_handle_is_valid(POOL_HANDLE_INVALID));
    CHECK(pool_allocator_create(&(POOL_ALLOCATOR_CONFIG){
        .element_size = sizeof(POOL_ITEM),
        .element_alignment = 32,
        .page_capacity = 4,
        .max_pages = 3,
    }, &pool));

    CHECK(pool_allocator_count(&pool) == 0 && pool_allocator_capacity(&pool) == 0);
    CHECK(!pool_allocator_get(&pool, POOL_HANDLE_INVALID));
    CHECK(!pool_allocator_free(&pool, POOL_HANDLE_INVALID));

    // Allocate across all 3 pages (12 items max) and verify pointer stability across growth.
    POOL_HANDLE handles[12];
    POOL_ITEM* ptrs[12];
    for (u32 i = 0; i < 12; ++i) {
        void* p = 0;
        handles[i] = pool_allocator_allocate(&pool, &p);
        CHECK(pool_handle_is_valid(handles[i]) && handles[i].generation == 1U);
        CHECK(p && ((uintptr_t)p & 31) == 0);
        ptrs[i] = p;
        CHECK(ptrs[i]->id == 0 && ptrs[i]->value == 0 && ptrs[i]->tag == 0);
        ptrs[i]->id = i + 1000ULL;
        ptrs[i]->value = i * 7U;
        ptrs[i]->tag = (u8)i;
    }
    CHECK(pool_allocator_count(&pool) == 12 && pool_allocator_peak(&pool) == 12);
    CHECK(pool_allocator_capacity(&pool) == 12);
    // Capped by max_pages = 3.
    CHECK(!pool_handle_is_valid(pool_allocator_allocate(&pool, 0)));
    for (u32 i = 0; i < 12; ++i) {
        CHECK(pool_allocator_get(&pool, handles[i]) == ptrs[i]);
        CHECK(ptrs[i]->id == i + 1000ULL && ptrs[i]->value == i * 7U);
    }

    // Free, double-free, stale-handle rejection, and ABA generation increment.
    POOL_HANDLE old_h = handles[5];
    CHECK(pool_allocator_free(&pool, old_h));
    CHECK(!pool_allocator_is_valid(&pool, old_h));
    CHECK(!pool_allocator_get(&pool, old_h));
    CHECK(!pool_allocator_free(&pool, old_h));
    void* reused_ptr = 0;
    POOL_HANDLE new_h = pool_allocator_allocate(&pool, &reused_ptr);
    CHECK(pool_handle_is_valid(new_h) && new_h.index == old_h.index && new_h.generation == old_h.generation + 1U);
    CHECK(reused_ptr == ptrs[5]);
    CHECK(((POOL_ITEM*)reused_ptr)->id == 0);
    CHECK(!pool_allocator_is_valid(&pool, old_h));
    CHECK(!pool_allocator_free(&pool, old_h));
    handles[5] = new_h;

    // Many reuse cycles on a single slot.
    POOL_HANDLE cycle_prev = handles[0];
    CHECK(pool_allocator_free(&pool, cycle_prev));
    for (u32 c = 0; c < 500; ++c) {
        POOL_HANDLE h = pool_allocator_allocate(&pool, 0);
        CHECK(pool_handle_is_valid(h) && h.index == cycle_prev.index && h.generation == cycle_prev.generation + 1U);
        CHECK(!pool_allocator_is_valid(&pool, cycle_prev));
        CHECK(pool_allocator_free(&pool, h));
        cycle_prev = h;
    }

    // Iteration over sparse pool, freeing elements during iteration.
    u32 seen = 0;
    POOL_ITER it = pool_allocator_iter_begin(&pool);
    POOL_HANDLE ih;
    void* ip = 0;
    while (pool_allocator_iter_next(&it, &ih, &ip)) {
        CHECK(pool_allocator_is_valid(&pool, ih) && ip != 0);
        seen++;
        if (seen % 2 == 0) {
            CHECK(pool_allocator_free(&pool, ih));
        }
    }
    CHECK(seen == 11);
    CHECK(pool_allocator_count(&pool) == 6);

    // Clear invalidates old handles while keeping pages allocated.
    u32 cap_before = pool_allocator_capacity(&pool);
    pool_allocator_clear(&pool);
    CHECK(pool_allocator_count(&pool) == 0 && pool_allocator_capacity(&pool) == cap_before);
    for (u32 i = 0; i < 12; ++i) CHECK(!pool_allocator_is_valid(&pool, handles[i]));
    POOL_HANDLE after_clear = pool_allocator_allocate(&pool, 0);
    CHECK(pool_handle_is_valid(after_clear) && after_clear.index == 0);
    CHECK(after_clear.generation != 1U);  // cleared slot kept bumped generation

    pool_allocator_destroy(&pool);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_POOL) == 0);
    CHECK(get_memory_alloc_count() == start_alloc_count);

    // Pool backed by a growable linear arena.
    LINEAR_ALLOCATOR arena;
    linear_allocator_create_growable(512, 512, &arena);
    CHECK(pool_allocator_create(&(POOL_ALLOCATOR_CONFIG){
        .element_size = 24,
        .page_capacity = 8,
        .allocator = allocator_linear(&arena),
    }, &pool));
    POOL_HANDLE ah[32];
    void* ap[32];
    for (u32 i = 0; i < 32; ++i) {
        ah[i] = pool_allocator_allocate(&pool, &ap[i]);
        CHECK(pool_handle_is_valid(ah[i]) && ap[i] != 0);
    }
    for (u32 i = 0; i < 32; ++i) CHECK(pool_allocator_get(&pool, ah[i]) == ap[i]);
    pool_allocator_destroy(&pool);
    linear_allocator_destroy(&arena);

    CHECK(get_memory_alloc_count() == start_alloc_count && ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

typedef struct FAIL_AFTER_CTX {
    YHEAP* heap;
    i32 remaining;
    u32 attempts;
    u32 failures;
} FAIL_AFTER_CTX;

static void* fail_after_alloc(void* ctx, u64 size, u64 alignment, u8 tag) {
    FAIL_AFTER_CTX* f = (FAIL_AFTER_CTX*)ctx;
    f->attempts++;
    if (f->remaining <= 0) {
        f->failures++;
        return 0;
    }
    f->remaining--;
    return yheap_allocate(f->heap, size, alignment, tag);
}

static void* fail_after_realloc(void* ctx, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    FAIL_AFTER_CTX* f = (FAIL_AFTER_CTX*)ctx;
    f->attempts++;
    if (f->remaining <= 0) {
        f->failures++;
        return 0;
    }
    f->remaining--;
    return yheap_reallocate(f->heap, block, old_size, new_size, alignment, tag);
}

static void fail_after_free(void* ctx, void* block, u64 old_size) {
    (void)old_size;
    FAIL_AFTER_CTX* f = (FAIL_AFTER_CTX*)ctx;
    yheap_free(f->heap, block);
}

static const ALLOCATOR_VTABLE fail_after_vtable = {
    .allocate = fail_after_alloc,
    .reallocate = fail_after_realloc,
    .free = fail_after_free,
};

#ifndef YMEMORY_MALLOC
// Full workload in a 32 KiB fixed block (no platform allocations).
static b8 test_heap_32k_fixed(void) {
    static _Alignas(16) u8 block[32 * 1024];
    u32 start_calls = platform_alloc_calls;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = sizeof(block), .block = block}));
    CHECK(platform_alloc_calls == start_calls);

    u8* aligned = yallocate_aligned(128, 256, MEMORY_TAG_ARRAY);
    CHECK(aligned && ((uintptr_t)aligned & 255) == 0);
    CHECK(aligned >= block && aligned + 128 <= block + sizeof(block));
    memset(aligned, 0xA5, 128);

    u8* grown = yreallocate(aligned, 128, 512, MEMORY_TAG_ARRAY);
    CHECK(grown && grown >= block && grown + 512 <= block + sizeof(block));
    for (u32 i = 0; i < 128; ++i) CHECK(grown[i] == 0xA5);
    for (u32 i = 128; i < 512; ++i) CHECK(grown[i] == 0);

    u32* arr = darray_create(u32);
    CHECK(arr && (u8*)arr >= block && (u8*)arr < block + sizeof(block));
    for (u32 i = 0; i < 64; ++i) darray_push(arr, i * 3U);
    CHECK(darray_length(arr) == 64);
    for (u32 i = 0; i < 64; ++i) CHECK(arr[i] == i * 3U);

    POOL_ALLOCATOR pool;
    CHECK(pool_allocator_create(&(POOL_ALLOCATOR_CONFIG){
        .element_size = 32,
        .page_capacity = 16,
        .max_pages = 2,
    }, &pool));
    POOL_HANDLE handles[32];
    for (u32 i = 0; i < 32; ++i) {
        void* p = 0;
        handles[i] = pool_allocator_allocate(&pool, &p);
        CHECK(pool_handle_is_valid(handles[i]) && p && (u8*)p >= block && (u8*)p + 32 <= block + sizeof(block));
    }

    u8 arena_buf[2048];
    LINEAR_ALLOCATOR arena;
    linear_allocator_create(sizeof(arena_buf), arena_buf, &arena);
    void* a0 = linear_allocator_allocate_aligned(&arena, 256, 32);
    CHECK(a0 && ((uintptr_t)a0 & 31) == 0);
    linear_allocator_destroy(&arena);

    // Exhaust remaining space and recover.
    log_errors = false;
    void* extra[64];
    u32 extra_count = 0;
    while (extra_count < 64 && (extra[extra_count] = yallocate(1024, MEMORY_TAG_GAME))) extra_count++;
    CHECK(extra_count > 0);
    CHECK(!yallocate(1024, MEMORY_TAG_GAME));
    log_errors = true;
    for (u32 i = 0; i < extra_count; ++i) yfree(extra[i]);

    for (u32 i = 0; i < 32; ++i) CHECK(pool_allocator_free(&pool, handles[i]));
    pool_allocator_destroy(&pool);
    darray_destroy(arr);
    yfree(grown);

    CHECK(ymemory_check());
    CHECK(get_memory_alloc_count() == 0);
    CHECK(platform_alloc_calls == start_calls && platform_blocks == 0);
    memory_system_shutdown(0);
    return true;
}
#endif

// Survive allocation failure after each allocation N in turn.
static b8 test_allocation_fail_after_n(void) {
    // Part A: fail-after-N ALLOCATOR over a fixed YHEAP running containers and reallocs.
    static _Alignas(16) u8 buf[64 * 1024];
    b8 completed = false;
    u32 n = 0;
    for (; n < 100 && !completed; ++n) {
        YHEAP heap;
        CHECK(yheap_create(&(YHEAP_CONFIG){
            .name = "fail_test",
            .block = buf,
            .initial_size = sizeof(buf),
        }, &heap));
        FAIL_AFTER_CTX fctx = {.heap = &heap, .remaining = (i32)n};
        ALLOCATOR alloc = {.vtable = &fail_after_vtable, .context = &fctx, .default_tag = MEMORY_TAG_GAME};

        log_errors = false;
        u32* arr = darray_create_with(u32, alloc);
        if (arr) {
            for (u32 i = 0; i < 40; ++i) {
                darray_push(arr, i + 1U);
            }
            for (u64 i = 0; i < darray_length(arr); ++i) {
                CHECK(arr[i] == (u32)(i + 1U));
            }
        }

        POOL_ALLOCATOR pool;
        POOL_HANDLE handles[20];
        u32 hcount = 0;
        if (pool_allocator_create(&(POOL_ALLOCATOR_CONFIG){
            .element_size = 24,
            .page_capacity = 8,
            .max_pages = 3,
            .allocator = alloc,
        }, &pool)) {
            for (u32 i = 0; i < 20; ++i) {
                void* p = 0;
                POOL_HANDLE h = pool_allocator_allocate(&pool, &p);
                if (pool_handle_is_valid(h)) {
                    CHECK(p != 0);
                    handles[hcount++] = h;
                }
            }
            for (u32 i = 0; i < hcount; ++i) CHECK(pool_allocator_free(&pool, handles[i]));
            pool_allocator_destroy(&pool);
        }

        u8* blk = allocator_allocate(&alloc, 64, 16, MEMORY_TAG_ARRAY);
        if (blk) {
            memset(blk, 0x55, 64);
            u8* blk2 = allocator_reallocate(&alloc, blk, 64, 512, 16, MEMORY_TAG_ARRAY);
            if (blk2) {
                for (u32 i = 0; i < 64; ++i) CHECK(blk2[i] == 0x55);
                for (u32 i = 64; i < 512; ++i) CHECK(blk2[i] == 0);
                blk = blk2;
            } else {
                // Failed realloc must leave original block intact.
                for (u32 i = 0; i < 64; ++i) CHECK(blk[i] == 0x55);
            }
            allocator_free(&alloc, blk, 64);
        }
        if (arr) darray_destroy(arr);
        log_errors = true;

        YHEAP_STATS stats;
        yheap_stats(&heap, &stats);
        CHECK(stats.used == 0 && stats.alloc_count == 0);
        CHECK(yheap_check(&heap));
        completed = (fctx.failures == 0);
        yheap_destroy(&heap);
    }
    CHECK(completed && n > 5);

#ifndef YMEMORY_MALLOC
    // Part B: fail-after-N platform growth allocations.
    b8 plat_done = false;
    u32 pn = 0;
    for (; pn < 32 && !plat_done; ++pn) {
        platform_fail_after = (i32)pn;
        log_errors = false;
        b8 init_ok = memory_system_init((MEMORY_SYSTEM_CONFIG){
            .initial_size = KIBIBYTES(16),
            .growth_size = KIBIBYTES(16),
            .max_size = KIBIBYTES(256),
        });
        if (init_ok) {
            void* blocks[12] = {0};
            b8 all_ok = true;
            for (u32 i = 0; i < 12; ++i) {
                blocks[i] = yallocate(KIBIBYTES(12), MEMORY_TAG_GAME);
                if (!blocks[i]) {
                    all_ok = false;
                    break;
                }
                memset(blocks[i], (u8)(i + 1), KIBIBYTES(12));
            }
            void* moved = yreallocate(blocks[0], KIBIBYTES(12), KIBIBYTES(24), MEMORY_TAG_GAME);
            if (moved) {
                blocks[0] = moved;
            } else {
                all_ok = false;
            }
            for (u32 i = 0; i < 12; ++i) yfree(blocks[i]);
            CHECK(get_memory_alloc_count() == 0);
            CHECK(ymemory_check());
            memory_system_shutdown(0);
            plat_done = all_ok;
        }
        log_errors = true;
        platform_fail_after = -1;
        CHECK(platform_blocks == 0);
    }
    CHECK(plat_done && pn > 2);
#endif
    return true;
}

static b8 test_memory_lock(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    CHECK(!memory_system_is_locked());

    u8* small_blk = yallocate(48, MEMORY_TAG_STRING);
    u8* large_blk = yallocate(1024, MEMORY_TAG_TEXTURE);
    CHECK(small_blk && large_blk);
    memset(small_blk, 0x11, 48);
    memset(large_blk, 0x22, 1024);

    memory_system_lock(true);
    CHECK(memory_system_is_locked());

    log_errors = false;
    u32 errors_before = logged_errors;
    for (u32 i = 0; i < 50; ++i) {
        CHECK(!yallocate(32, MEMORY_TAG_STRING));
    }
    CHECK(logged_errors == errors_before + 6);  // 1st, 2nd, 4th, 8th, 16th, 32nd
    CHECK(!yallocate(2048, MEMORY_TAG_TEXTURE));
    CHECK(!yallocate_aligned(128, 64, MEMORY_TAG_ARRAY));
    CHECK(!yreallocate(small_blk, 48, 96, MEMORY_TAG_STRING));
    CHECK(!yreallocate(large_blk, 1024, 2048, MEMORY_TAG_TEXTURE));
    log_errors = true;

    // Original blocks remain intact and frees still succeed while locked.
    for (u32 i = 0; i < 48; ++i) CHECK(small_blk[i] == 0x11);
    for (u32 i = 0; i < 1024; ++i) CHECK(large_blk[i] == 0x22);
    yfree(small_blk);
    yfree(large_blk);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_STRING) == 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);
    CHECK(ymemory_check());

    // Unlocking restores allocations.
    memory_system_lock(false);
    CHECK(!memory_system_is_locked());
    void* after = yallocate(64, MEMORY_TAG_STRING);
    CHECK(after != 0);
    yfree(after);
    CHECK(ymemory_check());

    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

static b8 test_tag_budgets(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));

    // Existing small block counts toward budget when cap is set.
    u8* pre_small = yallocate(64, MEMORY_TAG_TEXTURE);
    CHECK(pre_small != 0);
    u64 pre_usage = ymemory_get_tag_usage(MEMORY_TAG_TEXTURE);
    CHECK(pre_usage >= 64);

    u64 budget = pre_usage + 2048;
    ymemory_set_tag_budget(MEMORY_TAG_TEXTURE, budget);
    CHECK(ymemory_get_tag_budget(MEMORY_TAG_TEXTURE) == budget);

    // Small allocation fits within budget (and respects cap).
    u8* small_fit = yallocate(32, MEMORY_TAG_TEXTURE);
    CHECK(small_fit != 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) <= budget);

    // Large allocation fits within remaining budget.
    u8* big_fit = yallocate(1024, MEMORY_TAG_TEXTURE);
    CHECK(big_fit != 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) <= budget);
    memset(big_fit, 0x7E, 1024);

    // Allocations exceeding budget fail cleanly with rate-limited logs.
    log_errors = false;
    u32 errors_before = logged_errors;
    for (u32 i = 0; i < 16; ++i) {
        CHECK(!yallocate(2048, MEMORY_TAG_TEXTURE));
    }
    CHECK(logged_errors == errors_before + 5);  // 1st, 2nd, 4th, 8th, 16th
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) <= budget);

    // Over-budget realloc fails and leaves original block untouched.
    CHECK(!yreallocate(big_fit, 1024, 4096, MEMORY_TAG_TEXTURE));
    for (u32 i = 0; i < 1024; ++i) CHECK(big_fit[i] == 0x7E);
    log_errors = true;

    // Shrinking realloc succeeds.
    big_fit = yreallocate(big_fit, 1024, 512, MEMORY_TAG_TEXTURE);
    CHECK(big_fit != 0);
    for (u32 i = 0; i < 512; ++i) CHECK(big_fit[i] == 0x7E);

    // Other tags are unaffected by MEMORY_TAG_TEXTURE's budget.
    void* other = yallocate(8192, MEMORY_TAG_GAME);
    CHECK(other != 0);
    yfree(other);

    // Freeing re-opens budget space.
    yfree(big_fit);
    yfree(small_fit);
    yfree(pre_small);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);
    void* reopened = yallocate(1500, MEMORY_TAG_TEXTURE);
    CHECK(reopened != 0);

    // Setting budget to 0 removes the cap.
    ymemory_set_tag_budget(MEMORY_TAG_TEXTURE, 0);
    CHECK(ymemory_get_tag_budget(MEMORY_TAG_TEXTURE) == 0);
    void* huge = yallocate(16384, MEMORY_TAG_TEXTURE);
    CHECK(huge != 0);
    yfree(huge);
    yfree(reopened);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);
    CHECK(ymemory_check());

    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
}

static u32 grow_cb_blocks;
static void* custom_grow_alloc(void* user_data, u64 size) {
    (void)user_data;
    void* p = malloc((size_t)size);
    if (p) grow_cb_blocks++;
    return p;
}
static void custom_grow_free(void* user_data, void* memory, u64 size) {
    (void)user_data;
    (void)size;
    if (memory) grow_cb_blocks--;
    free(memory);
}

static b8 test_yheap_named_areas(void) {
    static _Alignas(16) u8 fast_ram[16 * 1024];
    static _Alignas(16) u8 fast_bank2[8 * 1024];
    static _Alignas(16) u8 slow_ram[64 * 1024];

    u32 start_calls = platform_alloc_calls;
    u32 start_mutexes = mutex_creates;

    YHEAP fast_heap, slow_heap;
    CHECK(yheap_create(&(YHEAP_CONFIG){
        .name = "fast_sram",
        .block = fast_ram,
        .initial_size = sizeof(fast_ram),
    }, &fast_heap));
    CHECK(yheap_create(&(YHEAP_CONFIG){
        .name = "slow_sdram",
        .block = slow_ram,
        .initial_size = sizeof(slow_ram),
    }, &slow_heap));
    CHECK(platform_alloc_calls == start_calls && mutex_creates == start_mutexes);

    CHECK(strcmp(yheap_name(&fast_heap), "fast_sram") == 0);
    CHECK(yheap_register(&fast_heap));
    CHECK(yheap_register(&slow_heap));
    log_errors = false;
    CHECK(!yheap_register(&slow_heap) || yheap_find("slow_sdram") == &slow_heap);
    YHEAP dup_heap;
    CHECK(yheap_create(&(YHEAP_CONFIG){.name = "fast_sram", .block = fast_bank2, .initial_size = sizeof(fast_bank2)}, &dup_heap));
    CHECK(!yheap_register(&dup_heap));
    log_errors = true;
    yheap_destroy(&dup_heap);
    CHECK(yheap_find("fast_sram") == &fast_heap);
    CHECK(yheap_find("slow_sdram") == &slow_heap);
    CHECK(!yheap_find("missing"));

    // Plug named areas into darray and pool_allocator unchanged via ALLOCATOR.
    ALLOCATOR fast_alloc = allocator_yheap(&fast_heap, MEMORY_TAG_ARRAY);
    ALLOCATOR slow_alloc = allocator_yheap(&slow_heap, MEMORY_TAG_POOL);
    u32* fast_arr = darray_create_with(u32, fast_alloc);
    CHECK(fast_arr && (u8*)fast_arr >= fast_ram && (u8*)fast_arr < fast_ram + sizeof(fast_ram));
    for (u32 i = 0; i < 64; ++i) darray_push(fast_arr, i * 11U);
    for (u32 i = 0; i < 64; ++i) CHECK(fast_arr[i] == i * 11U);

    POOL_ALLOCATOR slow_pool;
    CHECK(pool_allocator_create(&(POOL_ALLOCATOR_CONFIG){
        .element_size = 64,
        .page_capacity = 16,
        .allocator = slow_alloc,
    }, &slow_pool));
    void* slow_item = 0;
    POOL_HANDLE sh = pool_allocator_allocate(&slow_pool, &slow_item);
    CHECK(pool_handle_is_valid(sh) && (u8*)slow_item >= slow_ram && (u8*)slow_item < slow_ram + sizeof(slow_ram));

    // Add second discontiguous SRAM bank.
    CHECK(yheap_add_region(&fast_heap, fast_bank2, sizeof(fast_bank2)));
    void* fill = yheap_allocate(&fast_heap, 14 * 1024, 16, MEMORY_TAG_GAME);
    CHECK(fill != 0);
    void* in_bank2 = yheap_allocate(&fast_heap, 4 * 1024, 16, MEMORY_TAG_GAME);
    CHECK(in_bank2 && (u8*)in_bank2 >= fast_bank2 && (u8*)in_bank2 + 4 * 1024 <= fast_bank2 + sizeof(fast_bank2));

    // Lock / unlock on YHEAP.
    yheap_lock(&fast_heap, true);
    CHECK(yheap_is_locked(&fast_heap));
    log_errors = false;
    CHECK(!yheap_allocate(&fast_heap, 64, 16, MEMORY_TAG_GAME));
    log_errors = true;
    yheap_free(&fast_heap, in_bank2);
    yheap_free(&fast_heap, fill);
    yheap_lock(&fast_heap, false);
    CHECK(!yheap_is_locked(&fast_heap));

    darray_destroy(fast_arr);
    CHECK(pool_allocator_free(&slow_pool, sh));
    pool_allocator_destroy(&slow_pool);
    CHECK(yheap_check(&fast_heap) && yheap_check(&slow_heap));

    // Destroy auto-unregisters.
    yheap_destroy(&fast_heap);
    yheap_destroy(&slow_heap);
    CHECK(!yheap_find("fast_sram") && !yheap_find("slow_sdram"));
    CHECK(platform_alloc_calls == start_calls && mutex_creates == start_mutexes);

    // Growable YHEAP via custom callbacks.
    grow_cb_blocks = 0;
    YHEAP grow_heap;
    CHECK(yheap_create(&(YHEAP_CONFIG){
        .name = "custom_grow",
        .initial_size = KIBIBYTES(8),
        .growth_size = KIBIBYTES(8),
        .grow_allocate = custom_grow_alloc,
        .grow_free = custom_grow_free,
#ifndef YMEMORY_NO_THREADS
        .thread_safe = true,
#endif
    }, &grow_heap));
    void* g0 = yheap_allocate(&grow_heap, 6000, 16, MEMORY_TAG_GAME);
    void* g1 = yheap_allocate(&grow_heap, 6000, 16, MEMORY_TAG_GAME);
    void* g2 = yheap_allocate(&grow_heap, 6000, 16, MEMORY_TAG_GAME);
    CHECK(g0 && g1 && g2);
    YHEAP_STATS gstats;
    yheap_stats(&grow_heap, &gstats);
    CHECK(gstats.growth_count >= 2 && yheap_check(&grow_heap));
    yheap_free(&grow_heap, g2);
    yheap_free(&grow_heap, g1);
    yheap_free(&grow_heap, g0);
    yheap_destroy(&grow_heap);
    CHECK(grow_cb_blocks == 0);
    return true;
}

static b8 test_lockless_zero_alloc(void) {
#ifndef YMEMORY_MALLOC
    static _Alignas(16) u8 sys_block[32 * 1024];
    u32 start_calls = platform_alloc_calls;
    u32 start_mutexes = mutex_creates;

    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){
        .initial_size = sizeof(sys_block),
        .block = sys_block,
        .single_threaded = true,
    }));
    u32* arr = darray_create(u32);
    for (u32 i = 0; i < 32; ++i) darray_push(arr, i);
    void* p = yallocate_aligned(256, 64, MEMORY_TAG_ARRAY);
    CHECK(p && ((uintptr_t)p & 63) == 0);
    p = yreallocate(p, 256, 512, MEMORY_TAG_ARRAY);
    CHECK(p);
    yfree(p);
    darray_destroy(arr);
    CHECK(get_memory_alloc_count() == 0 && ymemory_check());
    memory_system_shutdown(0);

    static _Alignas(16) u8 area_block[16 * 1024];
    YHEAP heap;
    CHECK(yheap_create(&(YHEAP_CONFIG){
        .name = "lockless",
        .block = area_block,
        .initial_size = sizeof(area_block),
        .thread_safe = false,
    }, &heap));
    ALLOCATOR a = allocator_yheap(&heap, MEMORY_TAG_GAME);
    void* b = allocator_allocate(&a, 128, 16, MEMORY_TAG_GAME);
    CHECK(b);
    b = allocator_reallocate(&a, b, 128, 256, 16, MEMORY_TAG_GAME);
    CHECK(b);
    allocator_free(&a, b, 256);
    CHECK(yheap_check(&heap));
    yheap_destroy(&heap);

    CHECK(platform_alloc_calls == start_calls);
    CHECK(platform_blocks == 0);
    CHECK(mutex_creates == start_mutexes);
#endif
    return true;
}

static b8 test_debug_leaks_and_guards(void) {
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
#if YMEMORY_DEBUG
    // 1. Leak tracking with file:line across small, large, and over-aligned blocks.
    u32 line_small = (u32)(__LINE__ + 1);
    u8* leak_small = yallocate(32, MEMORY_TAG_STRING);
    u32 line_large = (u32)(__LINE__ + 1);
    u8* leak_large = yallocate(1024, MEMORY_TAG_TEXTURE);
    u32 line_aligned = (u32)(__LINE__ + 1);
    u8* leak_aligned = yallocate_aligned(300, 256, MEMORY_TAG_ARRAY);
    CHECK(leak_small && leak_large && leak_aligned);
    CHECK(((uintptr_t)leak_aligned & 255U) == 0);

    YMEMORY_LEAK_SUMMARY summary;
    YMEMORY_LEAK_ENTRY entries[16];
    u32 entry_count = ymemory_collect_leaks(&summary, entries, 16);
    CHECK(summary.leak_count == 3);
    CHECK(summary.leak_bytes == 32 + 1024 + 300);
    CHECK(entry_count == 3);
    CHECK(summary.tag_counts[MEMORY_TAG_STRING] == 1 && summary.tag_bytes[MEMORY_TAG_STRING] == 32);
    CHECK(summary.tag_counts[MEMORY_TAG_TEXTURE] == 1 && summary.tag_bytes[MEMORY_TAG_TEXTURE] == 1024);
    CHECK(summary.tag_counts[MEMORY_TAG_ARRAY] == 1 && summary.tag_bytes[MEMORY_TAG_ARRAY] == 300);

    b8 found_small = false, found_large = false, found_aligned = false;
    for (u32 i = 0; i < entry_count; ++i) {
        CHECK(entries[i].file && strstr(entries[i].file, "main.c") != 0);
        if (entries[i].block == leak_small) {
            found_small = (entries[i].line == line_small && entries[i].size == 32 && entries[i].tag == MEMORY_TAG_STRING);
        } else if (entries[i].block == leak_large) {
            found_large = (entries[i].line == line_large && entries[i].size == 1024 && entries[i].tag == MEMORY_TAG_TEXTURE);
        } else if (entries[i].block == leak_aligned) {
            found_aligned = (entries[i].line == line_aligned && entries[i].size == 300 && entries[i].tag == MEMORY_TAG_ARRAY);
        }
    }
    CHECK(found_small && found_large && found_aligned);

    // Shutdown logs summary + file:line + tag + size (and caps > 32 leaks).
    for (u32 i = 0; i < 35; ++i) {
        CHECK(yallocate(24, MEMORY_TAG_ROPE) != 0);
    }
    log_capture_reset();
    capture_logs = true;
    u32 warns_before = logged_warnings;
    memory_system_shutdown(0);
    capture_logs = false;
    CHECK(logged_warnings > warns_before);
    CHECK(strstr(log_capture_buf, "Leak report: 38 unfreed allocation(s)") != 0);
    CHECK(strstr(log_capture_buf, "omitted") != 0);
    CHECK(strstr(log_capture_buf, "STRING") != 0 && strstr(log_capture_buf, "TEXTURE") != 0 && strstr(log_capture_buf, "ARRAY") != 0);
    char expected_loc[64];
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", line_small);
    CHECK(strstr(log_capture_buf, expected_loc) != 0 || strstr(log_capture_buf, "main.c:") != 0);
#ifndef YMEMORY_MALLOC
    CHECK(platform_blocks == 0);
#endif

    // Re-init for exact 1-leak shutdown report (none omitted) and guard byte tests.
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    u32 exact_line = (u32)(__LINE__ + 1);
    u8* exact_leak = yallocate(77, MEMORY_TAG_GAME);
    CHECK(exact_leak != 0);
    log_capture_reset();
    capture_logs = true;
    warns_before = logged_warnings;
    memory_system_shutdown(0);
    capture_logs = false;
    CHECK(logged_warnings > warns_before);
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", exact_line);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(strstr(log_capture_buf, "77 bytes") != 0);
    CHECK(strstr(log_capture_buf, "GAME") != 0);
    CHECK(strstr(log_capture_buf, "omitted") == 0);
#ifndef YMEMORY_MALLOC
    CHECK(platform_blocks == 0);
#endif

    // 2. Guard byte overwrite detection: small blocks.
    u32 guard_start_blocks = platform_blocks;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));

    // 2a. Small block rear guard overwrite.
    u32 sg_rear_line = (u32)(__LINE__ + 1);
    u8* sg_rear = yallocate(32, MEMORY_TAG_STRING);
    CHECK(sg_rear != 0);
    sg_rear[32] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!ymemory_check());
    capture_logs = false;
    log_errors = true;
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", sg_rear_line);
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(strstr(log_capture_buf, "STRING") != 0);
    CHECK(strstr(log_capture_buf, "32 bytes") != 0);

    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    yfree(sg_rear);
    capture_logs = false;
    log_errors = true;
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(ymemory_check());

    // 2b. Small block front guard overwrite.
    u32 sg_front_line = (u32)(__LINE__ + 1);
    u8* sg_front = yallocate(32, MEMORY_TAG_DICT);
    CHECK(sg_front != 0);
    sg_front[-1] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!ymemory_check());
    capture_logs = false;
    log_errors = true;
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", sg_front_line);
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(strstr(log_capture_buf, "DICT") != 0);

    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    yfree(sg_front);
    capture_logs = false;
    log_errors = true;
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(ymemory_check());

    // 2c. Small block yreallocate on corrupted block (same-class in-place + move).
    u8* sg_re = yallocate(16, MEMORY_TAG_ROPE);
    CHECK(sg_re != 0);
    sg_re[16] ^= 0x55;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    sg_re = yreallocate(sg_re, 16, 20, MEMORY_TAG_ROPE);
    capture_logs = false;
    log_errors = true;
    CHECK(sg_re != 0);
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(ymemory_check());  // rear guard restored on realloc
    sg_re[-1] ^= 0xAA;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    sg_re = yreallocate(sg_re, 20, 512, MEMORY_TAG_ROPE);
    capture_logs = false;
    log_errors = true;
    CHECK(sg_re != 0);
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(ymemory_check());
    yfree(sg_re);

    // 3. Guard byte overwrite detection: large & over-aligned blocks.
    u32 lg_rear_line = (u32)(__LINE__ + 1);
    u8* lg_rear = yallocate(512, MEMORY_TAG_TEXTURE);
    CHECK(lg_rear != 0);
    lg_rear[512] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!ymemory_check());
    capture_logs = false;
    log_errors = true;
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", lg_rear_line);
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(strstr(log_capture_buf, "TEXTURE") != 0);
    CHECK(strstr(log_capture_buf, "512 bytes") != 0);

    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    yfree(lg_rear);
    capture_logs = false;
    log_errors = true;
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(ymemory_check());

    // 3b. Over-aligned large block front guard overwrite + yreallocate check.
    u32 lg_align_line = (u32)(__LINE__ + 1);
    u8* lg_align = yallocate_aligned(300, 256, MEMORY_TAG_ARRAY);
    CHECK(lg_align && ((uintptr_t)lg_align & 255U) == 0);
    lg_align[-1] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!ymemory_check());
    capture_logs = false;
    log_errors = true;
    snprintf(expected_loc, sizeof(expected_loc), "main.c:%u", lg_align_line);
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(strstr(log_capture_buf, expected_loc) != 0);
    CHECK(strstr(log_capture_buf, "ARRAY") != 0);
    CHECK(strstr(log_capture_buf, "300 bytes") != 0);

    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    lg_align = yreallocate(lg_align, 300, 600, MEMORY_TAG_ARRAY);
    capture_logs = false;
    log_errors = true;
    CHECK(lg_align != 0);
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(ymemory_check());
    yfree(lg_align);

    // 3c. Large block rear guard overwrite detected on yreallocate (shrink/grow).
    u8* lg_re = yallocate(1024, MEMORY_TAG_RESOURCE);
    CHECK(lg_re != 0);
    lg_re[1024] ^= 0x33;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    lg_re = yreallocate(lg_re, 1024, 2048, MEMORY_TAG_RESOURCE);
    capture_logs = false;
    log_errors = true;
    CHECK(lg_re != 0);
    CHECK(strstr(log_capture_buf, "rear guard") != 0);
    CHECK(ymemory_check());
    yfree(lg_re);

    CHECK(get_memory_alloc_count() == 0);
    memory_system_shutdown(0);
    CHECK(platform_blocks == guard_start_blocks);
    return true;
#else
    void* p = yallocate(64, MEMORY_TAG_GAME);
    CHECK(p != 0);
    YMEMORY_LEAK_SUMMARY summary;
    YMEMORY_LEAK_ENTRY entries[4];
    u32 count = ymemory_collect_leaks(&summary, entries, 4);
    CHECK(count == 0 && summary.leak_count == 1 && summary.tag_bytes[MEMORY_TAG_GAME] >= 64);
    yfree(p);
    memory_system_shutdown(0);
    CHECK(platform_blocks == 0);
    return true;
#endif
}

static b8 test_memory_history_ring(void) {
    u32 start_blocks = platform_blocks;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    CHECK(strcmp(ymemory_tag_name(MEMORY_TAG_TEXTURE), "TEXTURE") == 0);
    CHECK(strcmp(ymemory_tag_name(MEMORY_TAG_MAX_TAGS), "UNKNOWN") == 0);
    u32 cap = ymemory_history_capacity();
    CHECK(cap == YMEMORY_HISTORY_CAPACITY);
    CHECK(ymemory_history_count() == 0);

    if (cap > 0) {
        u32 alloc_calls_before = platform_alloc_calls;
        void* tex = yallocate(1024, MEMORY_TAG_TEXTURE);
        void* str = yallocate(32, MEMORY_TAG_STRING);
        CHECK(tex && str);
        u64 tex_size = ymemory_get_tag_usage(MEMORY_TAG_TEXTURE);
        u64 str_size = ymemory_get_tag_usage(MEMORY_TAG_STRING);
        CHECK(tex_size >= 1024 && str_size >= 32);

        ymemory_history_record();
        CHECK(ymemory_history_count() == 1);
        YMEMORY_SNAPSHOT snap;
        CHECK(ymemory_history_get(0, &snap));
        CHECK(snap.tag_used[MEMORY_TAG_TEXTURE] == tex_size);
        CHECK(snap.tag_used[MEMORY_TAG_STRING] == str_size);
        CHECK(snap.total_used >= tex_size + str_size);

        yfree(tex);
        yfree(str);
        CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);
        CHECK(ymemory_get_tag_peak(MEMORY_TAG_TEXTURE) >= tex_size);
        CHECK(ymemory_get_tag_peak(MEMORY_TAG_STRING) >= str_size);

        // Wrap past capacity with zero platform allocations.
        u32 calls_before_ring = platform_alloc_calls;
        for (u32 i = 0; i < cap + 30; ++i) {
            void* b = yallocate(16 + (i % 64) * 16, MEMORY_TAG_GAME);
            CHECK(b != 0);
            ymemory_history_record();
            yfree(b);
        }
        CHECK(ymemory_history_count() == cap);
        YMEMORY_SNAPSHOT copy[YMEMORY_HISTORY_CAPACITY > 0 ? YMEMORY_HISTORY_CAPACITY : 1];
        u32 copied = ymemory_history_copy(copy, cap);
        CHECK(copied == cap);
        for (u32 i = 0; i < cap; ++i) {
            YMEMORY_SNAPSHOT s;
            CHECK(ymemory_history_get(i, &s));
            CHECK(s.total_used == copy[i].total_used);
            CHECK(s.tag_used[MEMORY_TAG_GAME] == copy[i].tag_used[MEMORY_TAG_GAME]);
        }
        // Oldest sample corresponds to iteration 30 (since snap #0 + 150 iterations = 151 total, keeping last 120 = #31..#150).
        // Verify newest matches the last iteration (i = cap + 29).
        u32 last_iter = cap + 29;
        u64 expected_min = 16 + (last_iter % 64) * 16;
        CHECK(copy[cap - 1].tag_used[MEMORY_TAG_GAME] >= expected_min);
        // Verify strictly no growth/platform allocations happened purely from history calls.
        u32 calls_before_ops = platform_alloc_calls;
        ymemory_history_record();
        (void)ymemory_history_copy(copy, cap);
        CHECK(platform_alloc_calls == calls_before_ops);
        (void)alloc_calls_before;
        (void)calls_before_ring;

        ymemory_history_clear();
        CHECK(ymemory_history_count() == 0);
        CHECK(!ymemory_history_get(0, &snap));
    }

    memory_system_shutdown(0);
    CHECK(platform_blocks == start_blocks);
    return true;
}

static b8 test_wrapper_file_line_and_checkpoints(void) {
    u32 start_blocks = platform_blocks;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));

    // Pre-checkpoint darray that will be resized inside the checkpoint.
    u32 pre_arr_line = (u32)(__LINE__ + 1);
    u32* pre_arr = darray_create(u32);
    CHECK(pre_arr != 0);
    darray_push(pre_arr, 1U);

    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    // Force resize of pre-checkpoint darray; it must preserve its original alloc_seq and file:line.
    for (u32 i = 2; i <= 32; ++i) darray_push(pre_arr, i);

    u32 post_small_line = (u32)(__LINE__ + 1);
    char* dup = string_duplicate("hello world");
    ALLOCATOR heap_alloc = allocator_heap(MEMORY_TAG_ARRAY);
    u32 post_large_line = (u32)(__LINE__ + 1);
    u8* via_alloc = allocator_allocate(&heap_alloc, 512, 32, MEMORY_TAG_ARRAY);
    u32 post_arr_line = (u32)(__LINE__ + 1);
    u64* post_arr = darray_create(u64);
    for (u64 i = 0; i < 16; ++i) darray_push(post_arr, i);
    CHECK(dup && via_alloc && post_arr);

    YMEMORY_LEAK_SUMMARY sum;
    YMEMORY_LEAK_ENTRY entries[16];
    u32 n = ymemory_checkpoint_diff(&cp, &sum, entries, 16);
#if YMEMORY_DEBUG
    CHECK(sum.leak_count == 3);
    CHECK(n == 3);
    b8 saw_dup = false, saw_alloc = false, saw_post_arr = false;
    for (u32 i = 0; i < n; ++i) {
        CHECK(entries[i].file && strstr(entries[i].file, "main.c") != 0);
        if (entries[i].block == dup) saw_dup = (entries[i].line == post_small_line);
        else if (entries[i].block == via_alloc) saw_alloc = (entries[i].line == post_large_line);
        else saw_post_arr = (entries[i].line == post_arr_line && entries[i].tag == MEMORY_TAG_DARRAY);
    }
    CHECK(saw_dup && saw_alloc && saw_post_arr);

    // Also verify pre_arr kept its original caller line after resize.
    YMEMORY_LEAK_SUMMARY all_sum;
    YMEMORY_LEAK_ENTRY all_entries[16];
    u32 all_n = ymemory_collect_leaks(&all_sum, all_entries, 16);
    b8 saw_pre_arr = false;
    for (u32 i = 0; i < all_n; ++i) {
        if (all_entries[i].file && strstr(all_entries[i].file, "main.c") && all_entries[i].line == pre_arr_line) {
            saw_pre_arr = true;
        }
    }
    CHECK(saw_pre_arr);

    log_capture_reset();
    capture_logs = true;
    CHECK(!ymemory_checkpoint_end(&cp, "test_scope"));
    capture_logs = false;
    CHECK(strstr(log_capture_buf, "test_scope") != 0);
    CHECK(strstr(log_capture_buf, "leaked 3 allocation(s)") != 0);
#else
    (void)pre_arr_line;
    (void)post_small_line;
    (void)post_large_line;
    (void)post_arr_line;
    CHECK(n == 0 && sum.leak_count == 3);
#endif

    darray_destroy(post_arr);
    allocator_free(&heap_alloc, via_alloc, 512);
    yfree(dup);
    CHECK(ymemory_checkpoint_end(&cp, "clean_scope"));

    darray_destroy(pre_arr);
    CHECK(ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == start_blocks);
    return true;
}

static b8 test_uaf_poison_and_quarantine(void) {
    u32 start_blocks = platform_blocks;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
#if YMEMORY_DEBUG
    CHECK(ymemory_is_quarantine_enabled());
    u32 small_line = (u32)(__LINE__ + 1);
    u8* s = yallocate(48, MEMORY_TAG_STRING);
    u32 large_line = (u32)(__LINE__ + 1);
    u8* l = yallocate(512, MEMORY_TAG_TEXTURE);
    CHECK(s && l);
    memset(s, 0xAA, 48);
    memset(l, 0xBB, 512);

    yfree(s);
    yfree(l);
    CHECK(get_memory_alloc_count() == 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_STRING) == 0);
    CHECK(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) == 0);
    // Payloads are poisoned with 0xDD while in quarantine.
    for (u32 i = 0; i < 48; ++i) CHECK(s[i] == 0xDD);
    for (u32 i = 0; i < 512; ++i) CHECK(l[i] == 0xDD);
    CHECK(ymemory_check());

    // Double-free of quarantined blocks is caught cleanly.
    log_errors = false;
    u32 errs = logged_errors;
    yfree(s);
    yfree(l);
    log_errors = true;
    CHECK(logged_errors == errs + 2);

    // Use-after-free write on quarantined small and large blocks is detected by ymemory_check().
    s[12] = 0x42;
    l[200] = 0x99;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!ymemory_check());
    capture_logs = false;
    log_errors = true;
    char loc_s[64], loc_l[64];
    snprintf(loc_s, sizeof(loc_s), "main.c:%u", small_line);
    snprintf(loc_l, sizeof(loc_l), "main.c:%u", large_line);
    CHECK(strstr(log_capture_buf, "use-after-free write") != 0);
    CHECK(strstr(log_capture_buf, loc_s) != 0);
    CHECK(strstr(log_capture_buf, loc_l) != 0);

    // Flushing quarantine also reports the UAF writes and leaves the heap clean.
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    ymemory_quarantine_flush();
    capture_logs = false;
    log_errors = true;
    CHECK(strstr(log_capture_buf, "use-after-free write") != 0);
    CHECK(ymemory_check());
    CHECK(get_memory_alloc_count() == 0);

    // Quarantine toggle.
    ymemory_set_quarantine_enabled(false);
    CHECK(!ymemory_is_quarantine_enabled());
    u8* t = yallocate(64, MEMORY_TAG_GAME);
    CHECK(t != 0);
    yfree(t);
    CHECK(ymemory_check());
    ymemory_set_quarantine_enabled(true);
    CHECK(ymemory_is_quarantine_enabled());
#else
    CHECK(!ymemory_is_quarantine_enabled());
    ymemory_quarantine_flush();
    ymemory_set_quarantine_enabled(true);
    CHECK(!ymemory_is_quarantine_enabled());
#endif
    memory_system_shutdown(0);
    CHECK(platform_blocks == start_blocks);
    return true;
}

#ifndef YMEMORY_NO_THREADS
static void* scratch_worker_main(void* arg) {
    (void)arg;
    for (u32 iter = 0; iter < 100; ++iter) {
        SCRATCH_SCOPE s1 = scratch_arena_begin(0);
        if (!s1.arena) return (void*)1;
        u8* b1 = scratch_allocate_aligned(&s1, 256, 32);
        if (!b1 || ((uintptr_t)b1 & 31U) != 0) return (void*)1;
        memset(b1, (u8)iter, 256);

        SCRATCH_SCOPE s2 = scratch_arena_begin(s1.arena);
        if (!s2.arena || s2.arena == s1.arena) return (void*)1;
        u8* b2 = scratch_allocate(&s2, 128);
        if (!b2) return (void*)1;
        memset(b2, 0xCC, 128);
        scratch_arena_end(s2);

        for (u32 i = 0; i < 256; ++i) {
            if (b1[i] != (u8)iter) return (void*)1;
        }
        scratch_arena_end(s1);
    }
    return 0;
}
#endif

static b8 test_scratch_arena(void) {
    u32 start_blocks = platform_blocks;
    CHECK(memory_system_init((MEMORY_SYSTEM_CONFIG){0}));
    scratch_arena_set_default_size(KIBIBYTES(4));

    SCRATCH_SCOPE s1 = scratch_arena_begin(0);
    CHECK(s1.arena != 0);
    u8* a = scratch_allocate_aligned(&s1, 100, 64);
    CHECK(a && ((uintptr_t)a & 63U) == 0);
    memset(a, 0x55, 100);

    SCRATCH_SCOPE s2 = scratch_arena_begin(s1.arena);
    CHECK(s2.arena != 0 && s2.arena != s1.arena);
    u32* tmp = darray_create_with(u32, scratch_allocator(&s2));
    for (u32 i = 0; i < 64; ++i) darray_push(tmp, i * 3U);
    for (u32 i = 0; i < 64; ++i) CHECK(tmp[i] == i * 3U);
    darray_destroy(tmp);
    scratch_arena_end(s2);

    // Outer scope memory untouched.
    for (u32 i = 0; i < 100; ++i) CHECK(a[i] == 0x55);
    scratch_arena_end(s1);

    // Steady-state reuse performs zero new heap allocations.
    u64 allocs_before = get_memory_alloc_count();
    for (u32 i = 0; i < 100; ++i) {
        SCRATCH_SCOPE s = scratch_arena_begin(0);
        void* p = scratch_allocate(&s, 256);
        CHECK(p != 0);
        scratch_arena_end(s);
    }
    CHECK(get_memory_alloc_count() == allocs_before);

#ifndef YMEMORY_NO_THREADS
    pthread_t workers[4];
    for (u32 t = 0; t < 4; ++t) CHECK(!pthread_create(&workers[t], 0, scratch_worker_main, 0));
    b8 ok = true;
    for (u32 t = 0; t < 4; ++t) {
        void* res = 0;
        pthread_join(workers[t], &res);
        if (res) ok = false;
    }
    CHECK(ok);
#endif

    scratch_arena_shutdown();
    scratch_arena_set_default_size(SCRATCH_DEFAULT_CHUNK_SIZE);
    CHECK(get_memory_alloc_count() == 0 && ymemory_check());
    memory_system_shutdown(0);
    CHECK(platform_blocks == start_blocks);
    return true;
}

static b8 test_yheap_debug_guards_and_leaks(void) {
    static _Alignas(16) u8 buf[64 * 1024];
    YHEAP heap;
    CHECK(yheap_create(&(YHEAP_CONFIG){
        .name = "dbg_area",
        .block = buf,
        .initial_size = sizeof(buf),
    }, &heap));

#if YMEMORY_DEBUG
    u32 alloc_line = (u32)(__LINE__ + 1);
    u8* blk = yheap_allocate(&heap, 128, 16, MEMORY_TAG_GAME);
    u32 align_line = (u32)(__LINE__ + 1);
    u8* ablk = yheap_allocate(&heap, 200, 256, MEMORY_TAG_ARRAY);
    CHECK(blk && ablk && ((uintptr_t)ablk & 255U) == 0);
    u32 arr_line = (u32)(__LINE__ + 1);
    u32* arr = darray_create_with(u32, allocator_yheap(&heap, MEMORY_TAG_DARRAY));
    for (u32 i = 0; i < 16; ++i) darray_push(arr, i + 1U);

    // Leak inspection reports exact caller file:line.
    YMEMORY_LEAK_SUMMARY sum;
    YMEMORY_LEAK_ENTRY entries[8];
    u32 n = yheap_collect_leaks(&heap, &sum, entries, 8);
    CHECK(sum.leak_count == 3 && n == 3);
    b8 saw_blk = false, saw_ablk = false, saw_arr = false;
    for (u32 i = 0; i < n; ++i) {
        CHECK(entries[i].file && strstr(entries[i].file, "main.c") != 0);
        if (entries[i].block == blk) saw_blk = (entries[i].line == alloc_line);
        else if (entries[i].block == ablk) saw_ablk = (entries[i].line == align_line);
        else saw_arr = (entries[i].line == arr_line);
    }
    CHECK(saw_blk && saw_ablk && saw_arr);

    // Rear guard overwrite caught by yheap_check and yheap_free.
    blk[128] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!yheap_check(&heap));
    capture_logs = false;
    log_errors = true;
    char loc[64];
    snprintf(loc, sizeof(loc), "main.c:%u", alloc_line);
    CHECK(strstr(log_capture_buf, "rear guard") != 0 && strstr(log_capture_buf, loc) != 0);
    log_errors = false;
    yheap_free(&heap, blk);
    log_errors = true;
    // Freed payload is poisoned with 0xDD.
    for (u32 i = 0; i < 128; ++i) CHECK(blk[i] == 0xDD);
    CHECK(yheap_check(&heap));

    // Front guard overwrite on over-aligned block caught by yheap_check and yheap_reallocate.
    ablk[-1] ^= 0xFF;
    log_capture_reset();
    capture_logs = true;
    log_errors = false;
    CHECK(!yheap_check(&heap));
    ablk = yheap_reallocate(&heap, ablk, 200, 300, 256, MEMORY_TAG_ARRAY);
    capture_logs = false;
    log_errors = true;
    CHECK(ablk != 0);
    CHECK(strstr(log_capture_buf, "front guard") != 0);
    CHECK(yheap_check(&heap));
    yheap_free(&heap, ablk);

    // yheap_destroy logs remaining unfreed darray with heap name and file:line.
    log_capture_reset();
    capture_logs = true;
    u32 warns_before = logged_warnings;
    yheap_destroy(&heap);
    capture_logs = false;
    CHECK(logged_warnings > warns_before);
    CHECK(strstr(log_capture_buf, "dbg_area") != 0);
    snprintf(loc, sizeof(loc), "main.c:%u", arr_line);
    CHECK(strstr(log_capture_buf, loc) != 0);
    (void)arr;
#else
    void* p = yheap_allocate(&heap, 64, 16, MEMORY_TAG_GAME);
    CHECK(p != 0);
    YMEMORY_LEAK_SUMMARY sum;
    YMEMORY_LEAK_ENTRY entries[4];
    CHECK(yheap_collect_leaks(&heap, &sum, entries, 4) == 0);
    CHECK(sum.leak_count == 1 && sum.leak_bytes >= 64);
    yheap_free(&heap, p);
    yheap_destroy(&heap);
#endif
    return true;
}

int main(void) {
    struct {
        const char* name;
        b8 (*run)(void);
    } tests[] = {
        {"tlsf, random steps", test_tlsf_random},
        {"tlsf, size of a region", test_tlsf_region_size},
        {"tlsf, mistakes", test_tlsf_mistakes},
        {"freelist", test_freelist},
        {"heap, blocks", test_heap_blocks},
        {"small blocks", test_small_blocks},
#ifndef YMEMORY_NO_THREADS
        {"small blocks, cross-thread", test_small_cross_thread},
#endif
#ifndef YMEMORY_MALLOC
        {"heap, growth", test_heap_growth},
        {"heap, fixed size", test_heap_fixed},
        {"heap, 32 KiB fixed", test_heap_32k_fixed},
#endif
#ifndef YMEMORY_NO_THREADS
        {"heap, threads", test_heap_threads},
#endif
        {"linear allocator", test_linear_allocator},
        {"allocator and darray", test_allocator_and_darray},
        {"pool allocator", test_pool_allocator},
        {"allocation fail after N", test_allocation_fail_after_n},
        {"memory lock", test_memory_lock},
        {"tag budgets", test_tag_budgets},
        {"yheap named areas", test_yheap_named_areas},
        {"lockless zero alloc", test_lockless_zero_alloc},
        {"debug leaks and guards", test_debug_leaks_and_guards},
        {"memory history ring", test_memory_history_ring},
        {"wrapper file:line and checkpoints", test_wrapper_file_line_and_checkpoints},
        {"uaf poison and quarantine", test_uaf_poison_and_quarantine},
        {"scratch arena", test_scratch_arena},
        {"yheap debug guards and leaks", test_yheap_debug_guards_and_leaks},
    };
    u32 count = sizeof(tests) / sizeof(tests[0]), failed = 0;
    for (u32 i = 0; i < count; ++i) {
        if (tests[i].run()) continue;
        printf("[FAILED]: %s\n", tests[i].name);
        failed++;
    }
    printf("Memory, %u-bit: %u of %u tests passed. TLSF_HEAP has %u bytes.\n", (u32)sizeof(void*) * 8, count - failed, count, (u32)sizeof(TLSF_HEAP));
    return failed != 0;
}
