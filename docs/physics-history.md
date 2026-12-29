# Physics History

Finished steps of [roadmap-physics.md](roadmap-physics.md), with what was measured and decided.

## Step 1: C interface, Jolt, and building without physics (2026-12-26)

- **Interface:** [yphysics.h](../engine/src/physics/yphysics.h) and [yphysics_types.h](../engine/src/physics/yphysics_types.h), plain C. Worlds, shapes (box, sphere) and bodies (static, kinematic, dynamic) have handles with a generation. [yphysics.c](../engine/src/physics/yphysics.c) only finds worlds and passes calls on, so worlds share nothing but a table of 1,024 places.
- **Backend:** the library [physics_jolt](../physics_jolt/README.md) with Jolt 5.7.0, the only place with C++. The plugin loader loads it when the first world is created; on the web it is linked into the program.
- **Build:** `-Dphysics=jolt|none`, by default `jolt`. With `none`, the functions exist but no world can be created, and nothing of Jolt is in the program (checked by a test). Debug builds turn on Jolt's checks but still optimize it.
- **Memory:** all from the engine's heap with the tag `PHYSICS`. A step's scratch space is one block per world. If it is too small, the rest comes from the heap, and `yphysics_world_stats` counts how often.
- **Jobs:** each world has its own queue, and the engine's queues only get helpers for it, at most one per worker. The first version queued each of Jolt's jobs in the engine. With 100 worlds that filled the queues, so that jobs ran in the middle of others.

**Measured** (Linux, x86_64):

| What | Result |
|---|---|
| Scratch space for 512 boxes in a pile | 1.2 MB of the 2.5 MB a world gets by default |
| Memory kept by steps, after the first ones | none |
| Short-lived allocations, one falling box, until it sleeps | 67 in 280 steps, all from Jolt's broad phase rebuilding its tree |
| ThreadSanitizer, the 6 physics tests with 4 workers, 3 runs | no data races |
| `physics_jolt.dll` for Windows, ReleaseFast | 1.8 MB |
| `libphysics_jolt.so` for Android, ReleaseFast | 2.1 MB, 0.8 MB of it in the APK |

How long steps take wasn't measured: other work was running on the PC.

**Found on the way:**

- `JPH_CROSS_PLATFORM_DETERMINISTIC` is a compile flag of Jolt, so it can't be a mode of single worlds as the roadmap says. To be decided in step 7. The same program already gives the same bits with and without jobs.
- A box that starts at rest under very low gravity (0.1 m/s²) goes to sleep and stays where it is.
- On the web and Android, the C++ standard library's folder has to come before the C headers.

## Step 2: All shapes, layers, forces, queries and debug lines (2026-12-27)

- **Shapes:** capsule, cylinder, hull around points, mesh of triangles and compound are new. A compound keeps its children alive. A dynamic body can't have a mesh, also not inside a compound, which gives an error instead of a wrong simulation.
- **Bodies:** mass, damping, gravity factor, `is_continuous` for fast small ones, sleeping, forces, impulses, and `yphysics_body_move_to` for kinematic ones, which carry what stands on them. What isn't set keeps a sensible value; those where 0 means something have a `has_...` beside them.
- **Changed:** damping of 0 is now none. Before, every body had Jolt's 0.05.
- **Layers:** 32 bits for the layer and 32 for the mask. Both bodies have to want the contact, as in Box2D and Bullet; in Godot one is enough. Jolt has 16 bits per body for this, so each world has a table of the pairs in use ([jolt_world.h](../physics_jolt/src/jolt_world.h)). Jolt can also be built with 64 bits, but those don't leave one for "can move", which keeps static bodies in a tree of their own.
- **Queries:** `yphysics_ray_cast`, `yphysics_shape_cast` and `yphysics_overlap` ([jolt_queries.cpp](../physics_jolt/src/jolt_queries.cpp)) write into the caller's array: the nearest first, one per body, and the farthest are left out if there are more. So asking for one hit is the fast way to get the first. Filters: mask, only static or only moving bodies, bodies to ignore, and back faces of meshes. Any number of threads can ask at once while nobody changes the world.
- **Debug lines:** `yphysics_debug_draw` ([yphysics_debug.h](../engine/src/physics/yphysics_debug.h)), coloured by type and by sleep. Jolt's own debug renderer isn't in Release builds, so [jolt_lines.cpp](../physics_jolt/src/jolt_lines.cpp) makes the lines.
- **In the testbed:** `physics_demo` in the console drops every shape in front of the camera. The picture tests have it too (`physics-shown`).
- **Files:** the plugin is split into shapes, queries, lines and the rest, and `YPHYSICS_PLUGIN_VERSION` is 2.

**Checked:** 10 new tests, 16 in all, in ReleaseSafe and Debug, with and without threads, and with ThreadSanitizer: mass and resting height of each shape on a mesh, bouncing, sliding, bullets against a thin wall, platforms, layers, queries (also 4,096 rays and sweeps on 4 workers), and lines. Queries make no allocations, not even short-lived ones. All 633 unit tests and all suites with both UIs; pictures the same in Release and Debug, also in VR; stress runs; Windows, web, Android and Quest builds, and without physics. Not run on Windows, the web, the phone and the Quest.

**Not measured:** how long steps and queries take, as in step 1.

## Step 3: Physics in scenes (2026-12-27)

In the editor: a floor with a Collider, a box with a Collider and a RigidBody, and Play. How to use it: [the guide's page](scripting/physics.md).

- **Components** ([builtin_components.h](../engine/src/scene/builtin_components.h)): `RigidBody`, `Collider` and `TriggerArea`. A Collider belongs to the nearest RigidBody or TriggerArea on its entity or above it, and all that belong to one form one body. Without one, it stands still. It scales with the entity: a sphere by the largest axis, a capsule and a cylinder by Y and the larger one of X and Z.
- **[scene_physics.h](../engine/src/scene/scene_physics.h):** an object beside the tree makes the bodies, steps, and writes back. A game has one (`game->physics`), so has the testbed. The editor has none, so nothing falls while editing.
- **Steps:** 60 per second, or what `[physics]` in `project.yproj` says, at most 8 in one frame. In each step: `fixed_update`, then the systems of `game->fixed_schedule` up to `STAGE_PRE_PHYSICS`, the bodies move, then its other systems.
- **Smooth drawing:** `Transform` is where a body is after the last step. `WorldTransform` is between the last two steps, so what is drawn is up to one step late, as in Unity and Godot. A hidden component keeps the place in between.
- **What was changed is found with three tags:** `dirty` (somebody changed it), `moved` (the physics moved it, only for drawing) and `unseen` (changed, and the physics hasn't looked yet). So a body that the physics moved isn't taken for one that the game moved.
- **Changes reach live bodies:** everything in the Inspector. The interface got functions for friction, bouncing, damping, gravity factor, mass, `is_continuous` and `never_sleeps`. Another shape makes a new body with the same speed. A Transform that was written puts a dynamic body there without giving it speed; a kinematic one goes there in the next step and pushes others.
- **Events:** worker threads only collect what touches. After the step, the main thread compares it with the step before and makes enter, stay and exit, in the same order for any number of threads. What sleeps in an area is still in it. If something is removed, it goes out in the next step, with a handle that isn't alive anymore.
- **Hulls and meshes** get their triangles from the model when they are first needed. The same model with the same scale has one shape. Cooking them is step 6.
- **Without physics** (`-Dphysics=none`), the components exist, load and save, and nothing moves.
- **Editor:** the colliders of what is selected are green lines, those of an area violet, exactly where they collide ([collider_lines.h](../engine/src/scene/collider_lines.h)). Properties with more than 12 flags, such as the 32 layers, are a grid of small buttons in the Inspector.
- **Changed:** `YPHYSICS_PLUGIN_VERSION` is 3. `GAME` and `GAME_LIB` have new members at their ends, so libraries of projects still work without building them again.

**Compared before:**

| | Godot | Unity | Unreal | Here |
|---|---|---|---|---|
| Shape and body | own nodes below the body | on the object or below it | the root is the body | on the entity or below it |
| Scale | not supported for shapes | scales | scales | scales |
| Static | own node type | a collider without a body | a setting | a Collider without a RigidBody |
| Code per step | `_physics_process` | `FixedUpdate` | substeps, a callback | `fixed_update`, and systems on all cores |
| Smooth drawing | an option | an option per body | an option | always |

**Measured** (ReleaseFast, Linux, 8 threads, boxes in stacks of 4, another session working on the PC, median of 40 steps):

| | Whole step | Jolt alone |
|---|---|---|
| 500 boxes, all awake | 0.20 ms | 0.17 ms |
| 5,000 boxes, all awake | 2.1 ms | 1.6 to 1.7 ms |
| 5,000 boxes, all asleep | 0.004 ms per frame | |

Making 5,000 bodies takes 28 ms, with the first step. Writing back runs on one thread; with these numbers, more isn't worth it yet.

**Found on the way:**

- The new functions took NaN, which would have spread through the simulation. They refuse it now.
- New members in the middle of `SCENE_TREE` would have broken projects' libraries that are already built, without a message. They are at its end, and a library compiled before this step was played to check it.
- After a stopped build, Zig's cache used an old engine library although a header had changed. The checks were repeated with an empty cache.

**Checked:**

- **Tests:** 18 for the physics of scenes, also with several workers against none, and without a backend; 2 for the new functions of the interface; and for the order in a frame, the project's settings, the collider lines and the guide's example. 648 unit tests and all other suites with both UIs, and ThreadSanitizer.
- **In the editor,** by script with screenshots on a virtual X11 screen: the guide's steps with mouse and keyboard, the box falls and lands, an area throws balls up and the console counts them, undo, and layer 32 saved.
- **Pictures** the same in Release and Debug, stress runs, and builds for Windows, web, Android and Quest, without physics, without UI and without importers.
- **Not run** on Windows, the web, the phone and the Quest.

## Step 4: Characters (2026-12-27)

In the editor: a CharacterController on an entity, Play, and a few lines of game code. How to use it: [the guide's page](scripting/characters.md).

- **Component:** `CharacterController` ([builtin_components.h](../engine/src/scene/builtin_components.h)), a capsule that stands on the entity's place. The game writes `velocity`; after the step it holds the speed that was really reached, relative to the ground. The physics does the rest: slopes up to `slope_limit`, stairs up to `step_height`, sliding along walls, getting out of what it is stuck in, and riding on what moves or turns.
- **Each part can be switched off:** gravity, pushing (`push_force`), being solid for bodies (`is_solid`), steps, layers, and turning with the ground. `motion` is walking or floating, for flying, swimming and space; `up` is any direction. Crouching is a smaller `height`, and it only grows again if there is room.
- **Jumping isn't built in:** it is one line. `air_time` is there for jumping shortly after an edge and for a second jump; the guide has both as an example.
- **Backend:** Jolt's CharacterVirtual behind `yphysics_character_*` ([jolt_character.cpp](../physics_jolt/src/jolt_character.cpp)). Its state can be read and set, for networking later. `YPHYSICS_PLUGIN_VERSION` is 4.
- **Order in a step:** platforms get their velocity, then characters move, one after the other, then the bodies. So a platform doesn't leave its riders behind, and the result is the same with any number of threads.
- **Trigger areas** report characters like bodies, also if one is deleted inside. Rays find them.
- **Drawing** is smooth between two steps, as for bodies. If the game only turns the character, that is shown at once, so looking around isn't late.
- **Editor:** the capsule of what is selected is drawn in green lines.
- **Testbed:** `--character-course` has stairs, slopes, a turning disc, moving platforms, boxes and a beam to crouch under. Keys: WASD, the right mouse button looks, Space, X. In VR: the left stick walks, the right one turns, jumps and crouches.
- **Changed:** `COMPONENT_ID character_controller` is at the end of `SCENE_TREE`, so libraries of projects still work.

**Compared before:**

| | Godot | Unity | Unreal | Here |
|---|---|---|---|---|
| Moving | set `velocity`, call `move_and_slide` | call `Move` with a distance | input, a large component does the rest | set `velocity` |
| When | in the physics step | whenever it is called | each frame, with substeps | in the fixed step, all characters |
| Gravity and pushing | own code | own code | built in | built in, can be switched off |
| Crouching | own code | own code | built in | `height` |
| Jumping | own code | own code | built in | one line, with `air_time` |
| Moving platforms | built in | own code | built in | built in |

Setting `velocity` was chosen because all characters then move at one point of the step, which keeps the order fixed. Prediction in networked games needs to move one character alone, several times. That function comes with networking.

**Measured** (ReleaseFast, Linux, one core, all characters walking in a crowd, per step):

| | 240 characters | 1,000 characters |
|---|---|---|
| Everything on | 0.71 ms | 3.20 ms |
| Standing | 0.47 ms | 1.92 ms |
| `push_force` 0 | 0.73 ms | 3.42 ms |
| Not solid | 0.65 ms | 2.91 ms |
| Not colliding with each other | 0.64 ms | 2.81 ms |
| `step_height` 0 | 0.65 ms | 2.91 ms |
| `gravity_factor` 0 | 0.68 ms | 3.13 ms |
| Floating | 0.67 ms | 3.07 ms |
| 4 m apart | 0.59 ms | 2.52 ms |

About 3 µs for each, so switching parts off saves little. Large crowds are better a system of their own in `game->fixed_schedule`.

**Found on the way:**

- Jolt's sweep doesn't see ground that moves away from the character, so riders were one step behind. The character now follows its ground after its own move.
- Jolt averages the normals of all contacts, so at the foot of a slope that is too steep the character was lifted. The flattest ground that can be walked on counts now.
- A character that isn't solid still held up a ball. It no longer pushes.

**Checked:**

- **Tests:** 12 for the interface and 5 for scenes: as far at 24, 60, 90, 144 and 1,000 frames per second; riders stay within 2 mm of their place for a minute on a platform that moves, turns and rises; a dash with 50 m/s doesn't go through a wall; the same with 0, 1 and 4 workers; files, undo, areas, and without a backend. Also the capsule's lines and the guide's examples.
- **By script with screenshots:** the course and the guide's steps in the editor on X11, and the course in a VR simulator with the controllers' sticks.
- **Everything else:** 650 unit tests and all other suites with both UIs, ThreadSanitizer, pictures the same in Release and Debug, stress runs, also of the course, and builds for Windows, web, Android and Quest, without physics and without UI.
- **Not run** on Windows, the web, the phone and the Quest. So how long characters take on the phone and the Quest isn't known yet.

## Step 7: Deterministic mode, binary snapshot/restore, and headless benchmark (2026-12-29)

- **Build option:** `-Dphysics-deterministic=true|false` (default **`true`**) enables `-DJPH_CROSS_PLATFORM_DETERMINISTIC -ffp-contract=off` uniformly across Jolt, `physics_jolt`, all test suites, `physics-benchmark`, and TSan's `libjolt_tsan.a`. `yphysics_is_deterministic()` reports the active backend flag at runtime.
- **Pure-C snapshot ABI (`engine/src/physics/yphysics{,_types}.h`, `yphysics.c`):** Bumped `YPHYSICS_PLUGIN_VERSION` to `5U` and appended `is_deterministic`, `world_snapshot_save`, `world_snapshot_restore`, and `world_snapshot_hash` to `YPHYSICS_PLUGIN` (with clean `-Dphysics=none` stubs). Added pre-allocated `YPHYS_SNAPSHOT_RING` helpers (`yphysics_snapshot_ring_{create,destroy,save,restore,find}`) for zero-allocation rollback rings (invalidating a slot on failed save).
- **Zero-alloc Jolt backend (`physics_jolt/src/jolt_snapshot.cpp`):**
  - Replaced Jolt's `StateRecorderImpl` (`std::stringstream`) with `BufferStateRecorder` (write/measure/read against caller memory, reporting exact byte size even on overflow) and `HashStateRecorder` (streaming 64-bit FNV-1a).
  - Explicit little-endian wire layout (56-byte header, topology tables, Jolt `PhysicsSystem::SaveState`, live characters with `shape_height`/`shape_radius`, explicit 97-byte `YPHYS_CHARACTER_STATE`, `CharacterVirtual::SaveState`, and explicit 60-byte `YPHYS_CONTACT` records) — zero raw padded C struct copies.
  - Strict pre-validation before touching Jolt state: checks header magic/version/`JPH_VERSION_ID`, overflow-safe section bounds, exact live body/character counts, strictly ascending topology indices, matching generations/`BodyID`s, and character record framing so corrupt or mismatched snapshots return `false` cleanly without hitting Debug `JPH_ASSERT`.
  - Restores character capsule shapes (`character_shape_restore`) **before** `PhysicsSystem::RestoreState`, because `SetInnerBodyShape` (`BodyInterface::SetShape`) updates the inner body's center-of-mass offset and calls `InvalidateContactCacheForBody`, which otherwise clobbered the restored state.
  - Added `YTempAllocator::GetAllocated()` (`jolt_runtime.h`) and `ContactList::Restore()` (`jolt_contacts.cpp`) to assert `scratch.GetAllocated() == 0` after every restore and restore last-step contacts bit-for-bit.
- **Benchmark (`zig build physics-benchmark`, [test/physics/benchmark.c](../test/physics/benchmark.c)):** Measures 512-box stack throughput (MT and ST), snapshot save/restore/hash latency & size across 16/128/512 dynamic boxes, and 100 parallel headless RL/robotics worlds (16 boxes + 1 character each, 50 episodes × 60 steps = 300,000 world-steps + 5,000 full snapshot restores on 8 workers).

**Measured — `JPH_CROSS_PLATFORM_DETERMINISTIC` + `-ffp-contract=off` interleaved A/B** (Linux x86_64, ReleaseFast, 16 CPUs / 8 frame workers, 3 alternating OFF/ON pairs; concurrent host `load average: 15.86`, best/minimum reported):

| Metric | Determinism OFF | Determinism ON | Delta |
|---|---:|---:|---:|
| 512 boxes MT median | 0.1989 ms/step | 0.1988 ms/step | -0.05% |
| 512 boxes ST median | 0.6277 ms/step | 0.7038 ms/step | +12.1% |
| 100 worlds (300k steps, 5k resets) | 794.80 ms (377,453 steps/s) | 791.70 ms (378,931 steps/s) | -0.39% |
| 16 boxes save / restore / hash | 6.22 / 5.17 / 8.52 µs | 5.83 / 5.24 / 8.24 µs | noise |
| 128 boxes save / restore / hash | 31.01 / 23.40 / 49.66 µs | 31.08 / 25.53 / 50.08 µs | noise |
| 512 boxes save / restore / hash | 119.54 / 87.58 / 189.34 µs | 109.27 / 96.24 / 190.32 µs | noise |

Because single-threaded 512-box overhead measured `+12.1%` (> 10%), `-Dphysics-deterministic` was exposed as a build option defaulting to **`true`** so determinism works out of the box while allowing opt-out if needed.

**Measured — Snapshot size & 100-world headless RL benchmark** (Determinism ON, ReleaseFast, 8 workers):

| Workload | Snapshot size | Bytes / body | Result |
|---|---:|---:|---|
| 16 dynamic boxes + floor | 5,510 B | 324.1 B/body | 0 overflows |
| 128 dynamic boxes + floor | 43,142 B | 334.4 B/body | 0 overflows |
| 512 dynamic boxes + floor | 172,166 B | 335.6 B/body | 0 overflows |
| 100 parallel worlds (16 boxes + 1 char each) | 5,951 B/world (581.2 KiB total) | — | 378,931 world-steps/s (2.64 µs/step), 6,316 resets/s (158.34 µs/reset), peak `MEMORY_TAG_PHYSICS` 70.36 MiB, 0 overflows, 0 leaks, 100/100 hashes equal (`0x7ac6e7474f9ca1ab`) |

**Found on the way:**
- Restoring character capsule shapes after `PhysicsSystem::RestoreState` silently altered the restored inner body and wiped its contact cache; restoring shapes first fixed bit-exact crouch/stand rollback.
- `JPH_VERSION_ID` expands using unqualified `uint64` inside `jolt_snapshot.cpp`; added `using JPH::uint64;`.

**Checked:**
- **Tests:** 6 new snapshot tests in [test/src/physics/yphysics_snapshot_tests.c](../test/src/physics/yphysics_snapshot_tests.c) (size query + corrupt/mismatched validation without Debug `JPH_ASSERT`, complex multi-shape/sensor/platform rollback, character crouch/platform rollback, ring wrap-around & multi-branch replay with zero persistent allocs, 1T vs 4W bit-exact match, 100 parallel worlds restoring and stepping identically). Updated `threading_determinism_tests.c` to assert `yphysics_is_deterministic()` and fold `yphysics_world_snapshot_hash` into the physics checksum.
- **Suites:** `test-physics` (36/36 in ReleaseSafe, Debug, no-threads, Debug no-threads; 2/2 in `none` + ELF symbol check), `test-scene-physics` (25/25 × 4 + 2/2 `none`), `test-determinism` (3/3 × 4), `test-tsan` (0 data races across all suites incl. `physics_test_tsan`, `determinism_test_tsan`, `scene_physics_test_tsan`), and `zig build test -Dui=ywmaa,imgui` (**781 passed, 0 failed, 1 skipped**).
- **Cross-builds:** `-Dphysics=none`, `-Dui=none`, Windows (`x86_64-windows-gnu`), Android (`aarch64-linux-android`, ReleaseFast), Quest (`-Dopenxr=true`, ReleaseFast), and Web (`wasm32-emscripten` `libengine.a` + `libphysics_jolt.a` compiled & `emcc`-linked cleanly with `python3` in PATH).
