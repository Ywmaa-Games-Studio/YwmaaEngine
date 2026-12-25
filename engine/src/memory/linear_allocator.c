#include "linear_allocator.h"
#include "memory/allocator.h"
#include "core/ymemory.h"
#include "core/logger.h"

#ifndef YPLATFORM_NONE
#include "platform/platform.h"
#endif

#include <stdint.h>
#include <string.h>

typedef struct LINEAR_ALLOCATOR_CHUNK {
    struct LINEAR_ALLOCATOR_CHUNK* next;
    u8* data;
    u64 size;
    u64 allocated;
    u64 alloc_size;
} LINEAR_ALLOCATOR_CHUNK;

static void* try_alloc_in_buffer(u8* base, u64 cap, u64* used, u64 size, u64 alignment) {
    uintptr_t start = (uintptr_t)base;
    uintptr_t cur = start + (uintptr_t)(*used);
    if (cur < start) {
        return 0;
    }
    uintptr_t mask = (uintptr_t)(alignment - 1);
    if (cur > UINTPTR_MAX - mask) {
        return 0;
    }
    uintptr_t aligned = (cur + mask) & ~mask;
    u64 offset = (u64)(aligned - start);
    if (offset > cap || size > cap - offset) {
        return 0;
    }
    *used = offset + size;
    return base + offset;
}

static void* linear_alloc_cb(void* context, u64 size, u64 alignment, u8 tag) {
    (void)tag;
    return linear_allocator_allocate_aligned((LINEAR_ALLOCATOR*)context, size, alignment);
}

static void* linear_realloc_cb(void* context, void* block, u64 old_size, u64 new_size, u64 alignment, u8 tag) {
    (void)tag;
    LINEAR_ALLOCATOR* arena = (LINEAR_ALLOCATOR*)context;
    if (linear_allocator_resize_in_place(arena, block, old_size, new_size)) {
        return block;
    }
    void* new_block = linear_allocator_allocate_aligned(arena, new_size, alignment);
    if (!new_block) {
        return 0;
    }
    u64 copy_size = old_size < new_size ? old_size : new_size;
    if (copy_size) {
        memcpy(new_block, block, (size_t)copy_size);
    }
    return new_block;
}

static const ALLOCATOR_VTABLE linear_allocator_vtable = {
    .allocate = linear_alloc_cb,
    .reallocate = linear_realloc_cb,
    .free = 0,
};

ALLOCATOR allocator_linear(LINEAR_ALLOCATOR* arena) {
    return (ALLOCATOR){
        .vtable = arena ? &linear_allocator_vtable : 0,
        .context = arena,
        .default_tag = MEMORY_TAG_LINEAR_ALLOCATOR,
    };
}

void linear_allocator_create(u64 total_size, void* memory, LINEAR_ALLOCATOR* out_allocator) {
    if (!out_allocator) {
        return;
    }
    memset(out_allocator, 0, sizeof(LINEAR_ALLOCATOR));
    out_allocator->total_size = total_size;
    out_allocator->reserved = total_size;
    out_allocator->owns_memory = memory == 0;
    if (memory) {
        out_allocator->memory = memory;
    } else if (total_size > 0) {
#ifdef YPLATFORM_NONE
        out_allocator->total_size = 0;
        out_allocator->reserved = 0;
        PRINT_ERROR("linear_allocator_create - memory block is required on YPLATFORM_NONE.");
#else
        out_allocator->memory = platform_allocate(total_size, true);
        if (out_allocator->memory) {
            yallocate_report(total_size, MEMORY_TAG_LINEAR_ALLOCATOR);
        } else {
            out_allocator->total_size = 0;
            out_allocator->reserved = 0;
            PRINT_ERROR("linear_allocator_create - failed to allocate %lluB.", (unsigned long long)total_size);
        }
#endif
    }
}

void linear_allocator_create_growable(u64 initial_size, u64 chunk_size, LINEAR_ALLOCATOR* out_allocator) {
    if (!out_allocator) {
        return;
    }
    linear_allocator_create(initial_size, 0, out_allocator);
    out_allocator->can_grow = true;
    out_allocator->chunk_size = chunk_size ? chunk_size : (initial_size ? initial_size : KIBIBYTES(64));
}

void linear_allocator_destroy(LINEAR_ALLOCATOR* allocator) {
    if (!allocator) {
        return;
    }
    LINEAR_ALLOCATOR_CHUNK* chunk = allocator->chunks_head;
    while (chunk) {
        LINEAR_ALLOCATOR_CHUNK* next = chunk->next;
        u64 alloc_size = chunk->alloc_size;
#ifndef YPLATFORM_NONE
        platform_free(chunk, true);
        yfree_report(alloc_size, MEMORY_TAG_LINEAR_ALLOCATOR);
#else
        (void)alloc_size;
#endif
        chunk = next;
    }
    if (allocator->owns_memory && allocator->memory) {
#ifndef YPLATFORM_NONE
        platform_free(allocator->memory, true);
        yfree_report(allocator->total_size, MEMORY_TAG_LINEAR_ALLOCATOR);
#endif
    }
    memset(allocator, 0, sizeof(LINEAR_ALLOCATOR));
}

void* linear_allocator_allocate(LINEAR_ALLOCATOR* allocator, u64 size) {
    return linear_allocator_allocate_aligned(allocator, size, 8);
}

void* linear_allocator_allocate_aligned(LINEAR_ALLOCATOR* allocator, u64 size, u64 alignment) {
    if (!allocator) {
        PRINT_ERROR("linear_allocator_allocate_aligned - provided allocator not initialized.");
        return 0;
    }
    if (!alignment || (alignment & (alignment - 1)) != 0) {
        PRINT_ERROR("linear_allocator_allocate_aligned - alignment %llu must be a power of two.", (unsigned long long)alignment);
        return 0;
    }
    if (!allocator->memory && !allocator->can_grow) {
        PRINT_ERROR("linear_allocator_allocate_aligned - provided allocator not initialized.");
        return 0;
    }

    u8* block = 0;
    u64 active_used = 0;

    if (allocator->current_chunk) {
        LINEAR_ALLOCATOR_CHUNK* cur = allocator->current_chunk;
        active_used = cur->allocated;
        block = try_alloc_in_buffer(cur->data, cur->size, &cur->allocated, size, alignment);
    } else if (allocator->memory) {
        active_used = allocator->allocated;
        block = try_alloc_in_buffer((u8*)allocator->memory, allocator->total_size, &allocator->allocated, size, alignment);
    }

    if (!block) {
        if (!allocator->can_grow) {
            u64 remaining = 0;
            if (allocator->memory) {
                uintptr_t start = (uintptr_t)allocator->memory;
                uintptr_t cur = start + (uintptr_t)allocator->allocated;
                uintptr_t aligned = (cur + (uintptr_t)(alignment - 1)) & ~(uintptr_t)(alignment - 1);
                u64 offset = (u64)(aligned - start);
                remaining = offset < allocator->total_size ? allocator->total_size - offset : 0;
            }
            PRINT_ERROR("linear_allocator_allocate - Tried to allocate %lluB (align %llu), only %lluB remaining.",
                        (unsigned long long)size, (unsigned long long)alignment, (unsigned long long)remaining);
            return 0;
        }

        // Reuse an already-chained chunk after the active one if it fits.
        LINEAR_ALLOCATOR_CHUNK* next = allocator->current_chunk ? allocator->current_chunk->next : allocator->chunks_head;
        if (next) {
            u64 next_used = 0;
            void* reused = try_alloc_in_buffer(next->data, next->size, &next_used, size, alignment);
            if (reused) {
                allocator->prior_allocated += active_used;
                allocator->current_chunk = next;
                next->allocated = next_used;
                block = reused;
            }
        }

        if (!block) {
            u64 header_size = get_aligned(sizeof(LINEAR_ALLOCATOR_CHUNK), 16) + 15U;
            u64 align_pad = alignment > 1 ? alignment - 1 : 0;
            if (size > UINT64_MAX - align_pad) {
                PRINT_ERROR("linear_allocator_allocate_aligned - size overflow (%lluB, align %llu).",
                            (unsigned long long)size, (unsigned long long)alignment);
                return 0;
            }
            u64 needed = size + align_pad;
            u64 default_cap = allocator->chunk_size ? allocator->chunk_size : (allocator->total_size ? allocator->total_size : KIBIBYTES(64));
            u64 payload = needed > default_cap ? needed : default_cap;
            if (payload > UINT64_MAX - header_size) {
                PRINT_ERROR("linear_allocator_allocate_aligned - chunk size overflow.");
                return 0;
            }
            u64 total_alloc = header_size + payload;
#ifdef YPLATFORM_NONE
            (void)total_alloc;
            PRINT_ERROR("linear_allocator_allocate_aligned - cannot grow on YPLATFORM_NONE.");
            return 0;
#else
            void* raw = platform_allocate(total_alloc, true);
            if (!raw) {
                PRINT_ERROR("linear_allocator_allocate_aligned - failed to grow by %lluB.", (unsigned long long)total_alloc);
                return 0;
            }
            yallocate_report(total_alloc, MEMORY_TAG_LINEAR_ALLOCATOR);

            LINEAR_ALLOCATOR_CHUNK* chunk = (LINEAR_ALLOCATOR_CHUNK*)raw;
            uintptr_t data_addr = ((uintptr_t)raw + sizeof(LINEAR_ALLOCATOR_CHUNK) + 15U) & ~(uintptr_t)15U;
            chunk->data = (u8*)data_addr;
            chunk->size = payload;
            chunk->allocated = 0;
            chunk->alloc_size = total_alloc;

            // Splice directly after current_chunk so chain order matches allocation/rewind order
            // and existing pointers remain valid.
            if (allocator->current_chunk) {
                chunk->next = allocator->current_chunk->next;
                allocator->current_chunk->next = chunk;
            } else {
                chunk->next = allocator->chunks_head;
                allocator->chunks_head = chunk;
            }

            allocator->prior_allocated += active_used;
            allocator->current_chunk = chunk;
            allocator->reserved += payload;
            allocator->growth_count++;

            block = try_alloc_in_buffer(chunk->data, chunk->size, &chunk->allocated, size, alignment);
            if (!block) {
                PRINT_ERROR("linear_allocator_allocate_aligned - internal error placing %lluB in new chunk.", (unsigned long long)size);
                return 0;
            }
#endif
        }
    }

    if (size) {
        memset(block, 0, (size_t)size);
    }
    u64 total_used = allocator->prior_allocated + (allocator->current_chunk ? allocator->current_chunk->allocated : allocator->allocated);
    if (total_used > allocator->peak) {
        allocator->peak = total_used;
    }
    return block;
}

b8 linear_allocator_resize_in_place(LINEAR_ALLOCATOR* allocator, void* block, u64 old_size, u64 new_size) {
    if (!allocator || !block) {
        return false;
    }
    u8* base = 0;
    u64 cap = 0;
    u64* used_ptr = 0;
    if (allocator->current_chunk) {
        base = allocator->current_chunk->data;
        cap = allocator->current_chunk->size;
        used_ptr = &allocator->current_chunk->allocated;
    } else if (allocator->memory) {
        base = (u8*)allocator->memory;
        cap = allocator->total_size;
        used_ptr = &allocator->allocated;
    } else {
        return false;
    }

    uintptr_t start = (uintptr_t)base;
    uintptr_t addr = (uintptr_t)block;
    if (addr < start) {
        return false;
    }
    u64 block_offset = (u64)(addr - start);
    if (block_offset > *used_ptr || old_size != *used_ptr - block_offset) {
        return false;
    }
    if (new_size > cap - block_offset) {
        return false;
    }
    *used_ptr = block_offset + new_size;
    if (new_size > old_size) {
        memset((u8*)block + old_size, 0, (size_t)(new_size - old_size));
        u64 total_used = allocator->prior_allocated + *used_ptr;
        if (total_used > allocator->peak) {
            allocator->peak = total_used;
        }
    }
    return true;
}

LINEAR_ALLOCATOR_MARKER linear_allocator_mark(const LINEAR_ALLOCATOR* allocator) {
    if (!allocator) {
        return (LINEAR_ALLOCATOR_MARKER){0};
    }
    return (LINEAR_ALLOCATOR_MARKER){
        .chunk = allocator->current_chunk,
        .allocated = allocator->current_chunk ? allocator->current_chunk->allocated : allocator->allocated,
        .prior_allocated = allocator->prior_allocated,
    };
}

void linear_allocator_rewind(LINEAR_ALLOCATOR* allocator, LINEAR_ALLOCATOR_MARKER marker) {
    if (!allocator) {
        return;
    }
    if (!marker.chunk) {
        if (marker.allocated > allocator->total_size) {
            PRINT_ERROR("linear_allocator_rewind - invalid marker offset %llu (total %llu).",
                        (unsigned long long)marker.allocated, (unsigned long long)allocator->total_size);
            return;
        }
        allocator->current_chunk = 0;
        allocator->allocated = marker.allocated;
        allocator->prior_allocated = 0;
        for (LINEAR_ALLOCATOR_CHUNK* c = allocator->chunks_head; c; c = c->next) {
            c->allocated = 0;
        }
        return;
    }

    LINEAR_ALLOCATOR_CHUNK* found = 0;
    for (LINEAR_ALLOCATOR_CHUNK* c = allocator->chunks_head; c; c = c->next) {
        if (c == marker.chunk) {
            found = c;
            break;
        }
    }
    if (!found || marker.allocated > found->size) {
        PRINT_ERROR("linear_allocator_rewind - invalid chunk marker.");
        return;
    }
    allocator->current_chunk = found;
    allocator->prior_allocated = marker.prior_allocated;
    found->allocated = marker.allocated;
    for (LINEAR_ALLOCATOR_CHUNK* c = found->next; c; c = c->next) {
        c->allocated = 0;
    }
}

void linear_allocator_free_all(LINEAR_ALLOCATOR* allocator) {
    if (!allocator) {
        return;
    }
    allocator->allocated = 0;
    allocator->prior_allocated = 0;
    allocator->current_chunk = 0;
    for (LINEAR_ALLOCATOR_CHUNK* c = allocator->chunks_head; c; c = c->next) {
        c->allocated = 0;
    }
}

u64 linear_allocator_allocated(const LINEAR_ALLOCATOR* allocator) {
    if (!allocator) {
        return 0;
    }
    return allocator->prior_allocated + (allocator->current_chunk ? allocator->current_chunk->allocated : allocator->allocated);
}

u64 linear_allocator_peak(const LINEAR_ALLOCATOR* allocator) {
    return allocator ? allocator->peak : 0;
}

u64 linear_allocator_reserved(const LINEAR_ALLOCATOR* allocator) {
    return allocator ? allocator->reserved : 0;
}
