#ifndef _PLATFORM_INTERNAL_H
#define _PLATFORM_INTERNAL_H

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef __cplusplus
#include <stdalign.h>
#endif

#ifndef YMEMORY_NO_THREADS
#include "core/ymutex.h"
typedef YMUTEX korp_mutex;
#else
typedef struct {
    int dummy;
} korp_mutex;
#endif

typedef uintptr_t korp_tid;
typedef uintptr_t korp_thread;
typedef struct {
    int dummy;
} korp_cond;
typedef struct {
    int dummy;
} korp_sem;
typedef struct {
    int dummy;
} korp_rwlock;

typedef int os_file_handle;
typedef void* os_raw_file_handle;
typedef void* os_dir_stream;
typedef int bh_socket_t;

os_file_handle os_get_invalid_handle(void);
uint32_t os_getpagesize(void);

#ifndef BH_APPLET_PRESERVED_STACK_SIZE
#define BH_APPLET_PRESERVED_STACK_SIZE (2 * 1024)
#endif

#ifndef DEFAULT_THREAD_STACKSIZE
#define DEFAULT_THREAD_STACKSIZE (4 * 1024 * 1024)
#endif

#ifndef BH_WAIT_FOREVER
#define BH_WAIT_FOREVER ((uint64_t)-1)
#endif

#ifndef BH_HAS_DLFCN
#define BH_HAS_DLFCN 0
#endif

#ifndef WASM_PLATFORM
#define WASM_PLATFORM "ywmaa"
#endif

/* Avoid OS-specific signal/hw-bound-check/mmap expectations. */
#ifdef OS_ENABLE_HW_BOUND_CHECK
#undef OS_ENABLE_HW_BOUND_CHECK
#endif

#endif /* _PLATFORM_INTERNAL_H */
