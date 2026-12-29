# Memory Roadmap

Where the engine's memory comes from, and what comes next. Finished steps and older benchmark tables are in [memory-history.md](memory-history.md).

**After each finished step:** update this file (remove the step, move its results to [memory-history.md](memory-history.md)), update [Features.MD](Features.MD), commit, and say whether the next step fits in the same session.

## How it works now

| Part | What it does |
|---|---|
| [ymemory.h](../engine/src/core/ymemory.h) | `yallocate` and `yfree`: the engine's heap, with TLSF for larger blocks, size-classed small blocks with per-thread caches, tags, per-tag byte budgets, `memory_system_lock`, optional lockless / `YMEMORY_NO_THREADS` mode, Debug (`YMEMORY_DEBUG`) file:line leak tracking, leak checkpoints, front/rear guard bytes, `0xDD` UAF poisoning with bounded quarantine, and a zero-allocation per-tag snapshot ring buffer |
| [tlsf.h](../engine/src/memory/tlsf.h) | The general heap itself, in memory it is given. Allocating and freeing take the same few steps however many blocks there are |
| [small_blocks.h](../engine/src/memory/small_blocks.h) | Blocks up to 256 bytes from 4 KiB pages in 64 KiB TLSF slabs, with per-thread caches and lock-free cross-thread freeing (automatically off under `YMEMORY_NO_THREADS`, `single_threaded`, or `max_size < 1 MiB`) |
| [yheap.h](../engine/src/memory/yheap.h) | Named memory areas / independent TLSF heaps (fixed, multi-bank, or growable), lockless by default with optional mutex, Debug (`YMEMORY_DEBUG`) guard bytes / `0xDD` poison / leak reporting on `yheap_destroy`, plugged into containers via `allocator_yheap()` |
| [allocator.h](../engine/src/memory/allocator.h) | Lightweight `ALLOCATOR` handle (`vtable`, `context`, `default_tag`) with optional Debug `allocate_debug` / `reallocate_debug` `file:line` propagation; wraps the engine heap, linear arenas, scratch arenas, or `YHEAP` named memory areas |
| [scratch_arena.h](../engine/src/memory/scratch_arena.h) | Thread-local conflict-avoiding scratch arenas (2 lazily-created growable `LINEAR_ALLOCATOR`s per thread, `SCRATCH_MAX_THREADS = 64` or `1` under `YMEMORY_NO_THREADS` / `YPLATFORM_NONE`, thread-exit cleanup) |
| [linear_allocator.h](../engine/src/memory/linear_allocator.h) | Arena: alignment, peak tracking, rewind markers, in-place top resize, and optional growth by chaining chunks (pointers stay stable). Right-sized for system states and per-frame allocations |
| [pool_allocator.h](../engine/src/memory/pool_allocator.h) | Paged pool for fixed-size objects with 32-bit generational `POOL_HANDLE`s (generation 0 invalid), stable pointers across growth, and bitmask-accelerated iteration |
| [freelist.h](../engine/src/memory/freelist.h) | Places in memory the CPU can't write bookkeeping into: the shared vertex and index buffers |
| [ui_memory.h](../ywmaa_ui/src/ui/ui_memory.h) | The UI's memory: from the engine, a TLSF-backed block, or functions. Can be locked, so that nothing is allocated after the start |

**The heap starts small and grows.** It asks the platform for another region when none has room: by 16 MiB or a quarter of what it has, whichever is more. A region that gets empty goes back, except the first and one spare. An application sets this in `create_application`:

```c
out_application->app_config.memory = (MEMORY_SYSTEM_CONFIG){.initial_size = MEBIBYTES(200)};
```

| Field | 0 means | |
|---|---|---|
| `initial_size` | 64 MiB | What it has from the start |
| `growth_size` | 16 MiB | The least it grows by |
| `max_size` | no limit | The same as `initial_size`: it never grows |
| `block` | ask the platform | Memory of the program. It only grows beyond it if `max_size` is set |
| `single_threaded` | false | Skip mutex creation/locking and small-block caches (also automatic with `-DYMEMORY_NO_THREADS` or `YPLATFORM_NONE`) |

At the end, the log has a line with `[MEMORY]`: the most that was used, and how often the heap grew. A little more than that peak is a good `initial_size`.

**Good to know**
- Memory is always cleared, and aligned to 16 bytes (8 on 32-bit) or as asked for.
- `yfree` accepts 0, reports blocks freed twice, and logs an error for foreign or interior pointers instead of freeing them.
- `ymemory_check()` goes through the whole heap (TLSF regions and small-block slabs) and finds writes past the end of a block. In Debug builds (`_DEBUG` on hosted targets, or `-DYMEMORY_DEBUG=1`), inline headers record `file:line`, size, tag, and `alloc_seq` with 8-byte front/rear guard bytes checked on `yfree`, `yreallocate*`, and `ymemory_check()`. Freed clean blocks are poisoned with `0xDD` and held in a bounded quarantine (64 slots, ≤ 4 KiB each, ≤ 64 KiB total, flushed on OOM/growth retry and shutdown) to catch use-after-free. `ymemory_checkpoint_begin/diff/end` diffs live allocations by `alloc_seq` for scoped leak checks, and unfreed allocations are reported (summary + up to 32 entries) on `memory_system_shutdown`. `file:line` propagates through `allocator.h`, `darray`, `ystring`, and `YHEAP` (which also validates guards, poisons with `0xDD`, and reports leaks on `yheap_destroy`).
- `ymemory_history_record()` keeps a fixed-size 120-sample ring buffer of total/peak/reserved and per-tag usage (0 bytes on `YPLATFORM_NONE`, zero heap allocations). Press **F9** in the testbed (or toggle **Memory** in **Settings → General** / Dear ImGui) to open the memory-per-tag overlay (`editor_memory_overlay.c`), which also includes Checkpoint/Reset CP, Flush Q (Debug), and GPU VRAM budget reporting (`VK_EXT_memory_budget` on Vulkan with tag fallback). Console commands: `mem_check`, `mem_leaks`, `mem_budget <tag> <size>`, and `mem_overlay`.
- `zig build -Dmalloc` takes every block from `malloc`, for tools such as Valgrind.
- `small_blocks` is disabled automatically when `max_size < 1 MiB` (tiny fixed heaps), `-Dmalloc`, `single_threaded`, or `-DYMEMORY_NO_THREADS` / `YPLATFORM_NONE` is active.
- `memory_system_lock(true)` and `yheap_lock(heap, true)` refuse all allocations/reallocations (rate-limited logging outside any lock) while allowing frees; `ymemory_set_tag_budget(tag, bytes)` caps a tag (0 = unlimited) across both TLSF and small blocks.
- `zig build memory-library` builds the standalone memory library (`libywmaa_memory.a`, lockless on freestanding targets).
- Inside `small_blocks`, `free_page_mask` is checked before reading `SMALL_PAGE` metadata, and interior/unused-page slab pointers return `SMALL_FREE_INVALID` rather than falling through to TLSF.
- Thread-local small-block stats are single-writer relaxed (no atomic RMWs on the fast path), with monotonic `tag_added`/`tag_removed` deltas.
- Nothing may be logged while the lock is held: whoever writes the line may allocate.

**Checking:** `zig build test-memory` (part of `test`; Release and Debug × 64-bit, `-Dmalloc`, `-DYMEMORY_NO_THREADS`, and 32-bit musl), `zig build memory-benchmark`, `zig build ui-library`, `zig build memory-library`.

## Where it stands

Current Step 3 numbers (full before/after tables are in [memory-history.md](memory-history.md)):

- **Speed (1 free + 1 allocate, Step 2 baseline / Step 3 check):** 1 thread up to 256 B is **42.9 ns** (`calloc` 20.2 ns); 8 threads is **106.1 ns** (`calloc` 60.3 ns); 20,000 live up to 64 B is **70.0 ns**; 1,000 live up to 64 KiB is **2,355 ns** (`calloc` 2,553 ns).
- **Startup & footprint:** 1 GiB heap starts in **0.058 ms / 0.3 MiB RSS**; Web starts at **256 MB** and grows; `TLSF_HEAP` is **3,176 B** (32-bit) / **8,328 B** (64-bit); `YHEAP` is **3,844 B** (32-bit) / **9,288 B** (64-bit); `UI_MEMORY` is **3,228 B** (32-bit) / **8,400 B** (64-bit).
- **Small devices (Step 5 / Step 6):** 32-bit 64 KiB standalone UI panels on TLSF fit comfortably (**60,788 B** English TrueType, **55,580 B** painted, **41,460 B** font-in-program English, **50,180 B** font-in-program Arabic); freestanding `libywmaa_memory.a` (`ReleaseSmall`) is **58,540 B** on Cortex-M7 and **72,908 B** on RISC-V 32 with zero mutex/atomic/platform references.
- **Fragmentation:** 3M random changes up to 32 KiB → 105.9 MiB asked, 106.3 MiB in blocks, **116.4 MiB reserved** in 13 regions.
- **Sponza (`--load-scene --benchmark=30`):** heap used **124.0 MiB**, reserved **162.0 MiB**, grew **5 times**; **0 heap allocations per frame** in steady state (`frames >= 10`: 0 total over 21 frames, max 0, last 0).
- **Arenas (peak / reserved, 0 growths):** `systems` **355.7 / 512.0 KiB** (was 32 MiB), `gpu_systems` **39.02 / 42.00 MiB** (was 64 MiB), `frame` **3.4 / 256.0 KiB** (was 64 MiB) — **117.25 MiB** less reserved arena space.
- **What the engine allocates:** loading and showing Sponza takes about 5,250 allocations (1,158 from other threads), then **0 per frame** (both per-frame view packet darrays now live in `frame_allocator` and grow in place). 56% are up to 64 bytes. None is a single vector, matrix or other math type: they are in arrays, in structs or on the stack.

## Steps

Each fits one session. A step that is about speed starts with a benchmark, and isn't done if the benchmark doesn't show a gain.

- [ ] **4. The engine suggests the start size.**
  - **Scope:** a test run of the game writes its peaks (heap, frame arena, system arenas) into a file, with a margin, and exporting a game uses it. What the application sets by hand comes first. Several runs keep the highest numbers.
  - **Relationship to assets:** static cook-time asset/level memory analysis (`ASSET_MEMORY_FOOTPRINT` and `LEVEL_MEMORY_MANIFEST`, see [roadmap-assets.md](roadmap-assets.md#cook-time-memory-analyzer--deterministic-level-arenas)) sizes level arenas deterministically without a test run; this step's runtime peak profile covers dynamic gameplay and frame allocations.
  - **Needs first:** exporting a game (Editor Step 8, `ywmaa export`) is now **done**, so this step is unblocked. Until then, the `[MEMORY]` line has the number.
  - **Done when:** a second run of the testbed with Sponza doesn't grow.

**Later, if a benchmark asks for it:** TLSF for places in GPU buffers, with the bookkeeping outside, instead of the freelist. Loading adds and removes only a few hundred meshes today.

## What other engines do

Read on 2026-12-25.

| Engine | General heap | Beside it | Worth taking |
|---|---|---|---|
| **Godot** | The system's `malloc` ([memory.cpp](https://github.com/godotengine/godot/blob/master/core/os/memory.cpp)) | [`PagedAllocator`](https://github.com/godotengine/godot/blob/master/core/templates/paged_allocator.h) for objects of one type, `RID_Owner` for handles | Pools by page, handles (step 3) |
| **Unreal** | [Binned2](https://www.rawsourcecode.io/posts/illustrated-overview-mb2-allocator-part-1) on Windows and Linux, Binned3 on Android: 48 sizes up to 13 KB in pages of 64 KB, bigger ones from the system | A cache per thread that has to be turned on, linear allocators, and the [Low-Level Memory Tracker](https://dev.epicgames.com/documentation/unreal-engine/using-the-low-level-memory-tracker-in-unreal-engine) | Sizes and caches per thread (step 2), numbers per tag (step 6) |
| **O3DE** | mimalloc since September 2026. [HPHA was replaced](https://github.com/o3de/o3de/pull/20035), the model for our old heap | [Pools](https://docs.o3de.org/docs/user-guide/programming/memory/allocators/), also per thread, and an allocator per subsystem | Leaving HPHA was right |

All three get their speed from slots of fixed sizes, not from knowing types.

## Research

| Idea | Where | For us |
|---|---|---|
| Free lists per page and per thread, and giving blocks back to their thread in batches | mimalloc, snmalloc, [BatchIt](https://www.microsoft.com/en-us/research/wp-content/uploads/2024/05/preprint_batchit.pdf) (2024) | Step 2 |
| Without threads, an allocator can be simpler and faster than mimalloc | [Exgen-Malloc](https://arxiv.org/pdf/2510.10219) (2025) | A reason to keep the lock out of small devices |
| Blocks that live equally long next to each other, and big pages | [TCMalloc at Google](https://people.csail.mit.edu/delimitrou/papers/2024.asplos.memory.pdf) (2024) | Arenas per level or scene do this by hand |
| Removing gaps without moving pointers, by mapping two pages onto one | [Mesh](https://arxiv.org/abs/1902.04738) (2019) | Needs virtual memory; only if long sessions fragment |
| Blocks that may move, behind handles | [ASPLOS 2024](https://users.cs.northwestern.edu/~simonec/files/Research/papers/MODERN_ASPLOS_2024.pdf) | Big assets could, as they have handles already |
| Half-fit: a better guarantee for the worst case than TLSF, more waste usually | [o1heap](https://github.com/pavel-kirienko/o1heap) | If a device has to prove that memory suffices |

## Decisions

- **TLSF for the general heap** (owner, 2026-12-25). Written by us: about 350 lines, and each block carries its tag.
- **It grows on systems that can,** and the application can set the start (owner, 2026-12-25).
- **Small blocks up to 256 B** use 4 KiB pages inside 64 KiB TLSF slabs with a lock-free 2-choice directory and `SMALL_REMOTE_ABANDONED` cross-thread reclamation (Step 2, 2026-12-25).
- **No pools chosen by math type.** The count above shows that there is nothing to pool; step 2 speeds up everything small instead.
