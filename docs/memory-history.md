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
