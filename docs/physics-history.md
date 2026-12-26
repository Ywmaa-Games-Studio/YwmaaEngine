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

