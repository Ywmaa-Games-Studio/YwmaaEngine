#include "memory/scratch_arena.h"

#include <string.h>

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#if !defined(YMEMORY_NO_THREADS)
#include <stdatomic.h>
#if defined(YPLATFORM_WINDOWS)
#include <windows.h>
#else
#include <pthread.h>
#endif
#define SCRATCH_MAX_THREADS 64U
#else
#define SCRATCH_MAX_THREADS 1U
#endif

typedef struct SCRATCH_THREAD_STATE {
    LINEAR_ALLOCATOR arenas[2];
    b8 in_use;
    u32 generation;
} SCRATCH_THREAD_STATE;

static SCRATCH_THREAD_STATE scratch_slots[SCRATCH_MAX_THREADS];

#ifndef YMEMORY_NO_THREADS
static _Atomic u64 scratch_default_size = SCRATCH_DEFAULT_CHUNK_SIZE;
static _Atomic u32 scratch_spinlock = 0U;
static _Atomic u32 scratch_generation = 1U;
static u32 scratch_generation_counter = 1U;
static _Thread_local SCRATCH_THREAD_STATE* scratch_tls_slot;
static _Thread_local u32 scratch_tls_gen;

static void scratch_lock(void) {
    while (atomic_exchange_explicit(&scratch_spinlock, 1U, memory_order_acquire) != 0U) {
#if defined(__x86_64__) || defined(__i386__)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}

static void scratch_unlock(void) {
    atomic_store_explicit(&scratch_spinlock, 0U, memory_order_release);
}

static void slot_destroy_locked(SCRATCH_THREAD_STATE* slot) {
    if (!slot || !slot->in_use) return;
    for (u32 i = 0; i < 2; ++i) {
        if (slot->arenas[i].reserved > 0 || slot->arenas[i].chunks_head) {
            linear_allocator_destroy(&slot->arenas[i]);
        }
    }
    memset(slot, 0, sizeof(*slot));
}

static void on_scratch_thread_exit(void* unused) {
    (void)unused;
    SCRATCH_THREAD_STATE* slot = scratch_tls_slot;
    u32 gen = scratch_tls_gen;
    scratch_tls_slot = 0;
    scratch_tls_gen = 0;
    if (!slot || !gen) return;
    if (gen != atomic_load_explicit(&scratch_generation, memory_order_acquire)) return;
    scratch_lock();
    if (slot->in_use && slot->generation == gen) {
        slot_destroy_locked(slot);
    }
    scratch_unlock();
}

#if defined(YPLATFORM_WINDOWS)
static DWORD scratch_fls_index = FLS_OUT_OF_INDEXES;
static INIT_ONCE scratch_tls_once = INIT_ONCE_STATIC_INIT;

static void WINAPI scratch_fls_callback(PVOID data) {
    on_scratch_thread_exit(data);
}

static BOOL CALLBACK scratch_tls_key_init(PINIT_ONCE once, PVOID param, PVOID* ctx) {
    (void)once;
    (void)param;
    (void)ctx;
    scratch_fls_index = FlsAlloc(scratch_fls_callback);
    return TRUE;
}

static void scratch_register_destructor(void) {
    InitOnceExecuteOnce(&scratch_tls_once, scratch_tls_key_init, 0, 0);
    if (scratch_fls_index != FLS_OUT_OF_INDEXES) {
        FlsSetValue(scratch_fls_index, (PVOID)1);
    }
}
#else
static pthread_key_t scratch_tls_key;
static pthread_once_t scratch_tls_once = PTHREAD_ONCE_INIT;

static void scratch_tls_key_init(void) {
    pthread_key_create(&scratch_tls_key, on_scratch_thread_exit);
}

static void scratch_register_destructor(void) {
    pthread_once(&scratch_tls_once, scratch_tls_key_init);
    pthread_setspecific(scratch_tls_key, (void*)1);
}
#endif

static SCRATCH_THREAD_STATE* thread_slot_get(void) {
    u32 cur_gen = atomic_load_explicit(&scratch_generation, memory_order_acquire);
    if (scratch_tls_slot && scratch_tls_gen == cur_gen) {
        return scratch_tls_slot;
    }
    scratch_lock();
    cur_gen = atomic_load_explicit(&scratch_generation, memory_order_relaxed);
    SCRATCH_THREAD_STATE* found = 0;
    for (u32 i = 0; i < SCRATCH_MAX_THREADS; ++i) {
        if (!scratch_slots[i].in_use) {
            memset(&scratch_slots[i], 0, sizeof(scratch_slots[i]));
            scratch_slots[i].in_use = true;
            scratch_slots[i].generation = cur_gen;
            found = &scratch_slots[i];
            break;
        }
    }
    scratch_unlock();
    if (!found) return 0;
    scratch_tls_slot = found;
    scratch_tls_gen = cur_gen;
    scratch_register_destructor();
    return found;
}
#else
static u64 scratch_default_size = SCRATCH_DEFAULT_CHUNK_SIZE;

static SCRATCH_THREAD_STATE* thread_slot_get(void) {
    scratch_slots[0].in_use = true;
    return &scratch_slots[0];
}
#endif

void scratch_arena_set_default_size(u64 chunk_size) {
    if (chunk_size > 0) {
#ifndef YMEMORY_NO_THREADS
        atomic_store_explicit(&scratch_default_size, chunk_size, memory_order_relaxed);
#else
        scratch_default_size = chunk_size;
#endif
    }
}

SCRATCH_SCOPE scratch_arena_begin(const LINEAR_ALLOCATOR* conflict) {
    SCRATCH_SCOPE scope = {0};
    SCRATCH_THREAD_STATE* slot = thread_slot_get();
    if (!slot) return scope;
    u32 idx = (conflict == &slot->arenas[0]) ? 1U : 0U;
    LINEAR_ALLOCATOR* arena = &slot->arenas[idx];
    if (!arena->chunks_head && arena->reserved == 0) {
#ifndef YMEMORY_NO_THREADS
        u64 chunk = atomic_load_explicit(&scratch_default_size, memory_order_relaxed);
#else
        u64 chunk = scratch_default_size;
#endif
        if (!chunk) chunk = SCRATCH_DEFAULT_CHUNK_SIZE;
        linear_allocator_create_growable(chunk, chunk, arena);
    }
    scope.arena = arena;
    scope.marker = linear_allocator_mark(arena);
    return scope;
}

void scratch_arena_end(SCRATCH_SCOPE scope) {
    if (!scope.arena) return;
    linear_allocator_rewind(scope.arena, scope.marker);
}

void* scratch_allocate(SCRATCH_SCOPE* scope, u64 size) {
    if (!scope || !scope->arena) return 0;
    return linear_allocator_allocate(scope->arena, size);
}

void* scratch_allocate_aligned(SCRATCH_SCOPE* scope, u64 size, u64 alignment) {
    if (!scope || !scope->arena) return 0;
    return linear_allocator_allocate_aligned(scope->arena, size, alignment);
}

ALLOCATOR scratch_allocator(SCRATCH_SCOPE* scope) {
    return allocator_linear(scope ? scope->arena : 0);
}

void scratch_arena_shutdown(void) {
#ifndef YMEMORY_NO_THREADS
    scratch_lock();
    scratch_generation_counter++;
    if (!scratch_generation_counter) scratch_generation_counter = 1U;
    atomic_store_explicit(&scratch_generation, scratch_generation_counter, memory_order_release);
    for (u32 i = 0; i < SCRATCH_MAX_THREADS; ++i) {
        if (scratch_slots[i].in_use) {
            slot_destroy_locked(&scratch_slots[i]);
        }
    }
    scratch_unlock();
    scratch_tls_slot = 0;
    scratch_tls_gen = 0;
#else
    for (u32 i = 0; i < 2; ++i) {
        if (scratch_slots[0].arenas[i].reserved > 0 || scratch_slots[0].arenas[i].chunks_head) {
            linear_allocator_destroy(&scratch_slots[0].arenas[i]);
        }
    }
    memset(&scratch_slots[0], 0, sizeof(scratch_slots[0]));
#endif
}
