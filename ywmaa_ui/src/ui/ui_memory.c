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

static size_t round_up(size_t size) {
    return (size + sizeof(CHUNK) - 1) & ~(sizeof(CHUNK) - 1);
}

static CHUNK* chunk_next(CHUNK* chunk) {
    return (CHUNK*)((u8*)(chunk + 1) + chunk->size);
}

static u8* block_end(const UI_MEMORY* memory) {
    return (u8*)memory->config.block + memory->config.block_size;
}

b8 ui_memory_create(const UI_MEMORY_CONFIG* config, UI_MEMORY* out_memory) {
    if (!out_memory) return false;
    *out_memory = (UI_MEMORY){0};
    if (config) out_memory->config = *config;
    UI_MEMORY_CONFIG* own = &out_memory->config;
    if (!own->block) return true;
    // The chunks start at a multiple of their own size.
    size_t skipped = round_up((uintptr_t)own->block) - (uintptr_t)own->block;
    u64 size = own->block_size > skipped ? own->block_size - skipped : 0;
    if (size > SIZE_MAX / 2) size = SIZE_MAX / 2;
    size &= ~(u64)(sizeof(CHUNK) - 1);
    if (size < sizeof(CHUNK) * 2) {
        PRINT_ERROR("ui_memory: a block of %llu bytes is too small.", (unsigned long long)own->block_size);
        *out_memory = (UI_MEMORY){0};
        return false;
    }
    own->block = (u8*)own->block + skipped;
    own->block_size = size;
    *(CHUNK*)own->block = (CHUNK){.size = (size_t)size - sizeof(CHUNK)};
    return true;
}

void ui_memory_lock(UI_MEMORY* memory, b8 is_locked) {
    if (memory) memory->is_locked = is_locked;
}

b8 ui_memory_is_locked(const UI_MEMORY* memory) {
    return memory && memory->is_locked;
}

// The first free chunk that is big enough. Free neighbours become one on the way.
static CHUNK* block_allocate(UI_MEMORY* memory, size_t size) {
    size = round_up(size);
    u8* end = block_end(memory);
    for (CHUNK* chunk = memory->config.block; (u8*)chunk < end; chunk = chunk_next(chunk)) {
        if (chunk->is_used) continue;
        for (CHUNK* next = chunk_next(chunk); (u8*)next < end && !next->is_used; next = chunk_next(chunk)) chunk->size += sizeof(CHUNK) + next->size;
        if (chunk->size < size) continue;
        if (chunk->size - size >= sizeof(CHUNK) * 2) {
            size_t rest = chunk->size - size - sizeof(CHUNK);
            chunk->size = size;
            *chunk_next(chunk) = (CHUNK){.size = rest};
        }
        u64 needed = (u64)((u8*)chunk_next(chunk) - (u8*)memory->config.block);
        if (needed > memory->peak) memory->peak = needed;
        return chunk;
    }
    return 0;
}

static void refuse(UI_MEMORY* memory, u64 size) {
    u32 count = ++memory->refused_count;
    if (count & (count - 1)) return;  // it may be asked again every frame
    PRINT_ERROR("ui_memory: no memory for %llu bytes, %s (%u times so far).", (unsigned long long)size, memory->is_locked ? "it is locked" : "there is no room", count);
}

void* ui_memory_allocate(UI_MEMORY* memory, u64 size) {
    if (!memory) return yallocate_aligned(size, 16, MEMORY_TAG_UI);
    CHUNK* chunk = 0;
    if (!memory->is_locked && size && size < SIZE_MAX / 2) {
        const UI_MEMORY_CONFIG* config = &memory->config;
        u64 total = size + sizeof(CHUNK);
        if (config->block) chunk = block_allocate(memory, (size_t)size);
        else if (config->allocate && config->free) chunk = config->allocate(config->user_data, total);
        else chunk = yallocate_aligned(total, 16, MEMORY_TAG_UI);
    }
    if (!chunk) {
        refuse(memory, size);
        return 0;
    }
    if (!memory->config.block) chunk->size = (size_t)size;
    chunk->is_used = 1;
    memory->used += sizeof(CHUNK) + chunk->size;
    if (!memory->config.block && memory->used > memory->peak) memory->peak = memory->used;
    memory->allocation_count++;
    return yzero_memory(chunk + 1, size);
}

void ui_memory_free(UI_MEMORY* memory, void* allocation) {
    if (!allocation) return;
    if (!memory) {
        yfree(allocation);
        return;
    }
    CHUNK* chunk = (CHUNK*)allocation - 1;
    memory->used -= sizeof(CHUNK) + chunk->size;
    chunk->is_used = 0;
    const UI_MEMORY_CONFIG* config = &memory->config;
    if (config->block) return;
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
