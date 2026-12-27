# PictureEffect

*A component of the engine.*

Changes the whole picture, such as fog or everything in gray, with a material whose shader has a picture(). The UI stays as it is. It needs no Transform.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `material` | Material | none | One with a .y_picture.wgsl shader |
| `order` | Whole number | 0 | If there are several, those with a lower number come first |
| `is_active` (Active) | Yes or no | yes | Switched off, it costs nothing |

## In code

Its number is `game->tree->picture_effect`, and its struct is [`PICTURE_EFFECT_COMP`](../components-in-code.md#picture_effect_comp). How to use them: [Scenes and entities](../../scenes.md).
