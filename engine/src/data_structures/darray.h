#pragma once

#include "defines.h"
#include "memory/allocator.h"

/*
Header layout (16-byte aligned, stored immediately before element 0):
u64 capacity = number of elements that can be held
u64 length   = number of elements currently contained
u64 stride   = size of each element in bytes
ALLOCATOR allocator = backing allocator (engine heap by default, or arena/custom)
*/

enum {
    DARRAY_CAPACITY,
    DARRAY_LENGTH,
    DARRAY_STRIDE,
    DARRAY_FIELD_LENGTH
};

YAPI void* _darray_create(u64 length, u64 stride);
YAPI void* _darray_create_with(u64 length, u64 stride, ALLOCATOR allocator);
YAPI void* _darray_create_debug(u64 length, u64 stride, const char* file, u32 line);
YAPI void* _darray_create_with_debug(u64 length, u64 stride, ALLOCATOR allocator, const char* file, u32 line);
YAPI void _darray_destroy(void* array);

YAPI u64 _darray_field_get(void* array, u64 field);
YAPI void _darray_field_set(void* array, u64 field, u64 value);

YAPI void* _darray_resize(void* array);

YAPI void* _darray_push(void* array, const void* value_ptr);
YAPI void _darray_pop(void* array, void* dest);

YAPI void* _darray_pop_at(void* array, u64 index, void* dest);
YAPI void* _darray_insert_at(void* array, u64 index, void* value_ptr);

#define DARRAY_DEFAULT_CAPACITY 1
#define DARRAY_RESIZE_FACTOR 2

#if YMEMORY_DEBUG
#define darray_create(type) \
    _darray_create_debug(DARRAY_DEFAULT_CAPACITY, sizeof(type), __FILE__, (u32)__LINE__)

#define darray_reserve(type, capacity) \
    _darray_create_debug((capacity), sizeof(type), __FILE__, (u32)__LINE__)

#define darray_create_with(type, allocator) \
    _darray_create_with_debug(DARRAY_DEFAULT_CAPACITY, sizeof(type), (allocator), __FILE__, (u32)__LINE__)

#define darray_reserve_with(type, capacity, allocator) \
    _darray_create_with_debug((capacity), sizeof(type), (allocator), __FILE__, (u32)__LINE__)
#else
#define darray_create(type) \
    _darray_create(DARRAY_DEFAULT_CAPACITY, sizeof(type))

#define darray_reserve(type, capacity) \
    _darray_create(capacity, sizeof(type))

#define darray_create_with(type, allocator) \
    _darray_create_with(DARRAY_DEFAULT_CAPACITY, sizeof(type), (allocator))

#define darray_reserve_with(type, capacity, allocator) \
    _darray_create_with((capacity), sizeof(type), (allocator))
#endif

#define darray_destroy(array) _darray_destroy(array);

#define darray_push(array, value)           \
    {                                       \
        __auto_type temp = (value);         \
        array = _darray_push(array, &temp); \
    }

#define darray_pop(array, value_ptr) \
    _darray_pop(array, value_ptr)

#define darray_insert_at(array, index, value)           \
    {                                                   \
        typeof(value) temp = value;                     \
        array = _darray_insert_at(array, index, &temp); \
    }

#define darray_pop_at(array, index, value_ptr) \
    _darray_pop_at(array, index, value_ptr)

#define darray_clear(array) \
    _darray_field_set(array, DARRAY_LENGTH, 0)

#define darray_capacity(array) \
    _darray_field_get(array, DARRAY_CAPACITY)

#define darray_length(array) \
    _darray_field_get(array, DARRAY_LENGTH)

#define darray_stride(array) \
    _darray_field_get(array, DARRAY_STRIDE)

#define darray_length_set(array, value) \
    _darray_field_set(array, DARRAY_LENGTH, value)
