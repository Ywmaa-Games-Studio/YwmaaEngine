# Sky

*A component of the engine.*

What is behind everything, and the light that comes from it. It needs no Transform. If there are several, only one is used.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `sky` | Sky | none | A .y_sky file |
| `brightness` | Number, 0 to 16 | 1 | 1: as in its pictures. Lower: darker, and less light comes from it |

## In code

Its number is `game->tree->sky`, and its struct is [`SKY_COMP`](../components-in-code.md#sky_comp). How to use them: [Scenes and entities](../../scenes.md).
