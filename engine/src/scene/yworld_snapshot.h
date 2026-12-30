#pragma once
// Copy-on-write YWORLD snapshot ring, per-component world hashing, external subsystem hooks,
// and run-each-tick-twice determinism checker (docs/roadmap-networking.md Step 7).

#include "scene/yworld.h"

#define YWORLD_SNAPSHOT_MAX_HOOKS 16U

typedef enum E_YWORLD_SNAP_COMP_MODE {
    YWORLD_SNAP_COMP_RAW = 0,     // Plain-data CoW chunk snapshot + hash (default).
    YWORLD_SNAP_COMP_EXCLUDE = 1, // Excluded from world hash (pointers/GPU handles/visual-only).
    YWORLD_SNAP_COMP_CUSTOM = 2,  // Custom element hash and/or post-restore fixup callback.
} E_YWORLD_SNAP_COMP_MODE;

typedef struct YWORLD_SNAP_COMP_POLICY {
    E_YWORLD_SNAP_COMP_MODE mode;
    void* user_data;
    b8 (*hash_element)(const void* component, ENTITY_HANDLE entity, u64* io_hash, void* user_data);
    void (*on_post_restore)(YWORLD* world, ENTITY_HANDLE entity, void* component, void* user_data);
} YWORLD_SNAP_COMP_POLICY;

typedef struct YWORLD_SNAPSHOT_HOOK {
    const char* name;  // e.g. "scene_physics", "animation", "navigation", "scripts".
    void* user_data;
    b8 (*save)(void* user_data, void* out_buf, u64 capacity, u64* out_size);
    b8 (*restore)(void* user_data, const void* buf, u64 size);
    b8 (*hash)(void* user_data, u64* out_hash);  // Optional: if NULL, hashes saved bytes.
} YWORLD_SNAPSHOT_HOOK;

typedef struct YWORLD_SNAPSHOT_RING_CONFIG {
    u32 slot_count;       // Ring capacity (default 64 if 0, max 4096).
    ALLOCATOR allocator;  // Zero: engine heap (MEMORY_TAG_SCENE).
    u32 prewarm_chunks;   // Optional: pre-warm world chunk freelist for zero steady-state allocs.
} YWORLD_SNAPSHOT_RING_CONFIG;

typedef struct YWORLD_SNAPSHOT_STATS {
    u32 total_chunks;
    u32 shared_chunks;      // Chunks shared with previous snapshot (not rewritten since prev).
    u32 dirty_chunks;       // Chunks modified/copied since previous snapshot.
    u64 chunk_delta_bytes;  // Incremental chunk bytes newly kept by this snapshot.
    u64 meta_delta_bytes;   // Incremental slot + tag bytes newly copied.
    u64 external_bytes;     // Sum of external hook bytes saved.
    u64 ring_bytes;         // Total currently live bytes held across the whole ring.
} YWORLD_SNAPSHOT_STATS;

typedef struct YWORLD_SNAPSHOT_RING YWORLD_SNAPSHOT_RING;

YAPI YWORLD_SNAPSHOT_RING* yworld_snapshot_ring_create(YWORLD* world, const YWORLD_SNAPSHOT_RING_CONFIG* config);
YAPI void yworld_snapshot_ring_destroy(YWORLD_SNAPSHOT_RING* ring);
YAPI b8 yworld_snapshot_ring_add_hook(YWORLD_SNAPSHOT_RING* ring, const YWORLD_SNAPSHOT_HOOK* hook);
YAPI b8 yworld_snapshot_ring_set_component_policy(YWORLD_SNAPSHOT_RING* ring, COMPONENT_ID component, const YWORLD_SNAP_COMP_POLICY* policy);
YAPI b8 yworld_snapshot_ring_save(YWORLD_SNAPSHOT_RING* ring, u64 tick, YWORLD_SNAPSHOT_STATS* out_stats);
YAPI b8 yworld_snapshot_ring_restore(YWORLD_SNAPSHOT_RING* ring, u64 tick);
YAPI b8 yworld_snapshot_ring_has(const YWORLD_SNAPSHOT_RING* ring, u64 tick);
YAPI b8 yworld_snapshot_ring_verify_integrity(const YWORLD_SNAPSHOT_RING* ring, u64 tick);
YAPI void yworld_snapshot_ring_clear(YWORLD_SNAPSHOT_RING* ring);

// ---- Per-component world hashing (read-only, never triggers CoW) ----

typedef struct YWORLD_COMPONENT_HASH {
    COMPONENT_ID component;
    yname name;
    u64 hash;
    u32 entity_count;
} YWORLD_COMPONENT_HASH;

typedef struct YWORLD_EXTERNAL_HASH {
    const char* name;
    u64 hash;
} YWORLD_EXTERNAL_HASH;

typedef struct YWORLD_HASH {
    u64 total;
    u64 entities_hash;
    u64 rng_hash;
    u64 external_hash;
    u32 component_count;
    YWORLD_COMPONENT_HASH components[YWORLD_MAX_COMPONENTS + 1];
    u32 external_count;
    YWORLD_EXTERNAL_HASH externals[YWORLD_SNAPSHOT_MAX_HOOKS];
} YWORLD_HASH;

YAPI b8 yworld_hash(const YWORLD* world, const YWORLD_SNAPSHOT_RING* optional_ring, YWORLD_HASH* out_hash);
YAPI b8 yworld_hash_diff(const YWORLD_HASH* a, const YWORLD_HASH* b, COMPONENT_ID* out_component, const char** out_external);

// ---- Run-each-tick-twice determinism checker ----

typedef enum E_YWORLD_DET_DIFF_KIND {
    YWORLD_DET_DIFF_NONE = 0,
    YWORLD_DET_DIFF_RNG,
    YWORLD_DET_DIFF_ENTITY_SET,
    YWORLD_DET_DIFF_SPARSE_TAG,
    YWORLD_DET_DIFF_COMPONENT_PROPERTY,
    YWORLD_DET_DIFF_COMPONENT_BYTES,
    YWORLD_DET_DIFF_EXTERNAL,
} E_YWORLD_DET_DIFF_KIND;

typedef struct YWORLD_DET_MISMATCH {
    b8 found;
    u64 tick;
    E_YWORLD_DET_DIFF_KIND kind;
    ENTITY_HANDLE entity;
    COMPONENT_ID component;
    const char* component_name;
    char property_path[128];
    u32 first_diff_byte_offset;
    const char* external_name;
    u64 hash_run_a;
    u64 hash_run_b;
    char summary[256];
} YWORLD_DET_MISMATCH;

typedef void (*PFN_YWORLD_DET_STEP)(YWORLD* world, u64 tick, void* user_data);

typedef struct YWORLD_DET_CHECK_CONFIG {
    b8 enabled;
    b8 alternate_single_threaded;
    ALLOCATOR allocator;
} YWORLD_DET_CHECK_CONFIG;

typedef struct YWORLD_DET_CHECKER YWORLD_DET_CHECKER;

YAPI YWORLD_DET_CHECKER* yworld_det_checker_create(YWORLD* world, const YWORLD_DET_CHECK_CONFIG* config);
YAPI void yworld_det_checker_destroy(YWORLD_DET_CHECKER* checker);
YAPI void yworld_det_checker_set_enabled(YWORLD_DET_CHECKER* checker, b8 enabled);
YAPI void yworld_det_checker_set_alternate_single_threaded(YWORLD_DET_CHECKER* checker, b8 alternate);
YAPI b8 yworld_det_checker_add_hook(YWORLD_DET_CHECKER* checker, const YWORLD_SNAPSHOT_HOOK* hook);
YAPI b8 yworld_det_checker_set_component_policy(YWORLD_DET_CHECKER* checker, COMPONENT_ID component, const YWORLD_SNAP_COMP_POLICY* policy);
YAPI b8 yworld_det_checker_step(YWORLD_DET_CHECKER* checker, u64 tick, PFN_YWORLD_DET_STEP step_fn, void* user_data, YWORLD_DET_MISMATCH* out_mismatch);
