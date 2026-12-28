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

## In code

Its number is `game->tree->animator`, and its struct is [`ANIMATOR_COMP`](../components-in-code.md#animator_comp). How to use them: [Animation](../../animation.md).
