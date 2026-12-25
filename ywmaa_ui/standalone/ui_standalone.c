// What the UI needs from the engine, for programs without it (UISystem.md, section 3). The headers are the
// engine's own; a program links either this file or the engine, never both.
// Only the functions the UI calls are here. Building the UI's library checks that none is missing.

#include "ui_standalone.h"

#define YMEMORY_NO_DEBUG_MACROS
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "memory/linear_allocator.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Logging
static void (*log_write)(E_LOG_LEVEL level, const char* line) = 0;

void ui_standalone_log_set(void (*write)(E_LOG_LEVEL level, const char* line)) {
    log_write = write;
}

void log_output(E_LOG_LEVEL level, const char* message, ...) {
    static const char* const names[] = {"ERROR", "WARNING", "INFO", "DEBUG", "TRACE"};
    va_list arguments;
    va_start(arguments, message);
    if (log_write) {
        char line[256];
        vsnprintf(line, sizeof(line), message, arguments);
        va_end(arguments);
        log_write(level, line);
        return;
    }
    fprintf(stderr, "[%s]: ", names[level]);
    vfprintf(stderr, message, arguments);
    fputc('\n', stderr);
    va_end(arguments);
}
//END Logging

//START Memory
void* yallocate(u64 size, E_MEMORY_TAG tag) {
    return yallocate_aligned(size, 1, tag);
}

// Zeroed, like the engine's. The UI has no type that needs more than malloc's alignment.
void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    (void)alignment;
    (void)tag;
    void* block = size && size <= SIZE_MAX ? calloc(1, (size_t)size) : 0;
    if (!block) PRINT_ERROR("Allocation failed for size %llu", size);
    return block;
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

void yfree(void* block) {
    free(block);
}

void* yzero_memory(void* block, u64 size) {
    return memset(block, 0, (size_t)size);
}

void* ycopy_memory(void* dest, const void* source, u64 size) {
    return memcpy(dest, source, (size_t)size);
}
//END Memory

//START Linear allocator
void linear_allocator_create(u64 total_size, void* memory, LINEAR_ALLOCATOR* out_allocator) {
    *out_allocator = (LINEAR_ALLOCATOR){.total_size = total_size, .reserved = total_size, .memory = memory, .owns_memory = memory == 0};
    if (!memory && total_size > 0) out_allocator->memory = yallocate(total_size, MEMORY_TAG_LINEAR_ALLOCATOR);
}

void linear_allocator_destroy(LINEAR_ALLOCATOR* allocator) {
    if (allocator->owns_memory) yfree(allocator->memory);
    *allocator = (LINEAR_ALLOCATOR){0};
}

// Zeroed blocks that start at a multiple of `alignment`, like the engine's.
void* linear_allocator_allocate_aligned(LINEAR_ALLOCATOR* allocator, u64 size, u64 alignment) {
    if (!allocator || !allocator->memory || !alignment || (alignment & (alignment - 1))) {
        PRINT_ERROR("linear_allocator_allocate - provided allocator not initialized.");
        return 0;
    }
    uintptr_t start = (uintptr_t)allocator->memory;
    uintptr_t cur = start + (uintptr_t)allocator->allocated;
    uintptr_t aligned = (cur + (uintptr_t)(alignment - 1)) & ~(uintptr_t)(alignment - 1);
    u64 offset = (u64)(aligned - start);
    if (offset > allocator->total_size || size > allocator->total_size - offset) {
        u64 remaining = offset < allocator->total_size ? allocator->total_size - offset : 0;
        PRINT_ERROR("linear_allocator_allocate - Tried to allocate %lluB, only %lluB remaining.", size, remaining);
        return 0;
    }
    allocator->allocated = offset + size;
    if (allocator->allocated > allocator->peak) allocator->peak = allocator->allocated;
    return size ? yzero_memory((u8*)allocator->memory + offset, size) : (u8*)allocator->memory + offset;
}

void* linear_allocator_allocate(LINEAR_ALLOCATOR* allocator, u64 size) {
    return linear_allocator_allocate_aligned(allocator, size, 8);
}

b8 linear_allocator_resize_in_place(LINEAR_ALLOCATOR* allocator, void* block, u64 old_size, u64 new_size) {
    if (!allocator || !allocator->memory || !block) return false;
    uintptr_t start = (uintptr_t)allocator->memory;
    uintptr_t addr = (uintptr_t)block;
    if (addr < start) return false;
    u64 offset = (u64)(addr - start);
    if (offset > allocator->allocated || old_size != allocator->allocated - offset) return false;
    if (new_size > allocator->total_size - offset) return false;
    allocator->allocated = offset + new_size;
    if (new_size > old_size) {
        yzero_memory((u8*)block + old_size, new_size - old_size);
        if (allocator->allocated > allocator->peak) allocator->peak = allocator->allocated;
    }
    return true;
}

LINEAR_ALLOCATOR_MARKER linear_allocator_mark(const LINEAR_ALLOCATOR* allocator) {
    if (!allocator) return (LINEAR_ALLOCATOR_MARKER){0};
    return (LINEAR_ALLOCATOR_MARKER){.allocated = allocator->allocated};
}

void linear_allocator_rewind(LINEAR_ALLOCATOR* allocator, LINEAR_ALLOCATOR_MARKER marker) {
    if (allocator && marker.allocated <= allocator->total_size) allocator->allocated = marker.allocated;
}

void linear_allocator_free_all(LINEAR_ALLOCATOR* allocator) {
    if (allocator) allocator->allocated = 0;
}

u64 linear_allocator_allocated(const LINEAR_ALLOCATOR* allocator) {
    return allocator ? allocator->allocated : 0;
}

u64 linear_allocator_peak(const LINEAR_ALLOCATOR* allocator) {
    return allocator ? allocator->peak : 0;
}

u64 linear_allocator_reserved(const LINEAR_ALLOCATOR* allocator) {
    return allocator ? allocator->reserved : 0;
}
//END Linear allocator

//START Strings
u64 string_length(const char* str) {
    return strlen(str);
}

b8 strings_equal(const char* str0, const char* str1) {
    return strcmp(str0, str1) == 0;
}

char* string_ncopy(char* dest, const char* source, i64 length) {
    return strncpy(dest, source, (size_t)length);
}

// Unlike the engine's, dest can't be one of the arguments.
i32 string_format(char* dest, const char* format, ...) {
    if (!dest) return -1;
    va_list arguments;
    va_start(arguments, format);
    i32 written = vsprintf(dest, format, arguments);
    va_end(arguments);
    return written;
}
//END Strings

//START Math
f32 ysin(f32 x) {
    return sinf(x);
}

f32 ycos(f32 x) {
    return cosf(x);
}

f32 ysqrt(f32 x) {
    return sqrtf(x);
}

f32 yabs(f32 x) {
    return fabsf(x);
}
//END Math
