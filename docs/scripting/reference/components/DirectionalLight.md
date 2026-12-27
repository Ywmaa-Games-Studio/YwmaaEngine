# DirectionalLight

*A component of the engine.*

The sun: light from one direction, the same everywhere. It shines along the entity's -Z axis, so turn the entity to turn the light. If there are several, only one is used.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `color` | Color | 1, 1, 1, 1 | Values above 1 make it brighter |

## In code

Its number is `game->tree->directional_light`, and its struct is [`DIRECTIONAL_LIGHT_COMP`](../components-in-code.md#directional_light_comp). How to use them: [Scenes and entities](../../scenes.md).
