# TimelinePlayer

*A component of the engine.*

Plays a .y_anim timeline clip driving reflected component properties and events on this entity or its subtree.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `clip` | Any asset | none | A .y_anim timeline clip |
| `speed` | Number | 1 |  |
| `is_looping` (Looping) | Yes or no | yes |  |
| `plays_at_start` (Plays At Start) | Yes or no | yes |  |

## In code

Its number is `game->tree->timeline_player`, and its struct is [`TIMELINE_PLAYER_COMP`](../components-in-code.md#timeline_player_comp). How to use them: [Animation](../../animation.md).
