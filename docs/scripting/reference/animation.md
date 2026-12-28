# Animation

Play the animations of models, read their events, and change poses.

```c
#include "scene/scene_animation.h"
```

The animations of a [`SCENE_TREE`](scene-tree.md#scene_tree): its Animator components move the joints of the models beside them ([`builtin_components.h`](components-in-code.md)). It is beside the tree, as the physics and the sounds are, and [`core/game_run.h`](running-without-a-window.md) runs it for a game.

```c
SCENE_ANIMATION* animation = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = tree, .render_scene = render_scene, .audio = audio});

// Every frame, after scene_tree_update and before scene_audio_update.
scene_animation_update(animation, delta_time);

// From the game's code, for an entity with an Animator and a MeshInstance:
scene_animation_play(animation, hero, "Walk", true, 0.2f);
```


- An entity plays one clip. Starting another one can fade into it: the one before goes on until it is gone, but its events don't count anymore.
- A clip that is played before the model is loaded begins when it is there.
- Each event is told once, however long a frame is, also when the clip loops, plays backwards or changes its direction.
- Without a renderer, everything works but drawing: times, events, and where joints are.

Programs that do something of their own with animations, such as an editor for them:

- [`scene_animation_clips_set`](#scene_animation_clips_set) plays clips made in code ([`systems/animation_clip.h`](clips-in-code.md)), and [`scene_animation_time_set`](#scene_animation_time_set) shows any time.
- [`scene_animation_pose_callback_set`](#scene_animation_pose_callback_set) changes each pose before it is drawn, such as for a hand that holds on to something.
- [`scene_animation_skeleton_get`](#scene_animation_skeleton_get), `_pose_get` and `_joint_matrix_get` tell what the model has, and where everything is.
- Without scenes: [`systems/animation_system.h`](poses.md), and `render_scene_instance_pose_set` for drawing.

Everything here is for one thread at a time.

### scene_animation_play

```c
b8 scene_animation_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, b8 is_looping, f32 fade_seconds);
```

Plays a clip from its beginning, or with a speed below 0 from its end. The same looping one goes on if it plays already, so this can be called in every frame: "walk while the key is down".

- `clip`: Its name in the model. 0 or "": that of the Animator, and if it has none either, the model's first.
- `is_looping`: From the beginning again after the end. Without, it stands still at its end ([`scene_animation_has_ended`](#scene_animation_has_ended)).
- `fade_seconds`: How long it takes to go over from what plays now. 0: at once. The speed doesn't change that.

**Returns:** False if the entity has no Animator or no model, or the model is loaded and has no such clip.

### scene_animation_stop

```c
b8 scene_animation_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 fade_seconds);
```

Goes back to how the model was made. False if nothing was played.

### scene_animation_pause

```c
void scene_animation_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused);
```

Stops the time for an entity, or lets it go on. Playing another clip lets it go on too.

- `entity`: `ENTITY_HANDLE_INVALID`: all that play now, such as for a menu.

### scene_animation_time_set

```c
b8 scene_animation_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds);
```

Jumps to a time in the clip, in seconds. What it jumps over isn't told as events.

### scene_animation_is_playing

```c
b8 scene_animation_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip);
```

Whether a clip plays and hasn't ended. Also true while it is paused, or waits for its model.

- `clip`: 0: any.

### scene_animation_has_ended

```c
b8 scene_animation_has_ended(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

Whether the last clip came to its end, and nothing was played after it.

### SCENE_ANIMATION_STATE

```c
typedef struct SCENE_ANIMATION_STATE {
    // The clip that plays, or stands at its end. YNAME_NONE: none.
    yname clip;
    // In seconds.
    f32 time;
    // Of the whole clip. 0 while the model is loading.
    f32 duration;
    // How far it has come from the clip before, from 0 to 1.
    f32 fade;
    b8 is_looping;
    b8 is_paused;
    b8 has_ended;
    // It waits for the model.
    b8 is_loading;
} SCENE_ANIMATION_STATE;
```

### scene_animation_state_get

```c
b8 scene_animation_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ANIMATION_STATE* out_state);
```

All about what plays. False if the entity has no Animator.

## Events

### E_SCENE_ANIMATION_EVENT

```c
typedef enum E_SCENE_ANIMATION_EVENT {
    SCENE_ANIMATION_EVENT_MARK,   // One of the clip's own, such as a step.
    SCENE_ANIMATION_EVENT_ENDED,  // A clip that doesn't loop came to its end. After its marks.
} E_SCENE_ANIMATION_EVENT;
```

### SCENE_ANIMATION_EVENT

```c
typedef struct SCENE_ANIMATION_EVENT {
    E_SCENE_ANIMATION_EVENT kind;
    ENTITY_HANDLE entity;
    yname clip;
    // What the mark is called. YNAME_NONE for ENDED.
    yname name;
    // Where it is in the clip, in seconds.
    f32 time;
} SCENE_ANIMATION_EVENT;
```

### scene_animation_events

```c
const SCENE_ANIMATION_EVENT* scene_animation_events(const SCENE_ANIMATION* animation, u32* out_count);
```

What happened in the last `scene_animation_update`, for each entity in its order. In a game, read them in `update`, which sees each one once. `fixed_update` can run several times or not at all in a frame.

**Returns:** A list that stays until the next update.

### scene_animation_event_count

```c
u32 scene_animation_event_count(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

How often the entity had a mark with this name in the last update.

## For own tools and movement

### scene_animation_skeleton_get

```c
const SKELETON* scene_animation_skeleton_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

The model's joints and clips, with those of [`scene_animation_clips_set`](#scene_animation_clips_set) in front. 0 while it is loading, and if it has no joints. Until the next update.

### scene_animation_clips_set

```c
b8 scene_animation_clips_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const ANIMATION_CLIP* clips, u32 count);
```

Gives an entity clips made in code, in front of its model's, also of those with the same names. Joints that the model doesn't have are left out.

- `clips`: Not copied: they have to stay where they are until this is called again with 0. They may be changed between two updates. [`scene_animation_refresh`](#scene_animation_refresh) shows the change if nothing plays.

### scene_animation_refresh

```c
void scene_animation_refresh(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

The next update makes the pose again, though the time stands still.

### PFN_SCENE_ANIMATION_POSE

```c
typedef void (*PFN_SCENE_ANIMATION_POSE)(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const SKELETON* skeleton, JOINT_POSE* pose, void* user_data);
```

`pose` has one element per joint, relative to its parent, as the clips left it.

### scene_animation_pose_callback_set

```c
b8 scene_animation_pose_callback_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, PFN_SCENE_ANIMATION_POSE callback, void* user_data);
```

Called in every update for an entity with an Animator, also if nothing plays, before it is drawn. It mustn't play or remove anything. @param callback 0: ends it.

### scene_animation_pose_get

```c
const JOINT_POSE* scene_animation_pose_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

The pose of the last update, with one element per joint of the skeleton. 0 while the model is loading. Until the next update.

### scene_animation_joint_matrix_get

```c
b8 scene_animation_joint_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* joint, Matrice4* out_matrix);
```

Where a joint (or socket) is in the world, such as for a sword in a hand. False while the model is loading, or without such a joint/socket.

### scene_animation_socket_matrix_get

```c
b8 scene_animation_socket_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* socket_or_joint, Matrice4* out_matrix);
```

Where a named socket (or joint fallback) is in the world. False while loading or missing.

## Root motion

### SCENE_ROOT_MOTION

```c
typedef struct SCENE_ROOT_MOTION {
    // Local-space delta over the last update (in the entity's frame at the start of the tick).
    Vector3 local_translation;
    Quaternion local_rotation;
    // World-space delta over the last update (ready for Transform/CharacterController/RigidBody).
    Vector3 world_translation;
    Quaternion world_rotation;
    // Active root motion weight [0, 1] and dt used to compute velocity.
    f32 weight;
    f32 delta_time;
    b8 valid;
} SCENE_ROOT_MOTION;
```

### scene_animation_root_motion_get

```c
b8 scene_animation_root_motion_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ROOT_MOTION* out_motion);
```

Returns the root motion delta extracted during the last update for `entity`. False if none/disabled.

## Distance & frustum LOD throttling

### SCENE_ANIMATION_LOD_CONFIG

```c
typedef struct SCENE_ANIMATION_LOD_CONFIG {
    b8 enabled;
    b8 interpolate_skipped_frames;
    f32 tier1_screen_frac;  // Below this: update every 2 frames (default 0.15)
    f32 tier2_screen_frac;  // Below this: update every 4 frames (default 0.06)
    f32 tier3_screen_frac;  // Below this: update every 8 frames (default 0.025)
    f32 bounds_margin;      // Bounding sphere safety scale (default 1.25)
} SCENE_ANIMATION_LOD_CONFIG;
```

### SCENE_ANIMATION_LOD_STATS

```c
typedef struct SCENE_ANIMATION_LOD_STATS {
    u32 total_animated;
    u32 evaluated_full;
    u32 interpolated;
    u32 culled_pose;
    u32 culled_completely;
    u32 skipped_throttled;
} SCENE_ANIMATION_LOD_STATS;
```

### scene_animation_lod_config_set

```c
void scene_animation_lod_config_set(SCENE_ANIMATION* animation, const SCENE_ANIMATION_LOD_CONFIG* config);
```

### scene_animation_lod_config_get

```c
SCENE_ANIMATION_LOD_CONFIG scene_animation_lod_config_get(const SCENE_ANIMATION* animation);
```

### scene_animation_lod_view_set

```c
void scene_animation_lod_view_set(SCENE_ANIMATION* animation, Vector3 cam_pos, const Matrice4* view_proj, f32 tan_half_fov);
```

Overrides the camera view used for LOD & frustum culling (useful in tests or multi-view apps).

### scene_animation_lod_view_clear

```c
void scene_animation_lod_view_clear(SCENE_ANIMATION* animation);
```

### scene_animation_lod_stats

```c
SCENE_ANIMATION_LOD_STATS scene_animation_lod_stats(const SCENE_ANIMATION* animation);
```

## Timelines (.y_anim)

### SCENE_TIMELINE_STATE

```c
typedef struct SCENE_TIMELINE_STATE {
    f32 time;
    f32 duration;
    f32 speed;
    b8 is_looping;
    b8 is_paused;
    b8 has_ended;
    b8 is_loading;
} SCENE_TIMELINE_STATE;
```

### scene_animation_timeline_play

```c
b8 scene_animation_timeline_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_looping);
```

### scene_animation_timeline_stop

```c
b8 scene_animation_timeline_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

### scene_animation_timeline_pause

```c
void scene_animation_timeline_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused);
```

### scene_animation_timeline_time_set

```c
b8 scene_animation_timeline_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds);
```

### scene_animation_timeline_state_get

```c
b8 scene_animation_timeline_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_TIMELINE_STATE* out_state);
```

### scene_animation_timeline_clip_set

```c
b8 scene_animation_timeline_clip_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const YANIM_CLIP_ASSET* clip);
```

Binds a code-created `YANIM_CLIP_ASSET` (not owned; must stay alive until cleared with 0) to a TimelinePlayer entity.

## Animation graphs (.y_anim_graph)

### scene_animation_graph_get

```c
const YANIM_GRAPH* scene_animation_graph_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity);
```

Returns the active compiled animation graph on an entity, or 0 if it uses single-clip playback or is still loading.

### scene_animation_param_find

```c
YANIM_PARAM_ID scene_animation_param_find(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

Finds a graph parameter ID for fast updates, or `YANIM_PARAM_INVALID` if missing/loading.

### scene_animation_float_set

```c
b8 scene_animation_float_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, f32 value);
```

### scene_animation_bool_set

```c
b8 scene_animation_bool_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, b8 value);
```

### scene_animation_int_set

```c
b8 scene_animation_int_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, i32 value);
```

### scene_animation_trigger_set

```c
b8 scene_animation_trigger_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

### scene_animation_trigger_reset

```c
b8 scene_animation_trigger_reset(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

### scene_animation_float_set_id

```c
b8 scene_animation_float_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, f32 value);
```

### scene_animation_bool_set_id

```c
b8 scene_animation_bool_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, b8 value);
```

### scene_animation_int_set_id

```c
b8 scene_animation_int_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, i32 value);
```

### scene_animation_trigger_set_id

```c
b8 scene_animation_trigger_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id);
```

### scene_animation_float_get

```c
f32 scene_animation_float_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

### scene_animation_bool_get

```c
b8 scene_animation_bool_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

### scene_animation_int_get

```c
i32 scene_animation_int_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name);
```

### scene_animation_slot_play

```c
b8 scene_animation_slot_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, const char* clip, f32 blend_in, f32 blend_out, f32 speed);
```

Plays a one-shot clip into a named slot node without cluttering the state machine. Pass negative blends for slot defaults.

### scene_animation_slot_stop

```c
b8 scene_animation_slot_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, f32 blend_out);
```

### scene_animation_slot_is_playing

```c
b8 scene_animation_slot_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot);
```

### scene_animation_clip_override_set

```c
b8 scene_animation_clip_override_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, const char* replacement);
```

Dynamically remaps a graph clip name to another clip on this entity without resetting playback state.

### scene_animation_clip_override_clear

```c
b8 scene_animation_clip_override_clear(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip);
```

### scene_animation_graph_state_get

```c
yname scene_animation_graph_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* machine);
```

Active state name of a state machine node in the entity's graph, or [`YNAME_NONE`](names.md#yname_none).
