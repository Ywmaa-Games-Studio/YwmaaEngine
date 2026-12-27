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
