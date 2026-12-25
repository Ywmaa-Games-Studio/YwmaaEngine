// What the memory system needs from the engine, so that it runs in a small program of its own: also as a 32-bit one,
// and with memory that runs out when a test wants it to.
#include "platform.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/platform.h"

#ifndef YMEMORY_NO_THREADS
#include "core/ymutex.h"
#include <pthread.h>
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Atomic u32 platform_blocks = 0;
_Atomic u32 platform_alloc_calls = 0;
i32 platform_fail_after = -1;
b8 platform_refuses = false;
_Atomic u32 mutex_creates = 0;
u32 logged_errors = 0;
u32 logged_warnings = 0;
b8 log_errors = true;
b8 capture_logs = false;
char log_capture_buf[8192];
u32 log_capture_len = 0;

void log_capture_reset(void) {
    log_capture_len = 0;
    log_capture_buf[0] = 0;
}

void* platform_allocate(u64 size, b8 aligned) {
    (void)aligned;
    platform_alloc_calls++;
    if (platform_refuses) return 0;
    if (platform_fail_after >= 0) {
        if (platform_fail_after == 0) return 0;
        platform_fail_after--;
    }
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
    if (level == LOG_LEVEL_ERROR) {
        logged_errors++;
    } else if (level == LOG_LEVEL_WARNING) {
        logged_warnings++;
    } else {
        return;
    }
    if (capture_logs) {
        va_list cap_args;
        va_start(cap_args, message);
        u32 avail = (u32)sizeof(log_capture_buf) - log_capture_len;
        if (avail > 2) {
            int n = vsnprintf(log_capture_buf + log_capture_len, avail - 1, message, cap_args);
            if (n > 0) {
                u32 written = (u32)n < avail - 2 ? (u32)n : avail - 2;
                log_capture_len += written;
                log_capture_buf[log_capture_len++] = '\n';
                log_capture_buf[log_capture_len] = 0;
            }
        }
        va_end(cap_args);
    }
    if (level != LOG_LEVEL_ERROR || !log_errors) return;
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

#ifndef YMEMORY_NO_THREADS
b8 ymutex_create(YMUTEX* out_mutex) {
    mutex_creates++;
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
#endif

char* string_duplicate_debug(const char* text, const char* file, u32 line) {
    char* copy = yallocate_debug(strlen(text) + 1, MEMORY_TAG_STRING, file, line);
    return copy ? strcpy(copy, text) : 0;
}

char* string_duplicate(const char* text) {
    return string_duplicate_debug(text, "<unknown>", 0);
}
