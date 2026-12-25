// What the memory system needs from the engine, so that it runs in a small program of its own: also as a 32-bit one,
// and with memory that runs out when a test wants it to.
#include "platform.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "platform/platform.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

u32 platform_blocks = 0;
b8 platform_refuses = false;
u32 logged_errors = 0;
b8 log_errors = true;

void* platform_allocate(u64 size, b8 aligned) {
    if (platform_refuses) return 0;
    void* block = malloc((size_t)size);
    if (block) platform_blocks++;
    return block;
}

void platform_free(void* block, b8 aligned) {
    if (block) platform_blocks--;
    free(block);
}

void* platform_zero_memory(void* block, u64 size) {
    return memset(block, 0, (size_t)size);
}

void* platform_copy_memory(void* dest, const void* source, u64 size) {
    return memcpy(dest, source, (size_t)size);
}

void* platform_set_memory(void* dest, i32 value, u64 size) {
    return memset(dest, value, (size_t)size);
}

void log_output(E_LOG_LEVEL level, const char* message, ...) {
    if (level != LOG_LEVEL_ERROR) return;
    logged_errors++;
    if (!log_errors) return;
    va_list arguments;
    va_start(arguments, message);
    vprintf(message, arguments);
    va_end(arguments);
    printf("\n");
}

void report_assertion_failure(const char* expression, const char* message, const char* file, i32 line) {
    printf("%s:%d: %s %s\n", file, line, expression, message);
    fflush(stdout);
}

b8 ymutex_create(YMUTEX* out_mutex) {
    out_mutex->internal_data = malloc(sizeof(pthread_mutex_t));
    return out_mutex->internal_data && !pthread_mutex_init(out_mutex->internal_data, 0);
}

void ymutex_destroy(YMUTEX* mutex) {
    pthread_mutex_destroy(mutex->internal_data);
    free(mutex->internal_data);
}

b8 ymutex_lock(YMUTEX* mutex) {
    return !pthread_mutex_lock(mutex->internal_data);
}

b8 ymutex_unlock(YMUTEX* mutex) {
    return !pthread_mutex_unlock(mutex->internal_data);
}

char* string_duplicate(const char* text) {
    char* copy = yallocate(strlen(text) + 1, MEMORY_TAG_STRING);
    return copy ? strcpy(copy, text) : 0;
}
