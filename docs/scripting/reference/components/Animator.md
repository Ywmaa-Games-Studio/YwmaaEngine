# Animator

*A component of the engine.*

Plays the animations of the entity's MeshInstance, such as those of a character from a glTF file: one at the start, and others when the game's code says so.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `clip` | Name | empty | An animation of the model. Empty: its first one |
| `speed` | Number | 1 | 2: twice as fast. 0: it stands still. Below 0: backwards |
| `is_looping` (Looping) | Yes or no | yes | From the beginning again after the end |
| `plays_at_start` (Plays At Start) | Yes or no | yes | When the game starts, or when the entity is made. Without, the game's code starts it |
| `graph` | Animation Graph | none | A .y_anim_graph file. When set, drives the animation instead of clip |
| `clip_overrides` | List, up to 16: Group | empty | Remap graph clip names to different clips on this character |
| `clip_overrides.clip` | Name | empty | Clip name in the animation graph |
| `clip_overrides.replacement` | Name | empty | Clip name in the model to play instead |
| `extra_clips` | List, up to 8: Any asset | empty | Additional .y_anim skeletal clips usable beside the model's own clips |
| `root_motion` (Root Motion) | One of `off`, `xz_yaw`, `full_3d` | `off` | Extract root bone deltas (XZ+Yaw preserves hip bob; Full 3D extracts all axes) |
| `root_joint` (Root Joint) | Name | empty | Root joint name for extraction. Empty: auto-detect root/hips |
| `root_motion_apply` (Apply Root Motion) | One of `manual`, `transform`, `character`, `rigid_body` | `manual` | Where extracted root deltas are applied |
| `root_motion_target` (Root Motion Target) | Entity | none | Entity driven by root motion. Empty: self |
| `lod_mode` (LOD Mode) | One of `auto`, `always_full`, `cull_pose`, `cull_completely` | `auto` | Distance/frustum update-rate throttling policy |

## In code

Its number is `game->tree->animator`, and its struct is [`ANIMATOR_COMP`](../components-in-code.md#animator_comp). How to use them: [Animation](../../animation.md).
