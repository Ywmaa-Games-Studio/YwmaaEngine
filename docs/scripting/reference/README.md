# Reference

Everything here is made from the engine itself: from its components, and from the comments in its headers. Don't change these pages by hand: change the comment, and run `zig build docs`.

New here? Start with the [guide](../README.md).

## Components

- [Transform](components/Transform.md): Where an entity is, how it is turned and how large it is, relative to its parent.
- [Name](components/Name.md): What people call the entity.
- [MeshInstance](components/MeshInstance.md): Shows a model where the entity is.
- [DirectionalLight](components/DirectionalLight.md): The sun: light from one direction, the same everywhere.
- [PointLight](components/PointLight.md): Shines in all directions from where the entity is, like a lamp.
- [Camera](components/Camera.md): What the player sees.
- [Sky](components/Sky.md): What is behind everything, and the light that comes from it.
- [Surroundings](components/Surroundings.md): The light and the sky around this scene when it is opened by itself, in the editor or to play it.
- [PictureEffect](components/PictureEffect.md): Changes the whole picture, such as fog or everything in gray, with a material whose shader has a picture().
- [MeshMaterials](components/MeshMaterials.md): Other materials for single parts of the entity's MeshInstance.
- [RigidBody](components/RigidBody.md): Makes the entity fall, push and be pushed while the game runs.
- [Collider](components/Collider.md): The shape that others bump into.
- [TriggerArea](components/TriggerArea.md): Tells the game's code which bodies come in and go out, such as at a door or in water.
- [CharacterController](components/CharacterController.md): Somebody who walks, such as a player or an enemy: up stairs and slopes, along walls and on moving platforms.
- [AudioSource](components/AudioSource.md): A sound that comes from where the entity is, or music that is the same everywhere.
- [AudioListener](components/AudioListener.md): Hears in place of the camera, such as a character that the camera looks at from far away.
- [Animator](components/Animator.md): Plays the animations of the entity's MeshInstance, such as those of a character from a glTF file: one at the start, and others when the game's code says so.
- [JointAttachment](components/JointAttachment.md): Rigidly attaches this entity (and its subtree) to a socket or joint of a target entity's skeleton.
- [TimelinePlayer](components/TimelinePlayer.md): Plays a .y_anim timeline clip driving reflected component properties and events on this entity or its subtree.
- [Text](components/Text.md): Letters in the world, such as on a sign.
- [AreaSwitch](components/AreaSwitch.md): Switches entities on or off when a character comes near, such as the light in a room.
- [Script](components/Script.md): Attaches a script module instance from any registered SCRIPT_BACKEND.

## Functions and types

- [The game's library](game.md): `GAME_LIB`, what the engine calls, and `GAME`, what it gives you.
- [Properties](properties.md): The table that tells the editor and files what is in a component.
- [Entities and components](world.md): Register component types, make and remove entities, and go through them with queries.
- [The running scene](scene-tree.md): Parents and children, and the numbers of the engine's components.
- [Scene files](scene-files.md): Add scenes to the game while it runs, and what is in a `.y_scene` file.
- [Physics](physics.md): What is in an area, what touches what, pushing bodies, and rays.
- [Sound](sound.md): Play the sounds of entities, or one that belongs to none.
- [Animation](animation.md): Play the animations of models, read their events, and change poses.
- [Clips in code](clips-in-code.md): Make animations, and copy and change those of models.
- [Poses](poses.md): Read clips and mix them without entities.
- [The engine's components in code](components-in-code.md): The structs behind Transform, PointLight and the others.
- [Input](input.md): Keys, mouse, touch, gamepads and headsets.
- [Input actions](input-actions.md): Names such as "jump" in place of keys, which players can change.
- [Systems](systems.md): Code that says what it reads and writes, and runs on several cores.
- [Queries on several cores](parallel-queries.md): One query over many entities, shared by all cores.
- [Vectors and colors](math-types.md): `Vector3`, `Quaternion`, `Color` and the like.
- [Math](math.md): Functions for numbers, vectors, rotations and matrices.
- [Names](names.md): `yname`: texts that are compared often, as numbers.
- [Messages](log.md): Write to the console.
- [Lines for finding mistakes](debug-lines.md): Draw lines, boxes and arrows in the world for one frame.
- [Performance](performance.md): Show how fast the game runs.
- [Running a game without a window](running-without-a-window.md): For tests and servers.
