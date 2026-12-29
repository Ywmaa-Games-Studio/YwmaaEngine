#include "wamr_platform_ywmaa.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/yheap.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpedantic"
#include "platform_api_vmcore.h"
#pragma clang diagnostic pop

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(_Thread_local) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#ifndef YMEMORY_NO_THREADS
#define YWAMR_TLS _Thread_local
#else
#define YWAMR_TLS
#endif
#else
#define YWAMR_TLS
#endif

// 16-byte aligned header stored before every WAMR allocation so frees always return
// to the exact originating YHEAP (or engine heap when heap == NULL).
typedef struct YWAMR_ALLOC_HDR {
    YHEAP* heap;
    u64 size;
} YWAMR_ALLOC_HDR;

_Static_assert(sizeof(YWAMR_ALLOC_HDR) == 16, "YWAMR_ALLOC_HDR must be 16 bytes for alignment.");

static YWAMR_TLS YWAMR_ALLOC_SCOPE* g_alloc_scope = 0;

void ywamr_alloc_scope_push(YWAMR_ALLOC_SCOPE* scope, YHEAP* heap, b8* oom_flag) {
    scope->heap = heap;
    scope->oom_flag = oom_flag;
    scope->prev = g_alloc_scope;
    g_alloc_scope = scope;
}

void ywamr_alloc_scope_pop(YWAMR_ALLOC_SCOPE* scope) {
    if (g_alloc_scope == scope) {
        g_alloc_scope = scope->prev;
    }
    scope->prev = 0;
}

void* ywamr_malloc(unsigned size) {
    u64 payload = size ? (u64)size : 1ULL;
    u64 total = sizeof(YWAMR_ALLOC_HDR) + payload;
    if (total < payload) return 0;

    YWAMR_ALLOC_SCOPE* scope = g_alloc_scope;
    YWAMR_ALLOC_HDR* hdr = 0;
    if (scope && scope->heap) {
        hdr = yheap_allocate(scope->heap, total, 16, MEMORY_TAG_GAME);
        if (!hdr && scope->oom_flag) *scope->oom_flag = true;
    } else {
        hdr = yallocate_aligned(total, 16, MEMORY_TAG_GAME);
    }
    if (!hdr) return 0;
    hdr->heap = (scope && scope->heap) ? scope->heap : 0;
    hdr->size = payload;
    return (void*)(hdr + 1);
}

void* ywamr_realloc(void* ptr, unsigned size) {
    if (!ptr) return ywamr_malloc(size);
    if (size == 0) {
        ywamr_free(ptr);
        return 0;
    }
    YWAMR_ALLOC_HDR* old_hdr = ((YWAMR_ALLOC_HDR*)ptr) - 1;
    u64 old_total = sizeof(YWAMR_ALLOC_HDR) + old_hdr->size;
    u64 new_payload = (u64)size;
    u64 new_total = sizeof(YWAMR_ALLOC_HDR) + new_payload;
    if (new_total < new_payload) return 0;

    YHEAP* owner_heap = old_hdr->heap;
    YWAMR_ALLOC_HDR* new_hdr = 0;
    if (owner_heap) {
        new_hdr = yheap_reallocate(owner_heap, old_hdr, old_total, new_total, 16, MEMORY_TAG_GAME);
        if (!new_hdr && g_alloc_scope && g_alloc_scope->oom_flag) *g_alloc_scope->oom_flag = true;
    } else {
        new_hdr = yreallocate_aligned(old_hdr, old_total, new_total, 16, MEMORY_TAG_GAME);
    }
    if (!new_hdr) return 0;
    new_hdr->heap = owner_heap;
    new_hdr->size = new_payload;
    return (void*)(new_hdr + 1);
}

void ywamr_free(void* ptr) {
    if (!ptr) return;
    YWAMR_ALLOC_HDR* hdr = ((YWAMR_ALLOC_HDR*)ptr) - 1;
    if (hdr->heap) {
        yheap_free(hdr->heap, hdr);
    } else {
        yfree(hdr);
    }
}

// ---- WAMR platform_api_vmcore.h implementation ----

int bh_platform_init(void) {
    return 0;
}

void bh_platform_destroy(void) {
}

void* os_malloc(unsigned size) {
    return ywamr_malloc(size);
}

void* os_realloc(void* ptr, unsigned size) {
    return ywamr_realloc(ptr, size);
}

void os_free(void* ptr) {
    ywamr_free(ptr);
}

int os_vprintf(const char* format, va_list ap) {
    if (!format) return 0;
    char buf[512];
    int n = vsnprintf(buf, sizeof(buf), format, ap);
    if (n > 0) {
        log_output(LOG_LEVEL_DEBUG, "[wamr] %s", buf);
    }
    return n;
}

int os_printf(const char* format, ...) {
    if (!format) return 0;
    va_list ap;
    va_start(ap, format);
    int n = os_vprintf(format, ap);
    va_end(ap);
    return n;
}

uint64 os_time_get_boot_us(void) {
    return 0;
}

uint64 os_time_thread_cputime_us(void) {
    return 0;
}

korp_tid os_self_thread(void) {
    return (korp_tid)1;
}

uint8* os_thread_get_stack_boundary(void) {
    // Rely on WAMR's explicit WASM operand stack limit for full cross-platform portability.
    return 0;
}

void os_thread_jit_write_protect_np(bool enabled) {
    (void)enabled;
}

int os_mutex_init(korp_mutex* mutex) {
#ifndef YMEMORY_NO_THREADS
    return (mutex && ymutex_create(mutex)) ? 0 : -1;
#else
    (void)mutex;
    return 0;
#endif
}

int os_mutex_destroy(korp_mutex* mutex) {
#ifndef YMEMORY_NO_THREADS
    if (mutex) ymutex_destroy(mutex);
#else
    (void)mutex;
#endif
    return 0;
}

int os_mutex_lock(korp_mutex* mutex) {
#ifndef YMEMORY_NO_THREADS
    return (mutex && ymutex_lock(mutex)) ? 0 : -1;
#else
    (void)mutex;
    return 0;
#endif
}

int os_mutex_unlock(korp_mutex* mutex) {
#ifndef YMEMORY_NO_THREADS
    return (mutex && ymutex_unlock(mutex)) ? 0 : -1;
#else
    (void)mutex;
    return 0;
#endif
}

void* os_mmap(void* hint, size_t size, int prot, int flags, os_file_handle file) {
    (void)hint;
    (void)prot;
    (void)flags;
    (void)file;
    if (size == 0 || size > (size_t)UINT32_MAX) return 0;
    return ywamr_malloc((unsigned)size);
}

void os_munmap(void* addr, size_t size) {
    (void)size;
    ywamr_free(addr);
}

int os_mprotect(void* addr, size_t size, int prot) {
    (void)addr;
    (void)size;
    (void)prot;
    return 0;
}

void* os_mremap(void* old_addr, size_t old_size, size_t new_size) {
    (void)old_size;
    if (new_size > (size_t)UINT32_MAX) return 0;
    return ywamr_realloc(old_addr, (unsigned)new_size);
}

void os_dcache_flush(void) {
}

void os_icache_flush(void* start, size_t len) {
    (void)start;
    (void)len;
}

uint32 os_getpagesize(void) {
    return 4096U;
}

os_file_handle os_get_invalid_handle(void) {
    return (os_file_handle)-1;
}

os_raw_file_handle os_invalid_raw_handle(void) {
    return 0;
}

int os_dumps_proc_mem_info(char* out, unsigned int size) {
    if (out && size > 0) out[0] = '\0';
    return 0;
}

int os_cond_init(korp_cond* cond) {
    (void)cond;
    return 0;
}

int os_cond_destroy(korp_cond* cond) {
    (void)cond;
    return 0;
}

int os_cond_wait(korp_cond* cond, korp_mutex* mutex) {
    (void)cond;
    (void)mutex;
    return 0;
}

int os_cond_reltimedwait(korp_cond* cond, korp_mutex* mutex, uint64_t useconds) {
    (void)cond;
    (void)mutex;
    (void)useconds;
    return 0;
}

int os_cond_signal(korp_cond* cond) {
    (void)cond;
    return 0;
}

int os_cond_broadcast(korp_cond* cond) {
    (void)cond;
    return 0;
}

// Unused stub: script_wasm uses wasm_runtime_register_natives_raw, never WAMR's wasm_c_api.c.
void wasm_trap_delete(void* trap) {
    (void)trap;
}

int bh_log_emit(const char* fmt, ...) {
    if (!fmt) return 0;
    va_list ap;
    va_start(ap, fmt);
    int n = os_vprintf(fmt, ap);
    va_end(ap);
    return n;
}
