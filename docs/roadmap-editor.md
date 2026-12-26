# Editor Roadmap

A **Godot-philosophy editor** where the Editor itself is an engine application (`editor_lib`) built with YwmaaEngine's own UI (`ywmaa_ui`), renderer (`RENDER_SCENE`), scenes (`YWORLD`), and asset pipeline — dogfooding every subsystem directly.

**After each finished step:** update this file (remove the finished step, record results in `docs/editor-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Standalone Editor (default: single downloadable `ywmaa` binary wrapping `editor_lib`, built on `ywmaa_ui`)
  ├── Opens project.yproj (assets/, optional src/, gitignored .ywmaa/) — zero compiler or SDK required
  ├── Ships with YScript + Visual Scripting + WAMR on by default (game_lib optional)
  ├── Embeds cooker, .ypak packer & pure-C/Zig APK v2 signer in-process (`ywmaa cook`, `ywmaa export`)
  ├── Loads optional hot-reloadable game_lib (.so/.dll) & prebuilt plugins (bin/<target>/)
  ├── Panels (ui_dock): Scene Tree · 3D Viewport · Inspector · Asset Browser · Console · Tools
  ├── Shared engine/core Undo/Redo (yundo.h) + idle rendering (engine_idle_rendering_set)
  ├── Play (default, Godot model): spawns `ywmaa --run project.yproj --scene <id>` (crash-isolated child)
  │     └── Post-v0.1 Remote Inspector: local socket IPC (live hierarchy, properties, perf/memory)
  └── Export (two tiers):
        ├── Tier 1 (Zero-Compiler Default): pre-compiled Export Templates (linux, windows.exe, web.zip, android.apk)
        └── Tier 2 (Optional Pro/Native `zig`): system `zig` or `.ywmaa/toolchain/` for game_lib, AOT & static linking

Optional Embedded Mode (`-Deditor=true` on game exports)
  └── Compiles editor_lib into the game executable as a toggleable overlay/mode
      (useful for dev builds, in-game level builders, or even release builds if desired)
```

## Project Layout (`project.yproj`)

```text
my_game/
  project.yproj       # committed: entry scene ASSET_ID, memory/renderer/window/export settings
  assets/             # committed: source files + declarative .import + native .y_scene/.y_material
  src/                # committed: C/Zig game_lib source
  .ywmaa/             # gitignored
    cache/            # cooked blobs, content/settings hashes, registry index, thumbnails, Blender versions
    local.cfg         # local Blender path, editor prefs, last open scene, viewport camera state
```

Example `project.yproj` (unified `ytext` format):

```ini
!version = 1
id = "4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c"
name = "MyGame"

[ext_resource]
1 = { id = "9b2a4c10-7e31-4f8a-9c12-3d4e5f607182", path = "res://scenes/main.y_scene" }

[app]
entry_scene = @ext(1)
renderer = "VULKAN"

[memory]
initial_size_mib = 64

[plugins]
game_lib = "my_game_lib"  # optional; omit for zero-compiler YScript/Visual/WASM projects

[export.android]
keep_original_images = true  # false: only compressed textures, a smaller app that needs a GPU with ASTC
```

## Constraints & Prerequisites

- **Built exclusively on `ywmaa_ui`:** No Dear ImGui duplication — every editor widget (docking, trees, tables, menus, curve editor, node graph, color picker) strengthens `ywmaa_ui` directly.
- **Idle-friendly:** `engine_idle_rendering_set(true)` by default so an idle editor consumes near-zero CPU/GPU.
- **Zero-compiler first-class (Godot-style download & run):** The standalone `ywmaa` binary doubles as Editor, Play Runner (`--run`), cooker (`cook`), and exporter (`export`) with an in-process `.ypak` packer, pure-C/Zig APK v2 signer, and pre-compiled Export Templates — zero `zig`, JDK, NDK, or Android SDK required for end users. System `zig` (or `.ywmaa/toolchain/`) is an optional upgrade for C/Zig `game_lib`, `.yscript` AOT, and custom static plugin linking.
- **Crash-isolated Play by default:** Child-process Play ensures a segfault or assert in game code never loses unsaved scene edits.
- **Prerequisites from sibling roadmaps:**
  - **Assets Steps 1–3** ([roadmap-assets.md](roadmap-assets.md)): VFS, `ASSET_ID`, `yname`, `ytext`, `.import`, `asset_registry`, `ASSET_DOC` cooker & memory footprints.
  - **Scenes** ([roadmap-scenes.md](roadmap-scenes.md), done): `YWORLD`, Archetype ECS, `Hierarchy`, `YPROPERTY_DESC`, `.y_scene`, and shared `yundo`.
  - **Renderer Editor Primitives** ([roadmap-renderer.md](roadmap-renderer.md)): Async Picking (done: `render_view_pick_viewport_set` for a world shown in a part of the window), Camera-to-Texture offscreen viewport, and debug lines (done: `renderer/debug_lines.h`).

## What's already in place

- **`ywmaa_ui`:** `ui_dock.c` (tabs, splits, saved layouts), `ui_menu.c`, `ui_table.c`, `ui_vlist`/`ui_list`, drag-and-drop, number drag inputs, `ui_color_picker.c`, `ui_graph.c` (200-node shader graph mockup), `ui_text_edit.c` + clipboard/IME, `platform_file_drop.h`, Lucide icons, themes, RTL/i18n, `edit_started`/`edit_committed` undo hooks, **F8** UI Inspector, and **F9** Memory Overlay.
- **Prototype proof:** [game_editor_mockup.c](../testbed_lib/src/game_editor_mockup.c) already demonstrates the docked multi-pane editor layout inside `ywmaa_ui`.
- **Engine pieces:** hot-reloadable library loading (`testbed_lib` precedent), `RENDER_SCENE` opaque generational handles, GPU picking (`shader.builtin.worldpick`), and leak-free mid-game renderer rebuild/swap.

## Steps

Each step fits roughly one session.

### 1. Project Manifest (`project.yproj`) & `editor_lib` Dock Shell
- **Scope:** Add `project.yproj` load/save (via `ytext`), a standalone `editor` executable target loading `editor_lib`, and the optional `-Deditor=true` build flag hooking `editor_lib` into game builds as a toggleable mode. Build the main menu bar, toolbar, `ui_dock` saved layout (persisted in gitignored `.ywmaa/local.cfg`), Console/Log dock, and idle rendering loop. Wire existing **F8** UI Inspector and **F9** Memory Overlay into the Tools menu.
- **Files:** `editor/` (`main.zig`), `editor_lib/src/{editor_app,editor_project,editor_dock}.{h,c}`, `build.zig`.
- **Watch out:** Keep editor prefs, last open scene, and viewport camera strictly in `.ywmaa/local.cfg` (never in tracked `project.yproj`).
- **Done when:** `zig build editor` opens a `project.yproj`, saves/restores its dock layout across restarts, toggles idle rendering cleanly, and `zig build -Deditor=true` embeds the editor shell inside the testbed.

### 2. Scene Tree, Reflected Property Inspector, & Undo/Redo
- **Scope:** Build the Scene Tree panel displaying `YWORLD`'s `Hierarchy` (expand/collapse, search filter, visibility eye toggle, drag-and-drop reparenting, right-click context menu with `Empty`/`Mesh`/`Directional Light`/`Point Light`/`Camera` presets). Build the Inspector panel auto-generated from `YPROPERTY_DESC` tables (covering all scalar/vector/color/enum/flags/`ASSET_ID`/`ENTITY_HANDLE` fields) wired to `ui_core`'s `edit_started`/`edit_committed` hooks and shared `yundo` (`Ctrl+Z` / `Ctrl+Shift+Z`).
- **Files:** `editor_lib/src/{panel_scene_tree,panel_inspector}.{h,c}`.
- **From the scenes roadmap:** a component's table is `yworld_component_desc(world, id)->properties` (`core/yreflect.h`), with labels, tooltips, limits and the type of an asset. Ask for it again after a reload. Write with `yworld_property_set` and reset with `yworld_property_reset`: the scene tree notices. For a part of a struct or list, copy the whole field, change it and write that. Types without a table aren't for the Inspector.
- **Undo is done in the engine** ([scene_undo.h](../engine/src/scene/scene_undo.h), [yundo.h](../engine/src/core/yundo.h)):
  - One `YUNDO` per open scene, and one `SCENE_UNDO` for its tree. Change everything with `scene_undo_*` instead of `yworld_*` and `scene_tree_*`.
  - `edit_started` begins a group, `edit_committed` ends it, and Escape cancels it. For many selected entities, call the function for each of them in one group.
  - After each undo and redo, get the selection's handles again with `scene_undo_entity_now`.
  - A text field has its own undo while it is typed in. Its new value becomes one step when it is committed.
  - Presets: make the entity, put it in its place, then `scene_undo_spawned`.
  - `yundo_undo_label` is for "Undo ..." in the menu.
- **Watch out:** Multi-select RTS-style editing should show mixed-value states and group edits into one `yundo` transaction; reset-to-default button clears field deltas cleanly.
- **Done when:** Users can spawn presets, reparent, rename, edit any reflected property, undo/redo every action, and confirm zero steady-state allocations when idle.

### 3. 3D Viewport, Camera Controls, Viewport Picking, & Transform Gizmos
- **Scope:** Embed the resizable offscreen camera texture (`UI_ROLE_VIEWPORT`) with fly/orbit/pan/focus (`F`) controls, viewport-local **async picking** (click to select entities, Shift-click multi-select), infinite floor grid, selection bounds/outline, light/camera debug icons, and interactive **Move / Rotate / Scale gizmos** (local/world space toggle, snap grid, undoable drag transactions).
- **Files:** `editor_lib/src/{panel_viewport,editor_gizmo}.{h,c}`.
- **Undo of gizmos:** begin a group when the drag starts. Set `position`, `rotation` and `scale` with `scene_undo_property_set`, or call `scene_undo_watch` for each entity once and write to the components. Use `yundo_group_begin_joined` for the arrow keys.
- **Watch out:** Consume pointer/keyboard inside the viewport only when hovered/active so gizmo drags never leak to UI shortcuts, and resize the offscreen target smoothly without GPU stalls or leaks.
- **Done when:** Clicking and dragging gizmos in the docked viewport moves/rotates/scales entities smoothly with zero GPU wait stalls, undo/redo restores exact transforms, and Vulkan/WebGPU render identically.

### 4. Asset Browser & `.import` Inspector
- **Scope:** Build the Asset Browser panel reading `asset_registry` (folder tree + filterable grid/list, search, rename/move preserving `ASSET_ID`, duplicate-UUID warning/fix, "used by" dependency warning before delete). Clicking an asset shows its `.import` settings, `[sub_asset_overrides]`, and cook-time per-target `ASSET_MEMORY_FOOTPRINT` (CPU + PC BC7 / Quest ASTC VRAM) in the Inspector with a **Reimport** button. Support dragging `ASSET_ID` payloads into the Scene Tree, Viewport (spawn prefab/model at hit point), and Inspector slots.
- **Files:** `editor_lib/src/{panel_asset_browser,editor_asset_inspector}.{h,c}`.
- **Watch out:** Respect `.yignore` folders; keep `.import` writes canonical (zero diff on no-op save).
- **Done when:** Users can browse, rename, reimport, inspect footprints, and drag-and-drop a `.glb`/`.y_scene`/`.y_material` into the live scene without breaking references.

### 5. Prefab Editing, Scene Save/Load & `game_lib` Hot-Reload
- **Scope:** Add Open/Save/Save As `.y_scene` (with dirty `*` tab indicator and unsaved-changes prompt), an editing mode for inherited scenes (highlight overridden fields + one-click revert-to-base), and live loading/hot-reloading of the project's `game_lib` (`.so`/`.dll`) so custom `YPROPERTY_DESC` components appear in the Inspector and survive reloads via a `ytext` snapshot of the open scene.
- **Files:** `editor_lib/src/{editor_scene_io,editor_game_lib}.{h,c}`, updates to `panel_inspector.c`.
- **From the scenes roadmap:** the world has its own copies of the tables, and registering the types again after the reload converts the components by field, so the `ytext` snapshot is only needed for types with a `drop`.
- **Inherited scenes are done in the engine** ([scene_inherit.h](../engine/src/scene/scene_inherit.h)): which fields are different, and reverting a field, a component or everything. All need the first entity of the open scene. Copies in open scenes don't follow a file that changed: call `scene_file_forget` and load the scene again.
- **Unsaved changes and undo:** the `*` in the tab is `!yundo_is_saved`. Call `yundo_saved_set` after saving. Reverting that can be undone is `scene_undo_property_revert`, `_component_revert` and `_instance_revert`. The journal stays after a reload of `game_lib`: older values are converted.
- **Watch out:** Until its types are registered again, a world still has the old library's functions (`init`, `drop`, `changed`). Types that the new library doesn't have anymore need a way to go.
- **Done when:** Recompiling `game_lib` with a new reflected field refreshes the open Inspector live while preserving entity values, and `.y_scene` overrides propagate correctly from base assets.

### 6. Play Mode (Child Process) & Embedded `-Deditor=true` Mode
- **Scope:** Add **Play** (entry scene), **Play Current Scene**, and **Stop** toolbar buttons launching the **`ywmaa` binary itself** in runtime mode (`ywmaa --run <project.yproj> --scene <id>`) as a crash-isolated child process — running purely on `.yscript`/Visual Graph/`.wasm`/prebuilt plugins with zero compilation, and loading `game_lib` if configured. Pipe stdout/stderr/errors into the Editor Console dock and terminate cleanly on Stop. Verify toggling the embedded editor on/off inside a `-Deditor=true` game export (switching between live gameplay world and editor UI without losing state).
- **Files:** `editor_lib/src/editor_play.{h,c}`, `editor/main.zig` (`--run` mode), platform process-spawn helpers in `engine/src/platform/`.
- **Watch out:** A crash in the Play child process must report exit code/crash log in the Console without crashing or dirtying the Editor.
- **Done when:** Both Play modes work on Linux (and child-process launch builds on Windows) on a zero-compiler `.yscript` project with no `game_lib`, and killing the child process leaves the Editor healthy.

### 7. (Post-v0.1) Godot-Style Remote Inspector (Local Socket IPC)
- **Scope:** Lightweight localhost TCP/Unix-socket protocol between Editor and Play child process streaming the live `YWORLD` hierarchy, inspecting/tweaking reflected properties in real time, and displaying live `[PERF]` GPU/CPU times + Memory Overlay snapshots.
- **Files:** `engine/src/core/remote_inspector.{h,c}`, `editor_lib/src/panel_remote.{h,c}`.
- **Watch out:** Compiled out of Release game builds unless explicitly enabled; zero overhead when no editor is connected.
- **Done when:** Tweaking a light color or transform in the Editor updates the running child-process game live and displays real-time perf/memory data.

### 8. (Post-v0.1) Project Export UI, Pre-Compiled Export Templates & Standalone CLI
- **Scope:** Export dialog + standalone `ywmaa` CLI subcommands (`ywmaa run`, `ywmaa cook`, `ywmaa export`) supporting two seamless tiers stored per preset in `project.yproj`:
  - **Tier 1 — Zero-Compiler Default (pre-compiled Export Templates):** Calls the **in-process asset cooker & `.ypak` packer** directly inside `ywmaa`, verifies `LEVEL_MEMORY_MANIFEST` + Memory Roadmap Step 4 start-size profiles, pairs `game.ypak` with pre-compiled templates (`ywmaa-template-linux`, `-windows.exe`, `-web.zip`, `-android.apk`), injects prebuilt plugin `.so`/`.dll` on Desktop and Android (`lib/<abi>/`), patches `AndroidManifest.xml`/icon, and signs Android APKs using a built-in pure-C/Zig **APK v2 signer** — zero `zig`, zero JDK, zero Android SDK/NDK.
  - **Tier 2 — Optional Pro/Native `zig` Tier (when `zig` is in `PATH`, `.ywmaa/local.cfg`, or `.ywmaa/toolchain/`):** Runs `.yscript` → C99/Zig AOT (`aot_on_export = "auto"`), compiles `game_lib` / source plugins, and links custom static plugin sets (including stripped Web/iOS builds, `-Deditor=true`, and `-Druntime-importers=false`).
- **Files:** `editor_lib/src/panel_export.{h,c}`, `editor/main.zig`, `engine/src/tools/apk_sign.{h,c}`.
- **Done when:** One click (or `ywmaa export`) exports a standalone runnable Linux bundle and signed Android APK on a clean machine with no `zig`, JDK, or Android SDK installed — strictly from packed `.ypak` assets — and automatically unlocks AOT/static linking when `zig` is present.

### 9. (Post-v0.1) Multi-Window Pop-Out Panes & Native File Dialogs
- **Scope:** Wire `ui_dock` tear-off tabs onto [Several windows](roadmap-engine.md#several-windows) (Steps 1–5) so users can drag Scene/Inspector/Viewport panes to a second monitor, plus Open/Save/Folder dialogs for project creation: `platform_file_dialog_open` has them ([apps-history.md](apps-history.md)), and `ui_file_picker` is the same as a pane.
- **Done when:** Dragging a docked tab creates a live second OS window on Linux (Wayland/X11) and Windows without breaking input, focus, or rendering.

## Later / Backlog

- **Material & Shader Node Graph Editor** built on existing `ui_graph.c` (pairs with [Renderer Step 4](roadmap-renderer.md#4-materials-and-custom-shaders)).
- **Animation Timeline & Curve Editor** built on the mockup curve canvas for skeletal clips and keyframed entity properties.
- **Asset Browser Thumbnail Renderer** caching previews into `.ywmaa/cache/thumbs/<uuid>.png`.
- **Unified Profiler Dock** plotting CPU, GPU pass timestamps (`VkQueryPool` / WebGPU), and per-tag memory over time.
- **Scripting Editor Integration** once a scripting backend (`YScript` / WASM / visual graph) lands in [roadmap-scenes.md](roadmap-scenes.md).
- **Plugin Manager Panel & `YEDITOR_TOOL_PLUGIN` seam:** browse, toggle, inspect deps/`YHEAP` memory, and hot-reload native source or prebuilt plugins ([roadmap-plugins.md](roadmap-plugins.md)).

## Decisions

- **Editor built exclusively on `ywmaa_ui`** (owner, 2026-12-25): true Godot-style dogfooding; no ImGui duplication in `editor_lib`.
- **Dual host mode** (owner, 2026-12-25): standalone `editor_lib` launching child-process Play by default (crash-isolated), **plus** optional `-Deditor=true` to embed the editor in game exports (dev or release).
- **Hot-reloadable `game_lib` inspection** (owner, 2026-12-25): Editor loads the project's `game_lib` (`.so`/`.dll`) to register custom `YPROPERTY_DESC` components in the Inspector.
- **`project.yproj` project structure** (owner, 2026-12-25): `project.yproj` + `assets/` + `src/` + gitignored `.ywmaa/{cache/,local.cfg}`.
- **Two-tier zero-compiler → Pro/Native distribution** (owner, 2026-12-25): downloadable single `ywmaa` binary doubles as Editor, Play Runner (`--run`), cooker (`cook`), and exporter (`export`) with an in-process `.ypak` packer, pure-C/Zig APK v2 signer, pre-compiled Export Templates, and YScript/Visual Scripting/WAMR on by default (`game_lib` optional) — zero compiler or SDK required. Optional `zig` (`PATH` or `.ywmaa/toolchain/`) upgrades to C/Zig `game_lib`, `.yscript` AOT, and custom static plugin linking.
- **Remote Inspector post-v0.1** (owner, 2026-12-25): local socket IPC between Editor and child-process Play ships after core Editor v0.1.
