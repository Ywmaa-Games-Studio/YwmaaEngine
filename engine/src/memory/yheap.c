#define YHEAP_NO_DEBUG_MACROS
#include "memory/yheap.h"

#include "core/logger.h"

#ifndef YPLATFORM_NONE
#include "platform/platform.h"
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Nothing is logged while a heap's mutex is held: whoever writes the line may allocate.

#if YMEMORY_DEBUG
#define YHEAP_DEBUG_HEADER_MAGIC 0x59484442U  // "YHDB"
#define YHEAP_DEBUG_PAD_MAGIC    0x59485044U  // "YHPD"
#define YHEAP_DEBUG_FREED_MAGIC  0x59484652U  // "YHFR"
#define YHEAP_GUARD_SIZE         8U
#define YHEAP_POISON_BYTE        0xDDU
#define YHEAP_LEAK_LOG_CAP       32U
#define YHEAP_CHECK_REPORT_CAP   16U

static const u8 yheap_front_guard_pattern[YHEAP_GUARD_SIZE] = {0xFD, 0xCA, 0xFE, 0xBA, 0xBE, 0xDE, 0xAD, 0xFD};
static const u8 yheap_rear_guard_pattern[YHEAP_GUARD_SIZE]  = {0xFE, 0xAD, 0xF0, 0x0D, 0xBA, 0xAD, 0xC0, 0xDE};

typedef struct YHEAP_DEBUG_HEADER {
    void* raw_block;
    const char* file;
    u64 requested_size;
    u32 magic;
    u32 line;
    u8 tag;
    u8 pad[7];
    u8 front_guard[YHEAP_GUARD_SIZE];
} YHEAP_DEBUG_HEADER;

typedef struct YHEAP_DEBUG_PAD {
    u32 magic;
    u32 offset;
} YHEAP_DEBUG_PAD;

typedef struct YHEAP_CORRUPTION_INFO {
    void* user_ptr;
    const char* file;
    u64 requested_size;
    u32 line;
    u8 tag;
    b8 corrupted;
    b8 header_bad;
    b8 front_bad;
    b8 rear_bad;
} YHEAP_CORRUPTION_INFO;

STATIC_ASSERT(offsetof(YHEAP_DEBUG_HEADER, magic) >= sizeof(void*) * 2, "magic must survive TLSF free-list link writes.");
STATIC_ASSERT(sizeof(YHEAP_DEBUG_HEADER) % TLSF_ALIGNMENT == 0, "YHEAP_DEBUG_HEADER must preserve TLSF_ALIGNMENT.");
STATIC_ASSERT(offsetof(YHEAP_DEBUG_HEADER, front_guard) + YHEAP_GUARD_SIZE == sizeof(YHEAP_DEBUG_HEADER), "front_guard must sit immediately before user memory.");
STATIC_ASSERT(sizeof(YHEAP_DEBUG_PAD) <= TLSF_ALIGNMENT, "YHEAP_DEBUG_PAD must fit in minimum alignment gap.");
#endif

static YHEAP* registered_areas[YHEAP_MAX_AREAS];

static b8 heap_lock(YHEAP* heap) {
#ifdef YHEAP_HAS_MUTEX
    if (heap->has_mutex) {
        if (ymutex_lock(&heap->mutex)) return true;
        PRINT_ERROR("yheap '%s': error obtaining mutex lock.", heap->name);
        return false;
    }
#else
    (void)heap;
#endif
    return true;
}

static void heap_unlock(YHEAP* heap) {
#ifdef YHEAP_HAS_MUTEX
    if (heap->has_mutex) ymutex_unlock(&heap->mutex);
#else
    (void)heap;
#endif
}

static void log_locked_failure(const char* name, u64 size, u8 tag, u32 failed) {
    if (failed && !(failed & (failed - 1))) {
        PRINT_ERROR("yheap '%s': locked, refused %llu bytes (tag %u, %u times so far).",
                    name, (unsigned long long)size, (u32)tag, failed);
    }
}

static void log_oom_failure(const char* name, u64 size, u8 tag, u32 failed) {
    if (failed && !(failed & (failed - 1))) {
        PRINT_ERROR("yheap '%s': no memory for %llu bytes (tag %u, %u times so far).",
                    name, (unsigned long long)size, (u32)tag, failed);
    }
}

static void copy_name(char dst[YHEAP_NAME_MAX], const char* src) {
    if (!src || !src[0]) {
        dst[0] = 0;
        return;
    }
    size_t len = strlen(src);
    if (len >= YHEAP_NAME_MAX) len = YHEAP_NAME_MAX - 1;
    memcpy(dst, src, len);
    dst[len] = 0;
}

static const char* display_name(const YHEAP* heap) {
    return heap->name[0] ? heap->name : "unnamed";
}

static void* backing_alloc(const YHEAP* heap, u64 size) {
    if (heap->config.grow_allocate && heap->config.grow_free) {
        return heap->config.grow_allocate(heap->config.user_data, size);
    }
#ifndef YPLATFORM_NONE
    return platform_allocate(size, false);
#else
    (void)size;
    return 0;
#endif
}

static void backing_free(const YHEAP* heap, void* memory, u64 size) {
    if (!memory) return;
    if (heap->config.grow_allocate && heap->config.grow_free) {
        heap->config.grow_free(heap->config.user_data, memory, size);
        return;
    }
#ifndef YPLATFORM_NONE
    (void)size;
    platform_free(memory, false);
#else
    (void)size;
#endif
}

// First region that starts behind `address`.
static u32 region_after(const YHEAP* heap, const void* address) {
    u32 low = 0;
    u32 high = heap->stats.region_count;
    while (low < high) {
        u32 middle = (low + high) / 2;
        if (heap->regions[middle].start <= (const u8*)address) low = middle + 1;
        else high = middle;
    }
    return low;
}

static YHEAP_REGION* region_of(YHEAP* heap, const void* address) {
    u32 index = region_after(heap, address);
    if (!index) return 0;
    YHEAP_REGION* region = &heap->regions[index - 1];
    return (u64)((const u8*)address - region->start) < region->size ? region : 0;
}

static b8 region_add_locked(YHEAP* heap, void* memory, u64 size, b8 is_owned, b8 is_kept) {
    if (heap->stats.region_count == YHEAP_MAX_REGIONS || !tlsf_add_region(&heap->tlsf, memory, size)) {
        return false;
    }
    u32 index = region_after(heap, memory);
    memmove(&heap->regions[index + 1], &heap->regions[index], sizeof(YHEAP_REGION) * (heap->stats.region_count - index));
    heap->regions[index] = (YHEAP_REGION){
        .start = (u8*)memory,
        .size = size,
        .is_owned = is_owned,
        .is_kept = is_kept,
    };
    heap->stats.region_count++;
    heap->stats.reserved += size;
    if (heap->stats.reserved > heap->stats.reserved_peak) {
        heap->stats.reserved_peak = heap->stats.reserved;
    }
    return true;
}

static void region_release_locked(YHEAP* heap, YHEAP_REGION* region) {
    YHEAP_REGION released = *region;
    if (!tlsf_remove_region(&heap->tlsf, released.start)) return;
    u32 index = (u32)(region - heap->regions);
    heap->stats.region_count--;
    heap->stats.reserved -= released.size;
    memmove(region, region + 1, sizeof(YHEAP_REGION) * (heap->stats.region_count - index));
    if (released.is_owned) {
        backing_free(heap, released.start, released.size);
    }
}

static void region_emptied_locked(YHEAP* heap, YHEAP_REGION* region) {
    if (region->is_kept || !region->is_owned) return;
    // Keep at most one spare empty owned region of the usual size.
    b8 is_usual = region->size <= heap->config.growth_size || region->size <= heap->stats.reserved / 4;
    for (u32 i = 0; i < heap->stats.region_count && is_usual; ++i) {
        YHEAP_REGION* other = &heap->regions[i];
        if (other != region && !other->is_kept && other->is_owned && tlsf_region_is_empty(other->start)) {
            is_usual = false;
        }
    }
    if (!is_usual) {
        region_release_locked(heap, region);
    }
}

static b8 heap_can_grow(const YHEAP* heap) {
    if (heap->config.grow_allocate && heap->config.grow_free) return true;
#ifdef YPLATFORM_NONE
    return false;
#else
    return true;
#endif
}

static b8 grow_locked(YHEAP* heap, u64 size, u64 alignment) {
    if (!heap_can_grow(heap)) return false;
    u64 needed = tlsf_region_size_for(size, alignment);
    if (!needed) return false;
    u64 reserved = heap->stats.reserved;
    u64 wanted = heap->config.growth_size > reserved / 4 ? heap->config.growth_size : reserved / 4;
    if (wanted < needed) wanted = needed;
    if (heap->config.max_size) {
        u64 left = heap->config.max_size > reserved ? heap->config.max_size - reserved : 0;
        if (needed > left) return false;
        if (wanted > left) wanted = left;
    }
    void* memory = backing_alloc(heap, wanted);
    if (!memory && wanted > needed) {
        wanted = needed;
        memory = backing_alloc(heap, wanted);
    }
    if (!memory) return false;
    if (!region_add_locked(heap, memory, wanted, true, false)) {
        backing_free(heap, memory, wanted);
        return false;
    }
    heap->stats.growth_count++;
    return true;
}

static void* yheap_alloc_cb(void* context, u64 size, u64 alignment, u8 tag) {
    return yheap_allocate_debug((YHEAP*)context, size, alignment, tag, "<unknown>", 0);
}

static void* yheap_alloc_debug_cb(void* context, u64 size, u64 alignment, u8 tag, const char* file, u32 line) {
    return yheap_allocate_debug((YHEAP*)context, size, alignment, tag, file, line);
}

static void* yheap_realloc_cb(void* context, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    return yheap_reallocate_debug((YHEAP*)context, block, old_size, new_size, alignment, tag, "<unknown>", 0);
}

static void* yheap_realloc_debug_cb(void* context, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line) {
    return yheap_reallocate_debug((YHEAP*)context, block, old_size, new_size, alignment, tag, file, line);
}

static void yheap_free_cb(void* context, void* block, u64 old_size) {
    (void)old_size;
    yheap_free((YHEAP*)context, block);
}

static const ALLOCATOR_VTABLE yheap_vtable = {
    .allocate = yheap_alloc_cb,
    .reallocate = yheap_realloc_cb,
    .free = yheap_free_cb,
    .allocate_debug = yheap_alloc_debug_cb,
    .reallocate_debug = yheap_realloc_debug_cb,
};

ALLOCATOR allocator_yheap(YHEAP* heap, E_MEMORY_TAG default_tag) {
    return (ALLOCATOR){
        .vtable = heap ? &yheap_vtable : 0,
        .context = heap,
        .default_tag = (u8)default_tag,
    };
}

b8 yheap_create(const YHEAP_CONFIG* config, YHEAP* out_heap) {
    if (!config || !out_heap) return false;
    if (config->block && !config->initial_size) {
        PRINT_ERROR("yheap_create '%s': initial_size is required when block is provided.",
                    config->name ? config->name : "unnamed");
        return false;
    }
    if ((config->grow_allocate && !config->grow_free) || (!config->grow_allocate && config->grow_free)) {
        PRINT_ERROR("yheap_create '%s': grow_allocate and grow_free must both be set or both NULL.",
                    config->name ? config->name : "unnamed");
        return false;
    }

    memset(out_heap, 0, sizeof(YHEAP));
    out_heap->config = *config;
    copy_name(out_heap->name, config->name);

    if (out_heap->config.block && !out_heap->config.max_size) {
        out_heap->config.max_size = out_heap->config.initial_size;
    }
    if (!out_heap->config.initial_size) {
        out_heap->config.initial_size = out_heap->config.growth_size ? out_heap->config.growth_size : KIBIBYTES(64);
    }
    if (out_heap->config.max_size && out_heap->config.initial_size > out_heap->config.max_size) {
        out_heap->config.initial_size = out_heap->config.max_size;
    }
    if (!out_heap->config.growth_size) {
        out_heap->config.growth_size = out_heap->config.initial_size ? out_heap->config.initial_size : KIBIBYTES(64);
    }

#ifdef YHEAP_HAS_MUTEX
    if (out_heap->config.thread_safe) {
        if (!ymutex_create(&out_heap->mutex)) {
            PRINT_ERROR("yheap_create '%s': unable to create mutex.", display_name(out_heap));
            memset(out_heap, 0, sizeof(YHEAP));
            return false;
        }
        out_heap->has_mutex = true;
    }
#endif

    tlsf_create(&out_heap->tlsf);
    b8 is_owned = !out_heap->config.block;
    void* memory = is_owned ? backing_alloc(out_heap, out_heap->config.initial_size) : out_heap->config.block;
    if (!memory || !region_add_locked(out_heap, memory, out_heap->config.initial_size, is_owned, true)) {
        if (is_owned && memory) backing_free(out_heap, memory, out_heap->config.initial_size);
#ifdef YHEAP_HAS_MUTEX
        if (out_heap->has_mutex) ymutex_destroy(&out_heap->mutex);
#endif
        PRINT_ERROR("yheap_create '%s': failed to initialize region of %llu bytes.",
                    display_name(out_heap), (unsigned long long)out_heap->config.initial_size);
        memset(out_heap, 0, sizeof(YHEAP));
        return false;
    }

    out_heap->is_initialized = true;
    return true;
}

#if YMEMORY_DEBUG
static const char* yheap_debug_file(const char* file) {
    return file ? file : "<unknown>";
}

static void yheap_debug_write_rear_guard(void* user_ptr, u64 requested_size) {
    memcpy((u8*)user_ptr + (size_t)requested_size, yheap_rear_guard_pattern, YHEAP_GUARD_SIZE);
}

static b8 yheap_debug_calc_raw_size(u64 size, u64 alignment, u64* out_raw_size) {
    u64 eff_align = alignment > TLSF_ALIGNMENT ? alignment : (u64)TLSF_ALIGNMENT;
    u64 extra_align = eff_align > TLSF_ALIGNMENT ? (eff_align - TLSF_ALIGNMENT) : 0;
    u64 overhead = (u64)sizeof(YHEAP_DEBUG_HEADER) + YHEAP_GUARD_SIZE;
    if (extra_align > UINT64_MAX - overhead) return false;
    overhead += extra_align;
    if (size > UINT64_MAX - overhead) return false;
    *out_raw_size = overhead + size;
    return true;
}

static void* yheap_debug_init_block(void* raw_block, u64 size, u64 alignment, u8 tag, const char* file, u32 line) {
    u64 eff_align = alignment > TLSF_ALIGNMENT ? alignment : (u64)TLSF_ALIGNMENT;
    uintptr_t start = (uintptr_t)raw_block + sizeof(YHEAP_DEBUG_HEADER);
    uintptr_t user_addr = (start + (uintptr_t)eff_align - 1U) & ~((uintptr_t)eff_align - 1U);
    YHEAP_DEBUG_HEADER* hdr = (YHEAP_DEBUG_HEADER*)(user_addr - sizeof(YHEAP_DEBUG_HEADER));
    if ((void*)hdr != raw_block) {
        u32 pad_offset = (u32)((u8*)hdr - (u8*)raw_block);
        YHEAP_DEBUG_PAD pad = {.magic = YHEAP_DEBUG_PAD_MAGIC, .offset = pad_offset};
        memcpy(raw_block, &pad, sizeof(pad));
        if (pad_offset > sizeof(YHEAP_DEBUG_PAD)) {
            memset((u8*)raw_block + sizeof(YHEAP_DEBUG_PAD), 0, (size_t)(pad_offset - sizeof(YHEAP_DEBUG_PAD)));
        }
    }
    hdr->raw_block = raw_block;
    hdr->file = file;
    hdr->requested_size = size;
    hdr->magic = YHEAP_DEBUG_HEADER_MAGIC;
    hdr->line = line;
    hdr->tag = tag;
    memset(hdr->pad, 0, sizeof(hdr->pad));
    memcpy(hdr->front_guard, yheap_front_guard_pattern, YHEAP_GUARD_SIZE);
    void* user_ptr = (void*)user_addr;
    memset(user_ptr, 0, (size_t)size);
    yheap_debug_write_rear_guard(user_ptr, size);
    return user_ptr;
}

static b8 yheap_debug_header_from_raw(void* raw_block, u64 raw_size, YHEAP_DEBUG_HEADER** out_hdr, void** out_user) {
    if (!raw_block || raw_size < sizeof(YHEAP_DEBUG_HEADER) + YHEAP_GUARD_SIZE) return false;
    YHEAP_DEBUG_HEADER* hdr = (YHEAP_DEBUG_HEADER*)raw_block;
    if (hdr->magic == YHEAP_DEBUG_HEADER_MAGIC && hdr->raw_block == raw_block) {
        if (hdr->requested_size > raw_size - sizeof(YHEAP_DEBUG_HEADER) - YHEAP_GUARD_SIZE) return false;
        if (out_hdr) *out_hdr = hdr;
        if (out_user) *out_user = (void*)(hdr + 1);
        return true;
    }
    YHEAP_DEBUG_PAD pad;
    memcpy(&pad, raw_block, sizeof(pad));
    if (pad.magic != YHEAP_DEBUG_PAD_MAGIC) return false;
    if (pad.offset < sizeof(YHEAP_DEBUG_PAD) || (pad.offset & (TLSF_ALIGNMENT - 1U)) != 0) return false;
    if ((u64)pad.offset > raw_size - sizeof(YHEAP_DEBUG_HEADER) - YHEAP_GUARD_SIZE) return false;
    hdr = (YHEAP_DEBUG_HEADER*)((u8*)raw_block + pad.offset);
    if (hdr->magic != YHEAP_DEBUG_HEADER_MAGIC || hdr->raw_block != raw_block) return false;
    u64 prefix = (u64)pad.offset + sizeof(YHEAP_DEBUG_HEADER);
    if (prefix + YHEAP_GUARD_SIZE > raw_size || hdr->requested_size > raw_size - prefix - YHEAP_GUARD_SIZE) return false;
    if (out_hdr) *out_hdr = hdr;
    if (out_user) *out_user = (void*)(hdr + 1);
    return true;
}

static b8 yheap_debug_check_block(const YHEAP_DEBUG_HEADER* hdr, u64 raw_size, YHEAP_CORRUPTION_INFO* out_info) {
    *out_info = (YHEAP_CORRUPTION_INFO){0};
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
    if (hdr->magic != YHEAP_DEBUG_HEADER_MAGIC || (u8*)hdr < (u8*)hdr->raw_block) {
        out_info->corrupted = true;
        out_info->header_bad = true;
        return false;
    }
    u64 prefix = (u64)(user_ptr - (u8*)hdr->raw_block);
    if (prefix > raw_size || raw_size - prefix < YHEAP_GUARD_SIZE ||
        hdr->requested_size > raw_size - prefix - YHEAP_GUARD_SIZE) {
        out_info->corrupted = true;
        out_info->header_bad = true;
        return false;
    }
    if (memcmp(hdr->front_guard, yheap_front_guard_pattern, YHEAP_GUARD_SIZE) != 0) {
        out_info->corrupted = true;
        out_info->front_bad = true;
    }
    if (memcmp(user_ptr + (size_t)hdr->requested_size, yheap_rear_guard_pattern, YHEAP_GUARD_SIZE) != 0) {
        out_info->corrupted = true;
        out_info->rear_bad = true;
    }
    return !out_info->corrupted;
}

static void yheap_log_corruption(const char* heap_name, const char* context, const YHEAP_CORRUPTION_INFO* info) {
    const char* kind = info->header_bad ? "header"
        : (info->front_bad && info->rear_bad) ? "front and rear guard"
        : info->front_bad ? "front guard (underflow)"
        : "rear guard (overflow)";
    PRINT_ERROR("yheap '%s' %s: memory corruption (%s) at %p (%llu bytes, tag %s) allocated at %s:%u.",
                heap_name, context, kind, info->user_ptr, (unsigned long long)info->requested_size,
                ymemory_tag_name((E_MEMORY_TAG)info->tag), yheap_debug_file(info->file), info->line);
}

typedef struct YHEAP_CHECK_CTX {
    YHEAP_CORRUPTION_INFO reports[YHEAP_CHECK_REPORT_CAP];
    u32 report_count;
    u32 total_corrupted;
} YHEAP_CHECK_CTX;

static void yheap_check_visit(void* user, void* raw_block, u64 raw_size, u8 tag) {
    YHEAP_CHECK_CTX* ctx = (YHEAP_CHECK_CTX*)user;
    YHEAP_DEBUG_HEADER* hdr = 0;
    void* user_ptr = 0;
    if (!yheap_debug_header_from_raw(raw_block, raw_size, &hdr, &user_ptr)) {
        ctx->total_corrupted++;
        if (ctx->report_count < YHEAP_CHECK_REPORT_CAP) {
            ctx->reports[ctx->report_count++] = (YHEAP_CORRUPTION_INFO){
                .user_ptr = raw_block,
                .file = "<corrupt>",
                .requested_size = raw_size,
                .tag = tag,
                .corrupted = true,
                .header_bad = true,
            };
        }
        return;
    }
    YHEAP_CORRUPTION_INFO info;
    if (!yheap_debug_check_block(hdr, raw_size, &info)) {
        ctx->total_corrupted++;
        if (ctx->report_count < YHEAP_CHECK_REPORT_CAP) {
            ctx->reports[ctx->report_count++] = info;
        }
    }
}

typedef struct YHEAP_LEAK_CTX {
    YMEMORY_LEAK_SUMMARY* summary;
    YMEMORY_LEAK_ENTRY* entries;
    u32 max_entries;
    u32 entry_count;
} YHEAP_LEAK_CTX;

static void yheap_leak_visit(void* user, void* raw_block, u64 raw_size, u8 tag) {
    YHEAP_LEAK_CTX* ctx = (YHEAP_LEAK_CTX*)user;
    YHEAP_DEBUG_HEADER* hdr = 0;
    void* user_ptr = raw_block;
    u64 leak_size = raw_size;
    const char* file = "<corrupt>";
    u32 line = 0;
    u8 leak_tag = tag < MEMORY_TAG_MAX_TAGS ? tag : (u8)MEMORY_TAG_UNKNOWN;
    if (yheap_debug_header_from_raw(raw_block, raw_size, &hdr, &user_ptr)) {
        leak_size = hdr->requested_size;
        file = hdr->file;
        line = hdr->line;
        if (hdr->tag < MEMORY_TAG_MAX_TAGS) leak_tag = hdr->tag;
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

void yheap_destroy(YHEAP* heap) {
    if (!heap || !heap->is_initialized) return;
#if YMEMORY_DEBUG
    YMEMORY_LEAK_SUMMARY leak_summary = {0};
    YMEMORY_LEAK_ENTRY leak_entries[YHEAP_LEAK_LOG_CAP];
    u32 leak_count = yheap_collect_leaks(heap, &leak_summary, leak_entries, YHEAP_LEAK_LOG_CAP);
    if (leak_summary.leak_count > 0) {
        PRINT_WARNING("[YHEAP '%s'] Leak report: %llu unfreed allocation(s), %llu bytes total.",
                      display_name(heap), (unsigned long long)leak_summary.leak_count,
                      (unsigned long long)leak_summary.leak_bytes);
        for (u32 i = 0; i < leak_count; ++i) {
            PRINT_WARNING("[YHEAP '%s']   #%u: %p (%llu bytes, tag %s) at %s:%u",
                          display_name(heap), i + 1U, leak_entries[i].block,
                          (unsigned long long)leak_entries[i].size,
                          ymemory_tag_name((E_MEMORY_TAG)leak_entries[i].tag),
                          yheap_debug_file(leak_entries[i].file), leak_entries[i].line);
        }
        if (leak_summary.leak_count > leak_count) {
            PRINT_WARNING("[YHEAP '%s']   ... and %llu more unfreed allocation(s) omitted.",
                          display_name(heap), (unsigned long long)(leak_summary.leak_count - leak_count));
        }
    }
#endif
    yheap_unregister(heap);
    for (u32 i = 0; i < heap->stats.region_count; ++i) {
        if (heap->regions[i].is_owned) {
            backing_free(heap, heap->regions[i].start, heap->regions[i].size);
        }
    }
#ifdef YHEAP_HAS_MUTEX
    if (heap->has_mutex) {
        ymutex_destroy(&heap->mutex);
        heap->has_mutex = false;
    }
#endif
    memset(heap, 0, sizeof(YHEAP));
}

b8 yheap_add_region(YHEAP* heap, void* memory, u64 size) {
    if (!heap || !heap->is_initialized || !memory || !size) return false;
    if (!heap_lock(heap)) return false;
    b8 ok = region_add_locked(heap, memory, size, false, true);
    heap_unlock(heap);
    return ok;
}

void yheap_lock(YHEAP* heap, b8 is_locked) {
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return;
    heap->is_locked = is_locked ? true : false;
    heap_unlock(heap);
}

b8 yheap_is_locked(const YHEAP* heap) {
    return heap && heap->is_initialized && heap->is_locked;
}

#if YMEMORY_DEBUG
void* yheap_allocate_debug(YHEAP* heap, u64 size, u64 alignment, u8 tag, const char* file, u32 line) {
    if (!heap || !heap->is_initialized || !size || !alignment || (alignment & (alignment - 1))) {
        return 0;
    }
    u64 raw_size = 0;
    if (!yheap_debug_calc_raw_size(size, alignment, &raw_size)) {
        return 0;
    }
    if (!heap_lock(heap)) return 0;
    if (heap->is_locked) {
        heap->stats.failed_count++;
        u32 locked_failed = ++heap->locked_failed_count;
        char name_copy[YHEAP_NAME_MAX];
        copy_name(name_copy, display_name(heap));
        heap_unlock(heap);
        log_locked_failure(name_copy, size, tag, locked_failed);
        return 0;
    }
    void* raw_block = tlsf_allocate(&heap->tlsf, raw_size, TLSF_ALIGNMENT, tag);
    if (!raw_block && grow_locked(heap, raw_size, TLSF_ALIGNMENT)) {
        raw_block = tlsf_allocate(&heap->tlsf, raw_size, TLSF_ALIGNMENT, tag);
    }
    u32 oom_failed = 0;
    char name_copy[YHEAP_NAME_MAX];
    name_copy[0] = 0;
    if (raw_block) {
        u64 bsize = tlsf_block_size(raw_block);
        heap->stats.used += bsize;
        if (heap->stats.used > heap->stats.used_peak) {
            heap->stats.used_peak = heap->stats.used;
        }
        heap->stats.alloc_count++;
        heap->stats.total_allocations++;
    } else {
        heap->stats.failed_count++;
        oom_failed = ++heap->oom_failed_count;
        copy_name(name_copy, display_name(heap));
    }
    heap_unlock(heap);
    if (oom_failed) {
        log_oom_failure(name_copy, size, tag, oom_failed);
        return 0;
    }
    return yheap_debug_init_block(raw_block, size, alignment, tag, file, line);
}

void* yheap_allocate(YHEAP* heap, u64 size, u64 alignment, u8 tag) {
    return yheap_allocate_debug(heap, size, alignment, tag, "<unknown>", 0);
}

static void yheap_free_internal(YHEAP* heap, void* block, b8 check_guards) {
    if (!heap || !heap->is_initialized || !block) return;
    if (!heap_lock(heap)) return;
    YHEAP_REGION* region = ((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) ? 0 : region_of(heap, block);
    b8 not_ours = true;
    b8 freed_twice = false;
    YHEAP_CORRUPTION_INFO corrupt = {0};
    char name_copy[YHEAP_NAME_MAX];
    name_copy[0] = 0;
    if (region && (u8*)block >= region->start + sizeof(YHEAP_DEBUG_HEADER)) {
        YHEAP_DEBUG_HEADER* hdr = (YHEAP_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YHEAP_DEBUG_FREED_MAGIC) {
            not_ours = false;
            freed_twice = true;
        } else if (hdr->magic == YHEAP_DEBUG_HEADER_MAGIC) {
            void* raw_block = hdr->raw_block;
            b8 raw_ok = raw_block && !((uintptr_t)raw_block & (TLSF_ALIGNMENT - 1U)) &&
                        region_of(heap, raw_block) == region && (u8*)raw_block <= (u8*)hdr;
            if (raw_ok && raw_block != hdr) {
                YHEAP_DEBUG_PAD pad;
                memcpy(&pad, raw_block, sizeof(pad));
                raw_ok = (pad.magic == YHEAP_DEBUG_PAD_MAGIC) && ((u8*)raw_block + pad.offset == (u8*)hdr);
            }
            if (raw_ok) {
                u64 raw_size = tlsf_block_size(raw_block);
                not_ours = false;
                if (check_guards) yheap_debug_check_block(hdr, raw_size, &corrupt);
                if (!corrupt.header_bad && hdr->requested_size > 0) {
                    memset(block, YHEAP_POISON_BYTE, (size_t)hdr->requested_size);
                }
                hdr->magic = YHEAP_DEBUG_FREED_MAGIC;
                TLSF_FREE_RESULT result;
                if (!tlsf_free(&heap->tlsf, raw_block, &result)) {
                    freed_twice = true;
                } else {
                    heap->stats.used -= result.size;
                    heap->stats.alloc_count--;
                    if (result.empty_region) {
                        region_emptied_locked(heap, region);
                    }
                }
            }
        }
    }
    if (not_ours || freed_twice || corrupt.corrupted) copy_name(name_copy, display_name(heap));
    heap_unlock(heap);
    if (corrupt.corrupted) yheap_log_corruption(name_copy, "yheap_free", &corrupt);
    if (freed_twice) {
        PRINT_ERROR("yheap_free '%s': block at %p is free already.", name_copy, block);
    } else if (not_ours) {
        PRINT_ERROR("yheap_free '%s': block at %p does not belong to this heap.", name_copy, block);
    }
}

void yheap_free(YHEAP* heap, void* block) {
    yheap_free_internal(heap, block, true);
}

void* yheap_reallocate_debug(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line) {
    if (!block) return yheap_allocate_debug(heap, new_size, alignment, tag, file, line);
    if (!heap || !heap->is_initialized || !new_size || !alignment || (alignment & (alignment - 1))) {
        return 0;
    }
    void* new_block = 0;
    b8 had_corruption = false;
    YHEAP_CORRUPTION_INFO corrupt = {0};
    char name_copy[YHEAP_NAME_MAX];
    name_copy[0] = 0;
    if (!heap_lock(heap)) return 0;
    if (heap->is_locked) {
        heap->stats.failed_count++;
        u32 locked_failed = ++heap->locked_failed_count;
        copy_name(name_copy, display_name(heap));
        heap_unlock(heap);
        log_locked_failure(name_copy, new_size, tag, locked_failed);
        return 0;
    }
    YHEAP_REGION* region = ((uintptr_t)block & (TLSF_ALIGNMENT - 1U)) ? 0 : region_of(heap, block);
    if (region && (u8*)block >= region->start + sizeof(YHEAP_DEBUG_HEADER)) {
        YHEAP_DEBUG_HEADER* hdr = (YHEAP_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YHEAP_DEBUG_HEADER_MAGIC) {
            void* raw_block = hdr->raw_block;
            b8 raw_ok = raw_block && !((uintptr_t)raw_block & (TLSF_ALIGNMENT - 1U)) &&
                        region_of(heap, raw_block) == region && (u8*)raw_block <= (u8*)hdr;
            if (raw_ok && raw_block != hdr) {
                YHEAP_DEBUG_PAD pad;
                memcpy(&pad, raw_block, sizeof(pad));
                raw_ok = (pad.magic == YHEAP_DEBUG_PAD_MAGIC) && ((u8*)raw_block + pad.offset == (u8*)hdr);
            }
            if (raw_ok) {
                u64 old_block_size = tlsf_block_size(raw_block);
                u8 old_tag = tlsf_block_tag(raw_block);
                if (!yheap_debug_check_block(hdr, old_block_size, &corrupt)) {
                    had_corruption = true;
                    copy_name(name_copy, display_name(heap));
                }
                u64 prefix = (u64)((u8*)block - (u8*)raw_block);
                if (!((uintptr_t)block & (alignment - 1U)) && old_tag == tag &&
                    new_size <= UINT64_MAX - prefix - YHEAP_GUARD_SIZE) {
                    u64 new_raw_size = prefix + new_size + YHEAP_GUARD_SIZE;
                    if (tlsf_resize_in_place(&heap->tlsf, raw_block, new_raw_size)) {
                        u64 new_block_size = tlsf_block_size(raw_block);
                        heap->stats.used += new_block_size - old_block_size;
                        if (heap->stats.used > heap->stats.used_peak) {
                            heap->stats.used_peak = heap->stats.used;
                        }
                        hdr->requested_size = new_size;
                        hdr->file = file;
                        hdr->line = line;
                        new_block = block;
                    }
                }
            }
        }
    }
    heap_unlock(heap);
    if (corrupt.corrupted) yheap_log_corruption(name_copy, "yheap_reallocate", &corrupt);

    if (new_block) {
        YHEAP_DEBUG_HEADER* hdr = (YHEAP_DEBUG_HEADER*)new_block - 1;
        if (new_size > old_size) {
            memset((u8*)new_block + old_size, 0, (size_t)(new_size - old_size));
        }
        memcpy(hdr->front_guard, yheap_front_guard_pattern, YHEAP_GUARD_SIZE);
        yheap_debug_write_rear_guard(new_block, new_size);
        return new_block;
    }
    new_block = yheap_allocate_debug(heap, new_size, alignment, tag, file, line);
    if (!new_block) return 0;
    u64 copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size) memcpy(new_block, block, (size_t)copy_size);
    yheap_free_internal(heap, block, !had_corruption);
    return new_block;
}

void* yheap_reallocate(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    return yheap_reallocate_debug(heap, block, old_size, new_size, alignment, tag, "<unknown>", 0);
}

b8 yheap_get_size(YHEAP* heap, const void* block, u64* out_size, u8* out_tag) {
    if (!heap || !heap->is_initialized || !block || ((uintptr_t)block & (TLSF_ALIGNMENT - 1U))) return false;
    if (!heap_lock(heap)) return false;
    b8 ok = false;
    YHEAP_REGION* region = region_of(heap, block);
    if (region && (u8*)block >= region->start + sizeof(YHEAP_DEBUG_HEADER)) {
        const YHEAP_DEBUG_HEADER* hdr = (const YHEAP_DEBUG_HEADER*)block - 1;
        if (hdr->magic == YHEAP_DEBUG_HEADER_MAGIC && hdr->raw_block && region_of(heap, hdr->raw_block) == region) {
            if (out_size) *out_size = tlsf_block_size(hdr->raw_block);
            if (out_tag) *out_tag = tlsf_block_tag(hdr->raw_block);
            ok = true;
        }
    }
    heap_unlock(heap);
    return ok;
}

b8 yheap_check(YHEAP* heap) {
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return false;
    b8 ok = true;
    u64 tlsf_used = 0;
    for (u32 i = 0; i < heap->stats.region_count && ok; ++i) {
        TLSF_REGION_STATS stats;
        ok = tlsf_check_region(&heap->tlsf, heap->regions[i].start, &stats);
        if (ok) tlsf_used += stats.used;
    }
    ok = ok && (tlsf_used == heap->stats.used);
    YHEAP_CHECK_CTX check_ctx = {0};
    if (ok) {
        for (u32 i = 0; i < heap->stats.region_count; ++i) {
            tlsf_visit_region(heap->regions[i].start, yheap_check_visit, &check_ctx);
        }
        if (check_ctx.total_corrupted > 0) ok = false;
    }
    char name_copy[YHEAP_NAME_MAX];
    if (check_ctx.total_corrupted > 0) copy_name(name_copy, display_name(heap));
    heap_unlock(heap);
    for (u32 i = 0; i < check_ctx.report_count; ++i) {
        yheap_log_corruption(name_copy, "yheap_check", &check_ctx.reports[i]);
    }
    if (check_ctx.total_corrupted > check_ctx.report_count) {
        PRINT_ERROR("yheap '%s' yheap_check: %u additional corrupted block(s) omitted.",
                    name_copy, check_ctx.total_corrupted - check_ctx.report_count);
    }
    return ok;
}

u32 yheap_collect_leaks(YHEAP* heap, YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries) {
    if (out_summary) memset(out_summary, 0, sizeof(*out_summary));
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return 0;
    YHEAP_LEAK_CTX ctx = {
        .summary = out_summary,
        .entries = out_entries,
        .max_entries = max_entries,
        .entry_count = 0,
    };
    for (u32 i = 0; i < heap->stats.region_count; ++i) {
        tlsf_visit_region(heap->regions[i].start, yheap_leak_visit, &ctx);
    }
    heap_unlock(heap);
    return ctx.entry_count;
}
#else
void* yheap_allocate(YHEAP* heap, u64 size, u64 alignment, u8 tag) {
    if (!heap || !heap->is_initialized || !size || !alignment || (alignment & (alignment - 1))) {
        return 0;
    }
    if (!heap_lock(heap)) return 0;
    if (heap->is_locked) {
        heap->stats.failed_count++;
        u32 locked_failed = ++heap->locked_failed_count;
        char name_copy[YHEAP_NAME_MAX];
        copy_name(name_copy, display_name(heap));
        heap_unlock(heap);
        log_locked_failure(name_copy, size, tag, locked_failed);
        return 0;
    }
    void* block = tlsf_allocate(&heap->tlsf, size, alignment, tag);
    if (!block && grow_locked(heap, size, alignment)) {
        block = tlsf_allocate(&heap->tlsf, size, alignment, tag);
    }
    u32 oom_failed = 0;
    char name_copy[YHEAP_NAME_MAX];
    name_copy[0] = 0;
    if (block) {
        u64 bsize = tlsf_block_size(block);
        heap->stats.used += bsize;
        if (heap->stats.used > heap->stats.used_peak) {
            heap->stats.used_peak = heap->stats.used;
        }
        heap->stats.alloc_count++;
        heap->stats.total_allocations++;
    } else {
        heap->stats.failed_count++;
        oom_failed = ++heap->oom_failed_count;
        copy_name(name_copy, display_name(heap));
    }
    heap_unlock(heap);
    if (oom_failed) {
        log_oom_failure(name_copy, size, tag, oom_failed);
        return 0;
    }
    memset(block, 0, (size_t)size);
    return block;
}

void* yheap_reallocate(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    if (!block) return yheap_allocate(heap, new_size, alignment, tag);
    if (!heap || !heap->is_initialized || !new_size || !alignment || (alignment & (alignment - 1))) {
        return 0;
    }
    void* new_block = 0;
    if (!heap_lock(heap)) return 0;
    if (heap->is_locked) {
        heap->stats.failed_count++;
        u32 locked_failed = ++heap->locked_failed_count;
        char name_copy[YHEAP_NAME_MAX];
        copy_name(name_copy, display_name(heap));
        heap_unlock(heap);
        log_locked_failure(name_copy, new_size, tag, locked_failed);
        return 0;
    }
    if (!((uintptr_t)block & (alignment - 1)) && !((uintptr_t)block & (TLSF_ALIGNMENT - 1)) && region_of(heap, block)) {
        u64 old_block_size = tlsf_block_size(block);
        u8 old_tag = tlsf_block_tag(block);
        if (old_tag == tag && tlsf_resize_in_place(&heap->tlsf, block, new_size)) {
            u64 new_block_size = tlsf_block_size(block);
            heap->stats.used += new_block_size - old_block_size;
            if (heap->stats.used > heap->stats.used_peak) {
                heap->stats.used_peak = heap->stats.used;
            }
            new_block = block;
        }
    }
    heap_unlock(heap);

    if (!new_block) {
        new_block = yheap_allocate(heap, new_size, alignment, tag);
        if (!new_block) return 0;
        u64 copy_size = old_size < new_size ? old_size : new_size;
        if (copy_size) memcpy(new_block, block, (size_t)copy_size);
        yheap_free(heap, block);
    }
    if (new_size > old_size) {
        memset((u8*)new_block + old_size, 0, (size_t)(new_size - old_size));
    }
    return new_block;
}

void* yheap_allocate_debug(YHEAP* heap, u64 size, u64 alignment, u8 tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yheap_allocate(heap, size, alignment, tag);
}

void* yheap_reallocate_debug(YHEAP* heap, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yheap_reallocate(heap, block, old_size, new_size, alignment, tag);
}

void yheap_free(YHEAP* heap, void* block) {
    if (!heap || !heap->is_initialized || !block) return;
    if (!heap_lock(heap)) return;
    YHEAP_REGION* region = ((uintptr_t)block & (TLSF_ALIGNMENT - 1)) ? 0 : region_of(heap, block);
    b8 not_ours = !region;
    b8 freed_twice = false;
    if (region) {
        TLSF_FREE_RESULT result;
        if (!tlsf_free(&heap->tlsf, block, &result)) {
            freed_twice = true;
        } else {
            heap->stats.used -= result.size;
            heap->stats.alloc_count--;
            if (result.empty_region) {
                region_emptied_locked(heap, region);
            }
        }
    }
    char name_copy[YHEAP_NAME_MAX];
    if (not_ours || freed_twice) copy_name(name_copy, display_name(heap));
    heap_unlock(heap);
    if (freed_twice) {
        PRINT_ERROR("yheap_free '%s': block at %p is free already.", name_copy, block);
    } else if (not_ours) {
        PRINT_ERROR("yheap_free '%s': block at %p does not belong to this heap.", name_copy, block);
    }
}

b8 yheap_get_size(YHEAP* heap, const void* block, u64* out_size, u8* out_tag) {
    if (!heap || !heap->is_initialized || !block) return false;
    if (!heap_lock(heap)) return false;
    b8 ok = !((uintptr_t)block & (TLSF_ALIGNMENT - 1)) && region_of(heap, block) != 0;
    if (ok) {
        if (out_size) *out_size = tlsf_block_size(block);
        if (out_tag) *out_tag = tlsf_block_tag(block);
    }
    heap_unlock(heap);
    return ok;
}

b8 yheap_check(YHEAP* heap) {
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return false;
    b8 ok = true;
    u64 tlsf_used = 0;
    for (u32 i = 0; i < heap->stats.region_count && ok; ++i) {
        TLSF_REGION_STATS stats;
        ok = tlsf_check_region(&heap->tlsf, heap->regions[i].start, &stats);
        if (ok) tlsf_used += stats.used;
    }
    ok = ok && (tlsf_used == heap->stats.used);
    heap_unlock(heap);
    return ok;
}

u32 yheap_collect_leaks(YHEAP* heap, YMEMORY_LEAK_SUMMARY* out_summary, YMEMORY_LEAK_ENTRY* out_entries, u32 max_entries) {
    (void)out_entries;
    (void)max_entries;
    if (out_summary) memset(out_summary, 0, sizeof(*out_summary));
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return 0;
    if (out_summary) {
        out_summary->leak_count = heap->stats.alloc_count;
        out_summary->leak_bytes = heap->stats.used;
    }
    heap_unlock(heap);
    return 0;
}
#endif

void yheap_stats(YHEAP* heap, YHEAP_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = (YHEAP_STATS){0};
    if (!heap || !heap->is_initialized || !heap_lock(heap)) return;
    *out_stats = heap->stats;
    heap_unlock(heap);
}

const char* yheap_name(const YHEAP* heap) {
    return (heap && heap->is_initialized) ? display_name(heap) : "";
}

b8 yheap_register(YHEAP* heap) {
    if (!heap || !heap->is_initialized || !heap->name[0]) return false;
    i32 free_slot = -1;
    for (u32 i = 0; i < YHEAP_MAX_AREAS; ++i) {
        if (registered_areas[i] == heap) return true;
        if (registered_areas[i] && strcmp(registered_areas[i]->name, heap->name) == 0) {
            PRINT_ERROR("yheap_register: area '%s' is already registered.", heap->name);
            return false;
        }
        if (!registered_areas[i] && free_slot < 0) free_slot = (i32)i;
    }
    if (free_slot < 0) {
        PRINT_ERROR("yheap_register: registry is full (max %u).", (u32)YHEAP_MAX_AREAS);
        return false;
    }
    registered_areas[free_slot] = heap;
    return true;
}

void yheap_unregister(YHEAP* heap) {
    if (!heap) return;
    for (u32 i = 0; i < YHEAP_MAX_AREAS; ++i) {
        if (registered_areas[i] == heap) {
            registered_areas[i] = 0;
            return;
        }
    }
}

YHEAP* yheap_find(const char* name) {
    if (!name || !name[0]) return 0;
    for (u32 i = 0; i < YHEAP_MAX_AREAS; ++i) {
        if (registered_areas[i] && strcmp(registered_areas[i]->name, name) == 0) {
            return registered_areas[i];
        }
    }
    return 0;
}
