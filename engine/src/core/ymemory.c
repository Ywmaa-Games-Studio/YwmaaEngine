#define YMEMORY_NO_DEBUG_MACROS
#include "ymemory.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "core/asserts.h"
#include "memory/tlsf.h"

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#ifndef YMEMORY_NO_THREADS
#include "core/ymutex.h"
#include <stdatomic.h>
#define YMEM_ATOMIC(T) _Atomic T
#define ymem_load_relaxed(ptr) atomic_load_explicit((ptr), memory_order_relaxed)
#define ymem_load_acquire(ptr) atomic_load_explicit((ptr), memory_order_acquire)
#define ymem_store_relaxed(ptr, val) atomic_store_explicit((ptr), (val), memory_order_relaxed)
#define ymem_store_release(ptr, val) atomic_store_explicit((ptr), (val), memory_order_release)
#define ymem_fetch_add_u32_relaxed(ptr, val) atomic_fetch_add_explicit((ptr), (val), memory_order_relaxed)
#else
#define YMEM_ATOMIC(T) T
#define ymem_load_relaxed(ptr) (*(ptr))
#define ymem_load_acquire(ptr) (*(ptr))
#define ymem_store_relaxed(ptr, val) (*(ptr) = (val))
#define ymem_store_release(ptr, val) (*(ptr) = (val))
#if YMEMORY_DEBUG
static inline u32 ymem_fetch_add_u32_relaxed(u32* ptr, u32 val) {
    u32 prev = *ptr;
    *ptr = prev + val;
    return prev;
}
#endif
#endif

#ifndef YPLATFORM_NONE
#include "platform/platform.h"
#endif

#if !defined(YMEMORY_MALLOC) && !defined(YMEMORY_NO_SMALL_BLOCKS) && !defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_USE_SMALL_BLOCKS 1
#include "memory/small_blocks.h"
STATIC_ASSERT(MEMORY_TAG_MAX_TAGS <= SMALL_MAX_TAGS, "SMALL_MAX_TAGS must hold all memory tags.");
#endif

// TODO: Custom string lib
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
    "POOL       ",
    "AUDIO      ",
    "PHYSICS    ",
    "NET        "};

static const char* memory_tag_short_strings[MEMORY_TAG_MAX_TAGS] = {
    "UNKNOWN",
    "ARRAY",
    "LINEAR_ALLC",
    "DARRAY",
    "DICT",
    "RING_QUEUE",
    "BST",
    "STRING",
    "ROPE",
    "ENGINE",
    "JOB",
    "TEXTURE",
    "MAT_INST",
    "RENDERER",
    "GAME",
    "TRANSFORM",
    "ENTITY",
    "ENTITY_NODE",
    "SCENE",
    "RESOURCE",
    "VULKAN",
    "VULKAN_EXT",
    "WEBGPU",
    "GPU_LOCAL",
    "SYSTEM_FONT",
    "KEYMAP",
    "HASHTABLE",
    "UI",
    "POOL",
    "AUDIO",
    "PHYSICS",
    "NET"};

#if YMEMORY_DEBUG
#define YMEM_DEBUG_HEADER_MAGIC      0x594D4442U  // "YMDB"
#define YMEM_DEBUG_PAD_MAGIC         0x594D5044U  // "YMPD"
#define YMEM_DEBUG_FREED_MAGIC       0x594D4652U  // "YMFR"
#define YMEM_DEBUG_QUARANTINED_MAGIC 0x594D5155U  // "YMQU"
#define YMEM_POISON_BYTE             0xDDU
#define YMEM_GUARD_SIZE              8U
#define YMEM_SHUTDOWN_LEAK_CAP       32U
#define YMEM_CHECK_REPORT_CAP        16U
#define YMEM_QUARANTINE_SLOTS        64U
#define YMEM_QUARANTINE_MAX_BLOCK    4096U
#define YMEM_QUARANTINE_MAX_BYTES    65536U

static const u8 ymem_front_guard_pattern[YMEM_GUARD_SIZE] = {0xFD, 0xCA, 0xFE, 0xBA, 0xBE, 0xDE, 0xAD, 0xFD};
static const u8 ymem_rear_guard_pattern[YMEM_GUARD_SIZE]  = {0xFE, 0xAD, 0xF0, 0x0D, 0xBA, 0xAD, 0xC0, 0xDE};

typedef struct YMEM_DEBUG_HEADER {
    void* raw_block;                  // bytes 0..7 (64-bit) / 0..3 (32-bit)
    const char* file;                 // bytes 8..15 (64-bit) / 4..7 (32-bit)
    u64 requested_size;               // bytes 16..23 (64-bit) / 8..15 (32-bit)
    u32 magic;                        // bytes 24..27 (64-bit) / 16..19 (32-bit) — past TLSF/SMALL_SLOT free links
    u32 line;                         // bytes 28..31 (64-bit) / 20..23 (32-bit)
    u8 tag;                           // byte 32 / 24
    u8 is_small;                      // byte 33 / 25
    u8 pad[2];                        // bytes 34..35 / 26..27
    u32 alloc_seq;                    // bytes 36..39 / 28..31 — monotonic sequence for leak checkpoints
    u8 front_guard[YMEM_GUARD_SIZE];  // bytes 40..47 / 32..39 — immediately before user memory
} YMEM_DEBUG_HEADER;

typedef struct YMEM_DEBUG_PAD {
    u32 magic;   // YMEM_DEBUG_PAD_MAGIC
    u32 offset;  // byte offset from raw_block to YMEM_DEBUG_HEADER
} YMEM_DEBUG_PAD;

typedef struct YMEM_CORRUPTION_INFO {
    void* user_ptr;
    const char* file;
    u64 requested_size;
    u32 line;
    u8 tag;
    b8 corrupted;
    b8 header_bad;
    b8 front_bad;
    b8 rear_bad;
    b8 uaf_bad;
} YMEM_CORRUPTION_INFO;

typedef struct YMEM_QUARANTINE_ENTRY {
    void* raw_block;
    void* user_ptr;
    const char* file;
    u64 raw_size;
    u64 requested_size;
    u32 line;
    u8 tag;
    b8 is_small;
} YMEM_QUARANTINE_ENTRY;

STATIC_ASSERT(offsetof(YMEM_DEBUG_HEADER, magic) >= sizeof(void*) * 2, "magic must survive free-list link writes.");
STATIC_ASSERT(sizeof(YMEM_DEBUG_HEADER) % TLSF_ALIGNMENT == 0, "YMEM_DEBUG_HEADER must preserve TLSF_ALIGNMENT.");
STATIC_ASSERT(offsetof(YMEM_DEBUG_HEADER, front_guard) + YMEM_GUARD_SIZE == sizeof(YMEM_DEBUG_HEADER), "front_guard must sit immediately before user memory.");
STATIC_ASSERT(sizeof(YMEM_DEBUG_PAD) <= TLSF_ALIGNMENT, "YMEM_DEBUG_PAD must fit in minimum alignment gap.");
#endif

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

#ifdef YMEMORY_MALLOC
typedef struct MALLOC_HEADER {
    void* start;
    u64 size;
    u64 tag;
    u64 mark;  // is_ours or was freed
#if YMEMORY_DEBUG
    void* block;
    struct MALLOC_HEADER* prev;
    struct MALLOC_HEADER* next;
#endif
} MALLOC_HEADER;
#endif

typedef struct MEMORY_SYSTEM_STATE {
    MEMORY_SYSTEM_CONFIG config;
    MEMORY_HEAP_STATS heap_stats;
    u64 alloc_count;
    u64 tagged_allocations[MEMORY_TAG_MAX_TAGS];
    u64 tag_peaks[MEMORY_TAG_MAX_TAGS];
    u64 new_tagged_allocations[MEMORY_TAG_MAX_TAGS];
    u64 new_tagged_deallocations[MEMORY_TAG_MAX_TAGS];
#if YMEMORY_HISTORY_CAPACITY > 0
    YMEMORY_SNAPSHOT history[YMEMORY_HISTORY_CAPACITY];
    u32 history_head;
    u32 history_count;
#endif
    YMEM_ATOMIC(b8) is_locked;
    u32 locked_failed_count;
    YMEM_ATOMIC(u64) tag_budgets[MEMORY_TAG_MAX_TAGS];
    u32 tag_budget_failed[MEMORY_TAG_MAX_TAGS];
#ifndef YMEMORY_NO_THREADS
    YMUTEX mutex;
    b8 has_mutex;
#endif
    MEMORY_REGION regions[MEMORY_MAX_REGIONS];  // by address
    TLSF_HEAP heap;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    b8 small_enabled;
    SMALL_BLOCKS small;
#endif
#if defined(YMEMORY_MALLOC) && YMEMORY_DEBUG
    MALLOC_HEADER* malloc_head;
#endif
#if YMEMORY_DEBUG
    YMEM_ATOMIC(u32) debug_alloc_seq;
    YMEM_QUARANTINE_ENTRY quarantine[YMEM_QUARANTINE_SLOTS];
    u32 quarantine_head;
    u32 quarantine_count;
    u64 quarantine_bytes;
    u64 quarantine_tlsf_bytes;
    u64 quarantine_small_bytes;
    u64 quarantine_small_count;
    u64 quarantine_small_tagged[MEMORY_TAG_MAX_TAGS];
    b8 quarantine_enabled;
#endif
} MEMORY_SYSTEM_STATE;

static MEMORY_SYSTEM_STATE state;
static b8 is_running;

#ifndef YPLATFORM_NONE
#define MEMORY_MAX_EARLY_BLOCKS 64
static void* early_blocks[MEMORY_MAX_EARLY_BLOCKS];
static YMEM_ATOMIC(u32) early_block_count;

static b8 early_block_remove(void* block) {
    u32 count = ymem_load_relaxed(&early_block_count);
    for (u32 i = 0; i < count; ++i) {
        if (early_blocks[i] == block) {
            early_blocks[i] = early_blocks[--count];
            ymem_store_relaxed(&early_block_count, count);
            return true;
        }
    }
    return false;
}
#endif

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
#ifndef YPLATFORM_NONE
    platform_free(released.start, false);
#endif
}

static b8 grow(u64 size, u64 alignment) {
#ifdef YPLATFORM_NONE
    (void)size;
    (void)alignment;
    return false;
#else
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
#endif
}

#if !YMEMORY_DEBUG
static void* heap_allocate(u64 size, u64 alignment, u8 tag, u64* out_size) {
    void* block = tlsf_allocate(&state.heap, size, alignment, tag);
    if (!block && grow(size, alignment)) block = tlsf_allocate(&state.heap, size, alignment, tag);
    if (block) *out_size = tlsf_block_size(block);
    return block;
}
#endif

static b8 heap_resize(void* block, u64 size, u64* out_old_size, u64* out_new_size) {
    if (((uintptr_t)block & (TLSF_ALIGNMENT - 1)) || !region_of(block)) return false;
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
    if ((uintptr_t)block & (TLSF_ALIGNMENT - 1)) return HEAP_FREE_NOT_OURS;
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
    if (((uintptr_t)block & (TLSF_ALIGNMENT - 1)) || !region_of(block)) return false;
    *out_size = tlsf_block_size(block);
    *out_tag = tlsf_block_tag(block);
    return true;
}

static b8 heap_start(void) {
    tlsf_create(&state.heap);
#ifdef YPLATFORM_NONE
    if (!state.config.block) return false;
    return region_add(state.config.block, state.config.initial_size, false, true);
#else
    b8 is_own = !state.config.block;
    void* memory = is_own ? platform_allocate(state.config.initial_size, false) : state.config.block;
    if (!memory) return false;
    if (region_add(memory, state.config.initial_size, is_own, true)) return true;
    if (is_own) platform_free(memory, false);
    return false;
#endif
}

static void heap_stop(void) {
#ifndef YPLATFORM_NONE
    for (u32 i = 0; i < state.heap_stats.region_count; ++i) {
        if (state.regions[i].is_from_platform) platform_free(state.regions[i].start, false);
    }
#endif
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

#define MALLOC_MARK 0x59574D4141ULL

static void* heap_allocate(u64 size, u64 alignment, u8 tag, u64* out_size) {
    if (alignment < 16) alignment = 16;
    void* start = platform_allocate(size + sizeof(MALLOC_HEADER) + alignment, false);
    if (!start) return 0;
    uintptr_t block = ((uintptr_t)start + sizeof(MALLOC_HEADER) + (uintptr_t)alignment - 1) & ~((uintptr_t)alignment - 1);
    MALLOC_HEADER* header = (MALLOC_HEADER*)block - 1;
    *header = (MALLOC_HEADER){.start = start, .size = size, .tag = tag, .mark = MALLOC_MARK};
#if YMEMORY_DEBUG
    header->block = (void*)block;
    header->prev = 0;
    header->next = state.malloc_head;
    if (state.malloc_head) state.malloc_head->prev = header;
    state.malloc_head = header;
#endif
    *out_size = size;
    return (void*)block;
}

#if !YMEMORY_DEBUG
static b8 heap_resize(void* block, u64 size, u64* out_old_size, u64* out_new_size) {
    (void)block;
    (void)size;
    (void)out_old_size;
    (void)out_new_size;
    return false;  // always moves, so that nobody relies on staying
}
#endif

typedef enum HEAP_FREE { HEAP_FREE_OK, HEAP_FREE_NOT_OURS, HEAP_FREE_TWICE } HEAP_FREE;

static HEAP_FREE heap_free(void* block, u64* out_size, u8* out_tag) {
    if ((uintptr_t)block & 15U) return HEAP_FREE_NOT_OURS;
    MALLOC_HEADER* header = (MALLOC_HEADER*)block - 1;
    if (header->mark != MALLOC_MARK) return HEAP_FREE_NOT_OURS;
    *out_size = header->size;
    *out_tag = (u8)header->tag;
    header->mark = 0;
#if YMEMORY_DEBUG
    if (header->prev) header->prev->next = header->next;
    else state.malloc_head = header->next;
    if (header->next) header->next->prev = header->prev;
    header->prev = 0;
    header->next = 0;
    header->block = 0;
#endif
    platform_free(header->start, false);
    return HEAP_FREE_OK;
}

#if !YMEMORY_DEBUG
static b8 heap_block_info(void* block, u64* out_size, u8* out_tag) {
    if ((uintptr_t)block & 15U) return false;
    MALLOC_HEADER* header = (MALLOC_HEADER*)block - 1;
    *out_size = header->size;
    *out_tag = (u8)header->tag;
    return header->mark == MALLOC_MARK;
}
#endif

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
#ifdef YMEMORY_NO_THREADS
    config.single_threaded = true;
#endif
    memset(&state, 0, sizeof(state));
    state.config = config;
#if YMEMORY_DEBUG
    state.quarantine_enabled = true;
#endif
#ifndef YMEMORY_NO_THREADS
    if (!state.config.single_threaded) {
        if (!ymutex_create(&state.mutex)) {
            PRINT_ERROR("Unable to create allocation mutex!");
            return false;
        }
        state.has_mutex = true;
    }
#endif
    if (!heap_start()) {
        PRINT_ERROR("Memory system allocation failed and the system cannot continue.");
#ifndef YMEMORY_NO_THREADS
        if (state.has_mutex) {
            ymutex_destroy(&state.mutex);
            state.has_mutex = false;
        }
#endif
        return false;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    state.small_enabled = !state.config.single_threaded && (!config.max_size || config.max_size >= MEBIBYTES(1));
    if (state.small_enabled) {
        small_blocks_init(&state.small, &state.mutex, small_slab_alloc, small_slab_free, small_on_commit, 0);
    }
#endif
    is_running = true;
    PRINT_DEBUG("Memory system starts with %llu bytes.", (unsigned long long)config.initial_size);
    return true;
}

#if YMEMORY_DEBUG
static const char* debug_file_or_unknown(const char* file) {
    return file ? file : "<unknown>";
}

static void debug_write_rear_guard(void* user_ptr, u64 requested_size) {
    memcpy((u8*)user_ptr + (size_t)requested_size, ymem_rear_guard_pattern, YMEM_GUARD_SIZE);
}

static void* debug_init_block(void* raw_block, u64 raw_block_size, u64 size, u64 alignment, u8 tag, b8 is_small, const char* file, u32 line) {
    (void)raw_block_size;
    u64 eff_align = alignment > TLSF_ALIGNMENT ? alignment : TLSF_ALIGNMENT;
    uintptr_t start = (uintptr_t)raw_block + sizeof(YMEM_DEBUG_HEADER);
    uintptr_t user_addr = (start + (uintptr_t)eff_align - 1U) & ~((uintptr_t)eff_align - 1U);
    YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)(user_addr - sizeof(YMEM_DEBUG_HEADER));
    if ((void*)hdr != raw_block) {
        u32 pad_offset = (u32)((u8*)hdr - (u8*)raw_block);
        YMEM_DEBUG_PAD pad = {.magic = YMEM_DEBUG_PAD_MAGIC, .offset = pad_offset};
        memcpy(raw_block, &pad, sizeof(pad));
        if (pad_offset > sizeof(YMEM_DEBUG_PAD)) {
            memset((u8*)raw_block + sizeof(YMEM_DEBUG_PAD), 0, (size_t)(pad_offset - sizeof(YMEM_DEBUG_PAD)));
        }
    }
    hdr->raw_block = raw_block;
    hdr->file = file;
    hdr->requested_size = size;
    hdr->magic = YMEM_DEBUG_HEADER_MAGIC;
    hdr->line = line;
    hdr->tag = tag;
    hdr->is_small = is_small ? 1U : 0U;
    hdr->pad[0] = 0;
    hdr->pad[1] = 0;
    hdr->alloc_seq = ymem_fetch_add_u32_relaxed(&state.debug_alloc_seq, 1U) + 1U;
    memcpy(hdr->front_guard, ymem_front_guard_pattern, YMEM_GUARD_SIZE);
    void* user_ptr = (void*)user_addr;
    memset(user_ptr, 0, (size_t)size);
    debug_write_rear_guard(user_ptr, size);
    return user_ptr;
}

static b8 debug_header_magic_valid(u32 magic) {
    return magic == YMEM_DEBUG_HEADER_MAGIC || magic == YMEM_DEBUG_QUARANTINED_MAGIC;
}

static b8 debug_header_from_raw(void* raw_block, u64 raw_size, YMEM_DEBUG_HEADER** out_hdr, void** out_user) {
    if (!raw_block || raw_size < sizeof(YMEM_DEBUG_HEADER) + YMEM_GUARD_SIZE) return false;
    YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)raw_block;
    if (debug_header_magic_valid(hdr->magic) && hdr->raw_block == raw_block) {
        void* user_ptr = (void*)(hdr + 1);
        if (sizeof(YMEM_DEBUG_HEADER) + YMEM_GUARD_SIZE > raw_size ||
            hdr->requested_size > raw_size - sizeof(YMEM_DEBUG_HEADER) - YMEM_GUARD_SIZE) {
            return false;
        }
        if (out_hdr) *out_hdr = hdr;
        if (out_user) *out_user = user_ptr;
        return true;
    }
    YMEM_DEBUG_PAD pad;
    memcpy(&pad, raw_block, sizeof(pad));
    if (pad.magic != YMEM_DEBUG_PAD_MAGIC) return false;
    if (pad.offset < sizeof(YMEM_DEBUG_PAD) || (pad.offset & (TLSF_ALIGNMENT - 1U)) != 0) return false;
    if ((u64)pad.offset > raw_size - sizeof(YMEM_DEBUG_HEADER) - YMEM_GUARD_SIZE) return false;
    hdr = (YMEM_DEBUG_HEADER*)((u8*)raw_block + pad.offset);
    if (!debug_header_magic_valid(hdr->magic) || hdr->raw_block != raw_block) return false;
    u64 prefix = (u64)pad.offset + sizeof(YMEM_DEBUG_HEADER);
    if (prefix + YMEM_GUARD_SIZE > raw_size || hdr->requested_size > raw_size - prefix - YMEM_GUARD_SIZE) {
        return false;
    }
    if (out_hdr) *out_hdr = hdr;
    if (out_user) *out_user = (void*)(hdr + 1);
    return true;
}

static b8 debug_check_block(const YMEM_DEBUG_HEADER* hdr, u64 raw_size, YMEM_CORRUPTION_INFO* out_info) {
    *out_info = (YMEM_CORRUPTION_INFO){0};
    if (!hdr || !hdr->raw_block) {
        out_info->corrupted = true;
        out_info->header_bad = true;
        return false;
    }
    u8* user_ptr = (u8*)(hdr + 1);
    out_info->user_ptr = user_ptr;
    out_info->file = hdr->file;
    out_info->requested_size = hdr->requested_size;
    out_info->line = hdr->line;
    out_info->tag = hdr->tag;
    if (!debug_header_magic_valid(hdr->magic) || (u8*)hdr < (u8*)hdr->raw_block) {
        out_info->corrupted = true;
        out_info->header_bad = true;
        return false;
    }
    u64 prefix = (u64)(user_ptr - (u8*)hdr->raw_block);
    if (prefix > raw_size || raw_size - prefix < YMEM_GUARD_SIZE ||
        hdr->requested_size > raw_size - prefix - YMEM_GUARD_SIZE) {
        out_info->corrupted = true;
        out_info->header_bad = true;
        return false;
    }
    if (memcmp(hdr->front_guard, ymem_front_guard_pattern, YMEM_GUARD_SIZE) != 0) {
        out_info->corrupted = true;
        out_info->front_bad = true;
    }
    if (memcmp(user_ptr + (size_t)hdr->requested_size, ymem_rear_guard_pattern, YMEM_GUARD_SIZE) != 0) {
        out_info->corrupted = true;
        out_info->rear_bad = true;
    }
    return !out_info->corrupted;
}

static b8 debug_check_poison(const YMEM_DEBUG_HEADER* hdr, u64 raw_size, YMEM_CORRUPTION_INFO* out_info) {
    if (!debug_check_block(hdr, raw_size, out_info) && out_info->header_bad) {
        return false;
    }
    const u8* user_ptr = (const u8*)(hdr + 1);
    for (u64 i = 0; i < hdr->requested_size; ++i) {
        if (user_ptr[i] != YMEM_POISON_BYTE) {
            out_info->corrupted = true;
            out_info->uaf_bad = true;
            break;
        }
    }
    return !out_info->corrupted;
}

static void log_guard_corruption(const char* context, const YMEM_CORRUPTION_INFO* info) {
    const char* kind = "header";
    if (info->header_bad) {
        kind = "header";
    } else if (info->uaf_bad && (info->front_bad || info->rear_bad)) {
        kind = "use-after-free write and guard corruption";
    } else if (info->uaf_bad) {
        kind = "use-after-free write";
    } else if (info->front_bad && info->rear_bad) {
        kind = "front and rear guard";
    } else if (info->front_bad) {
        kind = "front guard (underflow)";
    } else if (info->rear_bad) {
        kind = "rear guard (overflow)";
    }
    PRINT_ERROR("%s: memory corruption (%s) at %p (%llu bytes, tag %s) allocated at %s:%u.",
                context, kind, info->user_ptr, (unsigned long long)info->requested_size,
                ymemory_tag_name((E_MEMORY_TAG)info->tag), debug_file_or_unknown(info->file), info->line);
}

static void record_corruption_report(YMEM_CORRUPTION_INFO* reports, u32* report_count, u32* total_corrupted, const YMEM_CORRUPTION_INFO* info) {
    (*total_corrupted)++;
    if (*report_count < YMEM_CHECK_REPORT_CAP) {
        reports[(*report_count)++] = *info;
    }
}

static void log_corruption_reports(const char* context, const YMEM_CORRUPTION_INFO* reports, u32 report_count, u32 total_corrupted) {
    for (u32 i = 0; i < report_count; ++i) {
        log_guard_corruption(context, &reports[i]);
    }
    if (total_corrupted > report_count) {
        PRINT_ERROR("%s: %u additional corrupted block(s) omitted.", context, total_corrupted - report_count);
    }
}

// Must be called with state.mutex held. Never invokes small_blocks_free directly (returns evicted small blocks to caller).
static void quarantine_evict_index_locked(u32 slot, void** small_to_free, u32* small_count,
                                          YMEM_CORRUPTION_INFO* reports, u32* report_count, u32* total_corrupted) {
    YMEM_QUARANTINE_ENTRY entry = state.quarantine[slot];
    YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)entry.user_ptr - 1;
    YMEM_CORRUPTION_INFO info;
    if (!debug_check_poison(hdr, entry.raw_size, &info)) {
        info.user_ptr = entry.user_ptr;
        info.file = entry.file;
        info.requested_size = entry.requested_size;
        info.line = entry.line;
        info.tag = entry.tag;
        record_corruption_report(reports, report_count, total_corrupted, &info);
    }
    hdr->magic = YMEM_DEBUG_FREED_MAGIC;
    if (state.quarantine_bytes >= entry.raw_size) state.quarantine_bytes -= entry.raw_size;
    else state.quarantine_bytes = 0;
    if (entry.is_small) {
        if (state.quarantine_small_bytes >= entry.raw_size) state.quarantine_small_bytes -= entry.raw_size;
        else state.quarantine_small_bytes = 0;
        if (state.quarantine_small_count > 0) state.quarantine_small_count--;
        if (entry.tag < MEMORY_TAG_MAX_TAGS) {
            if (state.quarantine_small_tagged[entry.tag] >= entry.raw_size) state.quarantine_small_tagged[entry.tag] -= entry.raw_size;
            else state.quarantine_small_tagged[entry.tag] = 0;
        }
        small_to_free[(*small_count)++] = entry.raw_block;
    } else {
        if (state.quarantine_tlsf_bytes >= entry.raw_size) state.quarantine_tlsf_bytes -= entry.raw_size;
        else state.quarantine_tlsf_bytes = 0;
        u64 dummy_size = 0;
        u8 dummy_tag = 0;
        heap_free(entry.raw_block, &dummy_size, &dummy_tag);
    }
}

static void quarantine_push_locked(const YMEM_QUARANTINE_ENTRY* entry, void** small_to_free, u32* small_count,
                                   YMEM_CORRUPTION_INFO* reports, u32* report_count, u32* total_corrupted) {
    while (state.quarantine_count >= YMEM_QUARANTINE_SLOTS ||
           (state.quarantine_count > 0 && state.quarantine_bytes + entry->raw_size > YMEM_QUARANTINE_MAX_BYTES)) {
        u32 oldest = (state.quarantine_head + YMEM_QUARANTINE_SLOTS - state.quarantine_count) % YMEM_QUARANTINE_SLOTS;
        quarantine_evict_index_locked(oldest, small_to_free, small_count, reports, report_count, total_corrupted);
        state.quarantine_count--;
    }
    state.quarantine[state.quarantine_head] = *entry;
    state.quarantine_head = (state.quarantine_head + 1U) % YMEM_QUARANTINE_SLOTS;
    state.quarantine_count++;
    state.quarantine_bytes += entry->raw_size;
    if (entry->is_small) {
        state.quarantine_small_bytes += entry->raw_size;
        state.quarantine_small_count++;
        if (entry->tag < MEMORY_TAG_MAX_TAGS) state.quarantine_small_tagged[entry->tag] += entry->raw_size;
    } else {
        state.quarantine_tlsf_bytes += entry->raw_size;
    }
}

static void quarantine_flush_all_locked(void** small_to_free, u32* small_count,
                                        YMEM_CORRUPTION_INFO* reports, u32* report_count, u32* total_corrupted) {
    while (state.quarantine_count > 0) {
        u32 oldest = (state.quarantine_head + YMEM_QUARANTINE_SLOTS - state.quarantine_count) % YMEM_QUARANTINE_SLOTS;
        quarantine_evict_index_locked(oldest, small_to_free, small_count, reports, report_count, total_corrupted);
        state.quarantine_count--;
    }
    state.quarantine_head = 0;
}

static void quarantine_free_small_list(void** small_to_free, u32 small_count) {
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (!state.small_enabled) return;
    for (u32 i = 0; i < small_count; ++i) {
        small_blocks_free(&state.small, small_to_free[i]);
    }
#else
    (void)small_to_free;
    (void)small_count;
#endif
}

// Flushes only non-small (TLSF/malloc) entries while holding state.mutex so OOM/growth retries never deadlock small_blocks.
static void quarantine_flush_tlsf_locked(YMEM_CORRUPTION_INFO* reports, u32* report_count, u32* total_corrupted) {
    if (!state.quarantine_tlsf_bytes) return;
    u32 count = state.quarantine_count;
    u32 oldest = (state.quarantine_head + YMEM_QUARANTINE_SLOTS - count) % YMEM_QUARANTINE_SLOTS;
    u32 kept = 0;
    void* dummy_small[1];
    u32 dummy_small_count = 0;
    for (u32 i = 0; i < count; ++i) {
        u32 slot = (oldest + i) % YMEM_QUARANTINE_SLOTS;
        if (!state.quarantine[slot].is_small) {
            quarantine_evict_index_locked(slot, dummy_small, &dummy_small_count, reports, report_count, total_corrupted);
        } else {
            u32 dst = (oldest + kept) % YMEM_QUARANTINE_SLOTS;
            if (dst != slot) state.quarantine[dst] = state.quarantine[slot];
            kept++;
        }
    }
    state.quarantine_count = kept;
    state.quarantine_head = (oldest + kept) % YMEM_QUARANTINE_SLOTS;
}

static b8 debug_calc_raw_size(u64 size, u16 alignment, u64* out_raw_size, u64* out_eff_align) {
    u64 eff_align = alignment > TLSF_ALIGNMENT ? (u64)alignment : (u64)TLSF_ALIGNMENT;
    u64 extra_align = eff_align > TLSF_ALIGNMENT ? (eff_align - TLSF_ALIGNMENT) : 0;
    u64 overhead = (u64)sizeof(YMEM_DEBUG_HEADER) + YMEM_GUARD_SIZE;
    if (extra_align > UINT64_MAX - overhead) return false;
    overhead += extra_align;
    if (size > UINT64_MAX - overhead) return false;
    *out_raw_size = overhead + size;
    *out_eff_align = eff_align;
    return true;
}

#if defined(YMEMORY_MALLOC)
// Must be called with state.mutex held.
static MALLOC_HEADER* malloc_find_by_user_ptr(const void* user_ptr) {
    for (MALLOC_HEADER* node = state.malloc_head; node; node = node->next) {
        if (!node->block || node->size < sizeof(YMEM_DEBUG_HEADER) + YMEM_GUARD_SIZE) continue;
        YMEM_DEBUG_HEADER* hdr = 0;
        void* candidate_user = 0;
        if (debug_header_from_raw(node->block, node->size, &hdr, &candidate_user) && candidate_user == user_ptr) {
            return node;
        }
    }
    return 0;
}
#endif

static void log_shutdown_leaks(const YMEMORY_LEAK_SUMMARY* summary, const YMEMORY_LEAK_ENTRY* entries, u32 entry_count) {
    if (!summary || summary->leak_count == 0) return;
    PRINT_WARNING("[MEMORY] Leak report: %llu unfreed allocation(s), %llu bytes total.",
                  (unsigned long long)summary->leak_count, (unsigned long long)summary->leak_bytes);
    char tag_buf[512];
    u64 off = 0;
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        if (!summary->tag_counts[i]) continue;
        int n = snprintf(tag_buf + off, sizeof(tag_buf) - off, "%s%s=%u(%lluB)",
                         off ? ", " : "", ymemory_tag_name((E_MEMORY_TAG)i),
                         summary->tag_counts[i], (unsigned long long)summary->tag_bytes[i]);
        if (n <= 0 || (u64)n >= sizeof(tag_buf) - off) break;
        off += (u64)n;
    }
    if (off) {
        PRINT_WARNING("[MEMORY] Leaks by tag: %s", tag_buf);
    }
    for (u32 i = 0; i < entry_count; ++i) {
        PRINT_WARNING("[MEMORY]   #%u: %p (%llu bytes, tag %s) at %s:%u",
                      i + 1U, entries[i].block, (unsigned long long)entries[i].size,
                      ymemory_tag_name((E_MEMORY_TAG)entries[i].tag),
                      debug_file_or_unknown(entries[i].file), entries[i].line);
    }
    if (summary->leak_count > entry_count) {
        PRINT_WARNING("[MEMORY]   ... and %llu more unfreed allocation(s) omitted.",
                      (unsigned long long)(summary->leak_count - entry_count));
    }
}
#endif

void memory_system_shutdown(void* unused) {
    (void)unused;
    if (!is_running) return;
#if YMEMORY_DEBUG
    ymemory_quarantine_flush();
    YMEMORY_LEAK_SUMMARY leak_summary = {0};
    YMEMORY_LEAK_ENTRY leak_entries[YMEM_SHUTDOWN_LEAK_CAP];
    u32 leak_entry_count = ymemory_collect_leaks(&leak_summary, leak_entries, YMEM_SHUTDOWN_LEAK_CAP);
    log_shutdown_leaks(&leak_summary, leak_entries, leak_entry_count);
#endif
    is_running = false;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        small_blocks_shutdown(&state.small);
    }
#endif
#ifndef YMEMORY_NO_THREADS
    if (state.has_mutex) {
        ymutex_destroy(&state.mutex);
        state.has_mutex = false;
    }
#endif
    heap_stop();
}

static b8 lock(void) {
#ifdef YMEMORY_NO_THREADS
    return true;
#else
    if (!state.has_mutex) return true;
    if (ymutex_lock(&state.mutex)) return true;
    PRINT_ERROR("Error obtaining the lock of the memory system.");
    return false;
#endif
}

static void unlock(void) {
#ifndef YMEMORY_NO_THREADS
    if (state.has_mutex) ymutex_unlock(&state.mutex);
#endif
}

static void log_locked_failure(u64 size, E_MEMORY_TAG tag, u32 locked_failed) {
    if (locked_failed && !(locked_failed & (locked_failed - 1))) {
        PRINT_ERROR("Memory system is locked: refused %llu bytes (tag %u, %u times so far).",
                    (unsigned long long)size, (u32)tag, locked_failed);
    }
}

static void log_budget_failure(E_MEMORY_TAG tag, u64 size, u64 used, u64 budget, u32 budget_failed) {
    if (budget_failed && !(budget_failed & (budget_failed - 1))) {
        PRINT_ERROR("Memory budget exceeded for tag %u: requested %llu bytes (used %llu / budget %llu, %u times so far).",
                    (u32)tag, (unsigned long long)size, (unsigned long long)used, (unsigned long long)budget, budget_failed);
    }
}

// Must be called with lock held.
static u64 tag_usage_locked(E_MEMORY_TAG tag) {
    u64 usage = state.tagged_allocations[tag];
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        u64 small_tag = small_stats.tagged[tag];
#if YMEMORY_DEBUG
        small_tag = small_tag > state.quarantine_small_tagged[tag] ? small_tag - state.quarantine_small_tagged[tag] : 0;
#endif
        usage += small_tag;
    }
#endif
    return usage;
}

void memory_system_lock(b8 is_locked) {
    if (!is_running || !lock()) return;
    ymem_store_release(&state.is_locked, is_locked ? true : false);
    unlock();
}

b8 memory_system_is_locked(void) {
    return is_running && ymem_load_acquire(&state.is_locked);
}

void ymemory_set_tag_budget(E_MEMORY_TAG tag, u64 max_bytes) {
    if (!is_running || (u32)tag >= MEMORY_TAG_MAX_TAGS || !lock()) return;
    ymem_store_release(&state.tag_budgets[tag], max_bytes);
    unlock();
}

u64 ymemory_get_tag_budget(E_MEMORY_TAG tag) {
    if (!is_running || (u32)tag >= MEMORY_TAG_MAX_TAGS) return 0;
    return ymem_load_acquire(&state.tag_budgets[tag]);
}

// These two only with the lock.
static void count_allocated(u64 size, u8 tag) {
    state.tagged_allocations[tag] += size;
    if (state.tagged_allocations[tag] > state.tag_peaks[tag]) {
        state.tag_peaks[tag] = state.tagged_allocations[tag];
    }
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

#if YMEMORY_DEBUG
static void* allocate_raw(u64 size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    YASSERT_MSG(size, "yallocate_aligned requires a nonzero size.");
    YASSERT_MSG(alignment && !(alignment & (alignment - 1)), "The alignment has to be a power of two.");
    YASSERT_MSG((u32)tag < MEMORY_TAG_MAX_TAGS, "Unknown memory tag.");
    if (tag == MEMORY_TAG_UNKNOWN) {
        PRINT_WARNING("yallocate_aligned called using MEMORY_TAG_UNKNOWN. Re-class this allocation.");
    }
    if (!is_running) {
#ifdef YPLATFORM_NONE
        return 0;
#else
        void* block = platform_allocate(size, false);
        u32 count = ymem_load_relaxed(&early_block_count);
        if (block && count < MEMORY_MAX_EARLY_BLOCKS) {
            early_blocks[count] = block;
            ymem_store_relaxed(&early_block_count, count + 1U);
        }
        return block;
#endif
    }
    if (ymem_load_acquire(&state.is_locked)) {
        if (!lock()) return 0;
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(size, tag, locked_failed);
            return 0;
        }
        unlock();
    }
    u64 raw_size = 0;
    u64 eff_align = 0;
    if (!debug_calc_raw_size(size, alignment, &raw_size, &eff_align)) {
        if (lock()) {
            u32 failed = ++state.heap_stats.failed_count;
            unlock();
            if (failed && !(failed & (failed - 1))) {
                PRINT_ERROR("No memory for %llu bytes (tag %u, %u times so far).", (unsigned long long)size, (u32)tag, failed);
            }
        }
        return 0;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    u64 tag_budget = ymem_load_acquire(&state.tag_budgets[tag]);
    if (!tag_budget && state.small_enabled && raw_size <= SMALL_MAX_SIZE && eff_align <= TLSF_ALIGNMENT) {
        void* small = small_blocks_allocate(&state.small, raw_size, (u8)tag);
        if (small) {
            u64 slot_size = small_class_size(small_class_of(raw_size));
            return debug_init_block(small, slot_size, size, alignment, (u8)tag, true, file, line);
        }
    }
#endif
    if (!lock()) return 0;
    if (ymem_load_relaxed(&state.is_locked)) {
        state.heap_stats.failed_count++;
        u32 locked_failed = ++state.locked_failed_count;
        unlock();
        log_locked_failure(size, tag, locked_failed);
        return 0;
    }
    u64 budget = ymem_load_relaxed(&state.tag_budgets[tag]);
    u64 used_for_tag = 0;
    if (budget) {
        used_for_tag = tag_usage_locked(tag);
        if (raw_size > budget || used_for_tag > budget - raw_size) {
            state.heap_stats.failed_count++;
            u32 budget_failed = ++state.tag_budget_failed[tag];
            unlock();
            log_budget_failure(tag, size, used_for_tag, budget, budget_failed);
            return 0;
        }
    }
    u64 block_size = 0;
    YMEM_CORRUPTION_INFO q_reports[YMEM_CHECK_REPORT_CAP];
    u32 q_report_count = 0;
    u32 q_total_corrupted = 0;
    // Extra alignment padding is already included in raw_size, so request TLSF_ALIGNMENT here.
#ifndef YMEMORY_MALLOC
    void* raw_block = tlsf_allocate(&state.heap, raw_size, TLSF_ALIGNMENT, (u8)tag);
    if (!raw_block && state.quarantine_tlsf_bytes > 0) {
        quarantine_flush_tlsf_locked(q_reports, &q_report_count, &q_total_corrupted);
        raw_block = tlsf_allocate(&state.heap, raw_size, TLSF_ALIGNMENT, (u8)tag);
    }
    if (!raw_block && grow(raw_size, TLSF_ALIGNMENT)) {
        raw_block = tlsf_allocate(&state.heap, raw_size, TLSF_ALIGNMENT, (u8)tag);
    }
    if (raw_block) block_size = tlsf_block_size(raw_block);
#else
    void* raw_block = heap_allocate(raw_size, TLSF_ALIGNMENT, (u8)tag, &block_size);
    if (!raw_block && state.quarantine_tlsf_bytes > 0) {
        quarantine_flush_tlsf_locked(q_reports, &q_report_count, &q_total_corrupted);
        raw_block = heap_allocate(raw_size, TLSF_ALIGNMENT, (u8)tag, &block_size);
    }
#endif
    u32 failed = 0;
    u32 budget_failed = 0;
    if (raw_block) {
        if (budget && (block_size > budget || used_for_tag > budget - block_size)) {
            u64 dummy_size = 0;
            u8 dummy_tag = 0;
            heap_free(raw_block, &dummy_size, &dummy_tag);
            raw_block = 0;
            state.heap_stats.failed_count++;
            budget_failed = ++state.tag_budget_failed[tag];
        } else {
            count_allocated(block_size, (u8)tag);
            count_used(block_size, 0);
            state.heap_stats.total_allocations++;
        }
    } else {
        failed = ++state.heap_stats.failed_count;
    }
    unlock();
    if (q_total_corrupted > 0) {
        log_corruption_reports("ymemory_quarantine", q_reports, q_report_count, q_total_corrupted);
    }
    if (budget_failed) {
        log_budget_failure(tag, size, used_for_tag, budget, budget_failed);
        return 0;
    }
    if (failed && !(failed & (failed - 1))) {
        PRINT_ERROR("No memory for %llu bytes (tag %u, %u times so far).", (unsigned long long)size, (u32)tag, failed);
        return 0;
    }
    if (!raw_block) return 0;
    return debug_init_block(raw_block, block_size, size, alignment, (u8)tag, false, file, line);
}

void* yallocate(u64 size, E_MEMORY_TAG tag) {
    return allocate_raw(size, 1, tag, "<unknown>", 0);
}

void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    return allocate_raw(size, alignment, tag, "<unknown>", 0);
}

void* yallocate_debug(u64 size, E_MEMORY_TAG tag, const char* file, u32 line) {
    return allocate_raw(size, 1, tag, file, line);
}

void* yallocate_aligned_debug(u64 size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    return allocate_raw(size, alignment, tag, file, line);
}

static void free_internal(void* block, b8 check_guards) {
    if (!block) return;
    if (!is_running) {
#ifndef YPLATFORM_NONE
        early_block_remove(block);
        platform_free(block, false);
#endif
        return;
    }
#ifndef YPLATFORM_NONE
    if (ymem_load_relaxed(&early_block_count)) {
        if (!lock()) return;
        b8 was_early = early_block_remove(block);
        unlock();
        if (was_early) {
            platform_free(block, false);
            return;
        }
    }
#endif
    if ((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) {
        PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
        return;
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled && small_blocks_contains_address(&state.small, block)) {
        u8* candidate_raw = (u8*)block - sizeof(YMEM_DEBUG_HEADER);
        if (((uintptr_t)candidate_raw & ~((uintptr_t)SMALL_PAGE_SIZE - 1U)) !=
            ((uintptr_t)block & ~((uintptr_t)SMALL_PAGE_SIZE - 1U))) {
            PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
            return;
        }
        u64 slot_size = 0;
        u8 slot_tag = 0;
        if (small_blocks_get_info(&state.small, candidate_raw, &slot_size, &slot_tag)) {
            YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)candidate_raw;
            if (hdr->magic == YMEM_DEBUG_QUARANTINED_MAGIC || hdr->magic == YMEM_DEBUG_FREED_MAGIC) {
                PRINT_ERROR("yfree: the block at %p is free already.", block);
                return;
            }
            if (hdr->magic != YMEM_DEBUG_HEADER_MAGIC) {
                PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
                return;
            }
            YMEM_CORRUPTION_INFO corrupt = {0};
            if (check_guards) debug_check_block(hdr, slot_size, &corrupt);
            if (!corrupt.header_bad && hdr->requested_size > 0) {
                memset(block, YMEM_POISON_BYTE, (size_t)hdr->requested_size);
            }
            if (check_guards && !corrupt.corrupted && state.quarantine_enabled && slot_size <= YMEM_QUARANTINE_MAX_BLOCK) {
                if (lock()) {
                    void* small_to_free[YMEM_QUARANTINE_SLOTS];
                    u32 small_count = 0;
                    YMEM_CORRUPTION_INFO q_reports[YMEM_CHECK_REPORT_CAP];
                    u32 q_report_count = 0;
                    u32 q_total_corrupted = 0;
                    hdr->magic = YMEM_DEBUG_QUARANTINED_MAGIC;
                    YMEM_QUARANTINE_ENTRY entry = {
                        .raw_block = candidate_raw,
                        .user_ptr = block,
                        .file = hdr->file,
                        .raw_size = slot_size,
                        .requested_size = hdr->requested_size,
                        .line = hdr->line,
                        .tag = hdr->tag,
                        .is_small = true,
                    };
                    quarantine_push_locked(&entry, small_to_free, &small_count, q_reports, &q_report_count, &q_total_corrupted);
                    unlock();
                    quarantine_free_small_list(small_to_free, small_count);
                    if (corrupt.corrupted) log_guard_corruption("yfree", &corrupt);
                    if (q_total_corrupted > 0) log_corruption_reports("ymemory_quarantine", q_reports, q_report_count, q_total_corrupted);
                    return;
                }
            }
            hdr->magic = YMEM_DEBUG_FREED_MAGIC;
            SMALL_FREE_RESULT small_result = small_blocks_free(&state.small, candidate_raw);
            if (corrupt.corrupted) log_guard_corruption("yfree", &corrupt);
            if (small_result == SMALL_FREE_TWICE) {
                PRINT_ERROR("yfree: the block at %p is free already.", block);
            } else if (small_result == SMALL_FREE_INVALID) {
                PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
            }
            return;
        }
        SMALL_FREE_RESULT small_result = small_blocks_free(&state.small, candidate_raw);
        if (small_result == SMALL_FREE_TWICE) {
            PRINT_ERROR("yfree: the block at %p is free already.", block);
        } else {
            PRINT_ERROR("yfree: the block at %p is not a valid allocation.", block);
        }
        return;
    }
#endif
    if (!lock()) return;
    YMEM_CORRUPTION_INFO corrupt = {0};
    void* small_to_free[YMEM_QUARANTINE_SLOTS];
    u32 small_count = 0;
    YMEM_CORRUPTION_INFO q_reports[YMEM_CHECK_REPORT_CAP];
    u32 q_report_count = 0;
    u32 q_total_corrupted = 0;
    HEAP_FREE result = HEAP_FREE_NOT_OURS;
#if defined(YMEMORY_MALLOC)
    MALLOC_HEADER* node = malloc_find_by_user_ptr(block);
    if (node) {
        YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YMEM_DEBUG_FREED_MAGIC || hdr->magic == YMEM_DEBUG_QUARANTINED_MAGIC) {
            result = HEAP_FREE_TWICE;
        } else if (hdr->magic == YMEM_DEBUG_HEADER_MAGIC) {
            if (check_guards) debug_check_block(hdr, node->size, &corrupt);
            if (!corrupt.header_bad && hdr->requested_size > 0) {
                memset(block, YMEM_POISON_BYTE, (size_t)hdr->requested_size);
            }
            if (check_guards && !corrupt.corrupted && state.quarantine_enabled && node->size <= YMEM_QUARANTINE_MAX_BLOCK) {
                hdr->magic = YMEM_DEBUG_QUARANTINED_MAGIC;
                count_freed(node->size, (u8)node->tag);
                count_used(0, node->size);
                YMEM_QUARANTINE_ENTRY entry = {
                    .raw_block = node->block,
                    .user_ptr = block,
                    .file = hdr->file,
                    .raw_size = node->size,
                    .requested_size = hdr->requested_size,
                    .line = hdr->line,
                    .tag = hdr->tag,
                    .is_small = false,
                };
                quarantine_push_locked(&entry, small_to_free, &small_count, q_reports, &q_report_count, &q_total_corrupted);
                result = HEAP_FREE_OK;
            } else {
                hdr->magic = YMEM_DEBUG_FREED_MAGIC;
                u64 size = 0;
                u8 tag = 0;
                result = heap_free(node->block, &size, &tag);
                if (result == HEAP_FREE_OK) {
                    count_freed(size, tag);
                    count_used(0, size);
                }
            }
        }
    }
#else
    MEMORY_REGION* region = region_of(block);
    if (region && (u8*)block >= region->start + sizeof(YMEM_DEBUG_HEADER)) {
        YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YMEM_DEBUG_FREED_MAGIC || hdr->magic == YMEM_DEBUG_QUARANTINED_MAGIC) {
            result = HEAP_FREE_TWICE;
        } else if (hdr->magic == YMEM_DEBUG_HEADER_MAGIC) {
            void* raw_block = hdr->raw_block;
            b8 raw_ok = raw_block && !((uintptr_t)raw_block & (TLSF_ALIGNMENT - 1U)) &&
                        region_of(raw_block) == region && (u8*)raw_block <= (u8*)hdr;
            if (raw_ok && raw_block != hdr) {
                YMEM_DEBUG_PAD pad;
                memcpy(&pad, raw_block, sizeof(pad));
                raw_ok = (pad.magic == YMEM_DEBUG_PAD_MAGIC) && ((u8*)raw_block + pad.offset == (u8*)hdr);
            }
            if (raw_ok) {
                u64 raw_size = 0;
                u8 raw_tag = 0;
                if (heap_block_info(raw_block, &raw_size, &raw_tag)) {
                    if (check_guards) debug_check_block(hdr, raw_size, &corrupt);
                    if (!corrupt.header_bad && hdr->requested_size > 0) {
                        memset(block, YMEM_POISON_BYTE, (size_t)hdr->requested_size);
                    }
                    if (check_guards && !corrupt.corrupted && state.quarantine_enabled && raw_size <= YMEM_QUARANTINE_MAX_BLOCK) {
                        hdr->magic = YMEM_DEBUG_QUARANTINED_MAGIC;
                        count_freed(raw_size, raw_tag);
                        count_used(0, raw_size);
                        YMEM_QUARANTINE_ENTRY entry = {
                            .raw_block = raw_block,
                            .user_ptr = block,
                            .file = hdr->file,
                            .raw_size = raw_size,
                            .requested_size = hdr->requested_size,
                            .line = hdr->line,
                            .tag = hdr->tag,
                            .is_small = false,
                        };
                        quarantine_push_locked(&entry, small_to_free, &small_count, q_reports, &q_report_count, &q_total_corrupted);
                        result = HEAP_FREE_OK;
                    } else {
                        hdr->magic = YMEM_DEBUG_FREED_MAGIC;
                        u64 size = 0;
                        u8 tag = 0;
                        result = heap_free(raw_block, &size, &tag);
                        if (result == HEAP_FREE_OK) {
                            count_freed(size, tag);
                            count_used(0, size);
                        }
                    }
                    if (state.heap_stats.used == 0 && state.heap_stats.region_count > 2 && state.quarantine_tlsf_bytes > 0) {
                        quarantine_flush_tlsf_locked(q_reports, &q_report_count, &q_total_corrupted);
                    }
                }
            }
        }
    }
#endif
    unlock();
    quarantine_free_small_list(small_to_free, small_count);
    if (corrupt.corrupted) log_guard_corruption("yfree", &corrupt);
    if (q_total_corrupted > 0) log_corruption_reports("ymemory_quarantine", q_reports, q_report_count, q_total_corrupted);
    if (result == HEAP_FREE_TWICE) {
        PRINT_ERROR("yfree: the block at %p is free already.", block);
    } else if (result == HEAP_FREE_NOT_OURS) {
        PRINT_ERROR("yfree: the block at %p does not belong to the memory system.", block);
    }
}

void yfree(void* block) {
    free_internal(block, true);
}

void* yreallocate_aligned_debug(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    if (!block) return allocate_raw(new_size, alignment, tag, file, line);
    YASSERT_MSG(new_size, "yreallocate_aligned requires a nonzero size.");
    YASSERT_MSG(alignment && !(alignment & (alignment - 1)), "The alignment has to be a power of two.");
    YASSERT_MSG((u32)tag < MEMORY_TAG_MAX_TAGS, "Unknown memory tag.");
    if (is_running && ymem_load_acquire(&state.is_locked)) {
        if (!lock()) return 0;
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(new_size, tag, locked_failed);
            return 0;
        }
        unlock();
    }
    b8 had_corruption = false;
    u32 orig_seq = 0;
    void* new_block = 0;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (is_running && state.small_enabled && !((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) &&
        small_blocks_contains_address(&state.small, block)) {
        u8* candidate_raw = (u8*)block - sizeof(YMEM_DEBUG_HEADER);
        if (((uintptr_t)candidate_raw & ~((uintptr_t)SMALL_PAGE_SIZE - 1U)) ==
            ((uintptr_t)block & ~((uintptr_t)SMALL_PAGE_SIZE - 1U))) {
            u64 old_slot_size = 0;
            u8 old_tag = 0;
            if (small_blocks_get_info(&state.small, candidate_raw, &old_slot_size, &old_tag)) {
                YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)candidate_raw;
                orig_seq = hdr->alloc_seq;
                YMEM_CORRUPTION_INFO corrupt = {0};
                if (!debug_check_block(hdr, old_slot_size, &corrupt)) {
                    had_corruption = true;
                    log_guard_corruption("yreallocate", &corrupt);
                }
                u64 new_raw_size = 0;
                u64 eff_align = 0;
                if (debug_calc_raw_size(new_size, 1, &new_raw_size, &eff_align) &&
                    old_tag == (u8)tag && !((uintptr_t)block & (alignment - 1)) &&
                    new_raw_size <= old_slot_size &&
                    small_class_of(new_raw_size) == small_class_of(old_slot_size)) {
                    if (new_size > old_size) yzero_memory((u8*)block + old_size, new_size - old_size);
                    hdr->requested_size = new_size;
                    hdr->file = file;
                    hdr->line = line;
                    memcpy(hdr->front_guard, ymem_front_guard_pattern, YMEM_GUARD_SIZE);
                    debug_write_rear_guard(block, new_size);
                    return block;
                }
                new_block = allocate_raw(new_size, alignment, tag, file, line);
                if (!new_block) return 0;
                if (orig_seq) ((YMEM_DEBUG_HEADER*)new_block - 1)->alloc_seq = orig_seq;
                ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
                free_internal(block, false);
                return new_block;
            }
        }
    }
#endif
    if (is_running && !((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) && lock()) {
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(new_size, tag, locked_failed);
            return 0;
        }
        YMEM_CORRUPTION_INFO corrupt = {0};
        u32 budget_failed = 0;
        u64 budget = 0;
        u64 used_for_tag = 0;
        b8 resized = false;
#if defined(YMEMORY_MALLOC)
        MALLOC_HEADER* node = malloc_find_by_user_ptr(block);
        if (node) {
            YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
            orig_seq = hdr->alloc_seq;
            if (!debug_check_block(hdr, node->size, &corrupt)) had_corruption = true;
        }
#else
        MEMORY_REGION* region = region_of(block);
        if (region && (u8*)block >= region->start + sizeof(YMEM_DEBUG_HEADER)) {
            YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
            if (hdr->magic == YMEM_DEBUG_HEADER_MAGIC) {
                orig_seq = hdr->alloc_seq;
                void* raw_block = hdr->raw_block;
                b8 raw_ok = raw_block && !((uintptr_t)raw_block & (TLSF_ALIGNMENT - 1U)) &&
                            region_of(raw_block) == region && (u8*)raw_block <= (u8*)hdr;
                if (raw_ok && raw_block != hdr) {
                    YMEM_DEBUG_PAD pad;
                    memcpy(&pad, raw_block, sizeof(pad));
                    raw_ok = (pad.magic == YMEM_DEBUG_PAD_MAGIC) && ((u8*)raw_block + pad.offset == (u8*)hdr);
                }
                u64 old_block_size = 0;
                u8 old_tag = 0;
                if (raw_ok && heap_block_info(raw_block, &old_block_size, &old_tag)) {
                    if (!debug_check_block(hdr, old_block_size, &corrupt)) had_corruption = true;
                    u64 prefix = (u64)((u8*)block - (u8*)raw_block);
                    if (!((uintptr_t)block & (alignment - 1)) && old_tag == (u8)tag &&
                        new_size <= UINT64_MAX - prefix - YMEM_GUARD_SIZE) {
                        u64 new_raw_size = prefix + new_size + YMEM_GUARD_SIZE;
                        budget = ymem_load_relaxed(&state.tag_budgets[tag]);
                        b8 over_budget = false;
                        if (budget && new_raw_size > old_block_size) {
                            used_for_tag = tag_usage_locked(tag);
                            u64 delta = new_raw_size - old_block_size;
                            if (delta > budget || used_for_tag > budget - delta) {
                                state.heap_stats.failed_count++;
                                budget_failed = ++state.tag_budget_failed[tag];
                                over_budget = true;
                            }
                        }
                        u64 new_block_size = 0;
                        if (!over_budget && heap_resize(raw_block, new_raw_size, &old_block_size, &new_block_size)) {
                            u64 delta = new_block_size > old_block_size ? new_block_size - old_block_size : 0;
                            if (budget && delta) {
                                if (!used_for_tag) used_for_tag = tag_usage_locked(tag);
                                if (delta > budget || used_for_tag > budget - delta) {
                                    tlsf_resize_in_place(&state.heap, raw_block, old_block_size);
                                    state.heap_stats.failed_count++;
                                    budget_failed = ++state.tag_budget_failed[tag];
                                } else {
                                    resized = true;
                                }
                            } else {
                                resized = true;
                            }
                            if (resized) {
                                hdr->requested_size = new_size;
                                hdr->file = file;
                                hdr->line = line;
                                state.tagged_allocations[tag] += new_block_size - old_block_size;
                                if (state.tagged_allocations[tag] > state.tag_peaks[tag]) {
                                    state.tag_peaks[tag] = state.tagged_allocations[tag];
                                }
                                if (new_block_size > old_block_size) {
                                    state.new_tagged_allocations[tag] += new_block_size - old_block_size;
                                } else if (old_block_size > new_block_size) {
                                    state.new_tagged_deallocations[tag] += old_block_size - new_block_size;
                                }
                                count_used(new_block_size, old_block_size);
                                new_block = block;
                            }
                        }
                    }
                }
            }
        }
#endif
        unlock();
        if (corrupt.corrupted) log_guard_corruption("yreallocate", &corrupt);
        if (budget_failed) {
            log_budget_failure(tag, new_size, used_for_tag, budget, budget_failed);
            return 0;
        }
        if (resized) {
            YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
            if (new_size > old_size) yzero_memory((u8*)block + old_size, new_size - old_size);
            memcpy(hdr->front_guard, ymem_front_guard_pattern, YMEM_GUARD_SIZE);
            debug_write_rear_guard(block, new_size);
            return new_block;
        }
    }
    new_block = allocate_raw(new_size, alignment, tag, file, line);
    if (!new_block) return 0;
    if (orig_seq) ((YMEM_DEBUG_HEADER*)new_block - 1)->alloc_seq = orig_seq;
    ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
    free_internal(block, !had_corruption);
    return new_block;
}

void* yreallocate_debug(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag, const char* file, u32 line) {
    return yreallocate_aligned_debug(block, old_size, new_size, 1, tag, file, line);
}

void* yreallocate(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag) {
    return yreallocate_aligned_debug(block, old_size, new_size, 1, tag, "<unknown>", 0);
}

void* yreallocate_aligned(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag) {
    return yreallocate_aligned_debug(block, old_size, new_size, alignment, tag, "<unknown>", 0);
}

#else  // !YMEMORY_DEBUG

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
#ifdef YPLATFORM_NONE
        return 0;
#else
        // Before the system is up, and only as aligned as the platform's memory is.
        void* block = platform_allocate(size, false);
        u32 count = ymem_load_relaxed(&early_block_count);
        if (block && count < MEMORY_MAX_EARLY_BLOCKS) {
            early_blocks[count] = block;
            ymem_store_relaxed(&early_block_count, count + 1U);
        }
        return block;
#endif
    }
    if (ymem_load_acquire(&state.is_locked)) {
        if (!lock()) return 0;
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(size, tag, locked_failed);
            return 0;
        }
        unlock();
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    u64 tag_budget = ymem_load_acquire(&state.tag_budgets[tag]);
    if (!tag_budget && state.small_enabled && size <= SMALL_MAX_SIZE && alignment <= TLSF_ALIGNMENT) {
        void* small = small_blocks_allocate(&state.small, size, (u8)tag);
        if (small) return small;
    }
#endif
    if (!lock()) return 0;
    if (ymem_load_relaxed(&state.is_locked)) {
        state.heap_stats.failed_count++;
        u32 locked_failed = ++state.locked_failed_count;
        unlock();
        log_locked_failure(size, tag, locked_failed);
        return 0;
    }
    u64 budget = ymem_load_relaxed(&state.tag_budgets[tag]);
    u64 used_for_tag = 0;
    if (budget) {
        used_for_tag = tag_usage_locked(tag);
        if (size > budget || used_for_tag > budget - size) {
            state.heap_stats.failed_count++;
            u32 budget_failed = ++state.tag_budget_failed[tag];
            unlock();
            log_budget_failure(tag, size, used_for_tag, budget, budget_failed);
            return 0;
        }
    }
    u64 block_size = 0;
    void* block = heap_allocate(size, alignment, (u8)tag, &block_size);
    u32 failed = 0;
    u32 budget_failed = 0;
    if (block) {
        if (budget && (block_size > budget || used_for_tag > budget - block_size)) {
            u64 dummy_size = 0;
            u8 dummy_tag = 0;
            heap_free(block, &dummy_size, &dummy_tag);
            block = 0;
            state.heap_stats.failed_count++;
            budget_failed = ++state.tag_budget_failed[tag];
        } else {
            count_allocated(block_size, (u8)tag);
            count_used(block_size, 0);
            state.heap_stats.total_allocations++;
        }
    } else {
        failed = ++state.heap_stats.failed_count;
    }
    unlock();
    if (budget_failed) {
        log_budget_failure(tag, size, used_for_tag, budget, budget_failed);
    } else if (failed && !(failed & (failed - 1))) {
        // The 1st, 2nd, 4th, 8th... time: it may be asked for again every frame.
        PRINT_ERROR("No memory for %llu bytes (tag %u, %u times so far).", (unsigned long long)size, (u32)tag, failed);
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
    if (is_running && ymem_load_acquire(&state.is_locked)) {
        if (!lock()) return 0;
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(new_size, tag, locked_failed);
            return 0;
        }
        unlock();
    }
    void* new_block = 0;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (is_running && state.small_enabled) {
        u64 old_block_size = 0;
        u8 old_tag = 0;
        if (small_blocks_get_info(&state.small, block, &old_block_size, &old_tag)) {
            if (old_tag == (u8)tag && !((uintptr_t)block & (alignment - 1)) &&
                new_size <= old_block_size && small_class_of(new_size) == small_class_of(old_block_size)) {
                if (new_size > old_size) yzero_memory((u8*)block + old_size, new_size - old_size);
                return block;
            }
            new_block = allocate(new_size, alignment, tag);
            if (!new_block) return 0;
            ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
            yfree(block);
            if (new_size > old_size) yzero_memory((u8*)new_block + old_size, new_size - old_size);
            return new_block;
        }
    }
#endif
    if (is_running && !((uintptr_t)block & (alignment - 1)) && lock()) {
        if (ymem_load_relaxed(&state.is_locked)) {
            state.heap_stats.failed_count++;
            u32 locked_failed = ++state.locked_failed_count;
            unlock();
            log_locked_failure(new_size, tag, locked_failed);
            return 0;
        }
        u64 old_block_size = 0;
        u64 new_block_size = 0;
        u8 old_tag = 0;
        if (heap_block_info(block, &old_block_size, &old_tag) && old_tag == (u8)tag) {
            u64 budget = ymem_load_relaxed(&state.tag_budgets[tag]);
            u64 used_for_tag = 0;
            if (budget && new_size > old_block_size) {
                used_for_tag = tag_usage_locked(tag);
                u64 delta = new_size - old_block_size;
                if (delta > budget || used_for_tag > budget - delta) {
                    state.heap_stats.failed_count++;
                    u32 budget_failed = ++state.tag_budget_failed[tag];
                    unlock();
                    log_budget_failure(tag, new_size, used_for_tag, budget, budget_failed);
                    return 0;
                }
            }
            if (heap_resize(block, new_size, &old_block_size, &new_block_size)) {
                u64 delta = new_block_size > old_block_size ? new_block_size - old_block_size : 0;
                if (budget && delta) {
                    if (!used_for_tag) used_for_tag = tag_usage_locked(tag);
                    if (delta > budget || used_for_tag > budget - delta) {
#ifndef YMEMORY_MALLOC
                        tlsf_resize_in_place(&state.heap, block, old_block_size);
#endif
                        state.heap_stats.failed_count++;
                        u32 budget_failed = ++state.tag_budget_failed[tag];
                        unlock();
                        log_budget_failure(tag, new_size, used_for_tag, budget, budget_failed);
                        return 0;
                    }
                }
                new_block = block;
                state.tagged_allocations[tag] += new_block_size - old_block_size;
                if (state.tagged_allocations[tag] > state.tag_peaks[tag]) {
                    state.tag_peaks[tag] = state.tagged_allocations[tag];
                }
                if (new_block_size > old_block_size) {
                    state.new_tagged_allocations[tag] += new_block_size - old_block_size;
                } else if (old_block_size > new_block_size) {
                    state.new_tagged_deallocations[tag] += old_block_size - new_block_size;
                }
                count_used(new_block_size, old_block_size);
            }
        }
        unlock();
    }
    if (!new_block) {
        new_block = allocate(new_size, alignment, tag);
        if (!new_block) return 0;
        ycopy_memory(new_block, block, old_size < new_size ? old_size : new_size);
        yfree(block);
    }
    if (new_size > old_size) yzero_memory((u8*)new_block + old_size, new_size - old_size);
    return new_block;
}

void* yallocate_debug(u64 size, E_MEMORY_TAG tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yallocate(size, tag);
}

void* yallocate_aligned_debug(u64 size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yallocate_aligned(size, alignment, tag);
}

void* yreallocate_debug(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yreallocate(block, old_size, new_size, tag);
}

void* yreallocate_aligned_debug(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yreallocate_aligned(block, old_size, new_size, alignment, tag);
}

void yfree(void* block) {
    if (!block) return;
    if (!is_running) {
#ifndef YPLATFORM_NONE
        early_block_remove(block);
        platform_free(block, false);
#endif
        return;
    }
#ifndef YPLATFORM_NONE
    if (ymem_load_relaxed(&early_block_count)) {
        if (!lock()) return;
        b8 was_early = early_block_remove(block);
        unlock();
        if (was_early) {
            platform_free(block, false);
            return;
        }
    }
#endif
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
    unlock();
    if (result == HEAP_FREE_TWICE) {
        PRINT_ERROR("yfree: the block at %p is free already.", block);
    } else if (result == HEAP_FREE_NOT_OURS) {
        PRINT_ERROR("yfree: the block at %p does not belong to the memory system.", block);
    }
}
#endif  // YMEMORY_DEBUG

void yallocate_report(u64 size, E_MEMORY_TAG tag) {
    if (!is_running || !lock()) return;
    count_allocated(size, (u8)tag);
    unlock();
}

void yfree_report(u64 size, E_MEMORY_TAG tag) {
    if (!is_running || !lock()) return;
    count_freed(size, (u8)tag);
    unlock();
}

void yreallocate_report(u64 old_size, u64 new_size, E_MEMORY_TAG tag) {
    yfree_report(old_size, tag);
    yallocate_report(new_size, tag);
}

b8 ymemory_get_size(void* block, u64* out_size, u8* out_tag) {
    if (!block || !is_running) return false;
#if YMEMORY_DEBUG
    if ((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) return false;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled && small_blocks_contains_address(&state.small, block)) {
        u8* candidate_raw = (u8*)block - sizeof(YMEM_DEBUG_HEADER);
        if (((uintptr_t)candidate_raw & ~((uintptr_t)SMALL_PAGE_SIZE - 1U)) !=
            ((uintptr_t)block & ~((uintptr_t)SMALL_PAGE_SIZE - 1U))) {
            return false;
        }
        u64 size = 0;
        u8 tag = 0;
        if (small_blocks_get_info(&state.small, candidate_raw, &size, &tag)) {
            const YMEM_DEBUG_HEADER* hdr = (const YMEM_DEBUG_HEADER*)candidate_raw;
            if (hdr->magic != YMEM_DEBUG_HEADER_MAGIC) return false;
            if (out_size) *out_size = size;
            if (out_tag) *out_tag = tag;
            return true;
        }
        return false;
    }
#endif
    if (!lock()) return false;
    b8 result = false;
    u64 size = 0;
    u8 tag = 0;
#if defined(YMEMORY_MALLOC)
    MALLOC_HEADER* node = malloc_find_by_user_ptr(block);
    if (node && ((const YMEM_DEBUG_HEADER*)block - 1)->magic == YMEM_DEBUG_HEADER_MAGIC) {
        size = node->size;
        tag = (u8)node->tag;
        result = true;
    }
#else
    MEMORY_REGION* region = region_of(block);
    if (region && (u8*)block >= region->start + sizeof(YMEM_DEBUG_HEADER)) {
        YMEM_DEBUG_HEADER* hdr = (YMEM_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YMEM_DEBUG_HEADER_MAGIC) {
            void* raw_block = hdr->raw_block;
            b8 raw_ok = raw_block && !((uintptr_t)raw_block & (TLSF_ALIGNMENT - 1U)) &&
                        region_of(raw_block) == region && (u8*)raw_block <= (u8*)hdr;
            if (raw_ok && raw_block != hdr) {
                YMEM_DEBUG_PAD pad;
                memcpy(&pad, raw_block, sizeof(pad));
                raw_ok = (pad.magic == YMEM_DEBUG_PAD_MAGIC) && ((u8*)raw_block + pad.offset == (u8*)hdr);
            }
            if (raw_ok) result = heap_block_info(raw_block, &size, &tag);
        }
    }
#endif
    unlock();
    if (out_size) *out_size = size;
    if (out_tag) *out_tag = tag;
    return result;
#else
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
    unlock();
    if (out_size) *out_size = size;
    if (out_tag) *out_tag = tag;
    return result;
#endif
}

void ymemory_heap_stats(MEMORY_HEAP_STATS* out_stats) {
    *out_stats = (MEMORY_HEAP_STATS){0};
    if (!is_running || !lock()) return;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        u64 small_used = small_stats.used;
#if YMEMORY_DEBUG
        small_used = small_used > state.quarantine_small_bytes ? small_used - state.quarantine_small_bytes : 0;
#endif
        u64 total_used = state.heap_stats.used + small_used;
        if (total_used > state.heap_stats.used_peak) state.heap_stats.used_peak = total_used;
        *out_stats = state.heap_stats;
        out_stats->used = total_used;
        out_stats->total_allocations += small_stats.total_allocations;
        unlock();
        return;
    }
#endif
    *out_stats = state.heap_stats;
    unlock();
}

#if YMEMORY_DEBUG
typedef struct DEBUG_CHECK_CTX {
    YMEM_CORRUPTION_INFO reports[YMEM_CHECK_REPORT_CAP];
    u32 report_count;
    u32 total_corrupted;
    b8 skip_slabs;
} DEBUG_CHECK_CTX;

static void debug_check_visit_block(void* user, void* raw_block, u64 raw_size, u8 tag) {
    DEBUG_CHECK_CTX* ctx = (DEBUG_CHECK_CTX*)user;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (ctx->skip_slabs && state.small_enabled && small_blocks_is_slab(&state.small, raw_block)) {
        return;
    }
#endif
    YMEM_DEBUG_HEADER* hdr = 0;
    void* user_ptr = 0;
    if (!debug_header_from_raw(raw_block, raw_size, &hdr, &user_ptr)) {
        ctx->total_corrupted++;
        if (ctx->report_count < YMEM_CHECK_REPORT_CAP) {
            ctx->reports[ctx->report_count++] = (YMEM_CORRUPTION_INFO){
                .user_ptr = raw_block,
                .file = "<corrupt>",
                .requested_size = raw_size,
                .line = 0,
                .tag = tag,
                .corrupted = true,
                .header_bad = true,
            };
        }
        return;
    }
    YMEM_CORRUPTION_INFO info;
    b8 ok = (hdr->magic == YMEM_DEBUG_QUARANTINED_MAGIC)
        ? debug_check_poison(hdr, raw_size, &info)
        : debug_check_block(hdr, raw_size, &info);
    if (!ok) {
        record_corruption_report(ctx->reports, &ctx->report_count, &ctx->total_corrupted, &info);
    }
}

typedef struct DEBUG_LEAK_CTX {
    YMEMORY_LEAK_SUMMARY* summary;
    YMEMORY_LEAK_ENTRY* entries;
    u32 max_entries;
    u32 entry_count;
    u32 min_seq;
    b8 has_min_seq;
    b8 skip_slabs;
} DEBUG_LEAK_CTX;

static void debug_leak_visit_block(void* user, void* raw_block, u64 raw_size, u8 tag) {
    DEBUG_LEAK_CTX* ctx = (DEBUG_LEAK_CTX*)user;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (ctx->skip_slabs && state.small_enabled && small_blocks_is_slab(&state.small, raw_block)) {
        return;
    }
#endif
    YMEM_DEBUG_HEADER* hdr = 0;
    void* user_ptr = 0;
    u64 leak_size = raw_size;
    const char* file = "<corrupt>";
    u32 line = 0;
    u8 leak_tag = tag < MEMORY_TAG_MAX_TAGS ? tag : (u8)MEMORY_TAG_UNKNOWN;
    if (debug_header_from_raw(raw_block, raw_size, &hdr, &user_ptr)) {
        if (hdr->magic == YMEM_DEBUG_QUARANTINED_MAGIC) return;
        if (ctx->has_min_seq) {
            u32 diff = hdr->alloc_seq - ctx->min_seq;
            if (!diff || diff >= 0x80000000U) return;
        }
        leak_size = hdr->requested_size;
        file = hdr->file;
        line = hdr->line;
        if (hdr->tag < MEMORY_TAG_MAX_TAGS) leak_tag = hdr->tag;
    } else {
        if (ctx->has_min_seq) return;
        user_ptr = raw_block;
    }
    if (ctx->summary) {
        ctx->summary->leak_count++;
        ctx->summary->leak_bytes += leak_size;
        ctx->summary->tag_bytes[leak_tag] += leak_size;
        ctx->summary->tag_counts[leak_tag]++;
    }
    if (ctx->entries && ctx->entry_count < ctx->max_entries) {
        ctx->entries[ctx->entry_count++] = (YMEMORY_LEAK_ENTRY){
            .block = user_ptr,
            .size = leak_size,
            .file = file,
            .line = line,
            .tag = leak_tag,
        };
    }
}
#endif

b8 ymemory_check(void) {
    if (!is_running || !lock()) return false;
    b8 result = true;
#if YMEMORY_DEBUG
    DEBUG_CHECK_CTX check_ctx = {0};
#endif
#ifndef YMEMORY_MALLOC
#if YMEMORY_DEBUG
    u64 q_tlsf = state.quarantine_tlsf_bytes;
#else
    u64 q_tlsf = 0;
#endif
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
            result = (tlsf_used >= slab_tlsf_bytes + q_tlsf) &&
                     (tlsf_used - slab_tlsf_bytes - q_tlsf == state.heap_stats.used) &&
                     (small_used == small_stats.used);
        }
    } else
#endif
    {
        result = result && (tlsf_used >= q_tlsf) && (tlsf_used - q_tlsf == state.heap_stats.used);
    }
#if YMEMORY_DEBUG
    if (result) {
        check_ctx.skip_slabs = true;
        for (u32 i = 0; i < state.heap_stats.region_count; ++i) {
            tlsf_visit_region(state.regions[i].start, debug_check_visit_block, &check_ctx);
        }
#ifdef YMEMORY_USE_SMALL_BLOCKS
        if (state.small_enabled) {
            check_ctx.skip_slabs = false;
            small_blocks_visit(&state.small, debug_check_visit_block, &check_ctx);
        }
#endif
        if (check_ctx.total_corrupted > 0) result = false;
    }
#endif
#elif YMEMORY_DEBUG
    check_ctx.skip_slabs = false;
    for (MALLOC_HEADER* node = state.malloc_head; node; node = node->next) {
        if (node->block) {
            debug_check_visit_block(&check_ctx, node->block, node->size, (u8)node->tag);
        }
    }
    if (check_ctx.total_corrupted > 0) result = false;
#endif
    unlock();
#if YMEMORY_DEBUG
    if (check_ctx.total_corrupted > 0) {
        log_corruption_reports("ymemory_check", check_ctx.reports, check_ctx.report_count, check_ctx.total_corrupted);
    }
#endif
    return result;
}

static u32 collect_leaks_internal(b8 has_min_seq, u32 min_seq, YMEMORY_LEAK_SUMMARY* out_summary,
                                  YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries) {
    if (out_summary) memset(out_summary, 0, sizeof(*out_summary));
    if (!is_running || !lock()) return 0;
#if YMEMORY_DEBUG
    DEBUG_LEAK_CTX leak_ctx = {
        .summary = out_summary,
        .entries = out_entries,
        .max_entries = max_entries,
        .entry_count = 0,
        .min_seq = min_seq,
        .has_min_seq = has_min_seq,
        .skip_slabs = true,
    };
#ifdef YMEMORY_MALLOC
    leak_ctx.skip_slabs = false;
    for (MALLOC_HEADER* node = state.malloc_head; node; node = node->next) {
        if (node->block) {
            debug_leak_visit_block(&leak_ctx, node->block, node->size, (u8)node->tag);
        }
    }
#else
    for (u32 i = 0; i < state.heap_stats.region_count; ++i) {
        tlsf_visit_region(state.regions[i].start, debug_leak_visit_block, &leak_ctx);
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        leak_ctx.skip_slabs = false;
        small_blocks_visit(&state.small, debug_leak_visit_block, &leak_ctx);
    }
#endif
#endif
    unlock();
    return leak_ctx.entry_count;
#else
    (void)has_min_seq;
    (void)min_seq;
    (void)out_entries;
    (void)max_entries;
    if (out_summary) {
        u64 count = state.alloc_count;
        u64 bytes = 0;
        for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
            out_summary->tag_bytes[i] = state.tagged_allocations[i];
            bytes += state.tagged_allocations[i];
        }
#ifdef YMEMORY_USE_SMALL_BLOCKS
        if (state.small_enabled) {
            SMALL_STATS small_stats;
            small_blocks_stats(&state.small, &small_stats);
            count += small_stats.alloc_count;
            for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
                out_summary->tag_bytes[i] += small_stats.tagged[i];
                bytes += small_stats.tagged[i];
            }
        }
#endif
        out_summary->leak_count = count;
        out_summary->leak_bytes = bytes;
    }
    unlock();
    return 0;
#endif
}

u32 ymemory_collect_leaks(YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries) {
    return collect_leaks_internal(false, 0, out_summary, out_entries, max_entries);
}

YMEMORY_CHECKPOINT ymemory_checkpoint_begin(void) {
    YMEMORY_CHECKPOINT cp = {0};
    if (!is_running || !lock()) return cp;
#if YMEMORY_DEBUG
    cp.seq = ymem_load_relaxed(&state.debug_alloc_seq);
#endif
    u64 count = state.alloc_count;
    u64 used = state.heap_stats.used;
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        u64 small_used = small_stats.used;
        u64 small_count = small_stats.alloc_count;
#if YMEMORY_DEBUG
        small_used = small_used > state.quarantine_small_bytes ? small_used - state.quarantine_small_bytes : 0;
        small_count = small_count > state.quarantine_small_count ? small_count - state.quarantine_small_count : 0;
#endif
        used += small_used;
        count += small_count;
    }
#endif
    unlock();
    cp.alloc_count = count;
    cp.used_bytes = used;
    return cp;
}

u32 ymemory_checkpoint_diff(const YMEMORY_CHECKPOINT* checkpoint, YMEMORY_LEAK_SUMMARY* out_summary,
                            YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries) {
    if (!checkpoint) {
        if (out_summary) memset(out_summary, 0, sizeof(*out_summary));
        return 0;
    }
#if YMEMORY_DEBUG
    return collect_leaks_internal(true, checkpoint->seq, out_summary, out_entries, max_entries);
#else
    (void)out_entries;
    (void)max_entries;
    YMEMORY_LEAK_SUMMARY cur = {0};
    (void)collect_leaks_internal(false, 0, &cur, 0, 0);
    if (out_summary) {
        memset(out_summary, 0, sizeof(*out_summary));
        out_summary->leak_count = cur.leak_count > checkpoint->alloc_count ? cur.leak_count - checkpoint->alloc_count : 0;
        out_summary->leak_bytes = cur.leak_bytes > checkpoint->used_bytes ? cur.leak_bytes - checkpoint->used_bytes : 0;
    }
    return 0;
#endif
}

b8 ymemory_checkpoint_end(const YMEMORY_CHECKPOINT* checkpoint, const char* label) {
    if (!checkpoint) return true;
    YMEMORY_LEAK_SUMMARY summary = {0};
    YMEMORY_LEAK_ENTRY entries[32];
    u32 count = ymemory_checkpoint_diff(checkpoint, &summary, entries, 32);
    if (summary.leak_count == 0) return true;
    const char* name = label ? label : "unnamed";
    PRINT_WARNING("[MEMORY] Checkpoint '%s' leaked %llu allocation(s), %llu bytes.",
                  name, (unsigned long long)summary.leak_count, (unsigned long long)summary.leak_bytes);
    for (u32 i = 0; i < count; ++i) {
        const char* file = entries[i].file ? entries[i].file : "<unknown>";
        PRINT_WARNING("[MEMORY]   #%u: %p (%llu bytes, tag %s) at %s:%u",
                      i + 1U, entries[i].block, (unsigned long long)entries[i].size,
                      ymemory_tag_name((E_MEMORY_TAG)entries[i].tag),
                      file, entries[i].line);
    }
    if (summary.leak_count > count) {
        PRINT_WARNING("[MEMORY]   ... and %llu more allocation(s) omitted.",
                      (unsigned long long)(summary.leak_count - count));
    }
    return false;
}

void ymemory_quarantine_flush(void) {
#if YMEMORY_DEBUG
    if (!is_running || !lock()) return;
    void* small_to_free[YMEM_QUARANTINE_SLOTS];
    u32 small_count = 0;
    YMEM_CORRUPTION_INFO q_reports[YMEM_CHECK_REPORT_CAP];
    u32 q_report_count = 0;
    u32 q_total_corrupted = 0;
    quarantine_flush_all_locked(small_to_free, &small_count, q_reports, &q_report_count, &q_total_corrupted);
    unlock();
    quarantine_free_small_list(small_to_free, small_count);
    if (q_total_corrupted > 0) {
        log_corruption_reports("ymemory_quarantine", q_reports, q_report_count, q_total_corrupted);
    }
#endif
}

void ymemory_set_quarantine_enabled(b8 enabled) {
#if YMEMORY_DEBUG
    if (!is_running || !lock()) return;
    state.quarantine_enabled = enabled ? true : false;
    void* small_to_free[YMEM_QUARANTINE_SLOTS];
    u32 small_count = 0;
    YMEM_CORRUPTION_INFO q_reports[YMEM_CHECK_REPORT_CAP];
    u32 q_report_count = 0;
    u32 q_total_corrupted = 0;
    if (!enabled) {
        quarantine_flush_all_locked(small_to_free, &small_count, q_reports, &q_report_count, &q_total_corrupted);
    }
    unlock();
    quarantine_free_small_list(small_to_free, small_count);
    if (q_total_corrupted > 0) {
        log_corruption_reports("ymemory_quarantine", q_reports, q_report_count, q_total_corrupted);
    }
#else
    (void)enabled;
#endif
}

b8 ymemory_is_quarantine_enabled(void) {
#if YMEMORY_DEBUG
    if (!is_running || !lock()) return false;
    b8 enabled = state.quarantine_enabled;
    unlock();
    return enabled;
#else
    return false;
#endif
}

const char* ymemory_tag_name(E_MEMORY_TAG tag) {
    if ((u32)tag >= MEMORY_TAG_MAX_TAGS) return "UNKNOWN";
    return memory_tag_short_strings[tag];
}

u64 ymemory_get_tag_peak(E_MEMORY_TAG tag) {
    if (!is_running || (u32)tag >= MEMORY_TAG_MAX_TAGS || !lock()) return 0;
    u64 cur = tag_usage_locked(tag);
    if (cur > state.tag_peaks[tag]) state.tag_peaks[tag] = cur;
    u64 peak = state.tag_peaks[tag];
    unlock();
    return peak;
}

void ymemory_history_record(void) {
#if YMEMORY_HISTORY_CAPACITY > 0
    if (!is_running || !lock()) return;
    YMEMORY_SNAPSHOT snap = {0};
    snap.total_used = state.heap_stats.used;
    snap.total_reserved = state.heap_stats.reserved;
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        snap.tag_used[i] = state.tagged_allocations[i];
    }
#ifdef YMEMORY_USE_SMALL_BLOCKS
    if (state.small_enabled) {
        SMALL_STATS small_stats;
        small_blocks_stats(&state.small, &small_stats);
        u64 small_used = small_stats.used;
#if YMEMORY_DEBUG
        small_used = small_used > state.quarantine_small_bytes ? small_used - state.quarantine_small_bytes : 0;
#endif
        snap.total_used += small_used;
        for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
            u64 st = small_stats.tagged[i];
#if YMEMORY_DEBUG
            st = st > state.quarantine_small_tagged[i] ? st - state.quarantine_small_tagged[i] : 0;
#endif
            snap.tag_used[i] += st;
        }
    }
#endif
    if (snap.total_used > state.heap_stats.used_peak) {
        state.heap_stats.used_peak = snap.total_used;
    }
    snap.total_peak = state.heap_stats.used_peak;
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        if (snap.tag_used[i] > state.tag_peaks[i]) {
            state.tag_peaks[i] = snap.tag_used[i];
        }
    }
    state.history[state.history_head] = snap;
    state.history_head = (state.history_head + 1U) % YMEMORY_HISTORY_CAPACITY;
    if (state.history_count < YMEMORY_HISTORY_CAPACITY) {
        state.history_count++;
    }
    unlock();
#endif
}

void ymemory_history_clear(void) {
#if YMEMORY_HISTORY_CAPACITY > 0
    if (!is_running || !lock()) return;
    state.history_head = 0;
    state.history_count = 0;
    unlock();
#endif
}

u32 ymemory_history_count(void) {
#if YMEMORY_HISTORY_CAPACITY > 0
    if (!is_running || !lock()) return 0;
    u32 count = state.history_count;
    unlock();
    return count;
#else
    return 0;
#endif
}

u32 ymemory_history_capacity(void) {
    return (u32)YMEMORY_HISTORY_CAPACITY;
}

b8 ymemory_history_get(u32 index, YMEMORY_SNAPSHOT* out_snapshot) {
#if YMEMORY_HISTORY_CAPACITY > 0
    if (!out_snapshot || !is_running || !lock()) return false;
    if (index >= state.history_count) {
        unlock();
        return false;
    }
    u32 oldest = (state.history_head + YMEMORY_HISTORY_CAPACITY - state.history_count) % YMEMORY_HISTORY_CAPACITY;
    u32 slot = (oldest + index) % YMEMORY_HISTORY_CAPACITY;
    *out_snapshot = state.history[slot];
    unlock();
    return true;
#else
    (void)index;
    (void)out_snapshot;
    return false;
#endif
}

u32 ymemory_history_copy(YMEMORY_SNAPSHOT* out_snapshots, u32 max_count) {
#if YMEMORY_HISTORY_CAPACITY > 0
    if (!out_snapshots || !max_count || !is_running || !lock()) return 0;
    u32 n = state.history_count < max_count ? state.history_count : max_count;
    u32 oldest = (state.history_head + YMEMORY_HISTORY_CAPACITY - n) % YMEMORY_HISTORY_CAPACITY;
    for (u32 i = 0; i < n; ++i) {
        out_snapshots[i] = state.history[(oldest + i) % YMEMORY_HISTORY_CAPACITY];
    }
    unlock();
    return n;
#else
    (void)out_snapshots;
    (void)max_count;
    return 0;
#endif
}

void* yzero_memory(void* block, u64 size) {
#ifdef YPLATFORM_NONE
    return memset(block, 0, (size_t)size);
#else
    return platform_zero_memory(block, size);
#endif
}

void* ycopy_memory(void* dest, const void* source, u64 size) {
#ifdef YPLATFORM_NONE
    return memcpy(dest, source, (size_t)size);
#else
    return platform_copy_memory(dest, source, size);
#endif
}

void* yset_memory(void* dest, i32 value, u64 size) {
#ifdef YPLATFORM_NONE
    return memset(dest, value, (size_t)size);
#else
    return platform_set_memory(dest, value, size);
#endif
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
            u64 st = small_stats.tagged[i];
#if YMEMORY_DEBUG
            st = st > state.quarantine_small_tagged[i] ? st - state.quarantine_small_tagged[i] : 0;
#endif
            tagged[i] += st;
            added[i] += small_added[i];
            removed[i] += small_removed[i];
        }
        u64 small_used = small_stats.used;
#if YMEMORY_DEBUG
        small_used = small_used > state.quarantine_small_bytes ? small_used - state.quarantine_small_bytes : 0;
#endif
        u64 total_used = state.heap_stats.used + small_used;
        if (total_used > state.heap_stats.used_peak) state.heap_stats.used_peak = total_used;
        stats = state.heap_stats;
        stats.used = total_used;
    } else
#endif
    {
        stats = state.heap_stats;
    }
    unlock();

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
        u64 small_count = small_stats.alloc_count;
#if YMEMORY_DEBUG
        small_count = small_count > state.quarantine_small_count ? small_count - state.quarantine_small_count : 0;
#endif
        count += small_count;
    }
#endif
    unlock();
    return count;
}

u64 ymemory_get_tag_usage(E_MEMORY_TAG tag) {
    if (!is_running || (u32)tag >= MEMORY_TAG_MAX_TAGS || !lock()) return 0;
    u64 usage = tag_usage_locked(tag);
    unlock();
    return usage;
}

u64 ymemory_get_renderer_usage(void) {
    return ymemory_get_tag_usage(MEMORY_TAG_RENDERER) +
           ymemory_get_tag_usage(MEMORY_TAG_VULKAN) +
           ymemory_get_tag_usage(MEMORY_TAG_WEBGPU) +
           ymemory_get_tag_usage(MEMORY_TAG_TEXTURE) +
           ymemory_get_tag_usage(MEMORY_TAG_MATERIAL_INSTANCE);
}
