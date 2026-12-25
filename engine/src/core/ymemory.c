#include "ymemory.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "core/ymutex.h"
#include "core/asserts.h"
#include "platform/platform.h"
#include "memory/tlsf.h"

#if !defined(YMEMORY_MALLOC) && !defined(YMEMORY_NO_SMALL_BLOCKS) && !defined(YPLATFORM_NONE)
#define YMEMORY_USE_SMALL_BLOCKS 1
#include "memory/small_blocks.h"
STATIC_ASSERT(MEMORY_TAG_MAX_TAGS <= SMALL_MAX_TAGS, "SMALL_MAX_TAGS must hold all memory tags.");
#endif

// TODO: Custom string lib
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>

// The heap is TLSF in one or more regions. When none has room, it asks the platform for another one, and gives it back
// once it is empty. With YMEMORY_MALLOC (zig build -Dmalloc) every block comes from malloc instead, so that tools like
// Valgrind see each of them.
//
// Nothing is logged while the lock is held: whoever writes the line may allocate.

static const char* memory_tag_strings[MEMORY_TAG_MAX_TAGS] = {
    "UNKNOWN    ",
    "ARRAY      ",
    "LINEAR_ALLC",
    "DARRAY     ",
    "DICT       ",
    "RING_QUEUE ",
    "BST        ",
    "STRING     ",
    "ROPE       ",
    "ENGINE     ",
    "JOB        ",
    "TEXTURE    ",
    "MAT_INST   ",
    "RENDERER   ",
    "GAME       ",
    "TRANSFORM  ",
    "ENTITY     ",
    "ENTITY_NODE",
    "SCENE      ",
    "RESOURCE   ",
    "VULKAN     ",
    "VULKAN_EXT ",
    "WEBGPU     ",
    "GPU_LOCAL  ",
    "SYSTEM_FONT",
    "KEYMAP     ",
    "HASHTABLE  ",
    "UI         ",
    "POOL       "};

// Growing by a quarter each time gets to 64 GiB with far fewer.
#ifndef MEMORY_MAX_REGIONS
#define MEMORY_MAX_REGIONS 256
#endif

typedef struct MEMORY_REGION {
    u8* start;
    u64 size;
    b8 is_from_platform;
    b8 is_kept;  // the first one stays, also when it is empty
} MEMORY_REGION;

typedef struct MEMORY_SYSTEM_STATE {
    MEMORY_SYSTEM_CONFIG config;
    MEMORY_HEAP_STATS heap_stats;
    u64 alloc_count;
    u64 tagged_allocations[MEMORY_TAG_MAX_TAGS];
    u64 new_tagged_allocations[MEMORY_TAG_MAX_TAGS];
    u64 new_tagged_deallocations[MEMORY_TAG_MAX_TAGS];
    YMUTEX mutex;
    MEMORY_REGION regions[MEMORY_MAX_REGIONS];  // by address
    TLSF_HEAP heap;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    b8 small_enabled;
    SMALL_BLOCKS small;
#endif
} MEMORY_SYSTEM_STATE;

static MEMORY_SYSTEM_STATE state;
static b8 is_running;

#define MEMORY_MAX_EARLY_BLOCKS 64
static void* early_blocks[MEMORY_MAX_EARLY_BLOCKS];
static _Atomic u32 early_block_count;

static b8 early_block_remove(void* block) {
    u32 count = atomic_load_explicit(&early_block_count, memory_order_relaxed);
    for (u32 i = 0; i < count; ++i) {
        if (early_blocks[i] == block) {
            early_blocks[i] = early_blocks[--count];
            atomic_store_explicit(&early_block_count, count, memory_order_relaxed);
            return true;
        }
    }
    return false;
}

#ifndef YMEMORY_MALLOC

// The first region that starts behind the address.
static u32 region_after(const void* address) {
    u32 low = 0, high = state.heap_stats.region_count;
    while (low < high) {
        u32 middle = (low + high) / 2;
        if (state.regions[middle].start <= (const u8*)address) low = middle + 1;
        else high = middle;
    }
    return low;
}

static MEMORY_REGION* region_of(const void* address) {
    u32 index = region_after(address);
    if (!index) return 0;
    MEMORY_REGION* region = &state.regions[index - 1];
    return (u64)((const u8*)address - region->start) < region->size ? region : 0;
}

static b8 region_add(void* memory, u64 size, b8 is_from_platform, b8 is_kept) {
    MEMORY_HEAP_STATS* stats = &state.heap_stats;
    if (stats->region_count == MEMORY_MAX_REGIONS || !tlsf_add_region(&state.heap, memory, size)) return false;
    u32 index = region_after(memory);
    memmove(&state.regions[index + 1], &state.regions[index], sizeof(MEMORY_REGION) * (stats->region_count - index));
    state.regions[index] = (MEMORY_REGION){.start = memory, .size = size, .is_from_platform = is_from_platform, .is_kept = is_kept};
    stats->region_count++;
    stats->reserved += size;
    if (stats->reserved > stats->reserved_peak) stats->reserved_peak = stats->reserved;
    return true;
}

static void region_release(MEMORY_REGION* region) {
    MEMORY_REGION released = *region;
    MEMORY_HEAP_STATS* stats = &state.heap_stats;
    if (!tlsf_remove_region(&state.heap, released.start)) return;
    u32 index = (u32)(region - state.regions);
    stats->region_count--;
    stats->reserved -= released.size;
    memmove(region, region + 1, sizeof(MEMORY_REGION) * (stats->region_count - index));
    platform_free(released.start, false);
}

static b8 grow(u64 size, u64 alignment) {
    u64 needed = tlsf_region_size_for(size, alignment);
    if (!needed) return false;
    u64 reserved = state.heap_stats.reserved;
    u64 wanted = state.config.growth_size > reserved / 4 ? state.config.growth_size : reserved / 4;
    if (wanted < needed) wanted = needed;
    if (state.config.max_size) {
        u64 left = state.config.max_size > reserved ? state.config.max_size - reserved : 0;
        if (needed > left) return false;
        if (wanted > left) wanted = left;
    }
    void* memory = platform_allocate(wanted, false);
    if (!memory && wanted > needed) {
        wanted = needed;
        memory = platform_allocate(wanted, false);
    }
    if (!memory) return false;
    if (!region_add(memory, wanted, true, false)) {
        platform_free(memory, false);
        return false;
    }
    state.heap_stats.growth_count++;
    return true;
}

static void* heap_allocate(u64 size, u64 alignment, u8 tag, u64* out_size) {
    void* block = tlsf_allocate(&state.heap, size, alignment, tag);
    if (!block && grow(size, alignment)) block = tlsf_allocate(&state.heap, size, alignment, tag);
    if (block) *out_size = tlsf_block_size(block);
    return block;
}

static b8 heap_resize(void* block, u64 size, u64* out_old_size, u64* out_new_size) {
    if (!region_of(block)) return false;
    *out_old_size = tlsf_block_size(block);
    if (!tlsf_resize_in_place(&state.heap, block, size)) return false;
    *out_new_size = tlsf_block_size(block);
    return true;
}

// One empty region of the usual size is kept, so that a block that comes and goes doesn't ask the platform each time.
static void region_emptied(MEMORY_REGION* region) {
    if (region->is_kept) return;
    b8 is_usual = region->size <= state.config.growth_size || region->size <= state.heap_stats.reserved / 4;
    for (u32 i = 0; i < state.heap_stats.region_count && is_usual; ++i) {
        MEMORY_REGION* other = &state.regions[i];
        if (other != region && !other->is_kept && tlsf_region_is_empty(other->start)) is_usual = false;
    }
    if (!is_usual) region_release(region);
}

typedef enum HEAP_FREE { HEAP_FREE_OK, HEAP_FREE_NOT_OURS, HEAP_FREE_TWICE } HEAP_FREE;

static HEAP_FREE heap_free(void* block, u64* out_size, u8* out_tag) {
    MEMORY_REGION* region = region_of(block);
    if (!region) return HEAP_FREE_NOT_OURS;
    TLSF_FREE_RESULT result;
    if (!tlsf_free(&state.heap, block, &result)) return HEAP_FREE_TWICE;
    *out_size = result.size;
    *out_tag = result.tag;
    if (result.empty_region) region_emptied(region);
    return HEAP_FREE_OK;
}

static b8 heap_block_info(void* block, u64* out_size, u8* out_tag) {
    if (!region_of(block)) return false;
    *out_size = tlsf_block_size(block);
    *out_tag = tlsf_block_tag(block);
    return true;
}

static b8 heap_start(void) {
    tlsf_create(&state.heap);
    b8 is_own = !state.config.block;
    void* memory = is_own ? platform_allocate(state.config.initial_size, false) : state.config.block;
    if (!memory) return false;
    if (region_add(memory, state.config.initial_size, is_own, true)) return true;
    if (is_own) platform_free(memory, false);
    return false;
}

static void heap_stop(void) {
    for (u32 i = 0; i < state.heap_stats.region_count; ++i) {
        if (state.regions[i].is_from_platform) platform_free(state.regions[i].start, false);
    }
}

#ifdef YMEMORY_USE_SMALL_BLOCKS
static void* small_slab_alloc(void* user, u64 size, u64 alignment, u64* out_block_size) {
    (void)user;
    void* block = tlsf_allocate(&state.heap, size, alignment, MEMORY_TAG_UNKNOWN);
    if (!block && grow(size, alignment)) block = tlsf_allocate(&state.heap, size, alignment, MEMORY_TAG_UNKNOWN);
    if (block) *out_block_size = tlsf_block_size(block);
    return block;
}

static void small_slab_free(void* user, void* slab) {
    (void)user;
    MEMORY_REGION* region = region_of(slab);
    if (!region) return;
    TLSF_FREE_RESULT result;
    if (tlsf_free(&state.heap, slab, &result) && result.empty_region) {
        region_emptied(region);
    }
}

static void small_on_commit(void* user) {
    (void)user;
    // Use committed base_used without scanning other threads' cache lines on the slow path.
    u64 small_base = state.small.base_used > 0 ? (u64)state.small.base_used : 0;
    u64 total_used = state.heap_stats.used + small_base;
    if (total_used > state.heap_stats.used_peak) state.heap_stats.used_peak = total_used;
}
#endif

#else  // YMEMORY_MALLOC

typedef struct MALLOC_HEADER {
    void* start;
    u64 size;
    u64 tag;
    u64 mark;  // is_ours or was freed
} MALLOC_HEADER;

#define MALLOC_MARK 0x59574D4141ULL

static void* heap_allocate(u64 size, u64 alignment, u8 tag, u64* out_size) {
    if (alignment < 16) alignment = 16;
    void* start = platform_allocate(size + sizeof(MALLOC_HEADER) + alignment, false);
    if (!start) return 0;
    uintptr_t block = ((uintptr_t)start + sizeof(MALLOC_HEADER) + (uintptr_t)alignment - 1) & ~((uintptr_t)alignment - 1);
    ((MALLOC_HEADER*)block)[-1] = (MALLOC_HEADER){.start = start, .size = size, .tag = tag, .mark = MALLOC_MARK};
    *out_size = size;
    return (void*)block;
}

static b8 heap_resize(void* block, u64 size, u64* out_old_size, u64* out_new_size) {
    return false;  // always moves, so that nobody relies on staying
}

typedef enum HEAP_FREE { HEAP_FREE_OK, HEAP_FREE_NOT_OURS, HEAP_FREE_TWICE } HEAP_FREE;

static HEAP_FREE heap_free(void* block, u64* out_size, u8* out_tag) {
    if ((uintptr_t)block & 15U) return HEAP_FREE_NOT_OURS;
    MALLOC_HEADER* header = (MALLOC_HEADER*)block - 1;
    if (header->mark != MALLOC_MARK) return HEAP_FREE_NOT_OURS;
    *out_size = header->size;
    *out_tag = (u8)header->tag;
    header->mark = 0;
    platform_free(header->start, false);
    return HEAP_FREE_OK;
}

static b8 heap_block_info(void* block, u64* out_size, u8* out_tag) {
    if ((uintptr_t)block & 15U) return false;
    MALLOC_HEADER* header = (MALLOC_HEADER*)block - 1;
    *out_size = header->size;
    *out_tag = (u8)header->tag;
    return header->mark == MALLOC_MARK;
}

static b8 heap_start(void) {
    return true;
}

static void heap_stop(void) {
}

#endif

b8 memory_system_init(MEMORY_SYSTEM_CONFIG config) {
    if (is_running) {
        PRINT_ERROR("memory_system_init called more than once.");
        return false;
    }
    if (config.block && !config.initial_size) {
        PRINT_ERROR("memory_system_init needs the size of the block in initial_size.");
        return false;
    }
    if (!config.initial_size) config.initial_size = MEMORY_DEFAULT_INITIAL_SIZE;
    if (config.block && !config.max_size) config.max_size = config.initial_size;
    if (config.max_size && config.initial_size > config.max_size) config.initial_size = config.max_size;
    if (!config.growth_size) config.growth_size = MEMORY_DEFAULT_GROWTH_SIZE;
    memset(&state, 0, sizeof(state));
    state.config = config;
    if (!ymutex_create(&state.mutex)) {
        PRINT_ERROR("Unable to create allocation mutex!");
        return false;
    }
    if (!heap_start()) {
        PRINT_ERROR("Memory system allocation failed and the system cannot continue.");
        ymutex_destroy(&state.mutex);
        return false;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    state.small_enabled = !config.max_size || config.max_size >= MEBIBYTES(1);
    if (state.small_enabled) {
        small_blocks_init(&state.small, &state.mutex, small_slab_alloc, small_slab_free, small_on_commit, 0);
    }
#endif
    is_running = true;
    PRINT_DEBUG("Memory system starts with %llu bytes.", config.initial_size);
    return true;
}

void memory_system_shutdown(void* unused) {
    if (!is_running) return;
    is_running = false;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        small_blocks_shutdown(&state.small);
    }
#endif
    ymutex_destroy(&state.mutex);
    heap_stop();
}

static b8 lock(void) {
    if (ymutex_lock(&state.mutex)) return true;
    PRINT_ERROR("Error obtaining the lock of the memory system.");
    return false;
}

// These two only with the lock.
static void count_allocated(u64 size, u8 tag) {
    state.tagged_allocations[tag] += size;
    state.new_tagged_allocations[tag] += size;
    state.alloc_count++;
}

static void count_freed(u64 size, u8 tag) {
    state.tagged_allocations[tag] -= size;
    state.new_tagged_deallocations[tag] += size;
    state.alloc_count--;
}

static void count_used(u64 more, u64 less) {
    MEMORY_HEAP_STATS* stats = &state.heap_stats;
    stats->used += more - less;
    if (stats->used > stats->used_peak) stats->used_peak = stats->used;
}

void* yallocate(u64 size, E_MEMORY_TAG tag) {
    return yallocate_aligned(size, 1, tag);
}

// Not cleared.
static void* allocate(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    YASSERT_MSG(size, "yallocate_aligned requires a nonzero size.");
    YASSERT_MSG(alignment && !(alignment & (alignment - 1)), "The alignment has to be a power of two.");
    YASSERT_MSG((u32)tag < MEMORY_TAG_MAX_TAGS, "Unknown memory tag.");
    if (tag == MEMORY_TAG_UNKNOWN) {
        PRINT_WARNING("yallocate_aligned called using MEMORY_TAG_UNKNOWN. Re-class this allocation.");
    }
    if (!is_running) {
        // Before the system is up, and only as aligned as the platform's memory is.
        void* block = platform_allocate(size, false);
        u32 count = atomic_load_explicit(&early_block_count, memory_order_relaxed);
        if (block && count < MEMORY_MAX_EARLY_BLOCKS) {
            early_blocks[count] = block;
            atomic_store_explicit(&early_block_count, count + 1U, memory_order_relaxed);
        }
        return block;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled && size <= SMALL_MAX_SIZE && alignment <= TLSF_ALIGNMENT) {
        void* small = small_blocks_allocate(&state.small, size, (u8)tag);
        if (small) return small;
    }
#endif
    if (!lock()) return 0;
    u64 block_size = 0;
    void* block = heap_allocate(size, alignment, (u8)tag, &block_size);
    u32 failed = 0;
    if (block) {
        count_allocated(block_size, (u8)tag);
        count_used(block_size, 0);
        state.heap_stats.total_allocations++;
    } else {
        failed = ++state.heap_stats.failed_count;
    }
    ymutex_unlock(&state.mutex);
    // The 1st, 2nd, 4th, 8th... time: it may be asked for again every frame.
    if (failed && !(failed & (failed - 1))) {
        PRINT_ERROR("No memory for %llu bytes (tag %u, %u times so far).", size, (u32)tag, failed);
    }
    return block;
}

void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    void* block = allocate(size, alignment, tag);
    if (block) memset(block, 0, (size_t)size);
    return block;
}

void* yreallocate(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag) {
    return yreallocate_aligned(block, old_size, new_size, 1, tag);
}

void* yreallocate_aligned(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag) {
    if (!block) return yallocate_aligned(new_size, alignment, tag);
    YASSERT_MSG(new_size, "yreallocate_aligned requires a nonzero size.");
    YASSERT_MSG(alignment && !(alignment & (alignment - 1)), "The alignment has to be a power of two.");
    YASSERT_MSG((u32)tag < MEMORY_TAG_MAX_TAGS, "Unknown memory tag.");
    void* new_block = 0;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (is_running && state.small_enabled) {
        u64 old_block_size = 0;
        u8 old_tag = 0;
        if (small_blocks_get_info(&state.small, block, &old_block_size, &old_tag)) {
            if (old_tag == (u8)tag && !((uintptr_t)block & (alignment - 1)) &&
                new_size <= old_block_size && small_class_of(new_size) == small_class_of(old_block_size)) {
                if (new_size > old_size) platform_zero_memory((u8*)block + old_size, new_size - old_size);
                return block;
            }
            new_block = allocate(new_size, alignment, tag);
            if (!new_block) return 0;
            ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
            yfree(block);
            if (new_size > old_size) platform_zero_memory((u8*)new_block + old_size, new_size - old_size);
            return new_block;
        }
    }
#endif
    if (is_running && !((uintptr_t)block & (alignment - 1)) && lock()) {
        u64 old_block_size, new_block_size;
        u8 old_tag;
        if (heap_block_info(block, &old_block_size, &old_tag) && old_tag == (u8)tag && heap_resize(block, new_size, &old_block_size, &new_block_size)) {
            new_block = block;
            state.tagged_allocations[tag] += new_block_size - old_block_size;
            if (new_block_size > old_block_size) {
                state.new_tagged_allocations[tag] += new_block_size - old_block_size;
            } else if (old_block_size > new_block_size) {
                state.new_tagged_deallocations[tag] += old_block_size - new_block_size;
            }
            count_used(new_block_size, old_block_size);
        }
        ymutex_unlock(&state.mutex);
    }
    if (!new_block) {
        new_block = allocate(new_size, alignment, tag);
        if (!new_block) return 0;
        ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
        yfree(block);
    }
    if (new_size > old_size) platform_zero_memory((u8*)new_block + old_size, new_size - old_size);
    return new_block;
}

void yfree(void* block) {
    if (!block) return;
    if (!is_running) {
        early_block_remove(block);
        platform_free(block, false);
        return;
    }
    if (atomic_load_explicit(&early_block_count, memory_order_relaxed)) {
        if (!lock()) return;
        b8 was_early = early_block_remove(block);
        ymutex_unlock(&state.mutex);
        if (was_early) {
            platform_free(block, false);
            return;
        }
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_FREE_RESULT small_result = small_blocks_free(&state.small, block);
        if (small_result == SMALL_FREE_OK) return;
        if (small_result == SMALL_FREE_TWICE) {
            PRINT_ERROR("yfree: the block at %p is free already.", block);
            return;
        }
        if (small_result == SMALL_FREE_INVALID) {
            PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
            return;
        }
    }
#endif
    if (!lock()) return;
    u64 size = 0;
    u8 tag = 0;
    HEAP_FREE result = heap_free(block, &size, &tag);
    if (result == HEAP_FREE_OK) {
        count_freed(size, tag);
        count_used(0, size);
    }
    ymutex_unlock(&state.mutex);
    if (result == HEAP_FREE_TWICE) {
        PRINT_ERROR("yfree: the block at %p is free already.", block);
    } else if (result == HEAP_FREE_NOT_OURS) {
        PRINT_ERROR("yfree: the block at %p does not belong to the memory system.", block);
    }
}

void yallocate_report(u64 size, E_MEMORY_TAG tag) {
    if (!is_running || !lock()) return;
    count_allocated(size, (u8)tag);
    ymutex_unlock(&state.mutex);
}

void yfree_report(u64 size, E_MEMORY_TAG tag) {
    if (!is_running || !lock()) return;
    count_freed(size, (u8)tag);
    ymutex_unlock(&state.mutex);
}

void yreallocate_report(u64 old_size, u64 new_size, E_MEMORY_TAG tag) {
    yfree_report(old_size, tag);
    yallocate_report(new_size, tag);
}

b8 ymemory_get_size(void* block, u64* out_size, u8* out_tag) {
    if (!block || !is_running) return false;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        u64 size = 0;
        u8 tag = 0;
        if (small_blocks_get_info(&state.small, block, &size, &tag)) {
            if (out_size) *out_size = size;
            if (out_tag) *out_tag = tag;
            return true;
        }
    }
#endif
    if (!lock()) return false;
    u64 size = 0;
    u8 tag = 0;
    b8 result = heap_block_info(block, &size, &tag);
    ymutex_unlock(&state.mutex);
    if (out_size) *out_size = size;
    if (out_tag) *out_tag = tag;
    return result;
}

void ymemory_heap_stats(MEMORY_HEAP_STATS* out_stats) {
    *out_stats = (MEMORY_HEAP_STATS){0};
    if (!is_running || !lock()) return;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        u64 total_used = state.heap_stats.used + small_stats.used;
        if (total_used > state.heap_stats.used_peak) state.heap_stats.used_peak = total_used;
        *out_stats = state.heap_stats;
        out_stats->used = total_used;
        out_stats->total_allocations += small_stats.total_allocations;
        ymutex_unlock(&state.mutex);
        return;
    }
#endif
    *out_stats = state.heap_stats;
    ymutex_unlock(&state.mutex);
}

b8 ymemory_check(void) {
    if (!is_running || !lock()) return false;
    b8 result = true;
#ifndef YMEMORY_MALLOC
    u64 tlsf_used = 0;
    for (u32 i = 0; i < state.heap_stats.region_count && result; ++i) {
        TLSF_REGION_STATS region;
        result = tlsf_check_region(&state.heap, state.regions[i].start, &region);
        if (result) tlsf_used += region.used;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled && result) {
        u64 small_used = 0;
        u64 slab_tlsf_bytes = 0;
        result = small_blocks_check(&state.small, &small_used, &slab_tlsf_bytes);
        if (result) {
            SMALL_STATS small_stats;
            small_blocks_stats(&state.small, &small_stats);
            result = (tlsf_used >= slab_tlsf_bytes) &&
                     (tlsf_used - slab_tlsf_bytes == state.heap_stats.used) &&
                     (small_used == small_stats.used);
        }
    } else
#endif
    {
        result = result && tlsf_used == state.heap_stats.used;
    }
#endif
    ymutex_unlock(&state.mutex);
    return result;
}

void* yzero_memory(void* block, u64 size) {
    return platform_zero_memory(block, size);
}

void* ycopy_memory(void* dest, const void* source, u64 size) {
    return platform_copy_memory(dest, source, size);
}

void* yset_memory(void* dest, i32 value, u64 size) {
    return platform_set_memory(dest, value, size);
}

static const char* get_unit_for_size(u64 size_bytes, f64* out_amount) {
    if (size_bytes >= GIBIBYTES(1)) {
        *out_amount = (f64)size_bytes / (GIBIBYTES(1));
        return "GiB";
    } else if (size_bytes >= MEBIBYTES(1)) {
        *out_amount = (f64)size_bytes / (MEBIBYTES(1));
        return "MiB";
    } else if (size_bytes >= KIBIBYTES(1)) {
        *out_amount = (f64)size_bytes / (KIBIBYTES(1));
        return "KiB";
    } else {
        *out_amount = (f64)size_bytes;
        return "B";
    }
}

char* get_memory_usage_str(void) {
    if (!is_running) return string_duplicate("");
    u64 tagged[MEMORY_TAG_MAX_TAGS];
    u64 added[MEMORY_TAG_MAX_TAGS];
    u64 removed[MEMORY_TAG_MAX_TAGS];
    MEMORY_HEAP_STATS stats = {0};
    if (!lock()) return string_duplicate("");
    ycopy_memory(tagged, state.tagged_allocations, sizeof(tagged));
    ycopy_memory(added, state.new_tagged_allocations, sizeof(added));
    ycopy_memory(removed, state.new_tagged_deallocations, sizeof(removed));
    yzero_memory(state.new_tagged_allocations, sizeof(state.new_tagged_allocations));
    yzero_memory(state.new_tagged_deallocations, sizeof(state.new_tagged_deallocations));
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        u64 small_added[SMALL_MAX_TAGS];
        u64 small_removed[SMALL_MAX_TAGS];
        small_blocks_stats(&state.small, &small_stats);
        small_blocks_take_deltas(&state.small, small_added, small_removed);
        for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
            tagged[i] += small_stats.tagged[i];
            added[i] += small_added[i];
            removed[i] += small_removed[i];
        }
        u64 total_used = state.heap_stats.used + small_stats.used;
        if (total_used > state.heap_stats.used_peak) state.heap_stats.used_peak = total_used;
        stats = state.heap_stats;
        stats.used = total_used;
    } else
#endif
    {
        stats = state.heap_stats;
    }
    ymutex_unlock(&state.mutex);

    char buffer[8000] = "System memory use (tagged):\n";
    u64 offset = strlen(buffer);
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        f64 amounts[3];
        const char* units[3] = {
            get_unit_for_size(tagged[i], &amounts[0]),
            get_unit_for_size(added[i], &amounts[1]),
            get_unit_for_size(removed[i], &amounts[2])};
        offset += snprintf(buffer + offset, sizeof(buffer) - offset, "  %s: %-7.2f %-3s [+ %-7.2f %-3s | - %-7.2f%-3s]\n",
                           memory_tag_strings[i],
                           amounts[0], units[0], amounts[1], units[1], amounts[2], units[2]);
    }

    f64 used, peak, reserved;
    const char* used_unit = get_unit_for_size(stats.used, &used);
    const char* peak_unit = get_unit_for_size(stats.used_peak, &peak);
    const char* reserved_unit = get_unit_for_size(stats.reserved, &reserved);
    snprintf(buffer + offset, sizeof(buffer) - offset, "Heap: %.2f %s used, %.2f %s at the peak, %.2f %s reserved in %u regions, grew %u times\n",
             used, used_unit, peak, peak_unit, reserved, reserved_unit, stats.region_count, stats.growth_count);
    return string_duplicate(buffer);
}

u64 get_memory_alloc_count(void) {
    if (!is_running || !lock()) return 0;
    u64 count = state.alloc_count;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        count += small_stats.alloc_count;
    }
#endif
    ymutex_unlock(&state.mutex);
    return count;
}

u64 ymemory_get_tag_usage(E_MEMORY_TAG tag) {
    if (!is_running || (u32)tag >= MEMORY_TAG_MAX_TAGS || !lock()) return 0;
    u64 usage = state.tagged_allocations[tag];
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        usage += small_stats.tagged[tag];
    }
#endif
    ymutex_unlock(&state.mutex);
    return usage;
}

u64 ymemory_get_renderer_usage(void) {
    return ymemory_get_tag_usage(MEMORY_TAG_RENDERER) +
           ymemory_get_tag_usage(MEMORY_TAG_VULKAN) +
           ymemory_get_tag_usage(MEMORY_TAG_WEBGPU) +
           ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) +
           ymemory_get_tag_usage(MEMORY_TAG_MATERIAL_INSTANCE);
}
