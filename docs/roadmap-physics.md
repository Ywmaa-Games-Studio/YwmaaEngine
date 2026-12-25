# Physics Roadmap

How YwmaaEngine handles 3D and 2D physics for games, VR, networked simulations (rollback, lockstep, prediction), and headless multi-world robotics/AI training — behind clean pure-C plugin seams (`YPHYSICS_PLUGIN`, `YPHYSICS2D_PLUGIN`) with **Jolt Physics** (3D) and **Box2D v3** (2D) as defaults.

**After each finished step:** update this file (remove the finished step, record results in `docs/physics-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
YWORLD Archetype ECS (reflected via YPROPERTY_DESC)
  ├── 3D components: RigidBody, Collider, TriggerArea, CharacterController, Joint
  ├── 2D components: RigidBody2D, Collider2D, TriggerArea2D, Joint2D
  └── Fixed-timestep accumulator + smooth render interpolation (prev → curr by alpha)
        ▼
Pure C Frontend & Plugin ABI (zero-global instantiable worlds, generational handles)
  ├── YPHYSICS_WORLD / YPHYSICS_PLUGIN (3D)
  │     ├── physics_jolt (default: Jolt Physics, MIT, isolated behind extern "C")
  │     │     ymemory/YHEAP allocator · TempAllocator · job_system adapter
  │     │     JPH_CROSS_PLATFORM_DETERMINISTIC · binary SaveState / RestoreState
  │     ├── none stub (-Dphysics=none, automatic on YPLATFORM_NONE)
  │     └── future backends (minimal C solver, or Featherstone/MuJoCo robotics plugin)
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
- **Zero steady-state per-frame heap allocations:** Pre-allocated temp/contact scratch arenas (`LINEAR_ALLOCATOR` / Jolt `TempAllocator`).
- **Determinism & snapshot/restore:** Cross-platform deterministic stepping + binary state save/restore available per world.
- **Clean opt-out & portability:** `-Dphysics=none` and `-Dphysics2d=none` (automatic on `YPLATFORM_NONE`) compile physics out completely; targets Linux, Windows, macOS, Android, Quest, and WebAssembly.

## Core Design

### Generational Handles & Zero-Global Worlds

All physics objects use opaque generational handles (`{ u32 index; u32 generation; }`): `YPHYSICS_WORLD`, `YPHYS_BODY_HANDLE`, `YPHYS_SHAPE_HANDLE`, `YPHYS_JOINT_HANDLE` (and 2D equivalents). Destroying a body or world immediately invalidates stale handles cleanly.

### Fixed-Timestep & Render Interpolation

- Physics steps at a fixed `dt` (e.g., 60 Hz or 120 Hz) with a clamped frame accumulator to prevent spiral-of-death stalls.
- `YWORLD` keeps `prev_transform` and `curr_transform` for simulated bodies and blends visual `WorldTransform` by the remaining fraction `alpha`, keeping 144 Hz desktop and 72/90 Hz Quest VR smooth.

### Two Per-World Modes

| Mode | Use case | Behavior |
|---|---|---|
| **Fast Fixed-Step (default)** | Standard games, VR, single-player | Maximum throughput, same-platform reproducible, smooth render interpolation |
| **Deterministic + Snapshot** | GGPO rollback, RTS lockstep, RL/robotics resets | `JPH_CROSS_PLATFORM_DETERMINISTIC` + binary `yphysics_world_snapshot_save` / `restore` into a pre-allocated ring/arena |

### Collision Layers, Masks & Events

- 32-bit collision layer/mask filters mapped onto broadphase layers (static vs. dynamic/moving) and object layers.
- Contact and trigger callbacks push into a lock-free/bounded event queue during worker stepping and drain safely on the sim/main thread (`ENTER`, `STAY`, `EXIT`) — so gameplay handlers can mutate `YWORLD` without thread-safety bugs.

### Cooked Collision Assets & `.import` Integration

- `.import` `[sub_asset_overrides]` marks model sub-meshes as `convex`, `trimesh`, or `compound` colliders.
- `zig build assets` ([roadmap-assets.md](roadmap-assets.md)) bakes binary Jolt shape BVHs and convex hulls into `.ywmaa/cache/` and records their exact byte sizes inside `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` (zero slow runtime BVH builds on Quest/phones).

### Debug Visualization

- Optional draw hook feeds collider wireframes, contact points/normals, AABBs, raycasts, sweeps, and joint limits directly into the Renderer's debug-lines pass ([roadmap-renderer.md](roadmap-renderer.md)).

## Steps

Each step fits roughly one session.

### 1. C Frontend ABI, `none` Stub, & Jolt Backend Integration
- **Scope:** Define `YPHYSICS_PLUGIN` / `YPHYSICS_WORLD` pure-C headers, the `-Dphysics=jolt|none` build option (defaulting to `none` on `YPLATFORM_NONE`), and integrate vendored Jolt Physics (`extern "C"` wrapper) wired to `ymemory`/`YHEAP`, `LINEAR_ALLOCATOR`-backed `TempAllocator`, and `job_system`.
- **Files:** `engine/src/physics/{yphysics,yphysics_types}.{h,c}`, `physics_jolt/`, `build.zig`, tests in `test/src/physics/`.
- **Watch out:** Keep `JPH_*` compile flags identical between Jolt and wrapper units (especially `JPH_DOUBLE_PRECISION` and `JPH_CROSS_PLATFORM_DETERMINISTIC` flags). Verify zero leaks under `YMEMORY_DEBUG=1`.
- **Done when:** A minimal Jolt falling-box test passes with `ymemory` tracking, Linux/Windows/Android/Web compile cleanly, and `-Dphysics=none` builds with zero Jolt symbols.

### 2. Core Shapes, Rigid Bodies, Layers & Spatial Queries
- **Scope:** Add Box, Sphere, Capsule, Cylinder, Convex Hull, Triangle Mesh, and Compound shapes; Static, Kinematic, and Dynamic rigid bodies (mass, friction, restitution, damping, CCD, sleeping, gravity factor); 32-bit collision layers/masks; raycasts, sphere/capsule/box sweeps, and overlap queries; plus debug-line wireframe emission.
- **Files:** `engine/src/physics/yphysics.h`, `physics_jolt/jolt_backend.cpp`, tests in `test/src/physics/`.
- **Watch out:** Keep ray/sweep queries lock-safe and allocation-free (caller-provided hit arrays or fixed caps).
- **Done when:** Unit tests cover all shape types, restitution/friction/CCD/sleep, layer filtering, ray/sweep/overlap hits, and debug wireframe rendering in the testbed.

### 3. `YWORLD` ECS Sync, Fixed-Step Interpolation & Trigger Areas
- **Scope:** Add reflected `RigidBody`, `Collider`, and `TriggerArea` components (`YPROPERTY_DESC`) to `YWORLD`, fixed-step accumulator + `prev → curr` render interpolation, and thread-safe batched `ENTER`/`STAY`/`EXIT` contact and trigger event queues drained on the sim thread.
- **Files:** `engine/src/physics/physics_components.{h,c}`, `engine/src/physics/physics_sync.{h,c}`, tests in `test/src/physics/`.
- **Watch out:** Push kinematic/teleported ECS transforms *into* physics without spurious velocity spikes; never mutate ECS archetypes from inside Jolt's worker contact callbacks.
- **Done when:** Scenes save/load physics bodies cleanly in `.y_scene`, render smoothly at variable refresh rates, trigger volumes fire accurate `ENTER`/`EXIT` events, and Editor Inspector edits live body properties.

### 4. Kinematic Character Controller
- **Scope:** Wrap Jolt's `CharacterVirtual` behind `yphysics_character_*` + a `CharacterController` component: max slope limit, stair stepping, wall sliding, depenetration, moving platform attachment, crouched/standing capsule switching, and ground state/normal queries.
- **Files:** `engine/src/physics/yphysics_character.{h,c}`, `physics_jolt/jolt_character.cpp`, tests in `test/src/physics/`.
- **Watch out:** Handle steep-corner jitter, moving-platform carry without drift, and headroom check before uncrouching.
- **Done when:** Testbed character walks stairs, slopes, walls, and moving platforms smoothly in both desktop FPS and VR modes.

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
- **Watch out:** Include `TempAllocator` isolation and deterministic body/contact ordering in snapshot verification; measure snapshot size and save/restore microseconds.
- **Done when:** Rollback tests match bit-for-bit across restore/resimulate (and hook into [Networking Step 7](roadmap-networking.md)), and the 100-world headless benchmark reports step/reset throughput and peak memory.

### 8. 2D Physics (`YPHYSICS2D_WORLD` + Box2D v3)
- **Scope:** Add the pure-C `YPHYSICS2D_PLUGIN` / `YPHYSICS2D_WORLD` seam and integrate **Box2D v3** (pure C11, MIT, SIMD, deterministic) behind `-Dphysics2d=box2d|none`, wired to `ymemory` and `job_system`. Expose 2D shapes (circle, capsule, segment, polygon), bodies, joints, raycasts/overlaps, trigger events, and reflected 2D `YWORLD` components.
- **Files:** `engine/src/physics2d/{yphysics2d,physics2d_components}.{h,c}`, `physics_box2d/`, `build.zig`, tests in `test/src/physics2d/`.
- **Watch out:** Keep 2D and 3D physics completely decoupled so 2D apps can build with `-Dphysics=none -Dphysics2d=box2d` and 3D-only apps can build with `-Dphysics=jolt -Dphysics2d=none`.
- **Done when:** Box2D v3 builds across Linux/Windows/Android/Web, passes deterministic stacking/query/event tests with zero leaks, and integrates cleanly with `YWORLD` and `yundo`.

## Later / Backlog (Post-v1)

- **Vehicles:** raycast & wheeled vehicle controllers (suspension, tire friction, gears, drift) via Jolt's vehicle constraint.
- **Active ragdolls & animation blending:** physical animations, hit reactions, and smooth ragdoll ↔ keyframe clip blending.
- **Soft bodies & cloth:** Jolt soft-body simulation (flags, capes, deformable props) with GPU vertex buffer updates.
- **Robotics & RL extensions:** Featherstone articulated multi-body solver (or optional MuJoCo-style plugin behind `YPHYSICS_PLUGIN`), joint torque/PD actuators, contact force / IMU sensors, and GPU-batched simulation.
- **Minimal pure-C solver (optional):** tiny zero-C++ collision/rigid-body backend behind `YPHYSICS_PLUGIN` for ultra-constrained targets if needed.

## Decisions

- **Pure C plugin seam + Jolt Physics (3D)** (owner, 2026-12-25): `YPHYSICS_PLUGIN` / `YPHYSICS_WORLD` isolating Jolt behind `extern "C"`, wired to `ymemory`/`YHEAP` and `job_system`, with `-Dphysics=none` opt-out.
- **Separate 2D Physics with Box2D v3** (owner, 2026-12-25): `YPHYSICS2D_WORLD` backed by pure C11 Box2D v3 (`-Dphysics2d=box2d|none`) instead of faking 2D in 3D.
- **Two per-world determinism modes** (owner, 2026-12-25): fast fixed-step with render interpolation by default, plus cross-platform deterministic + binary snapshot/restore mode for GGPO rollback, RTS lockstep, and RL/robotics resets.
- **Core v1 → Post-v1 split** (owner, 2026-12-25): primitives/convex/mesh/compound, rigid bodies, triggers, ray/shape casts, layers, character controller, and basic joints/ragdolls in v1; vehicles, soft bodies/cloth, and robotics articulated actuators/sensors post-v1.
