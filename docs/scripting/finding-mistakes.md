# Finding mistakes

## Look at the Console first

The pane **Console** has everything: what the editor says, what the compiler says (`[build]`) and what the running game says (`[game]`). You can show only errors, or search. The game's messages are also in the file `.ywmaa/play.log` of your project.

## Messages and lines

Two things help most: write a message, and draw lines into the world. This component does both. `ALARM` watches another entity, shows its range as a circle, and tells when the other one comes in:

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"
#include "math/ymath.h"
#include "renderer/debug_lines.h"
#include "scene/scene_tree.h"

typedef struct ALARM {
    ENTITY_HANDLE target;
    f32 range;
    b8 is_inside;
} ALARM;
YPROPERTY_STRUCT(ALARM, ((ALARM){.range = 3.0f}),
    YPROPERTY_ENTITY_HANDLE(ALARM, target, YPROP_ALL, .tooltip = YHELP("Who is watched")),
    YPROPERTY_F32(ALARM, range, YPROP_ALL, .tooltip = YHELP("In meters"), .min = 0.0));

static COMPONENT_ID alarm_type;

static b8 types_register(struct YWORLD* world) {
    alarm_type = yworld_component_register(world, &COMPONENT_DESC_OF(ALARM,
        .description = YHELP("Tells when another entity comes near."),
        .properties = YSTRUCT_OF(ALARM)));
    return alarm_type != COMPONENT_ID_INVALID;
}

static void update(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {alarm_type, tree->transform}});
    while (yquery_next(&query)) {
        ALARM* alarms = yquery_column(&query, alarm_type);
        const TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            const TRANSFORM_COMP* target = yworld_get(tree->world, alarms[i].target, tree->transform);
            if (!target) continue;  // Nobody was chosen, or they are gone.

            const f32 distance = Vector3_distance(transforms[i].position, target->position);
            const b8 is_inside = distance < alarms[i].range;
            if (is_inside && !alarms[i].is_inside) PRINT_INFO("Somebody is near: %.2f meters.", distance);
            alarms[i].is_inside = is_inside;

            // Red while somebody is inside, otherwise green. Lines last one frame, so draw them in every frame.
            const DEBUG_LINE_STYLE style = {.color = is_inside ? (Vector4){1, 0, 0, 1} : (Vector4){0, 1, 0, 1}, .width = 3.0f};
            debug_circle(transforms[i].position, Vector3_up(), alarms[i].range, &style);
            debug_line(transforms[i].position, target->position, &style);
        }
    }
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .update = update};
    return true;
}
```

To try it, press **Ctrl+B**, add **ALARM** to the box, and choose another entity at `target`. Press **F5**. The circle lies flat, so lift the camera and turn it down a bit, or you see it only as a line.

Messages work like `printf` in C: `%f` is a number with a point, `%d` a whole number, `%s` a text. There is `PRINT_ERROR`, `PRINT_WARNING`, `PRINT_INFO` and `PRINT_DEBUG`. Don't write one in every frame, or you find nothing.

More shapes: [Lines for finding mistakes](reference/debug-lines.md).

## How fast it runs

**F3** shows it in the top right corner, first only the frame rate, then everything, then nothing again. It works in a game that you play and in the editor's Viewport, where the button with the gauge does the same. The game itself needs no code for it.

| Line | What it tells |
|---|---|
| FPS, Frame | How many pictures there were in a second, and how long one took, with all waiting. With VSync it can't be more than your screen shows |
| The bars | The last 120 pictures. The top is 50 ms, and longer ones are cut off. The line is at 16.7 ms, which is 60 a second. High bars are what one feels as stutter |
| Slowest, 1% low | The slowest picture of the last 480, and the frame rate of the slowest hundredth |
| CPU: game and UI | Your code, physics, animations and menus. If this is high, look at your `update` |
| CPU: drawing | Telling the graphics card what to draw. Many draw calls make it high |
| CPU: other threads | How busy the threads are that help |
| GPU | The graphics card's own time, and its parts. In the editor only the whole |

A dash means that there is nothing to tell, such as no shadows that had to be drawn again. The numbers are averages, and change twice a second.

To start with it: `ywmaa --run my_game --performance=detailed`, or `fps`. While it is shown, the editor draws all the time, so hide it again on a battery.

A game can choose it from its own menu, move it to another corner, or keep F3 for itself: [Performance](reference/performance.md).

## The code doesn't build

The first line with `error:` counts. The others are often only because of it. It begins with the file and the line: `src/my_game.c:12:5: error: ...` A double-click on it opens your text editor there.

| Message | What to do |
|---|---|
| `'core/game_lib.h' file not found` | The engine isn't where `.ywmaa/engine.txt` says. Open the project in the editor again: it writes the file. If the Console says that it doesn't find the engine, write its folder into the file |
| `There is no Zig, or the project has no build.zig.` | `build.zig` has to be next to `project.yproj`. Or the editor doesn't find Zig: write `zig = "/folder/zig"` under `[editor]` in `.ywmaa/local.cfg` |
| `use of undeclared identifier` or `call to undeclared function` | A typing mistake, or an `#include` is missing. The [reference](reference/README.md) says which one for each function |
| Something in `build.zig` itself | Look at the version: `zig version` has to say 0.17 |

A build that failed changes nothing: the editor goes on with the last library that worked.

## The library isn't loaded

The pane **Project** says why, below **Game library**.

| Message | What to do |
|---|---|
| It isn't found | The name there has to be the `.name` in `build.zig`. Press **Ctrl+B** |
| `it has no function 'my_game_create'` | The function's name is the library's name and `_create` |
| `it was built for version ...` | The engine is newer. Press **Ctrl+B** |
| `it has a component type with the name of one of the engine's` | Give your component another name |

## It runs, but nothing happens

- **Nothing moves:** is the component on the entity? Did you save after adding it? Was `tree->dirty` set after the change? See [Scenes and entities](scenes.md#tell-the-engine-what-you-changed).
- **The old code runs:** press **Ctrl+B** before **F5**, and look for errors.
- **The picture is black:** the scene needs a light, and a camera that looks at something.
- **It is faster on another computer:** multiply by `game->delta_time`.
- **A query finds nothing:** all components in `.with` have to be on the same entity.

## The game crashes

The editor stays open, and nothing is lost there. A red message says what happened, such as `It crashed: ... member access within null pointer of type 'TRANSFORM_COMP'`.

To find the line, open the **Console** and search for `my_game.c`. You get something like `./src/my_game.c:27:13: ... in update`: line 27, in the function `update`. The first one counts, the others only led there.

`null pointer`, or `Segmentation fault` at an address near 0, means that a pointer was 0. Usually it is from `yworld_get`: look at what it returns before you use it.

## Stop it and look inside

With a debugger you can stop the game at a line and look at every value. Start the game without the editor. In the engine's folder:

```text
gdb --args zig-out/bin/ywmaa --run /home/me/my_game
```

Then type `break my_game.c:40` to stop in line 40, answer `y`, and type `run`. In an editor such as Visual Studio Code, use the same program and `--run` with your project's folder as its argument.

## Test it without a window

A test can load your scene and call your code, much faster than you can play: [Running a game without a window](reference/running-without-a-window.md).

Next: [The same in Zig](zig.md), or back to the [overview](README.md).
