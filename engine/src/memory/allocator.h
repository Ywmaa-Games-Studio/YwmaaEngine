#pragma once
// Lightweight allocator handle usable by containers (darray, pool_allocator, etc.).
//
// Zero-initialized ALLOCATOR (or vtable == 0) routes to the engine's default heap
// (yallocate_aligned / yreallocate_aligned / yfree).
//
// Named memory areas / YHEAP instances plug into this interface without changing container
// code via allocator_yheap() (implemented in yheap.c).

#include "defines.h"
#include "core/ymemory.h"

#include <string.h>

struct LINEAR_ALLOCATOR;
struct YHEAP;

typedef struct ALLOCATOR_VTABLE {
    // Returns zeroed memory aligned to `alignment` (power of two). 0 on failure.
    void* (*allocate)(void* context, u64 size, u64 alignment, u8 tag);
    // Optional. Grows/shrinks in-place if possible, or moves; newly grown bytes [old_size, new_size) are zeroed.
    // Returning 0 leaves `block` untouched. If NULL, allocator_reallocate falls back to allocate + copy + free.
    void* (*reallocate)(void* context, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag);
    // Optional. NULL means freeing individual blocks is a no-op (e.g. linear arenas).
    void (*free)(void* context, void* block, u64 old_size);
    // Optional debug variants carrying caller file:line (0 falls back to allocate/reallocate).
    void* (*allocate_debug)(void* context, u64 size, u64 alignment, u8 tag, const char* file, u32 line);
    void* (*reallocate_debug)(void* context, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line);
} ALLOCATOR_VTABLE;

typedef struct ALLOCATOR {
    const ALLOCATOR_VTABLE* vtable;  // NULL => default engine heap (yallocate_aligned / yreallocate_aligned / yfree)
    void* context;                   // LINEAR_ALLOCATOR*, YHEAP* / named memory area, or custom state
    u8 default_tag;                  // E_MEMORY_TAG override when nonzero; 0 lets the caller's tag apply
} ALLOCATOR;

// Engine heap allocator handle. Pass a specific tag to override container defaults, or 0 for caller's tag.
static inline ALLOCATOR allocator_heap(E_MEMORY_TAG tag) {
    return (ALLOCATOR){.vtable = 0, .context = 0, .default_tag = (u8)tag};
}

// Allocates `size` zeroed bytes aligned to `alignment` (power of two). 0 on failure.
static inline void* allocator_allocate_debug(const ALLOCATOR* alloc, u64 size, u64 alignment, u8 tag, const char* file, u32 line) {
    alignment = alignment ? alignment : 1;
    u8 effective_tag = (alloc && alloc->default_tag) ? alloc->default_tag : tag;
    if (!alloc || !alloc->vtable) {
        return yallocate_aligned_debug(size, (u16)alignment, (E_MEMORY_TAG)effective_tag, file, line);
    }
    if (alloc->vtable->allocate_debug) {
        return alloc->vtable->allocate_debug(alloc->context, size, alignment, effective_tag, file, line);
    }
    return alloc->vtable->allocate(alloc->context, size, alignment, effective_tag);
}

static inline void* allocator_allocate(const ALLOCATOR* alloc, u64 size, u64 alignment, u8 tag) {
    alignment = alignment ? alignment : 1;
    u8 effective_tag = (alloc && alloc->default_tag) ? alloc->default_tag : tag;
    if (!alloc || !alloc->vtable) {
        return yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)effective_tag);
    }
    return alloc->vtable->allocate(alloc->context, size, alignment, effective_tag);
}

// Reallocates `block` from `old_size` to `new_size` bytes. Newly grown bytes are zeroed.
// Returning 0 leaves `block` untouched.
static inline void* allocator_reallocate_debug(const ALLOCATOR* alloc, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag, const char* file, u32 line) {
    if (!block) {
        return allocator_allocate_debug(alloc, new_size, alignment, tag, file, line);
    }
    alignment = alignment ? alignment : 1;
    u8 effective_tag = (alloc && alloc->default_tag) ? alloc->default_tag : tag;
    if (!alloc || !alloc->vtable) {
        return yreallocate_aligned_debug(block, old_size, new_size, (u16)alignment, (E_MEMORY_TAG)effective_tag, file, line);
    }
    if (alloc->vtable->reallocate_debug) {
        return alloc->vtable->reallocate_debug(alloc->context, block, old_size, new_size, alignment, effective_tag, file, line);
    }
    if (alloc->vtable->reallocate) {
        return alloc->vtable->reallocate(alloc->context, block, old_size, new_size, alignment, effective_tag);
    }
    void* new_block = alloc->vtable->allocate_debug
        ? alloc->vtable->allocate_debug(alloc->context, new_size, alignment, effective_tag, file, line)
        : alloc->vtable->allocate(alloc->context, new_size, alignment, effective_tag);
    if (!new_block) {
        return 0;
    }
    u64 copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size) {
        memcpy(new_block, block, (size_t)copy_size);
    }
    if (alloc->vtable->free) {
        alloc->vtable->free(alloc->context, block, old_size);
    }
    return new_block;
}

static inline void* allocator_reallocate(const ALLOCATOR* alloc, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    if (!block) {
        return allocator_allocate(alloc, new_size, alignment, tag);
    }
    alignment = alignment ? alignment : 1;
    u8 effective_tag = (alloc && alloc->default_tag) ? alloc->default_tag : tag;
    if (!alloc || !alloc->vtable) {
        return yreallocate_aligned(block, old_size, new_size, (u16)alignment, (E_MEMORY_TAG)effective_tag);
    }
    if (alloc->vtable->reallocate) {
        return alloc->vtable->reallocate(alloc->context, block, old_size, new_size, alignment, effective_tag);
    }
    void* new_block = alloc->vtable->allocate(alloc->context, new_size, alignment, effective_tag);
    if (!new_block) {
        return 0;
    }
    u64 copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size) {
        memcpy(new_block, block, (size_t)copy_size);
    }
    if (alloc->vtable->free) {
        alloc->vtable->free(alloc->context, block, old_size);
    }
    return new_block;
}

#if YMEMORY_DEBUG && !defined(YMEMORY_NO_DEBUG_MACROS)
#define allocator_allocate(alloc, size, alignment, tag) \
    allocator_allocate_debug((alloc), (size), (alignment), (tag), __FILE__, (u32)__LINE__)
#define allocator_reallocate(alloc, block, old_size, new_size, alignment, tag) \
    allocator_reallocate_debug((alloc), (block), (old_size), (new_size), (alignment), (tag), __FILE__, (u32)__LINE__)
#endif

// Frees `block` (no-op for NULL or allocators with free == NULL, such as linear arenas).
static inline void allocator_free(const ALLOCATOR* alloc, void* block, u64 old_size) {
    if (!block) {
        return;
    }
    if (!alloc || !alloc->vtable) {
        yfree(block);
    } else if (alloc->vtable->free) {
        alloc->vtable->free(alloc->context, block, old_size);
    }
}

// Wraps a LINEAR_ALLOCATOR as an ALLOCATOR handle. Implemented in linear_allocator.c
// so the vtable stays file-static (no cross-DLL data symbol imports on Windows).
YAPI ALLOCATOR allocator_linear(struct LINEAR_ALLOCATOR* arena);

// Wraps a YHEAP as an ALLOCATOR handle. Implemented in yheap.c with a file-static vtable.
YAPI ALLOCATOR allocator_yheap(struct YHEAP* heap, E_MEMORY_TAG default_tag);
