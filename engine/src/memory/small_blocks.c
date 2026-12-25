#include "small_blocks.h"

#include "core/ymutex.h"
#include "platform/platform.h"

#include <stddef.h>

#if defined(YPLATFORM_WINDOWS)
#include <windows.h>
#elif !defined(YPLATFORM_NONE)
#include <pthread.h>
#endif

#define SMALL_SLAB_HEADER_SIZE 64U
#define SMALL_REMOTE_ABANDONED ((uintptr_t)1U)

#define SMALL_PAGE_ACTIVE 0U
#define SMALL_PAGE_FULL 1U
#define SMALL_PAGE_ABANDONED 2U

typedef struct SMALL_SLOT {
    struct SMALL_SLOT* next;
    u32 index;
} SMALL_SLOT;

STATIC_ASSERT(sizeof(SMALL_SLOT) <= 16, "SMALL_SLOT must fit in the smallest slot.");

typedef struct SMALL_SLAB {
    struct SMALL_SLAB* next;
    struct SMALL_SLAB* prev;
    u64 tlsf_size;
    _Atomic u32 free_page_mask;  // bit p = 1 if page p is free
    u32 bucket;
    u32 slot;
    u32 pad;
} SMALL_SLAB;

STATIC_ASSERT(sizeof(SMALL_SLAB) <= SMALL_SLAB_HEADER_SIZE, "SMALL_SLAB must fit in SMALL_SLAB_HEADER_SIZE.");

typedef struct SMALL_PAGE {
    SMALL_SLAB* slab;
    _Atomic(struct SMALL_THREAD*) owner;
    struct SMALL_PAGE* next;
    struct SMALL_PAGE* prev;
    SMALL_SLOT* local_free;
    _Atomic uintptr_t remote_free;  // bit 0 = SMALL_REMOTE_ABANDONED
    u16 slot_size;
    u16 slot_count;
    u16 slots_offset;  // from page_addr, aligned to 16
    u16 used_count;
    u16 bump_index;
    u8 class_index;
    u8 page_index;
    u8 state;
    u8 pad[3];
} SMALL_PAGE;

typedef struct SMALL_THREAD {
    SMALL_PAGE* active[SMALL_CLASS_COUNT];
    SMALL_PAGE* full[SMALL_CLASS_COUNT];
    struct SMALL_THREAD* next;
    struct SMALL_THREAD* prev;
    u32 generation;
    // Written only by the owning thread (relaxed load + store, zero atomic RMW on the fast path).
    // Read concurrently by stats queries under small->mutex.
    _Atomic i64 used_delta;
    _Atomic i64 alloc_count_delta;
    _Atomic u64 alloc_total;
    _Atomic i64 tag_deltas[SMALL_MAX_TAGS];
    _Atomic u64 tag_added[SMALL_MAX_TAGS];
    _Atomic u64 tag_removed[SMALL_MAX_TAGS];
} SMALL_THREAD;

typedef struct SMALL_TLS_ENTRY {
    SMALL_THREAD* thread;
    u32 generation;
} SMALL_TLS_ENTRY;

static _Thread_local SMALL_TLS_ENTRY small_tls;
static _Atomic u32 small_global_generation;
static u32 small_generation_counter;
static SMALL_BLOCKS* small_active_instance;

// Fixed-point reciprocals ceil(65536 / k) for slot_size = k * 16, exact for all offsets < 4096.
static const u32 small_inv_k[SMALL_CLASS_COUNT] = {
    65536U, 32768U, 21846U, 16384U, 13108U, 10923U,
    9363U, 8192U, 6554U, 5462U, 4682U, 4096U};

// --- Geometry helpers ---

static uintptr_t page_base_of(const SMALL_PAGE* page) {
    return (uintptr_t)page & ~((uintptr_t)SMALL_PAGE_SIZE - 1U);
}

static SMALL_PAGE* page_at(SMALL_SLAB* slab, u32 page_index) {
    uintptr_t page_addr = (uintptr_t)slab + (uintptr_t)page_index * SMALL_PAGE_SIZE;
    return (SMALL_PAGE*)(page_index == 0 ? page_addr + SMALL_SLAB_HEADER_SIZE : page_addr);
}

static SMALL_PAGE* page_from_ptr(SMALL_SLAB* slab, const void* ptr) {
    uintptr_t slab_addr = (uintptr_t)slab;
    uintptr_t page_addr = (uintptr_t)ptr & ~((uintptr_t)SMALL_PAGE_SIZE - 1U);
    return (SMALL_PAGE*)(page_addr == slab_addr ? slab_addr + SMALL_SLAB_HEADER_SIZE : page_addr);
}

static _Atomic u8* page_tags(SMALL_PAGE* page) {
    return (_Atomic u8*)(page + 1);
}

static u8* page_slots(SMALL_PAGE* page) {
    return (u8*)page_base_of(page) + page->slots_offset;
}

static b8 slot_index_of(SMALL_PAGE* page, const void* ptr, u32* out_index) {
    uintptr_t offset = (uintptr_t)ptr - page_base_of(page);
    if (offset < page->slots_offset) return false;
    u32 rel = (u32)(offset - page->slots_offset);
    u32 idx = ((rel >> 4) * small_inv_k[page->class_index]) >> 16;
    if (idx >= page->slot_count || idx * (u32)page->slot_size != rel) return false;
    *out_index = idx;
    return true;
}

// --- Doubly-linked page list helpers ---

static void page_list_push(SMALL_PAGE** head, SMALL_PAGE* page) {
    page->prev = 0;
    page->next = *head;
    if (*head) (*head)->prev = page;
    *head = page;
}

static void page_list_remove(SMALL_PAGE** head, SMALL_PAGE* page) {
    if (page->prev) page->prev->next = page->next;
    else *head = page->next;
    if (page->next) page->next->prev = page->prev;
    page->prev = 0;
    page->next = 0;
}

// --- Lock-free 2-choice 8-slot slab directory ---

static u32 slab_bucket_primary(uintptr_t slab_addr) {
    u64 x = (u64)(slab_addr >> 16);
    x ^= x >> 16;
    x *= 0x9e3779b97f4a7c15ULL;
    return (u32)(x >> 32) & (SMALL_SLAB_BUCKETS - 1U);
}

static u32 slab_bucket_secondary(uintptr_t slab_addr, u32 b1) {
    u64 x = (u64)(slab_addr >> 16);
    x ^= x >> 16;
    x *= 0x9e3779b97f4a7c15ULL;
    u32 b2 = (u32)((x >> 48) ^ (x >> 17)) & (SMALL_SLAB_BUCKETS - 1U);
    if (b2 == b1) b2 = (b1 + 1U) & (SMALL_SLAB_BUCKETS - 1U);
    return b2;
}

static void slab_buckets(uintptr_t slab_addr, u32* out_b1, u32* out_b2) {
    u32 b1 = slab_bucket_primary(slab_addr);
    *out_b1 = b1;
    *out_b2 = slab_bucket_secondary(slab_addr, b1);
}

static SMALL_SLAB* slab_lookup(const SMALL_BLOCKS* small, const void* ptr) {
    uintptr_t slab_addr = (uintptr_t)ptr & ~((uintptr_t)SMALL_SLAB_SIZE - 1U);
    if (!slab_addr) return 0;
    u32 b1 = slab_bucket_primary(slab_addr);
    for (u32 i = 0; i < SMALL_SLAB_BUCKET_SLOTS; ++i) {
        if (atomic_load_explicit(&small->buckets[b1][i], memory_order_acquire) == slab_addr) {
            return (SMALL_SLAB*)slab_addr;
        }
    }
    if (atomic_load_explicit(&small->secondary_count, memory_order_acquire) != 0) {
        u32 b2 = slab_bucket_secondary(slab_addr, b1);
        for (u32 i = 0; i < SMALL_SLAB_BUCKET_SLOTS; ++i) {
            if (atomic_load_explicit(&small->buckets[b2][i], memory_order_acquire) == slab_addr) {
                return (SMALL_SLAB*)slab_addr;
            }
        }
    }
    return 0;
}

// Called with small->mutex held.
static b8 slab_directory_insert(SMALL_BLOCKS* small, SMALL_SLAB* slab) {
    uintptr_t slab_addr = (uintptr_t)slab;
    u32 b1, b2;
    slab_buckets(slab_addr, &b1, &b2);
    for (u32 i = 0; i < SMALL_SLAB_BUCKET_SLOTS; ++i) {
        if (atomic_load_explicit(&small->buckets[b1][i], memory_order_relaxed) == 0) {
            slab->bucket = b1;
            slab->slot = i;
            atomic_store_explicit(&small->buckets[b1][i], slab_addr, memory_order_release);
            return true;
        }
    }
    for (u32 i = 0; i < SMALL_SLAB_BUCKET_SLOTS; ++i) {
        if (atomic_load_explicit(&small->buckets[b2][i], memory_order_relaxed) == 0) {
            slab->bucket = b2;
            slab->slot = i;
            u32 prev = atomic_load_explicit(&small->secondary_count, memory_order_relaxed);
            atomic_store_explicit(&small->secondary_count, prev + 1U, memory_order_release);
            atomic_store_explicit(&small->buckets[b2][i], slab_addr, memory_order_release);
            return true;
        }
    }
    return false;
}

// Called with small->mutex held.
static void slab_directory_remove(SMALL_BLOCKS* small, SMALL_SLAB* slab) {
    u32 b1, b2;
    slab_buckets((uintptr_t)slab, &b1, &b2);
    atomic_store_explicit(&small->buckets[slab->bucket][slab->slot], 0, memory_order_release);
    if (slab->bucket == b2) {
        u32 prev = atomic_load_explicit(&small->secondary_count, memory_order_relaxed);
        atomic_store_explicit(&small->secondary_count, prev - 1U, memory_order_release);
    }
}

// --- Thread-local stats helpers (owning thread writes only) ---

static void thread_stats_add(SMALL_THREAD* thread, u8 tag, u16 slot_size) {
    i64 used = atomic_load_explicit(&thread->used_delta, memory_order_relaxed) + (i64)slot_size;
    atomic_store_explicit(&thread->used_delta, used, memory_order_relaxed);
    i64 count = atomic_load_explicit(&thread->alloc_count_delta, memory_order_relaxed) + 1;
    atomic_store_explicit(&thread->alloc_count_delta, count, memory_order_relaxed);
    u64 total = atomic_load_explicit(&thread->alloc_total, memory_order_relaxed) + 1U;
    atomic_store_explicit(&thread->alloc_total, total, memory_order_relaxed);
    i64 tagged = atomic_load_explicit(&thread->tag_deltas[tag], memory_order_relaxed) + (i64)slot_size;
    atomic_store_explicit(&thread->tag_deltas[tag], tagged, memory_order_relaxed);
    u64 added = atomic_load_explicit(&thread->tag_added[tag], memory_order_relaxed) + (u64)slot_size;
    atomic_store_explicit(&thread->tag_added[tag], added, memory_order_relaxed);
}

static void thread_stats_sub(SMALL_THREAD* thread, u8 tag, u16 slot_size) {
    i64 used = atomic_load_explicit(&thread->used_delta, memory_order_relaxed) - (i64)slot_size;
    atomic_store_explicit(&thread->used_delta, used, memory_order_relaxed);
    i64 count = atomic_load_explicit(&thread->alloc_count_delta, memory_order_relaxed) - 1;
    atomic_store_explicit(&thread->alloc_count_delta, count, memory_order_relaxed);
    i64 tagged = atomic_load_explicit(&thread->tag_deltas[tag], memory_order_relaxed) - (i64)slot_size;
    atomic_store_explicit(&thread->tag_deltas[tag], tagged, memory_order_relaxed);
    u64 removed = atomic_load_explicit(&thread->tag_removed[tag], memory_order_relaxed) + (u64)slot_size;
    atomic_store_explicit(&thread->tag_removed[tag], removed, memory_order_relaxed);
}

// Called with small->mutex held, only by the owning thread.
static void thread_stats_commit_and_reset(SMALL_BLOCKS* small, SMALL_THREAD* thread) {
    small->base_used += atomic_load_explicit(&thread->used_delta, memory_order_relaxed);
    small->base_alloc_count += atomic_load_explicit(&thread->alloc_count_delta, memory_order_relaxed);
    small->base_alloc_total += atomic_load_explicit(&thread->alloc_total, memory_order_relaxed);
    atomic_store_explicit(&thread->used_delta, 0, memory_order_relaxed);
    atomic_store_explicit(&thread->alloc_count_delta, 0, memory_order_relaxed);
    atomic_store_explicit(&thread->alloc_total, 0, memory_order_relaxed);
    for (u32 i = 0; i < SMALL_MAX_TAGS; ++i) {
        i64 d = atomic_load_explicit(&thread->tag_deltas[i], memory_order_relaxed);
        if (d) {
            small->base_tagged[i] += d;
            atomic_store_explicit(&thread->tag_deltas[i], 0, memory_order_relaxed);
        }
        u64 a = atomic_load_explicit(&thread->tag_added[i], memory_order_relaxed);
        if (a) {
            small->base_tag_added[i] += a;
            atomic_store_explicit(&thread->tag_added[i], 0, memory_order_relaxed);
        }
        u64 r = atomic_load_explicit(&thread->tag_removed[i], memory_order_relaxed);
        if (r) {
            small->base_tag_removed[i] += r;
            atomic_store_explicit(&thread->tag_removed[i], 0, memory_order_relaxed);
        }
    }
}

// --- Page & slab lifecycle ---

static void page_init(SMALL_PAGE* page, SMALL_SLAB* slab, u32 page_index, u32 class_index) {
    u16 slot_size = small_class_size(class_index);
    u32 header_bytes = (page_index == 0 ? SMALL_SLAB_HEADER_SIZE : 0U) + (u32)sizeof(SMALL_PAGE);
    u32 max_slots = (SMALL_PAGE_SIZE - header_bytes) / ((u32)slot_size + 1U);
    u32 slots_offset = 0;
    while (max_slots > 0) {
        slots_offset = (header_bytes + max_slots + 15U) & ~15U;
        if (slots_offset + max_slots * (u32)slot_size <= SMALL_PAGE_SIZE) break;
        max_slots--;
    }

    page->slab = slab;
    atomic_init(&page->owner, 0);
    page->next = 0;
    page->prev = 0;
    page->local_free = 0;
    atomic_init(&page->remote_free, 0);
    page->slot_size = slot_size;
    page->slot_count = (u16)max_slots;
    page->slots_offset = (u16)slots_offset;
    page->used_count = 0;
    page->bump_index = 0;
    page->class_index = (u8)class_index;
    page->page_index = (u8)page_index;
    page->state = SMALL_PAGE_ACTIVE;

    platform_zero_memory(page_tags(page), max_slots);
}

// Called with small->mutex held.
static void slab_free_page(SMALL_BLOCKS* small, SMALL_PAGE* page) {
    SMALL_SLAB* slab = page->slab;
    u32 mask = atomic_load_explicit(&slab->free_page_mask, memory_order_relaxed) | (1U << page->page_index);
    atomic_store_explicit(&slab->free_page_mask, mask, memory_order_release);
    if (mask != ((1U << SMALL_PAGES_PER_SLAB) - 1U)) return;

    // Whole slab is free: unlink from list, remove from directory, return to backing heap.
    if (slab->prev) slab->prev->next = slab->next;
    else small->slabs_head = slab->next;
    if (slab->next) slab->next->prev = slab->prev;
    slab->prev = 0;
    slab->next = 0;

    slab_directory_remove(small, slab);
    small->slab_bytes -= slab->tlsf_size;
    small->slab_count--;
    small->free_slab(small->user, slab);
}

// Called with small->mutex held.
static SMALL_PAGE* slab_take_page(SMALL_BLOCKS* small, u32 class_index) {
    SMALL_SLAB* slab = small->slabs_head;
    u32 mask = 0;
    while (slab) {
        mask = atomic_load_explicit(&slab->free_page_mask, memory_order_relaxed);
        if (mask) break;
        slab = slab->next;
    }
    if (!slab) {
        u64 block_size = 0;
        slab = small->alloc_slab(small->user, SMALL_SLAB_SIZE, SMALL_SLAB_SIZE, &block_size);
        if (!slab) return 0;
        slab->next = 0;
        slab->prev = 0;
        slab->tlsf_size = block_size;
        mask = (1U << SMALL_PAGES_PER_SLAB) - 1U;
        atomic_init(&slab->free_page_mask, mask);
        slab->bucket = 0;
        slab->slot = 0;
        slab->pad = 0;
        if (!slab_directory_insert(small, slab)) {
            small->free_slab(small->user, slab);
            return 0;
        }
        slab->next = small->slabs_head;
        if (small->slabs_head) small->slabs_head->prev = slab;
        small->slabs_head = slab;
        small->slab_bytes += block_size;
        small->slab_count++;
    }
    u32 page_index = (u32)__builtin_ctz(mask);
    SMALL_PAGE* page = page_at(slab, page_index);
    page_init(page, slab, page_index, class_index);
    // Publish initialized page before clearing its free bit for lock-free lookups.
    atomic_store_explicit(&slab->free_page_mask, mask & ~(1U << page_index), memory_order_release);
    return page;
}

static u32 drain_list_into_local(SMALL_PAGE* page, uintptr_t list) {
    list &= ~SMALL_REMOTE_ABANDONED;
    if (!list) return 0;
    SMALL_SLOT* head = (SMALL_SLOT*)list;
    SMALL_SLOT* tail = head;
    u32 count = 1;
    while (tail->next) {
        tail = tail->next;
        count++;
    }
    tail->next = page->local_free;
    page->local_free = head;
    return count;
}

static u32 drain_remote(SMALL_PAGE* page) {
    uintptr_t list = atomic_exchange_explicit(&page->remote_free, 0, memory_order_acquire);
    u32 count = drain_list_into_local(page, list);
    if (count) page->used_count = (u16)(page->used_count - count);
    return count;
}

// Called with small->mutex held.
static void abandon_page(SMALL_BLOCKS* small, SMALL_PAGE* page) {
    uintptr_t list = atomic_exchange_explicit(&page->remote_free, SMALL_REMOTE_ABANDONED, memory_order_acq_rel);
    u32 count = drain_list_into_local(page, list);
    if (count) page->used_count = (u16)(page->used_count - count);
    atomic_store_explicit(&page->owner, 0, memory_order_relaxed);
    if (page->used_count == 0) {
        slab_free_page(small, page);
    } else if (page->local_free || page->bump_index < page->slot_count) {
        page->state = SMALL_PAGE_ABANDONED;
        page_list_push(&small->abandoned[page->class_index], page);
    } else {
        // Still completely full; a cross-thread free will publish it to abandoned[].
        page->state = SMALL_PAGE_FULL;
    }
}

// --- Thread exit destructor registration ---

static void thread_cleanup(SMALL_BLOCKS* small, SMALL_THREAD* thread) {
    thread_stats_commit_and_reset(small, thread);
    for (u32 c = 0; c < SMALL_CLASS_COUNT; ++c) {
        SMALL_PAGE* page = thread->active[c];
        thread->active[c] = 0;
        while (page) {
            SMALL_PAGE* next = page->next;
            page->prev = 0;
            page->next = 0;
            abandon_page(small, page);
            page = next;
        }
        page = thread->full[c];
        thread->full[c] = 0;
        while (page) {
            SMALL_PAGE* next = page->next;
            page->prev = 0;
            page->next = 0;
            abandon_page(small, page);
            page = next;
        }
    }
    if (thread->prev) thread->prev->next = thread->next;
    else small->threads_head = thread->next;
    if (thread->next) thread->next->prev = thread->prev;
    platform_free(thread, false);
}

static void on_thread_exit(void* unused) {
    (void)unused;
    SMALL_THREAD* thread = small_tls.thread;
    u32 gen = small_tls.generation;
    small_tls.thread = 0;
    small_tls.generation = 0;
    if (!thread || !gen) return;
    if (gen != atomic_load_explicit(&small_global_generation, memory_order_acquire)) return;
    SMALL_BLOCKS* small = small_active_instance;
    if (!small) return;
    if (!ymutex_lock(small->mutex)) return;
    if (small->generation == gen && small_active_instance == small) {
        thread_cleanup(small, thread);
    }
    ymutex_unlock(small->mutex);
}

#if defined(YPLATFORM_WINDOWS)
static DWORD small_fls_index = FLS_OUT_OF_INDEXES;
static INIT_ONCE small_tls_once = INIT_ONCE_STATIC_INIT;

static void WINAPI small_fls_callback(PVOID data) {
    on_thread_exit(data);
}

static BOOL CALLBACK small_tls_key_init(PINIT_ONCE once, PVOID param, PVOID* ctx) {
    (void)once;
    (void)param;
    (void)ctx;
    small_fls_index = FlsAlloc(small_fls_callback);
    return TRUE;
}

static void register_thread_destructor(void) {
    InitOnceExecuteOnce(&small_tls_once, small_tls_key_init, 0, 0);
    if (small_fls_index != FLS_OUT_OF_INDEXES) {
        FlsSetValue(small_fls_index, (PVOID)1);
    }
}
#elif !defined(YPLATFORM_NONE)
static pthread_key_t small_tls_key;
static pthread_once_t small_tls_once = PTHREAD_ONCE_INIT;

static void small_tls_key_init(void) {
    pthread_key_create(&small_tls_key, on_thread_exit);
}

static void register_thread_destructor(void) {
    pthread_once(&small_tls_once, small_tls_key_init);
    pthread_setspecific(small_tls_key, (void*)1);
}
#else
static void register_thread_destructor(void) {
}
#endif

static SMALL_THREAD* thread_attach(SMALL_BLOCKS* small) {
    if (small_tls.thread && small_tls.generation == small->generation) return small_tls.thread;
    SMALL_THREAD* thread = platform_allocate(sizeof(SMALL_THREAD), false);
    if (!thread) return 0;
    platform_zero_memory(thread, sizeof(SMALL_THREAD));
    thread->generation = small->generation;

    if (!ymutex_lock(small->mutex)) {
        platform_free(thread, false);
        return 0;
    }
    thread->next = small->threads_head;
    if (small->threads_head) small->threads_head->prev = thread;
    small->threads_head = thread;
    ymutex_unlock(small->mutex);

    small_tls.thread = thread;
    small_tls.generation = small->generation;
    register_thread_destructor();
    return thread;
}

// --- Public API ---

void small_blocks_init(SMALL_BLOCKS* small, YMUTEX* mutex, SMALL_SLAB_ALLOC_FN alloc_slab, SMALL_SLAB_FREE_FN free_slab, SMALL_COMMIT_FN on_commit, void* user) {
    platform_zero_memory(small, sizeof(SMALL_BLOCKS));
    small->mutex = mutex;
    small->alloc_slab = alloc_slab;
    small->free_slab = free_slab;
    small->on_commit = on_commit;
    small->user = user;
    small_generation_counter++;
    if (!small_generation_counter) small_generation_counter = 1;
    small->generation = small_generation_counter;
    small_active_instance = small;
    atomic_store_explicit(&small_global_generation, small->generation, memory_order_release);
}

void small_blocks_shutdown(SMALL_BLOCKS* small) {
    if (!small->generation) return;
    atomic_store_explicit(&small_global_generation, 0, memory_order_release);
    if (ymutex_lock(small->mutex)) {
        small->generation = 0;
        if (small_active_instance == small) small_active_instance = 0;
        while (small->threads_head) {
            thread_cleanup(small, small->threads_head);
        }
        // Any remaining abandoned pages whose slabs are still allocated: free their slabs directly.
        for (u32 c = 0; c < SMALL_CLASS_COUNT; ++c) small->abandoned[c] = 0;
        while (small->slabs_head) {
            SMALL_SLAB* slab = small->slabs_head;
            small->slabs_head = slab->next;
            slab_directory_remove(small, slab);
            small->slab_bytes -= slab->tlsf_size;
            small->slab_count--;
            small->free_slab(small->user, slab);
        }
        ymutex_unlock(small->mutex);
    }
    if (small_tls.generation != 0) {
        small_tls.thread = 0;
        small_tls.generation = 0;
    }
}

static void* page_pop_slot(SMALL_PAGE* page, u8 tag) {
    SMALL_SLOT* slot = page->local_free;
    u32 idx;
    if (slot) {
        page->local_free = slot->next;
        idx = slot->index;
    } else if (page->bump_index < page->slot_count) {
        idx = page->bump_index++;
        slot = (SMALL_SLOT*)(page_slots(page) + idx * (u32)page->slot_size);
    } else {
        if (!atomic_load_explicit(&page->remote_free, memory_order_relaxed)) return 0;
        if (!drain_remote(page)) return 0;
        slot = page->local_free;
        page->local_free = slot->next;
        idx = slot->index;
    }
    atomic_store_explicit(&page_tags(page)[idx], (u8)(tag + 1U), memory_order_relaxed);
    page->used_count++;
    return slot;
}

static SMALL_PAGE* acquire_page(SMALL_BLOCKS* small, SMALL_THREAD* thread, u32 class_index) {
    // First check full pages owned by this thread for any remote frees (avoids unbounded growth in producer-consumer).
    for (SMALL_PAGE* page = thread->full[class_index]; page; page = page->next) {
        if (atomic_load_explicit(&page->remote_free, memory_order_relaxed) != 0 && drain_remote(page)) {
            page_list_remove(&thread->full[class_index], page);
            page->state = SMALL_PAGE_ACTIVE;
            page_list_push(&thread->active[class_index], page);
            return page;
        }
    }

    if (!ymutex_lock(small->mutex)) return 0;
    thread_stats_commit_and_reset(small, thread);
    if (small->on_commit) small->on_commit(small->user);
    SMALL_PAGE* page = small->abandoned[class_index];
    if (page) {
        page_list_remove(&small->abandoned[class_index], page);
        atomic_store_explicit(&page->owner, thread, memory_order_release);
        atomic_store_explicit(&page->remote_free, 0, memory_order_release);
    } else {
        page = slab_take_page(small, class_index);
        if (page) atomic_store_explicit(&page->owner, thread, memory_order_release);
    }
    ymutex_unlock(small->mutex);

    if (page) {
        page->state = SMALL_PAGE_ACTIVE;
        page_list_push(&thread->active[class_index], page);
    }
    return page;
}

void* small_blocks_allocate(SMALL_BLOCKS* small, u64 size, u8 tag) {
    SMALL_THREAD* thread = small_tls.thread;
    if (!thread || small_tls.generation != small->generation) {
        thread = thread_attach(small);
        if (!thread) return 0;
    }

    u32 class_index = small_class_of(size);
    SMALL_PAGE* page = thread->active[class_index];
    while (page) {
        void* slot = page_pop_slot(page, tag);
        if (slot) {
            thread_stats_add(thread, tag, page->slot_size);
            return slot;
        }
        // Page is full: move it to full list and try next active page.
        SMALL_PAGE* next = page->next;
        page_list_remove(&thread->active[class_index], page);
        page->state = SMALL_PAGE_FULL;
        page_list_push(&thread->full[class_index], page);
        page = next;
    }

    page = acquire_page(small, thread, class_index);
    if (!page) return 0;
    void* slot = page_pop_slot(page, tag);
    if (slot) thread_stats_add(thread, tag, page->slot_size);
    return slot;
}

SMALL_FREE_RESULT small_blocks_free(SMALL_BLOCKS* small, void* block) {
    SMALL_SLAB* slab = slab_lookup(small, block);
    if (!slab) return SMALL_FREE_NOT_OURS;

    u32 page_index = (u32)(((uintptr_t)block - (uintptr_t)slab) >> 12);
    if (atomic_load_explicit(&slab->free_page_mask, memory_order_acquire) & (1U << page_index)) {
        return SMALL_FREE_INVALID;
    }

    SMALL_PAGE* page = page_from_ptr(slab, block);
    u32 idx = 0;
    if (!slot_index_of(page, block, &idx)) return SMALL_FREE_INVALID;

    _Atomic u8* tags = page_tags(page);
    SMALL_THREAD* self = small_tls.thread;
    SMALL_THREAD* owner = atomic_load_explicit(&page->owner, memory_order_relaxed);
    if (self && small_tls.generation == small->generation && owner == self) {
        // Same-thread fast path.
        u8 tag_plus_1 = atomic_load_explicit(&tags[idx], memory_order_relaxed);
        if (!tag_plus_1) return SMALL_FREE_TWICE;
        atomic_store_explicit(&tags[idx], 0, memory_order_relaxed);
        u8 tag = (u8)(tag_plus_1 - 1U);
        u16 slot_size = page->slot_size;

        SMALL_SLOT* slot = (SMALL_SLOT*)block;
        slot->next = page->local_free;
        slot->index = idx;
        page->local_free = slot;
        page->used_count--;
        thread_stats_sub(self, tag, slot_size);

        u32 c = page->class_index;
        if (page->state == SMALL_PAGE_FULL) {
            page_list_remove(&self->full[c], page);
            page->state = SMALL_PAGE_ACTIVE;
            page_list_push(&self->active[c], page);
        } else if (page->used_count == 0 && (page->prev || page->next)) {
            // Keep one empty page per class per thread to avoid thrashing the mutex.
            b8 has_other_empty = false;
            for (SMALL_PAGE* other = self->active[c]; other; other = other->next) {
                if (other != page && other->used_count == 0) {
                    has_other_empty = true;
                    break;
                }
            }
            if (has_other_empty) {
                page_list_remove(&self->active[c], page);
                if (ymutex_lock(small->mutex)) {
                    slab_free_page(small, page);
                    ymutex_unlock(small->mutex);
                }
            }
        }
        return SMALL_FREE_OK;
    }

    // Cross-thread free path.
    u8 tag_plus_1 = atomic_exchange_explicit(&tags[idx], 0, memory_order_acq_rel);
    if (!tag_plus_1) return SMALL_FREE_TWICE;
    u8 tag = (u8)(tag_plus_1 - 1U);
    u16 slot_size = page->slot_size;  // Read while used_count still pins this page.

    SMALL_SLOT* slot = (SMALL_SLOT*)block;
    slot->index = idx;
    uintptr_t head = atomic_load_explicit(&page->remote_free, memory_order_acquire);
    for (;;) {
        if (head & SMALL_REMOTE_ABANDONED) {
            if (!ymutex_lock(small->mutex)) break;
            head = atomic_load_explicit(&page->remote_free, memory_order_acquire);
            if (head & SMALL_REMOTE_ABANDONED) {
                slot->next = page->local_free;
                page->local_free = slot;
                page->used_count--;
                if (page->used_count == 0) {
                    if (page->state == SMALL_PAGE_ABANDONED) {
                        page_list_remove(&small->abandoned[page->class_index], page);
                    }
                    slab_free_page(small, page);
                } else if (page->state == SMALL_PAGE_FULL) {
                    page->state = SMALL_PAGE_ABANDONED;
                    page_list_push(&small->abandoned[page->class_index], page);
                }
                ymutex_unlock(small->mutex);
                break;
            }
            ymutex_unlock(small->mutex);
            continue;
        }
        slot->next = (SMALL_SLOT*)head;
        if (atomic_compare_exchange_weak_explicit(&page->remote_free, &head, (uintptr_t)slot, memory_order_release, memory_order_acquire)) {
            break;
        }
    }

    if (self && small_tls.generation == small->generation) {
        thread_stats_sub(self, tag, slot_size);
    } else if (ymutex_lock(small->mutex)) {
        small->base_used -= (i64)slot_size;
        small->base_alloc_count -= 1;
        small->base_tagged[tag] -= (i64)slot_size;
        small->base_tag_removed[tag] += (u64)slot_size;
        ymutex_unlock(small->mutex);
    }
    return SMALL_FREE_OK;
}

b8 small_blocks_get_info(const SMALL_BLOCKS* small, const void* block, u64* out_size, u8* out_tag) {
    SMALL_SLAB* slab = slab_lookup(small, block);
    if (!slab) return false;
    u32 page_index = (u32)(((uintptr_t)block - (uintptr_t)slab) >> 12);
    if (atomic_load_explicit(&slab->free_page_mask, memory_order_acquire) & (1U << page_index)) {
        return false;
    }
    SMALL_PAGE* page = page_from_ptr(slab, block);
    u32 idx = 0;
    if (!slot_index_of(page, block, &idx)) return false;
    u8 tag_plus_1 = atomic_load_explicit(&page_tags(page)[idx], memory_order_acquire);
    if (!tag_plus_1) return false;
    if (out_size) *out_size = page->slot_size;
    if (out_tag) *out_tag = (u8)(tag_plus_1 - 1U);
    return true;
}

b8 small_blocks_is_slab(const SMALL_BLOCKS* small, const void* block) {
    if (!block || ((uintptr_t)block & (SMALL_SLAB_SIZE - 1U)) != 0) return false;
    return slab_lookup(small, block) == (const SMALL_SLAB*)block;
}

b8 small_blocks_contains_address(const SMALL_BLOCKS* small, const void* ptr) {
    if (!ptr) return false;
    return slab_lookup(small, ptr) != 0;
}

void small_blocks_visit(const SMALL_BLOCKS* small, void (*visit)(void* user, void* block, u64 slot_size, u8 tag), void* user) {
    if (!small || !visit) return;
    for (SMALL_SLAB* slab = small->slabs_head; slab; slab = slab->next) {
        u32 free_mask = atomic_load_explicit(&slab->free_page_mask, memory_order_relaxed);
        for (u32 p = 0; p < SMALL_PAGES_PER_SLAB; ++p) {
            if (free_mask & (1U << p)) continue;
            SMALL_PAGE* page = page_at(slab, p);
            _Atomic u8* tags = page_tags(page);
            u8* slots = page_slots(page);
            for (u32 i = 0; i < page->slot_count; ++i) {
                u8 tag_plus_1 = atomic_load_explicit(&tags[i], memory_order_acquire);
                if (tag_plus_1) {
                    visit(user, slots + i * (u32)page->slot_size, page->slot_size, (u8)(tag_plus_1 - 1U));
                }
            }
        }
    }
}

void small_blocks_stats(const SMALL_BLOCKS* small, SMALL_STATS* out_stats) {
    i64 used = small->base_used;
    i64 alloc_count = small->base_alloc_count;
    u64 alloc_total = small->base_alloc_total;
    i64 tagged[SMALL_MAX_TAGS];
    u64 added[SMALL_MAX_TAGS];
    u64 removed[SMALL_MAX_TAGS];
    for (u32 i = 0; i < SMALL_MAX_TAGS; ++i) {
        tagged[i] = small->base_tagged[i];
        added[i] = small->base_tag_added[i];
        removed[i] = small->base_tag_removed[i];
    }
    for (const SMALL_THREAD* t = small->threads_head; t; t = t->next) {
        used += atomic_load_explicit(&t->used_delta, memory_order_relaxed);
        alloc_count += atomic_load_explicit(&t->alloc_count_delta, memory_order_relaxed);
        alloc_total += atomic_load_explicit(&t->alloc_total, memory_order_relaxed);
        for (u32 i = 0; i < SMALL_MAX_TAGS; ++i) {
            tagged[i] += atomic_load_explicit(&t->tag_deltas[i], memory_order_relaxed);
            added[i] += atomic_load_explicit(&t->tag_added[i], memory_order_relaxed);
            removed[i] += atomic_load_explicit(&t->tag_removed[i], memory_order_relaxed);
        }
    }
    out_stats->used = used > 0 ? (u64)used : 0;
    out_stats->alloc_count = alloc_count > 0 ? (u64)alloc_count : 0;
    out_stats->total_allocations = alloc_total;
    out_stats->slab_bytes = small->slab_bytes;
    out_stats->slab_count = small->slab_count;
    for (u32 i = 0; i < SMALL_MAX_TAGS; ++i) {
        out_stats->tagged[i] = tagged[i] > 0 ? (u64)tagged[i] : 0;
        out_stats->tag_added[i] = added[i];
        out_stats->tag_removed[i] = removed[i];
    }
}

void small_blocks_take_deltas(SMALL_BLOCKS* small, u64 out_added[SMALL_MAX_TAGS], u64 out_removed[SMALL_MAX_TAGS]) {
    SMALL_STATS stats;
    small_blocks_stats(small, &stats);
    for (u32 i = 0; i < SMALL_MAX_TAGS; ++i) {
        out_added[i] = stats.tag_added[i] >= small->reported_tag_added[i] ? stats.tag_added[i] - small->reported_tag_added[i] : 0;
        out_removed[i] = stats.tag_removed[i] >= small->reported_tag_removed[i] ? stats.tag_removed[i] - small->reported_tag_removed[i] : 0;
        small->reported_tag_added[i] = stats.tag_added[i];
        small->reported_tag_removed[i] = stats.tag_removed[i];
    }
}

b8 small_blocks_check(const SMALL_BLOCKS* small, u64* out_small_used, u64* out_slab_tlsf_bytes) {
    u64 small_used = 0;
    u64 slab_bytes = 0;
    for (SMALL_SLAB* slab = small->slabs_head; slab; slab = slab->next) {
        if (slab->bucket >= SMALL_SLAB_BUCKETS || slab->slot >= SMALL_SLAB_BUCKET_SLOTS) return false;
        if (atomic_load_explicit(&small->buckets[slab->bucket][slab->slot], memory_order_relaxed) != (uintptr_t)slab) return false;
        slab_bytes += slab->tlsf_size;
        u32 free_mask = atomic_load_explicit(&slab->free_page_mask, memory_order_relaxed);
        for (u32 p = 0; p < SMALL_PAGES_PER_SLAB; ++p) {
            if (free_mask & (1U << p)) continue;
            SMALL_PAGE* page = page_at(slab, p);
            if (page->slab != slab || page->page_index != p || page->class_index >= SMALL_CLASS_COUNT) return false;
            if (page->bump_index > page->slot_count) return false;
            _Atomic u8* tags = page_tags(page);
            u32 live = 0;
            for (u32 i = 0; i < page->slot_count; ++i) {
                if (atomic_load_explicit(&tags[i], memory_order_relaxed) != 0) live++;
            }
            u32 local_n = 0;
            for (SMALL_SLOT* s = page->local_free; s; s = s->next) {
                u32 idx = 0;
                if (++local_n > page->slot_count || !slot_index_of(page, s, &idx)) return false;
                if (atomic_load_explicit(&tags[idx], memory_order_relaxed) != 0) return false;
            }
            u32 remote_n = 0;
            uintptr_t remote = atomic_load_explicit(&page->remote_free, memory_order_relaxed) & ~SMALL_REMOTE_ABANDONED;
            for (SMALL_SLOT* s = (SMALL_SLOT*)remote; s; s = s->next) {
                u32 idx = 0;
                if (++remote_n > page->slot_count || !slot_index_of(page, s, &idx)) return false;
                if (atomic_load_explicit(&tags[idx], memory_order_relaxed) != 0) return false;
            }
            if (page->used_count != live + remote_n) return false;
            if (live + local_n + remote_n != page->bump_index) return false;
            small_used += (u64)live * (u64)page->slot_size;
        }
    }
    if (slab_bytes != small->slab_bytes) return false;
    if (out_small_used) *out_small_used = small_used;
    if (out_slab_tlsf_bytes) *out_slab_tlsf_bytes = slab_bytes;
    return true;
}
