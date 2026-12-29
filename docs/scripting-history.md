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
