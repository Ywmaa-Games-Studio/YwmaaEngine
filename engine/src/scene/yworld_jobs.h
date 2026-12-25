#pragma once
// Parallel chunk iteration over YWORLD 16 KiB SoA archetypes via job_system v2's Frame-Compute pool, plus
// deterministic fixed-timestep and multi-world simulation helpers for headless RTS/AI/robotics workloads.
//
//     yworld_query_parallel(world, &(YQUERY_PARALLEL_DESC){
//         .query = {.with = {position, velocity}},
//         .reads = {velocity},
//         .writes = {position},
//     }, move_chunk, &dt);
//
// During a parallel query:
//   - Existing components declared in writes[] can be mutated safely inside the chunk callback (chunks are disjoint).
//   - Existing sparse tags can be read concurrently; sparse-tag writes (yworld_add/remove, yquery_chunk_tag_add/remove,
//     yquery_tag_add) stage per worker and merge deterministically in canonical (chunk_index, local_seq) order at the barrier.
//   - Structural edits (yworld_spawn/despawn/add/remove and yworld_cmd_*) stage per worker and merge in canonical
//     (chunk_index, local_seq) order at the barrier. Placeholder handles returned by yworld_spawn/yworld_cmd_spawn inside
//     a parallel callback are valid for chaining commands in that callback, not after the barrier.
//   - Single-threaded fallback (-DYMEMORY_NO_THREADS, YPLATFORM_NONE, Web without SharedArrayBuffer, single_threaded=true,
//     or uninitialized job_system) executes inline through the exact same canonical staging path.

#include "yworld.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Describes a parallel chunk query and optional component access declarations. */
typedef struct YQUERY_PARALLEL_DESC {
    /** @brief Matching query filter (with / without components and sparse tags). */
    YQUERY_DESC query;
    /** @brief Optional read-only component access declarations (enforced when non-empty). */
    COMPONENT_ID reads[YQUERY_MAX_TERMS];
    /** @brief Optional mutable component access declarations (enforced when non-empty; must not overlap reads[]). */
    COMPONENT_ID writes[YQUERY_MAX_TERMS];
    /** @brief Chunks/groups per job (0 = automatic sizing from worker count). */
    u32 grain;
    /** @brief Optional job_system owner tag for job_system_quiesce(owner_tag) (0 = YJOB_OWNER_NONE). */
    u32 owner_tag;
} YQUERY_PARALLEL_DESC;

/** @brief A contiguous chunk slice passed to a parallel query callback. */
typedef struct YQUERY_CHUNK {
    YWORLD* world;
    u32 count;
    const ENTITY_HANDLE* entities;
    u32 chunk_index;         // Canonical sequential index in [0, total_chunks).
    u32 worker_index;        // Worker slot executing this chunk.
    u32 archetype_index;
    u32 chunk_in_archetype;
    u32 row_offset;
    const void* internal_access;
} YQUERY_CHUNK;

/** @brief Callback executed for each matching contiguous SoA chunk slice. */
typedef void (*PFN_YQUERY_CHUNK)(YQUERY_CHUNK* chunk, void* user_data);

/**
 * @brief Runs `callback` over all matching 16 KiB SoA archetype chunks across job_system v2's Frame-Compute pool
 * (or inline when single-threaded / small). Merges staged sparse-tag and command-buffer edits deterministically in
 * canonical (chunk_index, local_seq) order before returning.
 * @returns False if query/access validation fails or memory allocation fails.
 */
YAPI b8 yworld_query_parallel(YWORLD* world, const YQUERY_PARALLEL_DESC* desc, PFN_YQUERY_CHUNK callback, void* user_data);

/** @brief Read-only pointer to `chunk->count` components in the current chunk slice. 0 if absent, tag, or undeclared. */
YAPI const void* yquery_chunk_column_read(const YQUERY_CHUNK* chunk, COMPONENT_ID component);
/** @brief Mutable pointer to `chunk->count` components in the current chunk slice. 0 if absent, tag, or undeclared for write. */
YAPI void* yquery_chunk_column_write(YQUERY_CHUNK* chunk, COMPONENT_ID component);
/** @brief Shorthand for yquery_chunk_column_write. */
YAPI void* yquery_chunk_column(YQUERY_CHUNK* chunk, COMPONENT_ID component);

/** @brief Stages adding a sparse tag to all entities in the current chunk slice (merged at barrier). */
YAPI void yquery_chunk_tag_add(YQUERY_CHUNK* chunk, COMPONENT_ID tag);
/** @brief Stages removing a sparse tag from all entities in the current chunk slice (merged at barrier). */
YAPI void yquery_chunk_tag_remove(YQUERY_CHUNK* chunk, COMPONENT_ID tag);

// ---- Deterministic fixed-timestep & multi-world simulation helpers ----

/** @brief Fixed-timestep tick callback invoked for one world. */
typedef void (*PFN_YWORLD_TICK)(YWORLD* world, f64 dt, u64 tick, void* user_data);

/** @brief Deterministic fixed-timestep accumulator with spiral-of-death substep clamping. */
typedef struct YFIXED_STEPPER {
    f64 fixed_dt;
    f64 accumulator;
    u64 tick;
    u32 max_substeps;
} YFIXED_STEPPER;

/** @brief One independent world entry for yworld_step_batch. */
typedef struct YWORLD_BATCH_ENTRY {
    YWORLD* world;
    void* user_data;
} YWORLD_BATCH_ENTRY;

/** @brief Initializes a fixed-timestep stepper (max_substeps == 0 defaults to 8). */
YAPI void yfixed_stepper_init(YFIXED_STEPPER* stepper, f64 fixed_dt, u32 max_substeps);
/**
 * @brief Advances the accumulator by `frame_dt` and runs up to `max_substeps` fixed ticks (`tick_fn` + `yworld_flush`).
 * @returns Number of simulation ticks executed.
 */
YAPI u32 yfixed_stepper_advance(YFIXED_STEPPER* stepper, f64 frame_dt, PFN_YWORLD_TICK tick_fn, YWORLD* world, void* user_data);
/** @brief Interpolation alpha in [0, 1) for rendering between the previous and current simulation tick. */
YAPI f64 yfixed_stepper_alpha(const YFIXED_STEPPER* stepper);

/**
 * @brief Steps `world_count` independent YWORLDs in parallel across job_system v2's Frame-Compute pool, running
 * `step_count` fixed-timestep ticks (`tick_fn` + `yworld_flush`) per world. Worlds must share zero mutable state.
 */
YAPI void yworld_step_batch(const YWORLD_BATCH_ENTRY* worlds, u32 world_count, f64 fixed_dt, u64 start_tick, u32 step_count, PFN_YWORLD_TICK tick_fn, u32 owner_tag);

#ifdef __cplusplus
}
#endif
