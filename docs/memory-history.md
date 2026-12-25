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
