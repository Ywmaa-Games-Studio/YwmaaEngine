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
  - **Renderer Editor Primitives** ([roadmap-renderer.md](roadmap-renderer.md)): Async Picking (done: `render_view_pick_viewport_set` for a world shown in a part of the window), cameras that draw into textures (done: `renderer/camera_texture.h`), and debug lines (done: `renderer/debug_lines.h`).

## What's already in place

- **Projects and the editor's window** ([editor-history.md](editor-history.md)): `project.yproj` (`core/project.h`), the program `ywmaa` (`zig build editor`), a menu bar, docked panes with a saved layout, a console, the thread profiler (`EDITOR_PANE_PROFILER`), and the same inside the testbed with `-Deditor=true` (**F7**). To add a pane: a number in `E_EDITOR_PANE` (`editor_internal.h`), its title, and its function in `pane_build` (`editor.c`).
- **Scene Tree, Reflected Property Inspector, & Undo/Redo** ([editor-history.md](editor-history.md)): standalone headless opening of `entry_scene` (with empty fallback), embedded attachment to the testbed's live `SCENE_TREE`, Scene Tree (`panel_scene_tree.{h,c}`: presets, search, expand/collapse, visibility toggle, drag-and-drop reparenting, inline rename, multi-select), Inspector (`panel_inspector.{h,c}`: all `YPROPERTY_DESC` types, mixed values, reset-to-default, Add/Remove components, floating color picker), and shared `yundo` / `scene_undo` (`Ctrl+Z` / `Ctrl+Shift+Z` / `Ctrl+Y`, dynamic `Edit` menu labels, Escape drag cancel).
- **3D viewport, picking, and gizmos** ([editor-history.md](editor-history.md#3d-viewport-picking-and-gizmos-2026-12-26)): the pane (`panel_viewport.{h,c}`) with a camera of its own, saved per project, and move, rotate and scale (`editor_gizmo.{h,c}`, with [keys as in Blender](editor-history.md#keys-as-in-blender-2026-12-27)), which also work in a game's own view. For previews of assets: a `CAMERA_TEXTURE` each. For the place under the pointer: `editor_view_*` in `editor_gizmo.h` and `render_view_pick_request`.
- **Saving, scenes in scenes, and `game_lib`** ([editor-history.md](editor-history.md#saving-scenes-in-scenes-and-the-games-library-2026-12-26)): `editor_scene_io.{h,c}` (everything that could lose changes goes through `editor_request`, which asks first), `editor_game_lib.{h,c}`, overrides in the Inspector. From the engine: `io/file_watch.h` and `platform/platform_process.h`.
- **Asset Browser and import settings** ([editor-history.md](editor-history.md#asset-browser-and-import-settings-2026-12-27)): the pane (`panel_asset_browser.{h,c}`), assets in the Inspector (`panel_asset_inspector.{h,c}`), and dragging into the scene (`editor_assets.{h,c}`, `editor_place.c` for the place that was hit). A slot for an asset in any panel: `editor_asset_slot_build`. From the engine: `assets/asset_files.h` moves, renames and deletes, `platform/platform_trash.h`.
- **Copying and previews** ([editor-history.md](editor-history.md#copying-showing-what-is-dragged-and-materials-of-parts-2026-12-27)): copy, cut, paste and duplicate (`editor_clipboard.{h,c}`), what is dragged is shown in the scene (`editor_preview.{h,c}`), and materials for single parts of a model (`editor_materials.{h,c}`).
- **Play, and the editor inside a game** ([editor-history.md](editor-history.md#play-and-the-editor-inside-a-game-2026-12-27)): `editor_play.{h,c}` starts, stops and listens to the game, `editor/src/run.{h,c}` is `ywmaa --run`, and `core/game_run.h` in the engine runs a scene with the project's code, also without a window. Plays scenes and `game_lib`; `.yscript`, visual scripts and `.wasm` join `game_run` when they exist ([roadmap-scripting.md](roadmap-scripting.md)).
- **`ywmaa_ui`:** `ui_dock.c` (tabs, splits, saved layouts), `ui_menu.c`, `ui_table.c`, `ui_vlist`/`ui_list`, drag-and-drop, number drag inputs, `ui_color_picker.c`, `ui_graph.c` (200-node shader graph mockup), `ui_text_edit.c` + clipboard/IME, `platform_file_drop.h`, Lucide icons, themes, RTL/i18n, `edit_started`/`edit_committed` undo hooks, **F8** UI Inspector, and **F9** Memory Overlay.
- **Prototype proof:** [game_editor_mockup.c](../testbed_lib/src/game_editor_mockup.c) already demonstrates the docked multi-pane editor layout inside `ywmaa_ui`.
- **Engine pieces:** hot-reloadable library loading (`testbed_lib` precedent), `RENDER_SCENE` opaque generational handles, GPU picking (`shader.builtin.worldpick`), and leak-free mid-game renderer rebuild/swap.

## Steps

Each step fits roughly one session. Steps 1 to 6 are done: [editor-history.md](editor-history.md). Next is the [documentation for scripting](#next-documentation-for-scripting-and-a-help-pane). Steps 7 to 9 come after v0.1.

### Before the next step
- **Check on the phone and the Quest 3S:** materials of single parts ([editor-history.md](editor-history.md#copying-showing-what-is-dragged-and-materials-of-parts-2026-12-27)) changed the renderer and were only built for them. Same picture and speed as commit `646c0d7`, in turns.

### Next: Documentation for Scripting, and a Help Pane
- **Scope:** Documentation for the project's own C or Zig library (`core/game_lib.h`, `core/game_run.h`), in a folder of its own, `docs/scripting/`, and readable in the editor, like Godot's help.
  - **Guide** in `docs/scripting/`: first steps, a first component, `start`/`update`/`stop`, systems on several cores, input, scenes, finding mistakes.
  - **Reference:** from the comments in the engine's headers, and the registered components and properties, also those of the project's library.
  - **Help pane:** search, opened with **F1**. A component in the Inspector links to its page.
- **Watch out:** One source for both places, so that they can't differ: the editor shows the files of `docs/scripting/`. YScript, visual scripts and WebAssembly don't exist yet: say so, and leave room for them ([roadmap-scripting.md](roadmap-scripting.md)).
- **To decide with the owner, after looking at Godot, Unity and Unreal:** how the reference is made from the headers, and how the pages get into the program `ywmaa`.
- **Done when:** Somebody new can write a component and its code with only the Help pane, F1 and the Inspector's links find the right page, and a test compiles and runs every example.

### 7. (Post-v0.1) Godot-Style Remote Inspector (Local Socket IPC)
- **Scope:** Lightweight localhost TCP/Unix-socket protocol between Editor and Play child process streaming the live `YWORLD` hierarchy, inspecting/tweaking reflected properties in real time, and displaying live `[PERF]` GPU/CPU times + Memory Overlay snapshots.
- **Files:** `engine/src/core/remote_inspector.{h,c}`, `editor_lib/src/panel_remote.{h,c}`.
- **Watch out:** Compiled out of Release game builds unless explicitly enabled; zero overhead when no editor is connected.
- **Done when:** Tweaking a light color or transform in the Editor updates the running child-process game live and displays real-time perf/memory data.

### 8. (Post-v0.1) Project Export UI, Pre-Compiled Export Templates & Standalone CLI
- **Scope:** Export dialog + standalone `ywmaa` CLI subcommands (`ywmaa run`, `ywmaa cook`, `ywmaa export`) supporting two seamless tiers stored per preset in `project.yproj`:
  - **Tier 1 — Zero-Compiler Default (pre-compiled Export Templates):** Calls the **in-process asset cooker & `.ypak` packer** directly inside `ywmaa`, verifies `LEVEL_MEMORY_MANIFEST` + Memory Roadmap Step 4 start-size profiles, pairs `game.ypak` with pre-compiled templates (`ywmaa-template-linux`, `-windows.exe`, `-web.zip`, `-android.apk`), injects prebuilt plugin `.so`/`.dll` on Desktop and Android (`lib/<abi>/`), patches `AndroidManifest.xml`/icon, and signs Android APKs using a built-in pure-C/Zig **APK v2 signer** — zero `zig`, zero JDK, zero Android SDK/NDK.
  - **Tier 2 — Optional Pro/Native `zig` Tier (when `zig` is in `PATH`, `.ywmaa/local.cfg`, or `.ywmaa/toolchain/`):** Runs `.yscript` → C99/Zig AOT (`aot_on_export = "auto"`), compiles `game_lib` / source plugins, and links custom static plugin sets (including stripped Web/iOS builds, `-Deditor=true`, and `-Druntime-importers=false`).
- **Files:** `editor_lib/src/panel_export.{h,c}`, `editor/src/main.zig`, `engine/src/tools/apk_sign.{h,c}`.
- **Done when:** One click (or `ywmaa export`) exports a standalone runnable Linux bundle and signed Android APK on a clean machine with no `zig`, JDK, or Android SDK installed — strictly from packed `.ypak` assets — and automatically unlocks AOT/static linking when `zig` is present.

### 9. (Post-v0.1) Multi-Window Pop-Out Panes & Native File Dialogs
- **Scope:** Wire `ui_dock` tear-off tabs onto [Several windows](roadmap-engine.md#several-windows) (Steps 1–5) so users can drag Scene/Inspector/Viewport panes to a second monitor, plus Open/Save/Folder dialogs for project creation: `platform_file_dialog_open` has them ([apps-history.md](apps-history.md)), and `ui_file_picker` is the same as a pane.
- **Done when:** Dragging a docked tab creates a live second OS window on Linux (Wayland/X11) and Windows without breaking input, focus, or rendering.

## Later / Backlog

- **Material & Shader Node Graph Editor** built on existing `ui_graph.c` (pairs with [Renderer Step 4](roadmap-renderer.md#4-materials-and-custom-shaders)).
- **Animation Timeline & Curve Editor** built on the mockup curve canvas for skeletal clips and keyframed entity properties.
- **More for the Asset Browser:** Play a sound, edit a `.y_material` in the Inspector, and warn when an asset is over a budget.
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
- **Play saves first** (owner, 2026-12-27): the open scene is saved without a question, as in Godot, so the game always shows what is in the files.
- **The game's code** (owner, 2026-12-27): `start`, `update` and `stop` in `GAME_LIB` for simple code, and a `PLUGIN_SCHEDULE` for systems on several cores. Both at once are fine.
- **Renderer and start memory of the project are for the game only** (owner, 2026-12-27): the editor keeps its own `--renderer`.
