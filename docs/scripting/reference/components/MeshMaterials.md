# MeshMaterials

*A component of the engine.*

Other materials for single parts of the entity's MeshInstance. The editor adds it when a material is dropped on a part of a model.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `slots` | List, up to 32: Group | empty | One for each part that has another material |
| `slots.slot` | Name | empty | What the model calls the material of this part |
| `slots.material` | Material | none | Empty: the model's own |

## In code

Its number is `game->tree->mesh_materials`, and its struct is [`MESH_MATERIALS_COMP`](../components-in-code.md#mesh_materials_comp). How to use them: [Scenes and entities](../../scenes.md).
