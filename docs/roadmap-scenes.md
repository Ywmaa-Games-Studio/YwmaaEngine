# Scenes, ECS & Reflection Roadmap

How YwmaaEngine stores, updates, reflects, serializes, and undoes scenes and game objects — serving high-throughput games (RTS, large simulations, VR), headless robotics/AI/server simulations, and the Godot-style [Editor](roadmap-editor.md) from one data model. Finished steps and benchmark results are in [scenes-history.md](scenes-history.md).

**After each finished step:** update this file (remove the finished step, record results in `docs/scenes-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
YWORLD (zero-global instantiable handle backed by ALLOCATOR / YHEAP / LEVEL_MEMORY_MANIFEST)
  ├── Archetype ECS (chunked SoA tables, transition graph, deferred command buffer)
  │     └── Bitset / sparse-storage flag for high-churn transient tags (Selected, Dirty, Stunned)
  ├── SCENE_TREE (owns a YWORLD): Hierarchy, transforms from parents to children, built-in components
  ├── Component Registry + Static C Reflection (YPROPERTY_DESC tables)
  │     ├── ytext delta serializer (.y_scene)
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
| [scene_tree.h](../engine/src/scene/scene_tree.h) | `SCENE_TREE`: a `YWORLD` whose entities have parents and are drawn. How it is used is at the top of the file |
| [builtin_components.h](../engine/src/scene/builtin_components.h) | The component types of every scene tree. Their property tables are in `builtin_components.c` |
| [yreflect.h](../engine/src/core/yreflect.h) | Property tables of C structs, and working with their values. How they are written is at the top of the file |
| [scene_sync.h](../engine/src/scene/scene_sync.h) | How a scene tree is shown in a `RENDER_SCENE`. Only for `scene_tree.c` |
| [yecs.h](../engine/src/scene/yecs.h) | How a world stores them. Only for the files in `engine/src/scene` and their tests |
| [render_scene.h](../engine/src/renderer/render_scene.h) | Flat render list with opaque generational handles (`RENDER_INSTANCE_HANDLE`, `RENDER_LIGHT_HANDLE`, `RENDER_SKYBOX_HANDLE`) and `attach_gpu = false` headless support |
| [simple_scene_loader.c](../engine/src/resources/loaders/simple_scene_loader.c) | Read-only section-based `.y_simple_scene` parser (skybox, directional/point lights, flat mesh list); no entity IDs, hierarchy, or saving. [game_world.c](../testbed_lib/src/game_world.c) of the testbed makes a scene tree out of it |
| `engine/src/math/transform.{h,c}` | Position/rotation/scale local transforms and parent pointer math |
| [pool_allocator.h](../engine/src/memory/pool_allocator.h) | Paged fixed-size storage with 32-bit generational `POOL_HANDLE`s and bitmask iteration |
| [yheap.h](../engine/src/memory/yheap.h) | Independent named TLSF heaps (fixed/multi-bank/growable) plugging into containers via `allocator_yheap()` |
| [job_system.h](../engine/src/systems/job_system.h) | Multi-threaded worker pool for parallel archetype chunk execution |
| `y_script` branch (`engine/plugins/yscript/`) | Early plugin-based typed interpreter prototype (`.yscript` files with `Vector2/3/4` & `Array`); candidate backend for the reserved `Script` slot later |

## Core Design

### Archetype ECS + Bitset/Sparse Transient Tags

Normal components live in **chunked SoA archetype tables** (default 16 KiB chunks allocated from the world's `ALLOCATOR`/`YHEAP`), indexed by a generational `ENTITY_HANDLE` (`{ u32 index; u32 generation; }`). Every archetype stores its component signature, an edge cache for O(1) add/remove transitions, and packed parallel arrays per component type.

- **Structural edits have three forms:** `yworld_add` acts at once, or when the outermost query ends if one runs; `yworld_add_now` refuses to run in a query; `yworld_cmd_add` always waits for `yworld_flush`. The same for `spawn`, `despawn` and `remove`. What waits is applied in the order of the calls.
- **Component types are registered in each world** and identified by the `yname` of their name. A `COMPONENT_ID` is only valid in its world and must not be saved. After reloading `game_lib`, its types are registered again in each world, which replaces their functions and tables. If a struct has other fields then, the components of all entities are converted by the fields' names.
- **High-churn tag flag (`COMP_FLAG_SPARSE_TAG`):** Transient tags (`Selected`, `Hovered`, `Dirty`, `Stunned`, `Burning`) use a per-world bitset / sparse flag instead of archetype table membership. Selecting 5,000 RTS units or marking dirty transforms flips bits in O(1) with **zero chunk copies**.

### Scene Trees, Inherited Scenes & Editor Presets

As in Godot, everything is a scene: an entity with everything below it. Scenes can be put into scenes, and the running world is a `SCENE_TREE`, which owns its `YWORLD`.

- **`Hierarchy` component:** parent, first and last child, siblings and depth. Entities without it are drawn too and cost less, such as the units of a large battle.
- **Moving:** `scene_tree_update` only visits entities whose `Transform` changed and what is below them, parents first, without recursion.
- **Children go with their parent**, however it is removed.
- **Inherited scenes instead of prefabs:** There is one kind of file, `.y_scene`. A scene can reference either another `.y_scene` or a read-only imported `.glb`/`.blend`/`.usd` sub-asset by `ASSET_ID` and store **only component overrides and added/removed children**. Re-exporting from Blender updates base geometry/rigs automatically without wiping gameplay setup.
- **Editor creation presets:** The Editor UI offers familiar one-click presets (`Empty`, `Mesh`, `Directional Light`, `Point Light`, `Camera`) that simply spawn an entity pre-populated with the matching component tuple.

### Static C Property Reflection (`YPROPERTY_DESC`)

A component that is saved or shown in the Inspector has a table of its fields, made with C macros and without code generation. How it is written is at the top of [yreflect.h](../engine/src/core/yreflect.h):

```c
YPROPERTY_STRUCT(CAMERA_COMP, CAMERA_COMP_DEFAULT,
    YPROPERTY_F32(CAMERA_COMP, fov_degrees, YPROP_ALL, .min = 1.0, .max = 179.0, .label = "Field of view"),
    YPROPERTY_BOOL(CAMERA_COMP, is_active, YPROP_ALL));
```

- **One default for the whole struct:** the `*_COMP_DEFAULT` value. New components, the reset button and what files leave out all use it.
- **Types:** `BOOL`, `I32`, `U32`, `I64`, `U64`, `F32`, `F64`, `VEC2`, `VEC3`, `VEC4`, `QUAT`, `COLOR`, `STRING`, `YNAME`, `ASSET_ID`, `ENTITY_HANDLE`, `ENUM`, `FLAGS`, `NESTED` structs, `ARRAY` and `LIST`.
- **No table** means made while the program runs: neither in files nor in the Inspector (`WorldTransform`, `Hierarchy`, and the two of `scene_sync.c`).
- **Writing** goes through `yworld_property_set`, which also tells the component type. So nobody has to set `tree->dirty`.
- **Names are identities in files.** `.old_name` finds a field, enum value or component type that was renamed.
- **One table, four consumers:** `ytext` files, the `yundo` journal, the Inspector and the network. A Zig program can fill in the same structs without the macros.

### Unified `ytext` Scene Format

`.y_scene`, `.y_material`, `.import`, and `project.yproj` share one canonical parser/writer (`core/ytext.{h,c}`): Godot-style `[section]` blocks with sorted keys, inline `{ ... }` / `[ ... ]` values, omitted defaults, UTF-8, and LF (`\n`).

```ini
!version = 1
id = "9b2a4c10-7e31-4f8a-9c12-3d4e5f607182"

[ext_resource]
1 = { id = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", path = "res://models/fox.glb" }
2 = { id = "7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f", path = "res://materials/fox_fur.y_material" }

[entity id="e101" name="PlayerFox"]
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

### 4. `ytext` Scene Serialization (`.y_scene`) & Level Arena Binding
- **Scope:** Serialize and deserialize `YWORLD` scenes via `core/ytext.{h,c}` using `[ext_resource]`, `[sub_resource]`, `[entity]`, sorted keys, and omitted defaults (zero-line diff on round-trip save). Wire loading to `LEVEL_MEMORY_MANIFEST` ([roadmap-assets.md](roadmap-assets.md)) when available so level scenes load into an exact-sized arena.
- **Files:** `engine/src/scene/scene_serialize.{h,c}`, tests in `test/src/scene/`.
- **From step 2:**
  - The file has the parent and the order of the children. `Hierarchy` itself isn't saved. `scene_tree_next` goes through a scene in the order for the file.
  - **Decide first which way quaternions turn.** `Quaternion_to_Matrice4` turns the other way than the `Matrice4_euler_*` functions, glTF, OpenXR and the panels in the world (`ui_world_panel.c`). Files will have rotations in them, so changing it later would turn everything in them. Changing it means:
    - The signs in `Quaternion_to_Matrice4` and in its copy, `local_matrix` of `scene_tree.c`, and in `Quaternion_from_direction`.
    - The two places that make up for it: `animation_pose_matrices` loses its conjugate, and `xr_eye_view` needs one.
    - The order of `Quaternion_multiply` turns around: today `a * b` turns by `a` first, afterwards by `b` first, as in glTF and Godot. That concerns `transform_rotate`, `transform_translate_rotate` (nothing calls them) and angles in `string_to_transform` (no scene has any).
    - Two tests (`render_scene_tests.c`, `scene_tree_tests.c`). Rotated boxes and characters of the testbed turn the other way. The scenes in `assets/scenes` have no rotations.
  - The sky has no component yet. The testbed sets it in the `RENDER_SCENE` itself, together with reading `.y_simple_scene`. Both can go when `.y_scene` has a sky.
  - A `MeshInstance` with a part of a model shows the whole file, because the renderer still finds models by name.
- **From step 3:**
  - Go through `yworld_component_desc(world, id)->properties`, and write those with `YPROP_SERIALIZE` that aren't `yproperty_is_default`. For a struct in a struct, the default is the one inside the outer default.
  - Look up keys with `ystruct_property_find`, `yproperty_value_find` and `yworld_component_find`: they also know old names. A file with both the old and the new name should take the new one.
  - Read a component into a copy of the default and give that to `yworld_spawn`.
  - `ENTITY_HANDLE`s need the entity's ID in the file, `ASSET_ID`s an `@ext`, and `YNAME`s their text (`yname_string`). A list only has its used items.
  - Tags have no table. Suggestion: save normal ones, but no sparse ones. A component with data but without a table isn't saved; say so once in the log if it isn't one of the engine's, because a game may have forgotten it.
  - `ytext` writes `-0.0` as `0.0`, and NaN and infinity as 0 with an error. The first is no difference for `yproperty_equals`, the others are.
- **Watch out:** Preserve unknown component blocks or fields cleanly (warn + keep) when a component from an optional plugin isn't loaded yet, so opening a scene never silently destroys data.
- **Done when:** Saving and reloading Sponza (or a test scene) produces byte-identical canonical `.y_scene` output, zero steady-state allocations, and O(1) unload via world arena destruction.

### 5. Inherited Scenes & Nested Instantiation
- **Scope:** Support `.y_scene` files referencing a base `.y_scene` or imported `.glb`/`.blend`/`.usd` sub-asset by `ASSET_ID` and storing only property overrides and added/removed children. Add runtime instantiation below any entity of a `SCENE_TREE` and revert-to-base helpers.
- **Files:** `engine/src/scene/scene_inherit.{h,c}`, tests in `test/src/scene/`.
- **Watch out:** Support multi-level inheritance (base `.glb` → `enemy.y_scene` → `boss.y_scene`) with cycle detection and stable local entity IDs so overrides survive base asset edits.
- **Done when:** Modifying a base scene propagates non-overridden fields to derived scenes and instances while preserving explicit overrides.

### 6. Shared Undo/Redo Journal (`engine/src/core/yundo.{h,c}`)
- **Scope:** Implement the arena-bounded Undo/Redo stack in `engine/core` supporting property-diff commands (via `YPROPERTY_DESC`), structural ECS commands (spawn/destroy/add/remove/reparent), and coalesced drag/edit transactions.
- **Files:** `engine/src/core/yundo.{h,c}`, `engine/src/scene/scene_undo.{h,c}`, tests in `test/src/core/` and `test/src/scene/`.
- **From step 3:** keep the property's `yname` and its value before and after, and write it with `yworld_property_set`. Don't keep `YPROPERTY_DESC` pointers: registering a type again replaces them. After a reload that converted a type, old values of it have the old layout, so convert them with a table kept by `ystruct_copy`, or forget them. A part of a struct or list is changed by writing the whole field.
- **From step 2:** removing an entity removes everything below it, so save the whole subtree before (`scene_tree_next`). `scene_tree_parent_set_before` puts a child back to its place between its siblings.
- **Watch out:** Restoring a destroyed entity must preserve its original persistent scene ID and child subtree (using serialized snapshot bytes inside the command buffer) so subsequent redo/undo steps remain valid.
- **Done when:** Multi-step edit/reparent/spawn/delete sequences undo and redo cleanly back to byte-identical `.y_scene` output with zero leaks.

### 7. Multi-World Scheduling, `job_system` Chunk Parallelism & Headless Benchmarks
- **Scope:** Add parallel chunk iteration helpers (`yworld_query_parallel`) over `job_system` and a deterministic fixed-timestep runner usable for multi-world RTS, robotics, and AI simulations.
- **Alignment:** Built on `job_system` v2's zero-alloc work-stealing Frame-Compute pool and canonical `(worker_index, seq)` command-buffer merge in [roadmap-threading.md](roadmap-threading.md) (replace today's 10 ms polling `job_system.c` before benchmarking frame-level parallelism).
- **Files:** `engine/src/scene/yworld_jobs.{h,c}`, `test/scene/benchmark.c`.
- **From the core:** extend `test/scene/benchmark.c`. A world belongs to one thread today: running queries are counted without atomics, 64 entities share a word of a sparse tag, and each thread needs a buffer of its own for changes that wait.
- **From step 2:** entities without `Hierarchy` can move in parallel chunk by chunk. Below a moved entity, different roots are independent of each other. Most of the time with everything moving goes into the `RENDER_SCENE` calls, though, which are one per entity.
- **Watch out:** Enforce read/write component access declarations per parallel system (no data races); ensure single-world/no-thread fallback compiles cleanly.
- **Done when:** Benchmark measures 100k+ entities updating transforms + movement across multiple threads and compares single-threaded vs. parallel scaling with zero steady-state heap allocations.

## Decisions

- **Archetype ECS with bitset/sparse transient tags** (owner, 2026-12-25): chunked SoA archetypes for RTS/sim throughput + `COMP_FLAG_SPARSE_TAG` so high-churn tags (`Selected`, `Dirty`, `Stunned`) never trigger table moves; Godot/Unity-style hierarchy and Editor presets sit on top.
- **Everything is a scene, as in Godot** (owner, 2026-12-25): a scene is an entity with everything below it, and a `SCENE_TREE` owns the `YWORLD` that runs. Scenes and prefabs are one kind of file, `.y_scene`, with inherited scenes instead of prefabs. The details are settled in step 4.
- **Zero-global instantiable `YWORLD`** (owner, 2026-12-25): backed by `ALLOCATOR`/`YHEAP`/`LEVEL_MEMORY_MANIFEST` for multi-world sims, headless robotics/servers, editor previews, and O(1) unload.
- **Three forms of structural edits** (owner, 2026-12-25): one easy function that waits by itself in a query, and two explicit ones, `_now` and `yworld_cmd_*`.
- **Component types registered in each world** (owner, 2026-12-25), not in a registry that worlds share.
- **Static C `YPROPERTY_DESC` reflection** (owner, 2026-12-25): macro descriptors first (zero codegen), forward-compatible with a future Zig header parser emitting the same tables.
- **Texts in components are char arrays of a fixed size** (owner, 2026-12-25), so that components stay plain data. Long texts belong in language files or assets.
- **Arrays are fixed, or have a count** (owner, 2026-12-25): a `YLIST` knows how many of its items are in use.
- **The world tells a component type that a property was written** (owner, 2026-12-25), with `COMPONENT_DESC.changed`. Scene trees set `tree->dirty` in it.
- **Unified `ytext` `[section]` + `{}`/`[]` format** (owner, 2026-12-25): Godot-style `[section]` blocks with inline `{ ... }` / `[ ... ]` literals, sorted keys, omitted defaults, UTF-8/LF, `[ext_resource]` header.
- **Shared `engine/core` Undo/Redo** (owner, 2026-12-25): usable by `editor_lib`, `-Deditor=true` game builds, and user apps.
- **C/Zig `game_lib` first + reserved `Script` slot** (owner, 2026-12-25): `YScript` (`y_script` branch), WASM, or visual scripting plug in later behind a clean vtable.
