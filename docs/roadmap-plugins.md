# Plugin System Roadmap

How YwmaaEngine discovers, versions, isolates, links (dynamic `.so`/`.dll` or static `.a`/builtin), schedules, **hot-reloads**, and packages **native engine plugins** (`plugin.yproj`) — powering both core swappable backends (renderers, UIs, physics, navigation, audio, scripting, AI compute, asset importers) and opt-in feature or third-party plugins ([terrain](roadmap-terrain.md), [water](roadmap-water.md), [destruction](roadmap-destruction.md), Editor tools) — while keeping a clean trust boundary with **sandboxed player mods** (`mod.yproj` in [roadmap-scripting.md](roadmap-scripting.md)).

**After each finished step:** update this file (remove the finished step, record results in `docs/plugins-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Discovery & Manifest Layer (no build.zig.zon required)
  ├── Search roots: engine plugins/ · project plugins/ · configured extra paths
  ├── Canonical ytext `plugin.yproj` (id, version, api_min/api_max, load_phase, mount, deps, targets)
  └── Ordered by `load_phase` (early → core → world → cooker → editor) + topological dep sort + cycle checks
        │
        ├── Source Plugin:   src/ compiled by build.zig (.so/.dll on Desktop, static builtin on Web/Mobile/Release)
        ├── Prebuilt Binary: bin/<target-triple>/*.so|.dll|.a + assets/ (or .ypak) — works with ZERO source code
        ├── Module split:    [runtime] (shipped) · [cooker] (editor + zig build assets) · [editor] (editor only)
        └── Built-in QA:     tests/ (auto-run by `zig build test-plugins`) · samples/.yignore (1-click Editor import)
        ▼
Plugin Manager & Runtime Host (engine/src/core/)
  ├── plugin_manager.{h,c} · plugin_loader.{h,c} · plugin_services.{h,c} · plugin_schedule.{h,c}
  ├── Additive C ABI:  YPLUGIN_DESC · append-only YENGINE_HOST_API · host_get_proc_address(name) · api_min/api_max
  ├── Tooling export:  `zig build plugin-api-dump` → JSON schema for Zig / Rust / C++ / WASM binding generators
  ├── Isolated YHEAP:  per-plugin arena/tag (visible in F9 Memory Overlay · zero-leak gate on unload/reload)
  ├── Auto VFS Mount:  `<mount>://` (read-only folder or .ypak archive)
  ├── Registries:      1-to-1 live-patched `plugin_services` (stable host-owned structs, stub swap on unload)
  │                    1-to-many `plugin_impl_add` / `plugin_impl_list` (auto-removed on unload/reload)
  ├── Frame Schedule:  declarative stages (INPUT → PRE_PHYSICS → PHYSICS → POST_PHYSICS → TRANSFORM →
  │                    PRE_RENDER → RENDER_EXTRACT) with optional `before`/`after` ordering tags
  └── Full Hot-Reload: shadow copy cache://plugins/<name>_<gen> · reverse-dep quiesce · job/GPU/audio fence drain ·
                       YPROPERTY_DESC + custom snapshot · host-pinned driver libs (RTLD_NODELETE) + RENDER_SCENE rebuild
        ▼
Standard Domain-Agnostic Engine Extension Seams
  RENDERER_PLUGIN · RENDER_WORLD_EXT · UI_PLUGIN · YWORLD + YPROPERTY_DESC · ASSET_IMPORTER/EXPORTER ·
  YPHYSICS_PLUGIN / 2D · YNAV_WORLD providers · SCRIPT_BACKEND · YAI_COMPUTE_PLUGIN · YEDITOR_TOOL_PLUGIN
        │
        └── Separate Trust Tier → Sandboxed Player Mods (`mod.yproj`, .ypak + WASM, capability-gated)
```

## Constraints

- **Zero plugin-specific code in `engine/`:** Optional plugins (`terrain`, `water`, `destruction`, `usd`, third-party) compile strictly against the public C Plugin SDK (`engine/src/plugins/yplugin_sdk.h`) and never `#include` internal engine headers.
- **Source optional (prebuilt binaries first-class):** A self-contained plugin folder containing only `plugin.yproj`, `bin/<target-triple>/`, and `assets/` (or `.ypak`) loads in the Editor, runs on Desktop, and links statically (`.a`) into Web/Android/Quest/iOS/Release exports with zero source code present.
- **No `build.zig.zon` requirement:** Discovery, dependency ordering, and build integration are driven strictly by `plugin.yproj` + `project.yproj` + `build.zig` directory scanning — zero external Zig package-manager coupling.
- **Additive binary ABI longevity:** Combining append-only versioned `YENGINE_HOST_API` sub-tables with `host_get_proc_address(name)` and `api_min`/`api_max` ranges ensures prebuilt plugins keep running across minor engine updates without recompilation, while truly incompatible binaries fail cleanly with an actionable log line.
- **Full hot-reload safety & zero leaks:** Every plugin owns a named `YHEAP` verified on unload; reloading quiesces jobs, waits GPU/audio fences, patches live service tables in-place, snapshots state, and pins OS driver shared libraries so driver threads are never corrupted.
- **Zero steady-state per-frame heap allocations & scalable limits:** Raise `PLUGIN_MAX_COUNT` and `VFS_MOUNT_COUNT_MAX` from 16 to 64+ (or configurable) with fixed-pool / zero-alloc runtime dispatch.

## How it works now

| Part | What it does |
|---|---|
| [plugin_schedule.h](../engine/src/core/plugin_schedule.h) & [plugin_schedule.c](../engine/src/core/plugin_schedule.c) | **Standalone v1 complete** ([threading-history.md](threading-history.md)): 7 declarative frame stages (`STAGE_INPUT` → `STAGE_RENDER_EXTRACT`) with `COMPONENT_ID`/`yname` `reads[]`/`writes[]`, `before`/`after` ordering tags, `MAIN_THREAD_ONLY` / `EXCLUSIVE_WORLD` flags, `owner_tag` bulk removal, Kahn's topo sort + cycle detection + transitive reduction, zero-alloc dispatch over `job_system` v2, and deterministic `YWORLD` stage-barrier merging; ready for `plugin_manager` integration |
| [plugin_loader.h](../engine/src/core/plugin_loader.h) & [plugin_loader.c](../engine/src/core/plugin_loader.c) | 16-slot registry (`PLUGIN_MAX_COUNT 16`), `plugin_builtin_register`, dynamic `.so`/`.dll` `<name>_create` on desktop, compiled-in only on Web; no unload, hot-reload, manifests, or dependency graph |
| [vfs.h](../engine/src/io/vfs.h) | 16-mount cap (`VFS_MOUNT_COUNT_MAX 16`), `res://`, `engine://`, `cache://`, `user://`, manual plugin mounts |
| [ui_plugin.h](../engine/src/ui/ui_plugin.h) | Per-subsystem `UI_PLUGIN_API_VERSION` precedent (version 16) and host service vtable (`UI_HOST_API`) |
| `testbed_lib` hot-reload (`libtestbed_lib_loaded.so`) | Proven shadow-copy live shared-library reload on desktop |
| Renderer rebuild/swap (`--stress-rebuild`, `--stress-swap`) | Proven P1–P4 CPU-vs-GPU `RENDER_SCENE` teardown/rebuild without leaks |

## Core Design

### Two Trust Tiers: Native Engine Plugins vs. Sandboxed Player Mods

| | **Native Engine Plugins (`plugin.yproj`)** | **Sandboxed Player Mods (`mod.yproj`)** |
|---|---|---|
| **Audience** | Developers, first-party systems, trusted 3rd-party SDKs | End-user / community mods loaded after export |
| **Trust & ABI** | Trusted full-speed C/Zig ABI (`YPLUGIN_DESC` + `YENGINE_HOST_API` + `host_get_proc_address`) | Untrusted capability-gated WebAssembly (WAMR / browser WebAssembly) |
| **Linkage** | Dynamic `.so`/`.dll` (dev) or static builtin `.a` (Web/Mobile/Release) | `.wasm` + priority-stacked `.ypak` VFS overlays |
| **Distribution** | Self-contained folder (source, prebuilt `bin/<target>/`, or both) | Mod directory or `.ypak` archive ([roadmap-scripting.md](roadmap-scripting.md)) |
| **Hard Limits** | Per-plugin `YHEAP` leak tracking & `api_min`/`api_max` ABI gates | Per-mod `YHEAP` cap, instruction fuel budget, read-only VFS, permission gates |

### Self-Contained Plugin Folder Layout & `plugin.yproj` Manifest

```text
plugins/my_plugin/
  plugin.yproj          # committed canonical ytext manifest (required)
  src/                  # optional: C/Zig [runtime] source (omitted in prebuilt-only packages)
  cooker/               # optional: [cooker] source (editor + zig build assets; stripped from games)
  editor/               # optional: [editor] tool/panel source (stripped from games)
  assets/               # optional: source assets mounted read-only at <mount>://
  assets.ypak           # optional: pre-packed assets used when assets/ is absent
  tests/                # optional: auto-discovered and run by `zig build test-plugins`
  samples/              # optional: demo scenes gated by `.yignore`; 1-click import in Editor
    .yignore
  bin/                  # optional: prebuilt binaries (works even if src/ is absent!)
    x86_64-linux/       #   libmy_plugin.so, libmy_plugin_cooker.so, libmy_plugin_editor.so, libmy_plugin.a
    x86_64-windows/     #   my_plugin.dll, my_plugin_cooker.dll, my_plugin_editor.dll, my_plugin.lib
    aarch64-linux-android/
    wasm32-emscripten/
```

Example `plugin.yproj` (canonical `ytext` format):

```ini
!version = 1
id = "c4e7f910-2b3a-4d5e-8f6a-1b2c3d4e5f60"
name = "terrain"
version = "0.1.0"
api_min = 1                  # oldest host ABI this plugin supports
api_max = 1                  # newest tested host ABI (additive procs stay compatible)
load_phase = "world"         # early | core | world | cooker | editor
mount = "terrain"
targets = ["linux", "windows", "macos", "android", "quest", "web"]

[dependencies]
# required_plugin = ">=0.1.0"

[optional_dependencies]
physics = ">=0.1.0"
nav = ">=0.1.0"

[runtime]
entry = "terrain_create"
assets = "assets"            # or "assets.ypak"

[cooker]
entry = "terrain_cooker_create"
stripped_on_export = true    # loaded by editor_lib + `zig build assets`, omitted from games

[editor]
entry = "terrain_editor_create"
stripped_on_export = true

[prebuilt]
enabled = true               # auto-pick bin/<target-triple>/ when present or src/ missing
prefer_prebuilt = false      # true: skip compiling src/ even if present
```

### Additive Binary ABI (`YPLUGIN_DESC`, `YENGINE_HOST_API` & `host_get_proc_address`)

Every native plugin exports `yplugin_describe()` (or `<name>_create()` during migration), returning a `YPLUGIN_DESC` validated against the plugin's `api_min`/`api_max` range:

- **Lifecycle hooks:** `on_load`, `on_init`, `on_world_create`, `on_world_destroy`, `on_reload_save`, `on_reload_restore`, `on_dep_reloading`, `on_unload`.
- **Two-layer host ABI (Godot 4 style):**
  1. **Append-only `YENGINE_HOST_API` sub-tables** (fast direct calls for hot paths: logging, per-plugin `YHEAP`/`ALLOCATOR`, VFS, events, `job_system`, `YWORLD` registration + `YPROPERTY_DESC`, `plugin_services`, `plugin_impl`, and schedule registration).
  2. **`host_get_proc_address(const char* name)`** for discovering newer optional host functions at runtime without breaking prebuilt `.so`/`.dll`/`.a` binaries compiled against an older minor engine version.
- **Machine-readable API dump (`zig build plugin-api-dump`):** Emits a canonical JSON schema listing every `host_get_proc_address` proc, `YENGINE_HOST_API` sub-table, `YPLUGIN_DESC` layout, and built-in `YPROPERTY_DESC` component so Zig, Rust, C++, and WASM plugin authors can generate bindings with zero manual drift.

### Live-Patched Service Registry & 1-to-Many Implementation Lists (The Machinery Style)

Plugins cooperate with **zero direct link dependencies** through two host-owned registries in `engine/src/core/plugin_services.{h,c}`:

1. **1-to-1 Live-Patched Services (`plugin_service_register` / `plugin_service_get`):**
   - The host owns a **stable struct slot** per named service (`YTERRAIN_QUERY_API`, `YWATER_QUERY_API`, etc.).
   - Consumers cache `const YTERRAIN_QUERY_API*` once. When `terrain` hot-reloads, the host **patches the struct's function pointers in-place** during the quiesce window — consumers keep calling the exact same pointer with zero re-fetch boilerplate.
   - If a provider unloads without replacement, the host swaps in a safe **stub / no-op table** (never dangling pointers). Optional `service_added` / `service_removed` events remain available for consumers that need stateful re-init.
2. **1-to-Many Implementation Lists (`plugin_impl_add` / `plugin_impl_list`):**
   - One universal registry handles *"give me every implementation of interface X"* — unifying `RENDER_WORLD_EXT`, `ASSET_IMPORTER_PLUGIN` / `EXPORTER_PLUGIN`, `YEDITOR_TOOL_PLUGIN`, `ynav_geom_provider`, and custom plugin hooks.
   - Every entry tracks its owning plugin so **unload/reload automatically removes all of a plugin's implementations** in one call with zero dangling callbacks.

### Declarative Frame Schedule Stages & Ordering (Bevy Style)

Instead of a single opaque `on_update`, plugins register callbacks into explicit engine schedule stages with optional `before` / `after` tags:

| Stage | Runs | Examples |
|---|---|---|
| `STAGE_INPUT` | Action & pointer sampling | Input plugins, editor gizmos |
| `STAGE_PRE_PHYSICS` | Fixed-step prep | `water` buoyancy, `destruction` explosion fields |
| `STAGE_PHYSICS` | Rigid-body & collision step | `physics_jolt`, `physics_box2d` |
| `STAGE_POST_PHYSICS` | Contacts, triggers, sync | ECS transform sync, secondary shatter, audio impacts |
| `STAGE_TRANSFORM` | Hierarchy propagation | `SCENE_TREE` world transforms, skeletal animation |
| `STAGE_PRE_RENDER` | Frame logic & culling prep | `terrain` CDLOD select, `water` FFT/wake, foliage scatter |
| `STAGE_RENDER_EXTRACT` | Read-only GPU upload/draw | `RENDER_WORLD_EXT` extract into `RENDER_GRAPH` |

The scheduler resolves `before`/`after` constraints deterministically once on plugin load/reload (zero steady-state per-frame allocations) and flags cyclic ordering errors immediately. To stay aligned with [roadmap-threading.md](roadmap-threading.md), stages expand with Bevy-style `reads[]`/`writes[]` access masks and `MAIN_THREAD_ONLY` flags for automatic parallel execution — plugins must avoid unsynchronized global mutable state, tag submitted jobs with `owner_tag` for reload quiesce, and never call OS window APIs off the Main Thread.

### Standard Engine Extension Seams (Complete Map)

| Category | Seam / Interface | Roadmap |
|---|---|---|
| Renderers | `RENDERER_PLUGIN` (`vulkan_renderer`, `webgpu_renderer`) | [roadmap-renderer.md](roadmap-renderer.md) |
| Custom World Passes | `RENDER_WORLD_EXT` via `plugin_impl` (shadows, HDR world, opaque copy, VR multiview, Hi-Z, pick) | [roadmap-terrain.md](roadmap-terrain.md), [roadmap-water.md](roadmap-water.md) |
| UI Backends | `UI_PLUGIN` (`ywmaa_ui`, `imgui_ui`) | [UISystem.md](UISystem.md) |
| ECS Components | `YWORLD` registration + `YPROPERTY_DESC` reflection | [roadmap-scenes.md](roadmap-scenes.md) |
| Asset Importers / Exporters | `ASSET_IMPORTER_PLUGIN` / `ASSET_EXPORTER_PLUGIN` (`[cooker]` split) | [roadmap-assets.md](roadmap-assets.md) |
| Physics (3D / 2D) | `YPHYSICS_PLUGIN` (Jolt) / `YPHYSICS2D_PLUGIN` (Box2D v3) + heightfield seam | [roadmap-physics.md](roadmap-physics.md) |
| Navigation | `YNAV_WORLD` + `ynav_geom_provider` (Recast, Grid A\*, Flow Fields) | [roadmap-navigation.md](roadmap-navigation.md) |
| Audio | `YAUDIO` device/FX backends | [roadmap-audio.md](roadmap-audio.md) |
| Scripting | `SCRIPT_BACKEND` (native `game_lib`, WAMR/WebAssembly, YScript, Visual Graph) | [roadmap-scripting.md](roadmap-scripting.md) |
| AI / ML Compute | `YAI_COMPUTE_PLUGIN` (WGSL, Vulkan `.spv` coop-matrix, optional CUDA/ROCm/Metal) | [roadmap-ai.md](roadmap-ai.md) |
| Editor Tools | `YEDITOR_TOOL_PLUGIN` via `plugin_impl` (tool modes, panels, Viewport overlays, `yundo`) | [roadmap-editor.md](roadmap-editor.md) |

### Editor Plugins: What Is Different

The editor's side is planned in [roadmap-editor.md](roadmap-editor.md) (step 11): a registry for panes, menus, Inspector rows and Viewport tools, first for a library in the project itself. The `[editor]` part of a plugin gets the same registry as `YEDITOR_TOOL_PLUGIN`, so there is only one way to extend the editor. Three things differ from other plugins, and the first is still to decide (owner):

- **The UI isn't in the lasting ABI.** `[editor]` parts call `ui_*` and use `UI_BOX` directly, but `yplugin_sdk.h` includes no internal headers. Suggested: they may include the headers of `ywmaa_ui` and are built for one version of the editor. `[runtime]` and `[cooker]` parts keep the lasting ABI.
- **They run in the editor's process,** unlike the game, so a crash would lose unsaved changes. Step 11 of the editor brings a recovery file and a start without the plugin that crashed.
- **They don't wait for steps 1 to 5 here.** The project's library is loaded by what `game_lib` uses now, and moves to `plugin_manager` when that exists.

### Full Hot-Reload for ALL Plugins (Including Hardware/Driver Plugins)

Every native plugin — feature/world plugins, `[cooker]` modules, `[editor]` tools, physics, navigation, audio, **and** renderers/UIs — supports live hot-reload during development via one deterministic 4-phase protocol:

1. **Shadow-copy loading:** Copy `<lib>.so`/`.dll` to `cache://plugins/<name>_<gen>.so|.dll` before loading so rebuilds never hit OS handle caching or Windows file locking.
2. **Reverse-dependency notification & quiesce:** Walk the dependency DAG in reverse order, emit `service_removed` / `on_dep_reloading` so stateful dependents drop references, drain `job_system` work belonging to the plugin, and wait on relevant GPU/audio fences.
3. **State snapshot, in-place patch & zero-leak gate:** Automatically snapshot reflected `YWORLD` component bytes via `YPROPERTY_DESC` plus optional `on_reload_save` blobs; remove all `plugin_impl` entries and schedule callbacks owned by the plugin; swap service slots to safe stubs; verify **zero unfreed blocks** in the plugin's `YHEAP`; unload old binary; load new binary; **patch service pointers in-place**; restore state; re-notify dependents.
4. **Driver-pinned reload for hardware plugins:** OS driver libraries (e.g., `libvulkan.so`, graphics drivers, audio backends) are pinned by the host (`RTLD_NODELETE` / host-owned library handles) so unloading a renderer or audio plugin binary never corrupts driver threads or TLS. Renderer hot-reload reuses the proven P1–P4 `RENDER_SCENE` teardown → swap `.so` → GPU rebuild path (`--stress-rebuild` / `--stress-swap`).

### Dual Linkage, `[runtime]`/`[cooker]`/`[editor]` Split & Export Packaging

Exports support two clean paths — **zero-compiler Export Templates** (no `zig`/NDK/JDK/linker needed) and **optional Pro/Native `zig` builds** (`PATH` or `.ywmaa/toolchain/`, zero `build.zig.zon`):

- **Desktop / Editor dev builds:** `[runtime]` loads as `.so`/`.dll` (picking prebuilt `bin/<target>/` directly when `src/` is absent or `prefer_prebuilt = true`); `[cooker]` loads in both `editor_lib` and in-process `ywmaa cook` / `zig build assets`; `[editor]` loads only in `editor_lib`.
- **Tier 1 — Zero-compiler Export Templates (no linker):**
  - **Desktop (Linux/Windows/macOS) & Android:** Pre-compiled Export Templates load prebuilt plugin `.so`/`.dll` files dynamically — Android APK export injects `lib/<abi>/lib<plugin>.so` + `assets.ypak` straight into the template APK and signs it with the built-in APK v2 signer (zero NDK/JDK/linker).
  - **Web & iOS:** Ship as official **Core** or **Full** pre-compiled templates (plus dynamic WASM modules for scripts/mods). Linking custom third-party native `.a` plugins statically on Web/iOS uses Tier 2 below.
- **Tier 2 — Pro/Native Export (`zig` present):** Compiles source plugins and links custom static `.a` plugin sets on Web, Android/Quest, iOS, and Release via an auto-generated `plugins_builtin_register_all()` table; packs each plugin's `assets/` into `.ypak` mounted at `<mount>://`; strips all **`[cooker]`**, **`[editor]`**, and **`.yignore`-gated `samples/`** automatically.

## Steps

Each step fits roughly one session.

### 1. `plugin.yproj` Manifest, `load_phase`, Discovery & Raised Limits
- **Scope:** Raise `PLUGIN_MAX_COUNT` and `VFS_MOUNT_COUNT_MAX` from 16 to 64+ (or configurable). Implement `ytext` `plugin.yproj` parsing (`api_min`/`api_max`, `load_phase` = `early|core|world|cooker|editor`, `[runtime]`/`[cooker]`/`[editor]`/`[prebuilt]` sections), directory discovery (`engine plugins/`, `project plugins/`, extra search paths — no `build.zig.zon`), phase + topological dependency sorting with cycle/target diagnostics, and automatic `<mount>://` VFS mounting (folder or `.ypak`).
- **Files:** `engine/src/core/plugin_manifest.{h,c}`, `engine/src/core/plugin_loader.{h,c}`, `engine/src/io/vfs.h`, tests in `test/src/core/`.
- **Watch out:** Keep `plugin_loader` usable before full engine systems start (the renderer loads before `memory_system` / `event_system` finish initializing).
- **Done when:** Unit tests discover mock plugins from multiple roots, sort by `load_phase` + dependencies, reject cycles/wrong targets cleanly, handle missing optional deps, and auto-mount `<mount>://`.

### 2. Additive C Plugin SDK (`yplugin_sdk.h`, `host_get_proc_address`) & Per-Plugin `YHEAP`
- **Scope:** Create the standalone public C Plugin SDK (`engine/src/plugins/yplugin_sdk.h`), `api_min`/`api_max` compatibility checks, `YPLUGIN_DESC` lifecycle hooks, append-only `YENGINE_HOST_API` sub-tables **plus** `host_get_proc_address(const char* name)`, `plugin_manager.{h,c}` lifecycle dispatcher, and dedicated per-plugin `YHEAP` arenas/tags wired into the **F9** Memory Overlay and unload leak verification.
- **Files:** `engine/src/plugins/yplugin_sdk.h`, `engine/src/core/plugin_manager.{h,c}`, tests in `test/src/core/`.
- **Watch out:** Zero internal engine `#include`s allowed inside `yplugin_sdk.h`; keep ABI layout checks strict across 64-bit, 32-bit, Windows, Linux, Android, and Web.
- **Done when:** A standalone sample C plugin compiled *only* against `yplugin_sdk.h` loads, queries both `YENGINE_HOST_API` and `host_get_proc_address`, allocates from its own `YHEAP`, registers a `YWORLD` component, rejects out-of-range `api_min`/`api_max` cleanly, and unloads with zero leaks under `YMEMORY_DEBUG=1`.

### 3. Live-Patched `plugin_services`, 1-to-Many `plugin_impl` & Schedule Wiring
- **Scope:** Implement `plugin_services.{h,c}` with **host-owned stable service structs patched in-place** on reload (plus stub/no-op fallback on unload and optional `service_added`/`service_removed` events) and the universal 1-to-many **`plugin_impl_add` / `plugin_impl_list`** registry (auto-removing owned entries on unload). `plugin_schedule.{h,c}` is already implemented as a standalone parallel DAG scheduler (Step 3 of [roadmap-threading.md](roadmap-threading.md), [threading-history.md](threading-history.md)) — wire it into `plugin_manager` / `YENGINE_HOST_API` (calling `plugin_schedule_remove_by_owner` on plugin unload/reload). Define public extension seam headers for `RENDER_WORLD_EXT`, `ASSET_IMPORTER_PLUGIN`/`EXPORTER`, and `YEDITOR_TOOL_PLUGIN` (the registry of [the editor's step 11](roadmap-editor.md), if it exists by then).
- **Files:** `engine/src/core/plugin_services.{h,c}`, `engine/src/renderer/render_world_ext.h`, `engine/src/plugins/yplugin_editor_ext.h`, wiring into `engine/src/core/plugin_manager.{h,c}` & `engine/src/plugins/yplugin_sdk.h`, tests.
- **Watch out:** Zero domain-specific types (`terrain`, `water`, `destruction`) inside `engine/` or `yplugin_sdk.h`; preserve the existing `plugin_schedule.{h,c}` API and tests when wiring it into `plugin_manager`.
- **Done when:** Producer/consumer mock plugins share a live-patched service pointer across reload/unload, register/auto-remove 1-to-many implementations, and register/auto-remove scheduled systems through `plugin_manager` in exact `stage` + `before`/`after` order.

### 4. Dual Linkage (`build.zig`), Export Templates, Prebuilt Binaries & `plugin-api-dump`
- **Scope:** Update `build.zig` to read `project.yproj` `[plugins]` (plus CLI overrides like `-Dterrain=true`): compile `[runtime]` as `.so`/`.dll` on Desktop/Editor and static builtins on Web/Android/Quest/iOS/Release (`plugins_builtin_register_all()`), load `[cooker]` in both `editor_lib` and `ywmaa cook` / `zig build assets`, strip `[cooker]`/`[editor]` and `.yignore`-gated `samples/` from game exports, support **zero-linker dynamic loading** of prebuilt `.so`/`.dll` plugins in Desktop & Android Export Templates (plus Core/Full official templates for Web/iOS), support prebuilt-only folders (`bin/<target>/` with zero `src/`), and add **`zig build plugin-api-dump`** (canonical JSON schema) plus **`zig build test-plugins`** (auto-running plugins' `tests/`).
- **Files:** `build.zig`, `tools/plugin_api_dump.zig`, sample source + prebuilt-only test plugins.
- **Watch out:** Handle Windows `.dll`/`.lib` naming, Android/Quest ABI triples (`aarch64-linux-android`), and graceful diagnostics when a prebuilt-only plugin lacks a binary for the requested target.
- **Done when:** One sample plugin builds dynamically on Linux/Windows, statically on Web/Android, runs from a **prebuilt-only** copy with `src/` deleted, `zig build plugin-api-dump` emits valid JSON, and `zig build test-plugins` executes plugin tests automatically.

### 5. Full Hot-Reload Engine (All Plugins, State Snapshots & Driver-Pinned Hardware Reload)
- **Scope:** Implement shadow-copy dynamic loading (`cache://plugins/<name>_<gen>.so|.dll`), reverse-dependency quiesce + `job_system`/GPU/audio fence drain, automatic `YPROPERTY_DESC` component snapshot + `on_reload_save`/`restore`, in-place service patching + `plugin_impl` auto-cleanup, per-plugin `YHEAP` zero-leak gate, and host-pinned OS driver libraries (`RTLD_NODELETE` / host handle) so **every** plugin category — including renderers, UIs, physics, audio, `[cooker]`, `[editor]`, and feature plugins — reloads safely live.
- **Files:** `engine/src/core/plugin_reload.{h,c}`, updates to `engine/src/platform/` dynamic library flags and `renderer_frontend.c`.
- **Watch out:** Test reloading a producer plugin while a consumer caches its live-patched service pointer, and verify failed reloads (bad compile, ABI mismatch, or `on_init` failure) roll back safely to the previous working version.
- **Done when:** Feature, UI, physics, cooker, and renderer plugins all hot-reload live preserving scene state, passing `--stress-rebuild` / `--stress-swap` and `YMEMORY_DEBUG=1` with zero crashes or leaks.

### 6. Migrate Built-In Plugins & Add `plugin-pack` (`ywmaa plugin-pack` / `zig build plugin-pack`)
- **Scope:** Add `plugin.yproj` manifests and `YPLUGIN_DESC` adapters to existing `vulkan_renderer`, `webgpu_renderer`, `ywmaa_ui`, `imgui_ui`, and `testbed_lib`/`game_lib` while preserving all existing CLI flags (`--renderer=`, `--ui=`) and tests. Add `plugin-pack` (available via both `ywmaa plugin-pack` for users and `zig build plugin-pack` for contributors) to package distributable self-contained prebuilt plugin folders (`plugin.yproj` + `bin/<target>/` + `assets.ypak` + optional `samples/`).
- **Files:** `vulkan_renderer/plugin.yproj`, `webgpu_renderer/plugin.yproj`, `ywmaa_ui/plugin.yproj`, `imgui_ui/plugin.yproj`, `build.zig`.
- **Watch out:** Maintain 100% compatibility with existing picture tests, UI tests, Android APKs, Quest OpenXR, and Web builds.
- **Done when:** All existing build/test/picture suites pass through the unified plugin system, and `zig build plugin-pack` produces a working prebuilt-only plugin folder that loads cleanly without source.

### 7. Editor Plugin Manager Panel, Sample Import & Multi-Plugin Integration Tests
- **Scope:** Build `editor_lib/src/panel_plugins.{h,c}` on `ywmaa_ui`: lists discovered plugins (engine vs. project), source vs. prebuilt badge, `api_min`/`api_max` compatibility status, `load_phase` & dependency graph view, per-plugin `YHEAP` memory readout, enable/disable checkboxes saving `project.yproj`, live **Reload** / **Reload All** buttons, optional file-watcher auto-reload, and one-click **"Import Sample"** for plugins shipping `samples/`. Add automated integration tests covering multi-plugin dep/phase graphs, prebuilt-only loading, live-patched service rebinding, and reload rollback.
- **Files:** `editor_lib/src/panel_plugins.{h,c}`, `test/src/core/plugin_tests.c`.
- **Done when:** Users can enable, disable, import samples, inspect memory/deps, and live-reload plugins directly from the Editor UI, and the full multi-plugin integration suite passes cleanly.

## Later / Backlog (Post-v1)

- **Signed binary plugin verification & trust prompt:** Optional signature checking before loading untrusted prebuilt `bin/<target>/` native plugins in the Editor.
- **Multi-language native SDK bindings:** Auto-generated idiomatic Zig, Rust, and C++ wrappers driven directly by `zig build plugin-api-dump`.
- **Remote plugin catalog / registry client:** Browse and install self-contained plugin folders from Git/HTTP registries inside the Editor (still without `build.zig.zon`).
- **Startup crash safe-mode:** For all kinds of plugins, as step 11 of the [editor](roadmap-editor.md) does for editor plugins: automatically detect a crash inside a plugin's `on_load`/`on_init` and relaunch the Editor with that plugin disabled.

## What other engines do

| Engine | Approach | Worth taking |
|---|---|---|
| **The Machinery (C)** | Pure C ABI + 1-to-1 live-patched `api_registry` + 1-to-many `implementations`, full hot-reload | **Live-patched service structs**, universal **1-to-many `plugin_impl` registry**, clean reload teardown |
| **Unreal Plugins (`.uplugin`)** | Self-contained folder (`Source/`, `Content/`, `Binaries/`), `Runtime` / `UncookedOnly` / `Editor` modules, loading phase | Self-contained source-or-prebuilt folder, **`[cooker]` split**, explicit **`load_phase`** |
| **Godot 4 (GDExtension)** | Versioned C ABI + `get_proc_address` + `--dump-extension-api` JSON schema | **`host_get_proc_address` + `api_min`/`api_max`** ABI longevity, **`zig build plugin-api-dump`** |
| **Unity (UPM + Native)** | Per-platform prebuilt libs, static link on Web/iOS, built-in `Tests/` & `Samples~/` | Dual dynamic/static linkage, **`tests/` (`test-plugins`)** & **`.yignore`-gated `samples/`** |
| **Bevy (`Plugin` trait)** | Declarative ECS schedule stages with `.before()` / `.after()` ordering | **Declarative frame schedule stages** with `before`/`after` tags |

## Decisions

- **Strict additive C ABI + dual dynamic/static linkage** (owner, 2026-12-25): `YPLUGIN_DESC` + append-only `YENGINE_HOST_API` + **`host_get_proc_address`** with **`api_min`/`api_max`** compatibility ranges; dynamic `.so`/`.dll` on Desktop/Editor, static compiled-in registration on Web, Android/Quest, iOS, and Release exports via `build.zig`.
- **Self-contained plugin folders without `build.zig.zon`, prebuilt binaries first-class** (owner, 2026-12-25): canonical `ytext` `plugin.yproj` manifest, **`[runtime]` / `[cooker]` / `[editor]`** split, explicit **`load_phase`**, built-in **`tests/`** (`zig build test-plugins`) and **`.yignore`-gated `samples/`** (1-click Editor import); folders with prebuilt `bin/<target>/` binaries and assets work even with zero source code present.
- **Full hot-reload for ALL plugins in v1** (owner, 2026-12-25): shadow-copy loading, reverse-dependency quiesce, **live-patched 1-to-1 `plugin_services`** + **1-to-many `plugin_impl` auto-cleanup**, `YPROPERTY_DESC`/custom state snapshots, per-plugin `YHEAP` leak checks, and host-pinned driver libraries (`RTLD_NODELETE`).
- **Declarative scheduling & binding generation** (owner, 2026-12-25): Bevy-style frame schedule stages (`STAGE_INPUT` → `STAGE_RENDER_EXTRACT`) with `before`/`after` ordering tags, plus Godot-style **`zig build plugin-api-dump`** JSON schema export.
- **Zero-compiler Export Template plugin delivery** (owner, 2026-12-25): Desktop & Android Export Templates load prebuilt plugin `.so`/`.dll` dynamically with zero linker (Android injects `lib/<abi>/lib<plugin>.so` into the template APK); Web & iOS offer official Core/Full templates, while custom native `.a` static linking uses optional `zig` (`PATH` or `.ywmaa/toolchain/`).
- **Two explicit trust tiers sharing one VFS + `ytext` manifest style** (owner, 2026-12-25): Native C/Zig Engine Plugins (`plugin.yproj`, trusted C ABI) vs. Sandboxed Player Mods (`mod.yproj`, capability-gated `.ypak` + WebAssembly from [roadmap-scripting.md](roadmap-scripting.md)).
