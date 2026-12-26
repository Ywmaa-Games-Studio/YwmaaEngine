# Threading, Job System & Parallel Scheduler Roadmap

How YwmaaEngine scales across **every CPU core** on Desktop, Android (big.LITTLE), Quest 3S VR, and headless servers — combining a **zero-alloc work-stealing `job_system` v2** (two isolated pools: Frame-Compute vs. Background/I/O), a **Bevy-style automatic parallel system scheduler** (`reads[]`/`writes[]` conflict DAGs over `YWORLD` 16 KiB SoA chunks), **wide in-frame physics** (instead of a laggy async physics thread), and a **configurable 2-stage pipelined Render Thread** (`0-lag` for VR/Web, `1-frame overlapped` for throughput).

**After each finished step:** update this file (remove the finished step, record results in `docs/threading-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Main Thread (OS events, windowing, input, MAIN_THREAD_ONLY systems, STAGE_RENDER_EXTRACT)
  │
  ├──► Frame-Compute Pool (Chase-Lev work-stealing · futex/condvar wakeup · zero heap allocs · big.LITTLE cap)
  │      ├── Atomic YJOB_COUNTER (wait-while-helping) + job_parallel_for(count, grain, fn, ctx)
  │      ├── Bevy-style Parallel System DAG (plugin_schedule.c: reads[] / writes[] conflict masks)
  │      ├── YWORLD chunk parallelism (yworld_query_parallel + per-worker deterministic command buffers)
  │      ├── Wide STAGE_PHYSICS (Jolt 3D / Box2D v3 — zero extra threads, zero input lag)
  │      ├── ORCA crowd / RTS Flow Fields · CPU skeletal animation · Terrain CDLOD / Water / Destruction
  │      └── Optional parallel render prep / secondary command buffer recording
  │
  ├──► Optional Pipelined Render Thread (toggleable: 0-lag VR/Web vs. 1-frame overlapped Desktop/Mobile)
  │      └── Consumes double-buffered RENDER_EXTRACT_FRAME → RENDER_GRAPH → Vulkan / WebGPU submit
  │
  ├──► Background / I/O Pool (isolated lower-priority workers — slow I/O NEVER starves frame workers)
  │      └── Disk reads · BC7/ASTC compression · glTF/USD/Blender import · .ypak / terrain tile streaming
  │          Recast navmesh baking · Fracture cooking · Audio file streaming decode
  │
  ├──► Hard Real-Time Audio Thread (lock-free SPSC rings · zero allocs · zero locks — roadmap-audio.md)
  │
  └──► Inline Single-Threaded Fallback (-DYMEMORY_NO_THREADS, YPLATFORM_NONE, Web without SharedArrayBuffer)
```

## Constraints

- **Zero steady-state per-frame heap allocations:** Inline fixed-size job rings, atomic counters, thread-local `scratch_arena`, and per-worker command buffers — eliminating today's per-job `yallocate_aligned`/`yfree` in `job_system.c`.
- **Zero busy-spin on mobile, Quest, and idle apps:** Instant OS futex/condvar park/unpark (replacing today's **10 ms `ythread_sleep`** in `job_system.c`), respecting `engine_idle_rendering_set` and Android/Quest big.LITTLE thermal budgets.
- **Bit-exact determinism option:** Per-worker `YWORLD` command buffers merge in canonical `(worker_index, seq)` order at stage barriers, and parallel reductions/sorts use deterministic tie-breaking so RTS lockstep, GGPO rollback, and robotics/RL sims match across core counts.
- **Strict OS & GPU thread ownership:** OS windowing/input stay `MAIN_THREAD_ONLY`; Vulkan/WebGPU queue submission stays serialized on the Render Thread (or Main Thread in 0-lag mode); the real-time audio callback never touches `job_system` or `ymemory`.
- **Graceful single-threaded fallback:** Identical API compiles and executes inline on `YPLATFORM_NONE` and Web without `SharedArrayBuffer`.
- **Scoped quiesce for plugin hot-reload:** `job_system_quiesce(owner_tag)` drains only the reloading plugin's jobs ([roadmap-plugins.md](roadmap-plugins.md)) without stalling unrelated background I/O.

## How it works now

| Part | What it does |
|---|---|
| [job_system.h](../engine/src/systems/job_system.h), [job_system.c](../engine/src/systems/job_system.c), [ythread_park.h](../engine/src/core/ythread_park.h) & [ythread_park.c](../engine/src/core/ythread_park.c) | **v2 complete** ([threading-history.md](threading-history.md)): two isolated pools (**Frame-Compute** Chase-Lev work-stealing with 64-byte inline `YJOB_DESC` descriptors + lock-free Vyukov MPMC injection ring, vs. lower-priority **Background/I/O** pool for v2 I/O + legacy async asset loads), instant OS futex / `WaitOnAddress` / condvar park/unpark (~3–15 µs wakeup, ~0.02 ms CPU per 50 ms idle), wait-while-helping 4-byte atomic `YJOB_COUNTER`, `job_parallel_for`, per-job `owner_tag` + `job_system_quiesce`, clean `ythread_join` shutdown, and inline single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without `SharedArrayBuffer`) |
| [yworld.h](../engine/src/scene/yworld.h), [yworld_jobs.h](../engine/src/scene/yworld_jobs.h) & [scene_tree.h](../engine/src/scene/scene_tree.h) | **Parallel-ready** ([threading-history.md](threading-history.md), [scenes-history.md](scenes-history.md)): atomic `query_depth`/`parallel_depth`/`schedule_depth`, lazy per-worker & per-schedule-system command buffers and staged sparse tags merged deterministically in canonical order with placeholder spawn resolution (slot in `generation`, 31-bit `spawn_id`), `yworld_query_parallel` over 16 KiB SoA chunks via `job_parallel_for` (with `reads[]`/`writes[]` checks, inline schedule-slot routing, and inline single-threaded fallback), parallel `scene_tree_update` across flat chunks & disjoint minimal dirty root subtrees (serialized `RENDER_SCENE` sync), plus `YFIXED_STEPPER` / `yworld_step_batch` for multi-world headless sims |
| [plugin_schedule.h](../engine/src/core/plugin_schedule.h) & [plugin_schedule.c](../engine/src/core/plugin_schedule.c) | **v1 complete** ([threading-history.md](threading-history.md)): standalone Bevy-style parallel frame schedule across all 7 stages (`STAGE_INPUT` → `STAGE_RENDER_EXTRACT`) with `COMPONENT_ID` and `yname` resource `reads[]`/`writes[]`, `before`/`after` ordering tags, `MAIN_THREAD_ONLY` / `EXCLUSIVE_WORLD` flags, `owner_tag` bulk removal for hot-reload, Kahn's topo sort + cycle detection + transitive reduction, zero-steady-state-allocation dispatch across `job_system` v2's Frame-Compute pool, deterministic `YWORLD` stage-barrier command merging, Debug undeclared-access detection, and inline single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, `single_threaded = true`) |
| [ymemory.h](../engine/src/core/ymemory.h), [small_blocks.c](../engine/src/memory/small_blocks.c), [scratch_arena.h](../engine/src/memory/scratch_arena.h) | Per-thread small-block caches with lock-free cross-thread frees and thread-local `scratch_arena` (inline spinlock + atomic chunk size, TSan-clean) |
| [animation_system.h](../engine/src/systems/animation_system.h), [animation_system.c](../engine/src/systems/animation_system.c) & [render_scene.c](../engine/src/renderer/render_scene.c) | **Parallel CPU sampling complete** ([threading-history.md](threading-history.md)): `animation_batch_evaluate` across `job_system` v2's Frame-Compute pool (`job_parallel_for`, `ANIMATION_JOB_OWNER_TAG`), per-worker stack (`≤ 128` joints) / `scratch_arena` (`> 128` joints) scratch buffers, zero steady-state heap allocations, bit-exact 1-thread vs. N-thread results, serialized post-barrier GPU skinning pushes, and inline single-threaded fallback (`--job-threads=0`, `single_threaded = true`, `-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without `SharedArrayBuffer`) |
| [render_extract.h](../engine/src/renderer/render_extract.h), [render_extract.c](../engine/src/renderer/render_extract.c), [renderer_frontend.c](../engine/src/renderer/renderer_frontend.c) & [render_scene.h](../engine/src/renderer/render_scene.h) | **Double-buffered `STAGE_RENDER_EXTRACT` & Render Thread complete** ([threading-history.md](threading-history.md)): 2-slot `MEMORY_TAG_ENGINE` `RENDER_EXTRACT_FRAME` snapshots (object list with stable `u64 source_id`, incremental dirty-unit `RENDER_MATERIAL_BUFFER`, lights, debug lines, skinning, UI layers, graphics settings, `PICK_PACKET_DATA`), frame-fenced `RENDER_RETIRE_QUEUE`, zero steady-state heap allocations, `ythread` + `ythread_park` Render Thread (`--render-thread=auto\|on\|off`, Android Intent `render_thread`, `engine_render_thread_mode_set/get`) with topology-aware `auto` (`p_core_count >= 3` on heterogeneous CPUs, resolving `2P+6E` Mali-G610 phones to `0-lag`), P-core pinning when overlapped on heterogeneous CPUs, `0-lag` inline (default on OpenXR VR, Web, `-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, single-core) and `1-frame overlapped` modes, clean quiesce on resize/rebuild/swap/capture/shutdown, and Main-Thread `render_view_pick_flush_events()` |
| [cpu_topology.h](../engine/src/platform/cpu_topology.h) & [cpu_topology.c](../engine/src/platform/cpu_topology.c) | **Cross-platform hybrid PC + big.LITTLE CPU topology & core budgeting complete** ([threading-history.md](threading-history.md)): detects P-core vs. E-core counts, clusters, and affinity masks across Linux/Android sysfs (`cpu_capacity`, `cpuinfo_max_freq`, Intel hybrid PMU `cpu_core`/`cpu_atom`, AMD ACPI CPPC `highest_perf`), Windows (`GetLogicalProcessorInformationEx` `EfficiencyClass`), macOS (`hw.perflevel*` + QoS), and Web/`YPLATFORM_NONE` fallbacks; sizes and pins `job_system` v2's Frame-Compute (P-cores) and Background/I/O (E-cores when available) pools and respects OpenXR headset worker caps (`4 Frame + 1 I/O`) |
| [thread_profiler.h](../engine/src/core/thread_profiler.h), [thread_profiler.c](../engine/src/core/thread_profiler.c), [panel_profiler.h](../editor_lib/src/panel_profiler.h) & [panel_profiler.c](../editor_lib/src/panel_profiler.c) | **Zero-alloc thread profiler tracks & UI complete** ([threading-history.md](threading-history.md)): static BSS 22 cache-line-aligned tracks (Main, Render, Frame W0–W15, I/O W0–W3) with 120-frame rolling history, burst-batched job timing, steal counts, and continuous idle-park ratio; reported in `[PERF]` / `[PERF][THREADS]` logs and in the Editor docked Profiler pane + UI-agnostic **`F10`** overlay (Editor & Testbed, `profiler` console command) |
| [build.zig](../build.zig) (`test-tsan`, `test-determinism`) & [threading_determinism_tests.c](../test/src/core/threading_determinism_tests.c) | **Race & Determinism CI complete** ([threading-history.md](threading-history.md)): `zig build test-tsan` runs `-fsanitize=thread -O1 -g -Wall -Wpedantic -Werror` across all 8 multithreaded standalone suites (including TSan-instrumented `libjolt_tsan.a`); `zig build test-determinism` verifies CPU topology/budgeting, bit-exact 1T == 2W == 4W == 8W checksums across `YWORLD` + `plugin_schedule` + `scene_tree` + `animation_batch_evaluate` + Jolt `yphysics` (with `PFN_DETERMINISM_EXTRA_STAGE` hook for future nav/terrain), and combined zero-spin idle across `job_system` + Render Thread |

## Core Design

### Two-Pool Work-Stealing `job_system` v2 (Frame-Compute vs. Background/I/O)

- **Frame-Compute Pool (short sub-ms frame work):**
  - Per-worker **Chase-Lev work-stealing deque** with fixed-capacity inline 64-byte job descriptors (zero heap allocation).
  - **OS futex/condvar instant wakeup** (`Linux futex`, `Windows WaitOnAddress`, `macOS/POSIX condvar`) — zero 10 ms polling lag and zero busy-spin when idle.
  - **Atomic `YJOB_COUNTER` with wait-while-helping:** waiting threads execute queued/stolen jobs while awaiting a counter instead of stalling or deadlocking nested fan-outs.
  - **`job_parallel_for(count, grain, fn, ctx)`:** splits ranges cleanly across workers (with inline single-threaded execution when `count <= grain` or threading is disabled).
  - **Per-job `owner_tag`:** enables `job_system_quiesce(owner_tag)` for live plugin hot-reload ([roadmap-plugins.md](roadmap-plugins.md)).
- **Background / I/O Pool (long blocking work):**
  - Separate lower-priority worker threads for disk I/O, glTF/USD/Blender import, BC7/ASTC compression, terrain tile streaming, Recast baking, fracture cooking, and audio stream decoding — **slow I/O can never starve Frame-Compute workers**.

### Bevy-Style Automatic Parallel System Scheduler (`reads[]` / `writes[]` DAG)

Builds directly on the declarative stages from [roadmap-plugins.md](roadmap-plugins.md#declarative-frame-schedule-stages--ordering-bevy-style):

- Every system registered into a stage declares:
  - `reads[]` / `writes[]` — `COMPONENT_ID` and named plugin-service/resource tokens
  - Optional `before` / `after` ordering tags
  - Optional `MAIN_THREAD_ONLY` flag (OS windowing, Wayland/Win32/Cocoa calls, input polling)
- On load/reload, `plugin_schedule.c` builds a **static conflict-free DAG per stage** and dispatches non-conflicting systems simultaneously across the Frame-Compute pool (alongside intra-system `yworld_query_parallel` over 16 KiB SoA chunks).
- Debug builds assert undeclared component/resource accesses to catch data races early.
- **Deterministic structural edits:** parallel workers write spawns/despawns/adds/removes into **per-worker command buffers**, merged in canonical `(worker_index, seq)` order at the stage barrier.

### Physics Threading: Wide `STAGE_PHYSICS` vs. Godot's Async Physics Thread

- **Deliberately skipped — Godot's separate async physics thread:** Running physics asynchronously on its own decoupled thread adds **+1 frame of input-to-physics latency**, forces double-buffered body state, breaks mid-frame synchronous raycasts, and complicates lockstep/rollback determinism.
- **Chosen — Wide in-frame `STAGE_PHYSICS`:** Jolt Physics (`roadmap-physics.md`) and Box2D v3 execute wide across the Frame-Compute pool *inside* `STAGE_PHYSICS` (spinning up **zero** private threads to prevent oversubscription). Result: all cores used, **zero extra latency**, safe synchronous raycasts immediately after `STAGE_PHYSICS`, and bit-exact determinism.

### Configurable 2-Stage Pipelined Render Thread (0-Lag VR vs. 1-Frame Throughput)

- **Compact `STAGE_RENDER_EXTRACT` (not Godot's `CommandQueueMT`):** Instead of serializing thousands of fine-grained render API calls across a lock/ring, `STAGE_RENDER_EXTRACT` copies a tight double-buffered snapshot (`RENDER_EXTRACT_FRAME`) of dirty `RENDER_SCENE` transforms, visibility, lights, camera matrices, and UI draw lists.
- **Skip Unreal's 3rd RHI Thread:** YwmaaEngine's `RENDER_DEVICE` RHI is thin and Vulkan Bindless MDI / GPU culling keeps draw call count low; a 3rd thread would add 1–2 frames of latency for minimal gain.
- **Two runtime modes (one renderer codebase):**
  - **0-Lag Mode (default on OpenXR VR, Web, single-thread debug):** Extract → `RENDER_GRAPH` → submit runs inside the same frame for minimal motion-to-photon latency.
  - **1-Frame Pipelined Mode (multi-core Desktop & Mobile throughput):** After `STAGE_RENDER_EXTRACT`, the dedicated Render Thread records & submits **Frame N** in parallel with **Frame N+1** CPU simulation (ECS, physics, AI, terrain, water).

### Alignment Cautions Across Subsystems

Every subsystem and plugin roadmap should respect these rules so future work slots cleanly into this model:

- **No raw `YWORLD` mutation inside worker callbacks:** Jolt contact callbacks, audio callbacks, and parallel `yworld_query_parallel` loops must push to bounded thread-local/SPSC event or command buffers drained at the next stage barrier.
- **No unsynchronized global mutable state in plugins:** Keep plugin state inside per-world context structs or declare explicit `writes[]` resource tokens on scheduled systems ([roadmap-plugins.md](roadmap-plugins.md)).
- **Tag every submitted job with `owner_tag`:** Required so live plugin hot-reload can drain only that plugin's jobs cleanly.
- **No private worker pools inside third-party libs:** Jolt, Box2D, Recast, meshoptimizer, and codec workers must adapt onto `job_system` v2 to avoid oversubscribing cores.
- **Keep `STAGE_RENDER_EXTRACT` strictly read-only on `YWORLD`:** Game/ECS simulation never mutates GPU buffers or holds raw GPU pointers; GPU resource destruction goes through the frame-fenced retirement queue.
- **Never allocate/lock on the audio thread or call OS window APIs off the Main Thread.**

## Steps

Each step fits roughly one session. Finished steps and benchmarks: [threading-history.md](threading-history.md).

### 4. Subsystem Pool Adapters (Jolt Physics, ORCA/Flow Fields, Animation & Terrain)
- **Scope:** Wire Jolt Physics (`JPH::JobSystem` adapter, [roadmap-physics.md](roadmap-physics.md)), RTS Flow Fields & ORCA crowd avoidance ([roadmap-navigation.md](roadmap-navigation.md)), CPU skeletal animation sampling (`animation_system.c` — **done**, see [threading-history.md](threading-history.md)), and Terrain CDLOD/erosion (`roadmap-terrain.md`) directly onto `job_system` v2's Frame-Compute pool (`job_parallel_for`), with zero extra worker threads spawned by third-party libraries. **Status (2026-12-26):** CPU skeletal animation sampling is **complete and verified** (`animation_batch_evaluate` + `render_scene.c`, 4.86x–5.67x pure CPU speedup, 0 steady-state allocs, TSan-clean, bit-exact 1-vs-N). Jolt Physics is implemented as standalone `physics_jolt` (`yphysics.h`) and covered by `test-determinism` and `test-tsan`, while `engine/src/nav/` and `plugins/terrain/` do not exist yet and await their respective roadmaps.
- **Files:** `engine/src/systems/animation_system.{h,c}` & `engine/src/renderer/render_scene.c` (**done**); `engine/src/nav/ynav_jobs.c`, `plugins/terrain/src/terrain_jobs.c` (pending their roadmaps).
- **Watch out:** Verify Jolt contact/trigger callbacks push exclusively to bounded event rings drained in `STAGE_POST_PHYSICS`. Test big.LITTLE phone/Quest frame times to confirm no oversubscription regressions.
- **Done when:** A combined scene with Jolt bodies, 100 animated characters, and 2,000 ORCA agents scales across cores cleanly with zero extra OS threads beyond YwmaaEngine's two pools.

## Later / Backlog (Post-v1)

- **Parallel Vulkan secondary command buffer recording:** Split large non-MDI draw passes across Frame-Compute workers only if single-thread recording ever bottlenecks.
- **Async Vulkan transfer queue:** Stream terrain tiles, textures, and geometry uploads on a dedicated DMA transfer queue without stalling graphics.
- **Fiber-based job yielding (Naughty Dog style):** Only if complex nested mid-function waits ever outgrow `YJOB_COUNTER` wait-while-helping.
- **WebAssembly `SharedArrayBuffer` worker pool:** Opt-in browser multithreading when the host serves COOP/COEP headers.

## What other engines do

| Engine | Approach | Worth taking / Skipping |
|---|---|---|
| **Bevy** | `ComputeTaskPool` / `IoTaskPool` + automatic `reads`/`writes` parallel ECS DAG + `Extract` → pipelined Render World | **Take:** two-pool split, `reads[]`/`writes[]` parallel DAG, deterministic `Commands` flush, `Extract` split |
| **Unreal Engine** | TaskGraph + Game Thread → Render Thread (`r.OneFrameThreadLag`) → 3rd RHI Thread | **Take:** configurable 1-frame render overlap & task graph; **Skip:** 3rd RHI thread (unneeded over thin RHI/MDI) |
| **Godot 4** | Separate async Physics Thread + `CommandQueueMT` Render Thread + `WorkerThreadPool` | **Skip:** async physics thread (+1 frame lag, sync raycast issues) & chatty `CommandQueueMT` (use compact extract snapshot) |
| **Naughty Dog / The Machinery** | Zero-alloc work-stealing job counters with wait-while-helping + strict core utilization | **Take:** inline zero-alloc counters & wait-while-helping (fibers deferred to post-v1) |

## Decisions

- **Two-pool work-stealing `job_system` v2 over current polling queue** (2026-12-25): Frame-Compute pool (Chase-Lev, futex/condvar wakeup, inline zero-alloc `YJOB_COUNTER`, `job_parallel_for`) isolated from Background/I/O pool, with inline single-threaded fallback on Web/no-SAB and `YPLATFORM_NONE`.
- **Bevy-style `reads[]`/`writes[]` parallel DAG inside `plugin_schedule.c`** (2026-12-25): automatic inter-system and intra-system (`yworld_query_parallel`) parallelism with canonical deterministic per-worker `YWORLD` command buffer merging.
- **Wide in-frame `STAGE_PHYSICS`, not Godot's async physics thread** (2026-12-25): Jolt/Box2D run wide on the Frame-Compute pool with zero extra latency, synchronous raycasts, determinism, and zero thread oversubscription.
- **Configurable 2-stage Pipelined Render Thread (skip Unreal's 3rd RHI thread)** (2026-12-25): compact double-buffered `STAGE_RENDER_EXTRACT` snapshot with `0-lag` mode (OpenXR VR, Web, debug) and `1-frame overlapped` mode (Desktop/Mobile throughput).
