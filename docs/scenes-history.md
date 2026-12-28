# Scenes History

Finished steps of the [scenes roadmap](roadmap-scenes.md), what was learned, and why some things are as they are.

## Step 1: entities, components and queries (2026-12-25)

A `YWORLD` ([yworld.h](../engine/src/scene/yworld.h)) has entities, and an entity consists of components. How it is used is at the top of that file. [yecs.h](../engine/src/scene/yecs.h) is how a world stores them, for the files in that folder only.

**Memory**
- Everything comes from the world's `ALLOCATOR`, so a world can live in a `YHEAP`, an arena or the engine's heap. Several exist at once and share nothing. A world takes 22 KiB, and 50 KiB with its first entity.
- `yworld_destroy` calls `drop` for all components and gives every block back. In a heap or arena of its own, a world without `drop` functions can also just be forgotten with it.
- Chunks have 16 KiB. Each array in them starts at a multiple of 64 bytes, on 32-bit systems too. An entity that is too big for that gets chunks of its own size.
- Empty chunks and the blocks for waiting changes are kept, so a world that runs steadily allocates nothing. `yworld_trim` gives the chunks back.

**Entities**
- A handle has an index and a generation. When an entity is removed, its slot's generation goes up, and old handles do nothing from then on. After 4 billion entities a slot isn't used again, because old handles could match.
- Entities with the same components have no gaps between them: the last one moves to where one is removed. So their order changes, but the same way in every run.

**Sparse tags** (`COMP_FLAG_SPARSE_TAG`) are one bit per entity.
- The bits have room for all entities from the start, so setting one never allocates, moves nothing, and is allowed in a query.
- A query with such a tag goes through its bits and not through the chunks. The entities it gives are in groups, as many as are next to each other, so the loop looks the same as without tags. Groups are small if the tagged entities are far apart.

**Changes** have three forms (owner): `yworld_add` acts at once, or when the outermost query ends; `yworld_add_now` is an error in a query; `yworld_cmd_add` waits for `yworld_flush`. The same for spawning, despawning and removing.
- An entity that is spawned in a query has its handle at once, for storing it or adding more, but isn't alive yet.
- A change to an entity that isn't alive yet waits where its spawn waits, so it always comes after it.
- A waiting change whose entity is gone is skipped and counted, and its value is dropped.
- `init` and `drop` can change the world too. Those changes come afterwards.
- A loop that is left with `break` needs `yquery_end`. If it is missing, `yworld_flush` says so.

**Component types** are registered in each world (owner) and known by the `yname` of their name, which files can use later. Their `COMPONENT_ID` depends on the order and isn't for saving. Registering a name again replaces `init` and `drop`, for a reloaded library. Another size is refused while entities have the component; converting them needs the reflection of step 3.

**Limits:** 255 component types per world, tags included; 65,535 combinations of them; 1 MiB per component; alignment up to 64. A world belongs to one thread at a time until step 7. A handle used in the wrong world isn't noticed.

### Numbers

`zig build scene-benchmark`: 100,000 entities with position, velocity and health, one thread, Ryzen 7 5800H.

| | Time | Per entity |
|---|---|---|
| spawn with 3 components | 7.446 ms | 74.5 ns |
| the same with yworld_cmd_spawn and a flush | 10.964 ms | 109.6 ns |
| iterate: position += velocity * dt | 0.113 ms | 1.1 ns |
| the same, without 5% that have a sparse tag | 0.323 ms | 3.2 ns |
| yworld_get in random order | 1.653 ms | 16.5 ns |
| add a component | 6.861 ms | 68.6 ns |
| remove a component | 5.990 ms | 59.9 ns |
| add in a query | 8.199 ms | 82.0 ns |
| remove in a query | 6.486 ms | 64.9 ns |
| set a sparse tag | 1.483 ms | 14.8 ns |
| remove a sparse tag | 0.814 ms | 8.1 ns |
| find 5,000 with a sparse tag | 0.122 ms | 24.3 ns |
| despawn in random order | 7.267 ms | 72.7 ns |

- After the first round, the benchmark allocates nothing. The heap had 21.6 MiB at most, most of it for 100,000 waiting spawns and the chunks kept for later.
- Adding components one by one moves the entity each time, so spawn it with all of them.

### Checked

- 14 tests in [yworld_tests.c](../test/src/scene/yworld_tests.c): 400 rounds of random changes against a simple copy of the world, the same in two worlds; every single allocation failing once; a locked heap in steady use. `zig build test-scene` runs them without the engine, also as a 32-bit program and with the heap's checks (`YMEMORY_DEBUG=1`), and is part of `zig build test`.
- 11 errors put into the code on purpose. The tests found 9, and all 11 after two more cases were added.
- Builds for Windows, Android and the web, and the picture tests.
- **Not tried:** running a world in a browser, on a phone or on Windows.

**Fixed on the way:** `zig build test` could fail in "scratch arena", because the memory tests counted blocks from four threads without atomics.

## Step 2: scene trees, transforms and drawing (2026-12-25)

A `SCENE_TREE` ([scene_tree.h](../engine/src/scene/scene_tree.h)) owns a `YWORLD` whose entities can have parents, and shows it in a `RENDER_SCENE`. A scene is an entity with everything below it (owner), as in Godot. How it is used is at the top of that file, and the components are in [builtin_components.h](../engine/src/scene/builtin_components.h). The testbed's scenes are drawn this way now ([game_world.c](../testbed_lib/src/game_world.c)).

**Parents and children**
- `scene_tree_parent_set` puts an entity and everything below it under another one. It keeps its `Transform`, which is relative to the new parent from then on. An entity can't get below itself.
- Children are removed with their parent, in all three forms of `yworld_despawn` and in queries. The `drop` of `Hierarchy` queues them, so there is no recursion, however deep a tree is. Only if the `Hierarchy` component itself is removed, the children become roots.
- An entity without `Transform` isn't drawn. Its children are placed as if they were its parent's, so it can be used as a folder.
- Entities outside the tree need no `Hierarchy` and cost less.

**What changed** is noticed by itself: new entities, `yworld_add` with another value, removed components, other parents. Only after writing through a pointer, the entity needs the tag `tree->dirty` (`yquery_tag_add` sets it for a query's whole group). For this, `drop` and `init` now know in [yworld_internal.h](../engine/src/scene/yworld_internal.h) which entity they are called for. The public functions stay as they were.

**Drawing** goes one way, from the tree to the `RENDER_SCENE`.
- The handles are in two components of their own ("RenderMeshInstance", "RenderPointLight"), whose `drop` gives them back. So nothing stays behind when an entity, a component or the whole tree is removed.
- What didn't change makes no calls. Without a `RENDER_SCENE`, or with one without a GPU, there are none at all.
- There is one sun and one active camera. If there are several, the first one stays until it is gone.
- A mesh that can't be loaded is reported once, and tried again when the entity gets another one.
- Cameras now have a field of view and clip distances of their own (`camera_lens_set`). They were fixed before.

**Limits:** the `RENDER_SCENE` still has room for 4,096 meshes and 256 point lights. A part of a model shows the whole file. The sky isn't an entity yet. Animations are played on the instance (`scene_tree_render_instance_get`).

### How to move children after their parents

The chunks have no order by depth, and removing entities changes their order. So three ways were measured with 100,000 entities. The times are in ms:

| | | Lists of what moves | Going through all chunks once per depth | A sorted order that is kept |
|---|---|---|---|---|
| Groups of 10 on 3 levels | all move | 4.37 | 2.73 | 2.91 |
| | 1% move | 0.24 | 0.56 | 0.58 |
| | none move | 0.006 | 0.38 | 0.41 |
| The same with random parents | all move | 9.39 | 4.58 | 8.85 |
| | 1% move | 0.30 | 1.16 | 1.29 |
| | none move | 0.006 | 0.94 | 0.92 |
| 1,000 chains of 100 | all move | 5.69 | 13.3 | 3.70 |
| | 1% move | 1.99 | 13.7 | 2.72 |
| | none move | 0.006 | 12.2 | 0.90 |

It uses the lists: the entities that changed are sorted by depth, and what is below them is added while moving. In most games most things stand still, which costs nothing this way, and deep trees don't make it slow. When everything moves, about 1 ms goes into collecting the entities. Two attempts to save that gained nothing: not visiting the children if everything changed, and collecting by chunks.

### Numbers

`zig build scene-benchmark`: `scene_tree_update` with 100,000 entities, one thread, Ryzen 7 5800H. "With calls" has a `RENDER_SCENE` that only counts them, so it is the cost of the tree without the renderer's.

| | all move | 1% move | none move | first update |
|---|---|---|---|---|
| No parents, nothing drawn | 1.367 ms | 0.057 ms | 0.007 ms | 1.624 ms |
| No parents, with calls | 4.006 ms | 0.314 ms | 0.012 ms | 32.274 ms |
| Groups of 10 on 3 levels, nothing drawn | 4.918 ms | 0.293 ms | 0.007 ms | 5.581 ms |
| Groups of 10 on 3 levels, with calls | 7.969 ms | 0.698 ms | 0.012 ms | 35.374 ms |

- Giving an entity a parent takes 115 ns.
- After the first round nothing is allocated, and with nothing moving there are no calls.
- The testbed's frames take as long as before: 2.67 to 2.72 instead of 2.67 to 2.69 ms (p50) for Sponza with 253 moving lights and a moving box, and 2.31 to 2.34 instead of 2.29 to 2.30 ms for 4,000 boxes. Two runs each, RTX 3070 laptop.

### Checked

- 15 more tests, all in `zig build test-scene` too (64-bit and 32-bit, with and without `YMEMORY_DEBUG=1`): random trees against a simple copy, removing and moving entities in queries, every single allocation failing once, a tree without a GPU, and handles against a `RENDER_SCENE` that counts them ([engine_mock.c](../test/scene/engine_mock.c)).
- 12 errors put into the code on purpose. The tests found 10. The other two don't change what it does, and one of them made the code simpler.
- The picture tests in all modes, with boxes and the sun as entities. Compared with the pictures from before, at most 0.0007% of the colour values differ, by 8 of 255 at most, because the sun's direction is a rotation now.
- `--stress-swap=2` and `--stress-rebuild=2` with Sponza, and the swap also with characters and boxes in a Debug build with validation. Loading and unloading 25 times, with the same memory each time.
- Builds for Windows, Android and the web.
- **Not tried:** running it on Windows, on a phone, in a browser or on a headset. A `Camera` entity in the testbed, which moves its camera itself.

**Found on the way:** the program can crash if Sponza is unloaded and loaded again and again while its textures load. It did so before this step too, see the known bugs in [roadmap-renderer.md](roadmap-renderer.md#known-bugs).

## Step 3: properties of components (2026-12-25)

A component type can have a table of its fields ([yreflect.h](../engine/src/core/yreflect.h)): names, types, defaults, limits for the Inspector, and what they are for. How it is used is at the top of that file. It is in `core` and knows nothing of worlds, so it works for any struct. The tables of the engine's components are in [builtin_components.c](../engine/src/scene/builtin_components.c).

**Tables**
- **One default for the whole struct** instead of one per field, which the plan had. It is the same `*_COMP_DEFAULT` value that programs use, and a property's default is where the property is in it. The four `init` functions that wrote defaults are gone: the world copies the default itself.
- A field whose C type doesn't fit its line doesn't compile (`_Generic`). What the compiler can't see is checked when the type is registered.
- `WorldTransform`, `Hierarchy` and the two types of `scene_sync.c` have no table: they are made while the program runs.
- `COMPONENT_DESC_OF(TYPE)` without more fields had a warning with `-Wpedantic` in libraries without `-Wno-gnu`. That is fixed too.

**Names** are what files will know a field by.
- They are the names of the C fields. The point light's `constant`, `linear` and `quadratic` became `falloff_constant`, `falloff_linear` and `falloff_quadratic`, because alone they say nothing.
- Renaming keeps the old one: `.old_name` of a field, an enum value or a component type.

**Values** are compared by what they mean. Padding, unused items, what is behind the end of a text and fields that aren't in the table don't count. 0 equals -0, NaN equals NaN, and all handles without a generation are the same: no entity.
- Texts are char arrays of a fixed size (owner), so components stay plain data. A text that is too long is cut, but not in the middle of a character.
- Arrays are fixed, or a `YLIST` with a count (owner). The count is in the same field as the items, so that copying the field can't forget it.

**Writing** goes through `yworld_property_set` and `yworld_property_reset`. They write at once, also in queries, and then call the type's `changed` (owner), where scene trees set `tree->dirty`. An equal value does nothing. They take the property's name and not a pointer to its line, which could be of a table that is gone.

**Reloading a library**
- A world keeps a copy of each table in one block, with everything it points to. So nothing points into the old library, except the functions, which registering replaces.
- If the struct is another one, registering converts the components of all entities, and the values of changes that wait. Fields are found by name, numbers become other kinds of numbers as near as possible, enum values are found by name, and everything else starts with its default. The log says what couldn't be kept.
- Entities keep their handles and their order. Without memory for it, everything stays as it was.
- Fields that aren't in the table start with their default too, but only if something has to be converted.
- **Refused:** types with a `drop` while something has them, because what they own isn't in the table; and converting while a query runs.

### Numbers

`zig build scene-benchmark`, the old and the new program in turns on one core, 12 runs each: no median is slower by more than 1%, which is less than runs differ. Spawning takes 7.47 instead of 7.56 ms, waiting spawns 10.9 instead of 11.5 ms, adding a component 7.32 instead of 7.35 ms. Comparing only the fastest runs, adding and removing components is 2 to 3% slower. Scene trees (4 runs) take the same time, and less if nothing moves. At first spawning was 3 to 4% slower, because writing defaults had become part of the function that adds values. It is a function of its own now.

### Checked

- 15 more tests: every type, wrong tables, copied tables, converting with every single allocation failing once, several worlds. All run in `zig build test-scene` (64-bit and 32-bit, with and without `YMEMORY_DEBUG=1`), 44 of 44 there. 12 of them run in `zig build test` too: 427 passed, 1 skipped.
- A library ([reload_library.c](../test/scene/reload_library.c)) that is loaded, unloaded and loaded in another version while 3,000 entities have its component, with renamed, added and changed fields. After each registration it is unloaded, so a pointer left behind crashes. The 32-bit program can't load libraries and has both versions in it.
- The library is built with `-Wall -Wextra -Wpedantic -Werror`. The macros also have no warnings for Windows, 64-bit ARM and WebAssembly.
- 36 errors put into the code on purpose. The tests found 27, and all 36 after more cases were added.
- The picture tests are all the same (Vulkan, its two older ways of drawing, WebGPU and VR). Linux, Windows, Android and web build.
- **Not tried:** reloading the testbed's library by hand, which has no component types of its own, and running it on Windows, on a phone or in a browser.

## Step 7: thread-safe `YWORLD`, `yworld_query_parallel` & parallel `scene_tree_update` (2026-12-25)

Completed alongside Step 1 of [roadmap-threading.md](roadmap-threading.md) ([threading-history.md](threading-history.md)).

- **Thread-safe `YWORLD` ([yworld.c](../engine/src/scene/yworld.c), [yecs.h](../engine/src/scene/yecs.h)):**
  - Atomic `query_depth` and `parallel_depth` (`-DYMEMORY_NO_THREADS` / `YPLATFORM_NONE` safe).
  - Lazily allocated `YWORLD_PARALLEL_STATE` (zero overhead for single-threaded worlds, 4-byte inline `alloc_lock` spinlock for cold-path block growth only — no heap-allocated `YMUTEX`, so arena-rewind worlds stay leak-free).
  - 32 cache-line-aligned worker slots (`0` = launcher, `1..16` = Frame-Compute workers, `17..31` = atomically claimed auxiliary slots for stealing external threads) holding per-worker `after_query`, `after_flush`, and compact 16-byte staged `WORKER_TAG_OP`s.
  - Canonical `(chunk_index, local_seq)` barrier merge with `ECS_PLACEHOLDER_BIT` (`0x80000000U`) deferred placeholder handle resolution, producing bit-identical handles, archetype layouts, component bytes, sparse-tag bitsets, and `YWORLD_STATS` between 1 thread and N threads.
- **Parallel queries & multi-world simulation ([yworld_jobs.h](../engine/src/scene/yworld_jobs.h), [yworld_jobs.c](../engine/src/scene/yworld_jobs.c)):**
  - `yworld_query_parallel` over 16 KiB SoA chunks via `job_system` v2's `job_parallel_for`, with optional `reads[]`/`writes[]` access enforcement, smart popcount sparse-vs-dense sparse-tag dispatch, nested read-only inline fallback, and inline single-threaded fallback through the exact same canonical staging path.
  - `YFIXED_STEPPER` (`init`, `advance`, `alpha` with spiral-of-death substep clamping) and `yworld_step_batch` for deterministic headless RTS/AI/robotics multi-world simulations.
- **Parallel `scene_tree_update` ([scene_tree.c](../engine/src/scene/scene_tree.c)):**
  - Hierarchy-free dirty entities update in parallel chunks via `yworld_query_parallel`.
  - Hierarchy entities update across pairwise-disjoint minimal dirty root subtrees using iterative O(1)-stack parent-before-child DFS (staging descendant `dirty` marks per worker only when `render_scene` or `camera` is attached). `scene_sync_update` remains serialized on the caller thread.

### Numbers

`zig build scene-benchmark` (100,000 entities, median of 31 rounds, 1 thread vs. 8 Frame-Compute workers + caller thread):

| Case | 1 thread | 8 workers | Speedup | Checksum | Steady allocs |
|---|---:|---:|---:|---|---:|
| `yworld_query_parallel`: `position += velocity * dt` | 0.041 ms | 0.037 ms | 1.09x | `MATCH` | 0 |
| `yworld_query_parallel`: without 5% sparse tag | 0.284 ms | 0.076 ms | 3.76x | `MATCH` | 0 |
| `yworld_query_parallel`: move + sparse tags + `yworld_cmd_*` + flush | 0.180 ms | 0.076 ms | 2.36x | `MATCH` | 1 *(cold-path worker block)* |
| `scene_tree_update`: no parents, all move (headless) | 1.253 ms | 0.130 ms | 9.66x | `MATCH` | 0 |
| `scene_tree_update`: groups of 10, all move (headless) | 4.182 ms | 0.421 ms | 9.93x | `MATCH` | 0 |

### Checked

- 7 new tests in [yworld_jobs_tests.c](../test/src/scene/yworld_jobs_tests.c) + `parallel_sync_parity` in [scene_sync_tests.c](../test/scene/scene_sync_tests.c), including 1-vs-2-vs-4 bit-exact checksums, zero steady-state allocations under `memory_system_lock(true)` + `yheap_lock` + `ymemory_checkpoint_end`, 8-world `yworld_step_batch` + 3 concurrent external threads, access/safety/placeholder guards, parallel `scene_tree_update`, fixed stepper, and single-threaded / `-DYMEMORY_NO_THREADS` fallback.
- `zig build test-scene`: **52/52 passed** across 64-bit, `-DYMEMORY_NO_THREADS`, and 32-bit x86 musl (`ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`).
- ThreadSanitizer (`-fsanitize=thread -O1 -g -Wall -Wpedantic -Werror`): **52/52 passed, 0 warnings, 0 data races**.
- `zig build test` (Debug & ReleaseFast): **443 passed, 0 failed, 1 skipped**.
- Builds for Linux, Windows, Web (`wasm32-emscripten`), and Android (`aarch64-linux-android`).

## Before step 4: which way quaternions turn (2026-12-25)

`Quaternion_to_Matrice4` turned the other way than the `Matrice4_euler_*` functions, glTF, OpenXR and the panels in the world. It is the same everywhere now (owner), because files with rotations would have fixed it for good.

- `Quaternion_to_Matrice4`, its copy in `scene_tree.c` (`local_matrix`) and `Quaternion_from_direction` have other signs. The conjugate in `animation_pose_matrices` is gone, and `xr_eye_view` has one, because it needs the inverse.
- `Quaternion_multiply(a, b)` turns by `b` first. Matrices are the other way round: `Matrice4_multiply(first, second)`. `transform_rotate` still turns around the parent's axes, after the rotation that is there.
- A box or character with a rotation set by hand turns the other way than before. Cameras, the sun, animations and VR look the same.
- **Fixed on the way:** `string_to_transform` left the scale at 0 for a transform with angles.

**Checked:** a test compares quaternions with the `Matrice4_euler_*` functions, also multiplied, in `transform_rotate` and read from text. All tests pass, and the picture tests show the same in all five modes. **Not tried:** a headset.

## Step 4: scenes as files (2026-12-25)

[scene_file.h](../engine/src/scene/scene_file.h) loads and saves an entity with everything below it as a `.y_scene` file. The format is at the top of that file. The testbed's three scenes are `.y_scene` files now.

**Small diffs in source control**
- Saving a scene that nobody changed gives the same bytes. The file isn't touched then.
- Entities have an ID of up to 8 hexadecimal digits. New ones are random, so two people who add something don't get the same one. IDs that somebody writes by hand can be any text, and become numbers when the scene is saved.
- Assets keep their number in `[ext_resource]`, and new ones get the next. Unused ones go. If the asset was moved, its path is updated.
- Only what isn't at its default is written.

**Nothing is lost by opening a scene**
- Components, fields and values that aren't understood stay with the entity as text, and are saved again. So do attributes of `[entity]`, sections and values of the file. The log tells about each kind once.
- The assets and entities they refer to get the right numbers and IDs, also when the entity is saved in another scene.
- If a field gets a new value, that one counts. If the component is removed, its unknown fields go too.
- **Not kept:** unknown fields of structs in an array or list, and what is too long for a text or list. The log says so.

**Mistakes in a file**, such as those of a merge, don't lose entities: one with a wrong parent goes below the scene's first one, and one with the ID of another gets a new one.

**The same scene several times in another one:** the entities get other IDs in the outer file, made of their own ID and a number that each copy has. Removing one copy doesn't change the others. Until step 5 the outer file has all of their content.

**Not saved:** sparse tags, entities outside of the scene that something refers to, and components with data but without properties. The log tells about the last two.

**Memory:** what is kept is in the world's memory. A level in its own `YHEAP` goes with `yheap_destroy` alone. Running a loaded scene allocates nothing.

### Numbers

`zig build scene-benchmark`: 100,000 entities with name, `Transform` and mesh, in groups of 10, as 13.7 MiB of text. Writing takes 500 ms, reading 303 ms, so 5.0 and 3.0 µs per entity. The computer had other work at the time.

### Checked

- 11 tests in [scene_file_tests.c](../test/src/scene/scene_file_tests.c) and [scene_sync_tests.c](../test/scene/scene_sync_tests.c), also as a 32-bit program and with the heap's checks: every property type, unknown data, broken files, every single allocation of the world failing once, and the testbed's scenes byte for byte.
- 35 errors put into the code on purpose. The tests find 32. The other three change nothing that can be seen.
- The picture tests show the same as before with the new files. Builds for Windows, the web and Android.
- **Found by a test:** IDs of copies depended on how many there were. That is why each has a number.
- **Not tried:** loading or saving on Windows, on a phone or in a browser.

## The sky (2026-12-25)

A sky is an asset of its own: a `.y_sky` file ([sky_loader.h](../engine/src/resources/loaders/sky_loader.h)) names its six pictures, and the `Sky` component refers to it by ID. The testbed's scenes have one each.

- The pictures can have any names. Before, they had to end with `_r`, `_l`, `_u`, `_d`, `_f` and `_b`. Only the Android build still knows the testbed's sky by its names, to leave it uncompressed (`addCompressedTextures` in `build.zig`).
- If a tree has several skies, one is shown until it is gone. With two trees in one `RENDER_SCENE`, the last sky that was set is shown, and stays when the other tree goes.
- A sky that can't be loaded is tried once, and again when the component gets another one. If its file is repaired while the program runs, that isn't noticed.
- `simple_scene.c`, `simple_scene_loader.c` and `render_scene_load_from_resource` are gone. Nothing used them.

**Checked:** 62 pictures on Vulkan are the same as before, byte for byte, and all picture tests pass. Another kind of sky, such as a gradient for a stylized look, can become a field of the same file later.

## Step 5: scenes in scenes (2026-12-26)

A `.y_scene` file can refer to other scenes and to models, and has only what is different ([scene_inherit.h](../engine/src/scene/scene_inherit.h)). Before, a scene in another one was saved with everything in it. The form in the file is at the top of [scene_file.h](../engine/src/scene/scene_file.h).

**What a file can say about another scene:** other values of single fields, components that were added or removed, entities that were added, removed or moved, and the order of children. Over any number of levels: the level changes the boss, which is an enemy with changes. The first entity of a file can be another scene too, which makes it an inherited one (`scene_inherit`).

**How others do it**, as far as their documentation and forums say:
- **Godot** saves the nodes that differ, found by name and path. Since 4.6 nodes also have IDs, for when a name changed. A value that the other scene has too isn't saved, so it follows that scene from then on.
- **Unity** has a list of changes in the instance, by ID. They stay until they are reverted.
- **Unreal** has Blueprints whose children change the values of inherited components, but can't remove them, and property overrides for level instances. None of it is readable text.
- **Bevy** 0.19 describes a scene as changes to another one in code (`bsn!`). It doesn't load or save such files yet.

Here, entities are found by ID and way (`e5/2`), and changes stay until they are reverted (both decided by the owner).

**How it works**
- A tree reads each file once and keeps its entities ready to be copied, with those of the scenes in it already in place. A copy only takes the values. `scene_file_forget` makes the next load read the file again.
- Each entity knows its ID and the copy it belongs to. Saving compares it with the ready entity and writes what differs.
- The Inspector can ask what is different and go back: a field, a component, or everything (`scene_property_revert` and others). What counts as different depends on the scene that is worked on.
- If a component type is registered later or gets other fields, the ready entities are made again from the file's bytes.

**Nothing is lost by opening a scene:** if the other scene is missing, broken or in a circle, everything the file says about it stays and is saved again. The same for changes to an entity that the other scene doesn't have anymore. The log tells about both.

**Limits**
- Copies that are there don't change when the file does. They have to be loaded again.
- An entity that is moved from one scene into another loses the text that wasn't understood in its old scene's file.
- An entity of a model shows the whole model until the asset cooker splits models (step 3 of [roadmap-assets.md](roadmap-assets.md)). So changes to parts of a model aren't possible yet.
- `scene_file_load` keeps the ready entities in memory. `scene_file_load_once` is for large levels.

### Numbers

`zig build scene-benchmark`, one thread, before and after on the same computer with other work running:

| | Before | Now |
|---|---|---|
| Write 100,000 entities, each | 4.8 µs | 4.8 µs |
| Read them, each | 3.0 µs | 3.5 µs |
| Load one more copy of a scene with 5 entities | (read each time) | 1.5 µs |
| Level with 10,000 such copies, 1.0 MiB: write, per copy | | 5.5 µs |
| The same level: read, per copy | | 5.0 µs |

Reading a scene once is 17% slower, because the values go through the ready entities first.

### Checked

- 12 tests in [scene_inherit_tests.c](../test/src/scene/scene_inherit_tests.c), on all six variants of `zig build test-scene`, including every allocation failing once.
- One of them does random things to a level with scenes in scenes: change, add, remove, move, revert, save, load. After each, the loaded file must be the same as the tree, and saving it again must give the same bytes. It ran 28,000 rounds. It found most of the bugs of this step, such as parents and children that swap places being taken for a circle, and entities lost when the root of a copy was moved below something of its own.
- `zig build test`: 481 passed, 0 failed, 1 skipped. The picture tests show the same as before in all modes. Builds for Windows, the web and Android.
- **Not tried:** loading or saving on Windows, on a phone or in a browser.

## Step 6: undo and redo (2026-12-26)

[yundo.h](../engine/src/core/yundo.h) is a journal of changes for any program, and [scene_undo.h](../engine/src/scene/scene_undo.h) uses it for scene trees. How both are used is at the top of the files.

**The journal**
- Most steps have the other value, and applying one exchanges the two. So one function does undo and redo, and a step doesn't grow.
- A group is one Ctrl+Z. Groups can be in groups. While something is dragged, only the first value of each property is kept, so a long drag costs as much as a short one. Moving with the arrow keys again and again can go on with the last group (`yundo_group_begin_joined`).
- The oldest groups go when the limit is reached (64 MiB if nothing else is said). A single group that is larger is made, but can't be undone, and `yundo_is_lost` says so.
- `yundo_is_saved` is also true after undoing or redoing back to what was saved.
- If all that a group is about is gone, `yundo_undo` goes on with the next one.

**Entities**
- An entity that comes back gets a new `ENTITY_HANDLE`, because a world never uses one twice. So the journal gives entities numbers of its own, and its values refer to those. After an undo, the `ENTITY_HANDLE` properties of all entities are corrected. For handles elsewhere, such as the selection, there is `scene_undo_entity_now`.
- A removed entity is kept with everything below it: values as bytes (owner), its place between its siblings, and what the scene file knows about it, which is its ID, the copy it belongs to, changes that count although they are the same, and text that wasn't understood.
- Saving gives new entities their IDs. That isn't a change of a person, but undo has to know it, or an entity would have another ID after undo and redo. Such steps are added to the last group (`yundo_attach`) and don't count as a change.
- After `game_lib` is reloaded with other fields, old values are converted by the fields' names. Changes to fields that are gone or can't be converted are skipped.

**How others do it** (from what is known about them, not looked up again for this step):
- **Godot** has pairs of calls for do and undo, which the caller writes. Removed nodes stay in memory. Dragging is merged by a mode of the action.
- **Unreal** copies whole objects before they change (`Modify`) inside a transaction.
- **Unity** has both ways: functions that change and note (`Undo.AddComponent`), and `Undo.RecordObject`, which compares later. That is the closest to what is done here.
- **Blender** keeps states of the whole file and shares what is the same.

**Does it share anything with the text fields' undo?** (`ui_text_history.{h,c}` in `ywmaa_ui`) No, and it shouldn't:
- `ywmaa_ui` has to work without the engine, also on small devices with a fixed block of memory. The text history lives in that block.
- It solves another problem: typed letters are joined into words, and the caret comes back. It only lives while the field is in use.
- They meet when the edit is committed: then the program puts one step with the whole new value into its journal. So Ctrl+Z goes through letters while typing, and through whole edits afterwards.

**Limits**
- Components without `properties` don't come back, fields that aren't in the table have their default, and sparse tags are gone.
- Code that changes entities without telling the journal isn't undone. Changes to entities that it removed are skipped.
- `scene_undo_entity_now` knows the last four handles of an entity before the current one.
- If memory runs out while the end of a group compares watched entities, everything before is forgotten, because it couldn't be undone correctly.
- If memory runs out in `scene_undo_instance_revert`, a part of it can be done. That part can be undone.

### Numbers

`zig build scene-benchmark`, one thread, with other work running on the computer: 10,000 entities with a `Transform` and a `PointLight`, all below one entity.

| | Time | Per entity |
|---|---|---|
| Set the position while dragging, per frame | 1.35 ms | 135 ns |
| Watch them, write to them, and compare | 9.95 ms | 995 ns |
| Undo moving | 0.91 ms | 91 ns |
| Remove them | 5.30 ms | 530 ns |
| Undo removing | 5.85 ms | 584 ns |
| Redo removing | 5.31 ms | 531 ns |

A moved entity takes 132 bytes in the journal, a removed one about 160. So 64 MiB hold about 50 drags of 10,000 entities. Watching costs seven times as much as the functions, so it is for code that can't use them.

### Checked

- 14 tests: 6 in [yundo_tests.c](../test/src/core/yundo_tests.c) and 8 in [scene_undo_tests.c](../test/src/scene/scene_undo_tests.c), on all six variants of `zig build test-scene`, including every allocation failing once.
- One of them does random things to two scenes: change, add, remove, move, revert, save. Then it undoes everything and does it again. After each step the file must have the same bytes as before. It ran 12,000 rounds without an error.
- 16 errors put into the code on purpose. The tests find 15, after two more were added for this. The last one changes nothing that can be seen.
- `zig build test`: 525 passed, 0 failed, 1 skipped, and one failure in the separate job system tests (see below). The picture tests show the same as before in all modes. Builds for Windows, the web and Android.
- **Found by the 32-bit run:** a test expected that a step doesn't fit into the limit, but with small pointers it did, exactly.
- **Found on the way, not from this step:** the test "owner_tag scoped job_system_quiesce" of the job system failed in about 1 of 13 runs if the computer was very busy. Fixed afterwards: [threading-history.md](threading-history.md).
- **Not tried:** the journal in an editor with a person, and undo on Windows, on a phone or in a browser.

## Example scenes (2026-12-28)

`assets/scenes/examples` has 13 small scenes, one for each topic, made only of entities, so that everybody can open and change them. What each one shows is in the [guide](scripting/scenes.md#scenes-to-learn-from).

- **Folders:** `test_scene` (Sponza), `box_scene` and `character_scene` moved to `assets/scenes/tests`, with the same IDs and content. The picture tests and measured speeds depend on them.
- **The demo flags load these scenes.** `--look-demo`, `--flag-demo`, `--outline-demo` and `--character-course` built the same things in code before. The scenes were written out from what that code had built, so nothing moved. `--example=<name>` shows one by itself, on Android as `--es example <name>`.
- **What stays code:** `--picture-demo`, because it takes names of materials and lies over any scene, and `--meshes`, `--lights`, `--characters` and the console's `physics_demo`, because they take a number.
- **The course** has two components in `testbed_lib`: `Mover` for the platforms and `Player` for who is controlled. So the testbed and `ywmaa --run` play the same scene.
- **Rules for an example:** its origin is on the floor in the middle, it is a few meters wide (the course: 34), it has no camera and no sun. So it can stand in the fair. From where a game without a camera starts, it can be seen as a whole.
- **Models:** `ball.obj`, `cylinder.obj` and `capsule.obj` were made by a script and are CC0, 194 KB together. All others were there.

### Surroundings

A scene without a sun is dark when it is opened, but one with a sun changes every scene that it is put into. So a scene's first entity can have the component `Surroundings`, which names a scene with light and sky.

- It is loaded into a tree of its own, so it is neither in the hierarchy, nor selected, nor saved.
- It does nothing inside another scene. A sun or a sky of the scene itself counts instead of the other one.
- **Others:** Godot's editor has a preview sun and environment, which the running game doesn't have. Unity and Unreal show a prefab or Blueprint in surroundings of the editor's own; Unity lets the project choose a scene for it. Here it belongs to the scene, so that it looks the same in the editor and with `--run`.

### Checked

- **A new test loads every scene of the project,** with the types of `testbed_lib`: no unknown components or fields, every asset is there, also those that materials and surroundings need, and saving gives the same bytes. It runs again when an asset changes.
- **All 13** in the editor and with `--run`, on Vulkan and WebGPU, and on the Quest 3S, each looked at in a screenshot. One in Brave.
- **The demo flags** against the build from before: looks are the same to the pixel, the others apart from what moves.
- **In the editor,** an entity was copied and saved: the file has only that entity more. The course was walked by script in both programs.
- `zig build test` with both UIs, the picture tests in Release and Debug, stress runs, and builds for Windows, the web, Android and Quest.
- **Found on the way:** a test of the Animator only worked if another test had run before it. Fixed.
- **Not tried:** the phone, which wasn't connected; running on Windows; listening to `sound` and the steps; speed on the phone and the Quest.

## The fair (2026-12-28)

`assets/scenes/fair.y_scene` is a hall to walk through, with a stand for each feature. How to start it is in the [guide](scripting/scenes.md#scenes-to-learn-from), and [example scenes](#example-scenes-2026-12-28) are what it is made of.

- **Four rooms in a loop** (owner's choice), 52 x 40 m: first looks, outlines, materials and sky; then characters, physics, shadows and flags; then a dark room with lamps, glowing things and sounds; and a room for effects over the whole picture. The passages between them have bends, so that no room is seen from another.
- **The stands are the example scenes,** put in as scenes. Nothing was built twice; what a stand needed was added to its example: colliders, 64 lamps instead of 8 in `lights`, and gates for the effects in `picture_effects`.
- **`--fair=<1 to 4>`** starts in a room, on Android `--es fair 3`, on the web `?fair=3`. The places are entities called `start_2` to `start_4`, so they can be moved in the editor.
- **The signs** are a scene of their own, `fair_sign.y_scene`, whose three texts are changed on each stand.

### New in the engine

**`Text`: words in the world.** The letters are distance fields in pictures that all texts of a font share, and each text is a flat model, so it is culled, picked and hidden like everything else.

- Any font, several lines, left, middle or right. It works on every platform and in VR, and stays sharp from close by.
- It can't join letters or write from right to left yet, so no Arabic. Texts aren't translated.
- **Others:** Godot has `Label3D` and `TextMesh`, Unity has TextMeshPro, and Unreal has the Text Render component.

**`AreaSwitch`: on while somebody is inside.** It stands beside a `TriggerArea`, and switches its entity and everything below it.

- Off means: not drawn, no light, no effect over the picture, no animation. Physics goes on, so what rolls away keeps rolling.
- In the editor everything stays visible, or one couldn't work on it. Only effects over the whole picture follow the editor's camera, because four at once hide the scene.
- **Others:** Unreal streams levels in and out by volumes, and its Post Process Volume switches effects. Godot has `VisibleOnScreenEnabler3D`, which goes by the camera and not by an area. In Unity it is a short script. Here nothing is loaded or unloaded, so entering a room costs nothing, but the memory of all rooms is used all the time.

**Smaller things**

- **`Sky.brightness`** makes a night out of any sky, without loading it again.
- **No shadow map without a sun.** The engine drew one with a made-up direction, which nothing read. Whenever something moved in the dark rooms this took 1.3 to 1.6 ms on the phone.
- **Found by the owner: the phone flickered black.** An older bug, which the fair showed because its first picture comes early. When Android turns the window at the start, the swapchain is made again with 12 images instead of 11. Tonemapping had outputs for 11, drew the twelfth into the first, and the twelfth was shown empty, once in 12 frames. Now the outputs, and the world's buffers for each image, grow with the window. Before: 20 black pictures of 233 in a recording of the phone's screen. Now: none of 956 in all four rooms, although the images still went from 11 to 12 (checked in rooms 1 and 2).

`Mover` stays in `testbed_lib` (owner's choice).

### Speed

In ms, each number is one run. Sponza ran old and new in turns. The PC (RTX 3070 Laptop) drew on a hidden screen, which allows about 36 frames per second, so only the GPU's time says something there (shadows, world and effects; its clock changes between runs, for old and new alike). The Quest waits for its display and shows 72 frames per second everywhere; it had medium foveation. Sponza shows whether the changes made anything slower.

| | PC, Vulkan (GPU) | PC, WebGPU (GPU) | Phone (Mali-G610, frame p50) | Quest 3S (GPU) |
|---|---:|---:|---:|---:|
| Room 1: looks, materials, sky | 3.0 | 3.5 | 23.6, 23.5 | 10.3, 11.2 |
| Room 2: characters, physics, flags | 2.2 | 2.4 | 21.5, 21.4 | 10.3, 10.2 |
| Room 3: 64 lamps in the dark | 2.0 | 1.3 | 21.7, 21.7 | 11.4, 11.5 |
| Room 4: effects | 3.1 | 1.5 | 25.2, 24.6 | 11.1, 11.1 |
| Sponza before | 2.7, 2.5, 1.6 | 2.7, 2.7, 1.5 | 21.9 | 12.4, 12.3 |
| Sponza now | 2.7, 2.9, 1.7 | 2.5, 1.5, 1.4 | 21.8, 22.3, 21.6 | 12.5, 12.5 |

- **The phone gets 40 to 45 frames per second,** as in Sponza. Nearly all of it is the time for the pixels of a 2712 x 1220 picture, not for the stands: a room draws 20 to 50 times. So fewer stands would hardly help; a smaller picture probably would.
- **The Quest has 2 to 3 ms left** of the 13.9 that a frame may take.

### Checked

- **All 12 stands** in screenshots from 24 places: in the testbed on Vulkan and WebGPU, where they look the same, and in the editor on both. With `ywmaa --run` on both, the start and the stands for lights, fog, ink, sound and physics.
- **On the devices:** the start of each room on the phone and on the Quest 3S. In Brave, the third room, with walking.
- **Walking** by script on the PC, from the second room through the passage into the night.
- **New tests:** texts (3), texts and switching in a scene, areas that switch with physics, effects in the editor. The test that loads every scene also loads the fair.
- `zig build test` with both UIs, the picture tests in Release and Debug, stress runs in the fair and in Sponza, and builds for Windows, the web, Android and Quest.
- **Not tried:** walking by hand on the phone (a script moved the stick for a few seconds) and with the headset's sticks, running on Windows, and listening to the sounds.
- **What it couldn't do** is in [roadmap-scenes.md](roadmap-scenes.md).
