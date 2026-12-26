# Threading & Job System History

Finished steps, architecture details, benchmark results, and verification matrices for YwmaaEngine's threading & job system. For the current plan and upcoming steps, see [roadmap-threading.md](roadmap-threading.md).

---

## Completed Steps

### Step 1 — Zero-Alloc Work-Stealing `job_system` v2 (Futex/Condvar, `YJOB_COUNTER`, Two Pools)

Replaced the legacy 10 ms `ythread_sleep` polling loop and per-job heap allocations in [job_system.c](../engine/src/systems/job_system.c) with a two-pool, zero-steady-state-allocation work-stealing `job_system` v2 backed by instant OS park/unpark.

- **Added:**
  - [ythread_park.h](../engine/src/core/ythread_park.h) / [ythread_park.c](../engine/src/core/ythread_park.c): inline, zero-allocation OS park/unpark primitive supporting Linux/Android `SYS_futex` (`FUTEX_WAIT_PRIVATE` / `FUTEX_WAKE_PRIVATE`), Windows `WaitOnAddress` / `WakeByAddress*` (unconditionally linking `api-ms-win-core-synch-l1-2-0` in `build.zig`), macOS/POSIX inline `pthread_mutex_t` + `pthread_cond_t` (`CLOCK_MONOTONIC` / `pthread_cond_timedwait_relative_np`), and non-blocking no-op stubs for `-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, and Web without `SharedArrayBuffer`.
  - `ythread_join(YTHREAD*)` in [ythread.h](../engine/src/core/ythread.h) and all 5 platform files (`platform_linux.c`, `platform_android.c`, `platform_macos.m`, `platform_web.c`, `platform_win32.c`) for clean, leak-free shutdown without `pthread_cancel` / `ESRCH` errors.
  - [job_system_tests.h](../test/src/core/job_system_tests.h) / [job_system_tests.c](../test/src/core/job_system_tests.c) (registered in [test/src/main.c](../test/src/main.c)) and standalone runner [test/jobs/main.c](../test/jobs/main.c) / [test/jobs/platform.c](../test/jobs/platform.c) via `zig build test-jobs` (hooked into `zig build test`).
- **Design (`job_system.h` / `job_system.c`):**
  - **Fixed 64-byte `YJOB_DESC`** with up to 32 bytes of inline payload (`YJOB_INLINE_MAX_BYTES`), typed function-pointer union (zero `void*` casts), and C/C++/`no-threads`-compatible 4-byte `YJOB_COUNTER`.
  - **Frame-Compute Pool** (up to 16 workers): per-worker PPoPP-2013 Chase-Lev `_Atomic u32` index deque + pre-allocated 2048-slot 64-byte `YJOB_DESC` slab (ABA-free push-only Treiber `remote_free_head` drained by owner via `atomic_exchange`, zero-atomic local free list) + 16384-slot lock-free Vyukov MPMC injection ring (with inline overflow fallback so jobs are never dropped) + anti-starvation global poll every 32 local pops + Dekker `seq_cst` park/unpark on `frame_park` (epoch loaded before publishing `frame_sleeping`).
  - **Background / I/O Pool** (isolated lower-priority workers, up to 4): dedicated 4096-slot Vyukov MPMC `io_queue` for `job_dispatch_io*` plus legacy High/Normal/Low priority queues and a 4096-slot `pending_results` array, waking `io_park` immediately so slow I/O never starves Frame-Compute workers.
  - **Atomic `YJOB_COUNTER` with wait-while-helping:** packs `(count : 31 | WAITER_BIT : 1)` into a single 32-bit atomic word (stack-allocatable, no `destroy()`). Workers never touch the `YJOB_COUNTER` pointer after `fetch_sub`; when `1 -> 0` observes `WAITER_BIT`, they wake `state_ptr->counter_park` (zero stack-use-after-return).
  - **`job_parallel_for(count, grain, fn, ctx, owner_tag)`:** inline fast path when `count <= grain` or single-threaded; otherwise iterative binary work-stealing split carrying a 24-byte `YJOB_PFOR_INLINE` payload inline inside `YJOB_DESC` with wait-while-helping.
  - **Per-job `owner_tag` + `job_system_quiesce(owner_tag)`:** fixed 512-slot open-addressed lock-free owner table (+ overflow bucket) tracking Frame-Compute, Background/I/O, and legacy jobs (including pending main-thread callbacks). `quiesce(0)` delegates to `job_system_drain()`.
  - **Legacy API compatibility & single-threaded fallback:** all `job_create*` / `job_system_submit` / `job_system_drain` / `job_system_is_idle` / `job_system_stop` callers (`mesh.c`, `texture_system.c`, `render_scene.c`, `engine.c`, `testbed_lib`) continue working unchanged, routed to the Background/I/O pool (plus `job_create_tagged` and optional `frame_worker_count` / `io_worker_count` / `single_threaded` config fields). Updated [systems_manager.c](../engine/src/core/systems_manager.c) to fall back cleanly to inline mode when `platform_get_processor_count() <= 1`. Fixed deprecated `()` prototypes in [test_manager.h](../test/src/test_manager.h) / [test_manager.c](../test/src/test_manager.c) for clean `-Wall -Wpedantic -Werror`.

**Measured (2026-12-25, Linux x86_64, 4 Frame-Compute + 1 Background/I/O worker unless noted):**

| Benchmark / Metric | Standalone `ReleaseSafe` | Standalone `Debug` (`YMEMORY_DEBUG=1`) | Engine `test` (`ReleaseFast`) | `-DYMEMORY_NO_THREADS` (`ReleaseSafe`) | ThreadSanitizer (`-O1 -g`) |
|---|---:|---:|---:|---:|---:|
| 10,000 tiny fork-join jobs | **7.994 ms** (0 allocs) | **7.389 ms** (0 allocs) | **14.458 ms** (0 allocs) | **0.027 ms** (0 allocs) | **17.730 ms** (0 allocs) |
| `job_parallel_for(10000, 16)` | **0.098 ms** (0 allocs) | **0.272 ms** (0 allocs) | **0.209 ms** (0 allocs) | **0.014 ms** (0 allocs) | **0.467 ms** (0 allocs) |
| Idle wakeup latency (median / max) | **2.9 µs / 10.3 µs** | **5.8 µs / 10.0 µs** | **7.1 µs / 20.4 µs** | N/A | **4.7 µs / 10.8 µs** |
| Idle CPU time over 50 ms wall (all threads) | **0.014 ms** | **0.015 ms** | **0.025 ms** | N/A | **0.021 ms** |
| Previous polling wakeup latency | ~5,000–10,000 µs | ~5,000–10,000 µs | ~5,000–10,000 µs | — | — |

*(Note: during `zig build test -Doptimize=ReleaseFast`, standalone `job_test` runs in parallel with other test targets; the sequential `zig build test-jobs` run recorded **0.432 ms** / **0.106 ms** in Debug/ReleaseSafe — exact run times vary with CPU load across parallel build steps, while allocations stayed strictly **0** in every configuration.)*

**Verification Matrix:**

| Check | Result |
|---|---|
| `zig build test-jobs` (threaded + `-DYMEMORY_NO_THREADS`, `ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`) | **9/9, 9/9, 6/6, 6/6 passed** |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **436 passed, 0 failed, 1 skipped** (+ UI pictures 27/27, UI standalone 163/163, memory tests all passing) |
| `zig build test -Doptimize=ReleaseFast` | **436 passed, 0 failed, 1 skipped** |
| ThreadSanitizer (`zig cc -fsanitize=thread -O1 -g -Wall -Wpedantic -Werror`, verified active with data-race probe) | **9/9 passed, 0 warnings, 0 data races** |
| `zig build` (Linux x86_64) | **Exited 0** |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=x86_64-windows -Daccessibility=false` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android` | **Exited 0** |

---

### Step 2 — Thread-Safe `YWORLD`, Per-Worker Command Buffers & `yworld_query_parallel`

Upgraded `YWORLD` and `SCENE_TREE` for race-free, bit-exact deterministic chunk parallelism over `job_system` v2's Frame-Compute pool, also completing Step 7 of [roadmap-scenes.md](roadmap-scenes.md) ([scenes-history.md](scenes-history.md)).

- **Added:**
  - [yworld_jobs.h](../engine/src/scene/yworld_jobs.h) / [yworld_jobs.c](../engine/src/scene/yworld_jobs.c): `yworld_query_parallel` over 16 KiB SoA chunks via `job_parallel_for` with optional `reads[]`/`writes[]` component access enforcement, smart popcount sparse-vs-dense sparse-tag dispatch, nested read-only inline fallback, seamless inline single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without `SharedArrayBuffer`, `single_threaded = true`, or uninitialized `job_system`), plus `YFIXED_STEPPER` and `yworld_step_batch` for deterministic fixed-timestep multi-world headless simulation.
  - [yworld_jobs_tests.h](../test/src/scene/yworld_jobs_tests.h) / [yworld_jobs_tests.c](../test/src/scene/yworld_jobs_tests.c) (7 tests registered in both `test/src/main.c` and `test/scene/main.c`) and `parallel_sync_parity` in [scene_sync_tests.c](../test/scene/scene_sync_tests.c).
- **Updated:**
  - [yecs.h](../engine/src/scene/yecs.h) / [yecs.c](../engine/src/scene/yecs.c): reserved `ECS_PLACEHOLDER_BIT` (`0x80000000U`) for deferred parallel spawn placeholder handles and guarded `ecs_slot_take` against collision.
  - [yworld_internal.h](../engine/src/scene/yworld_internal.h), [yworld.h](../engine/src/scene/yworld.h), [yworld.c](../engine/src/scene/yworld.c): upgraded `query_depth` to atomic (`-DYMEMORY_NO_THREADS` safe) + added `parallel_depth`; lazily allocated `YWORLD_PARALLEL_STATE` with 32 cache-line-aligned worker slots (`0` = launcher, `1..16` = Frame-Compute workers, `17..31` = atomically claimed auxiliary slots for stealing external threads) and a 4-byte inline `alloc_lock` spinlock guarding only cold-path worker block growth (zero heap-allocated `YMUTEX`, preserving arena-rewind worlds); per-worker `after_query`, `after_flush`, and compact 16-byte staged `WORKER_TAG_OP`s (single-entity and chunk-range); canonical `(chunk_index, local_seq)` barrier merge with placeholder handle resolution; safe guards rejecting `*_now`, `yworld_flush`, `yworld_tag_clear`, `yworld_component_register`, `yworld_property_set/reset`, and `yworld_trim` during parallel queries.
  - [scene_tree.c](../engine/src/scene/scene_tree.c): parallelized `transforms_update` across hierarchy-free dirty chunks and pairwise-disjoint minimal dirty root subtrees (iterative O(1)-stack parent-before-child DFS, descendant `dirty` marks staged per worker only when `render_scene` or `camera` is attached), keeping `scene_sync_update` serialized on the caller thread and preserving the single-threaded fallback.
  - [test/scene/benchmark.c](../test/scene/benchmark.c), [test/scene/engine_mock.c](../test/scene/engine_mock.c), [build.zig](../build.zig): added 100k-entity 1-thread vs. N-thread scaling benchmarks with bit-exact checksum checks, POSIX thread/time shims and `-DYMEMORY_NO_THREADS` `ymutex` stubs for standalone scene binaries, and `scene_test_nothreads` / `scene_test_debug_nothreads` targets.

**Measured (2026-12-25, Linux x86_64, `zig build scene-benchmark`, 100,000 entities, median of 31 rounds, 1 thread vs. 8 Frame-Compute workers + caller thread):**

| Case | 1 thread | 8 workers | Speedup | Checksum | Steady allocs |
|---|---:|---:|---:|---|---:|
| `yworld_query_parallel`: `position += velocity * dt` | **0.041 ms** | **0.037 ms** | **1.09x** | `MATCH` | **0** |
| `yworld_query_parallel`: without 5% sparse tag | **0.284 ms** | **0.076 ms** | **3.76x** | `MATCH` | **0** |
| `yworld_query_parallel`: move + sparse tags + `yworld_cmd_*` + flush | **0.180 ms** | **0.076 ms** | **2.36x** | `MATCH` | 1 *(cold-path worker block)* |
| `scene_tree_update`: no parents, all move (headless) | **1.253 ms** | **0.130 ms** | **9.66x** | `MATCH` | **0** |
| `scene_tree_update`: groups of 10 on 3 levels, all move (headless) | **4.182 ms** | **0.421 ms** | **9.93x** | `MATCH` | **0** |

*(Strict zero steady-state allocations — including `yworld_cmd_*`, staged sparse tags, and `yworld_flush` — is verified separately under `memory_system_lock(true)` + `yheap_lock` + `ymemory_checkpoint_end` in `yworld_jobs_zero_steady_allocs`. In the benchmark's Case 3, toggling `chunk_index < 16U` only exercises the first ~2 jobs, so one worker touched it for the first time during the measured rounds.)*

**Verification Matrix:**

| Check | Result |
|---|---|
| `zig build test-scene` (64-bit, `-DYMEMORY_NO_THREADS`, 32-bit x86 musl × `ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`) | **52/52 passed on all 6 targets** |
| ThreadSanitizer (`zig cc -fsanitize=thread -O1 -g -Wall -Wpedantic -Werror -Wno-gnu -Wno-missing-braces`) | **52/52 passed, 0 warnings, 0 data races** |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **443 passed, 0 failed, 1 skipped** (+ `test-jobs` 9/9, 9/9, 6/6, 6/6) |
| `zig build test -Doptimize=ReleaseFast` | **443 passed, 0 failed, 1 skipped** |
| `zig build` (Linux x86_64) | **Exited 0** |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android` | **Exited 0** |

---

### Step 3 — Bevy-Style Parallel Access DAG (`plugin_schedule.{h,c}`)

Implemented the standalone Bevy-style declarative parallel frame schedule in [plugin_schedule.h](../engine/src/core/plugin_schedule.h) / [plugin_schedule.c](../engine/src/core/plugin_schedule.c) (ready for future `plugin_manager` / `yplugin_sdk.h` integration) with conflict-free DAG compilation, deterministic `YWORLD` stage-barrier command merging, Debug undeclared-access checks, and zero steady-state heap allocations.

- **Added:**
  - [plugin_schedule.h](../engine/src/core/plugin_schedule.h) / [plugin_schedule.c](../engine/src/core/plugin_schedule.c): 7 declarative stages (`STAGE_INPUT` → `STAGE_RENDER_EXTRACT`), `COMPONENT_ID` and `yname` resource `reads[]`/`writes[]` declarations, `before`/`after` ordering tags (strings + `yname`), `MAIN_THREAD_ONLY` and `EXCLUSIVE_WORLD` flags, generational handles, `owner_tag` bulk removal marking only affected stages dirty, deterministic Kahn's topological sort with clear cycle diagnostics (self, 2-node, and multi-node cycles), reachability closure & transitive reduction, wave/parallelism stats, zero-alloc flat runtime dispatch over `job_system` v2's Frame-Compute pool (`job_dispatch_inline` + `YJOB_COUNTER` wait-while-helping + lock-free `main_ready_words` handoff for `MAIN_THREAD_ONLY` systems), Debug violation reporting (`plugin_schedule_set_violation_handler` + `plugin_schedule_check_{component,resource}_{read,write}`), and clean single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, `single_threaded = true`, or uninitialized `job_system`).
  - [plugin_schedule_tests.h](../test/src/core/plugin_schedule_tests.h) / [plugin_schedule_tests.c](../test/src/core/plugin_schedule_tests.c) (10 tests registered in [test/src/main.c](../test/src/main.c)) and standalone runner [test/schedule/main.c](../test/schedule/main.c) via `zig build test-schedule` (hooked into `zig build test` in [build.zig](../build.zig)).
- **Updated:**
  - [yworld_internal.h](../engine/src/scene/yworld_internal.h) & [yworld.c](../engine/src/scene/yworld.c): upgraded parallel placeholder encoding to store worker/system slot in `generation` (`((slot + 1U) << 1) | (waits_for_flush ? 1U : 0U)`) and a 31-bit `spawn_id` in `index`, lifting the 32-slot cap; added lazily allocated `YWORLD_SCHEDULE_STATE` with `yworld_schedule_{begin,system_enter,system_leave,end}` sharing `merge_command_slice` / `apply_tag_op` / `ensure_spawn_maps` / `reset_touched_slots` for canonical topological barrier merging and zero steady-state allocations; added `schedule_depth` busy guards; added Debug `tls_access_guard` component checks in `yworld_has`, `yworld_get`, `yquery_column`, and `yquery_tag_add`.
  - [yworld_jobs.c](../engine/src/scene/yworld_jobs.c): routed `yworld_query_parallel` calls made inside a parallel schedule stage into the system's dedicated schedule slot (`is_readonly = false`) so declared writes and staged commands work seamlessly without races, and wired Debug component access checks into `yworld_query_parallel`, `chunk_column_raw`, and `yquery_chunk_tag_{add,remove}`.

**Verification Matrix (2026-12-26, Linux x86_64):**

| Check | Result |
|---|---|
| `zig build test-schedule` (`ReleaseSafe`, `Debug` `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × 2) | **10/10 on all 4 targets** |
| `zig build test-scene` (64-bit, `-DYMEMORY_NO_THREADS`, 32-bit x86 musl × `ReleaseSafe` + `Debug`) | **76/76 on all 6 targets** |
| `zig build test-jobs` (threaded + `-DYMEMORY_NO_THREADS`, `ReleaseSafe` + `Debug`) | **9/9, 9/9, 6/6, 6/6 passed** |
| ThreadSanitizer (`zig cc -fsanitize=thread -O1 -g -Wall -Wpedantic -Werror -Wno-gnu -Wno-missing-braces`) | **10/10 passed, 0 warnings, 0 data races** |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **499 passed, 0 failed, 1 skipped** (+ UI standalone 164/164, UI pictures 34/34, all memory tests) |
| `zig build test -Doptimize=ReleaseFast` | **499 passed, 0 failed, 1 skipped** |
| `zig build` (Linux x86_64) | **Exited 0** |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` (`libengine.a` compiled; `emcc` linked cleanly with `EMSDK_PYTHON`) | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android` | **Exited 0** |

---

### Step 4 (Partial) — Parallel CPU Skeletal Animation Sampling (`animation_system.{h,c}`, `render_scene.c`, `scratch_arena.c`)

Parallelized per-character CPU skeletal animation evaluation (`animation_player_update`, `animation_player_pose`, and `animation_pose_matrices`) across `job_system` v2's Frame-Compute pool (`job_parallel_for`), eliminating per-instance scratch heap arrays, preserving bit-exact 1-thread vs. N-thread results, keeping zero steady-state heap allocations, and serializing all GPU skinning uploads and `RENDER_SCENE` mutations after the barrier. Jolt Physics (`physics_jolt/`), ORCA/Flow Fields (`engine/src/nav/`), and Terrain CDLOD (`plugins/terrain/`) remain pending their respective roadmaps.

- **Fixed pre-existing race in [scratch_arena.c](../engine/src/memory/scratch_arena.c):**
  - Replaced lazy non-atomic `YMUTEX` initialization (`scratch_mutex_initialized`) with an inline zero-allocation `_Atomic u32 scratch_spinlock` (acquire/release `atomic_exchange_explicit` + `pause`/`yield` backoff, matching `yworld.c`), and changed `scratch_default_size` to `_Atomic u64` in threaded builds. Eliminates cold-start data races when Frame-Compute workers acquire `scratch_arena` concurrently.
- **Added / Updated:**
  - [animation_system.h](../engine/src/systems/animation_system.h) & [animation_system.c](../engine/src/systems/animation_system.c): added `ANIMATION_JOB_OWNER_TAG` (`0x414E494D`), `ANIMATION_BATCH_DEFAULT_GRAIN` (`4`), `ANIMATION_BATCH_ITEM`, and `animation_batch_evaluate(items, count, delta_seconds, grain, owner_tag)` over `job_parallel_for`. Skeletons with `≤ 128` joints (`ANIMATION_STACK_MAX_JOINTS`) use per-worker stack buffers (~18 KiB, zero heap allocations even on cold workers); larger skeletons seamlessly fall back to thread-local `scratch_arena_begin(0)` / `scratch_allocate_aligned(..., 16)` / `scratch_arena_end()`. Preserves exact inline single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without `SharedArrayBuffer`, `single_threaded = true`, uninitialized `job_system`, or `count <= grain`).
  - [render_scene.c](../engine/src/renderer/render_scene.c): removed per-instance `pose`, `scratch_pose`, and `joint_matrices` heap arrays from `RENDER_SCENE_ANIMATION` (keeping only `skin_matrices`). Added lazily grown reusable `animation_batch` / `animation_batch_slots` arrays (0 bytes when no skinned meshes exist, 0 allocs in steady state). Refactored `scene_animations_update()` into: (1) main-thread filter (returns immediately on idle frames with zero worker wakeups), (2) parallel `animation_batch_evaluate()` pass, and (3) post-barrier serialized main-thread `skinning_joints_push()` / `skinning_geometry_push()` / `render_object_list_shape_changed()` in canonical instance order.
  - [engine.h](../engine/src/core/engine.h), [engine.c](../engine/src/core/engine.c), [systems_manager.c](../engine/src/core/systems_manager.c), & [testbed/src/main.zig](../testbed/src/main.zig): added `engine_job_threads_set/get` wired to `--job-threads=<N>` (and Android `job_threads` Intent extra) for repeatable 1-thread vs. N-thread benchmarks (`-1` = auto, `0` = inline single-threaded).
  - [animation_tests.c](../test/src/resources/animation_tests.c), [test/animation/main.c](../test/animation/main.c), & [build.zig](../build.zig): added 4 parallel animation tests (unit/edge cases + `owner_tag` quiesce, 128-character 1-vs-2-vs-4-vs-8 bit-exact determinism across `memcmp` & FNV-1a checksums for 24- and 192-joint skeletons with fading linear/step/cubic clips, cold-stack + warm-`scratch_arena` zero-steady-state-alloc tests under `memory_system_lock(true)`, and 256-character `grain=1` TSan stress + 100-character CPU scaling benchmark) plus standalone `zig build test-animation` (4 targets: `ReleaseSafe`, `Debug` `YMEMORY_DEBUG=1`, and `-DYMEMORY_NO_THREADS` × 2, hooked into `zig build test`).

**Measured (2026-12-26, Linux x86_64, 16-core host, NVIDIA GeForce RTX 3070 Laptop GPU):**

| Benchmark / Case | 1 thread (inline) | N threads | Speedup / Delta | Checksum / Result | Steady allocs |
|---|---:|---:|---:|---|---:|
| CPU batch (`ReleaseFast`, `test`): 100 chars × 24 joints | **0.288 ms** | **0.059 ms** (`8W+caller`) | **4.86x** | `MATCH` | **0** |
| CPU batch (`ReleaseFast`, `test`): 100 chars × 64 joints | **0.750 ms** | **0.132 ms** (`8W+caller`) | **5.67x** | `MATCH` | **0** |
| CPU batch (`ReleaseSafe`, `test-animation`): 100 chars × 24 joints | **0.346 ms** | **0.068 ms** (`8W+caller`) | **5.10x** | `MATCH` | **0** |
| CPU batch (`ReleaseSafe`, `test-animation`): 100 chars × 64 joints | **0.922 ms** | **0.168 ms** (`8W+caller`) | **5.48x** | `MATCH` | **0** |
| CPU batch (`Debug`, `test`): 100 chars × 24 joints | **5.995 ms** | **0.906 ms** (`8W+caller`) | **6.61x** | `MATCH` | **0** |
| CPU batch (`Debug`, `test`): 100 chars × 64 joints | **15.839 ms** | **2.602 ms** (`8W+caller`) | **6.09x** | `MATCH` | **0** |
| Full app (`ReleaseFast`, Vulkan): `--characters=100 --no-vsync --benchmark=300` | `fps=321.0`, `frame_ms` avg **2.47** / p50 **2.44** | `fps=433.7`, `frame_ms` avg **2.31** / p50 **2.21** (`13F+2IO`) | **−0.23 ms p50** (`gpu_ms=0.464`) | Identical render | **0** (291 frames) |

**Verification Matrix (2026-12-26, Linux x86_64):**

| Check | Result |
|---|---|
| `zig build test-animation` (`ReleaseSafe`, `Debug` `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × 2) | **4/4 passed on all 4 targets** |
| `zig build test-memory` (8 targets incl. `-Dmalloc`, `-DYMEMORY_NO_THREADS`, 32-bit musl × Release/Debug) | **All 8 targets passed** (`23/23, 23/23, 22/22, 25/25, 22/22, 25/25, 25/25, 25/25`) |
| ThreadSanitizer (`zig cc -fsanitize=thread -O1 -g -Wall -Wpedantic -Werror -Wno-gnu -Wno-missing-braces`) | **4/4 passed, 0 warnings, 0 data races** |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **503 passed, 0 failed, 1 skipped** (+ UI pictures 34/34, all standalone suites) |
| `zig build test -Doptimize=ReleaseFast` | **503 passed, 0 failed, 1 skipped** (+ UI pictures 34/34, all standalone suites) |
| `zig build pictures -Doptimize=ReleaseFast` (Vulkan, legacy, no-MDI, WebGPU, VR) | **PICTURES: all the same** (5/5 modes passed) |
| `zig build pictures -Doptimize=ReleaseFast -- --characters=9` (cross-mode parity) | **0 cross-mode diffs** (96/558 reported diffs were solely vs. Sponza saved PNGs / roof box) |
| `zig build` (Linux x86_64) | **Exited 0** |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` (full `emcc` link) | **Exited 0** |

### Fix — Not idle right after `job_system_quiesce` (2026-12-26)

The test "owner_tag scoped job_system_quiesce" failed in 30 of 400 runs on a very busy computer.

- **Cause:** a finished job lowered its owner's count first, then the count of all running jobs, then its `YJOB_COUNTER`. So `job_system_quiesce` could return in between: `job_system_is_idle` was still false, and the worker still had to touch the counter, which the caller may have freed by then.
- **Now** the owner's count comes last ([job_system.c](../engine/src/systems/job_system.c)). Waiting threads are woken as before.
- **Checked:** a new test asks 6,000 times whether everything is idle right after a quiesce. Without the fix that was wrong about 500 times, also on a quiet computer. With it, 800 runs of all job tests on a busy computer had no failure.
