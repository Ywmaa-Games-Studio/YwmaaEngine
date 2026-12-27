# Surroundings

*A component of the engine.*

The light and the sky around this scene when it is opened by itself, in the editor or to play it. Only on a scene's first entity. When the scene is put into another one, it does nothing.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `scene` | Scene | none | A scene with a sun and a sky, for example. If this scene has its own, those count |

## In code

Its number is `game->tree->surroundings`, and its struct is [`SURROUNDINGS_COMP`](../components-in-code.md#surroundings_comp). How to use them: [Scenes and entities](../../scenes.md).
