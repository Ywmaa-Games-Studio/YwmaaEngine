# The engine's components in code

The structs behind Transform, PointLight and the others.

```c
#include "scene/builtin_components.h"
```

The component types of every scene tree ([`scene_tree.h`](scene-tree.md)). They are plain data without pointers. The comment above each one starts with the name it is registered with, which is also its name in files. What files, the Inspector and undo know of them is in `builtin_components.c`. WorldTransform and Hierarchy aren't there: they are made while the program runs.

### TRANSFORM_COMP

```c
typedef struct TRANSFORM_COMP {
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} TRANSFORM_COMP;
```

"Transform": where an entity is, relative to its parent. Without one, an entity isn't drawn, and its children are placed as if they were its parent's.

### WORLD_TRANSFORM_COMP

```c
typedef struct WORLD_TRANSFORM_COMP {
    _Alignas(16) Matrice4 matrix;
} WORLD_TRANSFORM_COMP;
```

"WorldTransform": where an entity with a Transform is in the world. [`scene_tree_update`](scene-tree.md#scene_tree_update) adds and writes it, so only read it. Spawning an entity with it (without a value) saves adding it later.

### HIERARCHY_COMP

```c
typedef struct HIERARCHY_COMP {
    ENTITY_HANDLE parent;  // ENTITY_HANDLE_INVALID for a root
    ENTITY_HANDLE first_child;
    ENTITY_HANDLE last_child;
    ENTITY_HANDLE next_sibling;
    ENTITY_HANDLE prev_sibling;
    u32 depth;  // 0 for a root
} HIERARCHY_COMP;
```

"Hierarchy": an entity's place in the tree. Entities without parent and children don't need it. Only read it: [`scene_tree_parent_set`](scene-tree.md#scene_tree_parent_set) and the like change it. If it is added by hand, then without a value.

### NAME_COMP

```c
typedef struct NAME_COMP {
    yname name;
} NAME_COMP;
```

"Name": what people call an entity. Several can have the same one.

### MESH_INSTANCE_COMP

```c
typedef struct MESH_INSTANCE_COMP {
    // A model file, or SCENE_BOX_MESH. A part of a model shows the whole file for now.
    ASSET_ID mesh;
    // A .y_material file for all of the model, or ASSET_ID_NONE for the model's own ones. MeshMaterials goes before it.
    ASSET_ID material_override;
    b8 is_hidden;
} MESH_INSTANCE_COMP;
```

"MeshInstance": shows a model where the entity is.

### MESH_MATERIALS_MAX

```c
#define MESH_MATERIALS_MAX 32
```

More than any model should have, as each costs a draw call.

### MESH_MATERIAL_SLOT

```c
typedef struct MESH_MATERIAL_SLOT {
    // What the model calls it: the key of the part, "mat:Fur", as in the .import file.
    yname slot;
    // A .y_material file. ASSET_ID_NONE: the model's own.
    ASSET_ID material;
} MESH_MATERIAL_SLOT;
```

### MESH_MATERIALS_COMP

```c
typedef struct MESH_MATERIALS_COMP {
    YLIST(MESH_MATERIAL_SLOT, MESH_MATERIALS_MAX) slots;
} MESH_MATERIALS_COMP;
```

"MeshMaterials": other materials for single parts of the entity's MeshInstance. Only entities that need it have one.

### SCENE_BOX_MESH

```c
#define SCENE_BOX_MESH ((ASSET_ID){.hi = 0x7e320c0aeb9e479eULL, .lo = 0x833f4b5c6c3ec864ULL})
```

A box with sides of length 1, which needs no file.

### DIRECTIONAL_LIGHT_COMP

```c
typedef struct DIRECTIONAL_LIGHT_COMP {
    Color color;
} DIRECTIONAL_LIGHT_COMP;
```

"DirectionalLight": the sun. It shines along the entity's -Z axis. If there are several, one is used until it is gone.

### POINT_LIGHT_COMP

```c
typedef struct POINT_LIGHT_COMP {
    Color color;
    // The light fades to nothing at this distance. A smaller range is faster to draw. 0: as far as it can be seen.
    f32 range;
    // The brightness at a distance d is 1 / (falloff_constant + falloff_linear * d + falloff_quadratic * d * d).
    f32 falloff_constant;
    f32 falloff_linear;
    f32 falloff_quadratic;
} POINT_LIGHT_COMP;
```

"PointLight": shines in all directions from where the entity is.

### CAMERA_COMP

```c
typedef struct CAMERA_COMP {
    // From the bottom to the top of the picture.
    f32 fov_degrees;
    f32 near_clip;
    f32 far_clip;
    // If several are active, one is used until it isn't anymore.
    b8 is_active;
} CAMERA_COMP;
```

"Camera": looks along the entity's -Z axis. The scale isn't used.

### SKY_COMP

```c
typedef struct SKY_COMP {
    // A .y_sky file (resources/loaders/sky_loader.h).
    ASSET_ID sky;
    // How bright it is, and how much light comes from it. Can be changed in every frame, without tree->dirty.
    f32 brightness;
} SKY_COMP;
```

"Sky": what is behind everything, and the light that comes from it. If there are several, one is used until it is gone. It needs no Transform.

### SURROUNDINGS_COMP

```c
typedef struct SURROUNDINGS_COMP {
    // A scene with a DirectionalLight and a Sky, for example. Those of this scene itself count in place of them.
    ASSET_ID scene;
} SURROUNDINGS_COMP;
```

"Surroundings": the light and the sky around this scene when it is opened by itself, in the editor or to play it. Only that of a scene's first entity counts, and not in a scene that is put into another one (`scene/scene_surroundings.h`).

### TEXT_COMP

```c
typedef struct TEXT_COMP {
    // UTF-8, with "\n" for a new line. Not yet from right to left, or with joined letters.
    char text[TEXT_MODEL_TEXT_MAX];
    // A .ttf or .ttc file. ASSET_ID_NONE: the engine's.
    ASSET_ID font;
    // In meters, from the top of a high letter to the bottom of a low one.
    f32 size;
    // In meters: longer lines go on in the next one. 0: only where the text says so.
    f32 width;
    // Times the size, from one line to the next.
    f32 line_height;
    E_TEXT_ALIGNMENT alignment;
    Color color;
} TEXT_COMP;
```

"Text": letters in the world, such as on a sign (`resources/text_model.h`). They look along the entity's +Z axis, and the middle of all lines is where the entity is. No light falls on them.

### PICTURE_EFFECT_COMP

```c
typedef struct PICTURE_EFFECT_COMP {
    // A .y_material file whose shader has a picture() (renderer/material_shader.h). The shader also says if it comes before or after bloom and tonemapping.
    ASSET_ID material;
    // Those with a lower number come first. At most 8 can be active.
    i32 order;
    b8 is_active;
} PICTURE_EFFECT_COMP;
```

"PictureEffect": changes the whole picture, such as fog, or everything in gray. The UI stays as it is. It needs no Transform.

## Physics (scene/scene_physics.h)

### E_RIGID_BODY_TYPE

```c
typedef enum E_RIGID_BODY_TYPE {
    RIGID_BODY_DYNAMIC,    // Falls, and is pushed by others.
    RIGID_BODY_KINEMATIC,  // Goes where its Transform goes, and pushes dynamic ones. For platforms and doors.
    RIGID_BODY_STATIC,     // Stays. The same as a Collider without a RigidBody.
} E_RIGID_BODY_TYPE;
```

### RIGID_BODY_COMP

```c
typedef struct RIGID_BODY_COMP {
    E_RIGID_BODY_TYPE type;
    // In kg. 0: from the size and the density of its colliders.
    f32 mass;
    // The part of its speed that it loses per second. With 0, a ball rolls forever.
    f32 linear_damping;
    // The same for turning.
    f32 angular_damping;
    // Times the scene's gravity. 0: it floats. Below 0: it rises.
    f32 gravity_factor;
    // In m/s: at the start what it begins with, and while the game runs how fast it is. Only for dynamic ones, as the next one.
    Vector3 linear_velocity;
    // In radians per second, around each axis.
    Vector3 angular_velocity;
    // In newtons, in the world's directions, in every step until it is changed: wind, or an engine. It never sleeps with it.
    Vector3 constant_force;
    // For small fast things such as bullets, so that they don't go through thin walls. Costs more.
    b8 is_continuous;
    b8 never_sleeps;
    // What it begins and ends to touch is in scene_physics_contact_events.
    b8 reports_contacts;
    // And in every step what it still touches.
    b8 reports_stay;
} RIGID_BODY_COMP;
```

"RigidBody": a thing that moves by physics while the game runs. Its shape are the Colliders of the entity and of everything below it that has no RigidBody or TriggerArea of its own, all together. After changing it through a pointer, set `tree->dirty`.

### E_COLLIDER_SHAPE

```c
typedef enum E_COLLIDER_SHAPE {
    COLLIDER_BOX,
    COLLIDER_SPHERE,
    COLLIDER_CAPSULE,
    COLLIDER_CYLINDER,
    COLLIDER_HULL,
    COLLIDER_MESH,
} E_COLLIDER_SHAPE;
```

### COLLIDER_COMP

```c
typedef struct COLLIDER_COMP {
    E_COLLIDER_SHAPE shape;
    // Where its middle is, from the entity.
    Vector3 center;
    // A box: from side to side, in meters.
    Vector3 size;
    // A sphere, a capsule or a cylinder.
    f32 radius;
    // A capsule with its round ends, or a cylinder. Along Y.
    f32 height;
    // In kg/m³, for a RigidBody without a mass. Water has 1000.
    f32 density;
    // A hull or a mesh: the model with the triangles. ASSET_ID_NONE: that of the entity's MeshInstance.
    ASSET_ID mesh;
    // Of a body with several colliders, the average of these two counts.
    f32 friction;
    f32 restitution;
    // Bits. Two bodies touch if each one's mask has a bit of the other's layer. A body with several colliders has all of their bits.
    u32 layer;
    u32 mask;
} COLLIDER_COMP;
```

"Collider": what an entity collides with. It belongs to the nearest RigidBody or TriggerArea on the entity or above it. Without one, it stands still, such as a floor. It gets larger with the entity's scale: a sphere by the largest axis, a capsule and a cylinder by the larger one of X and Z, and by Y for the height.

### TRIGGER_AREA_COMP

```c
typedef struct TRIGGER_AREA_COMP {
    b8 is_active;
    // Also what stands still, such as walls. Costs more.
    b8 detects_static;
    // Also tells in every step who is still inside.
    b8 reports_stay;
} TRIGGER_AREA_COMP;
```

"TriggerArea": tells which bodies come in and go out: [`scene_physics_area_events`](physics.md#scene_physics_area_events). Its shape are Colliders, as for a RigidBody, but nothing bumps into them. It goes where its Transform goes. It doesn't notice other areas.

### AREA_SWITCH_COMP

```c
typedef struct AREA_SWITCH_COMP {
    // On while somebody is inside, and off otherwise. If several have the same one, it is on while somebody is in any of them.
    ENTITY_HANDLE on_inside;
    // The other way round. If an entity is both for different ones, it is off if any of them says so.
    ENTITY_HANDLE off_inside;
} AREA_SWITCH_COMP;
```

"AreaSwitch": switches entities on and off when somebody with a CharacterController comes into the TriggerArea of the same entity (`scene/scene_switch.h`). It is with an entity and everything below it: what is off isn't drawn, gives no light, changes no picture and plays no animation. Bodies and sounds go on. While nobody in the scene has a CharacterController, everything is on.

### E_CHARACTER_MOTION

```c
typedef enum E_CHARACTER_MOTION {
    CHARACTER_WALKING,   // Gravity, the ground, slopes and steps.
    CHARACTER_FLOATING,  // Flying, swimming or in space: it goes where its velocity points, and walls stop it.
} E_CHARACTER_MOTION;
```

### CHARACTER_CONTROLLER_COMP

```c
typedef struct CHARACTER_CONTROLLER_COMP {
    // In m/s, in the world's directions. Write how fast it should go. After a step, it is what walls left of that. On the
    // ground it is relative to the ground, so with 0 it stands still on a moving platform. For a jump, write how fast it goes up.
    Vector3 velocity;
    E_CHARACTER_MOTION motion;
    // Of all of it, in meters. Write a smaller one to crouch: it shrinks at once, and only grows when there is room.
    f32 height;
    f32 radius;
    // In degrees. It can't walk up what is steeper, and slides down there.
    f32 slope_limit;
    // It walks up and down steps of up to this height, in meters.
    f32 step_height;
    // Times the scene's gravity. 0: the game does the falling itself.
    f32 gravity_factor;
    // Where its head is, in the world. The capsule stands along it, and gravity pulls the other way.
    Vector3 up;
    // In kg: how hard it presses on what it stands on.
    f32 mass;
    // In newtons: how hard it pushes things out of its way, at most. 0: they are like walls.
    f32 push_force;
    // Bits, as in Collider.
    u32 layer;
    u32 mask;
    // Only read it: how many seconds ago it stood on something. 0 on the ground and while floating.
    f32 air_time;
    // Others bump into it, and rays hit it. Without, only a TriggerArea notices it.
    b8 is_solid;
    // Whether the entity turns with a turning platform.
    b8 turns_with_ground;
    // Only read it. On what: scene_physics_character_ground.
    b8 is_on_ground;
} CHARACTER_CONTROLLER_COMP;
```

"CharacterController": somebody who walks: a player, an enemy. The game writes `velocity`, and each step moves it by that: up slopes and steps, along walls, and with the platform it stands on. Its shape is an upright capsule, whose lowest point is where the entity is. It needs a Transform, and neither a RigidBody nor a Collider. It grows with the entity's scale: the height by Y, and the radius by the larger one of X and Z. Everything here can be changed at any time, without `tree->dirty`.

## Sound (scene/scene_audio.h)

### E_AUDIO_FALLOFF

```c
typedef enum E_AUDIO_FALLOFF {
    AUDIO_FALLOFF_NATURAL,  // Half as loud at twice the distance.
    AUDIO_FALLOFF_LINEAR,   // Evenly, from min_distance to max_distance.
} E_AUDIO_FALLOFF;
```

### AUDIO_SOURCE_COMP

```c
typedef struct AUDIO_SOURCE_COMP {
    // A .wav, .flac, .ogg or .mp3 file.
    ASSET_ID sound;
    // 1: as in the file. 0: silent, and the time goes on.
    f32 volume;
    // 2: an octave higher, in half the time. From 1/16 to 8.
    f32 pitch;
    // From the beginning again after the end.
    b8 is_looping;
    // When the game starts, or when the entity is made.
    b8 plays_at_start;
    // Quieter when it is farther away, and from the side where it is. Without it, or without a Transform, it is the same everywhere.
    b8 is_3d;
    E_AUDIO_FALLOFF falloff;
    // In meters. Up to here it has its full volume.
    f32 min_distance;
    // In meters. From here on it isn't heard, and costs next to nothing. 0: it is never too far.
    f32 max_distance;
    // How many of it can be heard at once if it is played again before it ends. 1: it begins again.
    u32 max_voices;
    // Mixer bus name (Master, Music, SFX, Voice, UI). Empty: Master.
    yname bus;
} AUDIO_SOURCE_COMP;
```

"AudioSource": a sound that is heard from where the entity is, or everywhere, such as music. It plays at the start, or when the game says [`scene_audio_play`](sound.md#scene_audio_play). Everything here but `sound` can be changed while it plays, without `tree->dirty`.

### AUDIO_LISTENER_COMP

```c
typedef struct AUDIO_LISTENER_COMP {
    // If several are active, one is used until it isn't anymore.
    b8 is_active;
} AUDIO_LISTENER_COMP;
```

"AudioListener": hears in place of the camera, such as a character that the camera looks at from far away. Its right ear is at the entity's +X side. It needs a Transform.

### ANIMATOR_CLIP_OVERRIDES_MAX

```c
#define ANIMATOR_CLIP_OVERRIDES_MAX 16U
```

Maximum dynamic clip remaps on one Animator component.

### ANIMATOR_EXTRA_CLIPS_MAX

```c
#define ANIMATOR_EXTRA_CLIPS_MAX 8U
```

Maximum extra .`y_anim` skeletal clips referenced by one Animator component.

### E_ANIMATOR_LOD_MODE

```c
typedef enum E_ANIMATOR_LOD_MODE {
    ANIMATOR_LOD_AUTO = 0,            // Screen-size/distance throttling + off-screen CullPose
    ANIMATOR_LOD_ALWAYS_FULL = 1,     // Always evaluate at full frame rate
    ANIMATOR_LOD_CULL_POSE = 2,       // Off-screen ticks state/events/root-motion with zero bone sampling
    ANIMATOR_LOD_CULL_COMPLETELY = 3, // Off-screen pauses completely and catches up on re-entry
} E_ANIMATOR_LOD_MODE;
```

### ANIMATOR_CLIP_OVERRIDE

```c
typedef struct ANIMATOR_CLIP_OVERRIDE {
    // Clip name as referenced by the animation graph.
    yname clip;
    // Replacement clip name in the model (or clips set in code).
    yname replacement;
} ANIMATOR_CLIP_OVERRIDE;
```

### ANIMATOR_COMP

```c
typedef struct ANIMATOR_COMP {
    // As the model calls it. YNAME_NONE: its first one. Another one is played from the next scene_animation_play on.
    yname clip;
    // 2: twice as fast. 0: it stands still. Below 0: backwards. For all clips, and can be changed while one plays, without tree->dirty.
    f32 speed;
    // `clip` begins again after its end.
    b8 is_looping;
    // `clip` plays when the game starts, or when the entity is made.
    b8 plays_at_start;
    // Optional .y_anim_graph asset. When set, replaces single-clip playback.
    ASSET_ID graph;
    // Optional clip remaps so one graph can drive multiple characters with different clip names.
    YLIST(ANIMATOR_CLIP_OVERRIDE, ANIMATOR_CLIP_OVERRIDES_MAX) clip_overrides;
    // Optional external .y_anim skeletal clip assets usable beside the model's own clips.
    YLIST(ASSET_ID, ANIMATOR_EXTRA_CLIPS_MAX) extra_clips;
    // Optional root motion extraction mode (Off, XZ+Yaw keeping Y bob, or Full 3D).
    E_YANIM_ROOT_MOTION_MODE root_motion;
    // Optional root joint name for extraction (YNAME_NONE = auto-detect root/hips).
    yname root_joint;
    // How extracted root motion deltas are applied (Manual pull API, Transform, CharacterController, or RigidBody).
    E_YANIM_ROOT_MOTION_APPLY root_motion_apply;
    // Target entity receiving auto-applied root motion (ENTITY_HANDLE_INVALID = self).
    ENTITY_HANDLE root_motion_target;
    // Distance/frustum update-rate LOD policy.
    E_ANIMATOR_LOD_MODE lod_mode;
} ANIMATOR_COMP;
```

"Animator": plays the animations of the entity's MeshInstance ([`scene/scene_animation.h`](animation.md)), such as those of a character from a glTF file. Either plays a single clip at the start, or runs an animation graph (.`y_anim_graph`) with state machines, blend trees, masks, additive layers, slots and optional clip overrides. The clip's events, such as steps, are in the model's import settings.

### JOINT_ATTACHMENT_COMP

```c
typedef struct JOINT_ATTACHMENT_COMP {
    // Animated entity carrying the Animator/MeshInstance. ENTITY_HANDLE_INVALID: parent entity.
    ENTITY_HANDLE target;
    // Socket name (checked first) or skeleton joint name.
    yname joint;
    b8 inherit_rotation;
    b8 inherit_scale;
} JOINT_ATTACHMENT_COMP;
```

"JointAttachment": rigidly follows a skeleton joint or named socket on a target entity (or parent entity if target is invalid), propagating world transforms to descendants with zero 1-frame lag.

### TIMELINE_PLAYER_COMP

```c
typedef struct TIMELINE_PLAYER_COMP {
    ASSET_ID clip;
    f32 speed;
    b8 is_looping;
    b8 plays_at_start;
} TIMELINE_PLAYER_COMP;
```

"TimelinePlayer": plays a unified .`y_anim` timeline clip driving reflected [`YPROPERTY_DESC`](properties.md#yproperty_desc) component properties (Transform, Light, Camera, AudioSource, etc.) and events on this entity/subtree.

### TRANSFORM_COMP_DEFAULT

```c
#define TRANSFORM_COMP_DEFAULT ((TRANSFORM_COMP){.rotation = {{{0, 0, 0, 1}}}, .scale = {{{1, 1, 1}}}})
```

What the components have when they are added without a value, and what files leave out. Start with these when setting only some fields. The other components start with zeros.

### DIRECTIONAL_LIGHT_COMP_DEFAULT

```c
#define DIRECTIONAL_LIGHT_COMP_DEFAULT ((DIRECTIONAL_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}})
```

### POINT_LIGHT_COMP_DEFAULT

```c
#define POINT_LIGHT_COMP_DEFAULT ((POINT_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}, .falloff_constant = 1.0f, .falloff_linear = 0.35f, .falloff_quadratic = 0.44f})
```

### CAMERA_COMP_DEFAULT

```c
#define CAMERA_COMP_DEFAULT ((CAMERA_COMP){.fov_degrees = 45.0f, .near_clip = 0.1f, .far_clip = 1000.0f, .is_active = true})
```

### SKY_COMP_DEFAULT

```c
#define SKY_COMP_DEFAULT ((SKY_COMP){.brightness = 1.0f})
```

### TEXT_COMP_DEFAULT

```c
#define TEXT_COMP_DEFAULT ((TEXT_COMP){.size = 0.2f, .line_height = 1.2f, .alignment = TEXT_ALIGNMENT_CENTER, .color = {{{1, 1, 1, 1}}}})
```

### PICTURE_EFFECT_COMP_DEFAULT

```c
#define PICTURE_EFFECT_COMP_DEFAULT ((PICTURE_EFFECT_COMP){.is_active = true})
```

### RIGID_BODY_COMP_DEFAULT

```c
#define RIGID_BODY_COMP_DEFAULT ((RIGID_BODY_COMP){.linear_damping = 0.05f, .angular_damping = 0.05f, .gravity_factor = 1.0f})
```

### COLLIDER_COMP_DEFAULT

```c
#define COLLIDER_COMP_DEFAULT ((COLLIDER_COMP){.size = {{{1, 1, 1}}}, .radius = 0.5f, .height = 2.0f, .density = 1000.0f, .friction = 0.5f, .layer = 1U, .mask = 0xFFFFFFFFU})
```

### TRIGGER_AREA_COMP_DEFAULT

```c
#define TRIGGER_AREA_COMP_DEFAULT ((TRIGGER_AREA_COMP){.is_active = true})
```

### AUDIO_SOURCE_COMP_DEFAULT

```c
#define AUDIO_SOURCE_COMP_DEFAULT ((AUDIO_SOURCE_COMP){.volume = 1.0f, .pitch = 1.0f, .is_3d = true, .min_distance = 1.0f, .max_distance = 50.0f, .max_voices = 1})
```

### ANIMATOR_COMP_DEFAULT

```c
#define ANIMATOR_COMP_DEFAULT ((ANIMATOR_COMP){.speed = 1.0f, .is_looping = true, .plays_at_start = true})
```

### JOINT_ATTACHMENT_COMP_DEFAULT

```c
#define JOINT_ATTACHMENT_COMP_DEFAULT ((JOINT_ATTACHMENT_COMP){.inherit_rotation = true, .inherit_scale = true})
```

### TIMELINE_PLAYER_COMP_DEFAULT

```c
#define TIMELINE_PLAYER_COMP_DEFAULT ((TIMELINE_PLAYER_COMP){.speed = 1.0f, .is_looping = true, .plays_at_start = true})
```

### AUDIO_LISTENER_COMP_DEFAULT

```c
#define AUDIO_LISTENER_COMP_DEFAULT ((AUDIO_LISTENER_COMP){.is_active = true})
```

### CHARACTER_CONTROLLER_COMP_DEFAULT

```c
#define CHARACTER_CONTROLLER_COMP_DEFAULT ((CHARACTER_CONTROLLER_COMP){.height = 1.8f, .radius = 0.3f, .slope_limit = 45.0f, .step_height = 0.3f, .gravity_factor = 1.0f, .up = {{{0, 1, 0}}}, .mass = 70.0f, .push_force = 300.0f, .layer = 1U, .mask = 0xFFFFFFFFU, .is_solid = true, .turns_with_ground = true})
```
