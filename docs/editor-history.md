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
- New Project makes the file, an empty scene and a `.gitignore`, which also leaves out what `zig build` makes. Files that are in the folder already stay.
- The entry scene, renderer, start memory and game library can be edited and are saved. The renderer and the start memory are for [the game](#play-and-the-editor-inside-a-game-2026-12-27), not for the editor.

**Which file has what:**

| File | What |
|---|---|
| `project.yproj` | what belongs to the game, in source control |
| `.ywmaa/local.cfg` in the project | the layout, the scenes that are open, favorites and the look of the Asset Browser; the editor inside a game has its own |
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
- Standalone `ywmaa` automatically opens the project's `entry_scene` into a headless `SCENE_TREE` (falling back to an empty root entity if none is set or it fails to load). Opening and saving: [below](#saving-scenes-in-scenes-and-the-games-library-2026-12-26).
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
| Fly | hold the right button, **WASD**, **Q**/**E** down and up, **Shift** faster, **Alt** slower, wheel for the speed |
| Turn around what is under the pointer | middle button, or **Alt** and the left one |
| Pan, zoom | **Shift** and the middle button, wheel |
| Look at the selection | **F** |
| Lens, kept views, the scene's cameras | the button with the camera, and [these keys](#the-camera-of-the-viewport-2026-12-28) |
| Select, move, rotate, scale | **Q**, **W** or **1**, **E** or **2**, **3**, and the buttons. Right away without handles: [**G** **R** **S**](#keys-as-in-blender-2026-12-27) |
| Local or world, snap, grid | **T**, **Y** (**Ctrl** turns snapping around during a drag), **Shift+G** |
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

## Saving, scenes in scenes, and the game's library (2026-12-26)

**Use:**

| | |
|---|---|
| New, open | **Ctrl+N**, **Ctrl+O**, or File → Open Scene with a list of the project's scenes |
| Save, save as | **Ctrl+S**, **Ctrl+Shift+S** |
| A scene based on another one | File → New Inherited Scene |
| Put a scene or a model into this one | **+** → Scene or Model |
| Make a scene out of an entity | right click → Save as Scene |
| Open the scene that an entity comes from | right click → Open Its Scene, or the folder button in the Inspector |
| Open a project | **Ctrl+Shift+O** (was **Ctrl+O**) |
| Build the game's library | **Ctrl+B**, Tools → Build Game Library, or the button in the Project pane |

### Scenes

- **Unsaved changes** show as `*` in the tab and the window's title. It goes away when undo gets back to what was saved. New, open, another project, Quit and the window's close button ask first.
- **Saving** writes a new file and then puts it in the place of the old one. If that fails, the old file is as it was, and the message has the system's reason. A scene without changes isn't written.
- **Overrides:** what is different from the base scene has the accent color in the Inspector, with a button that reverts a field, a component or everything. Removed components are listed and can be brought back. All of it can be undone.
- **Files that other programs change** are noticed within half a second. A changed base scene is loaded again, and what is different here stays. If the open scene's own file changed and there are unsaved changes, the editor asks which ones to keep. Models aren't watched yet.
- After a scene was loaded again, the selection, what is folded, and the camera stay. **Undo doesn't**, and a message says so.

### The game's library

[game_lib.h](../engine/src/core/game_lib.h) has the interface and an example. The library has one function, `<name>_create`, which gives the interface's version and a function that registers the component types.

- **Loading again** happens by itself when the file changes, whoever built it. Values, selection, undo and camera stay. The editor loads a copy (in `.ywmaa/cache/game_lib`), so the file can be built again.
- **Before the old library goes**, the new one has to show that it works: the file is complete, the version fits, and its types can be registered in a world made only for that. If not, the old one stays in use, and the message says why.
- **Another default** in the new library reaches everything whose file doesn't say a value.
- **A type that is gone** stays with its entities and in the file as data, until somebody removes it. It comes back with a library that has it.
- **A field that is gone** loses its values in the open scene, and the `*` shows. The file has them until it is saved.
- **The scene is read again**, and undo is lost, only if a type with its own `drop` got another struct, or if the new library understands something in the file that nobody understood before.
- **Building** needs a Zig compiler: `zig = "..."` under `[editor]` in `.ywmaa/local.cfg`, `.ywmaa/toolchain/zig`, or the one in PATH. Errors are in the console, the first one also in a message.

### Inside a game (F7)

**Save is off, and the menu says why:** the game owns the scene and moves things while it runs, so the file would get whatever was there at that moment. Godot never saves from a running game either. Unreal can keep chosen changes, which could be added later. The game also loads its own library.

### New in the engine

- `io/file_watch.h`: tells when a file changed and is complete. It looks 4 times a second and draws nothing.
- `platform/platform_process.h`: starts another program, gives its output line by line, and stops it with everything it started. Linux, macOS and Windows. Play needs it too.
- `yworld_component_detach`: a type without the functions of the library it came from.
- `scene_component_override_get`: which fields are different from the base scene.
- `platform_dynamic_library_open` gives the system's reason if a library can't be loaded.
- **Escape closes dialogs of `ui_modal_begin`.** Before, only a gamepad could do that.
- `-Dui=ywmaa,imgui` builds again.

**Known limits:**
- A crash in the library's own code (`types_register`, `init`, `drop`) ends the editor.
- The library only brings types to the editor. Its code runs in [Play](#play-and-the-editor-inside-a-game-2026-12-27).
- A file that is written by hand gets the editor's order of names in `[entity ...]` with the first save.

**Checked:**
- **Linux, on virtual X11 screens,** on Vulkan and WebGPU with validation, by script and screenshots, with copies of projects: everything in the table above, the questions, a save that fails, a changed base scene, and overrides with revert and undo. One changed value in `test_scene.y_scene` gives one changed line.
- **A small project with its own library:** a field added with the Inspector open, a field and a type removed, a build that fails, half a file, and a build from a terminal.
- **60 reloads in a Debug build:** the same memory, open files and loaded libraries after 20, 40 and 60. No validation errors.
- **While nothing happens:** 0.7 to 0.9% of a core, with the files watched.
- **In the testbed (F7):** the scene, the Inspector, and Save turned off.
- **File dialogs:** the UI's own one. The system's weren't there on these screens, but they answer with the same event.
- **Tests:** 7 new ones in [editor_file_tests.c](../test/src/editor/editor_file_tests.c), with 9 versions of a library ([game_lib.c](../test/game_lib/game_lib.c)). `zig build test`: 582 passed, 1 skipped, and all other suites passed. `zig build test-unit` runs only these.
- **Pictures:** all the same in the 5 modes.
- **Builds:** `-Dui=none`, `-Dui=imgui`, `-Dui=ywmaa,imgui`, Windows, Android and web.
- **Not tried:** running on Windows, macOS and Wayland, and the system's own file dialogs.

## Asset Browser and import settings (2026-12-27)

**The pane Assets** shows the folders and files of the project, and those of the engine below them.

| Do this | What happens |
|---|---|
| Click a file | The Inspector shows it |
| Double-click a scene or a folder | It is opened |
| Type in the search, or choose a kind | Everything that fits, from all folders |
| Drag to the Viewport | A model or scene stands where the pointer is, a material goes on the object there |
| Drag into the Scene Tree | It is added there; a material goes on the entity |
| Drag to a slot in the Inspector | The slot uses it |
| Drag to a folder, or **F2** | The file moves or gets another name, with its `.import` file |
| **Delete** | A question that says what uses it, then it is in the system's trash |

**What was decided** (owner):

- **Paths in other files are corrected right away** when something moves. The ID is what counts, but the path beside it stays right for people and source control.
- **Files have no Ctrl+Z.** Deleted ones are in the trash. Everything that happens to the scene can be undone.
- **Import settings wait for Reimport,** which writes the `.import` file once and cooks once. Revert drops them.

**The others:** Godot also has an Import tab with a Reimport button, and corrects paths. Unity has Apply and Revert, and keeps the ID in a `.meta` file beside each asset. Unreal leaves redirectors behind when an asset moves, which have to be cleaned up; IDs make that unnecessary here.

**Files with the same ID** come from copying a file together with its `.import` file. A bar says so, and **Fix...** asks which one gets a new ID. A copy is suggested.

**The Inspector** shows what was clicked last, an entity or an asset. For an asset: its settings, a material in place of each one in the model (`[sub_asset_overrides]`), its memory on a PC (BC7) and a Quest (ASTC), its parts, what uses it, and what it uses. Without a change, nothing is written.

**Dropping into the Viewport** ([editor_place.c](../editor_lib/src/editor_place.c)): the place is calculated on the CPU from the triangles in the cooked files, so the renderer isn't needed for it. A box shows how large the model is. It stands on floors and before walls, unless it is larger than the room before the wall. Snapping works as with the gizmo.

**It stays fast:** the pane reads the registry and never the disk, and only builds the rows that can be seen. Files are looked for in the background when the window gets the focus, or with the button. With 10,000 files: about 1% of a core while nothing happens, and 0.4 s of work on another thread for one look.

**Inside a game (F7)** it is the same, but scenes are only added and not opened, as the game does that. Without importers (`-Druntime-importers=false`) and in a copy of the assets, the pane is read-only: looking and dragging work, and a line says why the rest doesn't.

### New in the engine

- [asset_files.h](../engine/src/assets/asset_files.h): move, rename and delete files and folders, with what would break, and who uses them. If a move fails halfway, what was moved goes back.
- [platform_trash.h](../engine/src/platform/platform_trash.h): Linux, Windows and macOS.
- `asset_system_look` looks for changes in the background, `asset_system_import` cooks one asset there.
- `asset_import_settings` lists the settings that each kind has, for the cooker and the Inspector.
- `YTEST_ONLY="<text>" zig build test-unit` runs only the tests with this text in their name.

**Known limits:**

- Code that loads a file by its name isn't known. The question before deleting says so. Other files that name one only by its path in a way of their own, such as the pictures of a `.fnt` font, aren't corrected.
- Import settings that wait for Reimport are lost when the editor closes.
- `material_override` only replaced the material of a model's first part. Since [later on the same day](#copying-showing-what-is-dragged-and-materials-of-parts-2026-12-27) it is that of the whole model.

**Checked:**

- **Linux, on virtual X11 screens,** by script and screenshots with copies of the project: searching, list and grid, dragging models and materials into the Viewport, the Scene Tree and a slot, undo, a changed setting (three new lines in the `.import` file, none before Reimport), a copied file, renaming and moving a model that the open scene uses, and deleting. Dragging also on WebGPU and in the testbed with F7, with and without importers.
- **Tests:** new ones for moving, renaming, the same ID, deleting, saving without changes, dropping, and the open scene ([asset_files_tests.c](../test/src/assets/asset_files_tests.c), [editor_asset_tests.c](../test/src/editor/editor_asset_tests.c)). 607 unit tests and all other suites passed, with both UIs, and ThreadSanitizer.
- **Pictures:** all the same in the 5 modes, in Release and Debug. `--stress-swap=2` and `--stress-rebuild=2`: no failures, nothing leaked.
- **Builds:** `-Dui=none`, `-Dui=imgui`, Windows, web, Android, Quest, and without importers.
- **Not tried:** running on Windows, and the trash on Windows. The code for macOS wasn't compiled. No phone or Quest, as the renderer didn't change.

## Copying, showing what is dragged, and materials of parts (2026-12-27)

**Copy, cut, paste and duplicate** are in the Edit menu and the context menus:

| Do this | Entities | Files in the Asset Browser |
|---|---|---|
| **Ctrl+C**, **Ctrl+V** | Pasted behind what is selected, also into another scene | Pasted into the folder that is open |
| **Ctrl+X** | Cut | Not for files: drag them to a folder, or **F2** |
| **Ctrl+D** | Each copy goes right behind its original | The copy is in the same folder |
| Paste as Child, in the context menu | Below the entity that was clicked | |

- Copies get the next free name: "Crate 2" for entities, "fox 2.glb" for files.
- What is below an entity is copied with it. Entities that refer to each other do so in the copies too.
- A copied file has its own ID right away, and its `.import` settings. The `.bin` and `.mtl` files of a model come along. What a file refers to stays the same.
- There is one clipboard: what was copied last counts. It isn't the system's, so nothing can be pasted into another program.
- Everything that happens to the scene is one step to undo. Copied files have no Ctrl+Z, like all changes to files.
- A scene can't be pasted into itself. The editor says so, and nothing changes.

**What is dragged can be seen before it is dropped:**

- A model or scene stands under the pointer with its real materials, and as a grey box while it loads.
- A material is shown on what is under the pointer, also over the rows of the Scene Tree and the slots of the Inspector.
- **Escape** or leaving the Viewport takes it away again. The scene only changes when it is dropped.
- The dragged model is in a scene tree of its own ([editor_preview.h](../editor_lib/src/editor_preview.h)), so it can't be saved, selected or undone by mistake.

**A material for each part of a model:**

- A material dropped on a model in the Viewport goes only on the part under the pointer. With **Shift** it goes on the whole model.
- The Inspector lists the parts in the card MeshInstance, under Materials of its Parts.
- In the scene file it is a component of its own, `MeshMaterials`, that only entities with such a material have. A part is known by its name in the model, as in the `.import` file, so it stays right when the model is exported again.
- **Changed:** `material_override` is now the material of the whole model. Before, it replaced only that of the first part.

The other engines: Unity and Godot also have a list of materials for each object, but by number, so they can get mixed up when a model changes. In Unreal the slots of a model have names, which it uses to find them again when the model is imported again.

### New in the engine

- [scene_copy.h](../engine/src/scene/scene_copy.h): copies of entities, for any program that needs many of something.
- `asset_files_copy` in [asset_files.h](../engine/src/assets/asset_files.h): all files or none.
- `render_scene_instance_materials_set`, and `scene_tree_material_preview` to show another material without changing the entity.
- Cooked models have the names of their materials (version 4), so all models are cooked again once.

**Found on the way:** a model that was dropped into a scene was gone from the picture after saving and opening the scene again. It stayed in the file, so with this version it is there again. The registry has the ID of a file in another place than that of a part, which `scene_read.c` didn't know. The tests' own registry was different there, and now behaves like the real one.

**Known limits:**

- A scene without anything to see, such as only a sun, shows just the mark on the ground while it is dragged.
- At most 32 parts of an entity can have another material.

**Checked:**

- **Linux, on virtual X11 screens,** by script and screenshots: dragging models, scenes and materials, Escape, dropping, one part and the whole model, duplicating entities and files, pasting into another folder, and undo. Materials on parts also on WebGPU, and models, scenes and duplicating in the testbed with F7. About 2% of a core while nothing happens.
- **Tests:** new ones for copies of entities and files, materials of parts, the preview, and a dropped model after opening the scene again. 613 unit tests and all other suites passed, with both UIs, and ThreadSanitizer.
- **Pictures:** all the same in the 5 modes, in Release and Debug. `--stress-swap=2` and `--stress-rebuild=2`: no failures, nothing leaked.
- **Builds:** `-Dui=none`, `-Dui=imgui`, Windows, web, Android, Quest, and without importers.
- **Phone and Quest 3S** (checked later on the same day), against the version before (`646c0d7`), Sponza on Vulkan without the UI, two runs each in turns, frame p50 in ms:

  | | Before | Now | Now, with another material on 10 of Sponza's materials |
  |---|---|---|---|
  | Phone (Mali-G610), 1,200 frames | 22.5, 22.2 | 22.6, 22.4 | 22.9, 22.3 |
  | Quest 3S, 1,800 frames | 14.5, 14.5 | 14.5, 14.5 | 15.4, 15.1 |

  The picture is the same as before, no more different than two runs of one version, and the other materials are on the right parts, on the Quest in both eyes. The last column has another picture, stone in place of cloth, so its time says nothing about the code. Looked at in screenshots, not through the headset.
- **Not tried:** running on Windows. The code for macOS wasn't compiled.

## Keys as in Blender (2026-12-27)

They work in the editor's own viewport, while the pointer is over it or after a click into it.

| Key | What happens |
|---|---|
| **G**, **R**, **S** | The selection moves, turns or is scaled right away, with the pointer |
| then **X**, **Y**, **Z** | Only along or around this axis. Again: the entity's own axis instead of the world's. A third time: free again |
| then **Shift** and **X**, **Y**, **Z** | In the plane without this axis |
| then a number | Exactly this far, in units, degrees or times. Such as **G X 2.5**, or **R Y 90**. **-** turns the sign around |
| **Ctrl**, **Shift** held | In steps; a tenth of the pointer's way |
| Click or **Enter** | Keeps it, as one step to undo |
| **Escape** or right click | Takes it back |
| **Shift+D** | Duplicates and moves the copy, both as one step. Escape leaves the copy in its place |
| **X** | Deletes, like **Delete** |
| **A**, **Alt+A** | Selects everything, or nothing. A click on an empty place in the Scene Tree also selects nothing |
| **H**, **Alt+H** | Hides the selection, shows everything |
| **Alt+G**, **Alt+R**, **Alt+S** | Position, rotation or size back to the start |
| Numpad **1**, **3**, **7** | From the front, the right, above; with **Ctrl** from the other side |
| Numpad **2** **4** **6** **8**, **.** or **F** | Turns the view by 15°, looks at the selection |
| Numpad **5** | Orthographic, or with perspective again |
| Numpad **0** | Through the scene's camera, and back. With **Ctrl+Alt**: puts that camera at this view |
| **Shift+A** | The menu to add something, where the pointer is |

Since 2026-12-28 they mean the same in other panes, for the one that the pointer is over ([below](#like-other-editors-looks-tabs-and-keys-2026-12-28)).

**What had to change:**

- **R** chose the tool for scaling, which now only has **3** and its button. **G** switched the grid, which is now **Shift+G**.
- **Y** is up here, not **Z** as in Blender. So **7** looks along Y.

**How it works:** a quick action is a drag of the gizmo without a button (`editor_gizmo_quick_begin` in [editor_gizmo.h](../editor_lib/src/editor_gizmo.h)). Every frame starts from the values at the beginning, so changing the axis or typing never adds up. While it runs, an invisible cover over the window takes all clicks, so that a click on a panel only keeps the action. A line at the bottom of the viewport shows the keys.

**Found on the way:** on X11 the numpad's digits, point, multiply and Enter never arrived in the engine. On Wayland its point, Enter and signs were missing.

**Known limits:**

- Not inside a game (**F7**): there, letters move the game's camera.
- Scaling is along the entity's own axes, also with **X**, **Y**, **Z**, and never mirrors.
- The pointer stops at the edge of the screen. In Blender it comes in again on the other side.

**Checked:**

- **Linux, on a virtual X11 screen,** by script and screenshots: moving, turning and scaling with an axis, a plane and numbers, keeping by a click on another pane, by Enter and by the numpad's Enter, taking back by Escape and right click, Shift+D, select all, hide and show all, the views, and a quick Ctrl+S, which must not scale. In the testbed with F7, letters stay with the game.
- **Tests:** 3 new ones in [editor_viewport_tests.c](../test/src/editor/editor_viewport_tests.c). 616 unit tests and all other suites passed, with both UIs, and ThreadSanitizer.
- **Pictures, stress runs and builds:** as in the section above, all without a difference or a failure.
- **Not tried:** the numpad on Wayland and Windows, and a real mouse.

## Play, and the editor inside a game (2026-12-27)

| | |
|---|---|
| Play the project from its entry scene; while it runs, start it again | **F5**, or the first button at the right of the menus |
| Play the open scene | **F6**, or the second one |
| Stop | **Shift+F5**, also in the game's window, or the third one |
| Without the editor | `ywmaa --run <project> [--scene <ID or res:// path>] [--renderer=...]` |

**What is played:** the scenes, with the project's own library if it has one. **YScript, visual scripts and WebAssembly don't exist in the engine yet** ([roadmap-scripting.md](roadmap-scripting.md)). A project without a library plays its scene as it is, without a compiler.

- **The game is a program of its own,** the same `ywmaa` with `--run`. When it crashes or is killed, the editor, the open scene, the selection and undo stay as they are.
- **The open scene is saved first,** without a question. Only a scene without a file asks where, and only for Play Current Scene. If another program changed the file, that is asked too.
- **The console** has everything the game prints, with `[game]` in front, and how it ended, such as `It crashed: Segmentation fault at address 0x8.` with the lines of the code that led there. The same is in `.ywmaa/play.log` of the project.
- **Stop asks the game to end,** so that it can still save something. After 3 seconds, or with a second Stop, it is ended.
- **While the library is being built,** Play waits for it. If the build fails, it doesn't start. Later, Play takes the last library that could be built, and the console says so.
- **If the editor ends,** the game ends too. On Linux and Windows also if the editor crashes.
- **Renderer and start memory** of the project are used now, for the game. The editor keeps its own `--renderer`.
- **A scene without an active camera** starts where the editor's camera is, or at a fixed place, and can be flown through: right button, **WASD**, **Q** and **E**. The console has a warning about it.
- The game has its own `user://`, under the project's name.

### The game's code

[game_lib.h](../engine/src/core/game_lib.h) has an example. Next to `types_register`, a library can have:

- **`start`, `update`, `stop`:** simple code that runs one after the other. They get the `GAME`: the scene, what draws it, the camera, the time, and `quits`.
- **Systems in `game->schedule`,** added in `start`. They say what they read and write, and run on several cores.

Both can be mixed. In a frame, `update` comes first, then the systems, then everything that moved is brought to where it is drawn, all in the same frame. The editor never calls any of it. Older libraries still work. [game_run.h](../engine/src/core/game_run.h) runs a scene like this without a window too, for servers and tests.

### Inside a game (F7)

There is no Play here: the game runs already, and goes on while the editor is open. Closing the editor and opening it again now keeps everything. Two things got lost before:

- **Where the panes were scrolled to.** Now also kept when another tab was in front.
- **Text that was being typed.** It is taken when the editor closes, as one step to undo.

### How others do it

| | Where the game runs | Unsaved changes | A crash of the game |
|---|---|---|---|
| Godot | in its own program | saved first | the editor stays |
| Unity | in the editor | played without saving; changes made while playing are lost | takes the editor along |
| Unreal | in the editor, or in its own program | played without saving; some changes can be kept | takes the editor along, except in its own program |
| **Here** | in its own program | saved first | the editor stays |

### New in the engine

- `game_run.h`, and finding and loading a library moved from the editor to `game_lib.h`.
- `platform_process.h`: codes below 0 for crashes, with `platform_process_end_text`; `platform_process_quit_ask`, and `platform_process_quit_listen` for the other side.
- `ui_scroll_keep_begin` in [ui_core.h](../ywmaa_ui/src/ui/ui_core.h): what is built between it and `ui_scroll_keep_end` remembers how it was scrolled. For games nothing changes.
- `logging_file_set`: another file than `console.log`.

**Known limits:**

- The game's values can't be seen or changed in the editor while it runs. That is [step 7](roadmap-editor.md).
- A `printf` of the game without a level gets the level of the line before.
- On macOS, a game goes on if the editor crashes.
- Desktop only: Play doesn't start a game on a phone or a headset.

**Checked:**

- **Linux, on a virtual X11 screen,** by script and screenshots, with a small project that has its own library and one without: both kinds of Play and Stop by keys and buttons, saving first, starting again, a crash in memory, `kill -9`, a game that hangs, closing the game's window and the editor while playing, killing the editor, playing while the library is built, after a build that failed and without a library, a scene without a file, and the editor on WebGPU. Less than 1% of a core while nothing happens.
- **In the testbed (F7):** selection, folds, search text, scrolling in three panes, a rename and half-typed text, each through closing and opening.
- **Tests:** 7 new ones: [game_run_tests.c](../test/src/core/game_run_tests.c), Play with programs that end in every way in [editor_file_tests.c](../test/src/editor/editor_file_tests.c), and scrolling in [ui_layout_tests.c](../test/src/ui/ui_layout_tests.c). 623 unit tests and all other suites passed, with both UIs, and ThreadSanitizer.
- **Pictures:** all the same in the 5 modes, in Release and Debug. `--stress-swap=2` and `--stress-rebuild=2`: no failures, nothing leaked.
- **Builds:** `-Dui=none`, `-Dui=imgui`, `-Dui=ywmaa,imgui`, Windows, web, Android, Quest, and without importers.
- **Not tried:** running on Windows and Wayland. The code for macOS wasn't compiled.

## Documentation for scripting, and a Help pane (2026-12-27)

**Use:**

| | |
|---|---|
| Search the help | **F1**, or Help > Search Help |
| The page of a component | the **?** next to its name in the Inspector |
| What a component or a value is | rest with the pointer on its name in the Inspector, or on it in Add Component |
| Without the editor | [docs/scripting](scripting/README.md), the same files |
| Without a project | the start screen has First Steps, and F1 works there too |

**What there is:** a guide for somebody who is new (first steps, a first component, `start`/`update`/`stop`, input, scenes, systems on several cores, finding mistakes, the same in Zig), and a reference with a page for each component and for each header that a game's code needs. It is about the project's own C or Zig library. **YScript, visual scripts and WebAssembly don't exist yet.** The first page says so, and has a table where they will be added.

**In the pane:** a list of all pages if it is wide enough, back and forward that keep the place, results while you type (Up, Down, Enter), and Copy for each piece of code. A component of the project's library has its page as soon as the library is built.

### How it works

- **One source:** `docs/scripting/`. The build puts its files into the program ([help_files.h](../editor_lib/src/help_files.h)), so the pane works without the engine's folder and always fits the version.
- **The reference** is written by [docs_tool.c](../engine/tools/docs_tool.c), with `zig build docs`, from the comments in the headers and the registered components. The pages are in git, so a change of a comment can be seen on GitHub and in a review.
- **A component's page** has its `.description` (new in `COMPONENT_DESC`), and for each property the `.tooltip`, the default and the limits. The editor makes the page of a project's own component with the same code ([help_component.c](../editor_lib/src/help_component.c)).
- **`YHELP("...")`** around those texts leaves them out of programs that nobody edits in: `-Dhelp-texts=false`, which is the default for phones, headsets and the web without `-Deditor=true`. A project's library does the same with `-DYHELP_TEXTS_OFF`.
- **`GAME_LIB_API_VERSION` is 2,** because of the new field. The editor says so if a library is older, and it has to be built again. `types_register` may now be missing.

### To add or change something

- **A page of the guide:** the file, an entry in [test/docs/main.c](../test/docs/main.c) and in `addDocsTests` of `build.zig`, and a link in the README.
- **Code:** a block that begins with ` ```c file=src/my_game.c ` is a whole file, and is compiled and run. Every other block of C or Zig has to be a part of such a file. An example in a header's comment has to be in [reference_examples.c](../test/docs/reference_examples.c), too.
- **A comment in a header, or a component:** then `zig build docs`.
- `zig build test-docs` checks all this in a few seconds, also that every link leads to a page and a heading that exist. It is part of `zig build test`.

### How others do it

| | Reference made from | In the editor | A project's own code |
|---|---|---|---|
| Godot | XML files in git, which a tool of the engine keeps complete | built in, F1 searches | comments with `##`, or XML for extensions, shown in the same help |
| Unity | its own pages | the help button opens a web browser | `[Tooltip]`, and `[HelpURL]` for a web address |
| Unreal | comments in the headers | tooltips; pages open in a web browser | comments become tooltips |
| **Here** | comments in the headers and the registered components, as Markdown in git | built in, F1 searches | `.description` and `.tooltip`, shown in the same help |

### Fixed on the way

The guide was followed word by word in a new project. That found:

- **Ctrl+B right after typing the library's name stopped the build** without a word, because the name was saved a moment later. It goes on now.
- **Tooltips on names in the Inspector and in menus were never shown.** The texts were there, but only things that can be clicked had one. This is in `ywmaa_ui`, so games have it too.
- **The font for code wasn't found:** the path in two `.fontcfg` files was wrong. A font that can't be loaded also leaked memory.
- Steps of the guide that didn't fit what is on the screen.

**Known limits:**

- Web addresses can only be copied, not opened.
- The pages are in English only.
- Search looks for parts of words, and doesn't know words that mean the same.

**Checked:**

- **By following the guide:** on a virtual X11 screen, by script and screenshots, a new project was made with only the text of the pages, up to a component that turns a box. Then input, scenes in scenes, drawing lines, a build that fails and a crash. The pages about systems and Zig were only compiled and run by the test.
- **The pane:** search, links to headings, back and forward, Copy, a narrow pane, light and dark, Vulkan and WebGPU, on the start screen, and inside the testbed (F7).
- **Tests:** 6 new ones: [editor_help_tests.c](../test/src/editor/editor_help_tests.c) (Markdown, links, a page for each component, search, the pane with every page), and tooltips in [ui_layout_tests.c](../test/src/ui/ui_layout_tests.c). `zig build test-docs` compiles and runs every example, and was seen to fail for a wrong link, a wrong heading, broken code, and a reference that is out of date. 639 unit tests and all other suites passed, with both UIs.
- **Pictures:** all the same in the 5 modes, in Release and Debug. `--stress-swap=2` and `--stress-rebuild=2`: no failures, nothing leaked.
- **Builds:** `-Dui=none`, `-Dui=imgui`, `-Dui=ywmaa,imgui`, `-Dhelp-texts=false`, `-Deditor=true`, Windows, web, Android, Quest, and without importers.
- **Not tried:** running on Windows, Wayland and macOS, and by somebody who really is new to the engine.

## A first game made in the editor (2026-12-28)

[Gem Run](../games/gem_run/README.md): a third-person character collects gems, keeps away from moving red things, rides on a platform and reaches a gate. It has a start menu, a pause, a score with a best one that is kept, three lives, music and sounds, and screens for winning and losing.

**How it was made:** beginning with New Project, everything in the level was placed with the editor's own menus and fields. Code, materials and sounds are files, as the editor can't make them.

**What it showed:** the larger gaps were [closed later](#what-the-first-game-was-missing-2026-12-28). These were fixed at once:

| Problem | Now |
|---|---|
| A game couldn't start again or go to another level | `game_scene_change` ([game_lib.h](../engine/src/core/game_lib.h)) |
| A game couldn't stand still for a menu | `game->is_paused` |
| How a game builds its own menus was written nowhere | [Menus and score](scripting/menus.md) |
| **+ Add Component** filled the whole window | a field to search; Enter takes the first one |
| The Scene Tree didn't show what was just made or clicked in the Viewport | it unfolds and scrolls there |
| The tooltip of **+** covered the first entry of its menu | a tooltip is gone after a press, until the pointer has been elsewhere |
| When a slow frame got several keys, digits before a Tab landed in the next field | keys after a Tab wait for the next frame |
| Rows in the Inspector moved when a value was changed, because of the button to reset it | the button is lower |
| The Project pane was cut off when it is narrow | one column then |
| The question about files with the same ID cut off the names of the engine's files | they are shown whole |
| `.gitignore` of a new project didn't leave out `zig-out/` and `.zig-cache/` | it does |

The tooltip and the keys are in `ywmaa_ui`, so all programs have them.

**Decided:**
- The game is in `games/`, as a project of its own, and not in the testbed: it is what somebody's project looks like, with its own `build.zig` and only the public functions.
- Its look is drawn (toon light and outlines) in front of the night sky. A photographed sky didn't fit.

**Checked:**
- **By playing:** on a virtual X11 screen by script, with screenshots: all screens, on Vulkan and WebGPU, with the best score kept after a restart. The sound was recorded from a silent output.
- **By a bot:** `zig build test-games` ([main.c](../test/games/main.c)) presses keys until all gems are collected and the gate is reached, then pauses, loses, and starts again. It takes a second and is part of `zig build test`.
- **Not tried:** by a person, with a gamepad, and on Windows, the web and phones, where a project's own library can't be used yet.

## Compact and Touch, and themes (2026-12-28)

Step 14 of the roadmap. The whole editor in two sizes: Compact shows more on a desktop, and Touch can be used with fingers. It also has themes of its own.

**Use:** View > Density and View > Theme, in the program and in the editor inside a game (F7).

| Density | What it is |
|---|---|
| Automatic | Touch on phones, tablets and headsets, and in browsers whose main pointer is a finger. Otherwise Compact |
| Compact, for a Mouse | text of 13 units, rows of 24. Before, text was 18 |
| Touch, for Fingers | text of 16, and everything that is pressed is at least 44 high |

| Theme | What it is |
|---|---|
| As the System | Light or Dark, and follows the system |
| Light, Dark | neutral grays, so that nothing tints how colors in the Viewport are seen. Dark has the colors of Unreal |
| Ywmaa | the colors of the logo: cyan and purple on a dark violet |
| Cyberpunk | neon yellow, cyan and red on near black, without round corners |
| Like Unreal, Like Blender, Like Godot | the dark default themes of these programs, since [later that day](#like-other-editors-looks-tabs-and-keys-2026-12-28) also with their sizes and arrangement |

Both are saved in `user://editor.cfg`. Touching the screen never changes the density: what is pressed would jump away under the finger.

**How it works:**

- [editor_theme.{h,c}](../editor_lib/src/editor_theme.h) has the looks, the sizes and the small parts that the panes share, such as a button with only an icon. A look is a list of about 20 colors, and `editor_theme_get` makes a `UI_THEME` of it.
- **No pane has a size of its own** for something that is pressed or read. They come from `editor_sizes()`, and widths are a number of letters: `15.0f * sizes->font_size`.
- **Inside a game** the editor only pushes its theme while it is built, so the game's UI keeps its theme and its sizes. Before, the editor took the game's.
- **On a narrow pane** the Inspector puts names above their fields, and the bars of the Asset Browser and the Console take more rows. The first layout has wider side panes in Touch.
- **Names in lists** stay beside their icon, also an Arabic name in an English editor and the other way round.
- The Memory window is made for any UI and grows with the density if it is shown by `ywmaa_ui`.

**In other parts:** `UI_THEME.selected` is the background of chosen rows (0: made from `accent`, as before), and `platform_touch_is_main()` says whether a finger is the main pointer.

### How others do it

| | Sizes | For fingers |
|---|---|---|
| Godot | a scale for the whole editor, and spacing that can be compact, normal or spacious | settings for larger scrollbars and larger handles of gizmos |
| Unity | a scale from the system | no |
| Unreal | a scale for the whole editor | no |
| Blender | a scale for the whole interface | no |
| **Here** | two densities, besides the system's scale | Touch: at least 44 units, checked by a test |

A scale makes everything larger, also what is only read. A density makes larger what a finger has to hit, so more fits on the screen.

**Known limits:**

- Exceptions to 44 units: edges that are dragged catch 24, and links in texts are as high as their line. The node graph and the handles of gizmos have their own sizes.
- Touch needs a window of about 1300 units. Below that, numbers of vectors and long names are cut off. Small screens are [step 15](roadmap-editor.md).
- The colors of Unreal are from a copy of its theme in another project, not from Epic's own file. Those of Blender are from its source.

**Checked:**

- **Pictures of the editor:** 48 new ones in [test/editor_pictures](../test/editor_pictures/screens.c), of all panes, menus and questions, in both densities, and some in each theme, right to left and at 150%. They run the editor's real code with a small project. In Touch everything that can be clicked is measured, also in the Memory window and the list of components, which have no pictures. Two of them compare a game's own UI with and without the editor: not one pixel differs.
- **What they found:** in Touch the numbers in the Inspector had no room, and the bar of the Asset Browser overlapped itself.
- **Unit tests:** the settings, the sizes, and that text, links, buttons and chosen rows of every theme have a contrast of at least 4.5.
- **By script on a virtual X11 screen:** changing theme and density with the menus, a restart, the Memory window, the editor in the testbed with both UIs, on Vulkan and WebGPU.
- **All suites:** `zig build test` with both UIs. The 60 pictures of the UI look as before.
- **Pictures of the scene:** all the same in the 5 modes, in Release and Debug. `--stress-swap=2` and `--stress-rebuild=2`: no failures, nothing leaked.
- **Builds:** Windows, web, Android, Quest, `-Dui=none` and `-Dui=imgui`.
- **Not tried:** with real fingers on a phone or tablet, in a browser, on Windows, and what Automatic chooses on those devices.

## How fast it runs, in the Viewport and in every game (2026-12-28)

**F3**, the button with the gauge above the Viewport, or View > Performance: hidden, frame rate, detailed. The editor remembers it. In a game that is played, in the testbed and in own programs, the same is in the corner of the window ([Finding mistakes](scripting/finding-mistakes.md#how-fast-it-runs)).

**How it works:** the engine measures and builds it ([performance_overlay.c](../engine/src/systems/performance_overlay.c)), with whichever UI runs, through the new `gui_overlay` ([gui.h](../engine/src/ui/gui.h), `UI_PLUGIN_API_VERSION` 17). It lets the pointer through. The Viewport calls `performance_overlay_build`, so it is part of the pane, and menus cover it.

**Decided:**
- The frame rate is from the time between two pictures. That of `metrics.h`, which the `[PERF]` line has, is from how long the work of a frame took, without what was waited for outside of it.
- While it is shown, the editor draws all the time: with "Draw Only Changes" there would be nothing to measure.

**Found with it:** asking for the video memory (`renderer_vram_budget_get`) waited for the render thread, about 50 ms each time. The memory overlay (F9) made the program stutter with it four times a second. It no longer waits.

**Checked:** all suites with both UIs, with new tests for the numbers and for the pointer going through; pictures of the scene all the same in Release and Debug; stress runs with the overlay shown; Windows, web, Android and Quest builds. Looked at in Gem Run on Vulkan and WebGPU, in the testbed with both UIs, and in the editor with a restart. It costs about 0.1 ms per frame in the detailed mode. **Not tried:** in a browser, on Windows, the phone and the headset, and on a real screen with VSync: the virtual one allows about 40 FPS.

**Afterwards, so that it can be read (2026-12-28):** the overlay always has the same lines and the same width, with a dash for what isn't known; before, lines without a value were left out, and everything below them moved. The graph's scale stays the same, and the numbers change twice a second in place of four times.

## Panes for other programs (2026-12-28)

A game or a tool can use the Scene Tree and the Inspector without the whole editor. **To see it:** in the testbed, load a scene (**L**), then General > Level builder. It lists only the lights of the running scene. Its Inspector has a button "Random Color" and a slider for the range, and everything can be undone.

**Use:** [edit_context.h](../editor_lib/src/edit_context.h) begins with an example, and [game_level_builder.c](../testbed_lib/src/game_level_builder.c) is a complete one of about 200 lines.

- **`EDIT_CONTEXT`** has what panes share: the scene, what is selected in it, undo, and what was copied. A program opens one for its scene and builds the panes that it wants. Each pane has a state of its own, so there can be two of the same.
- **`EDIT_HOST`** says what the program around the panes can do, such as opening a scene or showing a page of Help. Without it, the panes have no buttons for that.
- **A config for each pane**, where 0 is as in the editor:

| Pane | What a program can choose |
|---|---|
| Scene Tree | which entities have a row, which ones the + menu makes, own menu items, buttons in a row, what can be dropped, only looking |
| Inspector | which components and properties are shown, own fields for a property, something above, below and in a component, no Add, Remove or Help, only looking |

- **Filtered out isn't hidden:** an entity without a row stays in the scene as it is. What is below it moves up in the list, but keeps its parent. Moving, copying or deleting an entity takes everything below it along, also what is filtered out. A property that isn't shown is still changed by undo.
- **Sizes and colors** are those of the program's theme. Without a density, the sizes are those of Compact.

**In the editor:** its own panes are built in the same way, and [editor_context.c](../editor_lib/src/editor_context.c) is its side of it. The Inspector no longer knows the Asset Browser.

**Size** of a small program for Linux, optimized, without what is in the engine and the UI:

| With | Size |
|---|---|
| Scene Tree | 53 KB |
| Inspector | 74 KB |
| both | 89 KB |
| the whole editor | 624 KB |

### How others do it

| | |
|---|---|
| Godot | `EditorInspector` can be used in plugins of the editor, not in a game |
| Unity | `PropertyField` and `TreeView` for windows of the editor. A game needs a UI of its own or a package from somebody else |
| Unreal | `IDetailsView` and the outliner can be used in own programs that are built with the editor's modules, not in a finished game |
| **Here** | in the editor, in tools and in finished games |

**Known limits:**

- Only as source: the program is built together with this version of the engine, because the structs can still change. It needs `ywmaa_ui`.
- A scene has one `EDIT_CONTEXT` at a time, because it has one undo. In the testbed, F7 closes the level builder and the other way round.
- Shortcuts are the program's own: the panes have no Ctrl+Z. The level builder shows how.
- The level builder doesn't save the scene.
- The Asset Browser and the Viewport still need the whole editor: [step 12](roadmap-editor.md).

**Checked:**

- **The editor looks as before:** none of its 48 saved pictures changed. Four new ones show the level builder and two of each pane side by side, in a dark and a light theme of a program, in Compact and in Touch.
- **Unit tests:** 4 new ones without the editor, in [edit_context_tests.c](../test/src/editor/edit_context_tests.c): a filtered list beside a whole one, own fields and one undo step for a drag, undo of a property that isn't shown, copying into another scene, and nothing allocated while idle.
- **By script on a virtual X11 screen:** the level builder in the testbed with undo, making and deleting a light, unloading and loading the scene, F7 and a change from Vulkan to WebGPU; in the editor creating, copying, renaming, undo and saving.
- **All suites** with both UIs, pictures of the scene all the same in the 5 modes in Release and Debug, `--stress-swap=2` and `--stress-rebuild=2` without failures or leaks.
- **Builds:** Windows, web, Android, Quest, `-Dui=none` and `-Dui=imgui`.
- **Not tried:** the level builder by a person, with real fingers, in a browser and on Windows.

## What the first game was missing (2026-12-28)

A game with code and own materials can now be made without a file manager. A text editor is only needed for code, and opens by itself.

**New Project with code:** the window asks for a name, a folder and **No Code, C or Zig**. C and Zig write `build.zig` and a first source file, enter the library in the project and build it at once.
- **Where the engine is** differs on every computer, so it is in `.ywmaa/engine.txt`, which isn't in source control. The editor writes it each time it opens the project. `build.zig` reads it and is the same for everybody, so `zig build` in a terminal works too once the editor has opened the project.
- The files come from [templates](../editor_lib/templates), which are inside the program. `zig build test-docs` makes a project from each, builds it and plays it.
- A project without code gets it later in the pane Project: **Add C Code** or **Add Zig Code**.

**Opening code:**
- The Asset Browser has a second folder **Code**, with `src/` and `build.zig`. New files, renaming and deleting work there too.
- A double-click on a file opens it, and one on an error in the Console opens it at that line.
- The editor looks for a known text editor that can jump to a line, and otherwise takes the system's program without the line. **Tools > Text Editor for Code** takes another one, or a command with `{file}` and `{line}`.

**Materials** ([editor_materials.h](../editor_lib/src/editor_materials.h)):
- **New Material** is in the Asset Browser's menu. The Inspector shows all values of a material, also those of an own shader, with a ball on top.
- On an entity, **Edit** below the material shows the same values. Everything that uses the material changes.
- Changes are seen at once, in the Viewport and on the ball. They can be undone together with those of the scene, and are saved with it: Ctrl+S, Play, and a question before they could be lost. Save and Revert are for one material alone.
- Materials of the engine can only be looked at. **Copy to the Project** makes one that can be changed.

**Copies of engine assets:** if other files are needed, a list asks which ones to copy too, and the copy uses the copied ones. A `_license.txt` always comes along.

**Points and ways in the Viewport:** a field marked with `YPROP_POINT` or `YPROP_WAY` has a handle, such as the way of a `MOVER` or the center of a Collider. A click on it moves the arrows there.

**Smaller things:**
- Lists of assets show the name first, and the folder small beside it.
- Numbers show up to three decimals if they have them: 0.75 isn't 0.8.
- A component that was just added is scrolled into view, and another asset begins at its top.
- An entity saved as a scene stays where it is, and the new scene begins at 0.
- The color window opens beside the Inspector, not in the middle of the scene, and no longer covers questions.

**How it works:**
- A changed material that isn't saved is a text in memory, which the loader reads in place of the file (`material_file_text_set`). Numbers go to the material right away, everything else loads it again, and the old one stays until the new one is ready.
- An undo step has the whole text of the material, which is small.
- The ball is a [camera texture](renderer-history.md#cameras-that-draw-into-textures) with a scene and a light of its own.

**Found on the way, and fixed:**

| Problem | Now |
|---|---|
| Since the last change of the window's outputs, the Viewport had no grid, no arrows and no frame around the selection | they are back, and a build fails if the two limits differ again |
| Dragging a number was many undo steps, in every pane | one |

### How others do it

| | Materials | Code of a new project |
|---|---|---|
| Godot | in the Inspector with a ball; a changed file is saved with the scene | none; a script is attached to a node, own editor for it |
| Unity | in the Inspector with a ball; saved with the project | C#, made by the editor; opens the chosen editor at the line |
| Unreal | instances in a window of their own, with a ball | C++ or none is chosen for a new project |
| **Here** | in the Inspector with a ball, or on the entity itself | none, C or Zig |

This table is from memory, not looked up again.

**Known limits:**
- Comments in a `.y_material` are lost when it is changed here and saved.
- A copy of a material that has changes has what is in the file.
- Inside a game (F7) there is no ball, because a frame draws either the world or a camera texture.
- Lists and matrices of an own shader can only be changed in the file.

**Checked:**
- **Unit tests:** projects with C and Zig code, commands for text editors, copies with what they need, points, changing, undoing, saving and reverting materials, and a drag as one edit.
- **Pictures of the editor:** 10 new ones. 14 others changed on purpose: names in place of paths, 0.35 in place of 0.3, and the buttons to add code.
- **By script on a virtual X11 screen,** on Vulkan and WebGPU: a new Zig project up to the loaded library, opening code, a new material, all of the changes above with undo and saving, copying a material with its texture, and the way of a slider in Gem Run. In the testbed the material on an entity.
- **All suites** with both UIs, pictures of the scene all the same in the 5 modes in Release and Debug, `--stress-swap=2` and `--stress-rebuild=2` without failures or leaks, also with the fair.
- **Builds:** Windows, web, Android, Quest and `-Dui=none`.
- **Not tried:** by a person, with real fingers, on Windows and macOS (also not which text editors are found there), and with a real text editor: the script had a stand-in that wrote down what it was asked to open.

## Like other editors: looks, tabs and keys (2026-12-28)

What the owner missed after using the editor for a while.

**Scenes in tabs:**
- Each open scene has a tab over the Viewport, with its own undo, selection, folds and camera. Opening a scene, New Scene and New Inherited Scene take a new tab, so nothing is asked before. A new scene that nobody has touched makes room.
- **Ctrl+W** or the middle button closes a tab, **Ctrl+Tab** and **Ctrl+Shift+Tab** go through them, and they can be dragged into another order. Their menu has Close Others.
- **Save All Scenes** is in the menu File. Play saves all that have a file. Closing the window asks about each one that isn't saved, and shows it.
- The scenes from the last time are open again. Only the one that is shown is loaded, the others when they are chosen.

**Panes** have no X in their tabs anymore. They close with the right or the middle button, and with the menu View.

**Scene Tree:**
- What is dragged goes above, below or into a row, or to the end when it is let go in the empty place. The marks are those of Godot 4.8, read from its source: a line comes out of the new parent and turns to the place where it goes, also below what is in it already. If the pointer is left of the names, it goes further out, and if nothing would change, the line points to where it is. A closed row opens after a second. A material goes on the entity itself, which has a frame.
- Dragging over the eyes hides or shows all of them, as one step to undo.
- An entity that comes from another scene has a button that opens it.

**Asset Browser:**
- The path is a text: to read, to copy, or to type another one. Back, forward and up are beside it.
- The folders have the same menu as the files, with everything that can be made, moved, opened in a file manager or a terminal, and what uses an asset. Names can be edited there too.
- Favorites, six orders, a size for the grid, and a tree above the list in narrow panes. All of it is kept per project.

**Keys:**
- **Shift+A**, **G**, **Shift+D**, **X**, **A**, **Alt+A**, **H**, **Alt+H** and **F** work in the pane that the pointer is over: the Viewport, the Scene Tree, and the Asset Browser, where **G** moves files to another folder. Any node graph can have them too (`ui_graph_keys`).
- **The arrows** go through the Scene Tree, the folders and the files, with Page Up, Page Down, Home and End. Left and right fold and unfold, **Shift** selects several, and **Enter** edits an entity's name or opens an asset. They are for the list that the pointer is over or that was clicked last. In the Viewport they still move the selection.

**Looks:** Like Unreal, Like Blender and the new Like Godot also have the sizes, distances, tabs and Inspector of these programs, in Compact and Touch. The editor's own looks (Light, Dark, Ywmaa and the new Cyberpunk) are arranged as Unreal, with the lines of Godot in the Scene Tree and the folders. They show which row belongs to which. Light, Dark and Ywmaa have the letters X, Y and Z in Unreal's colors, where Unreal only has the colors.

**Smaller things:** renaming selects the whole name, the color window closes with a click elsewhere, and the ball of a material stays while its values are scrolled.

**How it works:**
- [editor_scene_tabs.{h,c}](../editor_lib/src/editor_scene_tabs.h): `EDITOR` always has the scene that is shown, so no pane knows of tabs. The others are put away with everything that belongs to them. They stay in the `RENDER_SCENE`, but switched off (`scene_tree_off_set`), so they cost no drawing, and changing a tab loads nothing.
- When the game library is loaded again, each scene gets the new types, one after the other (`editor_scene_tabs_each`). Files that other programs change are looked at when the scene is shown.
- A request such as Quit goes through the tabs that need something, and comes back to the first one.
- `ui_list_key` in the UI gives a list the focus and its keys, and `ui_list_step` says which row is next, also in a grid.
- [editor_keys.{h,c}](../editor_lib/src/editor_keys.h) has the keys that mean the same everywhere.

**Like Blender, in detail:** Its first version had only the colors and sizes, and didn't look much like Blender. Beside the running 5.3, it now also has:

- number fields that are gray with the number in the middle; X, Y and Z are one block; one between 0 and 1 is filled as far as its number goes
- dark dropdowns and icon buttons, those that belong together joined
- blue checkboxes with a check mark, blue rows in menus, and the search icon inside its field
- a darker Scene Tree with icons colored by what they are, and the name of the active entity in orange
- tabs as those of its workspaces, for panes and scenes

Not taken: the column of icons beside the properties, the grips of panels, and units in number fields.

**Where the looks are from:** Godot's sizes were read from the running 4.8, Blender's from its source and the running 5.3. Unreal's are from memory.

**Decided** (owner): the X of panes stays hidden, and can become a setting later.

**Known limits:**
- All loaded scenes stay in memory, with their models and textures.
- Changing a scene that others use loads those again when they are shown, and then their undo is gone.
- The Asset Browser has no thumbnails, and folders no colors of their own as in Godot.
- Inside a game (F7) there are no tabs, and letters belong to the game. The arrows only work there after a click into a list.

**Checked:**
- **Unit tests:** 9 new ones: several scenes in tabs with undo, closing and restoring them, dropping and hiding in the Scene Tree, its arrow keys, the Asset Browser's paths, orders and favorites, keys in node graphs, the color window, and selecting a whole name.
- **Pictures of the editor:** new ones of the looks, tabs, dropping, menus and questions. Nearly all others changed on purpose, since the Asset Browser and the tabs are in them.
- **By script on a virtual X11 screen,** on Vulkan and WebGPU: dropping, hiding, opening a scene in a scene, tabs (switching, order, menu, and again after a restart) and the arrows. Only on Vulkan: the color window, the ball of a material, the keys in a node graph, new scenes and closing tabs.
- **All suites** with both UIs, pictures of the scene all the same in the 5 modes in Release and Debug, `--stress-swap=2` and `--stress-rebuild=2` without failures or leaks, also with the fair.
- **Builds:** Windows, web, Android, Quest and `-Dui=none`.
- **Not tried:** by a person, with real fingers, on Windows and macOS, and opening a folder in a real file manager or terminal.

## The camera of the Viewport (2026-12-28)

Taken from other editors, as chosen by the owner. Everything is in the menu of the button with the camera above the Viewport.

| | |
|---|---|
| **Flying** | The wheel changes the speed, which is shown for a moment. **Shift** is 4 times as fast, **Alt** 4 times slower. It starts and stops smoothly; Smoothness 0 turns that off. After **F** the speed fits the size of what is looked at |
| **Turning** | Around what is under the pointer, the selection, or the middle of the view |
| **Zooming** | To the pointer, or to the middle |
| **Axes in the corner** | A click looks along one, a second click from the other side. Dragging turns the view |
| **Orthographic** | Numpad **5**. Views from the front, the right and above are orthographic by themselves until they are turned; that can be switched off |
| **Lens** | Field of view, near and far |
| **Kept views** | **Ctrl+1** to **Ctrl+9** keep one, **Alt+1** to **Alt+9** go back, for each scene |
| **The scene's cameras** | Numpad **0** looks through the selected or active one. Moving then moves that camera, one step to undo for each drag. **Ctrl+Alt+Numpad 0** puts it at this view, and the menu makes a new one here |
| **Small picture** | What the selected camera sees, in a corner. A double-click looks through it |

Another view is reached in 0.2 s; that can be switched off, and is off with less motion in the settings of the UI. Settings and kept views are saved per project in `.ywmaa/local.cfg`.

**How it works:**
- **Orthographic is a very long lens** of 2° from far away. So picking, handles, culling and all effects work as they are, without a second projection. Only shadows had to know where they begin: `Camera.shadow_start`.
- **The code** is in [panel_viewport_camera.c](../editor_lib/src/panel_viewport_camera.c), apart from the pane itself.
- **Fixed:** the wheel didn't change the speed while flying, because a locked mouse isn't over any part of the UI.

**Known limits:**
- In orthographic views the sky isn't drawn, and fog sees everything as far away.
- A camera of the scene that is tilted to its side is shown upright, and is upright once it is moved this way.
- Inside a game (F7) the game's camera is used, so only zooming to the selection and the views with the numpad work there.

**Checked:** 4 new tests, and by script in the running editor on Vulkan, most of it also on WebGPU. **Not tried:** by a person, with fingers, on Windows and macOS.

## Project Export UI, pre-compiled Export Templates & standalone CLI (2026-12-29)

**Use:**
- **Standalone CLI** (`editor/src/main.zig`): `ywmaa run` (alongside `--run`, accepting a project folder, a `.ypak` file, or an exported bundle directory with `game.ypak` and no `project.yproj`), `ywmaa cook`, `ywmaa pack`, and `ywmaa export <project> --target=<linux|windows|web|android|quest> [--out <path>]`.
- **Editor UI** (`editor_lib/src/panel_export.{h,c}`): **File → Export Project…** (`Ctrl+Shift+E`) opens the `Export` pane (`EDITOR_PANE_EXPORT`), built on `ywmaa_ui` with `editor_sizes()` / `editor_theme` (Compact & Touch friendly). Shows target selector, Template & Toolchain status, preset settings, `LEVEL_MEMORY_MANIFEST` memory/VRAM summary, progress bar with async worker thread, and **Export**, **Pack .ypak Only**, and **Open Output**.
- **Export Templates** (`zig build export-template`): builds lean standalone runner bundles in `zig-out/templates/` (`template/src/{runner.h,runner.c,main.zig}`, zero `editor_lib`, supports `-Druntime-importers=false` and `true`) for Linux, Windows, Web (`web/template_index.html` + `engine/tools/zip_tool.c` → `ywmaa-template-web.zip`), Android, and Quest (OpenXR).

**How it works:**
- **Presets in `project.yproj`:** `PROJECT.exports[EXPORT_TARGET_COUNT]` (`engine/src/core/project.{h,c}`) persists `[export.<target>]` settings in canonical `ytext` with default omission. `asset_pak_writer` / `asset_pak_project` optionally mount `engine_assets_folder` as `engine://` (so `res://` overrides win) and embed `project.yproj` at the root of `game.ypak`, readable before `memory_system_init()` via `vfs_pak_peek_file()`.
- **Exact-arena `.ypak` boot:** `GAME_RUN` (`engine/src/core/game_run.{h,c}`) looks up `LEVEL_MEMORY_MANIFEST`, runs `asset_level_preflight_check()`, allocates a non-growable `LINEAR_ALLOCATOR` (`level_arena`), and logs `[LEVEL]` usage. `platform_android_extract_game_pak()` extracts `assets/game.ypak` to internal storage on first launch.
- **Tier 1 — Zero-compiler export** (`engine/src/tools/project_export.{h,c}`, `engine/src/tools/apk_sign.{h,c}`): packages runnable Linux/Windows bundles, Web zips/folders (patching `<title>`), and signed Android/Quest APKs with zero `zig`, JDK, or Android SDK/NDK. `apk_sign.{h,c}` implements pure-C SHA-256, RFC 6979 NIST P-256 ECDSA (low-S), self-signed X.509 v3 DER cert, RFC 1951 Inflate, aligned stored ZIP writer (4B for `game.ypak`/`resources.arsc`, 16KB for `.so`), AXML `RES_STRING_POOL_TYPE` patcher (UTF-8 & UTF-16LE), and APK Signature Scheme v2 signing/verification.
- **Tier 2 — Optional `zig` tier:** auto-detects `zig` in `PATH`, `.ywmaa/local.cfg`, or `.ywmaa/toolchain/` to build a project's `game_lib` for the target, falling back cleanly when absent. `binary_matches_target_arch()` checks ELF `e_machine` before injecting a prebuilt `game_lib` so a host x86_64 `.so` is never copied into an `arm64-v8a` APK.
- **Found & fixed during E2E:** `platform_nix.c` now falls back to bare soname `dlopen()` so `DT_RUNPATH` (`$ORIGIN/lib`) resolves bundle plugins from any working directory; `template/src/runner.c` calls `plugin_builtin_register("ywmaa_ui", ywmaa_ui_create)` so `--as-needed` cannot strip `libywmaa_ui.so` from `DT_NEEDED` and break `game_lib` UI symbols; `editor/src/run.c` returns cleanly on missing bundle `game_lib` instead of falling through to loose-project cleanup; `project_export.c` includes `<direct.h>` under `_WIN32`.

**Checked:**
- **Tests:** `project_export_presets_roundtrip` (`project_tests.c`), `apk_sign_tests.{h,c}`, and `project_export_tests.{h,c}`. `zig build test-unit`: **740 passed, 0 failed, 1 skipped** (re-run after all fixes); `zig build test-cooked-only -Druntime-importers=false` passed; `zig build test-tsan`: 0 data races; `zig build docs && zig build test-docs`: 44 pages (1 updated for `GAME_RUN` fields), all examples pass.
- **Pictures:** `zig build editor-pictures`: **20/20** (new `export-compact` & `export-touch` screens, updated `menu-theme-compact` & `menu-density-touch` for the added `View → Export` item); `zig build pictures -Doptimize=ReleaseFast`: all 5 modes match.
- **Zero-`zig` Linux E2E (`games/gem_run`):** exported with `PATH=/usr/bin:/bin` (`254 entries`, `236.35 MiB → 129.69 MiB`, `game_lib=yes, zig=no`, zero `assets/` or `project.yproj` in output). Launched from `/tmp` with `PATH=/usr/bin:/bin` (NixOS runtime `LD_LIBRARY_PATH`): exit 0, zero warnings/errors, `Loaded game library 'gem_run'`, `[LEVEL] 'res://scenes/main.y_scene' loaded into level arena: used=405872/1835008 B, arena_growths=0, heap_growths=0`, `fps=210.3`, heap `99.5/158.0 MiB` (`grew 0 times`). Also launched via `ywmaa run /tmp/gem_run_export --benchmark=30 --no-vsync` (exit 0, `arena_growths=0, heap_growths=0`).
- **Zero-`zig`/JDK/SDK Android APK E2E (`games/gem_run`):** exported with `PATH=/usr/bin:/bin` (`254 entries`, `236.36 MiB → 130.44 MiB`, `game_lib=no, zig=no`, host x86_64 `libgem_run.so` skipped by arch check). Verified with Android SDK `build-tools/35.0.0/apksigner verify --verbose`: `Verifies`, `Verified using v2 scheme (APK Signature Scheme v2): true`, `Number of signers: 1`.
- **Builds:** cooked-only desktop (`-Druntime-importers=false`), Windows + template (`x86_64-windows`), Android full + template (`aarch64-linux-android`), Quest full + template (`-Dopenxr=true`), and Web full + template (`wasm32-emscripten -Dtemplate=true`).
- **Not tried:** running exported Windows, Android, Quest, or Web bundles on real target devices/browsers; Tier 2 `.yscript` → C99/Zig AOT (waits for YScript).

## Graphs and code that look and work as in other editors (2027-01-01)

**Graphs** (visual scripting and animation graph):
- The looks follow the sources of Godot 4.8 and Blender 5.3, and pictures of Unreal 5: shapes of nodes, headers, pins and wires, colors for each kind, grids and icons. `editor_graph_look.{h,c}` has them in one place for both graphs.
- Zoom goes from 5% to 231%. Far out, texts and fields that couldn't be read aren't drawn.
- **Reroutes**, as in Blender and Unreal: dots on a wire that lead it around nodes. They are saved with the layout: `[reroutes]` in `.yscript.graph`, and `reroutes` in `.y_anim_graph`. What a graph does never depends on them.
- **Arrange All Nodes** asks before it replaces the layout, and Undo brings it back.

**Script Code:**
- Colors by theme (`editor_code_look.{h,c}`): Godot's text editor in dark and light, Blender's, Visual Studio's for the Unreal look, and neon for Cyberpunk.
- **Fixed:** the completion list could not be used with the keyboard, because the text area took the keys first. A text area now asks a filter before it uses a key (`ui_text_keys_filter`).
- The shortcuts of Godot's script editor (`editor_code_keys.{h,c}`), and a bar to find, replace, rename, and go to a line or a function. The list is in [yscript.md](scripting/yscript.md#writing-it-as-text).
- While the code has the keys, F3, F9 and F10 are its own and don't open the performance overlay, the memory overlay and the profiler.

**Known limits:** no several carets, folding, bookmarks, switch for line wrapping, or evaluating of what is selected, which Godot has. Renaming works in one script only, and by name: a variable with the same name in another function is renamed too.

**Checked:** unit tests for reroutes, keys and the completion list, pictures of both graphs and the code in all looks, and by script with real keys in the running editor on Linux. **Not tried:** by a person, with fingers, on Windows, macOS and the web.
