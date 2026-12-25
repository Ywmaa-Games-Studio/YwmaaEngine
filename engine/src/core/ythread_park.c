#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "ythread_park.h"

#if defined(YTHREAD_PARK_NO_THREADS)

b8 ythread_park_init(YTHREAD_PARK* park, u32 initial_value) {
    if (!park) {
        return false;
    }
    park->state = initial_value;
    return true;
}

void ythread_park_destroy(YTHREAD_PARK* park) {
    (void)park;
}

u32 ythread_park_load(const YTHREAD_PARK* park) {
    return park ? park->state : 0;
}

void ythread_park_wait(YTHREAD_PARK* park, u32 expected) {
    (void)park;
    (void)expected;
}

b8 ythread_park_wait_timeout(YTHREAD_PARK* park, u32 expected, u32 timeout_us) {
    (void)park;
    (void)expected;
    (void)timeout_us;
    return true;
}

void ythread_park_wake_one(YTHREAD_PARK* park) {
    if (park) {
        park->state++;
    }
}

void ythread_park_wake_all(YTHREAD_PARK* park) {
    if (park) {
        park->state++;
    }
}

#elif defined(YPLATFORM_LINUX)

#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#if defined(SYS_futex)
#define YPARK_SYS_FUTEX SYS_futex
#elif defined(SYS_futex_time64)
#define YPARK_SYS_FUTEX SYS_futex_time64
#else
#error "No futex syscall available on this Linux/Android target."
#endif

STATIC_ASSERT(sizeof(_Atomic u32) == sizeof(u32), "Futex requires a 32-bit atomic word.");

b8 ythread_park_init(YTHREAD_PARK* park, u32 initial_value) {
    if (!park) {
        return false;
    }
    atomic_init(&park->state, initial_value);
    return true;
}

void ythread_park_destroy(YTHREAD_PARK* park) {
    (void)park;
}

u32 ythread_park_load(const YTHREAD_PARK* park) {
    return park ? atomic_load_explicit(&park->state, memory_order_acquire) : 0;
}

void ythread_park_wait(YTHREAD_PARK* park, u32 expected) {
    if (!park) {
        return;
    }
    while (atomic_load_explicit(&park->state, memory_order_acquire) == expected) {
        long rc = syscall(YPARK_SYS_FUTEX, &park->state, FUTEX_WAIT_PRIVATE, expected, 0, 0, 0);
        if (rc == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN) {
                return;
            }
            return;
        }
        return;
    }
}

b8 ythread_park_wait_timeout(YTHREAD_PARK* park, u32 expected, u32 timeout_us) {
    if (!park) {
        return true;
    }
    if (atomic_load_explicit(&park->state, memory_order_acquire) != expected) {
        return true;
    }
    struct timespec ts;
    ts.tv_sec = (time_t)(timeout_us / 1000000U);
    ts.tv_nsec = (long)((timeout_us % 1000000U) * 1000U);
    while (atomic_load_explicit(&park->state, memory_order_acquire) == expected) {
        long rc = syscall(YPARK_SYS_FUTEX, &park->state, FUTEX_WAIT_PRIVATE, expected, &ts, 0, 0);
        if (rc == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ETIMEDOUT) {
                return atomic_load_explicit(&park->state, memory_order_acquire) != expected;
            }
            return atomic_load_explicit(&park->state, memory_order_acquire) != expected;
        }
        return true;
    }
    return true;
}

void ythread_park_wake_one(YTHREAD_PARK* park) {
    if (!park) {
        return;
    }
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    syscall(YPARK_SYS_FUTEX, &park->state, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0);
}

void ythread_park_wake_all(YTHREAD_PARK* park) {
    if (!park) {
        return;
    }
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    syscall(YPARK_SYS_FUTEX, &park->state, FUTEX_WAKE_PRIVATE, INT_MAX, 0, 0, 0);
}

#elif defined(YPLATFORM_WINDOWS)

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#include <synchapi.h>

STATIC_ASSERT(sizeof(_Atomic u32) == sizeof(u32), "WaitOnAddress requires a 32-bit atomic word.");

b8 ythread_park_init(YTHREAD_PARK* park, u32 initial_value) {
    if (!park) {
        return false;
    }
    atomic_init(&park->state, initial_value);
    return true;
}

void ythread_park_destroy(YTHREAD_PARK* park) {
    (void)park;
}

u32 ythread_park_load(const YTHREAD_PARK* park) {
    return park ? atomic_load_explicit(&park->state, memory_order_acquire) : 0;
}

void ythread_park_wait(YTHREAD_PARK* park, u32 expected) {
    if (!park) {
        return;
    }
    while (atomic_load_explicit(&park->state, memory_order_acquire) == expected) {
        WaitOnAddress((volatile VOID*)&park->state, &expected, sizeof(u32), INFINITE);
    }
}

b8 ythread_park_wait_timeout(YTHREAD_PARK* park, u32 expected, u32 timeout_us) {
    if (!park) {
        return true;
    }
    if (atomic_load_explicit(&park->state, memory_order_acquire) != expected) {
        return true;
    }
    DWORD timeout_ms = (timeout_us + 999U) / 1000U;
    if (timeout_us > 0 && timeout_ms == 0) {
        timeout_ms = 1;
    }
    BOOL woken = WaitOnAddress((volatile VOID*)&park->state, &expected, sizeof(u32), timeout_ms);
    if (!woken && GetLastError() == ERROR_TIMEOUT) {
        return atomic_load_explicit(&park->state, memory_order_acquire) != expected;
    }
    return true;
}

void ythread_park_wake_one(YTHREAD_PARK* park) {
    if (!park) {
        return;
    }
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    WakeByAddressSingle((PVOID)&park->state);
}

void ythread_park_wake_all(YTHREAD_PARK* park) {
    if (!park) {
        return;
    }
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    WakeByAddressAll((PVOID)&park->state);
}

#else

#include <errno.h>
#include <time.h>

b8 ythread_park_init(YTHREAD_PARK* park, u32 initial_value) {
    if (!park) {
        return false;
    }
    atomic_init(&park->state, initial_value);
    park->initialized = false;
    if (pthread_mutex_init(&park->mutex, 0) != 0) {
        return false;
    }
#if defined(YPLATFORM_APPLE)
    if (pthread_cond_init(&park->cond, 0) != 0) {
        pthread_mutex_destroy(&park->mutex);
        return false;
    }
#else
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) != 0) {
        pthread_mutex_destroy(&park->mutex);
        return false;
    }
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    i32 rc = pthread_cond_init(&park->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_destroy(&park->mutex);
        return false;
    }
#endif
    park->initialized = true;
    return true;
}

void ythread_park_destroy(YTHREAD_PARK* park) {
    if (!park || !park->initialized) {
        return;
    }
    pthread_cond_destroy(&park->cond);
    pthread_mutex_destroy(&park->mutex);
    park->initialized = false;
}

u32 ythread_park_load(const YTHREAD_PARK* park) {
    return park ? atomic_load_explicit(&park->state, memory_order_acquire) : 0;
}

void ythread_park_wait(YTHREAD_PARK* park, u32 expected) {
    if (!park || !park->initialized) {
        return;
    }
    pthread_mutex_lock(&park->mutex);
    while (atomic_load_explicit(&park->state, memory_order_acquire) == expected) {
        pthread_cond_wait(&park->cond, &park->mutex);
    }
    pthread_mutex_unlock(&park->mutex);
}

b8 ythread_park_wait_timeout(YTHREAD_PARK* park, u32 expected, u32 timeout_us) {
    if (!park || !park->initialized) {
        return true;
    }
    pthread_mutex_lock(&park->mutex);
    if (atomic_load_explicit(&park->state, memory_order_acquire) != expected) {
        pthread_mutex_unlock(&park->mutex);
        return true;
    }
#if defined(YPLATFORM_APPLE)
    struct timespec rel;
    rel.tv_sec = (time_t)(timeout_us / 1000000U);
    rel.tv_nsec = (long)((timeout_us % 1000000U) * 1000U);
    i32 rc = pthread_cond_timedwait_relative_np(&park->cond, &park->mutex, &rel);
#else
    struct timespec abs;
    clock_gettime(CLOCK_MONOTONIC, &abs);
    u64 nsec = (u64)abs.tv_nsec + (u64)(timeout_us % 1000000U) * 1000ULL;
    abs.tv_sec += (time_t)(timeout_us / 1000000U) + (time_t)(nsec / 1000000000ULL);
    abs.tv_nsec = (long)(nsec % 1000000000ULL);
    i32 rc = pthread_cond_timedwait(&park->cond, &park->mutex, &abs);
#endif
    b8 changed = atomic_load_explicit(&park->state, memory_order_acquire) != expected;
    pthread_mutex_unlock(&park->mutex);
    if (rc == ETIMEDOUT) {
        return changed;
    }
    return true;
}

void ythread_park_wake_one(YTHREAD_PARK* park) {
    if (!park || !park->initialized) {
        return;
    }
    pthread_mutex_lock(&park->mutex);
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    pthread_cond_signal(&park->cond);
    pthread_mutex_unlock(&park->mutex);
}

void ythread_park_wake_all(YTHREAD_PARK* park) {
    if (!park || !park->initialized) {
        return;
    }
    pthread_mutex_lock(&park->mutex);
    atomic_fetch_add_explicit(&park->state, 1U, memory_order_release);
    pthread_cond_broadcast(&park->cond);
    pthread_mutex_unlock(&park->mutex);
}

#endif
