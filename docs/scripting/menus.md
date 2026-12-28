# Menus and score

A start menu, a score, a pause, and a screen at the end. Your code builds them with the engine's UI, the same that the editor is made of.

A whole game with all this is in the engine's folder: `games/gem_run`. Open its `project.yproj` in the editor.

## An example

A tiny game: press **Space** as often as you can in 10 seconds. **Escape** pauses it. It needs no entities, so any scene will do.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "input/input.h"
#include "ui/ui_widgets.h"

#include <stdio.h>

typedef enum E_SCREEN {
    SCREEN_START,
    SCREEN_PLAY,
    SCREEN_PAUSE,
    SCREEN_END,
} E_SCREEN;

static E_SCREEN screen;
static f32 seconds_left;
static i32 score, best;

static void screen_set(GAME* game, E_SCREEN wanted) {
    screen = wanted;
    game->is_paused = wanted != SCREEN_PLAY;
}

static void round_begin(GAME* game) {
    game_scene_change(game, 0);  // The scene as it was at the start.
    score = 0;
    seconds_left = 10.0f;
    screen_set(game, SCREEN_PLAY);
}

static b8 start(GAME* game) {
    best = 0;
    screen_set(game, SCREEN_START);
    return true;
}

// In every frame: what isn't built isn't there.
static void screen_build(GAME* game) {
    char text[64];
    UI_BOX* page = ui_box_begin("page", UI_BOX_FLAG_FLOATING);
    page->size[UI_AXIS_X] = page->size[UI_AXIS_Y] = UI_GROW(1);  // the whole window
    page->layout.axis = UI_AXIS_Y;
    page->layout.main_align = screen == SCREEN_PLAY ? UI_ALIGN_START : UI_ALIGN_CENTER;
    page->layout.cross_align = UI_ALIGN_CENTER;
    page->layout.gap = 12.0f;

    if (screen == SCREEN_START) ui_label("Press Space!")->style.font_size = 60.0f;
    if (screen != SCREEN_START) {
        snprintf(text, sizeof(text), "Score: %d   Time: %.0f", score, seconds_left);
        ui_label(text)->style.font_size = 30.0f;
    }
    if (screen == SCREEN_END) {
        snprintf(text, sizeof(text), "Best: %d", best);
        ui_label(text);
    }
    if (screen == SCREEN_PAUSE && ui_button("Go on")) screen_set(game, SCREEN_PLAY);
    if ((screen == SCREEN_START || screen == SCREEN_END) && ui_button("Play")) round_begin(game);
    if (screen != SCREEN_PLAY && ui_button("Quit")) game->quits = true;
    ui_box_end();
}

static void update(GAME* game) {
    if (screen == SCREEN_PLAY) {
        if (input_is_key_just_pressed(KEY_SPACE)) ++score;
        if (input_is_key_just_pressed(KEY_ESCAPE)) screen_set(game, SCREEN_PAUSE);
        seconds_left -= game->delta_time;
        if (seconds_left <= 0.0f) {
            seconds_left = 0.0f;
            if (score > best) best = score;
            screen_set(game, SCREEN_END);
        }
    }
    screen_build(game);
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update};
    return true;
}
```

## How the UI works

- **Build it in `update`, in every frame.** There are no objects that you make and remove. A button that you don't build in a frame is gone.
- **`ui_button` returns `true` in the frame in which it is clicked.** The text is also its name. Two buttons with the same text need something behind `##` that isn't shown: `"Buy##sword"`, `"Buy##shield"`.
- **Boxes hold other boxes:** `ui_row_begin` puts them beside each other, `ui_column_begin` below each other. `UI_BOX_FLAG_FLOATING` puts one over the rest of the window.
- **What was built last can be changed:** `ui_last_box()` gives it, after a button too, such as `ui_last_box()->size[UI_AXIS_X] = UI_FIXED(280);`.
- **Icons** are texts: `ui_label(UI_ICON_HEART)`, with `ui/ui_icons.h`.
- **Colors and sizes for everything:** change a `UI_THEME`, then `ui_theme_push(&theme)` before and `ui_theme_pop()` after it.

All widgets are in `ywmaa_ui/src/ui/ui_widgets.h`.

## Pause

`game->is_paused = true` stops the physics and the animations. Your `update` still runs, or nobody could end the pause, and so does the sound. While it is paused, `fixed_update` isn't called, and your systems get a `delta_time` of 0.

`game->delta_time` in `update` goes on, for a menu that moves. So count your game's own time only while it is played, as the example does.

## Start again, or another level

`game_scene_change(game, "res://scenes/level2.y_scene")` loads a scene, and removes the one that is there with all its entities. With `0` it is the same scene again, as it was at the start.

- Call it in `update`. After it, `game->scene` is the new scene, and every `ENTITY_HANDLE` from before is no longer valid. Look for your entities again.
- If the scene can't be loaded, it returns `false`, and the old one stays.
- `game->state` and your own variables stay as they are, such as a score that goes on in the next level.

## Keep the best score

`filesystem_write_file("user://best.txt", text, length)` from `io/filesystem.h` writes a file, and `filesystem_read_file` reads it. `user://` is a folder that belongs to the player, and has nothing to do with your project's folder. Free what you read with `yfree`.

## Good to know

- **The mouse:** a game that catches it with `input_mouse_lock(true)` has to give it back for a menu.
- **Without a window,** such as in a test or on a server, there is no UI. Then `game->render_scene` is 0, and your code shouldn't build any.
- **"undeclared function" or `ui_widgets.h` not found:** your `build.zig` is from an older version of [First steps](first-steps.md) and has no `ywmaa_ui/src`.
- **A gamepad in menus:** `ui_host_nav_begin("ywmaa_ui")` from `ui/ui_host.h` gives it to the menu: the left stick goes from button to button, and South presses. `ui_host_nav_end()` gives it back to the game.

More: [`GAME`](reference/game.md#game) and `game_scene_change` in the reference.

Next: [Systems on several cores](systems.md).
