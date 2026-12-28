# The game's library

`GAME_LIB`, what the engine calls, and `GAME`, what it gives you.

```c
#include "core/game_lib.h"
```

A project's own library: its component types, for the editor and the game, and the game's code, which only runs while it is played ([`core/game_run.h`](running-without-a-window.md)). project.yproj names the library (\[plugins\] `game_lib` = "`my_game`"), and the editor loads it again whenever it was built.

```c
typedef struct SPINNER {
    f32 speed;
} SPINNER;
YPROPERTY_STRUCT(SPINNER, ((SPINNER){.speed = 1.0f}), YPROPERTY_F32(SPINNER, speed, YPROP_ALL));

static COMPONENT_ID spinner;

static b8 types_register(struct YWORLD* world) {
    spinner = yworld_component_register(world, &COMPONENT_DESC_OF(SPINNER, .properties = YSTRUCT_OF(SPINNER)));
    return spinner != COMPONENT_ID_INVALID;
}

// Every frame, simple and one after the other.
static void update(GAME* game) {
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {spinner, game->tree->transform}});
    while (yquery_next(&query)) {
        const SPINNER* spinners = yquery_column(&query, spinner);
        TRANSFORM_COMP* places = yquery_column(&query, game->tree->transform);
        for (u32 i = 0; i < query.count; ++i) places[i].rotation = turned(places[i].rotation, spinners[i].speed * game->delta_time);
        yquery_tag_add(&query, game->tree->dirty);
    }
    if (input_is_key_just_pressed(KEY_ESCAPE)) game->quits = true;
}

// Named like the library.
GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .update = update};
    return true;
}
```

What should run on several cores goes into `game->schedule` in `start`, as systems that say what they read and write ([`core/plugin_schedule.h`](systems.md)). They can be mixed with `update`:

```c
static b8 start(GAME* game) {
    return plugin_schedule_handle_is_valid(plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "spinners_turn", .stage = STAGE_PRE_PHYSICS, .fn = spinners_turn,
        .reads = {spinner}, .writes = {game->tree->transform, game->tree->dirty}}));
}
```

What has to do with physics belongs into `fixed_update`, or as systems into `game->fixed_schedule`. Both run once per step of the physics, 60 times per second whatever the frame rate is, so the game plays the same on every computer:

```c
static void fixed_update(GAME* game) {
    u32 count;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].kind == PHYSICS_EVENT_ENTER) scene_physics_impulse_add(game->physics, events[i].body, (Vector3){0.0f, 5000.0f, 0.0f});
    }
}
```

The project's build.zig makes a dynamic library with this name, with the engine's src folder as an include path and `linker_allow_shlib_undefined = true`: the engine's functions are those of the program that loads it. `zig build` puts it into zig-out/lib (zig-out/bin on Windows), where the editor looks. A library that was built somewhere else goes into `bin/<system>`, such as `bin/x86_64-linux`.

What a reload in the editor keeps: all properties, found by their names, with the same rules as files ([`core/yreflect.h`](properties.md)). A type that isn't registered anymore stays with its entities and in the scene's file until somebody removes it.

### GAME_LIB_API_VERSION

```c
#define GAME_LIB_API_VERSION 2
```

Rises when older libraries can't be used anymore. New members at the end don't need that.

### GAME_LIB_API_VERSION_OLDEST

```c
#define GAME_LIB_API_VERSION_OLDEST 2
```

### GAME

```c
typedef struct GAME {
    // The running world, with the scene in it. More scenes can be added with scene_file_load.
    struct SCENE_TREE* tree;
    // The first entity of the scene that the game started with.
    ENTITY_HANDLE scene;
    // What draws the tree. 0 on a server, or in a test.
    struct RENDER_SCENE* render_scene;
    // What the player sees. It follows the scene's active Camera, if there is one. 0 if nothing is drawn.
    struct Camera* camera;
    // Systems that run on several cores, every frame after `update`. Their context's frame_user_data is this GAME.
    struct PLUGIN_SCHEDULE* schedule;
    // Seconds since the last frame, or in a step the seconds per step, and since the start.
    f32 delta_time;
    f64 time;
    u64 frame;
    // Set it to end the game after this frame.
    b8 quits;
    // The library's own.
    void* state;
    // What makes bodies fall, and tells who is in an area (scene/scene_physics.h).
    struct SCENE_PHYSICS* physics;
    // Systems that run on several cores in every step of the physics, after `fixed_update`: STAGE_INPUT and
    // STAGE_PRE_PHYSICS before the bodies move, all other stages after that.
    struct PLUGIN_SCHEDULE* fixed_schedule;
    // How many steps there have been.
    u64 step;
    // Plays the AudioSources (scene/scene_audio.h): scene_audio_play(game->audio, entity).
    struct SCENE_AUDIO* audio;
    // Plays the Animators (scene/scene_animation.h): scene_animation_play(game->animation, entity, "Walk", true, 0.2f).
    struct SCENE_ANIMATION* animation;
    // Set it for a menu: bodies, characters and animations stand still, and `fixed_update` isn't called. `update` goes on, with
    // the real delta_time, and so do sounds (scene_audio_pause). Systems in game->schedule run with a delta_time of 0.
    b8 is_paused;
    // The file that `scene` was loaded from.
    char scene_path[VFS_PATH_MAX];
} GAME;
```

The game while it is played. The same one from `start` to `stop`.

### game_scene_change

```c
b8 game_scene_change(GAME* game, const char* path);
```

Puts another scene in the place of `game->scene`: the next level, or the same one from its beginning. Everything below the old one is gone, so handles of its entities find nothing anymore. `state`, the schedules and scenes that were added without a parent stay. Call it in `update`, not while a query runs. `start` isn't called again.

- `path`: Such as "res://`scenes/level_2.y_scene`". 0: the one that `game->scene` came from.

**Returns:** False, with the reason in the log, if it can't be loaded. Then the old one stays.

### GAME_LIB

```c
typedef struct GAME_LIB {
    // GAME_LIB_API_VERSION, as the library was compiled with.
    u32 api_version;
    // Optional: registers the component types in a world. Called for each world that the editor makes, also for some that it
    // only tries this with, so it can't expect to be called once. The last call is for the scene that is open. False: it
    // didn't work, and the editor goes on with the library it had.
    b8 (*types_register)(struct YWORLD* world);
    // Optional: before the library goes. Its types aren't used anymore.
    void (*unload)(void);
    // The game's code. All of it is optional, and the editor never calls it.
    // After the scene was loaded, before the first frame. False: the game can't start, `stop` isn't called.
    b8 (*start)(GAME* game);
    // Every frame, before the systems of game->schedule. What moved is drawn in the same frame.
    void (*update)(GAME* game);
    // At the end, while everything is still there. Not after a crash.
    void (*stop)(GAME* game);
    // In every step of the physics, before the bodies move: 60 times per second, whatever the frame rate is, so several
    // times in a long frame and not at all in a short one. Push bodies here, and look at what happened in the last step.
    void (*fixed_update)(GAME* game);
} GAME_LIB;
```
