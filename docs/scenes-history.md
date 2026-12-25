# Scenes History

Finished steps of the [scenes roadmap](roadmap-scenes.md), what was learned, and why some things are as they are.

## Step 1: entities, components and queries (2026-12-25)

A `YWORLD` ([yworld.h](../engine/src/scene/yworld.h)) has entities, and an entity consists of components. How it is used is at the top of that file. [yecs.h](../engine/src/scene/yecs.h) is how a world stores them, for the files in that folder only.

**Memory**
- Everything comes from the world's `ALLOCATOR`, so a world can live in a `YHEAP`, an arena or the engine's heap. Several exist at once and share nothing. A world takes 22 KiB, and 50 KiB with its first entity.
- `yworld_destroy` calls `drop` for all components and gives every block back. In a heap or arena of its own, a world without `drop` functions can also just be forgotten with it.
- Chunks have 16 KiB. Each array in them starts at a multiple of 64 bytes, on 32-bit systems too. An entity that is too big for that gets chunks of its own size.
- Empty chunks and the blocks for waiting changes are kept, so a world that runs steadily allocates nothing. `yworld_trim` gives the chunks back.

**Entities**
- A handle has an index and a generation. When an entity is removed, its slot's generation goes up, and old handles do nothing from then on. After 4 billion entities a slot isn't used again, because old handles could match.
- Entities with the same components have no gaps between them: the last one moves to where one is removed. So their order changes, but the same way in every run.

**Sparse tags** (`COMP_FLAG_SPARSE_TAG`) are one bit per entity.
- The bits have room for all entities from the start, so setting one never allocates, moves nothing, and is allowed in a query.
- A query with such a tag goes through its bits and not through the chunks. The entities it gives are in groups, as many as are next to each other, so the loop looks the same as without tags. Groups are small if the tagged entities are far apart.

**Changes** have three forms (owner): `yworld_add` acts at once, or when the outermost query ends; `yworld_add_now` is an error in a query; `yworld_cmd_add` waits for `yworld_flush`. The same for spawning, despawning and removing.
- An entity that is spawned in a query has its handle at once, for storing it or adding more, but isn't alive yet.
- A change to an entity that isn't alive yet waits where its spawn waits, so it always comes after it.
- A waiting change whose entity is gone is skipped and counted, and its value is dropped.
- `init` and `drop` can change the world too. Those changes come afterwards.
- A loop that is left with `break` needs `yquery_end`. If it is missing, `yworld_flush` says so.

**Component types** are registered in each world (owner) and known by the `yname` of their name, which files can use later. Their `COMPONENT_ID` depends on the order and isn't for saving. Registering a name again replaces `init` and `drop`, for a reloaded library. Another size is refused while entities have the component; converting them needs the reflection of step 3.

**Limits:** 255 component types per world, tags included; 65,535 combinations of them; 1 MiB per component; alignment up to 64. A world belongs to one thread at a time until step 7. A handle used in the wrong world isn't noticed.

### Numbers

`zig build scene-benchmark`: 100,000 entities with position, velocity and health, one thread, Ryzen 7 5800H.

| | Time | Per entity |
|---|---|---|
| spawn with 3 components | 7.446 ms | 74.5 ns |
| the same with yworld_cmd_spawn and a flush | 10.964 ms | 109.6 ns |
| iterate: position += velocity * dt | 0.113 ms | 1.1 ns |
| the same, without 5% that have a sparse tag | 0.323 ms | 3.2 ns |
| yworld_get in random order | 1.653 ms | 16.5 ns |
| add a component | 6.861 ms | 68.6 ns |
| remove a component | 5.990 ms | 59.9 ns |
| add in a query | 8.199 ms | 82.0 ns |
| remove in a query | 6.486 ms | 64.9 ns |
| set a sparse tag | 1.483 ms | 14.8 ns |
| remove a sparse tag | 0.814 ms | 8.1 ns |
| find 5,000 with a sparse tag | 0.122 ms | 24.3 ns |
| despawn in random order | 7.267 ms | 72.7 ns |

- After the first round, the benchmark allocates nothing. The heap had 21.6 MiB at most, most of it for 100,000 waiting spawns and the chunks kept for later.
- Adding components one by one moves the entity each time, so spawn it with all of them.

### Checked

- 14 tests in [yworld_tests.c](../test/src/scene/yworld_tests.c): 400 rounds of random changes against a simple copy of the world, the same in two worlds; every single allocation failing once; a locked heap in steady use. `zig build test-scene` runs them without the engine, also as a 32-bit program and with the heap's checks (`YMEMORY_DEBUG=1`), and is part of `zig build test`.
- 11 errors put into the code on purpose. The tests found 9, and all 11 after two more cases were added.
- Builds for Windows, Android and the web, and the picture tests.
- **Not tried:** running a world in a browser, on a phone or on Windows. The testbed doesn't use worlds before step 2.

**Fixed on the way:** `zig build test` could fail in "scratch arena", because the memory tests counted blocks from four threads without atomics.
