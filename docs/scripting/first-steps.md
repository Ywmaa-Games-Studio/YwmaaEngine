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
2. At **Name**, type `My Game`.
3. At **Folder**, choose where the project's own folder goes. The window shows its name below: `my_game`.
4. At **Code**, leave **C**. This guide uses it. For Zig see [The same in Zig](zig.md), and with **No Code** you can add it later.
5. Press **Create**.

The editor opens the project with an empty scene, and builds its first code at once. The first time can take up to a minute. In the **Scene Tree** at the left is the scene's only entity, `main`.

These pages are now in the pane **Help**, behind the view. To see both at once, drag its tab to the side of another pane.

## 2. Put something into the scene

A new entity goes below the one that is selected. So click `main` first, each time.

1. Click `main`, press **+** at the top of the Scene Tree, and choose **Mesh**. A box appears in the middle of the view.
2. Click `main`, press **+** and choose **Directional Light**. In the **Inspector** at the right, set the **X** of `rotation` to `-45`. Now the light shines down on the box.
3. Click `main`, press **+** and choose **Camera**. In the Inspector, set the **Z** of `position` to `5`. The camera is what the player sees, and it looks at the box from there.
4. Press **Ctrl+S** to save.

If something went wrong, **Ctrl+Z** takes it back. An entity in the wrong place can be dragged onto `main` in the Scene Tree.

Press **F5**. A window opens and shows the box. That is your game. Close the window, or press **Shift+F5**.

## 3. Look at the code

Open the pane **Asset Browser**. At its left are two folders: **Assets** with scenes, models and pictures, and **Code** with your code. Click **Code**, open `src`, and double-click `my_game.c`. It opens in your text editor:

```c file=src/my_game.c
#include "ywmaa.h"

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

`b8` is a value that is `true` or `false`. In the Help pane, the button **Copy** copies a whole file.

If it opens in the wrong program, choose another one at **Tools > Text Editor for Code**.

`build.zig`, next to `src`, says how your code is built. You don't have to change it: it compiles every C file in `src`. To add one, right-click in the Asset Browser there and choose **New C File**.

## 4. Change it and build it

1. Change the text `Hello from my game!` to something of your own, and save the file in your text editor.
2. In the editor, press **Ctrl+B**. This builds the code.
3. Open the pane **Console**. At the end it says `[build] Done.`

If there is a red line with `error:`, it says what is wrong and in which line. Double-click it, and your text editor opens at that line. See [Finding mistakes](finding-mistakes.md#the-code-doesnt-build).

## 5. Play it

Press **F5**. The window opens as before, and the Console now has this line, with your text:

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
| `.clangd`, `.vscode/c_cpp_properties.json` | Tells C language servers (`clangd`, VS Code) to read `.ywmaa/compile_commands.json` and `.ywmaa/compile_flags.txt`, so autocomplete works automatically |
| `src/my_game.c` | Your code. There can be more files and folders in `src/` |
| `zig-out/`, `.zig-cache/`, `.ywmaa/` | Made by the programs. Don't put them into source control. The editor writes `.ywmaa/engine.txt` (so `build.zig` finds the engine) and, for C projects, `.ywmaa/compile_flags.txt` and `.ywmaa/compile_commands.json` (for autocomplete) |

Next: [A first component](first-component.md).
