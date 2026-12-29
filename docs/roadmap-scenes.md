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
  │     └── Network delta replication (net_replication.{h,c}, Networking Step 5)
  ├── RENDER_SCENE sync bridge (one-way push of dirty transforms/meshes/lights/cameras;
  │                             attach_gpu = false for headless simulations & servers)
  └── Logic & Script slot (C/Zig game_lib via script_native + SCRIPT_COMP / SCRIPT_BACKEND;
                           future WASM / YScript / visual graphs)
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
| [yworld.h](../engine/src/scene/yworld.h) | `YWORLD`: entities, components, sparse tags, queries, and changes that wait (atomic query depth, lazy per-worker parallel buffers). How it is used is at the top of the file |
| [yworld_jobs.h](../engine/src/scene/yworld_jobs.h) | `yworld_query_parallel` over 16 KiB SoA chunks via `job_system` v2, `YFIXED_STEPPER`, and `yworld_step_batch` for deterministic multi-world headless sims |
| [scene_tree.h](../engine/src/scene/scene_tree.h) | `SCENE_TREE`: a `YWORLD` whose entities have parents and are drawn (parallel `scene_tree_update` across flat chunks & disjoint minimal dirty root subtrees, serialized `RENDER_SCENE` sync). How it is used is at the top of the file |
| [builtin_components.h](../engine/src/scene/builtin_components.h) | The component types of every scene tree. Their property tables are in `builtin_components.c` |
| [yreflect.h](../engine/src/core/yreflect.h) | Property tables of C structs, and working with their values. How they are written is at the top of the file |
| [scene_file.h](../engine/src/scene/scene_file.h) | Loads and saves scenes as `.y_scene` files. The format and how it is used are at the top of the file |
| [scene_inherit.h](../engine/src/scene/scene_inherit.h) | Scenes that refer to other scenes or models: making one, asking what is different, and going back to the other scene's values. How it is used is at the top of the file |
| [yundo.h](../engine/src/core/yundo.h) | Undo and redo for anything, up to a limit of memory. How it is used is at the top of the file |
| [scene_undo.h](../engine/src/scene/scene_undo.h) | Undo and redo for the entities of a scene tree. How it is used is at the top of the file |
| [scene_copy.h](../engine/src/scene/scene_copy.h) | Copies of entities with everything below them, also into another tree. How it is used is at the top of the file |
| [scene_source.h](../engine/src/scene/scene_source.h) | What a tree keeps of each scene file that it read, ready to be copied, and which entity comes from where. Only for `scene_*.c` |
| [scene_surroundings.h](../engine/src/scene/scene_surroundings.h) | The light and sky of another scene around one that has none, while it is open by itself |
| [scene_sync.h](../engine/src/scene/scene_sync.h) | How a scene tree is shown in a `RENDER_SCENE`. Only for `scene_tree.c` |
| [yecs.h](../engine/src/scene/yecs.h) | How a world stores them. Only for the files in `engine/src/scene` and their tests |
| [render_scene.h](../engine/src/renderer/render_scene.h) | Flat render list with opaque generational handles (`RENDER_INSTANCE_HANDLE`, `RENDER_LIGHT_HANDLE`, `RENDER_SKYBOX_HANDLE`) and `attach_gpu = false` headless support |
| [scene_physics.h](../engine/src/scene/scene_physics.h) | Makes `RigidBody`, `Collider`, `TriggerArea` and `CharacterController` come to life, beside a scene tree ([physics-history.md](physics-history.md)) |
| [scene_audio.h](../engine/src/scene/scene_audio.h) | Makes `AudioSource` and `AudioListener` heard, beside a scene tree ([audio-history.md](audio-history.md)) |
| [scene_animation.h](../engine/src/scene/scene_animation.h) | Runs `Animator`, `JointAttachment` and `TimelinePlayer` beside a scene tree ([animation-history.md](animation-history.md)) |
| [script_components.h](../engine/src/scripting/script_components.h), [yscript_backend.h](../engine/src/scripting/yscript_backend.h), [script_native.h](../engine/src/scripting/script_native.h), [ywmaa.h](../engine/src/ywmaa.h) | `Script` component (`SCRIPT_COMP`), pluggable `SCRIPT_BACKEND` ABI, native C/Zig `game_lib` backend, and C umbrella header ([scripting-history.md](scripting-history.md)) |
| [sky_loader.h](../engine/src/resources/loaders/sky_loader.h) | Skies as assets: `.y_sky` files. The `Sky` component refers to one |
| `engine/src/math/transform.{h,c}` | Position/rotation/scale local transforms and parent pointer math |
| [pool_allocator.h](../engine/src/memory/pool_allocator.h) | Paged fixed-size storage with 32-bit generational `POOL_HANDLE`s and bitmask iteration |
| [yheap.h](../engine/src/memory/yheap.h) | Independent named TLSF heaps (fixed/multi-bank/growable) plugging into containers via `allocator_yheap()` |
| [job_system.h](../engine/src/systems/job_system.h) | Multi-threaded worker pool for parallel archetype chunk execution |
| `y_script` branch (`engine/plugins/yscript/`) | Early plugin-based typed interpreter prototype (`.yscript` files with `Vector2/3/4` & `Array`); planned to port onto `SCRIPT_BACKEND` in [roadmap-scripting.md](roadmap-scripting.md) Step 5 |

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
- **Inherited scenes instead of prefabs:** There is one kind of file, `.y_scene`. A scene can refer to other scenes and to models by `ASSET_ID`, as its first entity or anywhere below it, and has **only what is different**: changed fields, removed components, and added, removed and moved entities. So a model that is exported again, or a changed enemy, reaches every level, and the level's own changes stay.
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
3 = { id = "2d3e4f50-6172-4839-a4b5-c6d7e8f90a1b", path = "res://scenes/guard.y_scene" }

[entity id="e101" name="PlayerFox"]
MeshInstance = { mesh = @ext(1), material_override = @ext(2) }
Transform = { position = [0.0, 1.0, 0.0] }

[entity id="e102" name="HeadLight" parent="e101"]
PointLight = { color = [1.0, 0.9, 0.7, 1.0], range = 12.0 }
Transform = { position = [0.0, 1.5, 0.4] }

[entity id="e103" name="Guard" parent="e101" instance=@ext(3)]
Transform = { position = [4.0, 0.0, 0.0] }

[entity id="e103/2"]
PointLight = { range = 20.0 }
```

`e103` is another scene, and `e103/2` is the entity `2` in it, of which only the range is different. The whole format is at the top of [scene_file.h](../engine/src/scene/scene_file.h).

### Shared Undo/Redo Journal

Two layers, so that the editor, `-Deditor=true` game builds and other apps use the same thing:

- **[yundo.h](../engine/src/core/yundo.h)** is the journal: groups of steps, a limit of memory, and whether everything is saved. It knows nothing about scenes. An app registers its own step types, and one journal can hold several kinds, so that Ctrl+Z goes through all of them in the order in which things were done.
- **[scene_undo.h](../engine/src/scene/scene_undo.h)** has the step types for scene trees: properties, components, parents, spawned and removed entities, and going back to the other scene's values. Its functions change something and note how to take it back. For code that writes to components itself there is `scene_undo_watch`.

One group is one Ctrl+Z. It begins with `edit_started` and ends with `edit_committed` of the UI, or is cancelled with Escape.

### Game Logic & Pluggable Scripting

- **Implemented ([scripting-history.md](scripting-history.md), Steps 1–2):** `YSCRIPT_RUNTIME`, `SCRIPT_BACKEND` plugin vtable, handle-based `yhost_*` API, reflected `Script` component (`SCRIPT_COMP` + `SCRIPT_WORLD_RUNNER`), native C/Zig `game_lib` backend (`script_native.{h,c}`), `ywmaa.h` umbrella header, and Zig SDK (`@import("ywmaa")`).
- **Planned next ([roadmap-scripting.md](roadmap-scripting.md)):** WebAssembly (WAMR / browser WebAssembly), capability-sandboxed mods, optional **YScript** (ported from the `y_script` branch), and bi-directional visual scripting.

## Steps

The first steps are finished: [scenes-history.md](scenes-history.md). What is built on them is in [roadmap-editor.md](roadmap-editor.md) and [roadmap-assets.md](roadmap-assets.md).

No step is left. The last one was [the fair](scenes-history.md#the-fair-2026-12-28), a walk past all [example scenes](scenes-history.md#example-scenes-2026-12-28).

**A new feature that can be seen or heard comes with its example scene** in `assets/scenes/examples/`: its origin is on the floor in the middle, it is a few meters wide, and it has no camera and no sun of its own, but `Surroundings`. **It also gets a stand with a sign in `assets/scenes/fair.y_scene`:** the example as a scene in a scene, 0.1 m above the floor, below the entity of its room. What can be walked into has a Collider. A test loads all scenes. Test scenes are in `assets/scenes/tests/`; the picture tests and all measured speeds depend on them.

### What the scenes couldn't do without code

Found while making the examples and the fair. What the editor lacks is in the [editor's backlog](roadmap-editor.md#later--backlog).

- **Things that move by themselves,** such as lifts, doors and turning discs. `Mover` in `testbed_lib` does it for the course. It stays there for now (owner, 2026-12-28).
- **A physics scene that waits.** `AreaSwitch` doesn't stop bodies, so in the fair the dominoes have fallen before anybody comes. The bodies below an entity that is off could sleep, if a scene asks for it, or something could be put back to how it was.
- **Light that fades.** `AreaSwitch` is on or off, so it gets dark in one frame at the entrance of the night room, and an effect begins at once. A time for fading would need values between two states: the brightness of a sky, the color of lights, the strength of an effect.
- **Lights that stop at walls.** Only the sun has shadows. A lamp also lights up what is behind a wall, so lamps have to be farther from the next room than their range.
- **A roof that keeps out the light of the sky.** It shines through everything. That's why the night room has a darker sky, and why a dark house beside a bright street isn't possible yet.
- **Texts in the player's language.** A `Text` says the same in every language.
- **One material with other values for each entity.** The ten balls of `metal_roughness` need ten material files that differ in one number.
- **Repeating a texture** on something large, without a shader or a model of its own.

## Decisions

- **Signs are a component `Text` of the engine** (owner, 2026-12-28), made of distance fields, instead of UI panels or pictures. The first version has one font for each text and line breaks, and no joined letters.
- **`AreaSwitch` is a component of the engine, `Mover` isn't yet** (owner, 2026-12-28). Off means not drawn, no light, no effect and no animation, while physics goes on. In the editor everything can be seen; only effects over the whole picture wait for the editor's camera, because several at once would cover the scene.
- **Changes to another scene are `[entity]` sections with the way to the entity as ID** (owner, 2026-12-25), such as `e5/2`: the same form as everything else in the file, one place per entity in a diff, and it works over several levels. By ID and not by name, so that renaming an entity doesn't lose the changes.
- **A changed value stays until it is reverted** (owner, 2026-12-25), also when the other scene gets the same value later.
- **The sky is an asset of its own** (owner, 2026-12-25): one text file names its six pictures, and scenes refer to it by ID, instead of listing six pictures in every scene.
- **Quaternions turn as in glTF, OpenXR and Godot** (owner, 2026-12-25): counterclockwise when the axis points at the viewer, and `Quaternion_multiply(a, b)` turns by `b` first. Decided before scene files have rotations in them.
- **Archetype ECS with bitset/sparse transient tags** (owner, 2026-12-25): chunked SoA archetypes for RTS/sim throughput + `COMP_FLAG_SPARSE_TAG` so high-churn tags (`Selected`, `Dirty`, `Stunned`) never trigger table moves; Godot/Unity-style hierarchy and Editor presets sit on top.
- **Everything is a scene, as in Godot** (owner, 2026-12-25): a scene is an entity with everything below it, and a `SCENE_TREE` owns the `YWORLD` that runs. Scenes and prefabs are one kind of file, `.y_scene`, with inherited scenes instead of prefabs.
- **Zero-global instantiable `YWORLD`** (owner, 2026-12-25): backed by `ALLOCATOR`/`YHEAP`/`LEVEL_MEMORY_MANIFEST` for multi-world sims, headless robotics/servers, editor previews, and O(1) unload.
- **Three forms of structural edits** (owner, 2026-12-25): one easy function that waits by itself in a query, and two explicit ones, `_now` and `yworld_cmd_*`.
- **Component types registered in each world** (owner, 2026-12-25), not in a registry that worlds share.
- **Static C `YPROPERTY_DESC` reflection** (owner, 2026-12-25): macro descriptors first (zero codegen), forward-compatible with a future Zig header parser emitting the same tables.
- **Texts in components are char arrays of a fixed size** (owner, 2026-12-25), so that components stay plain data. Long texts belong in language files or assets.
- **Arrays are fixed, or have a count** (owner, 2026-12-25): a `YLIST` knows how many of its items are in use.
- **The world tells a component type that a property was written** (owner, 2026-12-25), with `COMPONENT_DESC.changed`. Scene trees set `tree->dirty` in it.
- **Unified `ytext` `[section]` + `{}`/`[]` format** (owner, 2026-12-25): Godot-style `[section]` blocks with inline `{ ... }` / `[ ... ]` literals, sorted keys, omitted defaults, UTF-8/LF, `[ext_resource]` header.
- **Shared `engine/core` Undo/Redo** (owner, 2026-12-25): usable by `editor_lib`, `-Deditor=true` game builds, and user apps.
- **Undo with functions that change, and with watching** (owner, 2026-12-26): `scene_undo_property_set` and the others change something and note it. Code that writes to components itself calls `scene_undo_watch` first, and the journal compares.
- **Undo keeps values as bytes** (owner, 2026-12-26), not as the text of a scene file: exact, small, and without going through the parser. After a reload they are converted by the fields' names, like the components.
- **C/Zig `game_lib` first + reserved `Script` slot** (owner, 2026-12-25): `YScript` (`y_script` branch), WASM, or visual scripting plug in later behind a clean vtable.
