# First steps

At the end of this page you have a game with a box in it, and code of your own that says hello.

## What you need

- The folder of YwmaaEngine on your computer.
- The Zig compiler, version 0.17. It also compiles C. Get it from [ziglang.org/download](https://ziglang.org/download/), and make sure that typing `zig version` in a terminal shows `0.17` and something.

Start the editor from a terminal, in the engine's folder:

```text
zig build editor
```

The first time takes some minutes.

## 1. Make a project

1. Choose **File > New Project...** On the start screen there is a button for it.
2. Make an empty folder named `my_game`, and choose it.

The editor opens the project with an empty scene. In the **Scene Tree** at the left is its only entity, `main`.

These pages are now in the pane **Help**, behind the view. To see both at once, drag its tab to the side of another pane.

## 2. Put something into the scene

A new entity goes below the one that is selected. So click `main` first, each time.

1. Click `main`, press **+** at the top of the Scene Tree, and choose **Mesh**. A box appears in the middle of the view.
2. Click `main`, press **+** and choose **Directional Light**. In the **Inspector** at the right, set the **X** of `rotation` to `-45`. Now the light shines down on the box.
3. Click `main`, press **+** and choose **Camera**. In the Inspector, set the **Z** of `position` to `5`. The camera is what the player sees, and it looks at the box from there.
4. Press **Ctrl+S** to save.

If something went wrong, **Ctrl+Z** takes it back. An entity in the wrong place can be dragged onto `main` in the Scene Tree.

Press **F5**. A window opens and shows the box. That is your game. Close the window, or press **Shift+F5**.

## 3. Write the code

Make two text files in the folder `my_game`, with any text editor. In the Help pane, the button **Copy** copies a whole file.

The first one is `build.zig`. It says how your code is built. **Change `/home/me/YwmaaEngine` to the engine's folder on your computer.** On Windows, write it with `/` too, such as `C:/YwmaaEngine`.

```zig file=build.zig
const std = @import("std");

pub fn build(b: *std.Build) void {
    // Where YwmaaEngine is on this computer.
    const engine = b.option([]const u8, "engine", "The folder of YwmaaEngine") orelse "/home/me/YwmaaEngine";

    const target = b.standardTargetOptions(.{});
    const library = b.addLibrary(.{
        .name = "my_game",
        .linkage = .dynamic,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = b.standardOptimizeOption(.{}),
            .link_libc = true,
        }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src" }) |folder| {
        library.root_module.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ engine, folder }) });
    }
    library.root_module.addCSourceFiles(.{ .files = &.{"src/my_game.c"}, .flags = &.{"-DYIMPORT"} });

    // The engine's functions are in the program that loads this library. Windows wants to know which one.
    library.linker_allow_shlib_undefined = true;
    if (target.result.os.tag == .windows) {
        for ([_][]const u8{ "engine.lib", "ywmaa_ui.lib" }) |name| {
            library.root_module.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ engine, "zig-out/lib", name }) });
        }
    }
    b.installArtifact(library);
}
```

The second one is `src/my_game.c`, in a new folder `src`:

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"

// Called once, when the game starts.
static b8 start(GAME* game) {
    (void)game;  // Not used yet.
    PRINT_INFO("Hello from my game!");
    return true;
}

// The editor and the game look for this function. Its name is the library's name and _create.
GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start};
    return true;
}
```

`b8` is a value that is `true` or `false`.

## 4. Build it

1. Open the pane **Project**. It is a tab next to the Scene Tree.
2. At **Game library**, type `my_game` and press Enter. The project now knows that it has code, and that `my_game` is its name. A yellow message says that it isn't built yet. That is right: you build it now.
3. Press **Ctrl+B**. This builds the code. The first time can take up to a minute.
4. Open the pane **Console**. At the end it says `[build] Done.`

If there is a red line with `error:`, it says what is wrong and in which line. Often it is the engine's folder in `build.zig`. See [Finding mistakes](finding-mistakes.md#the-code-doesnt-build).

## 5. Play it

Press **F5**. The window opens as before, and the Console now has this line:

```text
[game] [INFO]: Hello from my game!
```

That is your code. What starts with `[game]` comes from the running game, the rest is from the editor.

From now on it is always the same: change the code, press **Ctrl+B**, press **F5**.

## What is in the folder

| File | What it is |
|---|---|
| `project.yproj` | The project: its name, first scene, and game library |
| `assets/` | Scenes, models, pictures and sounds. In code, `res://` is this folder |
| `build.zig` | How your code is built |
| `src/my_game.c` | Your code. There can be more files: add them to the list in `build.zig` |
| `zig-out/`, `.zig-cache/`, `.ywmaa/` | Made by the programs. Don't put them into source control |

Next: [A first component](first-component.md).
