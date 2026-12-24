// What the UI needs from the engine, for programs without it (UISystem.md, section 3). The headers are the
// engine's own; a program links either this file or the engine, never both.
// Only the functions the UI calls are here. Building the UI's library checks that none is missing.

#include "ui_standalone.h"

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
    *out_allocator = (LINEAR_ALLOCATOR){.total_size = total_size, .memory = memory, .owns_memory = memory == 0};
    if (!memory) out_allocator->memory = yallocate(total_size, MEMORY_TAG_LINEAR_ALLOCATOR);
}

void linear_allocator_destroy(LINEAR_ALLOCATOR* allocator) {
    if (allocator->owns_memory) yfree(allocator->memory);
    *allocator = (LINEAR_ALLOCATOR){0};
}

// Zeroed blocks that start at a multiple of 8, like the engine's.
void* linear_allocator_allocate(LINEAR_ALLOCATOR* allocator, u64 size) {
    if (!allocator || !allocator->memory) {
        PRINT_ERROR("linear_allocator_allocate - provided allocator not initialized.");
        return 0;
    }
    u64 start = (u64)(uintptr_t)allocator->memory;
    u64 offset = get_aligned(start + allocator->allocated, 8) - start;
    if (offset + size > allocator->total_size) {
        u64 remaining = offset < allocator->total_size ? allocator->total_size - offset : 0;
        PRINT_ERROR("linear_allocator_allocate - Tried to allocate %lluB, only %lluB remaining.", size, remaining);
        return 0;
    }
    allocator->allocated = offset + size;
    return yzero_memory((u8*)allocator->memory + offset, size);
}

void linear_allocator_free_all(LINEAR_ALLOCATOR* allocator) {
    if (allocator) allocator->allocated = 0;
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
