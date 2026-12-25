# Scenes, ECS & Reflection Roadmap

How YwmaaEngine stores, updates, reflects, serializes, and undoes scenes and game objects — serving high-throughput games (RTS, large simulations, VR), headless robotics/AI/server simulations, and the Godot-style [Editor](roadmap-editor.md) from one data model. Finished steps and benchmark results are in [scenes-history.md](scenes-history.md).

**After each finished step:** update this file (remove the finished step, record results in `docs/scenes-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
YWORLD (zero-global instantiable handle backed by ALLOCATOR / YHEAP / LEVEL_MEMORY_MANIFEST)
  ├── Archetype ECS (chunked SoA tables, transition graph, deferred command buffer)
  │     └── Bitset / sparse-storage flag for high-churn transient tags (Selected, Dirty, Stunned)
  ├── Hierarchy (parent, first_child, next_sibling, depth)
  │     └── Depth-ordered linear transform propagation (depth 0 → 1 → 2...)
  ├── Component Registry + Static C Reflection (YPROPERTY_DESC tables)
  │     ├── ytext delta serializer (.y_scene, .y_prefab)
  │     ├── Shared engine/core Undo/Redo journal (yundo.h)
  │     ├── Editor Inspector UI (engine + hot-reloaded game_lib types)
  │     └── Future network delta replication
  ├── RENDER_SCENE sync bridge (one-way push of dirty transforms/meshes/lights/cameras;
  │                             attach_gpu = false for headless simulations & servers)
  └── Logic & pluggable Script slot (C/Zig game_lib systems first; future YScript / WASM / graphs)
```

## Constraints

- **Zero global world state:** Multiple `YWORLD` instances can coexist (main game, editor preview, headless AI/robotics batch sims, server rooms), each backed by its own `ALLOCATOR` / `YHEAP` for O(1) level arena unload.
- **High-throughput RTS & sim scaling:** Contiguous chunked SoA archetypes enable SIMD-friendly iteration and `job_system` chunk parallelism for 100k+ entities without sparse indirection on hot loops.
- **Zero steady-state heap allocations:** Structural changes during iteration go through a per-world command buffer backed by a frame/scratch arena; steady-state ticks never hit the general heap.
- **Source-control-friendly `ytext`:** Godot-style `[section]` blocks with sorted keys, inline `{ ... }` / `[ ... ]` values, omitted defaults, UTF-8/LF, and header-only `[ext_resource]` references — shared with [roadmap-assets.md](roadmap-assets.md).
- **Zero mandatory build-time codegen:** Property reflection uses static C descriptor macros (`YPROPERTY_DESC`) today, with a clean table layout that an optional Zig header generator can emit identically later.

## How it works now

| Part | What it does |
|---|---|
| [yworld.h](../engine/src/scene/yworld.h) | `YWORLD`: entities, components, sparse tags, queries, and changes that wait. How it is used is at the top of the file |
| [yecs.h](../engine/src/scene/yecs.h) | How a world stores them. Only for the files in `engine/src/scene` and their tests |
| [render_scene.h](../engine/src/renderer/render_scene.h) | Flat render list with opaque generational handles (`RENDER_INSTANCE_HANDLE`, `RENDER_LIGHT_HANDLE`, `RENDER_SKYBOX_HANDLE`) and `attach_gpu = false` headless support |
| [simple_scene_loader.c](../engine/src/resources/loaders/simple_scene_loader.c) | Read-only section-based `.y_simple_scene` parser (skybox, directional/point lights, flat mesh list); no entity IDs, hierarchy, or saving |
| `engine/src/math/transform.{h,c}` | Position/rotation/scale local transforms and parent pointer math |
| [pool_allocator.h](../engine/src/memory/pool_allocator.h) | Paged fixed-size storage with 32-bit generational `POOL_HANDLE`s and bitmask iteration |
| [yheap.h](../engine/src/memory/yheap.h) | Independent named TLSF heaps (fixed/multi-bank/growable) plugging into containers via `allocator_yheap()` |
| [job_system.h](../engine/src/systems/job_system.h) | Multi-threaded worker pool for parallel archetype chunk execution |
| `y_script` branch (`engine/plugins/yscript/`) | Early plugin-based typed interpreter prototype (`.yscript` files with `Vector2/3/4` & `Array`); candidate backend for the reserved `Script` slot later |

## Core Design

### Archetype ECS + Bitset/Sparse Transient Tags

Normal components live in **chunked SoA archetype tables** (default 16 KiB chunks allocated from the world's `ALLOCATOR`/`YHEAP`), indexed by a generational `ENTITY_HANDLE` (`{ u32 index; u32 generation; }`). Every archetype stores its component signature, an edge cache for O(1) add/remove transitions, and packed parallel arrays per component type.

- **Structural edits have three forms:** `yworld_add` acts at once, or when the outermost query ends if one runs; `yworld_add_now` refuses to run in a query; `yworld_cmd_add` always waits for `yworld_flush`. The same for `spawn`, `despawn` and `remove`. What waits is applied in the order of the calls.
- **Component types are registered in each world** and identified by the `yname` of their name. A `COMPONENT_ID` is only valid in its world and must not be saved. After reloading `game_lib`, its types are registered again in each world, which replaces their `init` and `drop`.
- **High-churn tag flag (`COMP_FLAG_SPARSE_TAG`):** Transient tags (`Selected`, `Hovered`, `Dirty`, `Stunned`, `Burning`) use a per-world bitset / sparse flag instead of archetype table membership. Selecting 5,000 RTS units or marking dirty transforms flips bits in O(1) with **zero chunk copies**.

### Depth-Ordered Hierarchy, Delta Prefabs & Editor Presets

Godot/Unity-style scene trees live cleanly on top of Archetype ECS:

- **`Hierarchy` component:** `{ ENTITY_HANDLE parent; ENTITY_HANDLE first_child; ENTITY_HANDLE next_sibling; ENTITY_HANDLE prev_sibling; u16 depth; }`.
- **Linear transform propagation:** Entities with `Hierarchy` update world matrices by ascending `depth` (`0 → 1 → 2...`) — cache-friendly, no recursion, safe for `job_system` parallelism within each depth level.
- **Inherited delta prefabs (`.y_prefab`):** A prefab can reference either another `.y_prefab` or a read-only imported `.glb`/`.blend`/`.usd` sub-asset by `ASSET_ID` and store **only component overrides and added/removed children**. Re-exporting from Blender updates base geometry/rigs automatically without wiping gameplay setup.
- **Editor creation presets:** The Editor UI offers familiar one-click presets (`Empty`, `Mesh`, `Directional Light`, `Point Light`, `Camera`) that simply spawn an entity pre-populated with the matching component tuple.

### Static C Property Reflection (`YPROPERTY_DESC`)

Every inspectable/serializable component declares a static descriptor table using C macros (zero build-time codegen):

```c
typedef struct TRANSFORM_COMP {
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} TRANSFORM_COMP;

YPROPERTY_STRUCT(TRANSFORM_COMP,
    YPROPERTY_VEC3(TRANSFORM_COMP, position, {0.0f, 0.0f, 0.0f}, YPROP_ALL),
    YPROPERTY_QUAT(TRANSFORM_COMP, rotation, {0.0f, 0.0f, 0.0f, 1.0f}, YPROP_ALL),
    YPROPERTY_VEC3(TRANSFORM_COMP, scale, {1.0f, 1.0f, 1.0f}, YPROP_ALL)
);
```

- **Supported types:** `BOOL`, `I32`, `U32`, `I64`, `U64`, `F32`, `F64`, `VEC2`, `VEC3`, `VEC4`, `QUAT`, `COLOR`, `STRING`, `YNAME`, `ASSET_ID`, `ENTITY_HANDLE`, `ENUM`, `FLAGS`, nested `STRUCT`, and `ARRAY`.
- **Metadata & flags:** `default_value` (used by delta serialization & Inspector reset button), `min`/`max`/`step` UI hints, optional display label/tooltip, and flags (`YPROP_SERIALIZE`, `YPROP_INSPECT`, `YPROP_NETWORK`, `YPROP_READONLY`).
- **One table, four consumers:** `ytext` delta serializer, shared `yundo` property-diff journal, Editor Inspector auto-UI, and future network snapshot/delta replication. A future Zig header parser can emit identical `YPROPERTY_DESC` tables automatically.

### Unified `ytext` Scene & Prefab Format

`.y_scene`, `.y_prefab`, `.y_material`, `.import`, and `project.yproj` share one canonical parser/writer (`core/ytext.{h,c}`): Godot-style `[section]` blocks with sorted keys, inline `{ ... }` / `[ ... ]` values, omitted defaults, UTF-8, and LF (`\n`).

```ini
!version = 1
id = "9b2a4c10-7e31-4f8a-9c12-3d4e5f607182"

[ext_resource]
1 = { id = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", path = "res://models/fox.glb" }
2 = { id = "7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f", path = "res://materials/fox_fur.y_material" }

[entity id="e101" name="PlayerFox"]
Hierarchy = { depth = 0 }
MeshInstance = { mesh = @ext(1), material_override = @ext(2) }
Transform = { position = [0.0, 1.0, 0.0] }

[entity id="e102" name="HeadLight" parent="e101"]
PointLight = { color = [1.0, 0.9, 0.7, 1.0], range = 12.0 }
Transform = { position = [0.0, 1.5, 0.4] }
```

### Shared Undo/Redo Journal (`engine/src/core/yundo.{h,c}`)

Because Undo/Redo lives in `engine/core` (not only inside `editor_lib`), both the standalone Editor, `-Deditor=true` game builds, and user apps built on YwmaaEngine share one system:

- Stores typed **property diffs** (before/after bytes via `YPROPERTY_DESC`), **structural commands** (spawn/destroy entity, add/remove component, reparent), and **grouped transactions** (`yundo_group_begin` / `yundo_group_end` wired directly to `ui_core`'s `edit_started`/`edit_committed` hooks).
- Backed by a bounded ring/arena allocator (never leaks across long editing sessions).

### Game Logic & Pluggable Scripting

- **Primary (ships first):** C/Zig components and systems registered by the project's hot-reloadable `game_lib` (`.so`/`.dll`).
- **Reserved extension point:** a `Script` component slot + `SCRIPT_BACKEND` plugin vtable so a scripting language can attach cleanly later without changing the scene format or ECS — candidates include **YScript** (prototype on the `y_script` branch, `engine/plugins/yscript/`), WebAssembly, or node-graph visual scripting.

## Steps

Each step fits roughly one session.

### 2. Depth-Ordered `Hierarchy`, Transform Propagation, & `RENDER_SCENE` Sync
- **Scope:** Add built-in `Transform`, `WorldTransform`, `Hierarchy`, `Name`, `MeshInstance`, `DirectionalLight`, `PointLight`, and `Camera` components. Implement non-recursive depth-ordered transform propagation (`depth 0 → N`) and a one-way sync pass pushing dirty entities into `RENDER_SCENE` handles (skipped when `attach_gpu = false`).
- **Files:** `engine/src/scene/builtin_components.{h,c}`, `engine/src/scene/scene_sync.{h,c}`, tests in `test/src/scene/`.
- **From the core:** `Dirty` as a sparse tag: a query with it only costs time for the entities that have it. `drop` of `MeshInstance` can take the instance out of the `RENDER_SCENE`, which its `user_data` can point to. An entity that is spawned in a query isn't alive before the query ends, but can already be a `parent`.
- **Watch out:** Detect and reject reparenting cycles; update descendant `depth` values atomically when reparenting a subtree; track dirty flags so unchanged entities do zero `RENDER_SCENE` calls per frame.
- **Done when:** Deep hierarchies propagate cleanly on reparent/destroy, a testbed scene renders identically through `YWORLD` → `RENDER_SCENE`, and a headless world (`attach_gpu = false`) runs with zero renderer calls.

### 3. Static Property Reflection (`YPROPERTY_DESC`) & Component Registry
- **Scope:** Add the `YPROPERTY_DESC` / `YPROPERTY_FIELD` macro layer and attach reflection descriptors to all built-in components. Add helpers for get/set/compare/reset-to-default by field descriptor and lookup by `yname` / type ID.
- **Files:** `engine/src/core/yreflect.{h,c}`, `engine/src/scene/builtin_components.c`, tests in `test/src/core/`.
- **From the core:** a component type that changes its size on reload is refused while entities have it. Converting them needs the descriptors of this step.
- **Watch out:** Ensure `offsetof` and enum/flag handling stay warning-free under `-Wall -Wpedantic -Werror` on both 64-bit and 32-bit targets.
- **Done when:** All built-in components expose complete `YPROPERTY_DESC` tables, and generic reflection tests read/write/reset every supported field type and detect non-default deltas accurately.

### 4. `ytext` Scene Serialization (`.y_scene`) & Level Arena Binding
- **Scope:** Serialize and deserialize `YWORLD` scenes via `core/ytext.{h,c}` using `[ext_resource]`, `[sub_resource]`, `[entity]`, sorted keys, and omitted defaults (zero-line diff on round-trip save). Wire loading to `LEVEL_MEMORY_MANIFEST` ([roadmap-assets.md](roadmap-assets.md)) when available so level scenes load into an exact-sized arena.
- **Files:** `engine/src/scene/scene_serialize.{h,c}`, tests in `test/src/scene/`.
- **Watch out:** Preserve unknown component blocks or fields cleanly (warn + keep) when a component from an optional plugin isn't loaded yet, so opening a scene never silently destroys data.
- **Done when:** Saving and reloading Sponza (or a test scene) produces byte-identical canonical `.y_scene` output, zero steady-state allocations, and O(1) unload via world arena destruction.

### 5. Inherited Delta Prefabs (`.y_prefab`) & Nested Instantiation
- **Scope:** Support `.y_prefab` assets referencing a base `.y_prefab` or imported `.glb`/`.blend`/`.usd` sub-asset by `ASSET_ID` and storing only property overrides and added/removed children. Add runtime instantiation (`yworld_instantiate_prefab`) and revert-to-base helpers.
- **Files:** `engine/src/scene/prefab.{h,c}`, tests in `test/src/scene/`.
- **Watch out:** Support multi-level inheritance (base `.glb` → `enemy.y_prefab` → `boss.y_prefab`) with cycle detection and stable local entity IDs so overrides survive base asset edits.
- **Done when:** Modifying a base prefab propagates non-overridden fields to derived prefabs and scene instances while preserving explicit overrides.

### 6. Shared Undo/Redo Journal (`engine/src/core/yundo.{h,c}`)
- **Scope:** Implement the arena-bounded Undo/Redo stack in `engine/core` supporting property-diff commands (via `YPROPERTY_DESC`), structural ECS commands (spawn/destroy/add/remove/reparent), and coalesced drag/edit transactions.
- **Files:** `engine/src/core/yundo.{h,c}`, `engine/src/scene/scene_undo.{h,c}`, tests in `test/src/core/` and `test/src/scene/`.
- **Watch out:** Restoring a destroyed entity must preserve its original persistent scene ID and child subtree (using serialized snapshot bytes inside the command buffer) so subsequent redo/undo steps remain valid.
- **Done when:** Multi-step edit/reparent/spawn/delete sequences undo and redo cleanly back to byte-identical `.y_scene` output with zero leaks.

### 7. Multi-World Scheduling, `job_system` Chunk Parallelism & Headless Benchmarks
- **Scope:** Add parallel chunk iteration helpers (`yworld_query_parallel`) over `job_system` and a deterministic fixed-timestep runner usable for multi-world RTS, robotics, and AI simulations.
- **Files:** `engine/src/scene/yworld_jobs.{h,c}`, `test/scene/benchmark.c`.
- **From the core:** extend `test/scene/benchmark.c`. A world belongs to one thread today: running queries are counted without atomics, 64 entities share a word of a sparse tag, and each thread needs a buffer of its own for changes that wait.
- **Watch out:** Enforce read/write component access declarations per parallel system (no data races); ensure single-world/no-thread fallback compiles cleanly.
- **Done when:** Benchmark measures 100k+ entities updating transforms + movement across multiple threads and compares single-threaded vs. parallel scaling with zero steady-state heap allocations.

## Decisions

- **Archetype ECS with bitset/sparse transient tags** (owner, 2026-12-25): chunked SoA archetypes for RTS/sim throughput + `COMP_FLAG_SPARSE_TAG` so high-churn tags (`Selected`, `Dirty`, `Stunned`) never trigger table moves; Godot/Unity-style hierarchy and Editor presets sit on top.
- **Zero-global instantiable `YWORLD`** (owner, 2026-12-25): backed by `ALLOCATOR`/`YHEAP`/`LEVEL_MEMORY_MANIFEST` for multi-world sims, headless robotics/servers, editor previews, and O(1) unload.
- **Three forms of structural edits** (owner, 2026-12-25): one easy function that waits by itself in a query, and two explicit ones, `_now` and `yworld_cmd_*`.
- **Component types registered in each world** (owner, 2026-12-25), not in a registry that worlds share.
- **Static C `YPROPERTY_DESC` reflection** (owner, 2026-12-25): macro descriptors first (zero codegen), forward-compatible with a future Zig header parser emitting the same tables.
- **Unified `ytext` `[section]` + `{}`/`[]` format** (owner, 2026-12-25): Godot-style `[section]` blocks with inline `{ ... }` / `[ ... ]` literals, sorted keys, omitted defaults, UTF-8/LF, `[ext_resource]` header.
- **Shared `engine/core` Undo/Redo** (owner, 2026-12-25): usable by `editor_lib`, `-Deditor=true` game builds, and user apps.
- **C/Zig `game_lib` first + reserved `Script` slot** (owner, 2026-12-25): `YScript` (`y_script` branch), WASM, or visual scripting plug in later behind a clean vtable.
