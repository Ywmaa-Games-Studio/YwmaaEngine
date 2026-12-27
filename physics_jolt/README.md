# physics_jolt

[Jolt Physics](https://github.com/jrouwe/JoltPhysics) behind the engine's C interface ([yphysics.h](../engine/src/physics/yphysics.h)). Only this folder has C++ in it.

- **`src/`** is ours: the plugin (bodies in `physics_jolt_plugin_main.cpp`, and shapes, queries and debug lines in a file each), and Jolt's memory, scratch space and jobs on top of the engine's.
- **`thirdparty/jolt/`** is Jolt 5.7.0, commit `cf16769bb0ede9c45d57d06068ff0689e9702f5c`, unchanged: its `Jolt` folder and `LICENSE` (MIT).

**To update:** replace those two with the ones of a newer release, change the version here, and run `zig build test-physics`.

**Compile flags** (`joltFlags` in [build.zig](../build.zig)) have to be the same for Jolt and `src/`: the `JPH_*` ones change the layout of its classes. `RegisterTypes` checks some of them when it starts.

Left out: its GPU compute backends and hair on them, its object stream, debug renderer and profiler.
