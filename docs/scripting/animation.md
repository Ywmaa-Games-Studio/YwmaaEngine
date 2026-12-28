# Animation

A character that stands, walks and runs. An [Animator](reference/components/Animator.md) on an entity plays the animations that are in its model. Your code only says which one.

## A fox that walks, without code

You need the project of [First steps](first-steps.md), with its camera and light, and a model with animations: a glTF file, `.glb` or `.gltf`. This page uses `assets/models/Fox.glb` of the engine, which has `Survey`, `Walk` and `Run`.

1. Put the file into the folder `assets/models` of your project, and drag it from the Asset Browser into the Viewport. Name the entity `Fox`. This fox is 150 meters long, so set its `scale` to `0.02`, three times.
2. In the Inspector, press **+ Add Component** and choose **Animator**.
3. Choose `Walk` for `clip`.
4. Press the ▶ below it. The fox walks in the Viewport, and the slider shows any moment of the animation. That is only a preview: it changes nothing in your scene, and ends when you select something else.
5. Press **F5**. It walks in the game too, because `Plays At Start` is on.

## Steps that are heard

An animation can have events: a name at a time, with a sound if you like. They belong to the model, so everything that uses it has them.

1. Click `Fox.glb` in the Asset Browser. In the Inspector, open `Walk` below **Animations**.
2. Press **+ Event**. Its time is in seconds: `0.1`. Name it `step`, and choose a short sound file.
3. Press **+ Event** again for another foot, at `0.45`.
4. Press **Reimport**. The times are right if the sound comes when a foot touches the ground. The slider of the preview shows you when that is.

The sound comes from where the entity is. If it also has an [AudioSource](reference/components/AudioSource.md), its volume, pitch and distances count for these sounds too. The editor's preview is silent.

## An example with code

The fox looks around. While you hold **W** it walks, with **Shift** it runs, and **P** stops the time. Switch off `Plays At Start`, as the code now does that.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"
#include "input/input.h"
#include "scene/scene_animation.h"
#include "scene/scene_tree.h"

static ENTITY_HANDLE fox;
static u32 steps;
static b8 is_paused;

static b8 start(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    fox = ENTITY_HANDLE_INVALID;
    steps = 0;
    is_paused = false;
    for (ENTITY_HANDLE entity = game->scene; entity_handle_is_valid(entity); entity = scene_tree_next(tree, game->scene, entity)) {
        if (yworld_has(tree->world, entity, tree->animator)) fox = entity;
    }
    return true;
}

static void update(GAME* game) {
    if (input_is_key_just_pressed(KEY_P)) {
        is_paused = !is_paused;
        scene_animation_pause(game->animation, fox, is_paused);
    }
    if (is_paused) return;

    const b8 walks = input_is_key_pressed(KEY_W), runs = walks && input_is_key_pressed(KEY_LSHIFT);
    // In every frame: what plays already goes on. The change takes 0.2 seconds.
    scene_animation_play(game->animation, fox, runs ? "Run" : walks ? "Walk" : "Survey", true, 0.2f);

    // The events of the last frame.
    const u32 now = scene_animation_event_count(game->animation, fox, "step");
    if (now) PRINT_INFO("Step %u.", steps += now);
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start, .update = update};
    return true;
}
```

## Choose how it plays

| You want | Do this |
|---|---|
| Something that happens once, such as a jump | `is_looping` = `false`. It stands still at its end, until you play something else |
| To know when that is over | `scene_animation_has_ended` |
| Faster or slower, such as feet that don't slide | The Animator's `speed`, also while it plays. It counts for all clips |
| Backwards | A `speed` below 0. It begins at the end |
| The model as it was made | `scene_animation_stop` |
| Everything stands still for a menu | `scene_animation_pause` with `ENTITY_HANDLE_INVALID` |
| A certain moment | `scene_animation_time_set`. Events on the way there aren't told |
| A hit in the middle of a blow | An event in the animation, such as `hit`, and `scene_animation_event_count` |
| A sword in the hand | `scene_animation_joint_matrix_get` says where a joint is in the world |

The other values of an Animator only say what plays at the start: `clip` and `is_looping`.

## Your own animations and poses

A program that is about animations, or a game that works out movement itself, gets to everything:

- **Which joints and clips there are:** `scene_animation_skeleton_get`.
- **Clips made in code:** [Clips in code](reference/clips-in-code.md) makes them, copies those of a model, and changes their keys and events. `scene_animation_clips_set` gives them to an entity, and then they are played by their names like the others. They can't be saved as a file yet.
- **Changing the pose:** `scene_animation_pose_callback_set` calls your function each frame, after the clips and before drawing: a head that follows the player, or a hand that holds on to something.
- **Without entities:** [Poses](reference/poses.md) reads clips and mixes them, and `render_scene_instance_pose_set` (`renderer/render_scene.h`) draws any pose.

## Good to know

- **Nothing moves:** is `Plays At Start` on, or does your code play something? Is the name right, also its capital letters? The Console tells if the model has no such animation.
- **Events in `update`:** read them there. `fixed_update` can run several times in a frame, or not at all, and would see them twice or never.
- **While one animation goes over into the next,** only the events of the new one are told.
- **Each entity has its own Animator,** also those with the same model. A character made of several models needs one on each of them.
- **Parts that hang on a joint without being skinned,** such as a sword in the file, stay where they are for now. Export them skinned.
- **The animation doesn't move the entity.** Your code does, or a [CharacterController](characters.md).
- **Not there yet:** procedural IK (feet, hands, look-at), root motion extraction, and morph targets (blend shapes).

## Animation Graphs (`.y_anim_graph`)

For characters that blend locomotion by speed/direction, transition smoothly between states, layer an upper-body animation over the legs, or fire one-shot actions (waves, attacks, hits), assign a `.y_anim_graph` asset to `Animator.graph` (leaving `graph` unset keeps single-clip `Animator.clip` playback unchanged).

Graphs are canonical `ytext` files in `assets/animations/`:

```toml
!version = 1
id = "c7b91e20-3a4f-4d5e-8b6c-1d2e3f4a5b6c"
output = "upper_slot"

[param name="speed"]
type = "float"
min = 0
max = 4

[mask name="UpperBody"]
rules = [{ joint = "spine", weight = 1.0, fade_depth = 1, include_children = true }]

[node name="loco" type="blend_1d"]
param = "speed"
sync_markers = ["step"]
samples = [{ clip = "Idle", x = 0 }, { clip = "Walking_A", x = 1.5 }, { clip = "Running_A", x = 4.0 }]

[node name="sm" type="state_machine"]
entry = "ground"

[state machine="sm" name="ground"]
node = "loco"

[node name="upper_slot" type="slot"]
slot = "UpperBody"
source = "sm"
mask = "UpperBody"
```

Supported node types: `clip`, `blend_1d`, `blend_2d` (Cartesian or Directional gradient bands with optional `sync_markers`), `state_machine` (default **dead blending / inertialization** or optional `crossfade`), `layered` (feathered bone mask), `additive` (local-space or mesh-space), and `slot` (named one-shot / montage override).

Drive a graph from code:

- **Parameters (`float`, `bool`, `int`, `trigger`):** `scene_animation_float_set` / `_get`, `scene_animation_bool_set` / `_get`, `scene_animation_int_set` / `_get`, `scene_animation_trigger_set`. For hot loops, cache IDs with `scene_animation_param_find` and call the `*_id` variants.
- **One-shot / montage slots:** `scene_animation_slot_play(animation, entity, "UpperBody", "Cheer", blend_in, blend_out, speed)`, `scene_animation_slot_stop`, and `scene_animation_slot_is_playing`.
- **Dynamic clip overrides:** swap any clip name in a graph without duplicating the graph — either via `Animator.clip_overrides` in the `.y_scene` / Inspector (up to 16 entries) or at runtime with `scene_animation_clip_override_set` / `scene_animation_clip_override_clear`.
- **Active state query:** `scene_animation_graph_state_get(animation, entity, "sm")`.
- **Editor live preview:** press ▶ on an `Animator` with a `graph` in the Inspector to inspect live active states, drag parameter sliders, fire triggers, and test one-shot slots right in the Viewport.

More: [Animation](reference/animation.md) has all functions.

Next: [Menus and score](menus.md).
