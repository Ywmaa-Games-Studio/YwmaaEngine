# Start, update and stop

Your library gives the engine some functions. The engine calls them at the right time.

| Function | When | In the editor too? |
|---|---|---|
| `types_register` | First, before a scene is loaded. Only register components here | Yes |
| `start` | Once, after the scene was loaded | No |
| `update` | In every frame | No |
| `fixed_update` | In every step of the [physics](physics.md): 60 times per second, whatever the frame rate is | No |
| `stop` | Once, at the end. The scene is still there | No |
| `unload` | Before the library goes, also when the editor loads a new one | Yes |

All of them are optional. Leave out what you don't need.

## An example

A round of 3 seconds. It counts the frames, and then the game ends by itself:

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"
#include "core/ymemory.h"

// Everything that the game has to remember, and that doesn't belong to an entity.
typedef struct ROUND {
    f32 seconds_left;
    u32 frames;
} ROUND;

static b8 start(GAME* game) {
    ROUND* round = yallocate(sizeof(ROUND), MEMORY_TAG_GAME);
    if (!round) return false;  // The game doesn't start.
    *round = (ROUND){.seconds_left = 3.0f};
    game->state = round;
    PRINT_INFO("The round begins.");
    return true;
}

static void update(GAME* game) {
    ROUND* round = game->state;
    ++round->frames;
    round->seconds_left -= game->delta_time;
    if (round->seconds_left <= 0.0f) game->quits = true;  // This was the last frame.
}

static void stop(GAME* game) {
    ROUND* round = game->state;
    PRINT_INFO("The round is over after %u frames.", round->frames);
    yfree(round);
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update, .stop = stop};
    return true;
}
```

Press **Ctrl+B**, then **F5**. After 3 seconds the window closes, and the Console has both lines.

## What you get: GAME

Each function gets a pointer to the same [`GAME`](reference/game.md#game).

| | |
|---|---|
| `game->tree` | The running scene: [Scenes and entities](scenes.md) |
| `game->scene` | The first entity of the scene |
| `game->delta_time` | Seconds since the last frame. In `fixed_update`, the seconds of a step |
| `game->time`, `game->frame` | Seconds and frames since the start |
| `game->quits` | Set it to `true` to end the game |
| `game->is_paused` | Set it to `true` and physics and animations stand still: [Pause](menus.md#pause) |
| `game->scene_path` | The file of the scene. `game_scene_change` goes to [another one](menus.md#start-again-or-another-level), or starts it again |
| `game->state` | Yours. A good place for a pointer to your own data |
| `game->schedule` | [Systems on several cores](systems.md) |
| `game->physics` | [Physics](physics.md): pushing, areas and rays |
| `game->fixed_schedule`, `game->step` | [Systems in each step](systems.md#systems-in-each-step), and how many steps there were |
| `game->camera`, `game->render_scene` | What draws the scene. They are 0 in a test or on a server |

## What happens in a frame

1. Your `update`.
2. Your systems, if there are some.
3. The physics, in none, one or several steps: your `fixed_update`, then the bodies move.
4. The engine brings everything that moved to where it is drawn, also what is below it in the Scene Tree.
5. The picture is drawn. So what you move is seen in the same frame.

## Good to know

- **Use `game->state`** rather than global variables for what changes while playing. Then nothing is left over from the last round.
- **What you make in `start`, free in `stop`.** Entities are the exception: they go with the scene.
- **`stop` isn't called after a crash.** Save what is important earlier.
- **If `start` returns `false`,** the game ends right away, and `stop` isn't called.

Next: [Input](input.md).
