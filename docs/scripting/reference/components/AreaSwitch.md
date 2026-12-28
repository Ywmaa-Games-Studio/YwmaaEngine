# AreaSwitch

*A component of the engine.*

Switches entities on or off when a character comes near, such as the light in a room. It needs a TriggerArea and a Collider on the same entity. What is off isn't drawn, gives no light, changes no picture and plays no animation. In a scene without a CharacterController everything is on. In the editor too, but an effect over the whole picture only while its camera is in the area.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `on_inside` | Entity | none | Only seen while a character is in the area, with everything below it |
| `off_inside` | Entity | none | Only seen while no character is in the area, with everything below it |

## In code

Its number is `game->tree->area_switch`, and its struct is [`AREA_SWITCH_COMP`](../components-in-code.md#area_switch_comp). How to use them: [Physics](../../physics.md).
