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

---

### Step 5 — Double-Buffered `STAGE_RENDER_EXTRACT` & Configurable Pipelined Render Thread (`--render-thread=auto|on|off`)

Implemented compact double-buffered `RENDER_EXTRACT_FRAME` snapshotting and a configurable `ythread` + `ythread_park` Render Thread supporting both **`0-lag` inline** (default on OpenXR VR, Web, `-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, and single-core hosts) and **`1-frame overlapped`** (multi-core Desktop & Mobile throughput).

- **Added:**
  - [render_extract.h](../engine/src/renderer/render_extract.h) / [render_extract.c](../engine/src/renderer/render_extract.c): 2-slot `MEMORY_TAG_ENGINE` double-buffered `RENDER_EXTRACT_FRAME` (object list with stable `u64 source_id` & incremental copy, incremental dirty-unit `RENDER_MATERIAL_BUFFER` via `material_buffer_next_change`, directional + point lights, debug lines, skinning joint/chunk arrays, UI draw layers, graphics settings, `PICK_PACKET_DATA`), growable per-slot `LINEAR_ALLOCATOR` arena, bounded 256-entry frame-fenced `RENDER_RETIRE_QUEUE`, zero-spin `ythread_park` Render Thread loop with completion ordering (`slot_state = FREE` → `completed_seq = seq` → `wake_all(&done_park)`), thread-local `tls_active_extract` / `tls_is_render_thread`, and inline fallback under `-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, and Web.
  - [render_extract_tests.h](../test/src/renderer/render_extract_tests.h) / [render_extract_tests.c](../test/src/renderer/render_extract_tests.c) (7 tests: mode resolution, 500-frame handoff & poisoned-source isolation, `source_id` & incremental copy, zero steady-state allocs under `memory_system_lock(true)`, `RENDER_RETIRE_QUEUE`, zero-spin idle park + 20× restart/join, 1000-frame contention stress) and standalone runner [test/render_extract/main.c](../test/render_extract/main.c) via `zig build test-render-extract` (4 targets, hooked into `zig build test`).
- **Updated:**
  - [render_objects.h](../engine/src/renderer/render_objects.h) / [render_objects.c](../engine/src/renderer/render_objects.c): monotonic `u64 source_id` assigned on first `render_object_list_begin()`.
  - [renderer_types.inl](../engine/src/renderer/renderer_types.inl), [render_view_pick.h](../engine/src/renderer/views/render_view_pick.h) / [render_view_pick.c](../engine/src/renderer/views/render_view_pick.c): replaced `pick_dirty` with `_Atomic u64 pick_request_seq` + RT-owned `handled_pick_seq`, snapshotted camera/viewport/pointer/seq into `PICK_PACKET_DATA`, made `on_render()` read exclusively from `packet_data`, published hover ID atomically with Main-Thread `render_view_pick_flush_events()` (plus `#else` stub under `YPLATFORM_WEB`).
  - [render_view_world.c](../engine/src/renderer/views/render_view_world.c) & [render_view_ui.c](../engine/src/renderer/views/render_view_ui.c): switched `synced_list` pointer → `u64 synced_list_id`, moved projection-change/`hiz_history` reset and `ui_drawer_prepare()` from `on_packet_build()` → `on_prepare()`, replaced `static GEOMETRY_DISTANCE distances[]` with `SCRATCH_SCOPE` (`scratch_arena`) and `static u32 caster_indices[]` with `data->shadow_caster_indices`, and read `shadow_material_revision` from `active_extract->materials.shadow_revision`.
  - [light_system.h](../engine/src/systems/light_system.h) / [light_system.c](../engine/src/systems/light_system.c), [material_system.h](../engine/src/systems/material_system.h) / [material_system.c](../engine/src/systems/material_system.c), [skinning.h](../engine/src/renderer/skinning.h) / [skinning.c](../engine/src/renderer/skinning.c), [debug_lines.h](../engine/src/renderer/debug_lines.h) / [debug_lines.c](../engine/src/renderer/debug_lines.c): added extract snapshot helpers and routed Render-Thread getters through `render_extract_active_get()`, with cold-path RT flushes on resource/material/geometry/skinning mutations.
  - [renderer_picture.c](../engine/src/renderer/renderer_picture.c): atomic `pending` cleared after PNG write and buffer destroy; `renderer_picture_save()` flushes any in-flight Render Thread frame first so earlier frames never hijack a pending capture.
  - [logger.c](../engine/src/core/logger.c): inline `_Atomic u32 log_spinlock` around `platform_console_write()` + `append_to_log_file()`.
  - [renderer_frontend.h](../engine/src/renderer/renderer_frontend.h) / [renderer_frontend.c](../engine/src/renderer/renderer_frontend.c): `STAGE_RENDER_EXTRACT`, `renderer_render_thread_flush()`, `renderer_render_thread_is_overlapped()`, atomic `presented_frames` & `resources_revision`, inline `stats_lock` (with `u32*` signature in no-threads builds), synchronous Main-Thread fallback for `resizing`, `render_flag_changed`, `take_main_sync`, `renderer_picture_is_pending()`, secondary windows (`window_count > 0`), 3D UI panels (`panel_count > 0`), XR, or `ZERO_LAG`, and `render_thread=0-lag|1-frame` in `[PERF]`.
  - [engine.h](../engine/src/core/engine.h) / [engine.c](../engine/src/core/engine.c), [testbed/src/main.zig](../testbed/src/main.zig), [editor/src/main.zig](../editor/src/main.zig): `engine_render_thread_mode_set/get(u32)` (`0=auto, 1=on, 2=off`), `--render-thread=auto|on|off` CLI flag + Android Intent extra `render_thread`, `last_presented_frames` delta tracking for `drawn_frames`, and clean RT flush + pick event flush before rebuild, backend swap, and shutdown.
- **Bugs caught & fixed during verification:**
  - `render_view_world.c`: `SCRATCH_ARENA_SCOPE` → `SCRATCH_SCOPE` and `scratch_arena_end(&scratch)` → `scratch_arena_end(scratch)`.
  - `renderer_picture.c` / `renderer_frontend.c`: flushing in-flight RT frames in `renderer_picture_save()` and running pending captures synchronously eliminated `--render-thread=on` screenshot races (`sun-turned`, `box-added`, `box-moved`).
  - `render_extract.c`: preserving full `opaque_indices` / `transparent_indices` source capacity when copying packets fixed VR SEGV when OpenXR re-runs `render_view_world_packet_cull()` after acquiring the headset pose.
  - `renderer_frontend.c` / `render_view_pick.c`: fixed `rf_stats_lock` no-threads pointer type and `YPLATFORM_WEB` unused vars / missing `render_view_pick_flush_events()` stub.

**Measured (2026-12-26, Linux x86_64, 16-core host, NVIDIA GeForce RTX 3070 Laptop GPU, `ReleaseFast --no-vsync --benchmark=300`):**

| Scene | Mode | `frame_ms` avg / p50 / p95 / p99 | `cpu_render_ms` | `gpu_ms` | Avg delta | Steady allocs (291 frames) |
|---|---|---:|---:|---:|---:|---:|
| `--characters=100` | `0-lag` (`off`) | 2.48 / 2.38 / 3.40 / 3.59 | 1.768 | 0.472 | — | **0** |
| `--characters=100` | `1-frame` (`on`) | **1.94 / 1.75 / 2.79** / 4.35 | 1.738 | 0.474 | **−21.8%** | **0** |
| `--meshes=1000` | `0-lag` (`off`) | 2.83 / 2.78 / 3.42 / 4.01 | 2.630 | 0.895 | — | **0** |
| `--meshes=1000` | `1-frame` (`on`) | **2.17 / 2.01 / 3.05 / 3.26** | 1.979 | 0.737 | **−23.3%** | **0** |
| `--cubes=100000` | `0-lag` (`off`) | 2.42 / 2.32 / 3.17 / 3.33 | 1.881 | 0.545 | — | **0** |
| `--cubes=100000` | `1-frame` (`on`) | **2.01 / 1.85 / 2.88** / 4.34 | 1.851 | 0.557 | **−16.9%** | **0** |

**Verification Matrix (2026-12-26, Linux x86_64):**

| Check | Result |
|---|---|
| `zig build test-render-extract` (`ReleaseSafe`, `Debug` `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × 2) | **7/7 on all 4 targets** (idle CPU over 50 ms: 0.025–0.051 ms) |
| ThreadSanitizer (`zig cc -fsanitize=thread -O1 -g -Wall -Wpedantic -Werror -Wno-gnu -Wno-missing-braces`) | **7/7 passed, 0 warnings, 0 data races** (idle CPU: 0.037 ms) |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **554 passed, 0 failed, 1 skipped** (idle CPU: 0.018 ms; + all standalone suites) |
| `zig build test -Doptimize=ReleaseFast` | **554 passed, 0 failed, 1 skipped** (+ all standalone suites) |
| `zig build pictures -Doptimize=ReleaseFast -- --render-thread=off` (Vulkan, legacy, no-MDI, WebGPU, VR) | **PICTURES: all the same** (`8.7s / 8.5s / 8.1s / 6.2s / 37.3s`) |
| `zig build pictures -Doptimize=ReleaseFast -- --render-thread=on` (Vulkan, legacy, no-MDI, WebGPU, VR) | **PICTURES: all the same** (`8.2s / 8.5s / 8.5s / 6.5s / 37.3s`) |
| `--stress-rebuild=20` (`--render-thread=on`) | `STRESS_REBUILD_RESULT count=20 failures=0 max_leaked=0` |
| `--stress-swap=10` (`--render-thread=on`) | `STRESS_SWAP_RESULT count=10 failures=0 max_leaked=0` |
| `zig build` (Linux x86_64) | **Exited 0** |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` (full `emcc` link) | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android` | **Exited 0** |

**Measured (2026-12-26, Android `23090RA98G`, 8 cores, Mali-G610 MC4, Vulkan, `ReleaseFast --es no_vsync 1 --es benchmark 300`):**

| Scene | Mode | `frame_ms` avg / p50 / p95 / p99 | `cpu_render_ms` | `gpu_ms` | `fps` | Avg delta | Steady allocs (291 frames) |
|---|---|---:|---:|---:|---:|---:|---:|
| `characters=100` | `0-lag` (`off`) | **20.87 / 20.83 / 22.16 / 22.58** | 17.301 | 20.269 | 48.0 | — | **0** |
| `characters=100` | `1-frame` (`on`) | 22.68 / 22.59 / 24.53 / 25.28 | 22.034 | 22.770 | 44.0 | +8.7% | **0** |
| `meshes=1000` | `0-lag` (`off`) | **45.36 / 45.29 / 46.39 / 46.62** | 43.022 | 44.481 | 22.0 | — | **0** |
| `meshes=1000` | `1-frame` (`on`) | 46.12 / 46.04 / 47.45 / 47.76 | 45.474 | 45.940 | 22.0 | +1.7% | **0** |
| `cubes=100000` | `0-lag` (`off`) | **27.30 / 27.32 / 28.28 / 28.43** | 42.935 | 26.013 | 36.0 | — | 7 *(cold load)* |
| `cubes=100000` | `1-frame` (`on`) | 28.67 / 28.60 / 31.12 / 31.68 | 26.894 | 25.079 | 35.0 | +5.0% | **0** |

*(On Mali-G610 MC4, all three testbed stress scenes are **GPU-bound** — `gpu_ms` accounts for ~90–98% of `frame_ms` — so overlapping CPU work yields no FPS gain here and adds ~0.8–1.8 ms of Render Thread handoff/scheduling overhead (`characters=100` `on` also saw `post=4.67` vs `2.70 ms`, `draws=24` vs `11`, and `cubes=100000` `off` finished async Sponza loading mid-run: `textures=1` vs `84`). Keep `--render-thread=auto` and revisit P-core placement during Step 6 big.LITTLE core budgeting.)*

---

### Step 6 — Hybrid PC + Big.LITTLE Core Budgeting, Thread Profiler Tracks & Race/Determinism CI

Implemented cross-platform hybrid PC + mobile big.LITTLE CPU topology detection and worker core budgeting, zero-allocation per-thread profiler tracks (`[PERF]` / `[PERF][THREADS]` + Editor pane / `F10` overlay), first-class `zig build test-tsan` across all 8 multithreaded standalone suites (including TSan-instrumented Jolt), and automated `zig build test-determinism` covering multi-subsystem bit-exact 1-vs-N determinism and combined zero-spin idle verification.

- **Added:**
  - [cpu_topology.h](../engine/src/platform/cpu_topology.h) / [cpu_topology.c](../engine/src/platform/cpu_topology.c): placed in `engine/src/platform/` to cover both hybrid PC CPUs and Android/Quest big.LITTLE SoCs. Detects P-core vs. E-core counts, clusters, heterogeneity (`< 80%` capacity/perf ratio threshold), and core affinity masks via Linux/Android sysfs (`cpu_capacity`, `cpuinfo_max_freq`, Intel hybrid PMU `cpu_core`/`cpu_atom`, AMD ACPI CPPC `highest_perf`), Windows (`GetLogicalProcessorInformationEx` `EfficiencyClass`), macOS (`hw.perflevel*` + QoS), and graceful Web/`YPLATFORM_NONE` fallbacks.
  - [thread_profiler.h](../engine/src/core/thread_profiler.h) / [thread_profiler.c](../engine/src/core/thread_profiler.c): zero-allocation static BSS telemetry with 22 cache-line-aligned tracks (Main `0`, Render `1`, Frame W0–W15 `2..17`, I/O W0–W3 `18..21`), 120-frame rolling history, burst-batched job timing, steal counts, and continuous `park_since_ns` idle-park ratio.
  - [panel_profiler.h](../editor_lib/src/panel_profiler.h) / [panel_profiler.c](../editor_lib/src/panel_profiler.c): UI-agnostic (`ui/gui.h`) thread profiler panel with `ui_paint_list_begin` / `ui_custom_canvas` (`ywmaa_ui`) and `igPlotLines_FloatPtr` (`imgui_ui`) sparklines, zero heap allocations.
  - [threading_determinism_tests.h](../test/src/core/threading_determinism_tests.h), [threading_determinism_tests.c](../test/src/core/threading_determinism_tests.c) (including `PFN_DETERMINISM_EXTRA_STAGE` hook for future nav/terrain), and standalone runner [test/determinism/main.c](../test/determinism/main.c) (registered in [test/src/main.c](../test/src/main.c)).
- **Updated:**
  - [job_system.h](../engine/src/systems/job_system.h), [job_system.c](../engine/src/systems/job_system.c), [systems_manager.c](../engine/src/core/systems_manager.c): added `pin_frame_workers`, `pin_io_workers`, `frame_affinity`, and `io_affinity` to `JOB_SYSTEM_CONFIG`, applied affinity/QoS on worker startup, computed budgets from `cpu_topology_get()` + `cpu_topology_compute_budget()`, logged `[CPU] Topology: ...`, and instrumented burst checkpoints (every 32 Frame jobs / 8 I/O jobs), steals, and `park_begin/end` around `ythread_park_wait`.
  - [render_extract.h](../engine/src/renderer/render_extract.h), [render_extract.c](../engine/src/renderer/render_extract.c), [renderer_frontend.c](../engine/src/renderer/renderer_frontend.c), [engine.c](../engine/src/core/engine.c): added `render_extract_resolve_mode_for_topology()` so on heterogeneous CPUs `AUTO` requires `p_core_count >= 3` for `1-frame overlapped` (resolving `2P+6E` Mali-G610 phones to `0-lag`); pins the Render Thread to P-core mask + `PERFORMANCE` QoS when overlapped on heterogeneous CPUs; instrumented `THREAD_TRACK_MAIN`, `THREAD_TRACK_RENDER` (overlapped & `0-lag` inline), and `thread_profiler_frame_end()`; extended `renderer_frame_stats_log()` to append `cpu(...) workers(...) threads(...)` to `[PERF]` and emit `[PERF][THREADS]`.
  - [editor_internal.h](../editor_lib/src/editor_internal.h), [editor.c](../editor_lib/src/editor.c), [game_state.h](../testbed_lib/src/game_state.h), [game_ui.c](../testbed_lib/src/game_ui.c), [game_commands.c](../testbed_lib/src/game_commands.c): wired `EDITOR_PANE_PROFILER` docked pane, View menu / Tools → Thread Profiler (`F10`), floating overlay in Editor (`!is_embedded`) and Testbed (`F10` / ImGui checkbox / `profiler` console command).
  - [build.zig](../build.zig): added `cpu_topology.c` & `thread_profiler.c` to all standalone test builders; added `collectJoltSources`, `addDeterminismTests` (`zig build test-determinism`, hooked into `zig build test`, 4 configs), and `addTsanTests` (`zig build test-tsan`, 8 suites + TSan-instrumented `libjolt_tsan.a`, `-fsanitize=thread -O1 -g -Wall -Wpedantic -Werror`).

**Verification Matrix (2026-12-26, Linux x86_64, 16-core host):**

| Check | Result |
|---|---|
| TSan data-race probe (`zig cc -fsanitize=thread -O1 -g`) | **Confirmed active** (exit `66`, `WARNING: ThreadSanitizer: data race`) |
| `zig build test-tsan` (`job_test_tsan`, `scene_test_tsan`, `schedule_test_tsan`, `animation_test_tsan`, `render_extract_test_tsan`, `audio_test_tsan`, `physics_test_tsan` + `libjolt_tsan.a`, `determinism_test_tsan`) | **8/8 suites passed, 0 warnings, 0 data races** |
| `zig build test-determinism` (`ReleaseSafe`, `Debug`, `-DYMEMORY_NO_THREADS` × 2) | **3/3 passed on all 4 targets** |
| `zig build test-scene` (6 targets) / `test-schedule` (4 targets) / `test-jobs` (4 targets) / `test-render-extract` (4 targets) / `test-animation` (4 targets) / `test-physics` (4 + 1 none) / `test-audio` (4 targets) | **90/90 × 6**, **10/10 × 4**, **10/10 × 2 + 6/6 × 2**, **7/7 × 4**, **4/4 × 4**, **6/6 × 4 + 1/1**, **13/13 × 4** |
| `zig build test` (Debug, `YMEMORY_DEBUG=1`) | **557 passed, 0 failed, 1 skipped** (+ UI standalone 164/164, UI pictures 34/34, all standalone suites) |
| `zig build test -Doptimize=ReleaseFast` | **557 passed, 0 failed, 1 skipped** (+ all standalone suites) |
| `zig build -Doptimize=ReleaseFast` & `-Deditor=true -Doptimize=ReleaseFast` | **Exited 0** |
| `zig build pictures -Doptimize=ReleaseFast` (Vulkan, legacy, no-MDI, WebGPU, VR) | **PICTURES: all the same** (`66.0s / 8.4s / 8.5s / 6.5s / 37.4s`) |
| `zig build -Dtarget=x86_64-windows` | **Exited 0** |
| `zig build -Dtarget=wasm32-emscripten` (full `emcc` link) | **Exited 0** |
| `zig build -Dtarget=aarch64-linux-android -Doptimize=ReleaseFast` | **Exited 0** (`YwmaaEngine.apk`) |
| `zig build -Dtarget=aarch64-linux-android -Dopenxr=true -Doptimize=ReleaseFast` | **Exited 0** (`YwmaaEngineXR.apk`) |

**Key Automated Telemetry & Determinism Output:**
- **CPU probe (host):** `16 cores (16P + 0E, clusters=1, hetero=0, hw=1)` → `workers(frame=13 io=2)`.
- **Bit-exact 1T == 2W == 4W == 8W:** `world=f44cd7d23823cb28 tree=15e131d308f86325 phys=96d0699430622f8e anim=7d76e1a21a1b83a5` (`combined=6148ee8b2f8b65a6`).
- **Combined zero-spin idle (`job_system(4F+2IO)` + Render Thread):** `CPU=0.021 ms / 100 ms wall, tracks=8, idle_park=100.0%`.
- **Standalone `job_system` idle:** `ReleaseSafe` wakeup `median=4.3 µs, max=7.1 µs`, idle CPU `0.021 ms / 50 ms`; `Debug` wakeup `median=12.0 µs, max=27.1 µs`, idle CPU `0.018 ms / 50 ms`; `render_extract` idle CPU `0.023–0.046 ms / 50 ms`.
- **Desktop (`ReleaseFast --characters=100 --no-vsync --benchmark=300`):** **564.6 FPS**, `frame_ms` avg **1.77** / p50 **1.76** / p95 **1.82** / p99 **1.84**, `cpu_render_ms=1.760`, `gpu_ms=0.489`, `threads(main=97.7% render=99.8% frame_avg=3.1% io_avg=0.0% idle_park=91.0%)`, **0 steady-state allocs** over 291 frames.

**On-Device Verification — Android `23090RA98G` (`IZZ9HUMRPV99YDVC`, Dimensity 7200-Ultra, Mali-G610 MC4, `ReleaseFast --es no_vsync 1 --es benchmark 300`):**
- **Detected topology:** `8 cores (2P + 6E, clusters=2, hetero=1, hw=1)` (`cpu0..5` `cpu_capacity=236` / `2.0 GHz`, `cpu6..7` `cpu_capacity=1024` / `2.8 GHz`).
- **Budget & pinning:** `1 Frame-Compute (pin=1), 2 Background/I/O (pin=1)` — `[PERF][THREADS]` confirmed `Main[P]`, `Render[P]`, `Frame W0[P]`, `I/O W0[E]`, `I/O W1[E]`.
- **`render_thread=auto`:** resolved to **`0-lag inline`** (`p_core_count=2 < 3`).

| Scene | Mode | `frame_ms` avg / p50 / p95 / p99 | `cpu_render_ms` | `gpu_ms` | `fps` | `idle_park` | Steady allocs |
|---|---|---:|---:|---:|---:|---:|---:|
| `characters=100` | `auto` (`0-lag`) | **22.75 / 22.71 / 23.76 / 24.40** | 19.117 | 22.584 | **44.0** | **99.2%** | **0** |
| `characters=100` | `on` (`1-frame`) | 22.85 / 22.73 / 24.71 / 26.26 | 22.809 | 23.768 | 43.0 | 73.1% | **0** |
| `meshes=1000` | `auto` (`0-lag`) | **46.01 / 45.87 / 47.33 / 47.84** | 46.017 | 45.177 | **22.0** | **100.0%** | **0** |
| `meshes=1000` | `on` (`1-frame`) | 46.14 / 46.12 / 47.67 / 48.72 | 45.507 | 45.511 | 21.0 | 75.0% | **0** |
| `cubes=100000` | `auto` (`0-lag`) | **15.35 / 15.45 / 16.18 / 16.31** | 14.632 | 14.783 | **66.0** | **100.0%** | **0** |
| `cubes=100000` | `on` (`1-frame`) | 15.57 / 15.46 / 16.41 / 16.51 | 16.533 | 15.463 | 65.0 | 75.0% | **0** |

*(Pinning the overlapped Render Thread to P-cores narrowed the `1-frame` vs. `0-lag` avg frame overhead from +1.7%–8.7% in Step 5 down to **+0.3%–1.4%**, while `auto` (`0-lag`) consistently won every scene with better p95/p99 tail latency and higher FPS on this GPU-bound Mali-G610 MC4 device. Note `cubes=100000` ran without Sponza textures (`textures=0`) and `idle_park=75%` vs `100%` reflects the extra non-parked Render Thread among the 4 tracked worker/RT threads.)*

**On-Device Verification — Meta Quest 3S (`340YC10GCT01XX`, `panther`, Snapdragon XR2 Gen 2, `Adreno (TM) 740`, OpenXR):**
- **Detected topology:** `6 cores (6P + 0E, clusters=2, hetero=0, hw=1)` (`cpu0..1` `848/1024 = 82.8% >= 80%`, `cpu2..5` `1024`, avoiding an artificial 2-tier split).
- **Budget & mode:** `4 Frame-Compute (pin=0), 1 Background/I/O (pin=0)` (OpenXR cap) and `Render thread mode: 0-lag inline (requested=0, cores=6 [6P+0E, hetero=0], xr=1)`.
- **Runtime:** OpenXR session created & started (`2 eyes at 1680x1760`, foveation enabled), first frame submitted to compositor, hand tracking active, zero errors.
