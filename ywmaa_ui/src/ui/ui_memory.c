#include "ui_memory.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/linear_allocator.h"

#include <stddef.h>
#include <stdint.h>

// In front of every allocation, and of every free part of a block. A block is a row of them without gaps.
typedef struct CHUNK {
    size_t size;  // of what follows
    size_t is_used;
} CHUNK;

b8 ui_memory_create(const UI_MEMORY_CONFIG* config, UI_MEMORY* out_memory) {
    if (!out_memory) return false;
    *out_memory = (UI_MEMORY){0};
    if (config) out_memory->config = *config;
    UI_MEMORY_CONFIG* own = &out_memory->config;
    if (!own->block) return true;
    u64 size = own->block_size;
    if (size > SIZE_MAX / 2) size = SIZE_MAX / 2;
    tlsf_create(&out_memory->heap);
    if (!size || !tlsf_add_region(&out_memory->heap, own->block, size)) {
        PRINT_ERROR("ui_memory: a block of %llu bytes is too small.", (unsigned long long)own->block_size);
        *out_memory = (UI_MEMORY){0};
        return false;
    }
    own->block_size = size;
    return true;
}

void ui_memory_lock(UI_MEMORY* memory, b8 is_locked) {
    if (memory) memory->is_locked = is_locked;
}

b8 ui_memory_is_locked(const UI_MEMORY* memory) {
    return memory && memory->is_locked;
}

static void refuse(UI_MEMORY* memory, u64 size) {
    u32 count = ++memory->refused_count;
    if (count & (count - 1)) return;  // it may be asked again every frame
    PRINT_ERROR("ui_memory: no memory for %llu bytes, %s (%u times so far).", (unsigned long long)size, memory->is_locked ? "it is locked" : "there is no room", count);
}

void* ui_memory_allocate(UI_MEMORY* memory, u64 size) {
    if (!memory) return yallocate_aligned(size, 16, MEMORY_TAG_UI);
    if (memory->config.block) {
        void* block = 0;
        if (!memory->is_locked && size && size < SIZE_MAX / 2) {
            block = tlsf_allocate(&memory->heap, size, TLSF_ALIGNMENT, MEMORY_TAG_UI);
        }
        if (!block) {
            refuse(memory, size);
            return 0;
        }
        u64 bsize = tlsf_block_size(block);
        memory->used += 8 + bsize;
        u64 needed = (u64)((u8*)block + bsize + 8 - (u8*)memory->config.block);
        if (needed > memory->peak) memory->peak = needed;
        memory->allocation_count++;
        return yzero_memory(block, size);
    }
    CHUNK* chunk = 0;
    if (!memory->is_locked && size && size < SIZE_MAX / 2) {
        const UI_MEMORY_CONFIG* config = &memory->config;
        u64 total = size + sizeof(CHUNK);
        if (config->allocate && config->free) chunk = config->allocate(config->user_data, total);
        else chunk = yallocate_aligned(total, 16, MEMORY_TAG_UI);
    }
    if (!chunk) {
        refuse(memory, size);
        return 0;
    }
    chunk->size = (size_t)size;
    chunk->is_used = 1;
    memory->used += sizeof(CHUNK) + chunk->size;
    if (memory->used > memory->peak) memory->peak = memory->used;
    memory->allocation_count++;
    return yzero_memory(chunk + 1, size);
}

void ui_memory_free(UI_MEMORY* memory, void* allocation) {
    if (!allocation) return;
    if (!memory) {
        yfree(allocation);
        return;
    }
    const UI_MEMORY_CONFIG* config = &memory->config;
    if (config->block) {
        TLSF_FREE_RESULT result;
        if (tlsf_free(&memory->heap, allocation, &result)) {
            memory->used -= 8 + result.size;
        }
        return;
    }
    CHUNK* chunk = (CHUNK*)allocation - 1;
    memory->used -= sizeof(CHUNK) + chunk->size;
    chunk->is_used = 0;
    if (config->allocate && config->free) config->free(config->user_data, chunk);
    else yfree(chunk);
}

b8 ui_memory_arena_create(UI_MEMORY* memory, u64 size, LINEAR_ALLOCATOR* out_arena) {
    *out_arena = (LINEAR_ALLOCATOR){0};
    void* block = ui_memory_allocate(memory, size);
    if (!block) return false;
    linear_allocator_create(size, block, out_arena);
    return true;
}
