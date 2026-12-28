// Minimal platform shim so job_system_tests runs standalone in Debug, ReleaseSafe,
// and compile-time -DYMEMORY_NO_THREADS builds.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/platform.h"

#ifndef YMEMORY_NO_THREADS
#include "core/ymutex.h"
#include "core/ythread.h"
#include <pthread.h>
#else
#include "core/ymutex.h"
#endif

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void* platform_allocate(u64 size, b8 aligned) {
    (void)aligned;
    return malloc((size_t)size);
}

void platform_free(void* block, b8 aligned) {
    (void)aligned;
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

f64 platform_get_absolute_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec + (f64)ts.tv_nsec * 1e-9;
}

void platform_sleep(u64 ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000ULL);
    ts.tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    nanosleep(&ts, 0);
}

i32 platform_get_processor_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (i32)n : 1;
}

void log_output(E_LOG_LEVEL level, const char* message, ...) {
    if (level > LOG_LEVEL_INFO) {
        return;
    }
    va_list args;
    va_start(args, message);
    vprintf(message, args);
    va_end(args);
    printf("\n");
    fflush(stdout);
}

void report_assertion_failure(const char* expression, const char* message, const char* file, i32 line) {
    printf("%s:%d: %s %s\n", file, line, expression, message);
    fflush(stdout);
}

#ifndef YMEMORY_NO_THREADS
b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr || !out_thread) {
        return false;
    }
    pthread_t tid;
    if (pthread_create(&tid, 0, (void* (*)(void*))start_function_ptr, params) != 0) {
        return false;
    }
    out_thread->thread_id = (u64)tid;
    if (!auto_detach) {
        pthread_t* h = malloc(sizeof(pthread_t));
        if (!h) {
            pthread_detach(tid);
            out_thread->internal_data = 0;
            return false;
        }
        *h = tid;
        out_thread->internal_data = h;
    } else {
        pthread_detach(tid);
        out_thread->internal_data = 0;
    }
    return true;
}

void ythread_destroy(YTHREAD* thread) {
    ythread_join(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    pthread_t tid = *(pthread_t*)thread->internal_data;
    int rc = pthread_join(tid, 0);
    free(thread->internal_data);
    thread->internal_data = 0;
    thread->thread_id = 0;
    return rc == 0;
}

void ythread_detach(YTHREAD* thread) {
    if (thread && thread->internal_data) {
        pthread_detach(*(pthread_t*)thread->internal_data);
        free(thread->internal_data);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    ythread_detach(thread);
}

b8 ythread_is_active(YTHREAD* thread) {
    return thread && thread->internal_data != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    (void)thread;
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}

b8 ymutex_create(YMUTEX* out_mutex) {
    pthread_mutex_t* m = malloc(sizeof(pthread_mutex_t));
    if (!m) {
        return false;
    }
    if (pthread_mutex_init(m, 0) != 0) {
        free(m);
        return false;
    }
    out_mutex->internal_data = m;
    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    if (mutex && mutex->internal_data) {
        pthread_mutex_destroy(mutex->internal_data);
        free(mutex->internal_data);
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX* mutex) {
    return mutex && mutex->internal_data && pthread_mutex_lock(mutex->internal_data) == 0;
}

b8 ymutex_unlock(YMUTEX* mutex) {
    return mutex && mutex->internal_data && pthread_mutex_unlock(mutex->internal_data) == 0;
}
#else
b8 ymutex_create(YMUTEX* out_mutex) {
    if (out_mutex) out_mutex->internal_data = 0;
    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    (void)mutex;
}

b8 ymutex_lock(YMUTEX* mutex) {
    (void)mutex;
    return true;
}

b8 ymutex_unlock(YMUTEX* mutex) {
    (void)mutex;
    return true;
}
#endif
