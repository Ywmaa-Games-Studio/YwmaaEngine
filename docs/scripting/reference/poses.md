# Poses

Read clips and mix them without entities.

```c
#include "systems/animation_system.h"
```

Plays and blends skeletal animations on the CPU. It keeps no state of its own: the caller owns the players and the pose arrays (`SKELETON.joint_count` long), so nothing is allocated per frame.

A frame: [`animation_player_update()`](#animation_player_update), [`animation_player_pose()`](#animation_player_pose), [`animation_pose_matrices()`](#animation_pose_matrices). Matrices are laid out like the engine's others: a point is moved with [`Vector3_multiply_Matrice4()`](math.md#vector3_multiply_matrice4).

### JOINT_POSE

```c
typedef struct JOINT_POSE {
    Vector3 translation;
    Quaternion rotation;
    Vector3 scale;
} JOINT_POSE;
```

Where one joint is, relative to its parent.

### ANIMATION_LAYER

```c
typedef struct ANIMATION_LAYER {
    // Index into SKELETON.clips, or -1 for the rest pose.
    i32 clip;
    f32 time;
    b8 loop;
} ANIMATION_LAYER;
```

A clip and the time in it.

### ANIMATION_PLAYER

```c
typedef struct ANIMATION_PLAYER {
    ANIMATION_LAYER current;
    // What is faded out, while fade_time < fade_duration.
    ANIMATION_LAYER previous;
    // 1 is normal, negative plays backwards.
    f32 speed;
    f32 fade_time;
    f32 fade_duration;
} ANIMATION_PLAYER;
```

### animation_pose_rest

```c
void animation_pose_rest(const SKELETON* skeleton, JOINT_POSE* out_pose);
```

### animation_clip_sample

```c
void animation_clip_sample(const SKELETON* skeleton, const ANIMATION_CLIP* clip, f32 time, JOINT_POSE* out_pose);
```

The pose of a clip at a time. Joints and values the clip doesn't move stay at rest. Before a channel's first key and after its last one, that key holds.

### animation_pose_blend

```c
void animation_pose_blend(u32 joint_count, const JOINT_POSE* from, const JOINT_POSE* to, f32 weight, JOINT_POSE* out_pose);
```

Mixes two poses: weight 0 gives from, 1 gives to. `out_pose` may be one of them.

### animation_pose_matrices

```c
void animation_pose_matrices(const SKELETON* skeleton, const JOINT_POSE* pose, Matrice4* out_joint_matrices, Matrice4* out_skin_matrices);
```

Turns a pose into matrices.

- `out_joint_matrices`: Where each joint is, in the mesh's space.
- `out_skin_matrices`: Optional: what moves a vertex from where it was bound to where the joint is now.

### animation_player_init

```c
void animation_player_init(ANIMATION_PLAYER* player);
```

A player showing the rest pose, at normal speed.

### animation_player_play

```c
b8 animation_player_play(ANIMATION_PLAYER* player, const SKELETON* skeleton, i32 clip, b8 loop, f32 fade_seconds);
```

Starts a clip from its beginning.

- `clip`: Index into `skeleton->clips`, or -1 for the rest pose.
- `fade_seconds`: How long to blend from what was playing, 0 to switch at once. Only two clips are blended: starting another one during a fade drops the oldest.

**Returns:** False if there is no such clip.

### animation_player_update

```c
void animation_player_update(ANIMATION_PLAYER* player, const SKELETON* skeleton, f32 delta_seconds);
```

Moves the clips forward. The fade takes real time, whatever the speed.

### PFN_ANIMATION_EVENT

```c
typedef void (*PFN_ANIMATION_EVENT)(const ANIMATION_EVENT* event, void* user_data);
```

### animation_layer_advance

```c
b8 animation_layer_advance(ANIMATION_LAYER* layer, const ANIMATION_CLIP* clip, f32 delta_seconds, PFN_ANIMATION_EVENT on_event, void* user_data);
```

Moves a layer, and tells the events that it comes by, in their order.

An event is told when the time leaves it or a clip ends at it, so once each time round, however the steps are divided: forwards from `time` up to where it arrives, which itself is told with the next step. A step of more than 1000 rounds tells 1000.

- `clip`: The one that `layer->clip` means.
- `delta_seconds`: Below 0: backwards.
- `on_event`: Can be 0.

**Returns:** True if the layer doesn't loop and is at the end that it moves to. Nothing is told anymore when it already was there.

### animation_player_update_events

```c
b8 animation_player_update_events(ANIMATION_PLAYER* player, const SKELETON* skeleton, f32 delta_seconds, PFN_ANIMATION_EVENT on_event, void* user_data);
```

As [`animation_player_update`](#animation_player_update), with the events of the current clip. What is faded out tells nothing. @return As [`animation_layer_advance`](#animation_layer_advance), for the current clip.

### animation_player_pose

```c
void animation_player_pose(const ANIMATION_PLAYER* player, const SKELETON* skeleton, JOINT_POSE* scratch, JOINT_POSE* out_pose);
```

The pose to show now. scratch and `out_pose` are two different arrays.

### ANIMATION_JOB_OWNER_TAG

```c
#define ANIMATION_JOB_OWNER_TAG 0x414E494DU
```

Default `job_system` owner tag for parallel animation evaluation (used with `job_system_quiesce`).

### ANIMATION_BATCH_DEFAULT_GRAIN

```c
#define ANIMATION_BATCH_DEFAULT_GRAIN 4U
```

Default minimum character count per parallel chunk. Batches \<= grain run inline.

### ANIMATION_BATCH_ITEM

```c
typedef struct ANIMATION_BATCH_ITEM {
    const SKELETON* skeleton;
    ANIMATION_PLAYER* player;
    Matrice4* out_joint_matrices;  // optional (skeleton->joint_count long)
    Matrice4* out_skin_matrices;   // optional (skeleton->joint_count long)
    JOINT_POSE* out_pose;          // optional (skeleton->joint_count long)
    const JOINT_POSE* fade_from;   // optional: faded out in place of player->previous, such as the pose of a fade that was interrupted. May be out_pose
    b8 force_evaluate;             // evaluate even if !is_moving
    b8 evaluated;                  // output: true if pose/matrices were evaluated
} ANIMATION_BATCH_ITEM;
```

One character's animation evaluation entry in a parallel batch.

Entries may share the same read-only SKELETON, but each entry must reference a distinct [`ANIMATION_PLAYER`](#animation_player) and distinct output buffers.

### animation_batch_evaluate

```c
void animation_batch_evaluate(
    ANIMATION_BATCH_ITEM* items,
    u32 count,
    f32 delta_seconds,
    u32 grain,
    u32 owner_tag);
```

Evaluates a batch of skeletal animations across `job_system` v2's Frame-Compute pool (`job_parallel_for`), using per-worker stack/thread-local `scratch_arena` buffers with zero steady-state heap allocations and bit-exact 1-thread vs N-thread results.

Falls back inline when count \<= grain, threading is disabled (-`DYMEMORY_NO_THREADS` / `YPLATFORM_NONE` / Web without SAB / `single_threaded` = true), or `job_system` is uninitialized.
