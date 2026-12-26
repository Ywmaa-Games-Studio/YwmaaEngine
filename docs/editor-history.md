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
