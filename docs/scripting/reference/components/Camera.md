# Camera

*A component of the engine.*

What the player sees. It looks along the entity's -Z axis. If several are active, only one is used.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `fov_degrees` (Field of view) | Number, 1 to 179 | 45 | From the bottom to the top of the picture, in degrees |
| `near_clip` | Number, at least 0.001 | 0.1 | What is nearer than this isn't drawn, in meters |
| `far_clip` | Number, at least 0.001 | 1000 | What is farther away than this isn't drawn, in meters |
| `is_active` (Active) | Yes or no | yes | Whether the game looks through it |

## In code

Its number is `game->tree->camera`, and its struct is [`CAMERA_COMP`](../components-in-code.md#camera_comp). How to use them: [Scenes and entities](../../scenes.md).
