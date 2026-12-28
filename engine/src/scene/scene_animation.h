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

#include "animation/yanim_clip.h"
#include "animation/yanim_graph.h"
#include "animation/yanim_root_motion.h"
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
    /** @brief Optional camera for automatic distance/screen-size and frustum LOD throttling. 0: full-rate unless lod_view_set is called. */
    struct Camera* camera;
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
/** @brief Where a joint (or socket) is in the world, such as for a sword in a hand. False while the model is loading, or without such a joint/socket. */
YAPI b8 scene_animation_joint_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* joint, Matrice4* out_matrix);
/** @brief Where a named socket (or joint fallback) is in the world. False while loading or missing. */
YAPI b8 scene_animation_socket_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* socket_or_joint, Matrice4* out_matrix);
//END For own tools and movement

//START Root motion
typedef struct SCENE_ROOT_MOTION {
    /** @brief Local-space delta over the last update (in the entity's frame at the start of the tick). */
    Vector3 local_translation;
    Quaternion local_rotation;
    /** @brief World-space delta over the last update (ready for Transform/CharacterController/RigidBody). */
    Vector3 world_translation;
    Quaternion world_rotation;
    /** @brief Active root motion weight [0, 1] and dt used to compute velocity. */
    f32 weight;
    f32 delta_time;
    b8 valid;
} SCENE_ROOT_MOTION;

/** @brief Returns the root motion delta extracted during the last update for `entity`. False if none/disabled. */
YAPI b8 scene_animation_root_motion_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ROOT_MOTION* out_motion);
//END Root motion

//START Distance & frustum LOD throttling
typedef struct SCENE_ANIMATION_LOD_CONFIG {
    b8 enabled;
    b8 interpolate_skipped_frames;
    f32 tier1_screen_frac;  // Below this: update every 2 frames (default 0.15)
    f32 tier2_screen_frac;  // Below this: update every 4 frames (default 0.06)
    f32 tier3_screen_frac;  // Below this: update every 8 frames (default 0.025)
    f32 bounds_margin;      // Bounding sphere safety scale (default 1.25)
} SCENE_ANIMATION_LOD_CONFIG;

typedef struct SCENE_ANIMATION_LOD_STATS {
    u32 total_animated;
    u32 evaluated_full;
    u32 interpolated;
    u32 culled_pose;
    u32 culled_completely;
    u32 skipped_throttled;
} SCENE_ANIMATION_LOD_STATS;

#define SCENE_ANIMATION_LOD_CONFIG_DEFAULT ((SCENE_ANIMATION_LOD_CONFIG){ \
    .enabled = true, .interpolate_skipped_frames = true, \
    .tier1_screen_frac = 0.15f, .tier2_screen_frac = 0.06f, .tier3_screen_frac = 0.025f, .bounds_margin = 1.25f})

YAPI void scene_animation_lod_config_set(SCENE_ANIMATION* animation, const SCENE_ANIMATION_LOD_CONFIG* config);
YAPI SCENE_ANIMATION_LOD_CONFIG scene_animation_lod_config_get(const SCENE_ANIMATION* animation);
/** @brief Overrides the camera view used for LOD & frustum culling (useful in tests or multi-view apps). */
YAPI void scene_animation_lod_view_set(SCENE_ANIMATION* animation, Vector3 cam_pos, const Matrice4* view_proj, f32 tan_half_fov);
YAPI void scene_animation_lod_view_clear(SCENE_ANIMATION* animation);
YAPI SCENE_ANIMATION_LOD_STATS scene_animation_lod_stats(const SCENE_ANIMATION* animation);
//END Distance & frustum LOD throttling

//START Timelines (.y_anim)
typedef struct SCENE_TIMELINE_STATE {
    f32 time;
    f32 duration;
    f32 speed;
    b8 is_looping;
    b8 is_paused;
    b8 has_ended;
    b8 is_loading;
} SCENE_TIMELINE_STATE;

YAPI b8 scene_animation_timeline_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_looping);
YAPI b8 scene_animation_timeline_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
YAPI void scene_animation_timeline_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused);
YAPI b8 scene_animation_timeline_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds);
YAPI b8 scene_animation_timeline_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_TIMELINE_STATE* out_state);
/** @brief Binds a code-created YANIM_CLIP_ASSET (not owned; must stay alive until cleared with 0) to a TimelinePlayer entity. */
YAPI b8 scene_animation_timeline_clip_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const YANIM_CLIP_ASSET* clip);
//END Timelines (.y_anim)

//START Animation graphs (.y_anim_graph)
/** @brief Returns the active compiled animation graph on an entity, or 0 if it uses single-clip playback or is still loading. */
YAPI const YANIM_GRAPH* scene_animation_graph_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
/** @brief Finds a graph parameter ID for fast updates, or YANIM_PARAM_INVALID if missing/loading. */
YAPI YANIM_PARAM_ID scene_animation_param_find(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);

YAPI b8 scene_animation_float_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, f32 value);
YAPI b8 scene_animation_bool_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, b8 value);
YAPI b8 scene_animation_int_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, i32 value);
YAPI b8 scene_animation_trigger_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
YAPI b8 scene_animation_trigger_reset(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);

YAPI b8 scene_animation_float_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, f32 value);
YAPI b8 scene_animation_bool_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, b8 value);
YAPI b8 scene_animation_int_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, i32 value);
YAPI b8 scene_animation_trigger_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id);

YAPI f32 scene_animation_float_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
YAPI b8 scene_animation_bool_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
YAPI i32 scene_animation_int_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);

/** @brief Plays a one-shot clip into a named slot node without cluttering the state machine. Pass negative blends for slot defaults. */
YAPI b8 scene_animation_slot_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, const char* clip, f32 blend_in, f32 blend_out, f32 speed);
YAPI b8 scene_animation_slot_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, f32 blend_out);
YAPI b8 scene_animation_slot_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot);

/** @brief Dynamically remaps a graph clip name to another clip on this entity without resetting playback state. */
YAPI b8 scene_animation_clip_override_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, const char* replacement);
YAPI b8 scene_animation_clip_override_clear(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip);

/** @brief Active state name of a state machine node in the entity's graph, or YNAME_NONE. */
YAPI yname scene_animation_graph_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* machine);
//END Animation graphs
