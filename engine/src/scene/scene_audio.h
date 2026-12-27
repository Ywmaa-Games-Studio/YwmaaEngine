#pragma once
// The sounds of a SCENE_TREE: its AudioSource components are heard (builtin_components.h). It is beside the tree, as the physics are
// (scene_physics.h), and core/game_run.h runs it for a game. An editor has none.
//
//     SCENE_AUDIO* audio = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = tree, .camera = camera});
//
//     // Every frame, after scene_tree_update.
//     scene_audio_update(audio, delta_time);
//
//     // From the game's code, for an entity with an AudioSource:
//     scene_audio_play(audio, door);
//
// - What was started is heard from the next update on. The values of an AudioSource can be changed while it plays, without the tag
//   tree->dirty. Only another `sound` waits for the next scene_audio_play.
// - The camera listens, or in VR the head. An active AudioListener listens in its place.
// - The mixer has room for 64 voices, and 8 of them can be music or other long files (YAUDIO_CONFIG). A scene can have many more
//   sources: those that are too far away to be heard only keep the time, and go on at the right place when they are near. If
//   there still isn't enough room, the loudest are heard, and sounds that aren't 3D go first.
// - Without an audio device, or built with -Daudio=none, sounds still begin and end at the right time.
//
// Everything here is for one thread at a time.

#include "scene_tree.h"

typedef struct SCENE_AUDIO SCENE_AUDIO;

typedef struct SCENE_AUDIO_CONFIG {
    /** @brief It has to outlive the sounds. */
    SCENE_TREE* tree;
    /** @brief Who listens if there is no AudioListener. In VR, it is where the room is, and the head is in there. 0: the world's origin. */
    struct Camera* camera;
    /** @brief The output isn't opened for the first sound: whoever made this does it, or mixes into memory (audio/yaudio.h), as tests do. */
    b8 leaves_output_closed;
} SCENE_AUDIO_CONFIG;

/** @brief 0 if there is no memory. */
YAPI SCENE_AUDIO* scene_audio_create(const SCENE_AUDIO_CONFIG* config);
/** @brief Before scene_tree_destroy. Everything it plays ends. */
YAPI void scene_audio_destroy(SCENE_AUDIO* audio);
/** @brief One frame, after scene_tree_update. Not while a query runs. */
YAPI void scene_audio_update(SCENE_AUDIO* audio, f32 delta_time);

/**
 * @brief Plays the entity's AudioSource from the beginning. If it plays already, more of it are heard at once, up to its
 * `max_voices`: then the oldest one ends. It ends with the entity.
 * @returns False if it has no AudioSource, or that has no sound.
 */
YAPI b8 scene_audio_play(SCENE_AUDIO* audio, ENTITY_HANDLE entity);
/**
 * @brief Plays a sound to its end that belongs to no entity, such as for a coin that goes away when it is taken. It doesn't loop.
 * @param source How to play it: often a copy of an entity's AudioSource, or AUDIO_SOURCE_COMP_DEFAULT with another `sound`.
 * @param position In the world. Ignored if it isn't 3D.
 */
YAPI b8 scene_audio_play_once(SCENE_AUDIO* audio, const AUDIO_SOURCE_COMP* source, Vector3 position);
/** @brief Ends everything that the entity plays. False if that is nothing. */
YAPI b8 scene_audio_stop(SCENE_AUDIO* audio, ENTITY_HANDLE entity);
/**
 * @brief Stops the time for what the entity plays now, or lets it go on from there. What is started later isn't paused.
 * @param entity ENTITY_HANDLE_INVALID: everything, such as for a menu. The menu's own sounds can be started after that.
 */
YAPI void scene_audio_pause(SCENE_AUDIO* audio, ENTITY_HANDLE entity, b8 is_paused);
/** @brief Also true while it is paused or too far away to be heard. */
YAPI b8 scene_audio_is_playing(const SCENE_AUDIO* audio, ENTITY_HANDLE entity);

typedef struct SCENE_AUDIO_STATS {
    /** @brief Sounds that play, also those that nobody hears. */
    u32 playing;
    /** @brief Those that the mixer has. */
    u32 heard;
} SCENE_AUDIO_STATS;

YAPI SCENE_AUDIO_STATS scene_audio_stats(const SCENE_AUDIO* audio);

/** @brief How loud a source is at a distance in meters, without its volume: 1 at its min_distance, 0 from its max_distance on. */
YAPI f32 scene_audio_falloff(const AUDIO_SOURCE_COMP* source, f32 distance);
