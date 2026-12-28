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

Single Panes in Other Programs (planned, steps 10 and 12)
  └── Scene Tree, Inspector, ... with EDIT_CONTEXT and a config each, without the rest of the editor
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
- **Help and the documentation of scripting** ([editor-history.md](editor-history.md#documentation-for-scripting-and-a-help-pane-2026-12-27)): the guide and the reference in [docs/scripting](scripting/README.md), shown by `panel_help.{h,c}` (**F1**), with the pages in `help_book.{h,c}`. New components get their page from `.description` and `.tooltip`; after changing one, or a comment in a header of the reference, run `zig build docs`.
- **`ywmaa_ui`:** `ui_dock.c` (tabs, splits, saved layouts), `ui_menu.c`, `ui_table.c`, `ui_vlist`/`ui_list`, drag-and-drop, number drag inputs, `ui_color_picker.c`, `ui_graph.c` (200-node shader graph mockup), `ui_text_edit.c` + clipboard/IME, `platform_file_drop.h`, Lucide icons, themes, RTL/i18n, `edit_started`/`edit_committed` undo hooks, **F8** UI Inspector, and **F9** Memory Overlay.
- **Compact and Touch, and themes** ([editor-history.md](editor-history.md#compact-and-touch-and-themes-2026-12-28)): `editor_theme.{h,c}` has the looks, the sizes (`editor_sizes()`) and the small parts that all panes share. A new pane takes every size from there and gets a screen in `test/editor_pictures/screens.c`, which also fails if something that is pressed is too low for a finger.
- **Prototype proof:** [game_editor_mockup.c](../testbed_lib/src/game_editor_mockup.c) already demonstrates the docked multi-pane editor layout inside `ywmaa_ui`.
- **Engine pieces:** hot-reloadable library loading (`testbed_lib` precedent), `RENDER_SCENE` opaque generational handles, GPU picking (`shader.builtin.worldpick`), and leak-free mid-game renderer rebuild/swap.

## Steps

Each step fits roughly one session. Steps 1 to 6, 14 (Compact and Touch) and the documentation for scripting are done: [editor-history.md](editor-history.md). Steps 7 to 9 come after v0.1. Steps 10 to 12 open the editor to other programs and to plugins, and don't need 7 to 9. Step 13 needs step 7. Steps 15 and 16 bring the whole editor to phones and tablets. Step 17 brings edits and new code into the running game, and is best done right after step 7. Step 18 goes back in time in a running game. What the whole engine needs first, such as animation, is in the [suggested order](roadmap-engine.md).

### 7. (Post-v0.1) Godot-Style Remote Inspector (Local Socket IPC)
- **Scope:** Lightweight localhost TCP/Unix-socket protocol between Editor and Play child process streaming the live `YWORLD` hierarchy, inspecting/tweaking reflected properties in real time, and displaying live `[PERF]` GPU/CPU times + Memory Overlay snapshots.
  - **Pause and Step:** the game stands still but goes on drawing and answering, and Step runs one frame or one step of the physics. Buttons next to Play, with keys.
  - **Keep this change:** a value changed while playing is gone after Stop, unless it is kept. Then it goes into the open scene as one step to undo, for one property, a component or all changes of an entity.
- **Files:** `engine/src/core/remote_inspector.{h,c}`, `editor_lib/src/panel_remote.{h,c}`.
- **Watch out:** Compiled out of Release game builds unless explicitly enabled; zero overhead when no editor is connected. Entities have other handles in the game than in the editor, so keeping a change needs something lasting to find the entity by; what the game spawned itself has no place in the scene and can't be kept. After a pause, the game must not catch up on the lost time.
- **Done when:** Tweaking a light color or transform in the Editor updates the running child-process game live and displays real-time perf/memory data. The game can be paused and stepped, and a kept change is in the scene after Stop and can be undone.

### 8. (Post-v0.1) Project Export UI, Pre-Compiled Export Templates & Standalone CLI
- **Scope:** Export dialog + standalone `ywmaa` CLI subcommands (`ywmaa run`, `ywmaa cook`, `ywmaa export`) supporting two seamless tiers stored per preset in `project.yproj`:
  - **Tier 1 — Zero-Compiler Default (pre-compiled Export Templates):** Calls the **in-process asset cooker & `.ypak` packer** directly inside `ywmaa`, verifies `LEVEL_MEMORY_MANIFEST` + Memory Roadmap Step 4 start-size profiles, pairs `game.ypak` with pre-compiled templates (`ywmaa-template-linux`, `-windows.exe`, `-web.zip`, `-android.apk`), injects prebuilt plugin `.so`/`.dll` on Desktop and Android (`lib/<abi>/`), patches `AndroidManifest.xml`/icon, and signs Android APKs using a built-in pure-C/Zig **APK v2 signer** — zero `zig`, zero JDK, zero Android SDK/NDK.
  - **Tier 2 — Optional Pro/Native `zig` Tier (when `zig` is in `PATH`, `.ywmaa/local.cfg`, or `.ywmaa/toolchain/`):** Runs `.yscript` → C99/Zig AOT (`aot_on_export = "auto"`), compiles `game_lib` / source plugins, and links custom static plugin sets (including stripped Web/iOS builds, `-Deditor=true`, and `-Druntime-importers=false`).
- **Files:** `editor_lib/src/panel_export.{h,c}`, `editor/src/main.zig`, `engine/src/tools/apk_sign.{h,c}`.
- **Done when:** One click (or `ywmaa export`) exports a standalone runnable Linux bundle and signed Android APK on a clean machine with no `zig`, JDK, or Android SDK installed — strictly from packed `.ypak` assets — and automatically unlocks AOT/static linking when `zig` is present.

### 9. (Post-v0.1) Multi-Window Pop-Out Panes & Native File Dialogs
- **Scope:** Wire `ui_dock` tear-off tabs onto [Several windows](roadmap-engine.md#several-windows) (Steps 1–5) so users can drag Scene/Inspector/Viewport panes to a second monitor, plus Open/Save/Folder dialogs for project creation: `platform_file_dialog_open` has them ([apps-history.md](apps-history.md)), and `ui_file_picker` is the same as a pane.
- **Done when:** Dragging a docked tab creates a live second OS window on Linux (Wayland/X11) and Windows without breaking input, focus, or rendering.

### 10. Panes for Other Programs
Independent of steps 7 to 9, and before step 11, so that plugins aren't built around the private `EDITOR` struct.
- **Now:** a game can have the whole editor (`-Deditor=true`) or nothing. Scene Tree and Inspector already run without the rest in `editor_scene_tests.c`, but only with an `EDITOR` that is filled in by hand from `editor_internal.h`. Docking, menus, tables, color picker, file picker and node graph are in `ywmaa_ui`, and undo and scene edits in the engine, so any program can use those.
- **Scope:**
  - `EDIT_CONTEXT` with what panes share: scene tree, root, selection, `YUNDO`, `SCENE_UNDO`, and a callback for requests such as "open this scene". Scene Tree and Inspector take it and their own state instead of `EDITOR*`. The editor uses them in the same way.
  - A config for each pane, where 0 means as in the editor. Inspector: which components and properties are shown, a function that draws a property in its own way, something above and below the components, and flags without Add, Remove and Help. Scene Tree: which entities are shown, which presets can be made, own menu items and buttons in a row, and only looking without changing.
  - Public headers for this, without `editor_internal.h`. At first only as source: a program is built together with this version of the engine.
- **Files:** `editor_lib/src/edit_context.{h,c}`, `panel_scene_tree.{h,c}`, `panel_inspector.{h,c}`, `editor.c`, a small level builder in the testbed.
- **Watch out:** two of the same pane at once need their own state and IDs. A hidden property can still be changed by undo. A program that takes only the Inspector shouldn't get the Asset Browser with it: look at its size. Web has no `editor_lib` library, its files are built into the engine.
- **Done when:** the testbed shows a Scene Tree with only lights and an Inspector with a button of its own, without `EDITOR` and with undo, and the editor looks and works as before.

### 11. Quick Editor Plugins (as Godot's `EditorPlugin`)
A project adds to its editor with one file and a build, and sees it without starting the editor again. Uses the loader of `game_lib`, so it doesn't have to wait for the whole [plugin system](roadmap-plugins.md); its `[editor]` part later calls the same functions (`YEDITOR_TOOL_PLUGIN`).
- **Scope:**
  - A registry instead of the fixed lists in `editor.c`: panes, menu items with shortcuts, buttons in the toolbar, drawing of a property or component in the Inspector, tools and lines in the Viewport, kinds of assets with what a double click does, and items in the menus of entities and assets. The editor's own panes are registered in the same way.
  - Everything is registered for an owner and goes away with it, when the plugin is switched off or loaded again.
  - What a plugin can ask and do: `EDIT_CONTEXT` from step 10, the project, opening files, messages, and events such as "the selection changed".
  - Switching plugins on and off for each project, "New Editor Plugin" that makes a working example, and a page in [docs/scripting](scripting/README.md).
  - **Protection from crashes:** unsaved changes are also written to `.ywmaa/recovery/` from time to time and offered at the next start. After a crash in a plugin's code, the editor starts without it and says so.
- **Files:** `editor_lib/src/editor_plugin.{h,c}`, `editor.c`, `editor_game_lib.c` (sharing its loading and building), `ywmaa_ui/src/ui/ui_dock.{h,c}`.
- **Watch out:**
  - Panes are numbers in saved layouts, and `UI_DOCK_CONFIG.titles` is an array by that number. Plugins need lasting names and a function for the title. The place of a pane whose plugin is missing is kept, and old layouts still open.
  - Kinds of undo steps from a plugin go with its code (`yundo_type_remove`). Plugins should prefer `scene_undo_*`, whose steps stay.
  - An idle editor stays idle: plugins ask for frames, they don't get one all the time.
- **Done when:** in a new project, an example with a pane, a menu item, an own Inspector row and a Viewport tool is made, changed and loaded again while the editor runs. After a crash on purpose, the unsaved changes can be brought back.
- **Decided** (owner, 2026-12-27):
  1. **A library of its own** next to `game_lib`, named in `project.yproj`, so that games never contain editor code.
  2. **Built for one version of the editor.** Editor plugins call `ui_*` and use `UI_BOX` directly, which the lasting interface of the plugin system doesn't have. Those built for another version are refused with a clear message.
  3. **C and Zig first.** Godot's plugins are quick because a script needs no compiler; here one needs Zig until YScript exists. The registry uses handles and simple values, so that YScript can use the same one later.

### 12. Asset Browser and Viewport for Other Programs
- **Scope:** the same as step 10 for the panes that are tied most to the editor. The Asset Browser gets a folder to stay in and the kinds it shows, without `PROJECT` and scenes; the Viewport gets its tools, keys and camera from a config, without `EDITOR`. Help too, if a program needs it.
- **Files:** `panel_asset_browser.{h,c}`, `editor_assets.{h,c}`, `panel_viewport.{h,c}`, `editor_gizmo.{h,c}`, `editor_preview.{h,c}`, `editor_place.c`.
- **Done when:** the level builder in the testbed picks a model from one folder, places it and moves it with a gizmo, without `EDITOR`.

### 13. (Post-v0.1) The Running Game in a Pane
Needs the connection of step 7. The game stays a program of its own, so a crash still leaves the editor as it is.
- **Scope:** a Game pane that shows the picture of the game that runs, and sends it mouse, keyboard, touch and gamepad while it has the focus. The game draws in the size of the pane, or in a chosen size such as a phone's. A window of its own stays possible, as now.
- **Find out first:** how the picture gets from one program to the other. Sharing the image on the GPU (on Vulkan `VK_KHR_external_memory` with a semaphore, on Linux and Windows) is fast but needs work in the renderer, and may not be possible with WebGPU. Copying through shared memory works everywhere but costs time. Measure both. The renderer's side should take an image from any process, because a [desktop environment](roadmap-desktop.md) (step 2) needs the same with DMA-BUF.
- **Files:** `editor_lib/src/panel_game.{h,c}`, `editor_play.{h,c}`, `editor/src/run.c`, `engine/src/core/remote_inspector.{h,c}`, `vulkan_renderer/`.
- **Watch out:** a game that catches the mouse has to give it back, with a key that always works. Keys go either to the game or to the editor, never to both. If the game crashes or hangs, the editor must not wait for its picture. Games in VR and on other devices keep their own display.
- **Done when:** Play shows the game in the pane on Linux and Windows and it can be played there, resizing works, and killing the game leaves the editor running. The added delay and the time per frame are measured against a window of its own.

### 15. The Editor on Small Screens and With Fingers
After step 12, which separates the Viewport from the editor. Uses the bar and the sheets of [adaptive UI](roadmap-apps.md).
- **Scope:**
  - **Arrangement by width:** docked panes on wide windows, the Viewport and one side pane on tablets, and on phones the Viewport with a bar for the other panes, which open as sheets. Each has a layout of its own that is saved. The same for the editor inside a game, which now takes at least 420 units, or 512 in Touch. Today a window of about 1300 units is the narrowest where everything in Touch can be read: below that, the numbers of vectors in the Inspector are cut off (`is_narrow` in `panel_inspector.c` already puts names above fields).
  - **Fingers in the Viewport:** one selects and turns the view, two move and zoom it, and the handles of gizmos are easier to hit. A pen works as a mouse does.
  - **Nothing only by key, hover or right click:** buttons for selecting several, snapping, moving along one axis, focus, undo and what the numpad does. Tooltips and context menus open by holding.
- **Files:** `editor.c`, `panel_viewport.{h,c}`, `editor_gizmo.{h,c}`, the menus of the panes.
- **Watch out:** the keyboard on the screen covers half of a phone, so the field that is typed in has to stay visible. Notches and the system's own gestures at the edges. Turning the phone keeps selection, scrolling and text that is being typed.
- **Done when:** on a phone, held upright and sideways, a small level is built in the testbed's editor with fingers only: add, select several, move, change values, undo.

### 16. The Whole Editor as an Android App
As Godot has it: projects are made, edited, played and exported on the phone or tablet. Needs steps 11 (recovery file) and 15; code needs YScript, and export needs step 8.
- **Scope:**
  - **Projects and files:** they are in the app's own folder, and are taken in and given out as one file through the system's dialog, which gives `picked://` addresses and no folders. Deleting asks, because Android has no trash.
  - **Play:** `platform_process` can't start programs on Android. The game runs in an activity of its own with its own process, so that a crash still leaves the editor. Output, stop and the end come through the connection of step 7.
  - **Code:** YScript and visual scripts, which need no compiler. A project's C or Zig library can't be built there.
  - **Export:** an APK with the template and the signer of step 8, and the question to install it.
  - The program `ywmaa` as an APK, with start screen, settings and Help.
- **Find out first:** whether a `game_lib` that was built for `arm64` on a PC can be loaded from the project's folder, and which rules the Play Store has for that. Which importers run on the phone, how long they take, and how much memory editor and game need together.
- **Files:** `engine/src/platform/android/`, `platform_process.{h,c}`, `editor_play.c`, `editor_scene_io.c`, `editor/src/`, `android/`, `build.zig`.
- **Watch out:** Android ends programs in the background without asking, also the editor while the game is played: everything unsaved goes to the recovery file before that.
- **Done when:** on a phone without a PC, a new project gets a scene and a script, is played, survives a crash of the game, and is installed as an app of its own.

### 17. (Post-v0.1) Live Sync: Edit While the Game Runs
As Godot's "Synchronize Scene Changes" and "Synchronize Script Changes": two switches in the menu of Play. The scene part needs the connection of step 7 and comes best right after it. The code part doesn't need it and can come earlier.
- **Scope:**
  - **Scene:** what is edited in the open scene also happens in the running game: values, entities and components added or removed, another parent or name, and undo and redo of all that. The Remote Inspector of step 7 is the other direction: it changes only the game, and a change has to be kept to reach the scene.
  - **Code:** when the project's `game_lib` was built again, the running game changes to it between two frames, without a new start. Components keep their values by the names of their fields, as in the editor. If the new library can't be used, the old one goes on and the console says why.
  - **Assets** are read again already when their files change ([how](assets-history.md)). Check it in a project that is played.
- **Find out first:** what happens to `game->state` when its struct has changed: a new function in `GAME_LIB` that takes the old state over, or `stop` and `start` with the scene left as it is.
- **Files:** `engine/src/core/{remote_inspector,game_run,game_lib}.{h,c}`, `editor/src/run.c`, `editor_lib/src/editor_play.{h,c}`.
- **Watch out:** A value that the game changes itself, such as the position of a moving body, is only overwritten when it is edited, never by a whole scene sent again. Edits of entities that the game has deleted are skipped, and entities it spawned stay. A moved entity with physics needs its body moved too. Before a library goes, its systems leave the `PLUGIN_SCHEDULE`, its jobs are finished, and no pointer to its functions or texts is left. Not in exported games.
- **Done when:** while a game is played, an entity is added, moved, given another parent and deleted in the editor, each with undo, and the game shows it at once without losing its own changes. A changed `update` runs after a build with the same component values, a library that can't be used changes nothing, and 60 changes of the library in a Debug build leak nothing.

### 18. Time Travel and Recordings
Pause the game, go back to the moment where something went wrong, and look at it. Needs the snapshots of [networking step 7](roadmap-networking.md), but no network, and the connection of step 7.
- **Scope:**
  - **A slider over the last seconds**, with one tick back and forward. Viewport, Inspector and Remote Inspector show the world of that tick.
  - **Continue from here:** the game goes on from the tick shown, and the later ones are dropped.
  - **Recordings:** save a match as a file with its start and inputs (`input_record.h`), and open one from a tester. While it plays, the hash of each tick is compared, and the first difference is shown with its property.
  - A switch for running each tick twice, with what it finds in the console.
- **Files:** `editor_lib/src/panel_time_travel.{h,c}`, `engine/src/core/{remote_inspector,game_run}.{h,c}`, `editor/src/run.c`.
- **Watch out:** going back works in every game, because it restores snapshots. Playing a recording exactly needs a deterministic game and the same build, so say clearly when it isn't. State that a game keeps outside its world doesn't go back. Sounds and effects aren't played while moving the slider. In a network match only the own view stops. Memory for the kept seconds has a limit that can be set.
- **Done when:** in a physics scene, a moment 5 seconds ago is found with the slider, its values are inspected, and the game continues from there. A recording from another PC gives the same hashes, and a mistake made on purpose is shown with tick and property.

### 19. What the First Game Was Missing

[Gem Run](../games/gem_run/README.md) was made in the editor from an empty project ([history](editor-history.md#a-first-game-made-in-the-editor-2026-12-28)). The level, the character, lights and sounds needed nothing else. For the rest one had to leave the editor. In the order of how much it was in the way:

- **Scope:**
  - **New Project with code:** a choice that also writes `build.zig` and a first source file, as in [First steps](scripting/first-steps.md), with the right path to the engine and the library already entered. Now every new project begins with copying files.
  - **Opening code:** a double-click on a file, and on an error in the console, opens the text editor of the system or a chosen one at that line. `src/` is shown somewhere.
  - **Materials in the Inspector:** make one in the Asset Browser, and change its color, look and outline while seeing it. Now they are text files.
  - **Copies of engine assets with what they need:** the copied Rogue still plays the engine's `step.wav`, and its license stayed behind. Ask whether to copy the files it refers to, and always take a `_license.txt` along.
  - **Names that can be read:** lists of assets show `res://materials/haza...`, cut at the end, where the names differ. Show the name first and the folder small, or cut in the middle.
- **Smaller things:**
  - A component that was just added isn't scrolled into view.
  - Fields for X, Y and Z show one decimal, so 0.75 looks like 0.8.
  - An entity saved as a scene keeps its place in that scene. The place should stay with the instance, and the scene begin at 0.
  - A MOVER's way can only be typed. A property that is a point or a way should have a handle in the Viewport.
- **Files:** `core/project.c`, `editor_project_pane.c`, `panel_asset_browser.c`, `panel_inspector.c`, `editor_console.c`, `scene_file.c`.
- **Done when:** the game of the [guide](scripting/README.md) and a level with own materials can be made without a file manager, and the text editor is only needed for code and opens by itself.

## Later / Backlog

- **Balls, cylinders and capsules in the "+" menu,** beside the box (found with the example scenes, 2026-12-28). `ball.obj`, `cylinder.obj` and `capsule.obj` in the testbed's assets are such models; other projects don't have them. The same for a Collider that gets the shape of what it is added to.
- **Found with the fair (2026-12-28):**
  - **A text with several lines** in the Inspector. Its field has one line, so a line break in a `Text` can only be written into the file. A `width` breaks lines by itself.
  - **Hide an entity only in the editor,** such as a roof that is in the way. The eye in the Scene Tree also hides it in the game.
  - **See a dark room dark:** in the editor all of what `AreaSwitch` switches is on, so the first sun and sky light up the night room too. A button could switch as if somebody stood where the camera is.
  - **Many signs at once:** 64 lamps close together are hidden by their own signs. They should become smaller, or one with a number.
- **Opening a scene from the command line:** `--scene` only works together with `--run`. The editor always opens the project's entry scene.
- **Several copies in a row or a grid** with a distance, such as for pillars and dominoes.
- **Material & Shader Node Graph Editor** built on existing `ui_graph.c` (pairs with [Renderer Step 4](roadmap-renderer.md#4-materials-and-custom-shaders)).
- **Animation Timeline & Curve Editor** (now an Animator can be previewed, and a clip's events are a list in the Inspector of its model) built on the mockup curve canvas for skeletal clips and keyframed entity properties.
- **More for the Asset Browser:** Play a sound, and warn when an asset is over a budget.
- **Asset Browser Thumbnail Renderer** caching previews into `.ywmaa/cache/thumbs/<uuid>.png`.
- **Unified Profiler Dock** plotting CPU, GPU pass timestamps (`VkQueryPool` / WebGPU), and per-tag memory over time.
- **GPU times of the Viewport in parts:** the performance overlay shows only the whole in the editor, because pictures for textures aren't measured by shadows, world and effects.
- **Scripting Editor Integration** once a scripting backend (`YScript` / WASM / visual graph) lands in [roadmap-scenes.md](roadmap-scenes.md). Each one gets its pages in [docs/scripting](scripting/README.md).
- **More for Help:** pages for shaders and materials, pages of plugins, and opening web addresses with a click.
- **Plugin Manager Panel:** the list of step 11 for all plugins of the plugin system: browse, toggle, inspect deps/`YHEAP` memory, and hot-reload native source or prebuilt plugins ([roadmap-plugins.md](roadmap-plugins.md)).

## Decisions

- **Themes like other programs** (owner, 2026-12-28): beside its own dark and light ones, the editor has one with the colors of the Ywmaa logo, one like Unreal and one like Blender.
- **Editor built exclusively on `ywmaa_ui`** (owner, 2026-12-25): true Godot-style dogfooding; no ImGui duplication in `editor_lib`.
- **Dual host mode** (owner, 2026-12-25): standalone `editor_lib` launching child-process Play by default (crash-isolated), **plus** optional `-Deditor=true` to embed the editor in game exports (dev or release).
- **Hot-reloadable `game_lib` inspection** (owner, 2026-12-25): Editor loads the project's `game_lib` (`.so`/`.dll`) to register custom `YPROPERTY_DESC` components in the Inspector.
- **`project.yproj` project structure** (owner, 2026-12-25): `project.yproj` + `assets/` + `src/` + gitignored `.ywmaa/{cache/,local.cfg}`.
- **Two-tier zero-compiler → Pro/Native distribution** (owner, 2026-12-25): downloadable single `ywmaa` binary doubles as Editor, Play Runner (`--run`), cooker (`cook`), and exporter (`export`) with an in-process `.ypak` packer, pure-C/Zig APK v2 signer, pre-compiled Export Templates, and YScript/Visual Scripting/WAMR on by default (`game_lib` optional) — zero compiler or SDK required. Optional `zig` (`PATH` or `.ywmaa/toolchain/`) upgrades to C/Zig `game_lib`, `.yscript` AOT, and custom static plugin linking.
- **Remote Inspector post-v0.1** (owner, 2026-12-25): local socket IPC between Editor and child-process Play ships after core Editor v0.1.
- **Play saves first** (owner, 2026-12-27): the open scene is saved without a question, as in Godot, so the game always shows what is in the files.
- **The game's code** (owner, 2026-12-27): `start`, `update` and `stop` in `GAME_LIB` for simple code, and a `PLUGIN_SCHEDULE` for systems on several cores. Both at once are fine.
- **Renderer and start memory of the project are for the game only** (owner, 2026-12-27): the editor keeps its own `--renderer`.
- **Reference by a small tool of our own** (owner, 2026-12-27): `zig build docs` writes it from the headers and the registered components, the pages are in git, and `zig build test` fails if they are out of date. No Doxygen or other program is needed.
- **Editor plugins** (owner, 2026-12-27): a library of their own next to `game_lib`, built for one version of the editor, in C and Zig first and in YScript later.
- **The game stays a program of its own, also in a pane** (owner, 2026-12-27): unlike in Unity, a crash of the game doesn't take the editor along. Changes made while playing are lost unless they are kept one by one.
- **The whole editor also on phones and tablets** (owner, 2026-12-27): as in Godot, not only for small changes. One editor with the same panes, where density and arrangement change, instead of a second one for phones.
- **Pages are in the program `ywmaa`** (owner, 2026-12-27): they work without the engine's source and always fit the version.
- **Descriptions can be left out** (owner, 2026-12-27): `.description` and `.tooltip` in `YHELP()`, and `-Dhelp-texts=false`, so that small programs don't carry them.
