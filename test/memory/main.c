// Tests of the heap, its growth and the freelist, without the engine: zig build test-memory.
#include "platform.h"

#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "memory/allocator.h"
#include "memory/freelist.h"
#include "memory/linear_allocator.h"
#include "memory/pool_allocator.h"
#include "memory/tlsf.h"

#include <pthread.h>
#include <stdatomic.h>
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
    CHECK(freelist_free_block(&list, 1000, 1000));
    CHECK(freelist_allocate_block(&list, 1 << 20, &offset) && offset == 0);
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
        {"small blocks, cross-thread", test_small_cross_thread},
#ifndef YMEMORY_MALLOC
        {"heap, growth", test_heap_growth},
        {"heap, fixed size", test_heap_fixed},
#endif
        {"heap, threads", test_heap_threads},
        {"linear allocator", test_linear_allocator},
        {"allocator and darray", test_allocator_and_darray},
        {"pool allocator", test_pool_allocator},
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
