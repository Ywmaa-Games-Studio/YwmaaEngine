#pragma once
// The component types of every scene tree (scene_tree.h). They are plain data without pointers. The comment above each
// one starts with the name it is registered with, which is also its name in files. What files, the Inspector and undo know
// of them is in builtin_components.c. WorldTransform and Hierarchy aren't there: they are made while the program runs.

#include "animation/yanim_root_motion.h"
#include "resources/text_model.h"
#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "math/math_types.h"
#include "yworld.h"

/** @brief "Transform": where an entity is, relative to its parent. Without one, an entity isn't drawn, and its children are placed as if they were its parent's. */
typedef struct TRANSFORM_COMP {
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} TRANSFORM_COMP;

/**
 * @brief "WorldTransform": where an entity with a Transform is in the world. scene_tree_update adds and writes it, so only
 * read it. Spawning an entity with it (without a value) saves adding it later.
 */
typedef struct WORLD_TRANSFORM_COMP {
    _Alignas(16) Matrice4 matrix;
} WORLD_TRANSFORM_COMP;

/**
 * @brief "Hierarchy": an entity's place in the tree. Entities without parent and children don't need it. Only read it:
 * scene_tree_parent_set and the like change it. If it is added by hand, then without a value.
 */
typedef struct HIERARCHY_COMP {
    ENTITY_HANDLE parent;  // ENTITY_HANDLE_INVALID for a root
    ENTITY_HANDLE first_child;
    ENTITY_HANDLE last_child;
    ENTITY_HANDLE next_sibling;
    ENTITY_HANDLE prev_sibling;
    u32 depth;  // 0 for a root
} HIERARCHY_COMP;

/** @brief "Name": what people call an entity. Several can have the same one. */
typedef struct NAME_COMP {
    yname name;
} NAME_COMP;

/** @brief "MeshInstance": shows a model where the entity is. */
typedef struct MESH_INSTANCE_COMP {
    /** @brief A model file, or SCENE_BOX_MESH. A part of a model shows the whole file for now. */
    ASSET_ID mesh;
    /** @brief A .y_material file for all of the model, or ASSET_ID_NONE for the model's own ones. MeshMaterials goes before it. */
    ASSET_ID material_override;
    b8 is_hidden;
} MESH_INSTANCE_COMP;

/** @brief More than any model should have, as each costs a draw call. */
#define MESH_MATERIALS_MAX 32

typedef struct MESH_MATERIAL_SLOT {
    /** @brief What the model calls it: the key of the part, "mat:Fur", as in the .import file. */
    yname slot;
    /** @brief A .y_material file. ASSET_ID_NONE: the model's own. */
    ASSET_ID material;
} MESH_MATERIAL_SLOT;

/** @brief "MeshMaterials": other materials for single parts of the entity's MeshInstance. Only entities that need it have one. */
typedef struct MESH_MATERIALS_COMP {
    YLIST(MESH_MATERIAL_SLOT, MESH_MATERIALS_MAX) slots;
} MESH_MATERIALS_COMP;

/** @brief A box with sides of length 1, which needs no file. */
#define SCENE_BOX_MESH ((ASSET_ID){.hi = 0x7e320c0aeb9e479eULL, .lo = 0x833f4b5c6c3ec864ULL})

/** @brief "DirectionalLight": the sun. It shines along the entity's -Z axis. If there are several, one is used until it is gone. */
typedef struct DIRECTIONAL_LIGHT_COMP {
    Color color;
} DIRECTIONAL_LIGHT_COMP;

/** @brief "PointLight": shines in all directions from where the entity is. */
typedef struct POINT_LIGHT_COMP {
    Color color;
    /** @brief The light fades to nothing at this distance. A smaller range is faster to draw. 0: as far as it can be seen. */
    f32 range;
    // The brightness at a distance d is 1 / (falloff_constant + falloff_linear * d + falloff_quadratic * d * d).
    f32 falloff_constant;
    f32 falloff_linear;
    f32 falloff_quadratic;
} POINT_LIGHT_COMP;

/** @brief "Camera": looks along the entity's -Z axis. The scale isn't used. */
typedef struct CAMERA_COMP {
    /** @brief From the bottom to the top of the picture. */
    f32 fov_degrees;
    f32 near_clip;
    f32 far_clip;
    /** @brief If several are active, one is used until it isn't anymore. */
    b8 is_active;
} CAMERA_COMP;

/** @brief "Sky": what is behind everything, and the light that comes from it. If there are several, one is used until it is gone. It needs no Transform. */
typedef struct SKY_COMP {
    /** @brief A .y_sky file (resources/loaders/sky_loader.h). */
    ASSET_ID sky;
    /** @brief How bright it is, and how much light comes from it. Can be changed in every frame, without tree->dirty. */
    f32 brightness;
} SKY_COMP;

/**
 * @brief "Surroundings": the light and the sky around this scene when it is opened by itself, in the editor or to play it. Only
 * that of a scene's first entity counts, and not in a scene that is put into another one (scene/scene_surroundings.h).
 */
typedef struct SURROUNDINGS_COMP {
    /** @brief A scene with a DirectionalLight and a Sky, for example. Those of this scene itself count in place of them. */
    ASSET_ID scene;
} SURROUNDINGS_COMP;

/**
 * @brief "Text": letters in the world, such as on a sign (resources/text_model.h). They look along the entity's +Z axis, and the
 * middle of all lines is where the entity is. No light falls on them.
 */
typedef struct TEXT_COMP {
    /** @brief UTF-8, with "\n" for a new line. Not yet from right to left, or with joined letters. */
    char text[TEXT_MODEL_TEXT_MAX];
    /** @brief A .ttf or .ttc file. ASSET_ID_NONE: the engine's. */
    ASSET_ID font;
    /** @brief In meters, from the top of a high letter to the bottom of a low one. */
    f32 size;
    /** @brief In meters: longer lines go on in the next one. 0: only where the text says so. */
    f32 width;
    /** @brief Times the size, from one line to the next. */
    f32 line_height;
    E_TEXT_ALIGNMENT alignment;
    Color color;
} TEXT_COMP;

/** @brief "PictureEffect": changes the whole picture, such as fog, or everything in gray. The UI stays as it is. It needs no Transform. */
typedef struct PICTURE_EFFECT_COMP {
    /** @brief A .y_material file whose shader has a picture() (renderer/material_shader.h). The shader also says if it comes before or after bloom and tonemapping. */
    ASSET_ID material;
    /** @brief Those with a lower number come first. At most 8 can be active. */
    i32 order;
    b8 is_active;
} PICTURE_EFFECT_COMP;

//START Physics (scene/scene_physics.h)
typedef enum E_RIGID_BODY_TYPE {
    RIGID_BODY_DYNAMIC,    // Falls, and is pushed by others.
    RIGID_BODY_KINEMATIC,  // Goes where its Transform goes, and pushes dynamic ones. For platforms and doors.
    RIGID_BODY_STATIC,     // Stays. The same as a Collider without a RigidBody.
} E_RIGID_BODY_TYPE;

/**
 * @brief "RigidBody": a thing that moves by physics while the game runs. Its shape are the Colliders of the entity and of
 * everything below it that has no RigidBody or TriggerArea of its own, all together. After changing it through a pointer, set
 * tree->dirty.
 */
typedef struct RIGID_BODY_COMP {
    E_RIGID_BODY_TYPE type;
    /** @brief In kg. 0: from the size and the density of its colliders. */
    f32 mass;
    /** @brief The part of its speed that it loses per second. With 0, a ball rolls forever. */
    f32 linear_damping;
    /** @brief The same for turning. */
    f32 angular_damping;
    /** @brief Times the scene's gravity. 0: it floats. Below 0: it rises. */
    f32 gravity_factor;
    /** @brief In m/s: at the start what it begins with, and while the game runs how fast it is. Only for dynamic ones, as the next one. */
    Vector3 linear_velocity;
    /** @brief In radians per second, around each axis. */
    Vector3 angular_velocity;
    /** @brief In newtons, in the world's directions, in every step until it is changed: wind, or an engine. It never sleeps with it. */
    Vector3 constant_force;
    /** @brief For small fast things such as bullets, so that they don't go through thin walls. Costs more. */
    b8 is_continuous;
    b8 never_sleeps;
    /** @brief What it begins and ends to touch is in scene_physics_contact_events. */
    b8 reports_contacts;
    /** @brief And in every step what it still touches. */
    b8 reports_stay;
} RIGID_BODY_COMP;

typedef enum E_COLLIDER_SHAPE {
    COLLIDER_BOX,
    COLLIDER_SPHERE,
    COLLIDER_CAPSULE,
    COLLIDER_CYLINDER,
    COLLIDER_HULL,
    COLLIDER_MESH,
} E_COLLIDER_SHAPE;

/**
 * @brief "Collider": what an entity collides with. It belongs to the nearest RigidBody or TriggerArea on the entity or above
 * it. Without one, it stands still, such as a floor. It gets larger with the entity's scale: a sphere by the largest axis, a
 * capsule and a cylinder by the larger one of X and Z, and by Y for the height.
 */
typedef struct COLLIDER_COMP {
    E_COLLIDER_SHAPE shape;
    /** @brief Where its middle is, from the entity. */
    Vector3 center;
    /** @brief A box: from side to side, in meters. */
    Vector3 size;
    /** @brief A sphere, a capsule or a cylinder. */
    f32 radius;
    /** @brief A capsule with its round ends, or a cylinder. Along Y. */
    f32 height;
    /** @brief In kg/m³, for a RigidBody without a mass. Water has 1000. */
    f32 density;
    /** @brief A hull or a mesh: the model with the triangles. ASSET_ID_NONE: that of the entity's MeshInstance. */
    ASSET_ID mesh;
    // Of a body with several colliders, the average of these two counts.
    f32 friction;
    f32 restitution;
    // Bits. Two bodies touch if each one's mask has a bit of the other's layer. A body with several colliders has all of their bits.
    u32 layer;
    u32 mask;
} COLLIDER_COMP;

/**
 * @brief "TriggerArea": tells which bodies come in and go out: scene_physics_area_events. Its shape are Colliders, as for a
 * RigidBody, but nothing bumps into them. It goes where its Transform goes. It doesn't notice other areas.
 */
typedef struct TRIGGER_AREA_COMP {
    b8 is_active;
    /** @brief Also what stands still, such as walls. Costs more. */
    b8 detects_static;
    /** @brief Also tells in every step who is still inside. */
    b8 reports_stay;
} TRIGGER_AREA_COMP;

/**
 * @brief "AreaSwitch": switches entities on and off when somebody with a CharacterController comes into the TriggerArea of the same
 * entity (scene/scene_switch.h). It is with an entity and everything below it: what is off isn't drawn, gives no light, changes no
 * picture and plays no animation. Bodies and sounds go on. While nobody in the scene has a CharacterController, everything is on.
 */
typedef struct AREA_SWITCH_COMP {
    /** @brief On while somebody is inside, and off otherwise. If several have the same one, it is on while somebody is in any of them. */
    ENTITY_HANDLE on_inside;
    /** @brief The other way round. If an entity is both for different ones, it is off if any of them says so. */
    ENTITY_HANDLE off_inside;
} AREA_SWITCH_COMP;

typedef enum E_CHARACTER_MOTION {
    CHARACTER_WALKING,   // Gravity, the ground, slopes and steps.
    CHARACTER_FLOATING,  // Flying, swimming or in space: it goes where its velocity points, and walls stop it.
} E_CHARACTER_MOTION;

/**
 * @brief "CharacterController": somebody who walks: a player, an enemy. The game writes `velocity`, and each step moves it by
 * that: up slopes and steps, along walls, and with the platform it stands on. Its shape is an upright capsule, whose lowest
 * point is where the entity is. It needs a Transform, and neither a RigidBody nor a Collider. It grows with the entity's scale:
 * the height by Y, and the radius by the larger one of X and Z. Everything here can be changed at any time, without tree->dirty.
 */
typedef struct CHARACTER_CONTROLLER_COMP {
    /**
     * @brief In m/s, in the world's directions. Write how fast it should go. After a step, it is what walls left of that. On the
     * ground it is relative to the ground, so with 0 it stands still on a moving platform. For a jump, write how fast it goes up.
     */
    Vector3 velocity;
    E_CHARACTER_MOTION motion;
    /** @brief Of all of it, in meters. Write a smaller one to crouch: it shrinks at once, and only grows when there is room. */
    f32 height;
    f32 radius;
    /** @brief In degrees. It can't walk up what is steeper, and slides down there. */
    f32 slope_limit;
    /** @brief It walks up and down steps of up to this height, in meters. */
    f32 step_height;
    /** @brief Times the scene's gravity. 0: the game does the falling itself. */
    f32 gravity_factor;
    /** @brief Where its head is, in the world. The capsule stands along it, and gravity pulls the other way. */
    Vector3 up;
    /** @brief In kg: how hard it presses on what it stands on. */
    f32 mass;
    /** @brief In newtons: how hard it pushes things out of its way, at most. 0: they are like walls. */
    f32 push_force;
    // Bits, as in Collider.
    u32 layer;
    u32 mask;
    /** @brief Only read it: how many seconds ago it stood on something. 0 on the ground and while floating. */
    f32 air_time;
    /** @brief Others bump into it, and rays hit it. Without, only a TriggerArea notices it. */
    b8 is_solid;
    /** @brief Whether the entity turns with a turning platform. */
    b8 turns_with_ground;
    /** @brief Only read it. On what: scene_physics_character_ground. */
    b8 is_on_ground;
} CHARACTER_CONTROLLER_COMP;
//END Physics

//START Sound (scene/scene_audio.h)
typedef enum E_AUDIO_FALLOFF {
    AUDIO_FALLOFF_NATURAL,  // Half as loud at twice the distance.
    AUDIO_FALLOFF_LINEAR,   // Evenly, from min_distance to max_distance.
} E_AUDIO_FALLOFF;

/**
 * @brief "AudioSource": a sound that is heard from where the entity is, or everywhere, such as music. It plays at the start, or when
 * the game says scene_audio_play. Everything here but `sound` can be changed while it plays, without tree->dirty.
 */
typedef struct AUDIO_SOURCE_COMP {
    /** @brief A .wav, .flac, .ogg or .mp3 file. */
    ASSET_ID sound;
    /** @brief 1: as in the file. 0: silent, and the time goes on. */
    f32 volume;
    /** @brief 2: an octave higher, in half the time. From 1/16 to 8. */
    f32 pitch;
    /** @brief From the beginning again after the end. */
    b8 is_looping;
    /** @brief When the game starts, or when the entity is made. */
    b8 plays_at_start;
    /** @brief Quieter when it is farther away, and from the side where it is. Without it, or without a Transform, it is the same everywhere. */
    b8 is_3d;
    E_AUDIO_FALLOFF falloff;
    /** @brief In meters. Up to here it has its full volume. */
    f32 min_distance;
    /** @brief In meters. From here on it isn't heard, and costs next to nothing. 0: it is never too far. */
    f32 max_distance;
    /** @brief How many of it can be heard at once if it is played again before it ends. 1: it begins again. */
    u32 max_voices;
    /** @brief Mixer bus name (Master, Music, SFX, Voice, UI). Empty: Master. */
    yname bus;
} AUDIO_SOURCE_COMP;

/**
 * @brief "AudioListener": hears in place of the camera, such as a character that the camera looks at from far away. Its right ear is
 * at the entity's +X side. It needs a Transform.
 */
typedef struct AUDIO_LISTENER_COMP {
    /** @brief If several are active, one is used until it isn't anymore. */
    b8 is_active;
} AUDIO_LISTENER_COMP;
//END Sound

/** @brief Maximum dynamic clip remaps on one Animator component. */
#define ANIMATOR_CLIP_OVERRIDES_MAX 16U
/** @brief Maximum extra .y_anim skeletal clips referenced by one Animator component. */
#define ANIMATOR_EXTRA_CLIPS_MAX 8U

typedef enum E_ANIMATOR_LOD_MODE {
    ANIMATOR_LOD_AUTO = 0,            // Screen-size/distance throttling + off-screen CullPose
    ANIMATOR_LOD_ALWAYS_FULL = 1,     // Always evaluate at full frame rate
    ANIMATOR_LOD_CULL_POSE = 2,       // Off-screen ticks state/events/root-motion with zero bone sampling
    ANIMATOR_LOD_CULL_COMPLETELY = 3, // Off-screen pauses completely and catches up on re-entry
} E_ANIMATOR_LOD_MODE;

typedef struct ANIMATOR_CLIP_OVERRIDE {
    /** @brief Clip name as referenced by the animation graph. */
    yname clip;
    /** @brief Replacement clip name in the model (or clips set in code). */
    yname replacement;
} ANIMATOR_CLIP_OVERRIDE;

/**
 * @brief "Animator": plays the animations of the entity's MeshInstance (scene/scene_animation.h), such as those of a character from a
 * glTF file. Either plays a single clip at the start, or runs an animation graph (.y_anim_graph) with state machines, blend trees,
 * masks, additive layers, slots and optional clip overrides. The clip's events, such as steps, are in the model's import settings.
 */
typedef struct ANIMATOR_COMP {
    /** @brief As the model calls it. YNAME_NONE: its first one. Another one is played from the next scene_animation_play on. */
    yname clip;
    /** @brief 2: twice as fast. 0: it stands still. Below 0: backwards. For all clips, and can be changed while one plays, without tree->dirty. */
    f32 speed;
    /** @brief `clip` begins again after its end. */
    b8 is_looping;
    /** @brief `clip` plays when the game starts, or when the entity is made. */
    b8 plays_at_start;
    /** @brief Optional .y_anim_graph asset. When set, replaces single-clip playback. */
    ASSET_ID graph;
    /** @brief Optional clip remaps so one graph can drive multiple characters with different clip names. */
    YLIST(ANIMATOR_CLIP_OVERRIDE, ANIMATOR_CLIP_OVERRIDES_MAX) clip_overrides;
    /** @brief Optional external .y_anim skeletal clip assets usable beside the model's own clips. */
    YLIST(ASSET_ID, ANIMATOR_EXTRA_CLIPS_MAX) extra_clips;
    /** @brief Optional root motion extraction mode (Off, XZ+Yaw keeping Y bob, or Full 3D). */
    E_YANIM_ROOT_MOTION_MODE root_motion;
    /** @brief Optional root joint name for extraction (YNAME_NONE = auto-detect root/hips). */
    yname root_joint;
    /** @brief How extracted root motion deltas are applied (Manual pull API, Transform, CharacterController, or RigidBody). */
    E_YANIM_ROOT_MOTION_APPLY root_motion_apply;
    /** @brief Target entity receiving auto-applied root motion (ENTITY_HANDLE_INVALID = self). */
    ENTITY_HANDLE root_motion_target;
    /** @brief Distance/frustum update-rate LOD policy. */
    E_ANIMATOR_LOD_MODE lod_mode;
} ANIMATOR_COMP;

/**
 * @brief "JointAttachment": rigidly follows a skeleton joint or named socket on a target entity
 * (or parent entity if target is invalid), propagating world transforms to descendants with zero 1-frame lag.
 */
typedef struct JOINT_ATTACHMENT_COMP {
    /** @brief Animated entity carrying the Animator/MeshInstance. ENTITY_HANDLE_INVALID: parent entity. */
    ENTITY_HANDLE target;
    /** @brief Socket name (checked first) or skeleton joint name. */
    yname joint;
    b8 inherit_rotation;
    b8 inherit_scale;
} JOINT_ATTACHMENT_COMP;

/**
 * @brief "TimelinePlayer": plays a unified .y_anim timeline clip driving reflected YPROPERTY_DESC
 * component properties (Transform, Light, Camera, AudioSource, etc.) and events on this entity/subtree.
 */
typedef struct TIMELINE_PLAYER_COMP {
    ASSET_ID clip;
    f32 speed;
    b8 is_looping;
    b8 plays_at_start;
} TIMELINE_PLAYER_COMP;

// What the components have when they are added without a value, and what files leave out. Start with these when setting only
// some fields. The other components start with zeros.
#define TRANSFORM_COMP_DEFAULT ((TRANSFORM_COMP){.rotation = {{{0, 0, 0, 1}}}, .scale = {{{1, 1, 1}}}})
#define DIRECTIONAL_LIGHT_COMP_DEFAULT ((DIRECTIONAL_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}})
#define POINT_LIGHT_COMP_DEFAULT ((POINT_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}, .falloff_constant = 1.0f, .falloff_linear = 0.35f, .falloff_quadratic = 0.44f})
#define CAMERA_COMP_DEFAULT ((CAMERA_COMP){.fov_degrees = 45.0f, .near_clip = 0.1f, .far_clip = 1000.0f, .is_active = true})
#define SKY_COMP_DEFAULT ((SKY_COMP){.brightness = 1.0f})
#define TEXT_COMP_DEFAULT ((TEXT_COMP){.size = 0.2f, .line_height = 1.2f, .alignment = TEXT_ALIGNMENT_CENTER, .color = {{{1, 1, 1, 1}}}})
#define PICTURE_EFFECT_COMP_DEFAULT ((PICTURE_EFFECT_COMP){.is_active = true})
#define RIGID_BODY_COMP_DEFAULT ((RIGID_BODY_COMP){.linear_damping = 0.05f, .angular_damping = 0.05f, .gravity_factor = 1.0f})
#define COLLIDER_COMP_DEFAULT ((COLLIDER_COMP){.size = {{{1, 1, 1}}}, .radius = 0.5f, .height = 2.0f, .density = 1000.0f, .friction = 0.5f, .layer = 1U, .mask = 0xFFFFFFFFU})
#define TRIGGER_AREA_COMP_DEFAULT ((TRIGGER_AREA_COMP){.is_active = true})
#define AUDIO_SOURCE_COMP_DEFAULT ((AUDIO_SOURCE_COMP){.volume = 1.0f, .pitch = 1.0f, .is_3d = true, .min_distance = 1.0f, .max_distance = 50.0f, .max_voices = 1})
#define ANIMATOR_COMP_DEFAULT ((ANIMATOR_COMP){.speed = 1.0f, .is_looping = true, .plays_at_start = true})
#define JOINT_ATTACHMENT_COMP_DEFAULT ((JOINT_ATTACHMENT_COMP){.inherit_rotation = true, .inherit_scale = true})
#define TIMELINE_PLAYER_COMP_DEFAULT ((TIMELINE_PLAYER_COMP){.speed = 1.0f, .is_looping = true, .plays_at_start = true})
#define AUDIO_LISTENER_COMP_DEFAULT ((AUDIO_LISTENER_COMP){.is_active = true})
#define CHARACTER_CONTROLLER_COMP_DEFAULT ((CHARACTER_CONTROLLER_COMP){.height = 1.8f, .radius = 0.3f, .slope_limit = 45.0f, .step_height = 0.3f, .gravity_factor = 1.0f, .up = {{{0, 1, 0}}}, .mass = 70.0f, .push_force = 300.0f, .layer = 1U, .mask = 0xFFFFFFFFU, .is_solid = true, .turns_with_ground = true})
