# Memory Roadmap

Where the engine's memory comes from, and what comes next. After each step: update this file and commit.

## How it works now

| Part | What it does |
|---|---|
| [ymemory.h](../engine/src/core/ymemory.h) | `yallocate` and `yfree`: the engine's heap, with one lock, a tag for each block, and numbers |
| [tlsf.h](../engine/src/memory/tlsf.h) | The heap itself, in memory it is given. Allocating and freeing take the same few steps however many blocks there are |
| [linear_allocator.h](../engine/src/memory/linear_allocator.h) | Arena: memory for one frame, and the state of the engine's systems |
| [freelist.h](../engine/src/memory/freelist.h) | Places in memory the CPU can't write bookkeeping into: the shared vertex and index buffers |
| [ui_memory.h](../ywmaa_ui/src/ui/ui_memory.h) | The UI's memory: from the engine, a block, or functions. Can be locked, so that nothing is allocated after the start |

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

At the end, the log has a line with `[MEMORY]`: the most that was used, and how often the heap grew. A little more than that peak is a good `initial_size`.

**Good to know**
- Memory is always cleared, and aligned to 16 bytes (8 on 32-bit) or as asked for.
- `yfree` accepts 0, and reports a block that is freed twice.
- `ymemory_check()` goes through the whole heap and finds writes past the end of a block.
- `zig build -Dmalloc` takes every block from `malloc`, for tools such as Valgrind.
- Nothing may be logged while the lock is held: whoever writes the line may allocate.

**Checking:** `zig build test-memory` (part of `test`, also as a 32-bit program and with `-Dmalloc`), `zig build memory-benchmark`.

## Measured

2026-12-25, on a laptop with other programs running, so small differences mean nothing. "Before" was three freelists in 1 GiB.

| One free and one allocate, up to 1 KB | Before | TLSF | `calloc` |
|---|---:|---:|---:|
| 1,000 live blocks | 732 ns | 79 ns | 33 ns |
| 5,000 | 4,805 ns | 85 ns | 43 ns |
| 20,000 | 15,501 ns | 171 ns | 76 ns |
| 100,000 | not measured | 329 ns | 240 ns |

| | Before | Now |
|---|---:|---:|
| Starting a heap of 1 GiB | 607 ms, 1,153 MiB of real memory | 0.03 ms, 0.3 MiB |
| Testbed with Sponza, most real memory of the whole program | 2,062 MiB | 1,083 MiB |
| First memory of the web version | 1,536 MB | 256 MB, grows |

- **Fragmentation:** after 3 million random changes of sizes up to 32 KiB, 105.9 MiB asked for took 106.3 MiB of blocks and 145.5 MiB from the platform.
- **Threads are the weak spot:** 8 threads that only allocate need 2,965 ns per step, and `calloc` 22. They wait for the one lock.
- **What the engine allocates:** loading and showing Sponza takes about 5,250 allocations, 1,158 of them from other threads, and then 2 per frame, both darrays. 56% are up to 64 bytes. None is a single vector, matrix or other math type: they are in arrays, in structs or on the stack.

## Steps

Each fits one session. A step that is about speed starts with a benchmark, and isn't done if the benchmark doesn't show a gain.

- [x] **1. A heap that is fast and grows.** TLSF instead of the three freelists, growth, sizes from the application, tests and a benchmark. The bugs of the old one are gone with it: alignments of 16 and more were never kept, freeing a block from the fallback damaged the statistics, and shrinking a block wrote past its end.
- [ ] **2. Small blocks and threads.**
  - **Scope:** blocks up to 256 bytes come from pages with slots of one size, and each thread keeps some free slots of its own, so it rarely needs the lock. The sizes match by themselves, so pools for certain types aren't needed. A block that another thread frees has to find its way back.
  - **Files:** new `memory/small_blocks.{h,c}`, `ymemory.c`, `test/memory/`.
  - **Done when:** 8 threads need less than 100 ns per step, one thread is not slower than today, and Sponza's peak grows by less than 1 MiB.
- [ ] **3. Arenas and pools.**
  - **Scope:** arenas get an alignment, a peak, a marker to go back to, and may grow. A pool for many objects of one type that come and go, such as physics bodies or sounds, with handles that notice a freed object. An `ALLOCATOR` that containers can be given, so that a darray can live in an arena. The 2 allocations per frame go away.
  - **Files:** `linear_allocator.{h,c}`, new `memory/pool_allocator.{h,c}` and `memory/allocator.h`, `darray`.
  - **Done when:** the testbed allocates nothing per frame, and the 32 and 64 MiB arenas of the systems are as big as they need to be.
- [ ] **4. The engine suggests the start size.**
  - **Scope:** a test run of the game writes its peaks (heap, frame arena, system arenas) into a file, with a margin, and exporting a game uses it. What the application sets by hand comes first. Several runs keep the highest numbers.
  - **Needs first:** exporting a game (see [Editor](roadmap-engine.md#editor)). Until then, the `[MEMORY]` line has the number.
  - **Done when:** a second run of the testbed with Sponza doesn't grow.
- [ ] **5. Small devices.**
  - **Scope:** `memory_system_lock` as in `ui_memory`: after the start, every allocation fails and is logged. Budgets per tag. Named areas, such as fast internal and slow external RAM. No lock and no `malloc` where there are no threads; today, making a mutex allocates. `ui_memory` uses TLSF for its block. The library builds for Cortex-M7 and RISC-V.
  - **Works already:** a fixed `block`, running out without a crash, and 32-bit. `TLSF_HEAP` has 4.3 KB on 32-bit, and less with a smaller `TLSF_LISTS_LOG2`.
  - **Done when:** the memory test runs with 32 KB, and also when memory stops after each allocation in turn.
- [ ] **6. Finding mistakes.**
  - **Scope:** a list of what wasn't freed at the end, with file and line in Debug builds; guard bytes; an overlay with memory per tag over time (see [Tools for developers](roadmap-engine.md#tools-for-developers)).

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
- **No pools chosen by math type.** The count above shows that there is nothing to pool; step 2 speeds up everything small instead.
