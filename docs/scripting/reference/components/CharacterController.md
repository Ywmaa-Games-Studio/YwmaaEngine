# CharacterController

*A component of the engine.*

Somebody who walks, such as a player or an enemy: up stairs and slopes, along walls and on moving platforms. The game's code says how fast. It needs a Transform, and no RigidBody or Collider: its shape is a capsule.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `velocity` | x, y, z | 0, 0, 0 | In m/s. The game's code writes how fast it should go, and reads what walls left of it |
| `motion` | One of `walking`, `floating` | `walking` | Walking: with gravity, slopes and steps. Floating: for flying, swimming and space |
| `height` | Number, at least 0 | 1.8 | In meters, all of it. The entity is at its feet. A smaller one while the game runs is crouching |
| `radius` | Number, at least 0 | 0.3 | In meters. Half as wide as it is |
| `slope_limit` | Number, 0 to 90 | 45 | In degrees. It can't walk up what is steeper, and slides down there |
| `step_height` | Number, at least 0 | 0.3 | In meters. It walks up and down stairs with steps of up to this height |
| `gravity_factor` | Number | 1 | Times the gravity. 0: the game's code does the falling |
| `up` | x, y, z | 0, 1, 0 | Where its head is. Gravity pulls it the other way, such as for walking around a planet |
| `mass` | Number, at least 0 | 70 | In kg: how hard it presses on what it stands on |
| `push_force` | Number, at least 0 | 300 | In newtons: how hard it pushes things out of its way. 0: they are like walls |
| `layer` | Any of `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | `1` | What it is. Usually one of them |
| `mask` | Any of `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | `1`, `2`, `3`, `4`, `5`, `6`, `7`, `8`, `9`, `10`, `11`, `12`, `13`, `14`, `15`, `16`, `17`, `18`, `19`, `20`, `21`, `22`, `23`, `24`, `25`, `26`, `27`, `28`, `29`, `30`, `31`, `32` | The layers that it collides with. Both sides have to want it |
| `is_solid` (Solid) | Yes or no | yes | Others bump into it, and rays hit it. Without, only a TriggerArea notices it |
| `turns_with_ground` | Yes or no | yes | On a turning platform, it turns with it |
| `is_on_ground` (On ground) | Yes or no | no | Whether it stands on something, while the game runs. The Inspector only shows it. |
| `air_time` | Number, at least 0 | 0 | How many seconds ago it stood on something. 0 on the ground and while floating. The Inspector only shows it. |

## In code

Its number is `game->tree->character_controller`, and its struct is [`CHARACTER_CONTROLLER_COMP`](../components-in-code.md#character_controller_comp). How to use them: [Characters](../../characters.md).
