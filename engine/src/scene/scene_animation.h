#pragma once
// The animations of a SCENE_TREE: its Animator components move the joints of the models beside them (builtin_components.h). It is
// beside the tree, as the physics and the sounds are, and core/game_run.h runs it for a game.
//
//     SCENE_ANIMATION* animation = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = tree, .render_scene = render_scene, .audio = audio});
//
//     // Every frame, after scene_tree_update and before scene_audio_update.
//     scene_animation_update(animation, delta_time);
//
//     // From the game's code, for an entity with an Animator and a MeshInstance:
//     scene_animation_play(animation, hero, "Walk", true, 0.2f);
//
// - An entity plays one clip. Starting another one can fade into it: the one before goes on until it is gone, but its events don't
//   count anymore.
// - A clip that is played before the model is loaded begins when it is there.
// - Each event is told once, however long a frame is, also when the clip loops, plays backwards or changes its direction.
// - Without a renderer, everything works but drawing: times, events, and where joints are.
//
// Programs that do something of their own with animations, such as an editor for them:
// - scene_animation_clips_set plays clips made in code (systems/animation_clip.h), and scene_animation_time_set shows any time.
// - scene_animation_pose_callback_set changes each pose before it is drawn, such as for a hand that holds on to something.
// - scene_animation_skeleton_get, _pose_get and _joint_matrix_get tell what the model has, and where everything is.
// - Without scenes: systems/animation_system.h, and render_scene_instance_pose_set for drawing.
//
// Everything here is for one thread at a time.

#include "scene_tree.h"
#include "systems/animation_clip.h"
#include "systems/animation_system.h"

typedef struct SCENE_ANIMATION SCENE_ANIMATION;

typedef struct SCENE_ANIMATION_CONFIG {
    /** @brief It has to outlive the animations. Only one SCENE_ANIMATION can be beside it. */
    SCENE_TREE* tree;
    /** @brief The one that draws the tree. 0: nothing is drawn. */
    struct RENDER_SCENE* render_scene;
    /** @brief Plays the sounds of events. It has to outlive the animations. 0: they are silent. */
    struct SCENE_AUDIO* audio;
    /** @brief Nothing plays by itself, for an editor. */
    b8 ignores_plays_at_start;
} SCENE_ANIMATION_CONFIG;

/** @brief 0 if there is no memory, or the tree has one already. */
YAPI SCENE_ANIMATION* scene_animation_create(const SCENE_ANIMATION_CONFIG* config);
/** @brief Before scene_tree_destroy. The models stand as they were made. */
YAPI void scene_animation_destroy(SCENE_ANIMATION* animation);
/** @brief One frame, after scene_tree_update. Not while a query runs. */
YAPI void scene_animation_update(SCENE_ANIMATION* animation, f32 delta_time);

/**
 * @brief Plays a clip from its beginning, or with a speed below 0 from its end. The same looping one goes on if it plays already,
 * so this can be called in every frame: "walk while the key is down".
 * @param clip Its name in the model. 0 or "": that of the Animator, and if it has none either, the model's first.
 * @param is_looping From the beginning again after the end. Without, it stands still at its end (scene_animation_has_ended).
 * @param fade_seconds How long it takes to go over from what plays now. 0: at once. The speed doesn't change that.
 * @returns False if the entity has no Animator or no model, or the model is loaded and has no such clip.
 */
YAPI b8 scene_animation_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, b8 is_looping, f32 fade_seconds);
/** @brief Goes back to how the model was made. False if nothing was played. */
YAPI b8 scene_animation_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 fade_seconds);
/**
 * @brief Stops the time for an entity, or lets it go on. Playing another clip lets it go on too.
 * @param entity ENTITY_HANDLE_INVALID: all that play now, such as for a menu.
 */
YAPI void scene_animation_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused);
/** @brief Jumps to a time in the clip, in seconds. What it jumps over isn't told as events. */
YAPI b8 scene_animation_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds);

/**
 * @brief Whether a clip plays and hasn't ended. Also true while it is paused, or waits for its model.
 * @param clip 0: any.
 */
YAPI b8 scene_animation_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip);
/** @brief Whether the last clip came to its end, and nothing was played after it. */
YAPI b8 scene_animation_has_ended(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);

typedef struct SCENE_ANIMATION_STATE {
    /** @brief The clip that plays, or stands at its end. YNAME_NONE: none. */
    yname clip;
    /** @brief In seconds. */
    f32 time;
    /** @brief Of the whole clip. 0 while the model is loading. */
    f32 duration;
    /** @brief How far it has come from the clip before, from 0 to 1. */
    f32 fade;
    b8 is_looping;
    b8 is_paused;
    b8 has_ended;
    /** @brief It waits for the model. */
    b8 is_loading;
} SCENE_ANIMATION_STATE;

/** @brief All about what plays. False if the entity has no Animator. */
YAPI b8 scene_animation_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ANIMATION_STATE* out_state);

//START Events
typedef enum E_SCENE_ANIMATION_EVENT {
    SCENE_ANIMATION_EVENT_MARK,   // One of the clip's own, such as a step.
    SCENE_ANIMATION_EVENT_ENDED,  // A clip that doesn't loop came to its end. After its marks.
} E_SCENE_ANIMATION_EVENT;

typedef struct SCENE_ANIMATION_EVENT {
    E_SCENE_ANIMATION_EVENT kind;
    ENTITY_HANDLE entity;
    yname clip;
    /** @brief What the mark is called. YNAME_NONE for ENDED. */
    yname name;
    /** @brief Where it is in the clip, in seconds. */
    f32 time;
} SCENE_ANIMATION_EVENT;

/**
 * @brief What happened in the last scene_animation_update, for each entity in its order. In a game, read them in `update`, which
 * sees each one once. `fixed_update` can run several times or not at all in a frame.
 * @returns A list that stays until the next update.
 */
YAPI const SCENE_ANIMATION_EVENT* scene_animation_events(const SCENE_ANIMATION* animation, u32* out_count);
/** @brief How often the entity had a mark with this name in the last update. */
YAPI u32 scene_animation_event_count(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
//END Events

//START For own tools and movement
/** @brief The model's joints and clips, with those of scene_animation_clips_set in front. 0 while it is loading, and if it has no joints. Until the next update. */
YAPI const SKELETON* scene_animation_skeleton_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
/**
 * @brief Gives an entity clips made in code, in front of its model's, also of those with the same names. Joints that the model
 * doesn't have are left out.
 * @param clips Not copied: they have to stay where they are until this is called again with 0. They may be changed between two
 * updates. scene_animation_refresh shows the change if nothing plays.
 */
YAPI b8 scene_animation_clips_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const ANIMATION_CLIP* clips, u32 count);
/** @brief The next update makes the pose again, though the time stands still. */
YAPI void scene_animation_refresh(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);

/** @brief `pose` has one element per joint, relative to its parent, as the clips left it. */
typedef void (*PFN_SCENE_ANIMATION_POSE)(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const SKELETON* skeleton, JOINT_POSE* pose, void* user_data);
/** @brief Called in every update for an entity with an Animator, also if nothing plays, before it is drawn. It mustn't play or remove anything. @param callback 0: ends it. */
YAPI b8 scene_animation_pose_callback_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, PFN_SCENE_ANIMATION_POSE callback, void* user_data);

/** @brief The pose of the last update, with one element per joint of the skeleton. 0 while the model is loading. Until the next update. */
YAPI const JOINT_POSE* scene_animation_pose_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
/** @brief Where a joint is in the world, such as for a sword in a hand. False while the model is loading, or without such a joint. */
YAPI b8 scene_animation_joint_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* joint, Matrice4* out_matrix);
//END For own tools and movement
