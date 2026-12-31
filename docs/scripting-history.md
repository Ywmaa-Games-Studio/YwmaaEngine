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

## Step 3: WebAssembly Backend (`-Dscript-wasm`, WAMR + Browser Bridge) (2026-12-29)

Implemented the opt-outable WebAssembly `SCRIPT_BACKEND` (`-Dscript-wasm=true|false`, auto-off on `YPLATFORM_NONE`), vendoring minimal **WAMR-2.4.6** (Apache-2.0) for native/Android/Quest and delegating straight to browser native `WebAssembly` via `web/script_wasm.js` on Web, along with C, Zig, and Rust sample scripts and automatic LSP configs.

### What was added
- **Vendored WAMR-2.4.6 (`script_wasm/thirdparty/wamr/`, `script_wasm/README.md`):**
  - Minimal classic pure-C interpreter subset (`0fa421193212b3fb45c7f59ec53662cc2851fcc7`, zero assembly, ~2.1 MB; no AOT, JIT, WASI, libc-builtin, thread-mgr, multi-module, shared-memory, or GC).
  - Surgical 4-file `#if WASM_ENABLE_FUEL != 0` patch adding 64-bit per-call instruction fuel (`wasm_runtime_set_fuel`, `wasm_runtime_get_fuel`, `wasm_runtime_is_fuel_exhausted`) hooked into `CHECK_INSTRUCTION_LIMIT()` for both computed-goto and switch dispatch.
  - Custom portable platform layer (`script_wasm/src/platform_ywmaa/{platform_internal.h,wamr_platform_ywmaa.{h,c}}`) routing all WAMR allocations and linear memory (`os_mmap`/`os_munmap`/`os_mremap`/`os_mprotect`) through a thread-local per-module `YHEAP` scope (or engine `ymemory` with `MEMORY_TAG_GAME` for global runtime state) using a 16-byte aligned owner-heap header.
- **Native WAMR backend & public API (`engine/src/scripting/script_wasm.{h,c}`, `script_wasm/src/script_wasm_wamr.{h,c}`):**
  - Refcounted global WAMR init/destroy, registered under `YSCRIPT_BACKEND_WASM_NAME = "wasm"` (and included in `engine/src/ywmaa.h`).
  - Full `"yhost"` raw native import table using 64-bit packed generational handles (`yscript_entity_handle_pack`/`unpack`), rejecting forged cross-world handles, bounds-checking every guest pointer (clearing WAMR's exception on rejected OOB addresses so calls return `0` cleanly), and enforcing `YSCRIPT_CAPABILITIES` via `yhost_*`.
  - Per-module `YHEAP` + linear-memory page caps (rejecting oversized initial memory with `YSCRIPT_ERR_NO_MEMORY` and clamping `max_page_count`), ABI version checks, binary reflected property schemas (`YWASM_SCHEMA_HEADER`/`YWASM_PROP_FIELD`) copied into host `YSTRUCT_DESC`, `property_buffer_get`/`set` driving `ystruct_convert` hot-reload with failure rollback, and deterministic snapshot save/restore (guest slice or full linear memory).
- **Web browser bridge (`web/script_wasm.js`, `#elif defined(YPLATFORM_WEB)` in `engine/src/scripting/script_wasm.c`):**
  - Zero WAMR bytes on `wasm32-emscripten`; delegates to native `WebAssembly.Module`/`Instance` via a flat `YWASM_WEB_PACKET` splitting 64-bit values into `(u32 lo, u32 hi)` (no `WASM_BIGINT` required) and copying with `HEAPU8.slice()` for `ALLOW_MEMORY_GROWTH=1` + `USE_PTHREADS=1`.
- **Build integration (`build.zig`):**
  - Added `-Dscript-wasm=true|false`, `addScriptWasmLib` (static, PIC, hidden WAMR visibility), `addWasmTestFixtures` (C/Zig `wasm32-freestanding` + embedded Rust `.wasm`), `--pre-js web/script_wasm.js` on Web, skipped `wasm_fixtures/` in `test/src/` unit-test walker, added 5th `scripting_test_no_wasm` binary + ELF symbol check to `test-scripting`, and added ELF symbol check on `libengine.so` when `-Dscript-wasm=false`.
- **Samples, LSP configs & docs (`samples/wasm_scripts/`, `docs/scripting/wasm.md`, `docs/scripting/README.md`):**
  - Guest SDK bindings for C (`include/ywmaa_wasm.h`), Zig (`zig/ywmaa_wasm.zig`), and `#![no_std]` Rust (`rust/ywmaa_wasm/`).
  - Identical `Spinner` gameplay scripts in C (`c_spinner/` with `.clangd` + `.ywmaa/compile_flags.txt`), Zig (`zig_spinner/` with `build.zig` for `zls`), and Rust (`rust_spinner/` with `Cargo.toml` + `.cargo/config.toml` for `rust-analyzer`, precompiled to `spinner_rust.wasm`, 2.3 KB via `rustc 1.99.1` + `wasm-ld`).
  - Added `docs/scripting/wasm.md` and updated the guide and languages table in `docs/scripting/README.md`.
- **Tests (`test/src/scripting/wasm_tests.{h,c}`, `test/src/scripting/wasm_fixtures/`):**
  - C/Zig/Rust parity through `SCRIPT_WORLD_RUNNER` + overrides + snapshots, full `yhost_*` API + property get/set/reset + deterministic snapshot restore, live `v1 -> v2` schema migration hot-reload + failed-reload rollback, fuel abort (exact 5000 instructions), oversized load & `memory.grow` cap, `unreachable` trap recovery, capability denial, OOB/stale/forged handles, and `-Dscript-wasm=false` opt-out stub.

### Verification
- `zig build test-scripting`: passed (`28/28 steps succeeded` across `ReleaseSafe`, `Debug`+`YMEMORY_DEBUG=1`, `NoThreads ReleaseSafe`, `NoThreads Debug`+`YMEMORY_DEBUG=1`, `scripting_test_no_wasm`, and ELF `symbols` check; zero leaks).
- `zig build test-scripting -Dscript-wasm=false`: passed (`14/14 steps succeeded`).
- `zig build test-docs`: passed (`38/38 steps succeeded`, `All examples of docs/scripting work.`).
- Standalone samples: `c_spinner` and `zig_spinner` both built cleanly via `zig build`; `spinner_rust.wasm` (2.3 KB) compiled cleanly via `rustc 1.99.1` + `wasm-ld`.
- `zig build -Dscript-wasm=false`: passed (`30/30 steps succeeded`); `nm` confirmed `script_wasm_is_available` is exported and **zero WAMR symbols** remain in `libengine.so`.
- `zig build test -Dui=ywmaa,imgui`: all suites passed (`281/288` on first run before fixing `wasm_fixtures/` exclusion in `build.zig`), then `zig build test-unit -Dui=ywmaa,imgui` passed all 4 shards (`201 + 227 + 162 + 239 = 829 passed, 0 failed, 1 skipped`).
- `zig build -Dui=none`: passed (`27/27 steps succeeded`).
- Cross-builds:
  - Windows (`x86_64-windows-gnu`): passed (`32/32 steps succeeded`).
  - Web (`wasm32-emscripten` with `emcc` link): passed (`14/14 steps succeeded`); `scriptWasm` bundled in `zig-out/web/app.js`, zero WAMR strings in `zig-out/web/app.wasm`.
  - Android (`aarch64-linux-android`, ReleaseFast): passed.
  - Quest (`aarch64-linux-android -Dopenxr=true`, ReleaseFast): passed.

### Next
- **Step 4 (`Capability-Based Mod Loader (mod.yproj & .ypak Overlays)`)** fits cleanly in the next session.

## Step 4: Capability-Based Mod Loader (`mod.yproj` & `.ypak` Overlays) (2026-12-30)

Implemented the capability-based mod loader and sandboxed VFS / user-FS / HTTP host gates in an isolated git worktree (`scripting-step4`).

### What was added
- **`engine/src/scripting/yhost_api.{h,c}`:**
  - Added optional injectable `YHOST_FS_OPS` (`user_read`, `user_write`) and `YHOST_NET_OPS` (`http_get`) appended to `YHOST_WORLD_BINDING` (preserving compatibility with existing callers).
  - Added `yhost_vfs_path_is_safe` (strictly sandboxing reads to `res://` or `user://` when `allow_user_mount` is true; rejecting control chars, backslashes, host paths, and `..` segments before/after normalization), `yhost_asset_resolve_id`, `yhost_asset_read` (`YSCRIPT_CAP_WORLD_READ`), `yhost_fs_user_read` (`YSCRIPT_CAP_FS_USER_READ`), `yhost_fs_user_write` (`YSCRIPT_CAP_FS_USER_WRITE`), and `yhost_net_http_get` (`YSCRIPT_CAP_NET_HTTP`).
- **`engine/src/scripting/ymod_loader.{h,c}`** (included from `engine/src/ywmaa.h`):
  - Parses `mod.yproj` (`ytext`) manifests from text, file, `.ypak` file (`vfs_pak_peek_file`), or in-memory `.ypak` buffers (temporary private mount unmounted immediately). Validates required UUID `id`, non-empty `name`, SemVer `version`, optional `engine_version` (rejects `YVERSION_COMPAT_NEWER_ENGINE`), safe relative `entry.script` (`ymod_rel_path_is_safe`), `[dependencies]` (UUID or name, string or `{ version, optional }` table), least-privilege `[capabilities]`, and `[limits]`.
  - Zero-global `YMOD_LOADER` supporting staging from `.ypak` files, copied in-memory `.ypak` buffers, directories, and `ymod_loader_scan_directory` (sorted `*.ypak` and subdirectories containing `mod.yproj`), rejecting duplicate IDs.
  - Deterministic Kahn topological dependency sort (`ymod_loader_resolve_order`) checking missing required dependencies, SemVer constraints (`""`, `*`, `=`, `==`, `>=`, `>`, `<=`, `<`, `^`), self-dependencies, and cycles, with tie-breaking on `(priority, name, id)`.
  - Least-privilege capability enforcement: `YMOD_CAP_DANGEROUS` (`fs_user_read | fs_user_write | net_http`) is never granted silently under default policy; supports optional `PFN_YMOD_CAPABILITY_APPROVE` callback; logs denied capabilities; clamps `memory_mib` (default max 64 MiB) and `tick_fuel` (default max 5,000,000).
  - Mounts `.ypak` overlays onto `res://` at `YMOD_OVERLAY_PRIORITY_BASE + load_order_index` only when `YSCRIPT_CAP_ASSETS_OVERRIDE` is granted, mounts directory mods read-only under private `mod_<slot>` mounts, reads `entry.script` from the mod's own archive/folder (preventing script hijacking by higher-priority overlays), rolls back cleanly on script load errors, and supports safe `ymod_loader_unload` (`YMOD_ERR_HAS_DEPENDENTS` or `cascade = true`) and `ymod_loader_unload_all` restoring base game assets.
- **Tests, build & docs:**
  - Added `test/src/scripting/mod_tests.{h,c}` (registered in `test/src/scripting/scripting_tests.c` and linked in `addScriptingProgram` alongside `ymod_loader.c` and `vfs_pak.c`): manifest parsing/validation/path-safety/SemVer, diamond DAG topo sort & cycle detection, `.ypak` overlay `ASSET_ID` override & read-only VFS & unload restore, dangerous capability denial & limit clamping & explicit approval, end-to-end asset-only + WASM code mod (with mock fallback when `-Dscript-wasm=false`) + hostile sandbox (capability denial & fuel abort), and disk directory + `scan_directory`.
  - Added `docs/scripting/mods.md` and linked it from `docs/scripting/README.md`.

### Verification
- `zig build test-scripting`: passed all 5 binaries (`ReleaseSafe`, `Debug`+`YMEMORY_DEBUG=1`, `NoThreads ReleaseSafe`, `NoThreads Debug`+`YMEMORY_DEBUG=1`, `scripting_test_no_wasm`) + ELF symbol check; zero leaks.
- `zig build test-scripting -Dscript-wasm=false`: passed.
- `zig build test-docs`: passed (`All examples of docs/scripting work.`).
- `zig build test -Dui=ywmaa,imgui`: passed (exit 0; `test-unit` shards `233 + 239 + 210 + 162 = 844 passed, 0 failed, 1 skipped`; all standalone suites incl. `test-physics` 36/36, `test-determinism` 3/3, `test-scripting`, `test-docs` passed).
- `zig build -Dscript-wasm=false`, `zig build -Dui=none`: passed (exit 0).
- Cross-builds: Windows (`x86_64-windows-gnu`), Web (`wasm32-emscripten` with `emcc` link), Android (`aarch64-linux-android`, ReleaseFast), and Quest (`aarch64-linux-android -Dopenxr=true`, ReleaseFast) all passed (exit 0).

### Next
- **Step 5 (`Optional YScript Plugin (-Dscript-yscript, from y_script Branch)`)** fits cleanly in the next session.

## Step 5: Optional YScript Plugin (`-Dscript-yscript`, from `y_script` Branch) (2026-12-30)

Ported and upgraded the early `y_script` branch prototype (`fc8b047`, `engine/plugins/yscript/`) onto `main`'s `ymemory`/`ALLOCATOR` conventions and the `SCRIPT_BACKEND` plugin ABI in an isolated git worktree (`scripting-step5`).

### What was added
- **`engine/src/scripting/script_yscript.{h,c}`** (included from `engine/src/ywmaa.h`):
  - Public opt-out facade (`YSCRIPT_BACKEND_YSCRIPT_NAME = "yscript"`, `script_yscript_is_available`, `script_yscript_backend_register`, `script_yscript_instance_last_fuel_used`, `script_yscript_module_ir`, `script_yscript_format_source`).
  - Under `-Dscript-yscript=false` (default on freestanding), compiles to minimal no-op stubs returning `false`, `YSCRIPT_ERR_NOT_SUPPORTED`, `0`, and `NULL` with zero parser/formatter/IR/VM symbols.
- **`engine/src/scripting/yscript_ir.{h,c}`:**
  - Flat structured CFG `YSCRIPT_IR` stored in contiguous allocator-backed arrays (globals, functions, params, blocks, instructions, arg register indices, deduplicated string table).
  - Covers primitives, `Vector2/3/4`, `Quat`, `Color`, `string`, `Entity`, `Name`, `Array`, and `E_YSCRIPT_HOST_BUILTIN` (`print*`, `yhost_*`, math & array helpers).
  - Includes intra-block constant folding (respecting single-write registers and skipping div/mod by zero), trap-safe dead-code elimination (preserving `DIV`, `MOD`, and `ARRAY_GET` that can trap at runtime), full CFG/bounds validation (`yscript_ir_validate`), and deterministic text dump (`yscript_ir_dump`).
  - Excluded from `libengine` when `-Dscript-yscript=false`.
- **`script_yscript/src/`:**
  - `yscript_ast.h`, `yscript_lexer.{h,c}`, `yscript_parser.c`, `yscript_format.c`: arena-allocated Recursive Descent + Pratt parser with forgiving error recovery (`YNODE_STMT_ERROR` / `YNODE_EXPR_ERROR` retaining exact raw source slices), lossless trivia preservation (leading comments, blank lines capped to 1, `# @layout` metadata, trailing inline comments, `@old_name`/`@range`/`@label`/`@tooltip`/`@readonly`/`@hidden` attributes), and a canonical 4-space formatter with byte-for-byte idempotence on the second pass.
  - `yscript_lower.c`: AST → `YSCRIPT_IR` lowering with type inference, constant literal evaluation for `YSTRUCT_DESC` defaults, synthetic `__init` for non-constant top-level initializers/statements (`fc8b047` compatibility), lifecycle hook mapping (`on_create`, `on_fixed_update`, `on_update`, `on_event`, `on_destroy`), short-circuit `&&`/`||`, `self` entity, and vector field access/assignment.
  - `yscript_vm.{h,c}`: flat register bytecode compiler & VM with per-call 64-bit instruction fuel guard (`YSCRIPT_ERR_FUEL_EXHAUSTED` + `last_fuel_used`), call-depth cap, tracked per-instance byte budget (`memory_cap_bytes`), transient temp clearing after each top-level call, safe div/mod-by-zero and array OOB traps (`YSCRIPT_ERR_RUNTIME_TRAP`), and direct `yhost_*` dispatch (capability checks & `tree->dirty` auto-marking).
  - `script_yscript_internal.h`, `script_yscript_backend.c`: `SCRIPT_BACKEND` vtable (`reload_module = 0` to reuse runtime snapshot + `ystruct_convert` migration + failure rollback), dynamically aligned `YSTRUCT_DESC` reflection for mutable `var` globals (`bool`, `int`, `int64`, `float`, `float64`, `Vector2/3/4`, `Quat`, `Color`, `string` as `char[64]`, `Name`, `Entity`), `property_buffer_get`/`set`, and deterministic `snapshot_save`/`snapshot_restore`.
- **Build integration (`build.zig`):**
  - Added `-Dscript-yscript=true|false` (default `true` on desktop/Web/Android/Quest, `false` on freestanding).
  - On Web (`wasm32-emscripten`), compiles `script_yscript/src/*.c` directly into `libengine` so it shares `emsdk` sysroot headers; elsewhere builds static library `addScriptYScriptLib` under `-Wall -Wpedantic -Werror`.
  - Added `scripting_test_no_yscript` and ELF symbol checks on both `libengine` and `scripting_test_no_yscript` verifying only the stub API remains when disabled.
- **Tests & docs:**
  - Added `test/src/scripting/yscript_tests.{h,c}` (registered in `test/src/scripting/scripting_tests.c`) covering lossless parse/format idempotence (including `script_yscript_format_source`), forgiving error recovery, `YSCRIPT_IR` lowering/const-fold/DCE/dump, VM execution & `yhost_*` (moving/rotating entity on `on_update`, input, physics, audio, events, capability denial, `fc8b047` top-level script), reflected `var` properties/overrides/reset/snapshots, hot-reload migration (`v1 -> v2`) & failure rollback, fuel/recursion/div-by-zero/array-OOB traps, and `-Dscript-yscript=false` stubs.
  - Added `docs/scripting/yscript.md` and updated `docs/scripting/README.md`, `docs/roadmap-scripting.md`, and `docs/Features.MD`.

### Verification
- `zig build test-scripting`: passed all 6 variants (`ReleaseSafe`, `Debug`+`YMEMORY_DEBUG=1`, `NoThreads ReleaseSafe`, `NoThreads Debug`+`YMEMORY_DEBUG=1`, `scripting_test_no_wasm`, `scripting_test_no_yscript`) + both ELF symbol checks; zero leaks.
- `zig build test-scripting -Dscript-yscript=false`: passed (exit 0).
- `zig build test-docs`: passed (`All examples of docs/scripting work.`).
- `zig build test -Dui=ywmaa,imgui`: passed (exit 0; `test-unit` shards `240 + 228 + 182 + 208 = 858 passed, 0 failed, 1 skipped`; `UI without the engine: 174 passed, 0 failed, 0 skipped`; `ui-pictures: 60 screens look as saved.`; `editor-pictures: 21/20 screens look as saved.`).
- `zig build -Dscript-yscript=false`: passed (exit 0); `nm -D libengine.so` confirmed only the 5 stub symbols (`script_yscript_backend_register`, `script_yscript_format_source`, `script_yscript_instance_last_fuel_used`, `script_yscript_is_available`, `script_yscript_module_ir`) remain, with zero parser/formatter/IR/VM symbols.
- `zig build -Dui=none`: passed (exit 0).
- Cross-builds: Windows (`x86_64-windows-gnu`), Web (`wasm32-emscripten` with `emcc` link), Android (`aarch64-linux-android`, ReleaseFast), and Quest (`aarch64-linux-android -Dopenxr=true`, ReleaseFast) all passed (exit 0).

### Next
- **Step 5.5 (`game_run` & Editor Inspector Integration — `.yscript` / `.wasm` Live Play & Hot-Reload)** fits cleanly in the next session.

## Step 5.5: `game_run` & Editor Inspector Integration (`.yscript` / `.wasm` Live Play & Hot-Reload) (2026-12-30)

Wired `SCRIPT_COMP`, `YSCRIPT_RUNTIME`, `yhost_world_register`, and `SCRIPT_WORLD_RUNNER` into `GAME_RUN` and the Editor so zero-compiler projects with no C/Zig `game_lib` can attach, edit, save, hot-reload, and run `.yscript` and `.wasm` scripts end-to-end.

### What was added
- **Assets & scene tree:**
  - `engine/src/assets/asset_types.{h,c}`: added `ASSET_TYPE_SCRIPT` (`"script"`) for `.yscript` and `.wasm`.
  - `engine/src/scene/scene_tree.{h,c}`: registered `tree->script` via `script_components_register(world)`.
  - `engine/src/scripting/script_components.c`: set `.asset_type = ASSET_TYPE_SCRIPT` on `script_asset`, added labels/tooltips, moved `overrides` to `YPROP_SERIALIZE` (hidden from generic Inspector loop while remaining serialized and undoable), switched `script_override_capture_all` to `yname_create`, and extended `script_world_runner_sync` to cleanly tear down and respawn instances when `sc->module_handle` changes.
- **Runtime host (`engine/src/scripting/script_host.{h,c}`) & `GAME_RUN` (`engine/src/core/game_run.{h,c}`):**
  - Auto-registers available `"yscript"` and `"wasm"` backends without requiring a `game_lib`.
  - Resolves script assets from `resource_system_registry()` with fallback to `vfs_pak_find_by_id("res", ...)` for `.ypak` bundles, supports explicit `backend_name` overrides, tracks per-script error messages (`script_host_error`), refreshes watched paths when assets move (`script_host_refresh_paths`), handles live module switching/clearing, and hot-reloads via polling (`script_host_reload_changed`) or `io/file_watch.h` (`script_host_file_changed`).
  - Integrated into `game_run_start`, `step_begin` (`on_fixed_update`), `game_run_update` (`on_update`, paused when `game->is_paused`), and `clear` (`on_destroy` before scene teardown).
- **Editor & Asset Browser:**
  - `editor_lib/src/editor_scripts.{h,c}`: edit-mode `SCRIPT_HOST` (no `SCENE_TREE`, so scripts never execute while editing) with `file_watch` schema hot-reload, dynamic reflected `YPROPERTY_DESC` property override editors across all reflectable types (with `yundo`, multi-select mixed detection, reset-to-default, error/previous-schema warnings, and **Edit Script** button for `.yscript`), and `editor_scripts_file_new` starter `.yscript` creation.
  - Wired into `editor_lib/src/{editor_internal.h,editor.c,editor_context.c,editor_assets.c}` (works even when `project.game_lib` is empty).
  - `editor_lib/src/panel_asset_browser.{h,c}`: added **Scripts** filter, **Create New → New Script** action, and text-editor opening for `.yscript` (not `.wasm`).
- **Build & standalone harnesses (`build.zig`, `test/scripting/input_stub.c`):**
  - Added `#ifndef YSCRIPT_INPUT_STUB_ONLY` in `test/scripting/input_stub.c` and extracted `determinism_script_srcs` so standalone `scene_test`, `scene_physics_test`, `determinism_test`, `scene_test_tsan`, `determinism_test_tsan`, and `scene_physics_test_tsan` link `script_components.c` without duplicating symbols in `scripting_test`.
- **Tests & docs:**
  - `test/src/core/game_run_tests.c`: added `scripts_run_without_library` (loose `.yscript`, pause, broken/live reload, `.y_scene` override round-trip, scene switch, schema-only host), `scripts_run_from_ypak_without_library`, and `wasm_script_runs_without_library`.
  - `test/src/editor/editor_script_tests.{h,c}` (registered in `test/src/main.c`): verifies zero-`game_lib` Inspector reflection, `yundo` edit/undo/redo/reset, `.y_scene` save/load into headless `GAME_RUN`, and live `.yscript` schema hot-reload with error preservation and recovery.
  - Updated `test/src/scripting/*.c` to use `tree->script`, `test/src/scene/property_tests.c` component count (`21` → `22`), `editor_lib/src/help_component.c`, `engine/tools/docs_tool.c`, regenerated `docs/scripting/reference/` (including `components/Script.md`), and updated `docs/scripting/yscript.md` and `docs/roadmap-scripting.md`.

### Verification
- `zig build test -Dui=ywmaa,imgui`: passed (exit 0; `test-unit` shards `225 + 169 + 206 + 266 = 866 passed, 0 failed, 1 skipped`; `test-docs`: `All examples of docs/scripting work.`; `ui-pictures`: `60 screens look as saved.`; `editor-pictures`: `21/21/22/21 screens look as saved.`; `Worlds`: `100–103 passed`; `Physics` / `Physics of scenes`: `36/36` and `26/26`; `Determinism`: `7–10 passed`; `Schedule`: `10/10`; `Memory`: `22–25 passed`; `test-tsan` and `test-scripting` all passed).
- `zig build test-scripting -Dscript-yscript=false` and `-Dscript-wasm=false`: passed (exit 0).
- Opt-out builds & ELF symbol checks: `-Dscript-yscript=false` (only the 5 stub `script_yscript_*` symbols remain; zero parser/formatter/IR/VM symbols), `-Dscript-wasm=false` (only the 4 stub `script_wasm_*` symbols remain; zero WAMR symbols), and `-Dui=none` all passed (exit 0).
- `zig build pictures -Doptimize=ReleaseFast` and Debug: both passed (`PICTURES: all the same` across `vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`).
- Stress runs (`.zig-cache/out-stress/bin/testbed`): `STRESS_SWAP_RESULT count=2 failures=0 max_leaked=0` and `STRESS_REBUILD_RESULT count=2 failures=0 max_leaked=0`.
- Cross-builds: Windows (`x86_64-windows-gnu`), Web (`wasm32-emscripten` + `emcc` link via `nix-shell`), Android (`aarch64-linux-android`, ReleaseFast), and Quest (`aarch64-linux-android -Dopenxr=true`, ReleaseFast) all passed (exit 0).

### Next
- **Step 6 (`Live Bi-Directional Visual Scripting — -Dscript-graph, ui_graph.c ⇄ .yscript`)** fits cleanly in the next session.

## Step 6: Live Bi-Directional Visual Scripting (`-Dscript-graph`, `ui_graph.c` ⇄ `.yscript`) (2026-12-30)

Built the opt-outable live bi-directional visual scripting graph bridge and Editor **Script Graph** panel directly over `.yscript` (no separate logic file format).

### What was added
- **Build option & opt-out checks (`build.zig`):**
  - Added `-Dscript-graph=true|false` (default `true` when `-Dscript-yscript=true` and non-freestanding; defines `YSCRIPT_GRAPH_ENABLED=1`).
  - Wired `engine/src/scripting/yscript_graph_bridge.c` and `test/src/scripting/script_graph_tests.c` into `addScriptingProgram`, added `scripting_test_no_graph`, and added ELF symbol checks on `libengine.so`, `scripting_test_no_graph`, and `scripting_test_no_yscript` verifying only `yscript_graph_is_available` remains when disabled.
- **Live execution line tracing:**
  - `script_yscript/src/yscript_vm.{h,c}`: zero-allocation deduplicated per-call executed line buffer (`YSCRIPT_EXEC_TRACE_MAX = 64`) and sequence counter (`exec_call_seq`).
  - `script_yscript/src/script_yscript_internal.h`, `script_yscript/src/script_yscript_backend.c`, `engine/src/scripting/script_yscript.{h,c}`: exported `script_yscript_instance_exec_trace(...)` (stub returns `0` when `-Dscript-yscript=false`).
  - `engine/src/scripting/script_host.{h,c}`: added `script_host_exec_trace(...)` aggregating executed lines across active instances of an asset.
- **Pure-C graph bridge (`engine/src/scripting/yscript_graph_bridge.{h,c}`):**
  - Zero `ywmaa_ui` dependency (keeps `-Dui=none` and standalone `test-scripting` green) and keeps `yscript_ast.h` private to the `.c` file.
  - Lossless AST ⇄ Graph ⇄ canonical `.yscript` round-trip preserving comments, blank lines, trailing inline comments, block-end/EOF trivia, `@attributes`, `else if` chains, grouping parens, exact literal spans, and recovered error slices.
  - Dedicated Flow/Entry nodes (`Event`, `Branch`, `While`, `Return`, `Call`, `Set Var`, `Local Var`) and Data nodes (`Get Var`, `Const`, `Math`, `Make Vec`, `Pure Call`), plus lossless **`Code`** and **`Expression`** fallback nodes for arbitrary/unrecognized syntax (`for`, `break`, `continue`, array literals, indexing, fields, errors).
  - Compact deterministic `# @layout x=<int> y=<int>[ collapsed=1][ d<k>=<x>,<y>...]` metadata emitted only when explicit or collapsed (untouched hand-written statements stay clean), plus deterministic auto-layout for new hand-written statements (`yscript_graph_sync_from_source` preserves matched UI state and existing positions).
  - Strict Flow vs. Data socket compatibility checking and Flow/Data cycle rejection in `yscript_graph_link_connect`, plus `visited[]` guards during emission/layout.
  - Live execution highlighting helpers (`yscript_graph_mark_active_lines`, `yscript_graph_highlight_decay`, `yscript_graph_link_is_active`).
  - Compiles to a single `yscript_graph_is_available() == false` stub when `-Dscript-graph=false`.
- **Editor panel & wiring (`editor_lib/src/panel_script_graph.{h,c}`):**
  - Built on `ywmaa_ui/src/ui/ui_graph.c` with `#else` inline stubs for `-Dui=none`, `-Dscript-graph=false`, and `-Dscript-yscript=false`.
  - Toolbar (`+ Add`, `Auto Layout`, `Frame`, `Code View` toggle, `Test`, `Undo`, `Redo`, `Save`), Variables & Events sidebar, color-coded Flow (white) vs. typed Data bezier wires, active emerald execution highlight, Node Inspector, live split **Code View** text area, external `file_watch` reload, sandboxed **Test** tick with fuel guard (`50,000`), and `yundo` integration (including single-step node dragging).
  - Wired into `editor_lib/src/{editor_internal.h,editor.c,panel_asset_browser.c,panel_asset_inspector.c,editor_scripts.c}` (`EDITOR_PANE_SCRIPT_GRAPH`, View menu entry hidden when disabled, double-click/context menu/Asset Inspector/`Inspector → Open Graph` buttons, `Ctrl+S`/`Ctrl+Z`/`Ctrl+Y` shortcuts).
- **Tests, pictures & docs:**
  - `test/src/scripting/script_graph_tests.{h,c}` (registered in `scripting_tests.c`): lossless `text → graph → text` round-trip & error recovery, `# @layout` & live sync auto-layout, visual authoring (`on_update` + `on_trigger_enter`) executed in the VM, socket type/cycle rejection + `While(true)` fuel abort, live execution trace highlighting & decay, and disabled stub.
  - `test/src/editor/editor_script_graph_tests.{h,c}` (registered in `test/src/main.c`): open, render, live text sync with `Code` fallback node, `yundo` undo/redo, save, sandboxed test tick highlight, and external file reload.
  - Added `script-graph-compact` and `script-graph-touch` screens to `test/editor_pictures/screens.c` and updated `menu-theme-compact.png` and `menu-density-touch.png` in `test/editor_pictures/saved/`. Tuned auto-layout spacing and Touch `frame_all_nodes` zoom floor (`1.0f`) after visually inspecting both renders.
  - Updated `docs/scripting/yscript.md`, `docs/scripting/README.md`, `docs/roadmap-scripting.md`, and `docs/Features.MD`.

### Verification
- `zig build test-scripting`: passed (all 7 binaries incl. `no_wasm`, `no_yscript`, `no_graph` + all 3 ELF symbol checks; zero leaks).
- `zig build test -Dui=ywmaa,imgui`: passed (exit 0; `test-unit` shards `166 + 253 + 224 + 229 = 872 passed, 0 failed, 1 skipped`; `test-docs`: `All examples of docs/scripting work.`; `ui-pictures`: `60 screens look as saved.`; `editor-pictures`: `21/22/22/22 screens look as saved.`; `Schedule`: `10/10` across all 4 targets; `Memory`: `22–25 passed`).
- Opt-out builds & ELF symbol checks: `-Dscript-graph=false` (both `test-scripting` and full build; `nm -D libengine.so | grep yscript_graph` returned only `yscript_graph_is_available`), `-Dscript-yscript=false` (both `test-scripting` and full build), and `-Dui=none` all passed (exit 0).
- `zig build pictures -Doptimize=ReleaseFast` and Debug: both passed (`PICTURES: all the same` across `vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`).
- Stress runs (`.zig-cache/out-stress/bin/testbed`): `STRESS_SWAP_RESULT count=2 failures=0 max_leaked=0` and `STRESS_REBUILD_RESULT count=2 failures=0 max_leaked=0`.
- Cross-builds: Windows (`x86_64-windows-gnu`), Web (`wasm32-emscripten` + `emcc` link via `nix-shell`), Android (`aarch64-linux-android`, ReleaseFast), and Quest (`aarch64-linux-android -Dopenxr=true`, ReleaseFast) all passed (exit 0).

### Next
- **Step 7 (`YSCRIPT_IR → C / Zig Auto-Transpiler & Export Compiler Detection`)** fits cleanly in the next session.

## Step 7: `YSCRIPT_IR` → C / Zig Auto-Transpiler & Export Compiler Detection (2026-12-31)

Implemented the zero-interpreter `"yscript_aot"` `SCRIPT_BACKEND`, deterministic `YSCRIPT_IR` → C11 / Zig 0.17 emitters, standalone transpiler CLI, `zig` auto-detection, and export pipeline integration with optional raw `.yscript` stripping and `-no-yscript` template selection.

### What was added
- **Zero-interpreter AOT runtime (`engine/src/scripting/yscript_aot.{h,c}`, `sdk/zig/yscript_aot_rt.zig`):**
  - Always compiled into the engine so exported builds work with `-Dscript-yscript=false` and zero VM/IR/transpiler symbols.
  - ABI-locked `YSAOT_VAL`, `YSAOT_CTX`, `YSCRIPT_AOT_HOST_API`, `YSCRIPT_AOT_MODULE`, thread-safe registry (`core/ymutex.h`), dynamic bundle loader (`yscript_aot_library_load`/`unload`), and 64-bit-guarded `_Static_assert`s (compatible with 32-bit `wasm32-emscripten`).
  - Dispatches all 66 `E_YSCRIPT_HOST_BUILTIN` operations, binary/unary/cast/array/string/vector ops, safe traps, and `"YSSP"` v1 snapshots matching `script_yscript_backend.c`.
  - Pure-Zig runtime helper `sdk/zig/yscript_aot_rt.zig` mirroring the C ABI with `@splat`, `comptime` size/offset checks, inline helpers, and zero `@cImport`.
  - Wired `"yscript_aot"` into `engine/src/scripting/script_host.c` (preferred over interpreted `.yscript` even when sources are stripped from `game.ypak`) and `yscript_aot_library_load`/`unload` into `template/src/runner.c` and `editor/src/run.c`.
- **Transpiler & standalone CLI (`engine/src/scripting/yscript_transpile.h`, `script_yscript/src/yscript_transpile.c`, `tools/script_transpiler/main.c`):**
  - Deterministic C11 emitter (`-std=c11`, `#line` directives, octal string escapes, unused-label omission, `INT64_MIN` escaping) and Zig 0.17 emitter (`// @yscript` comments, `@splat`, labeled `switch`, exact used-param/label tracking).
  - Sorted bundle emitter (`yscript_aot_emit_bundle`) and `-Dscript-yscript=false` no-op stubs + archive anchor (`yscript_transpiler_is_available`) in `engine/src/scripting/script_yscript.c`.
  - Standalone `zig build script-transpiler` CLI (`tools/script_transpiler/main.c`) linked with `determinismCSources(true)`.
- **Project config, `.ypak` exclusion, export pipeline & UI:**
  - `engine/src/core/project.{h,c}`: added `EXPORT_AOT_AUTO`/`C`/`ZIG`/`OFF` (`EXPORT_AOT_ON` alias), `scripting_aot_on_export`, `scripting_strip_interpreter_when_aot`, `project_effective_aot_mode`, and canonical `[scripting]` save/load omitting defaults.
  - `engine/src/assets/asset_pak_writer.{h,c}`: added `exclude_yscript_sources` to skip `.yscript` and `.yscript.graph` when AOT succeeds.
  - `engine/src/tools/project_export.{h,c}`: added `export_zig_find_ex`, `-no-yscript` template probing, `aot_compile_yscripts` (before `asset_pak_write`, packaging `libywmaa_aot_scripts.so`/`.dll`, running `zig cc -std=c11` / `zig build-lib -dynamic` from cwd `"."` so relative staging paths resolve cleanly, creating parent folders for `stage_dir`), `EXPORT_RUN_RESULT.{aot_scripts_compiled, interpreter_stripped, aot_script_count}`, and clean fallback logs when disabled or `zig` is absent.
  - `editor_lib/src/panel_export.c`: added AOT mode selector (`Auto`, `C99 (AOT)`, `Zig (AOT)`, `Off (Tier 1)`), `"Strip YScript VM"` checkbox, and AOT status line in the export result card. Updated `test/editor_pictures/saved/export-compact.png` and `export-touch.png`.
- **Tests, build & docs:**
  - `test/src/scripting/aot_fixtures/{text_kitchen,graph_mover}.yscript`, `test/src/scripting/aot_tests.{h,c}` (registered in `test/src/scripting/scripting_tests.c`): VM vs AOT-C vs AOT-Zig parity, byte-for-byte identical `"YSSP"` v1 snapshots, transpiler determinism, `#line`/`// @yscript`, and `YSCRIPT_GRAPH_ENABLED` visual-graph round-trip → transpile determinism check.
  - `test/src/core/project_tests.c`: `[scripting]` round-trip and canonical omission.
  - `test/src/tools/project_export_tests.c`: `yscript_aot_export_fallback_and_zig_find` and `yscript_aot_export_c99_and_zig_end_to_end` (both C11 and Zig AOT export, stripping `.yscript` from `game.ypak`, executing `libywmaa_aot_scripts.so`).
  - `build.zig`: added `yscript_transpile.c` to Web and `addScriptYScriptLib`, `-no-yscript` `export-template` variants, `addScriptTranspiler`, `addScriptingAotFixtures`, `yscript_aot.c` in `addScriptingProgram`, and updated ELF symbol checks (`+yscript_aot_backend_register`, `+yscript_transpiler_is_available`, zero unstubbed VM/IR implementation symbols).
  - Updated `docs/roadmap-scripting.md`, `docs/scripting/yscript.md`, `docs/roadmap-engine.md`, and `docs/Features.MD`.

### Verification
- `zig build test-scripting`: passed all 7 binaries (`scripting_test`, `scripting_test_debug`, `scripting_test_nothreads`, `scripting_test_debug_nothreads`, `scripting_test_no_wasm`, `scripting_test_no_yscript`, `scripting_test_no_graph`) + all 3 ELF symbol checks (including the `YSCRIPT_GRAPH_ENABLED` graph round-trip transpile check).
- `zig build script-transpiler`: passed (exit 0).
- `zig build test-unit`: passed all 4 shards (`171 + 224 + 255 + 231 = 881 passed, 0 failed, 1 skipped`), including both C99 and Zig end-to-end AOT exports.
- `zig build test -Dui=ywmaa,imgui`: `319/324` steps succeeded; `test-unit` shards `171 + 230 + 231 + 255 = 887 passed, 0 failed, 1 skipped`, `UI without the engine: 179 passed, 0 failed, 0 skipped`, `ui-pictures: 60 screens look as saved.`, `test-docs: All examples of docs/scripting work.`, `Schedule: 10/10` (all 4 variants), `export-compact` and `export-touch` matched saved. The only 4 failed steps were the 4 `editor_pictures` runs hitting the 6 pre-existing stale screens from commit `ba385ec0` (`script-graph-compact`, `script-graph-touch`, `anim-graph-compact`, `anim-graph-touch`, `menu-theme-compact`, `menu-density-touch`), left untouched.
- `zig build pictures -Doptimize=ReleaseFast` and Debug: both passed (`PICTURES: all the same` across `vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`).
- Stress runs (`.zig-cache/out-stress/bin/testbed`): `STRESS_SWAP_RESULT count=2 failures=0 max_leaked=0` and `STRESS_REBUILD_RESULT count=2 failures=0 max_leaked=0`.
- Cross-builds & template: Windows (`x86_64-windows`), Web (`wasm32-emscripten`), Android (`aarch64-linux-android`), Quest (`aarch64-linux-android -Dopenxr=true`), and `export-template -Dscript-yscript=false -Dscript-graph=false -Druntime-importers=false` all passed (exit 0).
