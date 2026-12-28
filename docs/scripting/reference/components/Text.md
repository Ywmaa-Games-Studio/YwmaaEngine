# Text

*A component of the engine.*

Letters in the world, such as on a sign. They look along the entity's +Z axis. It needs a Transform.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `text` | Text, up to 255 bytes | empty | What it says |
| `font` | Any asset | none | A .ttf or .ttc file. Empty: the engine's own |
| `size` | Number, at least 0.001 | 0.2 | How high a line is, in meters |
| `width` | Number, at least 0 | 0 | In meters. Longer lines go on in the next one. 0: they are as long as they are |
| `line_height` | Number, 0 to 10 | 1.2 | From one line to the next, times the size |
| `alignment` | One of `left`, `center`, `right` | `center` | Where shorter lines are |
| `color` | Color | 1, 1, 1, 1 | Values above 1 let it glow |

## In code

Its number is `game->tree->text`, and its struct is [`TEXT_COMP`](../components-in-code.md#text_comp). How to use them: [Scenes and entities](../../scenes.md).
