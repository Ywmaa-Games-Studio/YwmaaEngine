# AudioListener

*A component of the engine.*

Hears in place of the camera, such as a character that the camera looks at from far away. A scene without one is fine: then the camera hears.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `is_active` (Active) | Yes or no | yes | Whether it hears in place of the camera |

## In code

Its number is `game->tree->audio_listener`, and its struct is [`AUDIO_LISTENER_COMP`](../components-in-code.md#audio_listener_comp). How to use them: [Sound](../../sound.md).
