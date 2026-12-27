# RigidBody

*A component of the engine.*

Makes the entity fall, push and be pushed while the game runs. It needs a Transform and a Collider, on the entity or below it.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `type` | One of `dynamic`, `kinematic`, `static` | `dynamic` | Dynamic: falls and is pushed. Kinematic: only moved by the game, and pushes others. Static: stays |
| `mass` | Number, at least 0 | 0 | In kg. 0: from the size and the density of its colliders |
| `linear_damping` | Number, at least 0 | 0.05 | The part of its speed that it loses per second. With 0, a ball rolls forever |
| `angular_damping` | Number, at least 0 | 0.05 | The same for turning |
| `gravity_factor` | Number | 1 | Times the gravity. 0: it floats. Below 0: it rises |
| `linear_velocity` | x, y, z | 0, 0, 0 | In m/s. What it begins with, and while the game runs how fast it is. Dynamic only |
| `angular_velocity` | x, y, z | 0, 0, 0 | In radians per second around each axis. The same as above |
| `constant_force` | x, y, z | 0, 0, 0 | In newtons, all the time, such as wind. Dynamic only |
| `is_continuous` (Continuous) | Yes or no | no | For small fast things such as bullets, so that they don't go through thin walls. Costs more |
| `never_sleeps` | Yes or no | no | Otherwise it costs nothing while it lies still |
| `reports_contacts` | Yes or no | no | Tells the game's code what it begins and ends to touch |
| `reports_stay` | Yes or no | no | With the one above: also in every step what it still touches |

## In code

Its number is `game->tree->rigid_body`, and its struct is [`RIGID_BODY_COMP`](../components-in-code.md#rigid_body_comp). How to use them: [Physics](../../physics.md).
