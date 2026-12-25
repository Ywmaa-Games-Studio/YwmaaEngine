#include "pool_allocator.h"

#include "core/logger.h"
#include "platform/platform.h"

#include <stdint.h>

#define POOL_DEFAULT_PAGE_CAPACITY 256U
#define POOL_INITIAL_DIR_CAPACITY 8U

typedef struct POOL_PAGE {
    u32* generations;
    u32* next_free;
    u64* occupied_bits;
    u8* elements;
    u32 live_count;
    u32 pad;
} POOL_PAGE;

static u32 next_gen(u32 gen) {
    gen++;
    return gen ? gen : 1U;
}

static u32 ctz64(u64 value) {
#if defined(__clang__) || defined(__GNUC__)
    return (u32)__builtin_ctzll(value);
#else
    u32 bit = 0;
    while ((value & 1ULL) == 0ULL) {
        value >>= 1;
        bit++;
    }
    return bit;
#endif
}

static b8 round_up_pow2_u32(u32 value, u32* out_pow2, u32* out_shift) {
    if (value == 0) {
        value = POOL_DEFAULT_PAGE_CAPACITY;
    }
    if (value > (1U << 31)) {
        return false;
    }
    u32 pow2 = 1U;
    u32 shift = 0;
    while (pow2 < value) {
        pow2 <<= 1;
        shift++;
    }
    *out_pow2 = pow2;
    *out_shift = shift;
    return true;
}

static b8 pool_grow_page(POOL_ALLOCATOR* pool) {
    if (pool->max_pages && pool->page_count >= pool->max_pages) {
        return false;
    }
    if (pool->page_count >= pool->page_dir_capacity) {
        u32 new_cap = pool->page_dir_capacity ? pool->page_dir_capacity * 2U : POOL_INITIAL_DIR_CAPACITY;
        if (pool->max_pages && new_cap > pool->max_pages) {
            new_cap = pool->max_pages;
        }
        if (new_cap <= pool->page_count) {
            return false;
        }
        u64 old_bytes = (u64)pool->page_dir_capacity * sizeof(POOL_PAGE*);
        u64 new_bytes = (u64)new_cap * sizeof(POOL_PAGE*);
        POOL_PAGE** new_pages = allocator_reallocate(
            &pool->allocator,
            pool->pages,
            old_bytes,
            new_bytes,
            sizeof(POOL_PAGE*),
            MEMORY_TAG_POOL);
        if (!new_pages) {
            return false;
        }
        pool->pages = new_pages;
        pool->page_dir_capacity = new_cap;
    }

    u64 page_align = pool->element_alignment > 16U ? pool->element_alignment : 16U;
    u8* raw = allocator_allocate(&pool->allocator, pool->page_alloc_size, page_align, MEMORY_TAG_POOL);
    if (!raw) {
        return false;
    }

    u64 cap = pool->page_capacity;
    u64 gen_offset = get_aligned(sizeof(POOL_PAGE), sizeof(u32));
    u64 free_offset = gen_offset + cap * sizeof(u32);
    u64 bits_offset = get_aligned(free_offset + cap * sizeof(u32), sizeof(u64));
    u64 elem_offset = get_aligned(bits_offset + (u64)pool->words_per_page * sizeof(u64), pool->element_alignment);

    POOL_PAGE* page = (POOL_PAGE*)raw;
    page->generations = (u32*)(raw + gen_offset);
    page->next_free = (u32*)(raw + free_offset);
    page->occupied_bits = (u64*)(raw + bits_offset);
    page->elements = raw + elem_offset;
    page->live_count = 0;
    page->pad = 0;

    pool->pages[pool->page_count++] = page;
    return true;
}

b8 pool_allocator_create(const POOL_ALLOCATOR_CONFIG* config, POOL_ALLOCATOR* out_pool) {
    if (!config || !out_pool) {
        PRINT_ERROR("pool_allocator_create - invalid arguments.");
        return false;
    }
    if (config->element_size == 0) {
        PRINT_ERROR("pool_allocator_create - element_size must be > 0.");
        return false;
    }
    u64 align = config->element_alignment ? config->element_alignment : (u64)(sizeof(void*) * 2U);
    if ((align & (align - 1U)) != 0U) {
        PRINT_ERROR("pool_allocator_create - element_alignment %llu must be a power of two.", (unsigned long long)align);
        return false;
    }

    u32 page_cap = 0;
    u32 page_shift = 0;
    if (!round_up_pow2_u32(config->page_capacity, &page_cap, &page_shift)) {
        PRINT_ERROR("pool_allocator_create - page_capacity %u is too large.", config->page_capacity);
        return false;
    }

    if (config->element_size > UINT64_MAX - (align - 1U)) {
        PRINT_ERROR("pool_allocator_create - element_size overflow.");
        return false;
    }
    u64 stride = get_aligned(config->element_size, align);
    u32 words_per_page = (page_cap + 63U) / 64U;

    u64 gen_offset = get_aligned(sizeof(POOL_PAGE), sizeof(u32));
    u64 free_offset = gen_offset + (u64)page_cap * sizeof(u32);
    u64 bits_offset = get_aligned(free_offset + (u64)page_cap * sizeof(u32), sizeof(u64));
    u64 elem_offset = get_aligned(bits_offset + (u64)words_per_page * sizeof(u64), align);
    if (stride > 0 && (u64)page_cap > (UINT64_MAX - elem_offset) / stride) {
        PRINT_ERROR("pool_allocator_create - page allocation size overflow.");
        return false;
    }
    u64 page_alloc_size = elem_offset + (u64)page_cap * stride;

    platform_zero_memory(out_pool, sizeof(POOL_ALLOCATOR));
    out_pool->allocator = config->allocator;
    out_pool->max_pages = config->max_pages;
    out_pool->page_capacity = page_cap;
    out_pool->page_shift = page_shift;
    out_pool->page_mask = page_cap - 1U;
    out_pool->words_per_page = words_per_page;
    out_pool->element_size = config->element_size;
    out_pool->element_stride = stride;
    out_pool->element_alignment = align;
    out_pool->page_alloc_size = page_alloc_size;
    out_pool->free_head = INVALID_ID;
    return true;
}

void pool_allocator_destroy(POOL_ALLOCATOR* pool) {
    if (!pool) {
        return;
    }
    for (u32 i = 0; i < pool->page_count; ++i) {
        allocator_free(&pool->allocator, pool->pages[i], pool->page_alloc_size);
    }
    allocator_free(&pool->allocator, pool->pages, (u64)pool->page_dir_capacity * sizeof(POOL_PAGE*));
    platform_zero_memory(pool, sizeof(POOL_ALLOCATOR));
}

POOL_HANDLE pool_allocator_allocate(POOL_ALLOCATOR* pool, void** out_ptr) {
    if (out_ptr) {
        *out_ptr = 0;
    }
    if (!pool || pool->page_capacity == 0) {
        return POOL_HANDLE_INVALID;
    }

    u32 index = INVALID_ID;
    if (pool->free_head != INVALID_ID) {
        index = pool->free_head;
        POOL_PAGE* page = pool->pages[index >> pool->page_shift];
        u32 slot = index & pool->page_mask;
        pool->free_head = page->next_free[slot];
    } else {
        if (pool->allocated_slots >= INVALID_ID) {
            return POOL_HANDLE_INVALID;
        }
        u32 page_index = pool->allocated_slots >> pool->page_shift;
        if (page_index >= pool->page_count && !pool_grow_page(pool)) {
            return POOL_HANDLE_INVALID;
        }
        index = pool->allocated_slots++;
    }

    POOL_PAGE* page = pool->pages[index >> pool->page_shift];
    u32 slot = index & pool->page_mask;
    if (page->generations[slot] == 0) {
        page->generations[slot] = 1U;
    }
    page->occupied_bits[slot >> 6] |= (1ULL << (slot & 63U));
    page->live_count++;
    pool->live_count++;
    if (pool->live_count > pool->peak_count) {
        pool->peak_count = pool->live_count;
    }

    void* ptr = page->elements + (u64)slot * pool->element_stride;
    platform_zero_memory(ptr, pool->element_size);
    if (out_ptr) {
        *out_ptr = ptr;
    }
    return (POOL_HANDLE){.index = index, .generation = page->generations[slot]};
}

static POOL_PAGE* resolve_live_slot(const POOL_ALLOCATOR* pool, POOL_HANDLE handle, u32* out_slot) {
    if (!pool || handle.generation == 0 || handle.index >= pool->allocated_slots) {
        return 0;
    }
    u32 page_index = handle.index >> pool->page_shift;
    if (page_index >= pool->page_count) {
        return 0;
    }
    POOL_PAGE* page = pool->pages[page_index];
    if (!page) {
        return 0;
    }
    u32 slot = handle.index & pool->page_mask;
    if (!(page->occupied_bits[slot >> 6] & (1ULL << (slot & 63U)))) {
        return 0;
    }
    if (page->generations[slot] != handle.generation) {
        return 0;
    }
    if (out_slot) {
        *out_slot = slot;
    }
    return page;
}

b8 pool_allocator_free(POOL_ALLOCATOR* pool, POOL_HANDLE handle) {
    u32 slot = 0;
    POOL_PAGE* page = resolve_live_slot(pool, handle, &slot);
    if (!page) {
        return false;
    }
    page->occupied_bits[slot >> 6] &= ~(1ULL << (slot & 63U));
    page->generations[slot] = next_gen(page->generations[slot]);
    page->next_free[slot] = pool->free_head;
    pool->free_head = handle.index;
    page->live_count--;
    pool->live_count--;
    return true;
}

void* pool_allocator_get(const POOL_ALLOCATOR* pool, POOL_HANDLE handle) {
    u32 slot = 0;
    POOL_PAGE* page = resolve_live_slot(pool, handle, &slot);
    if (!page) {
        return 0;
    }
    return page->elements + (u64)slot * pool->element_stride;
}

b8 pool_allocator_is_valid(const POOL_ALLOCATOR* pool, POOL_HANDLE handle) {
    return resolve_live_slot(pool, handle, 0) != 0;
}

void pool_allocator_clear(POOL_ALLOCATOR* pool) {
    if (!pool) {
        return;
    }
    for (u32 p = 0; p < pool->page_count; ++p) {
        POOL_PAGE* page = pool->pages[p];
        if (!page || page->live_count == 0) {
            continue;
        }
        for (u32 w = 0; w < pool->words_per_page; ++w) {
            u64 bits = page->occupied_bits[w];
            while (bits) {
                u32 bit = ctz64(bits);
                bits &= (bits - 1ULL);
                u32 slot = w * 64U + bit;
                if (slot < pool->page_capacity) {
                    page->generations[slot] = next_gen(page->generations[slot]);
                }
            }
            page->occupied_bits[w] = 0;
        }
        page->live_count = 0;
    }
    pool->allocated_slots = 0;
    pool->free_head = INVALID_ID;
    pool->live_count = 0;
}

u32 pool_allocator_count(const POOL_ALLOCATOR* pool) {
    return pool ? pool->live_count : 0;
}

u32 pool_allocator_peak(const POOL_ALLOCATOR* pool) {
    return pool ? pool->peak_count : 0;
}

u32 pool_allocator_capacity(const POOL_ALLOCATOR* pool) {
    return pool ? pool->page_count * pool->page_capacity : 0;
}

POOL_ITER pool_allocator_iter_begin(const POOL_ALLOCATOR* pool) {
    POOL_ITER iter = {0};
    iter.pool = pool;
    if (!pool) {
        return iter;
    }
    while (iter.page_index < pool->page_count) {
        POOL_PAGE* page = pool->pages[iter.page_index];
        if (page && page->live_count > 0) {
            iter.word_bits = page->occupied_bits[0];
            break;
        }
        iter.page_index++;
    }
    return iter;
}

b8 pool_allocator_iter_next(POOL_ITER* iter, POOL_HANDLE* out_handle, void** out_ptr) {
    if (!iter || !iter->pool) {
        return false;
    }
    const POOL_ALLOCATOR* pool = iter->pool;
    while (iter->page_index < pool->page_count) {
        while (iter->word_bits == 0ULL) {
            iter->word_index++;
            if (iter->word_index >= pool->words_per_page) {
                iter->word_index = 0;
                iter->page_index++;
                while (iter->page_index < pool->page_count) {
                    POOL_PAGE* next_page = pool->pages[iter->page_index];
                    if (next_page && next_page->live_count > 0) {
                        break;
                    }
                    iter->page_index++;
                }
                if (iter->page_index >= pool->page_count) {
                    return false;
                }
            }
            iter->word_bits = pool->pages[iter->page_index]->occupied_bits[iter->word_index];
        }

        u32 bit = ctz64(iter->word_bits);
        iter->word_bits &= (iter->word_bits - 1ULL);
        u32 local_slot = iter->word_index * 64U + bit;
        if (local_slot >= pool->page_capacity) {
            continue;
        }
        POOL_PAGE* page = pool->pages[iter->page_index];
        u32 global_index = (iter->page_index << pool->page_shift) + local_slot;
        if (out_handle) {
            *out_handle = (POOL_HANDLE){.index = global_index, .generation = page->generations[local_slot]};
        }
        if (out_ptr) {
            *out_ptr = page->elements + (u64)local_slot * pool->element_stride;
        }
        return true;
    }
    return false;
}
