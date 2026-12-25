#include "data_structures/darray.h"

#include "core/ymemory.h"
#include "core/logger.h"

#include <stdint.h>
#include <string.h>

#define DARRAY_ALIGNMENT 16U

typedef struct DARRAY_HEADER {
    _Alignas(16) u64 capacity;
    u64 length;
    u64 stride;
    ALLOCATOR allocator;
#if YMEMORY_DEBUG
    const char* alloc_file;
    u32 alloc_line;
    u32 debug_pad;
#endif
} DARRAY_HEADER;

STATIC_ASSERT(sizeof(DARRAY_HEADER) % DARRAY_ALIGNMENT == 0, "DARRAY_HEADER must preserve 16-byte alignment for elements.");

void* _darray_create_with_debug(u64 length, u64 stride, ALLOCATOR allocator, const char* file, u32 line) {
    if (stride > 0 && length > (UINT64_MAX - sizeof(DARRAY_HEADER)) / stride) {
        PRINT_ERROR("_darray_create_with - size overflow (length %llu, stride %llu).",
                    (unsigned long long)length, (unsigned long long)stride);
        return 0;
    }
    u64 total_size = sizeof(DARRAY_HEADER) + length * stride;
    // allocator_allocate already returns zeroed memory.
    DARRAY_HEADER* header = allocator_allocate_debug(&allocator, total_size, DARRAY_ALIGNMENT, MEMORY_TAG_DARRAY, file, line);
    if (!header) {
        return 0;
    }
    header->capacity = length;
    header->length = 0;
    header->stride = stride;
    header->allocator = allocator;
#if YMEMORY_DEBUG
    header->alloc_file = file;
    header->alloc_line = line;
    header->debug_pad = 0;
#endif
    return (void*)(header + 1);
}

void* _darray_create_debug(u64 length, u64 stride, const char* file, u32 line) {
    return _darray_create_with_debug(length, stride, allocator_heap(MEMORY_TAG_DARRAY), file, line);
}

void* _darray_create(u64 length, u64 stride) {
    return _darray_create_with_debug(length, stride, allocator_heap(MEMORY_TAG_DARRAY), "<unknown>", 0);
}

void* _darray_create_with(u64 length, u64 stride, ALLOCATOR allocator) {
    return _darray_create_with_debug(length, stride, allocator, "<unknown>", 0);
}

void _darray_destroy(void* array) {
    if (array) {
        DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
        ALLOCATOR alloc = header->allocator;
        u64 total_size = sizeof(DARRAY_HEADER) + header->capacity * header->stride;
        allocator_free(&alloc, header, total_size);
    }
}

u64 _darray_field_get(void* array, u64 field) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    switch (field) {
        case DARRAY_CAPACITY: return header->capacity;
        case DARRAY_LENGTH: return header->length;
        case DARRAY_STRIDE: return header->stride;
        default: return 0;
    }
}

void _darray_field_set(void* array, u64 field, u64 value) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    switch (field) {
        case DARRAY_CAPACITY: header->capacity = value; break;
        case DARRAY_LENGTH: header->length = value; break;
        case DARRAY_STRIDE: header->stride = value; break;
        default: break;
    }
}

void* _darray_resize(void* array) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    u64 old_cap = header->capacity;
    u64 stride = header->stride;
    if (old_cap > UINT64_MAX / DARRAY_RESIZE_FACTOR) {
        PRINT_ERROR("_darray_resize - capacity overflow.");
        return 0;
    }
    u64 new_cap = old_cap ? (DARRAY_RESIZE_FACTOR * old_cap) : DARRAY_DEFAULT_CAPACITY;
    if (stride > 0 && new_cap > (UINT64_MAX - sizeof(DARRAY_HEADER)) / stride) {
        PRINT_ERROR("_darray_resize - size overflow.");
        return 0;
    }
    u64 old_total = sizeof(DARRAY_HEADER) + old_cap * stride;
    u64 new_total = sizeof(DARRAY_HEADER) + new_cap * stride;
    ALLOCATOR alloc = header->allocator;
#if YMEMORY_DEBUG
    DARRAY_HEADER* resized = allocator_reallocate_debug(&alloc, header, old_total, new_total, DARRAY_ALIGNMENT, MEMORY_TAG_DARRAY, header->alloc_file, header->alloc_line);
#else
    DARRAY_HEADER* resized = allocator_reallocate(&alloc, header, old_total, new_total, DARRAY_ALIGNMENT, MEMORY_TAG_DARRAY);
#endif
    if (!resized) {
        PRINT_ERROR("_darray_resize - failed to resize darray from %llu to %llu elements.",
                    (unsigned long long)old_cap, (unsigned long long)new_cap);
        return 0;
    }
    resized->capacity = new_cap;
    return (void*)(resized + 1);
}

void* _darray_push(void* array, const void* value_ptr) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    u64 length = header->length;
    u64 stride = header->stride;
    if (length >= header->capacity) {
        void* resized = _darray_resize(array);
        if (!resized) {
            return array;
        }
        array = resized;
        header = ((DARRAY_HEADER*)array) - 1;
    }

    u8* dest = (u8*)array + (length * stride);
    ycopy_memory(dest, value_ptr, stride);
    header->length = length + 1;
    return array;
}

void _darray_pop(void* array, void* dest) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    u64 length = header->length;
    u64 stride = header->stride;
    u8* src = (u8*)array + ((length - 1) * stride);
    ycopy_memory(dest, src, stride);
    header->length = length - 1;
}

void* _darray_pop_at(void* array, u64 index, void* dest) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    u64 length = header->length;
    u64 stride = header->stride;
    if (index >= length) {
        PRINT_ERROR("Index outside the bounds of this array! Length: %llu, index: %llu",
                    (unsigned long long)length, (unsigned long long)index);
        return array;
    }

    u8* base = (u8*)array;
    ycopy_memory(dest, base + (index * stride), stride);

    // If not on the last element, snip out the entry and shift the rest inward.
    if (index != length - 1) {
        memmove(
            base + (index * stride),
            base + ((index + 1) * stride),
            (size_t)(stride * (length - index - 1)));
    }

    header->length = length - 1;
    return array;
}

void* _darray_insert_at(void* array, u64 index, void* value_ptr) {
    DARRAY_HEADER* header = ((DARRAY_HEADER*)array) - 1;
    u64 length = header->length;
    u64 stride = header->stride;
    if (index >= length) {
        PRINT_ERROR("Index outside the bounds of this array! Length: %llu, index: %llu",
                    (unsigned long long)length, (unsigned long long)index);
        return array;
    }
    if (length >= header->capacity) {
        void* resized = _darray_resize(array);
        if (!resized) {
            return array;
        }
        array = resized;
        header = ((DARRAY_HEADER*)array) - 1;
    }

    u8* base = (u8*)array;

    // If not on the last element, shift the rest outward.
    if (index != length - 1) {
        memmove(
            base + ((index + 1) * stride),
            base + (index * stride),
            (size_t)(stride * (length - index)));
    }

    // Set the value at the index
    ycopy_memory(base + (index * stride), value_ptr, stride);

    header->length = length + 1;
    return array;
}
