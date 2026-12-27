# Collider

*A component of the engine.*

The shape that others bump into. It belongs to the nearest RigidBody or TriggerArea on the entity or above it. Without one, it stands still, such as a floor or a wall.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `shape` | One of `box`, `sphere`, `capsule`, `cylinder`, `hull`, `mesh` | `box` | Hull: the model's outline without hollows, for things that move. Mesh: every triangle, for things that stay |
| `center` | x, y, z | 0, 0, 0 | Where its middle is, from the entity |
| `size` | x, y, z, at least 0 | 1, 1, 1 | Box: from side to side, before the entity's scale |
| `radius` | Number, at least 0 | 0.5 | Sphere, capsule and cylinder |
| `height` | Number, at least 0 | 2 | Capsule with its round ends, and cylinder. Along Y |
| `mesh` | Model | none | Hull and mesh: the model. Empty: that of the entity's MeshInstance |
| `density` | Number, at least 0 | 1000 | In kg per cubic meter, for a RigidBody without a mass. Water: 1000. Wood: about 600 |
| `friction` | Number, at least 0 | 0.5 | 0: like ice. 1: like rubber |
| `restitution` (Bounce) | Number, 0 to 1 | 0 | 0: doesn't bounce. 1: keeps all its speed |
| `layer` | Any of `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | `1` | What it is. Usually one of them |
| `mask` | Any of `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | The layers that it collides with. Both sides have to want it |

## In code

Its number is `game->tree->collider`, and its struct is [`COLLIDER_COMP`](../components-in-code.md#collider_comp). How to use them: [Physics](../../physics.md).
