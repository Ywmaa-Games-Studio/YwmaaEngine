# Scripting History

Completed steps and verification results for [roadmap-scripting.md](roadmap-scripting.md).

## Step 1: `SCRIPT_BACKEND` ABI, `Script` Component & Host API (`yhost_*`) (2026-12-29)

Built the foundational pure-C scripting runtime, handle-based host API, and ECS `Script` component in an isolated git worktree (`scripting-step1`) with zero edits to `ymemory.h`, `small_blocks.h`, `scene_tree.*`, `builtin_components.*`, or `asset_types.*`.

### What was added
- **`engine/src/scripting/yscript_backend.{h,c}`:**
  - `YSCRIPT_API_VERSION` (`1`) and `YSCRIPT_API_VERSION_MIN` (`1`).
  - `YSCRIPT_CAPABILITIES` (`u64` bitmask with `#define YSCRIPT_CAP_*` constants for strict C11 `-Wpedantic` compliance, covering world/input/physics/audio/events/log/assets/fs/net permissions, `YSCRIPT_CAP_SAFE_DEFAULT`, and `YSCRIPT_CAP_ALL`).
  - Generational handles (`YSCRIPT_MODULE_HANDLE`, `YSCRIPT_INSTANCE_HANDLE`, `YSCRIPT_WORLD_HANDLE`) with `*_INVALID`, `*_is_valid()`, `*_equals()`, and 64-bit `pack`/`unpack` helpers for future WASM ABI use.
  - Pluggable `SCRIPT_BACKEND` vtable (`load_module`, `unload_module`, optional `reload_module`, `create_instance`, `destroy_instance`, `call_lifecycle`, `reflect_properties`, `property_buffer_get`/`set`, optional `snapshot_save`/`restore`, optional `shutdown`).
  - Zero-global `YSCRIPT_RUNTIME` backed by `ALLOCATOR` (defaulting to engine heap with `MEMORY_TAG_GAME`), enforcing backend API versions, rejecting duplicate names, cleanly destroying dependent instances/modules on unregister/shutdown, and pushing/popping module capability masks around every `yscript_instance_call`.
  - **Hot-reload (`yscript_module_reload`):** copies old `YSTRUCT_DESC` via `ystruct_copy` and snapshots every live instance's property buffer before loading the replacement; leaves old module and instances intact on load failure; recreates instance impls while keeping `YSCRIPT_INSTANCE_HANDLE` valid; migrates values via `ystruct_convert` (handling added defaults, removed fields, `.old_name` renames, and numeric conversions).
- **`engine/src/scripting/yhost_api.{h,c}`:**
  - 100% handle-based pure-C host API (zero raw `YWORLD`/`SCENE_TREE`/component pointers exposed to scripts).
  - Fixed 64-slot generational world table protected by a lightweight `atomic_flag` lock (no-op under `-DYMEMORY_NO_THREADS`) with nested capability stack (depth 16, default `YSCRIPT_CAP_ALL` outside script invocations) and bounded 256-entry FIFO event ring queue (zero steady-state heap allocations).
  - Entity/tree helpers (`is_alive`, `spawn`, `despawn`, `name_get`/`set`, `find_by_name`, `parent_set`), transform helpers that auto-mark `tree->dirty` (`transform_get`/`set`, `position_get`/`set`, `translate`, `rotation_get`/`set`, `rotate_axis_angle`, `scale_get`/`set`), reflected component/property access (`component_has`, `property_get`/`set`, typed `f32`/`i32`/`bool`/`vec3` helpers routed through `yworld_property_set`), input action polling, physics/audio (delegating to `scene_physics_*`/`scene_audio_*` in engine builds or injectable `YHOST_PHYSICS_OPS`/`YHOST_AUDIO_OPS` in standalone tests), events, and logging.
  - Validates world/entity handles and required capability bits on every call, recording `yhost_last_error()` and logging warnings on denial.
- **`engine/src/scripting/script_components.{h,c}`:**
  - `YPROPERTY_DESC`-reflected `SCRIPT_COMP` (`backend_name`, `script_asset`, `enabled`, `overrides` list of `SCRIPT_PROPERTY_OVERRIDE`) with transient runtime handles (`backend_id`, `module_handle`, `instance_handle`, `created_called`) and no `drop` callback so it remains pure POD and hot-convertible.
  - `script_override_set`/`remove`/`find`/`apply_all`/`capture_all` across scalar, vector, quat, color, string, yname, asset ID, entity handle, enum, and flags types.
  - `SCRIPT_WORLD_RUNNER` tracking active `(ENTITY_HANDLE, YSCRIPT_INSTANCE_HANDLE)` bindings, syncing instance creation/destruction cleanly, snapshotting active lists before running `on_update`/`on_fixed_update` (outside any open `YQUERY` so scripts can freely mutate the world), and draining queued `yhost_event_emit` events to `on_event`.
- **Tests & build integration:**
  - `test/src/scripting/scripting_tests.{h,c}` (registered in `test/src/main.c`) with a mock backend testing backend registration/version rejection, `SCRIPT_COMP` reflection & overrides, hot-reload (same-schema, failed-reload rollback, and `v1 -> v2` schema migration), `yhost_*` entity/transform auto-dirty/input/physics/audio/event/snapshot APIs, capability denial, stale handles, and zero leaks under `YMEMORY_DEBUG=1`.
  - `test/scripting/{main,input_stub}.c` + `addScriptingTests` in `build.zig` defining `zig build test-scripting` (4 variants: ReleaseSafe, Debug+`YMEMORY_DEBUG=1`, NoThreads ReleaseSafe, NoThreads Debug+`YMEMORY_DEBUG=1`, compiled with `-DYSCRIPT_STANDALONE`).

### Verification
- `zig build test-scripting`: passed all 4 variants (`-Wall -Wpedantic -Werror`, zero leaks under `YMEMORY_DEBUG=1`).
- `zig build test-unit`: passed all 4 shards (`230 + 191 + 202 + 151 = 774` passed, 0 failed, 1 skipped), including full `libengine` compilation with the non-standalone `scene_physics_*`/`scene_audio_*` paths in `yhost_api.c`.
- `zig build test-scene`: passed all 6 variants (`96/96` each).

### Next
- **Step 2 (`Native C / Zig game_lib Backend Formalization & Authoring Ergonomics`)** fits cleanly in the next session.

## Step 2: Native C / Zig `game_lib` Backend Formalization & Authoring Ergonomics (2026-12-29)

Formalized the hot-reloadable native `GAME_LIB` workflow and per-entity native behaviors behind `SCRIPT_BACKEND`, added the C umbrella header with auto-dirty helpers, and shipped the first-party Zig 0.17.1 SDK module (`@import("ywmaa")`) eliminating hand-written reflection tables and `src/engine.h`.

### What was added
- **`engine/src/scripting/script_native.{h,c}`** (plus `yscript_module_impl_get`/`yscript_instance_impl_get` in `yscript_backend.{h,c}`):
  - Formal `SCRIPT_BACKEND` (`YSCRIPT_BACKEND_NATIVE_NAME = "native"`) supporting dynamic `.so`/`.dll` `GAME_LIB` files, static/in-memory `GAME_LIB` tables, and per-entity `YNATIVE_SCRIPT_DESC` behaviors.
  - `GAME_LIB_API_VERSION` validation returning `YSCRIPT_ERR_API_VERSION_MISMATCH` without touching the live module on failed reload.
  - Reflected custom component discovery (`script_native_module_component_count`/`get`) copying `YSTRUCT_DESC` metadata via `ystruct_copy` for the Editor.
  - Clean unregister-before-unload exchange hook (`PFN_SCRIPT_NATIVE_EXCHANGE`) invoked after installing the replacement (or `NULL` on final unload) and strictly before `old_lib->unload()` / `game_lib_unload()`, plus shared `script_native_world_detach_components(...)` helper (ready for Editor Step 17 live-reload during Play).
  - Zero-overhead direct `GAME_LIB` accessor (`script_native_module_game_lib`) and direct `start`/`update`/`fixed_update`/`stop` dispatch via `script_native_game_instance_bind`.
  - Per-entity `YNATIVE_SCRIPT_DESC` lifecycle, `YSTRUCT_DESC` reflection, property overrides, `ystruct_convert` hot-reload migration (including struct size changes), and POD snapshot save/restore.
- **`engine/src/ywmaa.h`:**
  - Single umbrella include for common gameplay APIs (ECS, reflection, math, input, scripting, plus scene/physics/audio/animation/debug lines in full engine builds).
  - Inline auto-dirty helpers: `ytransform_move`, `ytransform_rotate_axis`, `ytransform_rotate_y`, `yquery_transforms_mut`, `yentity_mark_dirty`, `yentity_transform_get`/`mut`, `yentity_position_get`/`set`, `yentity_move`, `yentity_rotation_get`/`set`, `yentity_rotate_axis`/`y`, `yentity_scale_get`/`set`, and `yentity_find`.
- **`sdk/zig/ywmaa.zig` (`@import("ywmaa")`, Zig 0.17.1):**
  - `comptime` `@typeInfo` reflection generating `YSTRUCT_DESC`/`YPROPERTY_DESC` directly from Zig `extern struct`s (primitives, `Vector2`/`3`/`4`, `.as_color`/`.as_quat`, `ASSET_ID`, `ENTITY_HANDLE`, `[N]u8` strings, fixed arrays, enums, nested `extern struct`s, optional `description`/`old_name`/`fields` metadata, and `.hidden` fields).
  - Typed query iterators (`game.query(.{ SPINNER, ywmaa.Mut(ywmaa.Transform) })`) with zero user-side `@ptrCast`/`@alignCast` and automatic `tree->dirty` tagging for `Mut(Transform)`.
  - `ywmaa.exportGame(...)` hiding `callconv(.c)` / `types_register` / `GAME_LIB_API_VERSION` / `<lib_name>_create` export wiring, plus `ywmaa.log.*` and transform/entity helpers.
  - Uses Zig `std.fmt.bufPrint` (0.17.1 compatible) and direct `extern` math calls to avoid Zig 0.17.1 `translate-c` `splitType` on `static inline` `Vector3`-by-value C functions.
- **Editor, `testbed_lib`, templates & docs:**
  - `editor_lib/src/editor_game_lib.{h,c}` now routes project `game_lib` load/reload/close through `YSCRIPT_RUNTIME` + `script_native`, exposing `editor_game_lib_component_count`/`get`.
  - `testbed_lib/src/game_library.c` adds `stop` and `unload` callbacks resetting module statics cleanly on reload.
  - Updated C/Zig project templates (`editor_lib/templates/`), `editor_code.c`, `editor_code_files.c`, `engine/tools/docs_tool.c`, and `test/src/editor/editor_code_tests.c`; removed obsolete `editor_lib/templates/zig/src/engine.h`.
  - Shrunk `SPINNER` examples in `docs/scripting/{first-component,zig}.md` and updated `docs/scripting/first-steps.md`.
- **Tests (`test/src/scripting/scripting_tests.c`, `build.zig`):**
  - Added `script_native` `GAME_LIB` backend test (version mismatch rejection, component discovery, direct tick dispatch, reload rollback, unregister-before-unload ordering, zero leaks), native per-entity behavior test (overrides, events, snapshots, `v1 -> v2` schema migration reload, zero leaks), and `ywmaa.h` umbrella/auto-dirty helper test.

### Verification
- `zig build test-scripting`: passed all 4 variants (`ReleaseSafe`, `Debug`+`YMEMORY_DEBUG=1`, `NoThreads ReleaseSafe`, `NoThreads Debug`+`YMEMORY_DEBUG=1`) under `-Wall -Wpedantic -Werror` with zero leaks.
- `zig build test-docs`: passed (`All examples of docs/scripting work.`), including `docs_tool check`, C `SPINNER` (`first-component` & `first-component-small`), Zig `SPINNER` (`zig`), and both new-project templates (`first-steps`, `first-steps-zig`).
- `zig build test-unit`: passed all 4 shards (`151 + 191 + 233 + 202 = 777` passed, 0 failed, 1 skipped), including `editor_file_tests` (9-version dynamic `game_lib` exchange and 60-round zero-leak reload) and `editor_code_tests`.
- `zig build`: passed (including `testbed_lib`).

### Next
- **Step 3 (`WebAssembly Backend (-Dscript-wasm, WAMR + Browser Bridge)`)** fits cleanly in the next session.
