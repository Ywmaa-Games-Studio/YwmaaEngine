# MeshInstance

*A component of the engine.*

Shows a model where the entity is. It needs a Transform.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `mesh` | Model | none | The model file |
| `material_override` | Material | none | Instead of all materials of the model |
| `is_hidden` (Hidden) | Yes or no | no | It stays in the scene, but isn't drawn |

## In code

Its number is `game->tree->mesh_instance`, and its struct is [`MESH_INSTANCE_COMP`](../components-in-code.md#mesh_instance_comp). How to use them: [Scenes and entities](../../scenes.md).
