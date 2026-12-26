# Editor: what is done

Finished steps of [roadmap-editor.md](roadmap-editor.md), with how they work, what was decided, and how they were checked.

## Projects and the editor's window (2026-12-26)

**Use:**
- `zig build editor` opens this repository's own [project.yproj](../project.yproj). `zig build editor -- <folder>` opens another project.
- The program is `ywmaa [project] [--renderer=VULKAN|WEBGPU]`. Without a project it opens the last one, or shows a screen with Open Project and New Project.
- `zig build run -Deditor=true` builds the editor into the testbed: **F7** shows it next to the running game.

**What it has:** a menu bar, the panes Project and Console, which can be docked, closed and shown again, and in Tools the UI Inspector (**F8**) and the memory overlay (**F9**).

**Projects** ([project.h](../engine/src/core/project.h)):
- A project is a folder with a `project.yproj`. The engine reads it, not the editor, because a game without the editor will need it too.
- Saving reads the file again and changes only its own values, so sections of plugins or of a newer editor stay. A file with a mistake is never written over.
- New Project makes the file, an empty scene and a `.gitignore`. Files that are in the folder already stay.
- The entry scene, renderer, start memory and game library can be edited and are saved, but **nothing uses them yet**. That comes with Play and the game library (steps 5 and 6).

**Which file has what:**

| File | What |
|---|---|
| `project.yproj` | what belongs to the game, in source control |
| `.ywmaa/local.cfg` in the project | the layout; the editor inside a game has its own |
| `user://editor.cfg` | the theme, Draw Only Changes, the last project |

**How it works:**
- `editor_lib` is a static library. A game takes only what it uses of it: without `-Deditor=true` that is the memory overlay, which moved there from the testbed.
- `res://` shows the `assets/` of the open project, and `engine://` those next to the program. The program changes to its own folder when it starts, so it can be started from anywhere.
- Changes are saved right away, not only at the end, but not while something is dragged or typed.
- Inside a game, the editor leaves `res://`, the theme and idle rendering to the game and can't open another project. The game's keys do nothing while it is open.
- Draw Only Changes (idle rendering) is on by default.

**Different from the plan:**
- `project.{h,c}` is in the engine, not in `editor_lib`.
- The program is called `ywmaa` from the start, as later steps need it, not `editor`.
- There is no toolbar yet: Play and the gizmos bring its first buttons.

**Known limits:** the editor's texts are only in English, not in the language files. Desktop only.

**Checked:**
- **Linux, on a virtual X11 screen:** opening, making and renaming a project, the layout, theme and Draw Only Changes after a restart, moving panes, and the shortcuts, on Vulkan and WebGPU. With Draw Only Changes, about 1% of a core while nothing happens.
- **In the testbed:** opening with F7, the game's keys blocked and back again, its own saved layout, a reload of the game's library with the editor open, and a clean end in a Debug build.
- **Pictures:** `zig build pictures` shows no change.
- **Builds:** Windows, web, Android, `-Dui=none` and `-Dui=imgui`.
- **Not tried:** the editor on Windows, on Wayland and on a real desktop with its own file dialogs.
- **Tests:** `test/src/core/project_tests.c` and `test/src/editor/editor_settings_tests.c`.

## Scene Tree, Inspector, and undo/redo (2026-12-26)

**Use:**
- Standalone `ywmaa` automatically opens the project's `entry_scene` into a headless `SCENE_TREE` (falling back to an empty root entity if none is set or it fails to load). Full Open/Save/Save As comes in step 5.
- Inside the testbed (`zig build run -Deditor=true`, **F7**), the editor attaches non-owningly to the game's live `SCENE_TREE` (showing `"No scene is open."` until a scene is loaded with **L**), and detaches cleanly before `scene_tree_destroy` on unload/switch/shutdown.
- **Edit** menu and shortcuts: `Ctrl+Z` (undo), `Ctrl+Shift+Z` / `Ctrl+Y` (redo), `F2` (rename), `Delete` (delete selection). Dynamic menu labels show `"Undo <action>"` / `"Redo <action>"` via `yundo_undo_label` / `yundo_redo_label`. Text inputs keep `ywmaa_ui`'s character-level undo while focused and commit one `yundo` step on Enter or blur (Escape cancels).

**What it has:**
- **Scene Tree** ([panel_scene_tree.h](../editor_lib/src/panel_scene_tree.h)): virtualized hierarchy view (`ui_vlist`) with iterative DFS flattening (no C recursion), expand/collapse, case-insensitive search that reveals matching descendants with their ancestors, mesh and folder visibility eye toggle (`MeshInstance.is_hidden`), drag-and-drop reparenting (drop on top 25% to insert before sibling, bottom 75% to reparent as child, empty area to move to scene root), multi-select (`Ctrl+click`, `Shift+click` range), inline rename (double-click or `F2`), and `+` toolbar / right-click context menu presets (`Empty`, `Mesh`, `Directional Light`, `Point Light`, `Camera`).
- **Reflected Property Inspector** ([panel_inspector.h](../editor_lib/src/panel_inspector.h)): re-queries `yworld_component_desc(world, id)->properties` every frame (ready for `game_lib` hot-reload), renders all `E_YPROPERTY_TYPE` fields (`BOOL`, `I32`, `U32`, `I64`, `U64`, `F32`, `F64`, `VEC2`/`3`/`4`, `QUAT` edited as Euler degrees matching `Matrice4_euler_xyz`, `COLOR` with floating `ui_color_picker_window`, `STRING`, `YNAME`, `ASSET_ID`, `ENTITY_HANDLE` with drag-and-drop from the Scene Tree, `ENUM`, `FLAGS`, nested `STRUCT`, fixed `ARRAY`, `YLIST`, and `YPROP_READONLY`), multi-select mixed-value states (`—`) with per-axis vector and per-bit flag edits, top-level reset-to-default buttons, and Add/Remove component controls.
- **Undo/redo:** one `YUNDO` journal and `SCENE_UNDO` per open/attached scene; every mutation routes through `scene_undo_*` (presets call `scene_undo_spawned`). Continuous drags use `edit_started`/`edit_committed` to group into one step, and Escape cancels mid-drag via `yundo_group_cancel`. After undo/redo, handles in selection, collapsed set, and rename state are remapped via `scene_undo_entity_now`.

**How it works:**
- New panes `EDITOR_PANE_SCENE_TREE` and `EDITOR_PANE_INSPECTOR` were appended at the end of `E_EDITOR_PANE` to keep saved layout numbers valid.
- All Scene Tree and Inspector scratch/list buffers persist inside the editor state (and combo option arrays live in `ui_frame_allocate`), so steady-state idle frames perform **zero heap allocations**.
- Structural tree mutations (spawn preset, reparent, toggle visibility, unparent, delete) are deferred until after the `ui_vlist` loop.
- `editor_scene_set(editor, tree)` / `editor_active_set(editor, is_active)` let embedded hosts manage attachment and shortcut gating cleanly; `scene_close` destroys `SCENE_UNDO` before both `YUNDO` and an owned `SCENE_TREE`.
- `on_key` captures `Ctrl` and `Shift` state when the key goes down (guarding undo/redo while a `UI_ROLE_TEXT_INPUT` has focus).

**Known limits:**
- No 3D viewport or gizmos yet (step 3).
- No scene Save / Save As / Open dialog yet (step 5).
- Embedded mode shares the live world without saving edits to disk; the testbed's own animated objects (`point_light_1`) update directly on the world while running.
- Editor texts are English only.

**Checked:**
- **Tests:** 5 new headless tests in [editor_scene_tests.c](../test/src/editor/editor_scene_tests.c) covering presets + undo/redo + handle remapping, reparenting/cycle rejection/rename/search/visibility/multi-select delete, all `YPROPERTY_DESC` types + Euler/Quaternion round-trip against `Matrice4_euler_xyz`, multi-select grouped edits + Escape drag cancel, and zero steady-state allocations under `memory_system_lock(true)`. `zig build test`: **562 passed, 0 failed, 1 skipped** (plus 164 standalone UI tests and all standalone subsystem suites).
- **Pictures:** `zig build pictures -Doptimize=ReleaseFast`: `PICTURES: all the same` across all 5 modes (`vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`).
- **Linux, on a virtual X11 screen (`Xvfb`):** standalone `ywmaa` on Vulkan (**1.00%** idle CPU, 0 errors, exit 0) and WebGPU (**2.00%** idle CPU, 0 errors, exit 0) visually inspected via screenshots (Scene Tree, Inspector, `+` Create menu, `Edit` menu with dynamic `Undo Create Mesh   Ctrl+Z`, and `Ctrl+Z` undo); embedded testbed (`-Deditor=true`, `L` to load Sponza then `F7`, Vulkan, 0 errors, exit 0) showing live Scene Tree + Inspector side-by-side with the 3D scene.
- **Builds:** `-Dui=none`, `-Dui=imgui`, Windows (`x86_64-windows`), Android (`aarch64-linux-android`), and web (`wasm32-emscripten`).
- **Not tried:** Windows/Wayland/macOS runtime, or dragging/editing live with a physical mouse.

## 3D viewport, picking, and gizmos (2026-12-26)

**Use** (the keys work while the pointer is over the viewport):

| | |
|---|---|
| Select | click, **Shift** to add |
| Fly | hold the right button, **WASD**, **Q**/**E** down and up, **Shift** faster, wheel for the speed |
| Turn around the target | middle button, or **Alt** and the left one |
| Pan, zoom | **Shift** and the middle button, wheel |
| Look at the selection | **F** |
| Select, move, rotate, scale | **Q** **W** **E** **R**, or **1** **2** **3** and the buttons |
| Local or world, snap, grid | **T**, **Y** (**Ctrl** turns snapping around during a drag), **G** |
| Nudge | arrows, **Page Up**, **Page Down**; **Shift** ten times as far |
| Cancel a drag | **Escape** |

Inside a game (**F7**) picking and the gizmos work in the game's own view, without a pane, a grid or a camera of the editor. Only the number keys choose tools there, because **W** moves the game's camera, and the arrows don't nudge.

**How it works:**
- **The pane** ([panel_viewport.h](../editor_lib/src/panel_viewport.h)) shows a camera texture ([camera_texture.h](../engine/src/renderer/camera_texture.h), [how it works](renderer-history.md#cameras-that-draw-into-textures)). The camera is saved per project in `.ywmaa/local.cfg`.
- **Gizmos** ([editor_gizmo.h](../editor_lib/src/editor_gizmo.h)), the grid, the boxes around the selection, and the signs for lights and cameras are debug lines. So they look the same in a game's view and on both backends.
- **A drag is one step for undo.** Every frame starts from the values at the start of the drag, so nothing adds up. Of selected entities inside each other, only the outermost one is changed. Nudges of the same selection join into one step.
- **Picking** asks the GPU for the pixel under the pointer and gets the answer some frames later. Signs of lights and cameras are picked on the CPU, as they have no mesh.

**Known limits:**
- Scaling is always along the entity's own axes.
- The first time a letter or digit is shown, the UI's font atlas is uploaded, and Vulkan waits for that (7 times in the first drags, for the digits of the readout, then never again). It's the same for all text of the UI ([renderer roadmap](roadmap-renderer.md#smaller-items)).

**Checked:**
- **Linux, on virtual X11 screens,** on Vulkan and WebGPU with validation, by script and screenshots: everything in the table above, undo, Escape during a drag, several entities at once, resizing the pane. No validation errors. The two backends' pictures differ in about 840 pixels by more than 4%.
- **Waiting for the GPU:** `vkDeviceWaitIdle` and `vkQueueWaitIdle` were counted where the renderer looks them up. Resizing the pane: 0. Picking, tools and undo: 0. Drags: 0 after the letters above.
- **`--vulkan-legacy`, `--no-mdi`, with and without the Render Thread, `--stress-swap=2` and `--stress-rebuild=2`:** no failures, no leaked textures.
- **While nothing happens:** 0 to 1% of a core.
- **In the testbed (F7):** picking, tools, drags, undo, and closing the editor during a drag.
- **Tests:** 8 new ones in [editor_viewport_tests.c](../test/src/editor/editor_viewport_tests.c). `zig build test`: 570 passed, 1 skipped, and all other suites passed.
- **Pictures:** `zig build pictures -Doptimize=ReleaseFast`: all the same in the 5 modes. They don't show the editor.
- **Builds:** `-Dui=none`, `-Dui=imgui`, Windows, Android and web.
- **Not tried:** Windows, Wayland, a real mouse, a real desktop.
