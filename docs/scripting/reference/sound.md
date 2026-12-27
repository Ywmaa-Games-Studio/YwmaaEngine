# Sound

Play the sounds of entities, or one that belongs to none.

```c
#include "scene/scene_audio.h"
```

The sounds of a [`SCENE_TREE`](scene-tree.md#scene_tree): its AudioSource components are heard ([`builtin_components.h`](components-in-code.md)). It is beside the tree, as the physics are ([`scene_physics.h`](physics.md)), and [`core/game_run.h`](running-without-a-window.md) runs it for a game. An editor has none.

```c
SCENE_AUDIO* audio = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = tree, .camera = camera});

// Every frame, after scene_tree_update.
scene_audio_update(audio, delta_time);

// From the game's code, for an entity with an AudioSource:
scene_audio_play(audio, door);
```


- What was started is heard from the next update on. The values of an AudioSource can be changed while it plays, without the tag `tree->dirty`. Only another `sound` waits for the next [`scene_audio_play`](#scene_audio_play).
- The camera listens, or in VR the head. An active AudioListener listens in its place.
- The mixer has room for 64 voices, and 8 of them can be music or other long files (`YAUDIO_CONFIG`). A scene can have many more sources: those that are too far away to be heard only keep the time, and go on at the right place when they are near. If there still isn't enough room, the loudest are heard, and sounds that aren't 3D go first.
- Without an audio device, or built with -Daudio=none, sounds still begin and end at the right time.

Everything here is for one thread at a time.

### scene_audio_play

```c
b8 scene_audio_play(SCENE_AUDIO* audio, ENTITY_HANDLE entity);
```

Plays the entity's AudioSource from the beginning. If it plays already, more of it are heard at once, up to its `max_voices`: then the oldest one ends. It ends with the entity.

**Returns:** False if it has no AudioSource, or that has no sound.

### scene_audio_play_once

```c
b8 scene_audio_play_once(SCENE_AUDIO* audio, const AUDIO_SOURCE_COMP* source, Vector3 position);
```

Plays a sound to its end that belongs to no entity, such as for a coin that goes away when it is taken. It doesn't loop.

- `source`: How to play it: often a copy of an entity's AudioSource, or [`AUDIO_SOURCE_COMP_DEFAULT`](components-in-code.md#audio_source_comp_default) with another `sound`.
- `position`: In the world. Ignored if it isn't 3D.

### scene_audio_stop

```c
b8 scene_audio_stop(SCENE_AUDIO* audio, ENTITY_HANDLE entity);
```

Ends everything that the entity plays. False if that is nothing.

### scene_audio_pause

```c
void scene_audio_pause(SCENE_AUDIO* audio, ENTITY_HANDLE entity, b8 is_paused);
```

Stops the time for what the entity plays now, or lets it go on from there. What is started later isn't paused.

- `entity`: `ENTITY_HANDLE_INVALID`: everything, such as for a menu. The menu's own sounds can be started after that.

### scene_audio_is_playing

```c
b8 scene_audio_is_playing(const SCENE_AUDIO* audio, ENTITY_HANDLE entity);
```

Also true while it is paused or too far away to be heard.

### SCENE_AUDIO_STATS

```c
typedef struct SCENE_AUDIO_STATS {
    // Sounds that play, also those that nobody hears.
    u32 playing;
    // Those that the mixer has.
    u32 heard;
} SCENE_AUDIO_STATS;
```

### scene_audio_stats

```c
SCENE_AUDIO_STATS scene_audio_stats(const SCENE_AUDIO* audio);
```

### scene_audio_falloff

```c
f32 scene_audio_falloff(const AUDIO_SOURCE_COMP* source, f32 distance);
```

How loud a source is at a distance in meters, without its volume: 1 at its `min_distance`, 0 from its `max_distance` on.
