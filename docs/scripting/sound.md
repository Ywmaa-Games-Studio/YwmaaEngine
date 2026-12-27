# Sound

Music, steps, a door that creaks. An [AudioSource](reference/components/AudioSource.md) on an entity plays a file, and you hear it from where the entity is. Your code only says when.

## Music and a waterfall, without code

You need the project of [First steps](first-steps.md), with its camera, and two sound files: `.wav`, `.flac`, `.ogg` or `.mp3`.

1. Put the files into the folder `assets/sounds` of your project.
2. In the Scene Tree, click `main`, press **+**, choose **Sound**, and name it `Music`.
3. In the Inspector, choose your music for `sound`. Switch on `Plays At Start` and `Looping`, and switch off `3D`: music is the same everywhere.
4. Add another **Sound**, name it `Waterfall`, and move it to the side: the first number of its `position`, to `5`. It gets the other file, `Plays At Start` and `Looping`. `3D` stays on.
5. Press **F5**. The waterfall is on your right.

The editor itself makes no sound. It shows two balls of lines around a sound that you select: up to the inner one it has its full volume (`min_distance`), and outside of the outer one it isn't heard (`max_distance`).

## An example with code

Add two more **Sounds** to `main`: `Bell` and `Coin`, each with a short file. These two don't play at the start.

- **Space** rings the bell.
- **C** takes the coin. It is gone at once, and is still heard.
- **M** pauses the music, or lets it go on.
- **Up** and **Down** make the waterfall louder and quieter.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "input/input.h"
#include "scene/scene_audio.h"
#include "scene/scene_tree.h"

static ENTITY_HANDLE music, waterfall, bell, coin;
static b8 is_paused;

static ENTITY_HANDLE find(const GAME* game, const char* name) {
    const SCENE_TREE* tree = game->tree;
    for (ENTITY_HANDLE entity = game->scene; entity_handle_is_valid(entity); entity = scene_tree_next(tree, game->scene, entity)) {
        const NAME_COMP* found = yworld_get(tree->world, entity, tree->name);
        if (found && found->name == yname_create(name)) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

static void coin_take(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    const AUDIO_SOURCE_COMP* source = yworld_get(tree->world, coin, tree->audio_source);
    const TRANSFORM_COMP* place = yworld_get(tree->world, coin, tree->transform);
    if (!source || !place) return;  // It was taken already.
    // A sound ends with its entity. This one belongs to none.
    scene_audio_play_once(game->audio, source, place->position);
    yworld_despawn(tree->world, coin);
}

static b8 start(GAME* game) {
    music = find(game, "Music");
    waterfall = find(game, "Waterfall");
    bell = find(game, "Bell");
    coin = find(game, "Coin");
    is_paused = false;
    return true;
}

static void update(GAME* game) {
    if (input_is_key_just_pressed(KEY_SPACE)) scene_audio_play(game->audio, bell);
    if (input_is_key_just_pressed(KEY_C)) coin_take(game);
    if (input_is_key_just_pressed(KEY_M)) {
        is_paused = !is_paused;
        scene_audio_pause(game->audio, music, is_paused);
    }

    // The values can be changed while it plays.
    AUDIO_SOURCE_COMP* source = yworld_get(game->tree->world, waterfall, game->tree->audio_source);
    if (!source) return;
    if (input_is_key_pressed(KEY_UP)) source->volume += game->delta_time;
    if (input_is_key_pressed(KEY_DOWN)) source->volume -= game->delta_time;
    if (source->volume < 0.0f) source->volume = 0.0f;
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update};
    return true;
}
```

## Choose how it plays

| You want | Do this |
|---|---|
| A sound that nobody can miss, such as a click in a menu | Switch off `3D` |
| Many shots after each other that don't cut each other off | `max_voices` = 4. With 1, it begins again each time |
| Steps that don't all sound the same | Change `pitch` a little before each one, such as 0.95 to 1.05 |
| An engine that gets faster | `Looping`, and change `pitch` while it plays |
| Something small that is only heard nearby | A smaller `max_distance` |
| Everything stops for a menu | `scene_audio_pause` with `ENTITY_HANDLE_INVALID`. Start the menu's own sounds after that |
| To know if it has ended | `scene_audio_is_playing` |

## Who hears it

The camera, and in VR the head. That is right for most games.

If the camera looks from high above or from behind, what is near the player can be far from the camera. Then give the player an [AudioListener](reference/components/AudioListener.md): it hears in place of the camera, and needs no code.

## Good to know

- **Nothing is heard:** is `Plays At Start` on, or does your code start it? Is the entity nearer than its `max_distance`? The Console tells if a file can't be read.
- **In the browser,** there is no sound before the first click or key.
- **Files for 3D:** one channel (mono) is enough. A stereo file is mixed to one there, because it comes from one point.
- **Another file:** a new `sound` is heard from the next `scene_audio_play` on.
- **Many sounds:** 64 are heard at once, 8 of them long ones such as music. If there are more, the loudest go first, and those that aren't 3D before all others. What is too far away keeps the time, so it goes on at the right place when you come near.

More: [Sound](reference/sound.md) has all functions.

Next: [Systems on several cores](systems.md).
