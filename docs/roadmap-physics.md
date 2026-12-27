# Physics Roadmap

How YwmaaEngine handles 3D and 2D physics for games, VR, networked simulations (rollback, lockstep, prediction), and headless multi-world robotics/AI training — behind clean pure-C plugin seams (`YPHYSICS_PLUGIN`, `YPHYSICS2D_PLUGIN`) with **Jolt Physics** (3D) and **Box2D v3** (2D) as defaults.

**After each finished step:** update this file (remove the finished step, record results in `docs/physics-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
YWORLD Archetype ECS (reflected via YPROPERTY_DESC)
  ├── 3D components: RigidBody, Collider, TriggerArea, CharacterController (done), Joint
  ├── 2D components: RigidBody2D, Collider2D, TriggerArea2D, Joint2D
  └── SCENE_PHYSICS beside the tree: fixed steps + smooth drawing in between (done)
        ▼
Pure C Frontend & Plugin ABI (zero-global instantiable worlds, generational handles)
  ├── YPHYSICS_WORLD / YPHYSICS_PLUGIN (3D)
  │     ├── physics_jolt (default: Jolt Physics, MIT, isolated behind extern "C")
  │     │     ymemory/YHEAP allocator · TempAllocator · job_system adapter
  │     │     JPH_CROSS_PLATFORM_DETERMINISTIC · binary SaveState / RestoreState
  │     ├── none stub (-Dphysics=none, automatic on YPLATFORM_NONE)
  │     └── future backends (Box3D for many bodies, MuJoCo for robotics, or a minimal C solver)
  └── YPHYSICS2D_WORLD / YPHYSICS2D_PLUGIN (2D)
        ├── physics_box2d (default: Box2D v3, MIT, pure C11, SIMD, deterministic)
        └── none stub (-Dphysics2d=none, automatic on YPLATFORM_NONE)

Integrations:
  Asset Cooker (ASSET_DOC → cooked shape BVH / convex hulls + ASSET_MEMORY_FOOTPRINT)
  Renderer Debug Lines (colliders, normals, AABBs, raycasts, joint limits)
  Networking (rollback/lockstep snapshots, lag-comp raycasts)
```

## Constraints

- **Pure C boundary:** Zero C++ headers or types leak outside `physics_jolt/`. Engine code, games, and plugins call only the C ABI.
- **Zero global world state:** Supports 100+ parallel headless worlds (RL/robotics batch sims, multi-room servers, Editor preview worlds) with independent lifetimes.
- **Memory & job integration:** All backend allocations route through `ymemory` / `YHEAP` (`MEMORY_TAG_PHYSICS`), and parallel broadphase/solver jobs route through `job_system` (with single-threaded fallback on Web / no-threads). Physics runs **wide on `job_system` v2's Frame-Compute pool inside `STAGE_PHYSICS`** — not on a separate async physics thread — to avoid +1 frame input lag, broken sync raycasts, and thread oversubscription ([roadmap-threading.md](roadmap-threading.md)).
- **No memory kept by steps:** Pre-allocated temp/contact scratch arenas (`LINEAR_ALLOCATOR` / Jolt `TempAllocator`). Jolt itself still allocates short-lived blocks from `ymemory` when it rebuilds its broad-phase tree, and frees them in the same step; avoiding that would need a patched Jolt.
- **Determinism & snapshot/restore:** Cross-platform deterministic stepping + binary state save/restore available per world.
- **Clean opt-out & portability:** `-Dphysics=none` and `-Dphysics2d=none` (automatic on `YPLATFORM_NONE`) compile physics out completely; targets Linux, Windows, macOS, Android, Quest, and WebAssembly.

## Core Design

### Generational Handles & Zero-Global Worlds

All physics objects use opaque generational handles (`{ u32 index; u32 generation; }`): `YPHYSICS_WORLD`, `YPHYS_BODY_HANDLE`, `YPHYS_SHAPE_HANDLE`, `YPHYS_JOINT_HANDLE` (and 2D equivalents). Destroying a body or world immediately invalidates stale handles cleanly.

### Fixed-Timestep & Render Interpolation

- Physics steps at a fixed `dt` (e.g., 60 Hz or 120 Hz) with a clamped frame accumulator to prevent spiral-of-death stalls.
- Done: `Transform` is where a body is after the last step, and `WorldTransform` is between the last two steps, so 144 Hz desktop and 72/90 Hz Quest VR stay smooth. The default is 60 steps per second; a project can set it.

### Two Per-World Modes

| Mode | Use case | Behavior |
|---|---|---|
| **Fast Fixed-Step (default)** | Standard games, VR, single-player | Maximum throughput, same-platform reproducible, smooth render interpolation |
| **Deterministic + Snapshot** | GGPO rollback, RTS lockstep, RL/robotics resets | `JPH_CROSS_PLATFORM_DETERMINISTIC` + binary `yphysics_world_snapshot_save` / `restore` into a pre-allocated ring/arena |

### Collision Layers, Masks & Events

- 32-bit collision layers and masks (done): two bodies collide if each one's mask has a bit of the other's layer. Static and moving bodies are in separate broad-phase layers.
- Done: contacts are only collected on the worker threads. After the step, they become `ENTER`, `STAY` and `EXIT` in an order that doesn't depend on the threads, and the game reads them on the main thread.

### Cooked Collision Assets & `.import` Integration

- `.import` `[sub_asset_overrides]` marks model sub-meshes as `convex`, `trimesh`, or `compound` colliders.
- `zig build assets` ([roadmap-assets.md](roadmap-assets.md)) bakes binary Jolt shape BVHs and convex hulls into `.ywmaa/cache/` and records their exact byte sizes inside `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` (zero slow runtime BVH builds on Quest/phones).

### Debug Visualization

- `yphysics_debug_draw` shows the shapes of all bodies (done). Later also contact points and normals, and joint limits. They go directly into the Renderer's debug-lines pass ([roadmap-renderer.md](roadmap-renderer.md)).

## Steps

Each step fits roughly one session. Steps 1 (C interface, Jolt as the library `physics_jolt`, `-Dphysics=jolt|none`), 2 (all shapes, layers, forces, queries, debug lines), 3 (bodies, colliders and areas in scenes, fixed steps, events) and 4 (characters) are done, see [physics-history.md](physics-history.md).

**For whoever does step 5:**

- [scene_physics.c](../engine/src/scene/scene_physics.c) turns components into bodies and characters. How it notices changes (the tags `dirty`, `moved` and `unseen`) is in [physics-history.md](physics-history.md#step-3-physics-in-scenes-2026-12-27).
- A `Joint` component names another entity, whose body can be made later, get another shape (then it is a new body with a new handle), or be deleted. The joint has to follow.
- A character has a body of its own that others notice (`scene_physics_body_get`), but nobody else may move it. A joint to it could only pull the other side.
- For a ragdoll, a character has to be switched off while the bones fall: remove its CharacterController, or make it `is_solid = false`.
- `physics_jolt/src/jolt_world.h` is what the files of the library share. New parts get a file of their own and a `..._register` function, as [jolt_character.cpp](../physics_jolt/src/jolt_character.cpp) has, and go into `jolt_plugin_sources` in `build.zig`.
- A changed struct or function table needs a higher `YPHYSICS_PLUGIN_VERSION`. New members of `SCENE_TREE`, `GAME` and `GAME_LIB` go to the end.
- A new component needs a row in `fields` of [docs_tool.c](../engine/tools/docs_tool.c), then `zig build docs`. A new page of the guide needs a test in [test/docs/main.c](../test/docs/main.c) and a line in `build.zig`.

**Small things that are missing since steps 3 and 4:**

- A button in the Inspector that fits a Collider to the size of the entity's model.
- Names for the 32 layers, in the project's settings.
- Friction and bouncing are the average of a body's colliders, not of the one that is touched.
- **For networking (step 7 there):** a function that moves a single character of a scene again, for prediction. `yphysics_character_move` and `yphysics_character_state_set` can do it already, bit for bit; the scene has no function for it yet.
- In VR, walking around in the real room doesn't move the character. The game would have to add the way of the head to `velocity`. Planned in step 3 of [roadmap-xr.md](roadmap-xr.md).
- A running game can show its bodies only from code, with `yphysics_debug_draw(scene_physics_world_get(physics), 0)`. A command or a switch in the editor would help.

### 5. Constraints, Joints & Basic Ragdolls
- **Scope:** Expose Fixed, Hinge, Slider, Ball-Socket/Point, Distance, and Cone/Swing-Twist joints with angular/linear limits and motors, plus a basic skeleton-bone ↔ rigid-body ragdoll binding built on existing `animation_system` skeletons.
- **Files:** `engine/src/physics/yphysics_joints.{h,c}`, `physics_jolt/jolt_joints.cpp`, tests in `test/src/physics/`.
- **Watch out:** Validate limit ordering and joint anchor transforms in both local and world space; allow disabling collisions between connected bodies by default.
- **Done when:** All joint types simulate stably with motors/limits, and an animated glTF character drops cleanly into a ragdoll pose.

### 6. Cooked Collision Assets (`ASSET_DOC`) & Memory Manifests
- **Scope:** Add convex-hull and triangle-mesh BVH cooking to the `ASSET_DOC` cooker (`zig build assets`), driven by `.import` `[sub_asset_overrides]`. Store exact cooked collision byte sizes in `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` and load cooked shapes directly without runtime BVH rebuilds.
- **Files:** `tools/asset_cooker/physics_cook.cpp`, `engine/src/physics/yphysics_shape_io.{h,c}`.
- **Watch out:** Respect asset scale and axis normalization (`Y-up` meters) when baking shapes; gracefully cook from raw vertices when `-Druntime-importers=true` loads an uncooked model dynamically.
- **Done when:** Sponza's collision mesh cooks into `.ywmaa/cache/`, reports exact bytes in its manifest, and loads instantaneously at runtime with zero BVH build time.

### 7. Deterministic Mode, Binary Snapshot/Restore & Headless Benchmark
- **Scope:** Enable `JPH_CROSS_PLATFORM_DETERMINISTIC` per-world mode and binary `yphysics_world_snapshot_save` / `restore` (pre-allocated buffer/ring). Test cross-tick rollback determinism (step N → snapshot → step K → restore → re-step K → bit-exact match) and benchmark 100 parallel headless worlds resetting rapidly (RL/robotics workload).
- **Files:** `physics_jolt/jolt_snapshot.cpp`, `test/physics/benchmark.c`, tests in `test/src/physics/`.
- **Watch out:** `JPH_CROSS_PLATFORM_DETERMINISTIC` is a compile flag of Jolt, so it can't be chosen per world: measure what it costs, then either always turn it on or make it a build option. Include `TempAllocator` isolation and deterministic body/contact ordering in snapshot verification; measure snapshot size and save/restore microseconds.
- **Done when:** Rollback tests match bit-for-bit across restore/resimulate (and hook into [Networking steps 7 and 8](roadmap-networking.md)), and the 100-world headless benchmark reports step/reset throughput and peak memory.

### 8. 2D Physics (`YPHYSICS2D_WORLD` + Box2D v3)
- **Scope:** Add the pure-C `YPHYSICS2D_PLUGIN` / `YPHYSICS2D_WORLD` seam and integrate **Box2D v3** (pure C11, MIT, SIMD, deterministic) behind `-Dphysics2d=box2d|none`, wired to `ymemory` and `job_system`. Expose 2D shapes (circle, capsule, segment, polygon), bodies, joints, raycasts/overlaps, trigger events, and reflected 2D `YWORLD` components.
- **Files:** `engine/src/physics2d/{yphysics2d,physics2d_components}.{h,c}`, `physics_box2d/`, `build.zig`, tests in `test/src/physics2d/`.
- **Watch out:** Keep 2D and 3D physics completely decoupled so 2D apps can build with `-Dphysics=none -Dphysics2d=box2d` and 3D-only apps can build with `-Dphysics=jolt -Dphysics2d=none`.
- **Done when:** Box2D v3 builds across Linux/Windows/Android/Web, passes deterministic stacking/query/event tests with zero leaks, and integrates cleanly with `YWORLD` and `yundo`.

## Later / Backlog (Post-v1)

- **Vehicles:** raycast & wheeled vehicle controllers (suspension, tire friction, gears, drift) via Jolt's vehicle constraint.
- **Active ragdolls & animation blending:** physical animations, hit reactions, and smooth ragdoll ↔ keyframe clip blending.
- **Soft bodies & cloth:** Jolt soft-body simulation (flags, capes, deformable props) with GPU vertex buffer updates.
- **Robotics & RL extensions:** Featherstone articulated multi-body solver (or MuJoCo as an optional backend behind `YPHYSICS_PLUGIN`, the first choice for robotics: accurate joints and motors, a C interface, Apache 2.0), joint torque/PD actuators, contact force / IMU sensors, and GPU-batched simulation.
- **Box3D as a second 3D backend (optional):** [Box3D](https://github.com/erincatto/box3d) by the author of Box2D, C17, MIT, beside Jolt, which stays the default. For scenes with very many moving bodies.
  - **Why:** 1.3 to 8 times as fast as Jolt in two tests by others ([kiln](https://github.com/SeoJunLee-code/kiln/pull/277), [Godot Rapier](https://godot.rapier.rs/blog/v0-35-0/)); not measured here. Its library compiles with our Zig for Linux, Windows, ARM64 Linux and WebAssembly (2026-12-28); it hasn't been run.
  - **Start when:** steps 5 to 8 are done. First a trial with only bodies, shapes and rays, measured against Jolt on the PC, the phone and the Quest.
  - **Finish it only if** it is clearly faster there, and it has a public way to save and restore a world. In December 2026 it has none, so no rollback and no fast resets.
  - **Missing in it:** cloth and soft bodies, complete vehicles, real cylinders (a hull with up to 32 sides), and a finished character controller, which we would write ourselves. Meshes and its compound shape are only for static bodies; a moving body has several shapes instead.
  - **Watch out:** 128 worlds by default (we allow 1,024), making and destroying worlds needs a lock, and cooked collision files are different for each backend. Every later feature has to be written and tested twice. So keep Jolt's types out of the interfaces for joints, cooking and snapshots.
- **Minimal pure-C solver (optional):** tiny zero-C++ collision/rigid-body backend behind `YPHYSICS_PLUGIN` for ultra-constrained targets if needed.

## Decisions

- **Jolt stays the default; Box3D and MuJoCo are possible second backends** (owner, 2026-12-28): Box3D for many moving bodies, under the conditions in the backlog, MuJoCo for robotics and AI training.
- **A character is told its `velocity`, as in Godot** (owner, 2026-12-27), by its component and moved in the step, so systems on several cores can write it. A function that moves one character alone comes with networking.
- **Much is built in, and each part can be switched off** (owner, 2026-12-27): gravity, crouching, pushing, being solid, turning along. Jumping isn't: it is one line of the game, and coyote time and double jumps are three more, with `air_time`.
- **Physics of a scene is an object beside its tree** (owner, 2026-12-27): `SCENE_PHYSICS`. A game has one, a server or a simulation can step it without frames, an editor has none.
- **Colliders on the entity itself and below it, as in Unity** (owner, 2026-12-27): they form one body. Without a RigidBody or a TriggerArea they stand still. They scale with the entity.
- **`fixed_update` and `game->fixed_schedule` are separate** (owner, 2026-12-27), like `update` and `game->schedule`: one is simple, the other uses all cores.
- **Pure C plugin seam + Jolt Physics (3D)** (owner, 2026-12-25): `YPHYSICS_PLUGIN` / `YPHYSICS_WORLD` isolating Jolt behind `extern "C"`, wired to `ymemory`/`YHEAP` and `job_system`, with `-Dphysics=none` opt-out.
- **Separate 2D Physics with Box2D v3** (owner, 2026-12-25): `YPHYSICS2D_WORLD` backed by pure C11 Box2D v3 (`-Dphysics2d=box2d|none`) instead of faking 2D in 3D.
- **Two per-world determinism modes** (owner, 2026-12-25): fast fixed-step with render interpolation by default, plus cross-platform deterministic + binary snapshot/restore mode for GGPO rollback, RTS lockstep, and RL/robotics resets.
- **Core v1 → Post-v1 split** (owner, 2026-12-25): primitives/convex/mesh/compound, rigid bodies, triggers, ray/shape casts, layers, character controller, and basic joints/ragdolls in v1; vehicles, soft bodies/cloth, and robotics articulated actuators/sensors post-v1.
