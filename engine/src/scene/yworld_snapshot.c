#include "yworld_snapshot.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ysim_math.h"
#include "systems/job_system.h"
#include "yecs.h"
#include "yworld_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define YWORLD_SNAP_DEFAULT_SLOTS 64U
#define YWORLD_SNAP_MAX_SLOTS 4096U
#define YWORLD_SNAP_MAX_DEPTH 8U
#define YWORLD_SNAP_FNV_OFFSET 14695981039346656037ULL
#define YWORLD_SNAP_FNV_PRIME 1099511628211ULL

#if defined(_DEBUG) || YMEMORY_DEBUG
#define YWORLD_SNAP_DEBUG_CHECKS 1
#else
#define YWORLD_SNAP_DEBUG_CHECKS 0
#endif

// ---- FNV-1a canonical little-endian helpers ----

static inline u64 fnv_bytes(u64 h, const void* data, u64 size) {
    const u8* p = (const u8*)data;
    for (u64 i = 0; i < size; ++i) {
        h ^= (u64)p[i];
        h *= YWORLD_SNAP_FNV_PRIME;
    }
    return h;
}

static inline u64 fnv_u32(u64 h, u32 v) {
    const u8 b[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
    return fnv_bytes(h, b, 4);
}

static inline u64 fnv_u64(u64 h, u64 v) {
    const u8 b[8] = {
        (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24),
        (u8)(v >> 32), (u8)(v >> 40), (u8)(v >> 48), (u8)(v >> 56),
    };
    return fnv_bytes(h, b, 8);
}

static inline u64 fnv_f32(u64 h, f32 v) {
    v = ysim_canonicalize_f32(v);
    u32 u;
    memcpy(&u, &v, sizeof(u));
    return fnv_u32(h, u);
}

static inline u64 fnv_f64(u64 h, f64 v) {
    v = ysim_canonicalize_f64(v);
    u64 u;
    memcpy(&u, &v, sizeof(u));
    return fnv_u64(h, u);
}

// ---- Refcounted CoW metadata blob (for ECS slots & sparse tag bitsets) ----

typedef struct YWORLD_SNAP_BLOB {
    u8* data;
    u64 capacity;
    u64 size;
    u64 version;
    u32 refcount;
    struct YWORLD_SNAP_BLOB* next_free;
} YWORLD_SNAP_BLOB;

typedef struct YWORLD_SNAP_ARCH {
    u32 entity_count;
    u32 chunk_count;
    u32 chunk_capacity;
    u32 chunk_size;
    u8** chunks;
#if YWORLD_SNAP_DEBUG_CHECKS
    u64* chunk_hashes;
#endif
    u32 list_capacity;
} YWORLD_SNAP_ARCH;

typedef struct YWORLD_SNAP_EXT_BUF {
    u8* data;
    u64 capacity;
    u64 size;
} YWORLD_SNAP_EXT_BUF;

typedef struct YWORLD_SNAP_SLOT {
    b8 valid;
    u64 tick;
    u32 registration_count;
    YSIM_RNG rng;

    u32 slot_count;
    u32 page_count;
    u32 first_free;
    u32 alive_count;
    YWORLD_SNAP_BLOB* slots_blob;

    u32 tag_count;
    COMPONENT_ID tag_ids[YWORLD_MAX_COMPONENTS];
    YWORLD_SNAP_BLOB* tag_blobs[YWORLD_MAX_COMPONENTS];

    u32 archetype_count;
    u32 archetype_capacity;
    YWORLD_SNAP_ARCH* archetypes;

    u32 ext_count;
    YWORLD_SNAP_EXT_BUF externals[YWORLD_SNAPSHOT_MAX_HOOKS];
} YWORLD_SNAP_SLOT;

struct YWORLD_SNAPSHOT_RING {
    YWORLD* world;
    ALLOCATOR allocator;
    u32 slot_count;
    u32 next_index;
    b8 has_prev;
    u32 prev_index;

    YWORLD_SNAP_SLOT* slots;
    YWORLD_SNAP_BLOB* free_blobs;

    YWORLD_SNAPSHOT_HOOK hooks[YWORLD_SNAPSHOT_MAX_HOOKS];
    u32 hook_count;

    YWORLD_SNAP_COMP_POLICY policies[YWORLD_MAX_COMPONENTS + 1];
    b8 warned_drop[YWORLD_MAX_COMPONENTS + 1];

    // Scratch hash set used only when out_stats != NULL to count unique chunk bytes accurately.
    u8** seen_chunks;
    u32 seen_chunks_cap;
};

static void* snap_alloc(ALLOCATOR* alloc, u64 size, u64 alignment) {
    return allocator_allocate(alloc, size, alignment, MEMORY_TAG_SCENE);
}

static void* snap_realloc(ALLOCATOR* alloc, void* block, u64 old_size, u64 new_size, u64 alignment) {
    return allocator_reallocate(alloc, block, old_size, new_size, alignment, MEMORY_TAG_SCENE);
}

static void snap_free(ALLOCATOR* alloc, void* block, u64 size) {
    if (block) allocator_free(alloc, block, size);
}

static YWORLD_SNAP_BLOB* blob_acquire(YWORLD_SNAPSHOT_RING* ring, u64 needed_size, u64 version) {
    YWORLD_SNAP_BLOB** prev = &ring->free_blobs;
    YWORLD_SNAP_BLOB* best = 0;
    YWORLD_SNAP_BLOB** best_prev = 0;
    while (*prev) {
        YWORLD_SNAP_BLOB* b = *prev;
        if (b->capacity >= needed_size) {
            if (!best || b->capacity < best->capacity) {
                best = b;
                best_prev = prev;
            }
        }
        prev = &b->next_free;
    }
    if (best) {
        *best_prev = best->next_free;
        best->next_free = 0;
        best->size = needed_size;
        best->version = version;
        best->refcount = 1U;
        return best;
    }
    YWORLD_SNAP_BLOB* blob = snap_alloc(&ring->allocator, sizeof(*blob), _Alignof(YWORLD_SNAP_BLOB));
    if (!blob) return 0;
    blob->data = needed_size ? snap_alloc(&ring->allocator, needed_size, 8) : 0;
    if (needed_size && !blob->data) {
        snap_free(&ring->allocator, blob, sizeof(*blob));
        return 0;
    }
    blob->capacity = needed_size;
    blob->size = needed_size;
    blob->version = version;
    blob->refcount = 1U;
    blob->next_free = 0;
    return blob;
}

static void blob_retain(YWORLD_SNAP_BLOB* blob) {
    if (blob) ++blob->refcount;
}

static void blob_release(YWORLD_SNAPSHOT_RING* ring, YWORLD_SNAP_BLOB* blob) {
    if (!blob) return;
    if (blob->refcount > 0U) --blob->refcount;
    if (blob->refcount != 0U) return;
    blob->next_free = ring->free_blobs;
    ring->free_blobs = blob;
}

static void blob_free_list_destroy(YWORLD_SNAPSHOT_RING* ring) {
    while (ring->free_blobs) {
        YWORLD_SNAP_BLOB* b = ring->free_blobs;
        ring->free_blobs = b->next_free;
        snap_free(&ring->allocator, b->data, b->capacity);
        snap_free(&ring->allocator, b, sizeof(*b));
    }
}

static void slot_release_refs(YWORLD_SNAPSHOT_RING* ring, YWORLD_SNAP_SLOT* slot) {
    if (!slot->valid) return;
    blob_release(ring, slot->slots_blob);
    slot->slots_blob = 0;
    for (u32 i = 0; i < slot->tag_count; ++i) {
        blob_release(ring, slot->tag_blobs[i]);
        slot->tag_blobs[i] = 0;
    }
    slot->tag_count = 0;
    ECS_STORAGE* storage = yworld_storage(ring->world);
    for (u32 a = 0; a < slot->archetype_count; ++a) {
        YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
        ECS_ARCHETYPE* arch = (a < storage->archetype_count) ? storage->archetypes[a] : 0;
        for (u32 c = 0; c < sa->chunk_count; ++c) {
            if (sa->chunks[c]) {
                ecs_chunk_release(storage, arch, sa->chunks[c]);
                sa->chunks[c] = 0;
            }
        }
        sa->chunk_count = 0;
        sa->entity_count = 0;
    }
    slot->archetype_count = 0;
    slot->valid = false;
}

static void slot_destroy_storage(YWORLD_SNAPSHOT_RING* ring, YWORLD_SNAP_SLOT* slot) {
    slot_release_refs(ring, slot);
    for (u32 a = 0; a < slot->archetype_capacity; ++a) {
        YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
        snap_free(&ring->allocator, sa->chunks, (u64)sa->list_capacity * sizeof(u8*));
#if YWORLD_SNAP_DEBUG_CHECKS
        snap_free(&ring->allocator, sa->chunk_hashes, (u64)sa->list_capacity * sizeof(u64));
#endif
    }
    snap_free(&ring->allocator, slot->archetypes, (u64)slot->archetype_capacity * sizeof(YWORLD_SNAP_ARCH));
    for (u32 i = 0; i < YWORLD_SNAPSHOT_MAX_HOOKS; ++i) {
        snap_free(&ring->allocator, slot->externals[i].data, slot->externals[i].capacity);
        slot->externals[i] = (YWORLD_SNAP_EXT_BUF){0};
    }
    slot->archetypes = 0;
    slot->archetype_capacity = 0;
}

static b8 slot_ensure_archetypes(YWORLD_SNAPSHOT_RING* ring, YWORLD_SNAP_SLOT* slot, u32 count) {
    if (count <= slot->archetype_capacity) return true;
    u32 cap = slot->archetype_capacity ? slot->archetype_capacity : 16U;
    while (cap < count) cap *= 2U;
    YWORLD_SNAP_ARCH* grown = snap_realloc(&ring->allocator, slot->archetypes,
                                           (u64)slot->archetype_capacity * sizeof(YWORLD_SNAP_ARCH),
                                           (u64)cap * sizeof(YWORLD_SNAP_ARCH),
                                           _Alignof(YWORLD_SNAP_ARCH));
    if (!grown) return false;
    slot->archetypes = grown;
    slot->archetype_capacity = cap;
    return true;
}

static b8 snap_arch_ensure_chunks(YWORLD_SNAPSHOT_RING* ring, YWORLD_SNAP_ARCH* sa, u32 count) {
    if (count <= sa->list_capacity) return true;
    u32 cap = sa->list_capacity ? sa->list_capacity : 8U;
    while (cap < count) cap *= 2U;
    u8** grown = snap_realloc(&ring->allocator, sa->chunks,
                              (u64)sa->list_capacity * sizeof(u8*),
                              (u64)cap * sizeof(u8*),
                              _Alignof(u8*));
    if (!grown) return false;
    sa->chunks = grown;
#if YWORLD_SNAP_DEBUG_CHECKS
    u64* hashes = snap_realloc(&ring->allocator, sa->chunk_hashes,
                               (u64)sa->list_capacity * sizeof(u64),
                               (u64)cap * sizeof(u64),
                               _Alignof(u64));
    if (!hashes) return false;
    sa->chunk_hashes = hashes;
#endif
    sa->list_capacity = cap;
    return true;
}

#if YWORLD_SNAP_DEBUG_CHECKS
static u64 hash_chunk_payload(const u8* chunk_data, u32 chunk_size) {
    return fnv_bytes(YWORLD_SNAP_FNV_OFFSET, chunk_data, chunk_size);
}
#endif

static u64 compute_unique_ring_bytes(YWORLD_SNAPSHOT_RING* ring) {
    u64 total_ptrs = 0;
    for (u32 s = 0; s < ring->slot_count; ++s) {
        if (!ring->slots[s].valid) continue;
        for (u32 a = 0; a < ring->slots[s].archetype_count; ++a) {
            total_ptrs += ring->slots[s].archetypes[a].chunk_count;
        }
    }
    u32 cap = 64U;
    while ((u64)cap < total_ptrs * 2ULL + 16ULL) cap *= 2U;
    if (cap > ring->seen_chunks_cap) {
        u8** grown = snap_realloc(&ring->allocator, ring->seen_chunks,
                                  (u64)ring->seen_chunks_cap * sizeof(u8*),
                                  (u64)cap * sizeof(u8*),
                                  _Alignof(u8*));
        if (!grown) return 0ULL;
        ring->seen_chunks = grown;
        ring->seen_chunks_cap = cap;
    }
    memset(ring->seen_chunks, 0, (u64)cap * sizeof(u8*));
    const u32 mask = cap - 1U;
    u64 bytes = 0ULL;

    for (u32 s = 0; s < ring->slot_count; ++s) {
        const YWORLD_SNAP_SLOT* slot = &ring->slots[s];
        if (!slot->valid) continue;
        for (u32 a = 0; a < slot->archetype_count; ++a) {
            const YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
            for (u32 c = 0; c < sa->chunk_count; ++c) {
                u8* ptr = sa->chunks[c];
                if (!ptr) continue;
                u32 idx = (u32)(((uintptr_t)ptr * 11400714819323198485ULL) >> 32) & mask;
                while (ring->seen_chunks[idx] && ring->seen_chunks[idx] != ptr) idx = (idx + 1U) & mask;
                if (!ring->seen_chunks[idx]) {
                    ring->seen_chunks[idx] = ptr;
                    bytes += (u64)sizeof(ECS_CHUNK_HEADER) + (u64)sa->chunk_size;
                }
            }
        }
        for (u32 i = 0; i < slot->ext_count; ++i) bytes += slot->externals[i].size;
    }

    // Count unique live metadata blobs by inspecting slots_blob & tag_blobs.
    // Reuse a tiny unique check over slots (usually <= 64 slots).
    for (u32 s = 0; s < ring->slot_count; ++s) {
        const YWORLD_SNAP_SLOT* slot = &ring->slots[s];
        if (!slot->valid) continue;
        if (slot->slots_blob) {
            b8 seen = false;
            for (u32 p = 0; p < s; ++p) {
                if (ring->slots[p].valid && ring->slots[p].slots_blob == slot->slots_blob) {
                    seen = true;
                    break;
                }
            }
            if (!seen) bytes += slot->slots_blob->size;
        }
        for (u32 t = 0; t < slot->tag_count; ++t) {
            const YWORLD_SNAP_BLOB* tb = slot->tag_blobs[t];
            if (!tb) continue;
            b8 seen = false;
            for (u32 p = 0; p < s; ++p) {
                if (ring->slots[p].valid && p < ring->slot_count && t < ring->slots[p].tag_count && ring->slots[p].tag_blobs[t] == tb) {
                    seen = true;
                    break;
                }
            }
            if (!seen) bytes += tb->size;
        }
    }
    return bytes;
}

static YWORLD_SNAP_SLOT* ring_find_slot(const YWORLD_SNAPSHOT_RING* ring, u64 tick) {
    if (!ring) return 0;
    for (u32 i = 0; i < ring->slot_count; ++i) {
        if (ring->slots[i].valid && ring->slots[i].tick == tick) return &ring->slots[i];
    }
    return 0;
}

#if YWORLD_SNAP_DEBUG_CHECKS
static b8 is_known_engine_handle_component(const char* name) {
    if (!name) return false;
    return strcmp(name, "Hierarchy") == 0 ||
           strcmp(name, "PhysicsBody") == 0 ||
           strcmp(name, "PhysicsCollider") == 0;
}
#endif

// ---- Ring Public API ----

YWORLD_SNAPSHOT_RING* yworld_snapshot_ring_create(YWORLD* world, const YWORLD_SNAPSHOT_RING_CONFIG* config) {
    if (!world) return 0;
    const u32 slot_count = (config && config->slot_count) ? config->slot_count : YWORLD_SNAP_DEFAULT_SLOTS;
    if (slot_count == 0U || slot_count > YWORLD_SNAP_MAX_SLOTS) {
        PRINT_ERROR("yworld_snapshot_ring_create: slot_count %u out of range [1, %u].", slot_count, YWORLD_SNAP_MAX_SLOTS);
        return 0;
    }
    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : (ALLOCATOR){0};
    YWORLD_SNAPSHOT_RING* ring = snap_alloc(&alloc, sizeof(*ring), _Alignof(YWORLD_SNAPSHOT_RING));
    if (!ring) return 0;
    ring->world = world;
    ring->allocator = alloc;
    ring->slot_count = slot_count;
    ring->slots = snap_alloc(&alloc, (u64)slot_count * sizeof(YWORLD_SNAP_SLOT), _Alignof(YWORLD_SNAP_SLOT));
    if (!ring->slots) {
        snap_free(&alloc, ring, sizeof(*ring));
        return 0;
    }
    if (config && config->prewarm_chunks) {
        ecs_chunk_prewarm(yworld_storage(world), config->prewarm_chunks);
    }
    return ring;
}

void yworld_snapshot_ring_destroy(YWORLD_SNAPSHOT_RING* ring) {
    if (!ring) return;
    for (u32 i = 0; i < ring->slot_count; ++i) {
        slot_destroy_storage(ring, &ring->slots[i]);
    }
    blob_free_list_destroy(ring);
    snap_free(&ring->allocator, ring->seen_chunks, (u64)ring->seen_chunks_cap * sizeof(u8*));
    snap_free(&ring->allocator, ring->slots, (u64)ring->slot_count * sizeof(YWORLD_SNAP_SLOT));
    ALLOCATOR alloc = ring->allocator;
    snap_free(&alloc, ring, sizeof(*ring));
}

void yworld_snapshot_ring_clear(YWORLD_SNAPSHOT_RING* ring) {
    if (!ring) return;
    for (u32 i = 0; i < ring->slot_count; ++i) {
        slot_release_refs(ring, &ring->slots[i]);
    }
    ring->next_index = 0U;
    ring->has_prev = false;
    ring->prev_index = 0U;
}

b8 yworld_snapshot_ring_add_hook(YWORLD_SNAPSHOT_RING* ring, const YWORLD_SNAPSHOT_HOOK* hook) {
    if (!ring || !hook || !hook->name || !hook->save || !hook->restore) return false;
    if (ring->hook_count >= YWORLD_SNAPSHOT_MAX_HOOKS) {
        PRINT_ERROR("yworld_snapshot_ring_add_hook: max %u hooks reached.", YWORLD_SNAPSHOT_MAX_HOOKS);
        return false;
    }
    ring->hooks[ring->hook_count++] = *hook;
    return true;
}

b8 yworld_snapshot_ring_set_component_policy(YWORLD_SNAPSHOT_RING* ring, COMPONENT_ID component, const YWORLD_SNAP_COMP_POLICY* policy) {
    if (!ring || component == COMPONENT_ID_INVALID || component > YWORLD_MAX_COMPONENTS) return false;
    if (policy) {
        ring->policies[component] = *policy;
    } else {
        ring->policies[component] = (YWORLD_SNAP_COMP_POLICY){0};
    }
    return true;
}

b8 yworld_snapshot_ring_has(const YWORLD_SNAPSHOT_RING* ring, u64 tick) {
    return ring_find_slot(ring, tick) != 0;
}

b8 yworld_snapshot_ring_save(YWORLD_SNAPSHOT_RING* ring, u64 tick, YWORLD_SNAPSHOT_STATS* out_stats) {
    if (!ring || !ring->world) return false;
    if (yworld_is_busy(ring->world)) {
        PRINT_ERROR("yworld_snapshot_ring_save: cannot snapshot while a query or callback is running.");
        return false;
    }

    ECS_STORAGE* storage = yworld_storage(ring->world);

#if YWORLD_SNAP_DEBUG_CHECKS
    const u32 comp_count = yworld_component_count(ring->world);
    for (COMPONENT_ID id = 1; id <= comp_count; ++id) {
        if (ring->warned_drop[id]) continue;
        const COMPONENT_DESC* desc = yworld_component_desc(ring->world, id);
        if (desc && desc->drop && !desc->properties &&
            ring->policies[id].mode == YWORLD_SNAP_COMP_RAW &&
            !is_known_engine_handle_component(desc->name)) {
            ring->warned_drop[id] = true;
            PRINT_WARNING("Snapshot: component '%s' has a drop() callback and no YSTRUCT_DESC; raw pointers or GPU handles cannot be restored as bytes. Consider YWORLD_SNAP_COMP_EXCLUDE or YWORLD_SNAP_COMP_CUSTOM.",
                          desc->name ? desc->name : "<unnamed>");
        }
    }
#endif

    // Note: if overwriting the previous slot itself (ring size 1), save prev pointer carefully.
    const u32 idx = ring->next_index;
    YWORLD_SNAP_SLOT* slot = &ring->slots[idx];
    const YWORLD_SNAP_SLOT* prev = (ring->has_prev && ring->prev_index != idx && ring->slots[ring->prev_index].valid)
                                       ? &ring->slots[ring->prev_index]
                                       : 0;

    // Release this slot's old resources FIRST so freed chunks/blobs are immediately reusable (zero steady-state allocs).
    slot_release_refs(ring, slot);

    if (!slot_ensure_archetypes(ring, slot, storage->archetype_count)) return false;

    slot->tick = tick;
    slot->registration_count = yworld_registration_count(ring->world);
    slot->rng = yworld_rng_state(ring->world);
    slot->slot_count = storage->slot_count;
    slot->page_count = storage->page_count;
    slot->first_free = storage->first_free;
    slot->alive_count = storage->alive_count;

    u64 meta_delta_bytes = 0ULL;

    // CoW snapshot of slot pages.
    const u64 slots_bytes = (u64)storage->page_count * ECS_PAGE_ENTITIES * sizeof(ECS_SLOT);
    if (prev && prev->slots_blob && prev->slots_blob->version == storage->slot_version && prev->page_count == storage->page_count) {
        slot->slots_blob = prev->slots_blob;
        blob_retain(slot->slots_blob);
    } else {
        slot->slots_blob = blob_acquire(ring, slots_bytes, storage->slot_version);
        if (!slot->slots_blob) return false;
        for (u32 p = 0; p < storage->page_count; ++p) {
            memcpy(slot->slots_blob->data + (u64)p * ECS_PAGE_ENTITIES * sizeof(ECS_SLOT),
                   storage->pages[p], ECS_PAGE_ENTITIES * sizeof(ECS_SLOT));
        }
        meta_delta_bytes += slots_bytes;
    }

    // CoW snapshot of sparse tag bitsets.
    slot->tag_count = storage->tag_count;
    const u64 tag_bytes = (u64)storage->page_count * ECS_PAGE_WORDS * sizeof(u64);
    for (u32 t = 0; t < storage->tag_count; ++t) {
        const COMPONENT_ID tid = storage->tag_ids[t];
        slot->tag_ids[t] = tid;
        const u64 tver = storage->tag_versions[tid];
        if (prev && t < prev->tag_count && prev->tag_ids[t] == tid &&
            prev->tag_blobs[t] && prev->tag_blobs[t]->version == tver &&
            prev->page_count == storage->page_count) {
            slot->tag_blobs[t] = prev->tag_blobs[t];
            blob_retain(slot->tag_blobs[t]);
        } else {
            slot->tag_blobs[t] = blob_acquire(ring, tag_bytes, tver);
            if (!slot->tag_blobs[t]) {
                slot->valid = true;
                slot_release_refs(ring, slot);
                return false;
            }
            if (tag_bytes) memcpy(slot->tag_blobs[t]->data, storage->tags[tid].bits, tag_bytes);
            meta_delta_bytes += tag_bytes;
        }
    }

    // CoW snapshot of archetype chunks.
    u32 total_chunks = 0U;
    u32 shared_chunks = 0U;
    u32 dirty_chunks = 0U;
    u64 chunk_delta_bytes = 0ULL;

    slot->archetype_count = storage->archetype_count;
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
        sa->entity_count = arch->entity_count;
        sa->chunk_count = arch->chunk_count;
        sa->chunk_capacity = arch->chunk_capacity;
        sa->chunk_size = arch->chunk_size;
        if (!snap_arch_ensure_chunks(ring, sa, arch->chunk_count)) {
            slot->valid = true;
            slot_release_refs(ring, slot);
            return false;
        }
        const YWORLD_SNAP_ARCH* prev_sa = (prev && a < prev->archetype_count) ? &prev->archetypes[a] : 0;
        for (u32 c = 0; c < arch->chunk_count; ++c) {
            u8* chunk = arch->chunks[c];
            ECS_CHUNK_HEADER* hdr = ecs_chunk_header(chunk);
            ecs_chunk_retain(chunk);
            sa->chunks[c] = chunk;
            ++total_chunks;

            const b8 same_as_prev = prev_sa && c < prev_sa->chunk_count && prev_sa->chunks[c] == chunk && hdr->dirty_flag == 0U;
            if (same_as_prev) {
                ++shared_chunks;
#if YWORLD_SNAP_DEBUG_CHECKS
                sa->chunk_hashes[c] = prev_sa->chunk_hashes[c];
#endif
            } else {
                ++dirty_chunks;
                chunk_delta_bytes += (u64)sizeof(ECS_CHUNK_HEADER) + (u64)arch->chunk_size;
#if YWORLD_SNAP_DEBUG_CHECKS
                const u64 h = hash_chunk_payload(chunk, arch->chunk_size);
                hdr->debug_hash = h;
                sa->chunk_hashes[c] = h;
#endif
                hdr->dirty_flag = 0U;
            }
        }
    }

    // External subsystem hooks (physics, animation, navigation, scripts).
    u64 ext_bytes_total = 0ULL;
    slot->ext_count = ring->hook_count;
    for (u32 i = 0; i < ring->hook_count; ++i) {
        const YWORLD_SNAPSHOT_HOOK* hook = &ring->hooks[i];
        YWORLD_SNAP_EXT_BUF* eb = &slot->externals[i];
        u64 needed = 0ULL;
        if (!hook->save(hook->user_data, eb->data, eb->capacity, &needed) || (needed > 0ULL && (!eb->data || needed > eb->capacity))) {
            if (needed > eb->capacity) {
                u8* grown = snap_realloc(&ring->allocator, eb->data, eb->capacity, needed, 8);
                if (!grown) {
                    slot->valid = true;
                    slot_release_refs(ring, slot);
                    return false;
                }
                eb->data = grown;
                eb->capacity = needed;
                if (!hook->save(hook->user_data, eb->data, eb->capacity, &needed)) {
                    slot->valid = true;
                    slot_release_refs(ring, slot);
                    return false;
                }
            } else {
                slot->valid = true;
                slot_release_refs(ring, slot);
                return false;
            }
        }
        eb->size = needed;
        ext_bytes_total += needed;
    }

    slot->valid = true;
    ring->prev_index = idx;
    ring->has_prev = true;
    ring->next_index = (idx + 1U) % ring->slot_count;

    if (out_stats) {
        out_stats->total_chunks = total_chunks;
        out_stats->shared_chunks = shared_chunks;
        out_stats->dirty_chunks = dirty_chunks;
        out_stats->chunk_delta_bytes = chunk_delta_bytes;
        out_stats->meta_delta_bytes = meta_delta_bytes;
        out_stats->external_bytes = ext_bytes_total;
        out_stats->ring_bytes = compute_unique_ring_bytes(ring);
    }
    return true;
}

static b8 verify_slot_integrity(const YWORLD_SNAPSHOT_RING* ring, const YWORLD_SNAP_SLOT* slot) {
#if YWORLD_SNAP_DEBUG_CHECKS
    for (u32 a = 0; a < slot->archetype_count; ++a) {
        const YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
        for (u32 c = 0; c < sa->chunk_count; ++c) {
            const u8* chunk = sa->chunks[c];
            const u64 actual = hash_chunk_payload(chunk, sa->chunk_size);
            if (actual != sa->chunk_hashes[c]) {
                PRINT_ERROR("Snapshot integrity failure at tick %llu: archetype %u chunk %u was mutated without CoW detach (expected %016llx, got %016llx).",
                            (unsigned long long)slot->tick, a, c,
                            (unsigned long long)sa->chunk_hashes[c],
                            (unsigned long long)actual);
                return false;
            }
        }
    }
#else
    (void)ring;
    (void)slot;
#endif
    return true;
}

b8 yworld_snapshot_ring_verify_integrity(const YWORLD_SNAPSHOT_RING* ring, u64 tick) {
    const YWORLD_SNAP_SLOT* slot = ring_find_slot(ring, tick);
    if (!slot) return false;
    return verify_slot_integrity(ring, slot);
}

b8 yworld_snapshot_ring_restore(YWORLD_SNAPSHOT_RING* ring, u64 tick) {
    if (!ring || !ring->world) return false;
    if (yworld_is_busy(ring->world)) {
        PRINT_ERROR("yworld_snapshot_ring_restore: cannot restore while a query or callback is running.");
        return false;
    }
    YWORLD_SNAP_SLOT* slot = ring_find_slot(ring, tick);
    if (!slot) {
        PRINT_ERROR("yworld_snapshot_ring_restore: tick %llu not found in snapshot ring.", (unsigned long long)tick);
        return false;
    }
    if (slot->registration_count != yworld_registration_count(ring->world)) {
        PRINT_ERROR("yworld_snapshot_ring_restore: component registration changed since tick %llu.", (unsigned long long)tick);
        return false;
    }
    if (!verify_slot_integrity(ring, slot)) return false;

    ECS_STORAGE* storage = yworld_storage(ring->world);
    if (!ecs_storage_ensure_pages(storage, slot->page_count)) return false;

    // Pre-grow archetype chunk pointer arrays before mutating state so restore cannot half-fail on OOM.
    for (u32 a = 0; a < slot->archetype_count && a < storage->archetype_count; ++a) {
        ECS_ARCHETYPE* arch = storage->archetypes[a];
        const YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
        if (sa->chunk_count > arch->chunk_list_capacity) {
            u32 cap = arch->chunk_list_capacity ? arch->chunk_list_capacity : 4U;
            while (cap < sa->chunk_count) cap *= 2U;
            u8** grown = ecs_reallocate(&storage->memory, arch->chunks,
                                        (u64)arch->chunk_list_capacity * sizeof(u8*),
                                        (u64)cap * sizeof(u8*), _Alignof(u8*));
            if (!grown) return false;
            arch->chunks = grown;
            arch->chunk_list_capacity = cap;
        }
    }

    // Restore RNG & slot metadata.
    yworld_rng_state_set(ring->world, slot->rng);
    storage->slot_count = slot->slot_count;
    storage->first_free = slot->first_free;
    storage->alive_count = slot->alive_count;
    for (u32 p = 0; p < slot->page_count; ++p) {
        memcpy(storage->pages[p],
               slot->slots_blob->data + (u64)p * ECS_PAGE_ENTITIES * sizeof(ECS_SLOT),
               ECS_PAGE_ENTITIES * sizeof(ECS_SLOT));
    }
    ++storage->slot_version;

    // Restore sparse tags.
    const u64 tag_bytes = (u64)slot->page_count * ECS_PAGE_WORDS * sizeof(u64);
    const u64 full_tag_bytes = (u64)storage->page_count * ECS_PAGE_WORDS * sizeof(u64);
    for (u32 t = 0; t < slot->tag_count; ++t) {
        const COMPONENT_ID tid = slot->tag_ids[t];
        if (tag_bytes) memcpy(storage->tags[tid].bits, slot->tag_blobs[t]->data, tag_bytes);
        if (full_tag_bytes > tag_bytes) memset((u8*)storage->tags[tid].bits + tag_bytes, 0, full_tag_bytes - tag_bytes);
        ++storage->tag_versions[tid];
    }

    // Restore archetype chunks via retain (zero chunk byte copies!).
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        ECS_ARCHETYPE* arch = storage->archetypes[a];
        for (u32 c = 0; c < arch->chunk_count; ++c) {
            ecs_chunk_release(storage, arch, arch->chunks[c]);
            arch->chunks[c] = 0;
        }
        arch->chunk_count = 0;
        arch->entity_count = 0;
        if (a < slot->archetype_count) {
            const YWORLD_SNAP_ARCH* sa = &slot->archetypes[a];
            for (u32 c = 0; c < sa->chunk_count; ++c) {
                ecs_chunk_retain(sa->chunks[c]);
                arch->chunks[c] = sa->chunks[c];
            }
            arch->chunk_count = sa->chunk_count;
            arch->entity_count = sa->entity_count;
        }
    }

    // Restore external subsystem state.
    for (u32 i = 0; i < slot->ext_count && i < ring->hook_count; ++i) {
        if (!ring->hooks[i].restore(ring->hooks[i].user_data, slot->externals[i].data, slot->externals[i].size)) {
            PRINT_ERROR("yworld_snapshot_ring_restore: external hook '%s' failed at tick %llu.",
                        ring->hooks[i].name, (unsigned long long)tick);
            return false;
        }
    }

    // Run custom post-restore component fixups (e.g. re-sync GPU handles).
    const u32 comp_count = yworld_component_count(ring->world);
    for (COMPONENT_ID id = 1; id <= comp_count; ++id) {
        const YWORLD_SNAP_COMP_POLICY* pol = &ring->policies[id];
        if (pol->mode != YWORLD_SNAP_COMP_CUSTOM || !pol->on_post_restore) continue;
        for (u32 a = 0; a < storage->archetype_count; ++a) {
            ECS_ARCHETYPE* arch = storage->archetypes[a];
            const ECS_COLUMN* col = ecs_column(arch, id);
            if (!col || !col->size) continue;
            for (u32 row = 0; row < arch->entity_count; ++row) {
                const ENTITY_HANDLE ent = *((const ENTITY_HANDLE*)arch->chunks[row / arch->chunk_capacity] + (row % arch->chunk_capacity));
                pol->on_post_restore(ring->world, ent, ecs_component_at(arch, col, row), pol->user_data);
            }
        }
    }
    return true;
}

// ---- Canonical Property-Aware Hashing ----

static u64 hash_property(u64 h, const YPROPERTY_DESC* prop, const void* value, u32 depth) {
    if (!prop || !value || depth > YWORLD_SNAP_MAX_DEPTH) return h;
    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL: {
            const u8 b = (*(const b8*)value) ? 1U : 0U;
            return fnv_bytes(h, &b, 1);
        }
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32: {
            u32 v;
            memcpy(&v, value, sizeof(v));
            return fnv_u32(h, v);
        }
        case YPROPERTY_TYPE_I64:
        case YPROPERTY_TYPE_U64:
        case YPROPERTY_TYPE_YNAME: {
            u64 v;
            memcpy(&v, value, sizeof(v));
            return fnv_u64(h, v);
        }
        case YPROPERTY_TYPE_F32: {
            f32 v;
            memcpy(&v, value, sizeof(v));
            return fnv_f32(h, v);
        }
        case YPROPERTY_TYPE_F64: {
            f64 v;
            memcpy(&v, value, sizeof(v));
            return fnv_f64(h, v);
        }
        case YPROPERTY_TYPE_VEC2: {
            const f32* f = (const f32*)value;
            h = fnv_f32(h, f[0]);
            return fnv_f32(h, f[1]);
        }
        case YPROPERTY_TYPE_VEC3: {
            const f32* f = (const f32*)value;
            h = fnv_f32(h, f[0]);
            h = fnv_f32(h, f[1]);
            return fnv_f32(h, f[2]);
        }
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: {
            const f32* f = (const f32*)value;
            for (u32 i = 0; i < 4; ++i) h = fnv_f32(h, f[i]);
            return h;
        }
        case YPROPERTY_TYPE_STRING: {
            const char* s = (const char*)value;
            const u32 max_len = prop->size ? prop->size - 1U : 0U;
            u32 len = 0U;
            while (len < max_len && s[len] != '\0') ++len;
            h = fnv_u32(h, len);
            return fnv_bytes(h, s, len);
        }
        case YPROPERTY_TYPE_ASSET_ID: {
            ASSET_ID id;
            memcpy(&id, value, sizeof(id));
            h = fnv_u64(h, id.hi);
            return fnv_u64(h, id.lo);
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            ENTITY_HANDLE e;
            memcpy(&e, value, sizeof(e));
            h = fnv_u32(h, e.index);
            return fnv_u32(h, e.generation);
        }
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS: {
            const i64 n = yproperty_number_get(prop, value);
            return fnv_u64(h, (u64)n);
        }
        case YPROPERTY_TYPE_STRUCT: {
            const YSTRUCT_DESC* st = prop->structure;
            if (!st) return h;
            for (u32 i = 0; i < st->property_count; ++i) {
                const YPROPERTY_DESC* child = &st->properties[i];
                h = hash_property(h, child, yproperty_get(child, value), depth + 1U);
            }
            return h;
        }
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: {
            const u32 count = yproperty_item_count(prop, value);
            h = fnv_u32(h, count);
            for (u32 i = 0; i < count; ++i) {
                h = hash_property(h, prop->element, yproperty_item(prop, value, i), depth + 1U);
            }
            return h;
        }
        default:
            return h;
    }
}

static u64 hash_struct(u64 h, const YSTRUCT_DESC* st, const void* data) {
    for (u32 i = 0; i < st->property_count; ++i) {
        const YPROPERTY_DESC* p = &st->properties[i];
        h = hash_property(h, p, yproperty_get(p, data), 0U);
    }
    return h;
}

b8 yworld_hash(const YWORLD* world, const YWORLD_SNAPSHOT_RING* optional_ring, YWORLD_HASH* out_hash) {
    if (!world || !out_hash) return false;
    memset(out_hash, 0, sizeof(*out_hash));

    const ECS_STORAGE* storage = yworld_storage_const(world);
    const u32 comp_count = yworld_component_count(world);

    // 1. RNG hash.
    const YSIM_RNG rng = yworld_rng_state(world);
    u64 rng_h = YWORLD_SNAP_FNV_OFFSET;
    rng_h = fnv_u64(rng_h, rng.state);
    rng_h = fnv_u64(rng_h, rng.inc);
    out_hash->rng_hash = rng_h;

    // 2. Alive entity set hash.
    u64 ent_h = YWORLD_SNAP_FNV_OFFSET;
    ent_h = fnv_u32(ent_h, storage->alive_count);
    for (u32 i = 0; i < storage->slot_count; ++i) {
        const ECS_SLOT* s = ecs_slot_at(storage, i);
        if (s->state == ECS_SLOT_ALIVE) {
            ent_h = fnv_u32(ent_h, i);
            ent_h = fnv_u32(ent_h, s->generation);
        }
    }
    out_hash->entities_hash = ent_h;

    // 3. Per-component canonical hashes (read-only, NEVER triggers CoW!).
    u64 total_h = YWORLD_SNAP_FNV_OFFSET;
    total_h = fnv_u64(total_h, rng_h);
    total_h = fnv_u64(total_h, ent_h);

    for (COMPONENT_ID id = 1; id <= comp_count; ++id) {
        const YWORLD_SNAP_COMP_POLICY* pol = optional_ring ? &optional_ring->policies[id] : 0;
        if (pol && pol->mode == YWORLD_SNAP_COMP_EXCLUDE) continue;

        const COMPONENT_DESC* desc = yworld_component_desc(world, id);
        if (!desc) continue;

        u64 ch = YWORLD_SNAP_FNV_OFFSET;
        u32 ecount = 0U;

        if (yworld_component_is_sparse(world, id)) {
            const u32 words = (storage->slot_count + 63U) / 64U;
            const u32 tail = storage->slot_count & 63U;
            const u64 tail_mask = tail ? ((1ULL << tail) - 1ULL) : ~0ULL;
            for (u32 w = 0; w < words; ++w) {
                u64 bits = storage->tags[id].bits[w];
                if (w + 1U == words) bits &= tail_mask;
                ch = fnv_u64(ch, bits);
                ecount += (u32)__builtin_popcountll(bits);
            }
        } else {
            for (u32 a = 0; a < storage->archetype_count; ++a) {
                const ECS_ARCHETYPE* arch = storage->archetypes[a];
                const ECS_COLUMN* col = ecs_column(arch, id);
                if (!col || !arch->entity_count) continue;
                for (u32 row = 0; row < arch->entity_count; ++row) {
                    const ENTITY_HANDLE ent = *((const ENTITY_HANDLE*)arch->chunks[row / arch->chunk_capacity] + (row % arch->chunk_capacity));
                    ch = fnv_u32(ch, ent.index);
                    ch = fnv_u32(ch, ent.generation);
                    if (col->size) {
                        const void* ptr = ecs_component_at(arch, col, row);
                        if (pol && pol->mode == YWORLD_SNAP_COMP_CUSTOM && pol->hash_element) {
                            pol->hash_element(ptr, ent, &ch, pol->user_data);
                        } else if (desc->properties) {
                            ch = hash_struct(ch, desc->properties, ptr);
                        } else {
                            ch = fnv_bytes(ch, ptr, col->size);
                        }
                    }
                    ++ecount;
                }
            }
        }

        YWORLD_COMPONENT_HASH* entry = &out_hash->components[out_hash->component_count++];
        entry->component = id;
        entry->name = yname_hash(desc->name);
        entry->hash = ch;
        entry->entity_count = ecount;
        total_h = fnv_u32(total_h, id);
        total_h = fnv_u64(total_h, ch);
    }

    // 4. External subsystem hashes.
    u64 ext_h = YWORLD_SNAP_FNV_OFFSET;
    if (optional_ring) {
        for (u32 i = 0; i < optional_ring->hook_count; ++i) {
            const YWORLD_SNAPSHOT_HOOK* hook = &optional_ring->hooks[i];
            u64 eh = YWORLD_SNAP_FNV_OFFSET;
            if (hook->hash) {
                hook->hash(hook->user_data, &eh);
            } else if (hook->save) {
                u8 stack_buf[1024];
                u64 sz = 0ULL;
                if (hook->save(hook->user_data, stack_buf, sizeof(stack_buf), &sz)) {
                    eh = fnv_bytes(eh, stack_buf, sz);
                } else if (sz > sizeof(stack_buf)) {
                    ALLOCATOR alloc = optional_ring->allocator;
                    u8* tmp = snap_alloc(&alloc, sz, 8);
                    if (tmp) {
                        if (hook->save(hook->user_data, tmp, sz, &sz)) {
                            eh = fnv_bytes(eh, tmp, sz);
                        }
                        snap_free(&alloc, tmp, sz);
                    }
                }
            }
            out_hash->externals[out_hash->external_count++] = (YWORLD_EXTERNAL_HASH){.name = hook->name, .hash = eh};
            ext_h = fnv_u64(ext_h, eh);
        }
    }
    out_hash->external_hash = ext_h;
    total_h = fnv_u64(total_h, ext_h);
    out_hash->total = total_h;
    return true;
}

b8 yworld_hash_diff(const YWORLD_HASH* a, const YWORLD_HASH* b, COMPONENT_ID* out_component, const char** out_external) {
    if (out_component) *out_component = COMPONENT_ID_INVALID;
    if (out_external) *out_external = 0;
    if (!a || !b || a->total == b->total) return false;

    for (u32 i = 0; i < a->external_count && i < b->external_count; ++i) {
        if (a->externals[i].hash != b->externals[i].hash) {
            if (out_external) *out_external = a->externals[i].name;
            return true;
        }
    }
    for (u32 i = 0; i < a->component_count && i < b->component_count; ++i) {
        if (a->components[i].hash != b->components[i].hash ||
            a->components[i].entity_count != b->components[i].entity_count) {
            if (out_component) *out_component = a->components[i].component;
            return true;
        }
    }
    return true;
}

// ---- Bit-exact property diff for double-tick diagnostics ----

static b8 property_bit_diff(const YPROPERTY_DESC* prop, const void* a, const void* b, const char* path, char* out_path, u64 out_cap, u32 depth) {
    if (!prop || !a || !b || depth > YWORLD_SNAP_MAX_DEPTH) return false;
    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL:
            if (((*(const b8*)a) != 0) != ((*(const b8*)b) != 0)) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32:
            if (memcmp(a, b, 4) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_I64:
        case YPROPERTY_TYPE_U64:
        case YPROPERTY_TYPE_YNAME:
            if (memcmp(a, b, 8) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_F32: {
            f32 fa, fb;
            memcpy(&fa, a, 4); memcpy(&fb, b, 4);
            fa = ysim_canonicalize_f32(fa); fb = ysim_canonicalize_f32(fb);
            if (memcmp(&fa, &fb, 4) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        }
        case YPROPERTY_TYPE_F64: {
            f64 fa, fb;
            memcpy(&fa, a, 8); memcpy(&fb, b, 8);
            fa = ysim_canonicalize_f64(fa); fb = ysim_canonicalize_f64(fb);
            if (memcmp(&fa, &fb, 8) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        }
        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: {
            const u32 n = (prop->type == YPROPERTY_TYPE_VEC2) ? 2U : (prop->type == YPROPERTY_TYPE_VEC3 ? 3U : 4U);
            const f32* fa = (const f32*)a;
            const f32* fb = (const f32*)b;
            for (u32 i = 0; i < n; ++i) {
                const f32 ca = ysim_canonicalize_f32(fa[i]);
                const f32 cb = ysim_canonicalize_f32(fb[i]);
                if (memcmp(&ca, &cb, 4) != 0) {
                    snprintf(out_path, (size_t)out_cap, "%s", path);
                    return true;
                }
            }
            return false;
        }
        case YPROPERTY_TYPE_STRING: {
            const u32 max_len = prop->size ? prop->size - 1U : 0U;
            const char* sa = (const char*)a;
            const char* sb = (const char*)b;
            u32 la = 0, lb = 0;
            while (la < max_len && sa[la]) ++la;
            while (lb < max_len && sb[lb]) ++lb;
            if (la != lb || memcmp(sa, sb, la) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        }
        case YPROPERTY_TYPE_ASSET_ID:
            if (memcmp(a, b, sizeof(ASSET_ID)) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_ENTITY_HANDLE:
            if (memcmp(a, b, sizeof(ENTITY_HANDLE)) != 0) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS:
            if (yproperty_number_get(prop, a) != yproperty_number_get(prop, b)) {
                snprintf(out_path, (size_t)out_cap, "%s", path);
                return true;
            }
            return false;
        case YPROPERTY_TYPE_STRUCT: {
            const YSTRUCT_DESC* st = prop->structure;
            if (!st) return false;
            for (u32 i = 0; i < st->property_count; ++i) {
                const YPROPERTY_DESC* child = &st->properties[i];
                char child_path[128];
                snprintf(child_path, sizeof(child_path), "%s.%s", path, child->name);
                if (property_bit_diff(child, yproperty_get(child, a), yproperty_get(child, b), child_path, out_path, out_cap, depth + 1U)) {
                    return true;
                }
            }
            return false;
        }
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: {
            const u32 ca = yproperty_item_count(prop, a);
            const u32 cb = yproperty_item_count(prop, b);
            if (ca != cb) {
                snprintf(out_path, (size_t)out_cap, "%s.count", path);
                return true;
            }
            for (u32 i = 0; i < ca; ++i) {
                char item_path[128];
                snprintf(item_path, sizeof(item_path), "%s[%u]", path, i);
                if (property_bit_diff(prop->element, yproperty_item(prop, a, i), yproperty_item(prop, b, i), item_path, out_path, out_cap, depth + 1U)) {
                    return true;
                }
            }
            return false;
        }
        default:
            return false;
    }
}

static const void* snap_slot_get_component_const(const YWORLD_SNAP_SLOT* snap, const ECS_STORAGE* storage, ENTITY_HANDLE ent, COMPONENT_ID comp) {
    if (!snap || ent.index >= snap->slot_count) return 0;
    const ECS_SLOT* all_slots = (const ECS_SLOT*)snap->slots_blob->data;
    const ECS_SLOT* s = &all_slots[ent.index];
    if (s->generation != ent.generation || s->state != ECS_SLOT_ALIVE || s->archetype >= snap->archetype_count) return 0;
    const YWORLD_SNAP_ARCH* sa = &snap->archetypes[s->archetype];
    const ECS_ARCHETYPE* arch = storage->archetypes[s->archetype];
    const ECS_COLUMN* col = ecs_column(arch, comp);
    if (!col || !col->size || s->row >= sa->entity_count) return 0;
    return sa->chunks[s->row / sa->chunk_capacity] + col->offset + (size_t)(s->row % sa->chunk_capacity) * col->size;
}

static void diagnose_component_mismatch(const YWORLD* world, const YWORLD_SNAP_SLOT* snap_a, COMPONENT_ID comp, YWORLD_DET_MISMATCH* out) {
    const ECS_STORAGE* storage = yworld_storage_const(world);
    const COMPONENT_DESC* desc = yworld_component_desc(world, comp);
    out->component = comp;
    out->component_name = desc ? desc->name : "<unknown>";

    if (yworld_component_is_sparse(world, comp)) {
        out->kind = YWORLD_DET_DIFF_SPARSE_TAG;
        const u64* live_bits = storage->tags[comp].bits;
        const u64* snap_bits = 0;
        for (u32 t = 0; t < snap_a->tag_count; ++t) {
            if (snap_a->tag_ids[t] == comp) {
                snap_bits = (const u64*)snap_a->tag_blobs[t]->data;
                break;
            }
        }
        const u32 count = YMIN(storage->slot_count, snap_a->slot_count);
        for (u32 i = 0; i < count; ++i) {
            const b8 la = ((live_bits[i / 64] >> (i % 64)) & 1ULL) != 0ULL;
            const b8 sa = snap_bits ? (((snap_bits[i / 64] >> (i % 64)) & 1ULL) != 0ULL) : false;
            if (la != sa) {
                out->entity = (ENTITY_HANDLE){i, ecs_slot_at(storage, i)->generation};
                break;
            }
        }
        return;
    }

    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        const ECS_COLUMN* col = ecs_column(arch, comp);
        if (!col || !col->size) continue;
        for (u32 row = 0; row < arch->entity_count; ++row) {
            const ENTITY_HANDLE ent = *((const ENTITY_HANDLE*)arch->chunks[row / arch->chunk_capacity] + (row % arch->chunk_capacity));
            const void* ptr_b = ecs_component_at(arch, col, row);
            const void* ptr_a = snap_slot_get_component_const(snap_a, storage, ent, comp);
            if (!ptr_a) {
                out->kind = YWORLD_DET_DIFF_ENTITY_SET;
                out->entity = ent;
                return;
            }
            if (desc && desc->properties) {
                for (u32 p = 0; p < desc->properties->property_count; ++p) {
                    const YPROPERTY_DESC* prop = &desc->properties->properties[p];
                    if (property_bit_diff(prop, yproperty_get(prop, ptr_a), yproperty_get(prop, ptr_b), prop->name, out->property_path, sizeof(out->property_path), 0U)) {
                        out->kind = YWORLD_DET_DIFF_COMPONENT_PROPERTY;
                        out->entity = ent;
                        return;
                    }
                }
            } else if (memcmp(ptr_a, ptr_b, col->size) != 0) {
                out->kind = YWORLD_DET_DIFF_COMPONENT_BYTES;
                out->entity = ent;
                const u8* ba = (const u8*)ptr_a;
                const u8* bb = (const u8*)ptr_b;
                for (u32 off = 0; off < col->size; ++off) {
                    if (ba[off] != bb[off]) {
                        out->first_diff_byte_offset = off;
                        break;
                    }
                }
                return;
            }
        }
    }
    out->kind = YWORLD_DET_DIFF_COMPONENT_BYTES;
}

// ---- Double-Tick Determinism Checker Public API ----

struct YWORLD_DET_CHECKER {
    YWORLD* world;
    YWORLD_SNAPSHOT_RING* ring;  // 2 slots: [before, after_run_1]
    b8 enabled;
    b8 alternate_single_threaded;
    ALLOCATOR allocator;
};

YWORLD_DET_CHECKER* yworld_det_checker_create(YWORLD* world, const YWORLD_DET_CHECK_CONFIG* config) {
    if (!world) return 0;
    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : (ALLOCATOR){0};
    YWORLD_DET_CHECKER* checker = snap_alloc(&alloc, sizeof(*checker), _Alignof(YWORLD_DET_CHECKER));
    if (!checker) return 0;
    checker->world = world;
    checker->allocator = alloc;
    checker->enabled = config ? config->enabled : true;
    checker->alternate_single_threaded = config ? config->alternate_single_threaded : false;
    checker->ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 2U, .allocator = alloc});
    if (!checker->ring) {
        snap_free(&alloc, checker, sizeof(*checker));
        return 0;
    }
    return checker;
}

void yworld_det_checker_destroy(YWORLD_DET_CHECKER* checker) {
    if (!checker) return;
    yworld_snapshot_ring_destroy(checker->ring);
    ALLOCATOR alloc = checker->allocator;
    snap_free(&alloc, checker, sizeof(*checker));
}

void yworld_det_checker_set_enabled(YWORLD_DET_CHECKER* checker, b8 enabled) {
    if (checker) checker->enabled = enabled;
}

void yworld_det_checker_set_alternate_single_threaded(YWORLD_DET_CHECKER* checker, b8 alternate) {
    if (checker) checker->alternate_single_threaded = alternate;
}

b8 yworld_det_checker_add_hook(YWORLD_DET_CHECKER* checker, const YWORLD_SNAPSHOT_HOOK* hook) {
    return checker ? yworld_snapshot_ring_add_hook(checker->ring, hook) : false;
}

b8 yworld_det_checker_set_component_policy(YWORLD_DET_CHECKER* checker, COMPONENT_ID component, const YWORLD_SNAP_COMP_POLICY* policy) {
    return checker ? yworld_snapshot_ring_set_component_policy(checker->ring, component, policy) : false;
}

b8 yworld_det_checker_step(YWORLD_DET_CHECKER* checker, u64 tick, PFN_YWORLD_DET_STEP step_fn, void* user_data, YWORLD_DET_MISMATCH* out_mismatch) {
    if (out_mismatch) memset(out_mismatch, 0, sizeof(*out_mismatch));
    if (!checker || !step_fn) return false;

    if (!checker->enabled) {
        ysim_tick_guard_begin();
        step_fn(checker->world, tick, user_data);
        ysim_tick_guard_end();
        return true;
    }

    const u64 before_key = tick * 2ULL;
    const u64 after_key = tick * 2ULL + 1ULL;

    yworld_snapshot_ring_clear(checker->ring);
    if (!yworld_snapshot_ring_save(checker->ring, before_key, 0)) return false;

    // Run 1 (current thread count).
    ysim_tick_guard_begin();
    step_fn(checker->world, tick, user_data);
    ysim_tick_guard_end();

    YWORLD_HASH hash_a;
    yworld_hash(checker->world, checker->ring, &hash_a);
    if (!yworld_snapshot_ring_save(checker->ring, after_key, 0)) return false;

    // Verify S_before was not silently corrupted and restore it.
    if (!yworld_snapshot_ring_restore(checker->ring, before_key)) return false;

    // Run 2 (optionally forced single-threaded to expose thread-count dependence).
    b8 prev_force_st = false;
    if (checker->alternate_single_threaded) {
        prev_force_st = job_system_set_force_single_threaded(true);
    }
    ysim_tick_guard_begin();
    step_fn(checker->world, tick, user_data);
    ysim_tick_guard_end();
    if (checker->alternate_single_threaded) {
        job_system_set_force_single_threaded(prev_force_st);
    }

    YWORLD_HASH hash_b;
    yworld_hash(checker->world, checker->ring, &hash_b);

    if (hash_a.total == hash_b.total) return true;

    YWORLD_DET_MISMATCH m;
    memset(&m, 0, sizeof(m));
    m.found = true;
    m.tick = tick;
    m.hash_run_a = hash_a.total;
    m.hash_run_b = hash_b.total;

    if (hash_a.rng_hash != hash_b.rng_hash) {
        m.kind = YWORLD_DET_DIFF_RNG;
        snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: world RNG state diverged (%016llx vs %016llx).",
                 (unsigned long long)tick, (unsigned long long)hash_a.rng_hash, (unsigned long long)hash_b.rng_hash);
    } else if (hash_a.external_hash != hash_b.external_hash) {
        m.kind = YWORLD_DET_DIFF_EXTERNAL;
        for (u32 i = 0; i < hash_a.external_count && i < hash_b.external_count; ++i) {
            if (hash_a.externals[i].hash != hash_b.externals[i].hash) {
                m.external_name = hash_a.externals[i].name;
                break;
            }
        }
        snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: external subsystem '%s' diverged.",
                 (unsigned long long)tick, m.external_name ? m.external_name : "<unknown>");
    } else if (hash_a.entities_hash != hash_b.entities_hash) {
        m.kind = YWORLD_DET_DIFF_ENTITY_SET;
        snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: alive entity set diverged.",
                 (unsigned long long)tick);
    } else {
        COMPONENT_ID diff_comp = COMPONENT_ID_INVALID;
        const char* diff_ext = 0;
        yworld_hash_diff(&hash_a, &hash_b, &diff_comp, &diff_ext);
        if (diff_comp != COMPONENT_ID_INVALID) {
            const YWORLD_SNAP_SLOT* snap_a = ring_find_slot(checker->ring, after_key);
            if (snap_a) diagnose_component_mismatch(checker->world, snap_a, diff_comp, &m);
            if (m.kind == YWORLD_DET_DIFF_COMPONENT_PROPERTY) {
                snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: entity (%u,%u) component '%s' property '%s' diverged.",
                         (unsigned long long)tick, m.entity.index, m.entity.generation,
                         m.component_name ? m.component_name : "<unknown>", m.property_path);
            } else if (m.kind == YWORLD_DET_DIFF_SPARSE_TAG) {
                snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: entity (%u,%u) sparse tag '%s' diverged.",
                         (unsigned long long)tick, m.entity.index, m.entity.generation,
                         m.component_name ? m.component_name : "<unknown>");
            } else {
                snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: entity (%u,%u) component '%s' byte offset %u diverged.",
                         (unsigned long long)tick, m.entity.index, m.entity.generation,
                         m.component_name ? m.component_name : "<unknown>", m.first_diff_byte_offset);
            }
        } else {
            snprintf(m.summary, sizeof(m.summary), "Determinism mismatch at tick %llu: total hash diverged (%016llx vs %016llx).",
                     (unsigned long long)tick, (unsigned long long)hash_a.total, (unsigned long long)hash_b.total);
        }
    }

    PRINT_ERROR("%s", m.summary);
    if (out_mismatch) *out_mismatch = m;
    return false;
}
