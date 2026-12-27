# Transform

*A component of the engine.*

Where an entity is, how it is turned and how large it is, relative to its parent. Without one, an entity isn't drawn.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `position` | x, y, z | 0, 0, 0 | In meters, from the parent |
| `rotation` | Rotation | not turned | How it is turned. The Inspector shows it in degrees |
| `scale` | x, y, z | 1, 1, 1 | 1: as large as it was made |

## In code

Its number is `game->tree->transform`, and its struct is [`TRANSFORM_COMP`](../components-in-code.md#transform_comp). How to use them: [Scenes and entities](../../scenes.md).
