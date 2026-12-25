#pragma once

#include "defines.h"

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define YTHREAD_PARK_NO_THREADS 1
#endif

#if defined(YTHREAD_PARK_NO_THREADS)

typedef struct YTHREAD_PARK {
    u32 state;
} YTHREAD_PARK;

#elif defined(YPLATFORM_LINUX) || defined(YPLATFORM_WINDOWS)

#include <stdatomic.h>

typedef struct YTHREAD_PARK {
    _Atomic u32 state;
} YTHREAD_PARK;

#else

#include <pthread.h>
#include <stdatomic.h>

typedef struct YTHREAD_PARK {
    _Atomic u32 state;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    b8 initialized;
} YTHREAD_PARK;

#endif

/** @brief Initializes an inline, zero-allocation OS park/unpark primitive. */
YAPI b8 ythread_park_init(YTHREAD_PARK* park, u32 initial_value);

/** @brief Destroys resources owned by the park primitive (no-op on futex/WaitOnAddress). */
YAPI void ythread_park_destroy(YTHREAD_PARK* park);

/** @brief Reads the current epoch value with acquire ordering. */
YAPI u32 ythread_park_load(const YTHREAD_PARK* park);

/** @brief Blocks until park->state != expected (zero busy-spin). */
YAPI void ythread_park_wait(YTHREAD_PARK* park, u32 expected);

/**
 * @brief Blocks until park->state != expected or timeout_us microseconds elapse.
 * @returns True if woken by a state change; false on timeout.
 */
YAPI b8 ythread_park_wait_timeout(YTHREAD_PARK* park, u32 expected, u32 timeout_us);

/** @brief Increments park->state and wakes one waiting thread. */
YAPI void ythread_park_wake_one(YTHREAD_PARK* park);

/** @brief Increments park->state and wakes all waiting threads. */
YAPI void ythread_park_wake_all(YTHREAD_PARK* park);
