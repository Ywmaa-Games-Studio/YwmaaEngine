# Memory History

Finished steps, their commits, follow-up fixes, and benchmark results of YwmaaEngine's memory system. For the current state, invariants, and what to do next, see [roadmap-memory.md](roadmap-memory.md).

---

## Completed Steps

### Step 1 — A heap that is fast and grows (`a69538e` + follow-up fixes)

Replaced the old three-freelist HPHA / dynamic allocator with a custom TLSF heap ([tlsf.h](../engine/src/memory/tlsf.h)) that starts at 64 MiB instead of 1 GiB, grows by 16 MiB or a quarter of its reserved size (whichever is more), and returns empty regions except the first and one spare.

- **Added:** `APPLICATION_CONFIG.memory` (`initial_size`, `growth_size`, `max_size`, fixed `block`), the `[MEMORY]` peak log line at shutdown, `zig build -Dmalloc` (Valgrind/ASan parity), `zig build test-memory` (64-bit, `-Dmalloc`, and 32-bit musl), and `zig build memory-benchmark`.
- **Removed:** `hpha_allocator.{h,c}`, `dynamic_allocator.{h,c}`, and `core/memory_benchmark.c`.
- **Bugs fixed in `a69538e`:**
  - Alignments of 16 bytes and more were not preserved.
  - Freeing a block from the fallback path corrupted allocation statistics.
  - Shrinking a block wrote past its end.
  - The GPU buffer `freelist` crashed with too many holes and allocated 3 bytes per byte after a resize.
- **Follow-up fixes (`2bad1b7`):**
  - `tlsf.h` / `tlsf.c`: derived `TLSF_ALIGNMENT_LOG2`, `TLSF_MAX_SIZE_LOG2`, and `TLSF_CLASSES` from `UINTPTR_MAX` preprocessor constants (shrinking 32-bit `TLSF_HEAP` from 4,364 B to **3,176 B** and 64-bit from 8,592 B to **8,328 B**, and preventing out-of-bounds class indexing when lowering `TLSF_LISTS_LOG2`); rejected `!alignment` in `tlsf_allocate`.
  - `platform_win32.c`: removed `HEAP_ZERO_MEMORY` from `HeapAlloc` so Windows no longer eagerly commits/zeroes regions that `yallocate_aligned` / `linear_allocator_allocate` already clear.
  - `ymemory.c`: tracked pre-init allocations in `early_blocks[64]` with `_Atomic u32 early_block_count` (works in both TLSF and `-Dmalloc` builds); stopped forwarding unknown pointers in `yfree` to `platform_free` (logs an error instead); added power-of-two/tag asserts and `new_tagged_*` delta updates on in-place `yreallocate_aligned`; made `get_memory_usage_str`, `get_memory_alloc_count`, and `ymemory_get_tag_usage` thread-safe (snapshotting and unlocking before formatting/`string_duplicate`).
  - `linear_allocator.c` / `systems_manager.c`: switched pointer math to `uintptr_t` for 32-bit cleanliness and destroyed `gpu_systems_allocator` and `systems_allocator` in `systems_manager_shutdown`.

**Measured (2026-12-25, laptop with other programs running; "Before" was three freelists in 1 GiB):**

| One free and one allocate, up to 1 KB | Before | TLSF (Step 1) | `calloc` |
|---|---:|---:|---:|
| 1,000 live blocks | 732 ns | 79 ns | 33 ns |
| 5,000 | 4,805 ns | 85 ns | 43 ns |
| 20,000 | 15,501 ns | 171 ns | 76 ns |
| 100,000 | not measured | 329 ns | 240 ns |

| | Before | Step 1 |
|---|---:|---:|
| Starting a heap of 1 GiB | 607 ms, 1,153 MiB RSS | 0.03 ms, 0.3 MiB RSS |
| Testbed with Sponza, peak RSS | 2,062 MiB | 1,083 MiB |
| First memory of the web version | 1,536 MB | 256 MB, grows |

- **Fragmentation (Step 1):** after 3 million random changes up to 32 KiB, 105.9 MiB asked for took 106.3 MiB of blocks and 145.5 MiB from the platform in 14 regions.
- **Bottleneck left by Step 1:** 8 threads allocating/freeing waited on the single heap mutex (2,880–2,965 ns per step vs 22–84 ns for `calloc`).

---

### Step 2 — Small blocks and threads

Added [small_blocks.h](../engine/src/memory/small_blocks.h) / [small_blocks.c](../engine/src/memory/small_blocks.c) for blocks up to 256 bytes, integrated into [ymemory.c](../engine/src/core/ymemory.c) and `addMemoryProgram` in `build.zig`.

- **Design:**
  - 12 size classes (`16..128` step 16, `160..256` step 32) in 4 KiB pages carved from 64 KiB TLSF slabs (16 pages per slab).
  - Lock-free 2-choice 8-slot slab directory (512 buckets on 64-bit, 256 on 32-bit) with atomic `free_page_mask` release/acquire guard so bogus pointers into unused pages of a live slab never read uninitialized `SMALL_PAGE` metadata.
  - `SMALL_FREE_INVALID` return code prevents interior or unused-page slab pointers from falling through to `tlsf_free`.
  - Same-thread allocate/free and cross-thread free avoid the global lock. Exiting threads abandon non-empty pages via `SMALL_REMOTE_ABANDONED` (full pages remain detached until a free opens a slot) for later adoption.
  - Single-writer relaxed thread-local stats with monotonic `tag_added`/`tag_removed` deltas (zero atomic RMWs on the fast path), `slot->index` cached inside freed `SMALL_SLOT`s to skip division on pop, `has_other_empty` hysteresis to avoid mutex thrashing, and `small_on_commit` using `base_used` without scanning other threads' cache lines.
  - `ymemory.c`: lock-free `yallocate` (direct `memset`), `yfree`, `ymemory_get_size`, same-class `yreallocate`, `small_blocks_check`, and a 16-byte alignment guard in `-Dmalloc` mode so interior/unaligned pointers don't trigger UB. Disabled automatically when `max_size < 1 MiB` or `-Dmalloc` is enabled.

**Measured (2026-12-25, Ryzen 7 5800H laptop):**

| One free and one allocate | Step 1 | Step 2 | `calloc` |
|---|---:|---:|---:|
| 1,000 live, up to 1 KB | 124 ns | 111 ns | 39 ns |
| 5,000 live, up to 1 KB | 122 ns | 124 ns | 52 ns |
| 20,000 live, up to 1 KB | 207 ns | 175 ns | 72 ns |
| 100,000 live, up to 1 KB | 355 ns | 400 ns | 192 ns |
| 20,000 live, up to 64 B | 87 ns | 59 ns | 33 ns |
| 1,000 live, up to 64 KiB | 2,982 ns | 2,324 ns | 2,459 ns |

| Threads (256 live each, up to 256 B) | Step 1 | Step 2 | `calloc` |
|---|---:|---:|---:|
| 1 thread | 91.1 ns | 39.9 ns | 17.8 ns |
| 2 threads | 311.0 ns | 40.9 ns | 39.3 ns |
| 4 threads | 1,242.6 ns | 82.6 ns | 37.5 ns |
| 8 threads | 2,880.3 ns | 93.7 ns | 84.4 ns |

| | Step 1 | Step 2 |
|---|---:|---:|
| Starting a heap of 1 GiB | 0.03 ms, 0.3 MiB RSS | 0.05 ms, 0.3 MiB RSS |
| Fragmentation (8 MiB, up to 32 KiB) | 145.5 MiB reserved (14 regions) | 116.4 MiB reserved (13 regions) |
| Testbed with Sponza, peak RSS | 1,083 MiB | 1,004.3 MiB |

- **Sponza `[MEMORY]` line (`--load-scene --benchmark=30`):** 124.0 MiB used at peak, 162.0 MiB reserved, grew 4 times.
- **What was checked:**
  - `zig build test-memory` (`-Wall -Werror`): 64-bit **10/10**, `-Dmalloc` **8/8**, 32-bit musl **10/10** (covering sizes 1..257, interior pointer rejection, double-free, foreign pointers, early pre-init frees, realloc transitions, 50,000-block cross-thread producer-consumer ring, 4 exiting threads with abandoned pages, and 8 mixed threads with a concurrent stats reader).
  - `zig build memory-benchmark`.
  - Full `zig build`: exited 0.
  - Sponza testbed (`./testbed --load-scene --benchmark=30` inside `nix-shell`): exited 0, 1,004.3 MiB RSS peak.

---

### Step 3 — Arenas and pools

Upgraded `LINEAR_ALLOCATOR`, added the lightweight `ALLOCATOR` handle interface and paged `POOL_ALLOCATOR`, added optional allocator support and in-place growth to `darray`, removed the 2 per-frame heap allocations in the testbed, and right-sized the system and frame arenas.

- **Design:**
  - [allocator.h](../engine/src/memory/allocator.h): lightweight `ALLOCATOR` (`vtable`, `context`, `default_tag`) with `NULL` vtable routing to the default engine heap and inline `allocator_allocate` / `allocator_reallocate` (with allocate+copy+free fallback) / `allocator_free` helpers. Designed so Step 5's `YHEAP` / named memory areas plug in without container changes. `allocator_linear()` uses a file-static vtable inside `linear_allocator.c` to avoid cross-DLL data symbol imports.
  - [linear_allocator.h](../engine/src/memory/linear_allocator.h) / [linear_allocator.c](../engine/src/memory/linear_allocator.c): added `linear_allocator_allocate_aligned`, peak tracking (`linear_allocator_peak`), `linear_allocator_mark` / `linear_allocator_rewind`, `linear_allocator_resize_in_place` (top-of-chunk grow/shrink), and growable chunk chaining via `linear_allocator_create_growable` (never reallocates a single buffer, keeping pointers stable; chunks align payload to 16 bytes even on 32-bit musl and are reused across rewinds/`free_all`). Updated [ui_standalone.c](../ywmaa_ui/standalone/ui_standalone.c) to match while keeping the 32-bit 64 KiB UI budget intact.
  - [pool_allocator.h](../engine/src/memory/pool_allocator.h) / [pool_allocator.c](../engine/src/memory/pool_allocator.c): paged fixed-size object pool with `POOL_HANDLE` (32-bit `index` + 32-bit `generation`, generation `0` reserved invalid, wraps `UINT32_MAX → 1`), O(1) power-of-two shift/mask lookup, pointer stability across page growth, `max_pages` cap, `pool_allocator_clear` (bumps occupied generations to invalidate stale handles), and bitmask-accelerated iteration (`occupied_bits` + `ctz64`) safe against freeing the current item during iteration. Added `MEMORY_TAG_POOL` (29 tags total, ≤ `SMALL_MAX_TAGS` 32).
  - [darray.h](../engine/src/data_structures/darray.h) / [darray.c](../engine/src/data_structures/darray.c): added `darray_create_with` / `darray_reserve_with` while preserving `darray_create` / `darray_reserve` compatibility; switched to a 16-byte-aligned `DARRAY_HEADER` storing `ALLOCATOR`; removed redundant double-zeroing on create; switched resizing to `allocator_reallocate` for in-place growth on TLSF heap or arena top; fixed 32-bit pointer arithmetic and `%llu` format specifiers.
  - **Zero per-frame allocations:** moved `out_packet->geometries` in [render_view_ui.c](../engine/src/renderer/views/render_view_ui.c) and [render_view_pick.c](../engine/src/renderer/views/render_view_pick.c) to `darray_create_with(GEOMETRY_RENDER_DATA, allocator_linear(frame_allocator))`, allocated after `extended_data` so they sit at the arena top and grow in place.
  - **Instrumentation & bug fix:** added monotonic `total_allocations` to `MEMORY_HEAP_STATS` and `SMALL_STATS` (single-writer relaxed load+store in `small_blocks.c`, zero atomic RMWs), logged arena peaks and steady-state per-frame heap allocations in [engine.c](../engine/src/core/engine.c) (destroying `frame_allocator` and freeing `application_frame_data` cleanly before `systems_manager_shutdown`), and fixed a pre-existing double-destroy / use-after-free in `systems_manager_shutdown` ([systems_manager.c](../engine/src/core/systems_manager.c)) that called `linear_allocator_destroy` again after `memory_system_shutdown` had freed `SYSTEMS_MANAGER_STATE`.

**Measured (2026-12-25, Ryzen 7 5800H / RTX 3070 Laptop GPU, Sponza `--load-scene --benchmark=30`):**

| Metric | Before (Step 2) | After (Step 3) |
|---|---:|---:|
| `systems_allocator` peak / reserved | — / 32.0 MiB | **355.7 KiB / 512.0 KiB** (0 growths) |
| `gpu_systems_allocator` peak / reserved | — / 64.0 MiB | **39.02 MiB / 42.00 MiB** (0 growths) |
| `frame_allocator` peak / reserved | — / 64.0 MiB | **3.4 KiB / 256.0 KiB** (0 growths) |
| Total arena memory reserved | 160.0 MiB | **42.75 MiB** (−117.25 MiB) |
| Steady-state per-frame heap allocations | 2 / frame | **0 / frame** (0 total over 21 frames ≥ 10, max 0, last 0) |
| Sponza heap used / reserved peak | 124.0 MiB / 162.0 MiB | 124.0 MiB / 162.0 MiB |

- **Benchmark check (`zig build memory-benchmark`, no regression):** 1 GiB start **0.058 ms / 0.3 MiB RSS**; fragmentation **105.9 MiB asked / 106.3 MiB blocks / 116.4 MiB reserved** (13 regions); 1,000 live up to 64 KiB **2,355 ns** (`calloc` 2,553 ns); 100,000 live up to 1 KiB **350.3 ns**; 1 thread up to 256 B **42.9 ns** (`calloc` 20.2 ns); 8 threads **106.1 ns** (`calloc` 60.3 ns).
- **What was checked:**
  - `zig build test-memory` (`-Wall -Werror`): 64-bit **13/13**, `-Dmalloc` **11/11**, 32-bit musl **13/13** (added tests for `linear_allocator` alignment/peak/mark/rewind/growable chunk reuse/in-place resize, `ALLOCATOR` + `darray` custom tag/heap/arena in-place growth/move fallback/mock vtable, and `pool_allocator` generational handles/ABA/pointer stability/`max_pages`/`clear`/sparse iteration with free-during-iter/arena-backed pool).
  - `zig build test`: **316 passed, 0 failed, 1 skipped**; UI standalone **159 passed**; UI pictures **24/24**; 32-bit 64 KiB UI memory tests all passed (57,596 B English, 52,388 B painted, 38,276 B font-in-program, 46,996 B Arabic).
  - Full `zig build`: exited 0.
  - Sponza testbed (`./testbed --load-scene --benchmark=30` inside `nix-shell`): exited 0, 0 arena growths, 0 steady-state per-frame heap allocations.

---

### Step 5 — Small devices

Added lock mode, per-tag budgets, named memory areas (`YHEAP`), lockless / `YMEMORY_NO_THREADS` / `YPLATFORM_NONE` support, TLSF-backed `ui_memory`, a standalone `memory-library` build target, and Cortex-M7 / RISC-V 32 freestanding cross-build checks.

- **Design:**
  - [ymemory.h](../engine/src/core/ymemory.h) / [ymemory.c](../engine/src/core/ymemory.c):
    - `memory_system_lock(b8)` / `memory_system_is_locked()`: once locked, all allocations and reallocations fail (returning `0`) with power-of-two rate-limited logging **outside** any lock, while `yfree` continues to work.
    - `ymemory_set_tag_budget(tag, max_bytes)` / `ymemory_get_tag_budget(tag)`: optional per-tag byte caps (`0` = unlimited). Enforced across TLSF, small blocks (unbudgeted tags stay on the lock-free fast path), and `yreallocate_aligned` (shrinking back if TLSF rounding would push a tag over budget), logging rate-limited outside the lock.
    - `single_threaded` config field and `-DYMEMORY_NO_THREADS` / `YPLATFORM_NONE` compile-time modes: omit mutex creation/locking, disable `small_blocks`, use plain loads/stores (no `<stdatomic.h>`), and remove all `platform_allocate` / `platform_free` / `early_blocks` dependencies on `YPLATFORM_NONE`.
    - Added `TLSF_ALIGNMENT` guard in `heap_free`, `heap_resize`, and `heap_block_info` so interior/unaligned pointers are cleanly rejected when `small_blocks` is disabled (caught by `memory_test_nothreads` under ReleaseSafe UBSan).
  - [yheap.h](../engine/src/memory/yheap.h) / [yheap.c](../engine/src/memory/yheap.c) + [allocator.h](../engine/src/memory/allocator.h):
    - Independent TLSF heaps supporting fixed caller blocks, additional discontiguous regions (`yheap_add_region`), custom growth callbacks, or platform growth; lockless by default with optional `thread_safe` mutex.
    - Static fixed-size named area registry (`yheap_register`, `yheap_unregister`, `yheap_find`) with zero allocations, auto-unregistered on `yheap_destroy`.
    - `allocator_yheap(YHEAP*, E_MEMORY_TAG)` plugs directly into `darray`, `pool_allocator`, and future containers using a file-static `ALLOCATOR_VTABLE`.
  - [linear_allocator.c](../engine/src/memory/linear_allocator.c) / [pool_allocator.c](../engine/src/memory/pool_allocator.c): guarded `platform_allocate`/`platform_free` and replaced `platform_zero_memory` with `memset` for clean `YPLATFORM_NONE` builds.
  - [ui_memory.h](../ywmaa_ui/src/ui/ui_memory.h) / [ui_memory.c](../ywmaa_ui/src/ui/ui_memory.c): replaced the internal first-fit block allocator with `TLSF_HEAP`, keeping the public `UI_MEMORY` API, locking, stats (`peak` includes TLSF trailing 8-byte sentinel), and external callback/engine paths unchanged.
  - `build.zig`: added `tlsf.c` to `addUiLibrary`, added the standalone `memory-library` (`libywmaa_memory.a`) step, changed `-Dc-headers` to accept multiple directories on freestanding targets (for split musl target/generic headers), and added `memory_test_nothreads` (`-DYMEMORY_NO_THREADS`, omitting `small_blocks.c`) to `zig build test-memory`.

**Measured (2026-12-25):**

| Metric | Value |
|---|---|
| `TLSF_HEAP` size (32-bit / 64-bit) | **3,176 B / 8,328 B** |
| `YHEAP` size (32-bit / 64-bit) | **3,844 B / 9,288 B** |
| `UI_MEMORY` size (32-bit / 64-bit) | **3,228 B / 8,400 B** |
| 32-bit UI panel, English TrueType (limit 65,536 B) | **60,788 B** (was 57,596 B) |
| 32-bit UI panel, English painted (limit 65,536 B) | **55,580 B** (was 52,388 B) |
| 32-bit UI panel, font-in-program English (limit 65,536 B) | **41,460 B** |
| 32-bit UI panel, font-in-program Arabic (limit 65,536 B) | **50,180 B** |
| Cortex-M7 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **51,434 B / 400,984 B** |
| RISC-V 32 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **63,558 B / 518,728 B** |

- **Freestanding symbol check:** zero `ymutex_*`, `platform_allocate`, `platform_free`, `pthread_*`, or `__atomic_*` references in both Cortex-M7 and RISC-V 32 `libywmaa_memory.a`.
- **What was checked:**
  - `zig build test-memory`: 64-bit **19/19**, `-Dmalloc` **16/16**, `-DYMEMORY_NO_THREADS` **17/17**, 32-bit musl **19/19** (added tests for 32 KiB fixed block, fail-after-N on both `YHEAP` containers and platform growth, `memory_system_lock` with rate-limited refusal and working frees, per-tag budget enforcement across small/large/realloc, named `YHEAP` areas plugged into `darray`/`pool_allocator` with multi-bank + lock + custom growth, and lockless zero-mutex/zero-platform allocations).
  - `zig build test`: **77/77 steps succeeded** (engine unit tests **316 passed, 0 failed, 1 skipped**; UI standalone **159 passed**; UI pictures **24/24**; all 64-bit and 32-bit 64 KiB standalone UI memory tests passed).
  - `zig build`: **19/19 steps succeeded**.
  - Cortex-M7 (`thumb-freestanding-eabihf`, `-mcpu=cortex_m7`) and RISC-V 32 (`riscv32-freestanding-none`, `-mcpu=generic_rv32+m+a+c`) `ui-library` + `memory-library` cross-builds both exited 0 with `-Wall -Wpedantic -Werror`.

---

### Step 6 — Finding mistakes

Added Debug (`_DEBUG` / `-DYMEMORY_DEBUG=1`) leak tracking with `file:line`, front/rear guard bytes around allocations, a zero-allocation per-tag snapshot ring buffer, and a toggleable **F9** memory-per-tag debug UI overlay.

- **Design:**
  - [small_blocks.h](../engine/src/memory/small_blocks.h) / [small_blocks.c](../engine/src/memory/small_blocks.c): added `small_blocks_is_slab`, `small_blocks_contains_address`, and `small_blocks_visit` (zero allocation, zero logging) so `ymemory.c` can walk live small slots and skip 64 KiB internal slabs when walking TLSF regions.
  - [ymemory.h](../engine/src/core/ymemory.h) / [ymemory.c](../engine/src/core/ymemory.c):
    - **Debug ABI-safe tracking (`YMEMORY_DEBUG`):** off by default in Release and on `YPLATFORM_NONE`, on under `_DEBUG` on hosted targets (override with `-DYMEMORY_DEBUG=0|1`). Both base and `*_debug` functions are always exported.
    - **Inline header & guard bytes:** `YMEM_DEBUG_HEADER` (48 B on 64-bit, 40 B on 32-bit; `magic` placed past free-list link bytes) stores `raw_block`, `file`, `requested_size`, `line`, `tag`, and an 8-byte `front_guard`; an 8-byte `rear_guard` sits immediately after `requested_size` bytes. Over-aligned allocations insert a `YMEM_DEBUG_PAD` offset header and zero intermediate padding.
    - **Corruption & leak reporting (outside locks):** guards are validated on `yfree`, `yreallocate*`, and `ymemory_check()` across TLSF, `small_blocks`, and `-Dmalloc` (which maintains an intrusive `malloc_head` list under `YMEMORY_DEBUG`). `ymemory_collect_leaks()` walks live allocations into caller-provided buffers; `memory_system_shutdown()` logs a summary, per-tag breakdown, and up to 32 unfreed entries with `file:line`, tag, and size (reporting the omitted count if capped).
    - **Per-tag peaks & history ring buffer:** added `ymemory_tag_name`, `ymemory_get_tag_peak`, and a fixed 120-snapshot ring buffer (`YMEMORY_HISTORY_CAPACITY = 0` on `YPLATFORM_NONE`, zero heap allocations) with `ymemory_history_record`, `ymemory_history_clear`, `ymemory_history_count`, `ymemory_history_capacity`, `ymemory_history_get`, and `ymemory_history_copy`.
  - [engine.c](../engine/src/core/engine.c): samples `ymemory_history_record()` on the first frame and every 0.25 s (zero heap allocations).
  - [editor_memory_overlay.h](../editor_lib/src/editor_memory_overlay.h) / [editor_memory_overlay.c](../editor_lib/src/editor_memory_overlay.c), [game_ui.c](../testbed_lib/src/game_ui.c), [en.lang](../assets/languages/en.lang) / [ar.lang](../assets/languages/ar.lang): toggleable **F9** memory overlay built with `gui_*` (works in both `ywmaa_ui` via `ui_custom_canvas` / `UI_PAINT_LIST` and `imgui_ui` via `igPlotLines_FloatPtr`, no-op with `-Dui=none`). Shows heap used/peak/reserved, region/growth/alloc counts, lock & tracking state, Sample/Clear/Check controls, a series selector dropdown, history graph with optional budget line, and a scrollable per-tag breakdown with current/peak/budget.
  - [ui_standalone.c](../ywmaa_ui/standalone/ui_standalone.c): added `#define YMEMORY_NO_DEBUG_MACROS` and `yallocate_debug` / `yallocate_aligned_debug` forwarding stubs for standalone Debug builds.
  - `build.zig`: passed `-D_DEBUG` in `testbed_flags` for Debug builds and added Debug memory test binaries (`memory_test_debug`, `memory_test_debug_malloc`, `memory_test_debug_nothreads`, `memory_test_debug_32`) to `test-memory`.

**Measured (2026-12-25):**

| Metric | Value |
|---|---|
| `zig build test-memory` (Release / Debug) | 64-bit **21/21 / 21/21**, `-Dmalloc` **18/18 / 18/18**, `-DYMEMORY_NO_THREADS` **19/19 / 19/19**, 32-bit musl **21/21 / 21/21** |
| `zig build test` (engine tests under `YMEMORY_DEBUG=1`) | **316 passed, 0 failed, 1 skipped**; UI standalone **159 passed**; UI pictures **24/24** |
| 32-bit UI panel, English TrueType / painted (limit 65,536 B) | **60,788 B / 55,580 B** (unchanged) |
| 32-bit UI panel, font-in-program English / Arabic (limit 65,536 B) | **41,460 B / 50,180 B** (unchanged) |
| Cortex-M7 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **53,710 B / 402,262 B** |
| RISC-V 32 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **66,986 B / 520,914 B** |
| `memory-benchmark` (ReleaseFast, no regression) | 1 GiB start **0.078 ms / 0.3 MiB RSS**; 1,000 live ≤ 64 KiB **2,394.1 ns** (`calloc` 2,702.3 ns); 20,000 live ≤ 64 B **61.1 ns** (`calloc` 33.1 ns); 1 thread **45.1 ns**, 8 threads **113.5 ns**; fragmentation **105.9 MiB asked / 106.3 MiB blocks / 116.4 MiB reserved** (13 regions) |

- **Freestanding symbol check:** zero `ymutex_*`, `platform_allocate`, `platform_free`, `pthread_*`, or `__atomic_*` references in both Cortex-M7 and RISC-V 32 `libywmaa_memory.a`.
- **UI build modes:** `zig build` (`-Dui=ywmaa`), `zig build -Dui=none`, and `zig build -Dui=ywmaa,imgui` all exited 0 with `-Wall -Wpedantic -Werror`.

### Step 6b — Diagnostics, scratch arenas, `YHEAP` debug & VRAM budget expansion

Expanded Step 6 with wrapper `file:line` propagation, scoped leak checkpoints, `0xDD` UAF payload poisoning with bounded Debug quarantine, thread-local scratch arenas, `YHEAP` debug guards/leaks, Vulkan `VK_EXT_memory_budget` VRAM reporting in the **F9** overlay, and memory console commands.

- **Design:**
  - **Leak checkpoints & UAF quarantine ([ymemory.h](../engine/src/core/ymemory.h), [ymemory.c](../engine/src/core/ymemory.c)):**
    - Replaced `pad[6]` in `YMEM_DEBUG_HEADER` with `pad[2]; u32 alloc_seq;` (keeping 48 B / 40 B header size) and preserved `alloc_seq` across `yreallocate_aligned_debug` (both in-place and move fallback).
    - Added `YMEMORY_CHECKPOINT`, `ymemory_checkpoint_begin`, `ymemory_checkpoint_diff`, `ymemory_checkpoint_end` (filters live blocks with wrap-safe `alloc_seq - min_seq`).
    - Added `0xDD` payload poisoning (`YMEM_POISON_BYTE`) and a bounded Debug quarantine (`64` slots, max `4,096 B` per block, max `65,536 B` total) with `ymemory_quarantine_flush`, `ymemory_set_quarantine_enabled`, and `ymemory_is_quarantine_enabled`. Clean freed blocks only are quarantined (preventing duplicate stale reports on subsequent `ymemory_check()`), small-block quarantine bytes/counts are subtracted from live stats, evicted small blocks are collected into a stack array and freed outside `state.mutex`, and TLSF quarantine flushes on OOM/growth retry, empty-heap region shrink, and shutdown (before leak collection).
  - **Wrapper `file:line` propagation ([allocator.h](../engine/src/memory/allocator.h), [darray.h](../engine/src/data_structures/darray.h)/[darray.c](../engine/src/data_structures/darray.c), [ystring.h](../engine/src/core/ystring.h)/[ystring.c](../engine/src/core/ystring.c)):** added optional `allocate_debug` / `reallocate_debug` to `ALLOCATOR_VTABLE` with inline helpers/macros, `_darray_create_debug` / `_darray_create_with_debug` (storing `alloc_file` / `alloc_line` in `DARRAY_HEADER` under `YMEMORY_DEBUG` and forwarding on resize), and `string_duplicate_debug` (`#define YSTRING_NO_DEBUG_MACROS` in `ystring.c`).
  - **Thread-local scratch arenas ([scratch_arena.h](../engine/src/memory/scratch_arena.h), [scratch_arena.c](../engine/src/memory/scratch_arena.c)):** 2 lazily-created growable `LINEAR_ALLOCATOR`s per thread (`SCRATCH_MAX_THREADS = 64`, `1` under `YMEMORY_NO_THREADS` / `YPLATFORM_NONE`), conflict-avoiding `scratch_arena_begin(conflict)` / `scratch_arena_end`, `scratch_allocate` / `scratch_allocate_aligned` / `scratch_allocator`, `scratch_arena_set_default_size`, and pthread/FLS thread-exit cleanup with a generation counter. Wired `scratch_arena_shutdown()` into [engine.c](../engine/src/core/engine.c) and `scratch_arena.c` into `build.zig` (`addMemoryLibrary` and `addMemoryProgram`).
  - **`YHEAP` debug guards & leaks ([yheap.h](../engine/src/memory/yheap.h), [yheap.c](../engine/src/memory/yheap.c)):** added `yheap_allocate_debug`, `yheap_reallocate_debug`, `yheap_collect_leaks`, and debug macros; under `YMEMORY_DEBUG`, inline `YHEAP_DEBUG_HEADER` / `YHEAP_DEBUG_PAD`, front/rear guards, `0xDD` payload poisoning on free, guard validation on `yheap_free` / `yheap_reallocate_debug` / `yheap_check` (all corruption logs emitted outside mutex), leak report on `yheap_destroy`, and `yheap_vtable.{allocate_debug,reallocate_debug}`.
  - **GPU VRAM budget reporting ([render_device.h](../engine/src/renderer/render_device.h), [renderer_types.inl](../engine/src/renderer/renderer_types.inl), [renderer_frontend.h](../engine/src/renderer/renderer_frontend.h)/[renderer_frontend.c](../engine/src/renderer/renderer_frontend.c), [vulkan_device.c](../vulkan_renderer/src/renderer/vulkan/vulkan_device.c), [vulkan_backend.c](../vulkan_renderer/src/renderer/vulkan/vulkan_backend.c), [vulkan_renderer_plugin_main.c](../vulkan_renderer/src/vulkan_renderer_plugin_main.c)):** added `RHI_VRAM_BUDGET` and `renderer_vram_budget_get()`, probing and enabling `VK_EXT_memory_budget` when `vkGetPhysicalDeviceMemoryProperties2` is present.
  - **Console commands & F9 overlay ([game_commands.c](../testbed_lib/src/game_commands.c), [editor_memory_overlay.h](../editor_lib/src/editor_memory_overlay.h)/[editor_memory_overlay.c](../editor_lib/src/editor_memory_overlay.c)):** added `mem_check`, `mem_leaks`, `mem_budget <tag> <size>` (case-insensitive tag names/indices and `B`/`K`/`M`/`G` suffixes), and `mem_overlay`; added Checkpoint/Reset CP (up to 8 surviving `file:line` entries), Flush Q (Debug), and VRAM readout (polled every 15 open frames with `GPU_LOCAL`/`VULKAN`/`TEXTURE` tag fallback) to the **F9** overlay.

**Measured (2026-12-25):**

| Metric | Value |
|---|---|
| `zig build test-memory` (Release / Debug) | 64-bit **25/25 / 25/25**, `-Dmalloc` **22/22 / 22/22**, `-DYMEMORY_NO_THREADS` **23/23 / 23/23**, 32-bit musl **25/25 / 25/25** |
| `zig build test` (engine tests under `YMEMORY_DEBUG=1` + quarantine) | **316 passed, 0 failed, 1 skipped**; UI standalone **159 passed**; UI pictures **24/24** |
| 32-bit UI panel, English TrueType / painted (limit 65,536 B) | **60,788 B / 55,580 B** (unchanged) |
| 32-bit UI panel, font-in-program English / Arabic (limit 65,536 B) | **41,460 B / 50,180 B** (unchanged) |
| Cortex-M7 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **58,540 B / 402,262 B** |
| RISC-V 32 `ReleaseSmall` (`libywmaa_memory.a` / `libywmaa_ui_standalone.a`) | **72,908 B / 520,914 B** |
| `memory-benchmark` (ReleaseFast) | 1 GiB start **0.085 ms / 0.3 MiB RSS**; 1,000 live ≤ 1 KiB **97.0 ns** (`calloc` 40.6 ns); 5,000 live ≤ 1 KiB **101.5 ns** (`calloc` 49.9 ns); 20,000 live ≤ 1 KiB **272.8 ns** (`calloc` 73.2 ns); 100,000 live ≤ 1 KiB **311.4 ns** (`calloc` 428.9 ns); 20,000 live ≤ 64 B **67.3 ns** (`calloc` 24.4 ns); 1,000 live ≤ 64 KiB **2,376.8 ns** (`calloc` 2,168.5 ns); 1 thread **27.1 ns** (`calloc` 12.5 ns), 2 threads **28.7 ns**, 4 threads **30.9 ns**, 8 threads **36.7 ns** (`calloc` 19.0 ns); fragmentation **105.9 MiB asked / 106.3 MiB blocks / 106.8 MiB peak / 116.4 MiB reserved** (13 regions) |

- **Freestanding symbol check:** zero `ymutex_*`, `platform_allocate`, `platform_free`, `pthread_*`, or `__atomic_*` references in both Cortex-M7 and RISC-V 32 `libywmaa_memory.a`.
- **UI build modes:** `zig build` (`-Dui=ywmaa`), `zig build -Dui=none`, and `zig build -Dui=ywmaa,imgui` all exited 0.

## Leaks at the end of the program (2026-12-26)

The leak report of Debug builds listed 65 allocations when the testbed closed and 32 for the editor, more with a scene loaded. Now it lists none.

- **Order at the end:** the engine stops the memory system itself, after the systems, the names of plugins' libraries, the metrics and its own state. Libraries of plugins stay loaded, as before.
- **Also leaked while running:** fonts, names and passes of render views with every renderer rebuild, and console commands and key bindings with every reload of the game library.
- **Texture loading jobs own no memory:** they can be dropped when the program ends while textures load.
- **Checked in Debug:** testbed and editor on Vulkan, WebGPU, X11 and Wayland, with the scene, the editor in the game, a second window, a reload of the game library, `--stress-rebuild=2` and `--stress-swap=2`.
- **Fixed after it:** reloading the game library could crash, seen with `-Deditor=true`. The testbed's two demo layers kept pointers to functions of the old library. Now they are removed before it is unloaded and added again after. Several reloads in a row work, also with the scene and the editor in the game.
