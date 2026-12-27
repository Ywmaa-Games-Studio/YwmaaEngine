# Queries on several cores

One query over many entities, shared by all cores.

```c
#include "scene/yworld_jobs.h"
```

Parallel chunk iteration over YWORLD 16 KiB SoA archetypes via `job_system` v2's Frame-Compute pool, plus deterministic fixed-timestep and multi-world simulation helpers for headless RTS/AI/robotics workloads.

```c
yworld_query_parallel(world, &(YQUERY_PARALLEL_DESC){
    .query = {.with = {position, velocity}},
    .reads = {velocity},
    .writes = {position},
}, move_chunk, &dt);
```

During a parallel query:

- Existing components declared in writes\[\] can be mutated safely inside the chunk callback (chunks are disjoint).
- Existing sparse tags can be read concurrently; sparse-tag writes ([`yworld_add/remove`](world.md#yworld_add), [`yquery_chunk_tag_add/remove`](#yquery_chunk_tag_add), [`yquery_tag_add`](world.md#yquery_tag_add)) stage per worker and merge deterministically in canonical (`chunk_index`, `local_seq`) order at the barrier.
- Structural edits ([`yworld_spawn/despawn/add/remove`](world.md#yworld_spawn) and `yworld_cmd_*`) stage per worker and merge in canonical (`chunk_index`, `local_seq`) order at the barrier. Placeholder handles returned by [`yworld_spawn/yworld_cmd_spawn`](world.md#yworld_spawn) inside a parallel callback are valid for chaining commands in that callback, not after the barrier.
- Single-threaded fallback (-`DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without SharedArrayBuffer, `single_threaded`=true, or uninitialized `job_system`) executes inline through the exact same canonical staging path.

### YQUERY_PARALLEL_DESC

```c
typedef struct YQUERY_PARALLEL_DESC {
    // Matching query filter (with / without components and sparse tags).
    YQUERY_DESC query;
    // Optional read-only component access declarations (enforced when non-empty).
    COMPONENT_ID reads[YQUERY_MAX_TERMS];
    // Optional mutable component access declarations (enforced when non-empty; must not overlap reads[]).
    COMPONENT_ID writes[YQUERY_MAX_TERMS];
    // Chunks/groups per job (0 = automatic sizing from worker count).
    u32 grain;
    // Optional job_system owner tag for job_system_quiesce(owner_tag) (0 = YJOB_OWNER_NONE).
    u32 owner_tag;
} YQUERY_PARALLEL_DESC;
```

Describes a parallel chunk query and optional component access declarations.

### YQUERY_CHUNK

```c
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
```

A contiguous chunk slice passed to a parallel query callback.

### PFN_YQUERY_CHUNK

```c
typedef void (*PFN_YQUERY_CHUNK)(YQUERY_CHUNK* chunk, void* user_data);
```

Callback executed for each matching contiguous SoA chunk slice.

### yworld_query_parallel

```c
b8 yworld_query_parallel(YWORLD* world, const YQUERY_PARALLEL_DESC* desc, PFN_YQUERY_CHUNK callback, void* user_data);
```

Runs `callback` over all matching 16 KiB SoA archetype chunks across `job_system` v2's Frame-Compute pool (or inline when single-threaded / small). Merges staged sparse-tag and command-buffer edits deterministically in canonical (`chunk_index`, `local_seq`) order before returning.

**Returns:** False if query/access validation fails or memory allocation fails.

### yquery_chunk_column_read

```c
const void* yquery_chunk_column_read(const YQUERY_CHUNK* chunk, COMPONENT_ID component);
```

Read-only pointer to `chunk->count` components in the current chunk slice. 0 if absent, tag, or undeclared.

### yquery_chunk_column_write

```c
void* yquery_chunk_column_write(YQUERY_CHUNK* chunk, COMPONENT_ID component);
```

Mutable pointer to `chunk->count` components in the current chunk slice. 0 if absent, tag, or undeclared for write.

### yquery_chunk_column

```c
void* yquery_chunk_column(YQUERY_CHUNK* chunk, COMPONENT_ID component);
```

Shorthand for [`yquery_chunk_column_write`](#yquery_chunk_column_write).

### yquery_chunk_tag_add

```c
void yquery_chunk_tag_add(YQUERY_CHUNK* chunk, COMPONENT_ID tag);
```

Stages adding a sparse tag to all entities in the current chunk slice (merged at barrier).

### yquery_chunk_tag_remove

```c
void yquery_chunk_tag_remove(YQUERY_CHUNK* chunk, COMPONENT_ID tag);
```

Stages removing a sparse tag from all entities in the current chunk slice (merged at barrier).

## Deterministic fixed-timestep & multi-world simulation helpers

### PFN_YWORLD_TICK

```c
typedef void (*PFN_YWORLD_TICK)(YWORLD* world, f64 dt, u64 tick, void* user_data);
```

Fixed-timestep tick callback invoked for one world.

### YFIXED_STEPPER

```c
typedef struct YFIXED_STEPPER {
    f64 fixed_dt;
    f64 accumulator;
    u64 tick;
    u32 max_substeps;
} YFIXED_STEPPER;
```

Deterministic fixed-timestep accumulator with spiral-of-death substep clamping.

### YWORLD_BATCH_ENTRY

```c
typedef struct YWORLD_BATCH_ENTRY {
    YWORLD* world;
    void* user_data;
} YWORLD_BATCH_ENTRY;
```

One independent world entry for [`yworld_step_batch`](#yworld_step_batch).

### yfixed_stepper_init

```c
void yfixed_stepper_init(YFIXED_STEPPER* stepper, f64 fixed_dt, u32 max_substeps);
```

Initializes a fixed-timestep stepper (`max_substeps` == 0 defaults to 8).

### yfixed_stepper_advance

```c
u32 yfixed_stepper_advance(YFIXED_STEPPER* stepper, f64 frame_dt, PFN_YWORLD_TICK tick_fn, YWORLD* world, void* user_data);
```

Advances the accumulator by `frame_dt` and runs up to `max_substeps` fixed ticks (`tick_fn` + [`yworld_flush`](world.md#yworld_flush)).

**Returns:** Number of simulation ticks executed.

### yfixed_stepper_alpha

```c
f64 yfixed_stepper_alpha(const YFIXED_STEPPER* stepper);
```

Interpolation alpha in \[0, 1) for rendering between the previous and current simulation tick.

### yworld_step_batch

```c
void yworld_step_batch(const YWORLD_BATCH_ENTRY* worlds, u32 world_count, f64 fixed_dt, u64 start_tick, u32 step_count, PFN_YWORLD_TICK tick_fn, u32 owner_tag);
```

Steps `world_count` independent YWORLDs in parallel across `job_system` v2's Frame-Compute pool, running `step_count` fixed-timestep ticks (`tick_fn` + [`yworld_flush`](world.md#yworld_flush)) per world. Worlds must share zero mutable state.
