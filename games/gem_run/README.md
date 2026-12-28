# Gem Run

A small, complete third-person game, made in the editor: collect 11 gems, keep away from what is red, and reach the gate.

- **Play it:** `zig build` in the engine's folder, then `zig build` in this one, then `zig-out/bin/ywmaa --run games/gem_run/project.yproj` in the engine's folder.
- **Change it:** open `project.yproj` in the editor. **Ctrl+B** builds its code, **F5** plays it.
- **Keys:** WASD or the arrows, mouse, Space, Escape. Gamepad: left and right stick, South, Start.

| | |
|---|---|
| `assets/scenes/main.y_scene` | The level. Everything in it was placed with the editor |
| `assets/scenes/Gem.y_scene`, `Slider.y_scene` | A gem and a red block that goes to and fro. The level has several of each, with their own places and speeds |
| `src/level.c` | The components of the Inspector (`PLAYER`, `GEM`, `HAZARD`, `MOVER`, `SPINNER`, `GOAL`, `CHECKPOINT`), and what moves by itself |
| `src/player.c` | Walking, jumping, being hit, the animations and the camera |
| `src/menu.c` | All screens, and what is shown while playing |
| `src/gem_run.c` | The rules: score, lives, pause, winning and losing, and the best score |

**Another level** needs no code: a scene with one `PLAYER`, some `GEM` and a `GOAL`, chosen as the entry scene in the Project pane.

`zig build test-games` in the engine's folder plays it to the end without a window.

## Where things are from

- `Rogue.glb`: [KayKit](https://github.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0) by Kay Lousberg, CC0. See [its license](assets/models/Rogue_license.txt).
- The sounds and the music were made by a script for this game. CC0, too.
