# PointLight

*A component of the engine.*

Shines in all directions from where the entity is, like a lamp.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `color` | Color | 1, 1, 1, 1 | Values above 1 make it brighter |
| `range` | Number, at least 0 | 0 | Where the light ends, in meters. 0: as far as it can be seen |
| `falloff_constant` | Number, at least 0 | 1 | Higher: darker everywhere. The brightness at a distance d is 1 / (constant + linear \* d + quadratic \* d \* d) |
| `falloff_linear` | Number, at least 0 | 0.35 | Higher: it gets darker sooner with the distance |
| `falloff_quadratic` | Number, at least 0 | 0.44 | Higher: it gets much darker far away |

## In code

Its number is `game->tree->point_light`, and its struct is [`POINT_LIGHT_COMP`](../components-in-code.md#point_light_comp). How to use them: [Scenes and entities](../../scenes.md).
