# JointAttachment

*A component of the engine.*

Rigidly attaches this entity (and its subtree) to a socket or joint of a target entity's skeleton.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `target` | Entity | none | Animated entity with the skeleton. Empty: parent entity |
| `joint` | Name | empty | Socket name (preferred) or skeleton joint name |
| `inherit_rotation` (Inherit Rotation) | Yes or no | yes |  |
| `inherit_scale` (Inherit Scale) | Yes or no | yes |  |

## In code

Its number is `game->tree->joint_attachment`, and its struct is [`JOINT_ATTACHMENT_COMP`](../components-in-code.md#joint_attachment_comp). How to use them: [Animation](../../animation.md).
