# TriggerArea

*A component of the engine.*

Tells the game's code which bodies come in and go out, such as at a door or in water. It needs a Collider for its shape, but nothing bumps into it.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `is_active` (Active) | Yes or no | yes | Switched off, everything in it goes out |
| `detects_static` | Yes or no | no | Also what stands still, such as walls. Costs more |
| `reports_stay` | Yes or no | no | Also tells in every step who is still inside |

## In code

Its number is `game->tree->trigger_area`, and its struct is [`TRIGGER_AREA_COMP`](../components-in-code.md#trigger_area_comp). How to use them: [Physics](../../physics.md).
