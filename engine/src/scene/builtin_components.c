// The names here are in scene files. To change one, keep the old one with .old_name.

#include "builtin_components.h"

#include "assets/asset_types.h"
#include "builtin_properties.h"

#include <math.h>

YPROPERTY_STRUCT(TRANSFORM_COMP, TRANSFORM_COMP_DEFAULT,
    YPROPERTY_VEC3(TRANSFORM_COMP, position, YPROP_ALL, .tooltip = YHELP("In meters, from the parent")),
    YPROPERTY_QUAT(TRANSFORM_COMP, rotation, YPROP_ALL, .tooltip = YHELP("How it is turned. The Inspector shows it in degrees")),
    YPROPERTY_VEC3(TRANSFORM_COMP, scale, YPROP_ALL, .tooltip = YHELP("1: as large as it was made")));

YPROPERTY_STRUCT(NAME_COMP, ((NAME_COMP){0}),
    YPROPERTY_YNAME(NAME_COMP, name, YPROP_ALL));

YPROPERTY_STRUCT(MESH_INSTANCE_COMP, ((MESH_INSTANCE_COMP){0}),
    YPROPERTY_ASSET_ID(MESH_INSTANCE_COMP, mesh, YPROP_ALL, .asset_type = ASSET_TYPE_MODEL, .tooltip = YHELP("The model file")),
    YPROPERTY_ASSET_ID(MESH_INSTANCE_COMP, material_override, YPROP_ALL, .asset_type = ASSET_TYPE_MATERIAL, .tooltip = YHELP("Instead of all materials of the model")),
    YPROPERTY_BOOL(MESH_INSTANCE_COMP, is_hidden, YPROP_ALL, .label = "Hidden", .tooltip = YHELP("It stays in the scene, but isn't drawn")));

YPROPERTY_STRUCT(MESH_MATERIAL_SLOT, ((MESH_MATERIAL_SLOT){0}),
    YPROPERTY_YNAME(MESH_MATERIAL_SLOT, slot, YPROP_ALL, .tooltip = YHELP("What the model calls the material of this part")),
    YPROPERTY_ASSET_ID(MESH_MATERIAL_SLOT, material, YPROP_ALL, .asset_type = ASSET_TYPE_MATERIAL, .tooltip = YHELP("Empty: the model's own")));

YPROPERTY_STRUCT(MESH_MATERIALS_COMP, ((MESH_MATERIALS_COMP){0}),
    YPROPERTY_LIST(MESH_MATERIALS_COMP, slots, YPROPERTY_NESTED(MESH_MATERIALS_COMP, slots.items[0], MESH_MATERIAL_SLOT, 0), YPROP_ALL, .tooltip = YHELP("One for each part that has another material")));

YPROPERTY_STRUCT(DIRECTIONAL_LIGHT_COMP, DIRECTIONAL_LIGHT_COMP_DEFAULT,
    YPROPERTY_COLOR(DIRECTIONAL_LIGHT_COMP, color, YPROP_ALL, .tooltip = YHELP("Values above 1 make it brighter")));

YPROPERTY_STRUCT(POINT_LIGHT_COMP, POINT_LIGHT_COMP_DEFAULT,
    YPROPERTY_COLOR(POINT_LIGHT_COMP, color, YPROP_ALL, .tooltip = YHELP("Values above 1 make it brighter")),
    YPROPERTY_F32(POINT_LIGHT_COMP, range, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("Where the light ends, in meters. 0: as far as it can be seen")),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_constant, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("Higher: darker everywhere. The brightness at a distance d is 1 / (constant + linear * d + quadratic * d * d)")),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_linear, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("Higher: it gets darker sooner with the distance")),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_quadratic, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("Higher: it gets much darker far away")));

YPROPERTY_STRUCT(CAMERA_COMP, CAMERA_COMP_DEFAULT,
    YPROPERTY_F32(CAMERA_COMP, fov_degrees, YPROP_ALL, .min = 1.0, .max = 179.0, .label = "Field of view", .tooltip = YHELP("From the bottom to the top of the picture, in degrees")),
    YPROPERTY_F32(CAMERA_COMP, near_clip, YPROP_ALL, .min = 0.001, .max = INFINITY, .tooltip = YHELP("What is nearer than this isn't drawn, in meters")),
    YPROPERTY_F32(CAMERA_COMP, far_clip, YPROP_ALL, .min = 0.001, .max = INFINITY, .tooltip = YHELP("What is farther away than this isn't drawn, in meters")),
    YPROPERTY_BOOL(CAMERA_COMP, is_active, YPROP_ALL, .label = "Active", .tooltip = YHELP("Whether the game looks through it")));

YPROPERTY_STRUCT(SKY_COMP, SKY_COMP_DEFAULT,
    YPROPERTY_ASSET_ID(SKY_COMP, sky, YPROP_ALL, .asset_type = ASSET_TYPE_SKY, .tooltip = YHELP("A .y_sky file")),
    YPROPERTY_F32(SKY_COMP, brightness, YPROP_ALL, .max = 16.0, .step = 0.05, .tooltip = YHELP("1: as in its pictures. Lower: darker, and less light comes from it")));

YPROPERTY_STRUCT(SURROUNDINGS_COMP, ((SURROUNDINGS_COMP){0}),
    YPROPERTY_ASSET_ID(SURROUNDINGS_COMP, scene, YPROP_ALL, .asset_type = ASSET_TYPE_SCENE, .tooltip = YHELP("A scene with a sun and a sky, for example. If this scene has its own, those count")));

static const YENUM_VALUE text_alignments[] = {YENUM("left", TEXT_ALIGNMENT_LEFT, .label = "Left"), YENUM("center", TEXT_ALIGNMENT_CENTER, .label = "Center"), YENUM("right", TEXT_ALIGNMENT_RIGHT, .label = "Right")};
YPROPERTY_STRUCT(TEXT_COMP, TEXT_COMP_DEFAULT,
    YPROPERTY_STRING(TEXT_COMP, text, YPROP_ALL, .tooltip = YHELP("What it says")),
    YPROPERTY_ASSET_ID(TEXT_COMP, font, YPROP_ALL, .asset_type = ASSET_TYPE_FONT, .tooltip = YHELP("A .ttf or .ttc file. Empty: the engine's own")),
    YPROPERTY_F32(TEXT_COMP, size, YPROP_ALL, .min = 0.001, .max = INFINITY, .step = 0.01, .tooltip = YHELP("How high a line is, in meters")),
    YPROPERTY_F32(TEXT_COMP, width, YPROP_ALL, .max = INFINITY, .step = 0.1, .tooltip = YHELP("In meters. Longer lines go on in the next one. 0: they are as long as they are")),
    YPROPERTY_F32(TEXT_COMP, line_height, YPROP_ALL, .max = 10.0, .step = 0.05, .tooltip = YHELP("From one line to the next, times the size")),
    YPROPERTY_ENUM(TEXT_COMP, alignment, text_alignments, YPROP_ALL, .tooltip = YHELP("Where shorter lines are")),
    YPROPERTY_COLOR(TEXT_COMP, color, YPROP_ALL, .tooltip = YHELP("Values above 1 let it glow")));

YPROPERTY_STRUCT(PICTURE_EFFECT_COMP, PICTURE_EFFECT_COMP_DEFAULT,
    YPROPERTY_ASSET_ID(PICTURE_EFFECT_COMP, material, YPROP_ALL, .asset_type = ASSET_TYPE_MATERIAL, .tooltip = YHELP("One with a .y_picture.wgsl shader")),
    YPROPERTY_I32(PICTURE_EFFECT_COMP, order, YPROP_ALL, .tooltip = YHELP("If there are several, those with a lower number come first")),
    YPROPERTY_BOOL(PICTURE_EFFECT_COMP, is_active, YPROP_ALL, .label = "Active", .tooltip = YHELP("Switched off, it costs nothing")));

//START Physics
static const YENUM_VALUE rigid_body_types[] = {YENUM("dynamic", RIGID_BODY_DYNAMIC, .label = "Dynamic"), YENUM("kinematic", RIGID_BODY_KINEMATIC, .label = "Kinematic"), YENUM("static", RIGID_BODY_STATIC, .label = "Static")};
YPROPERTY_STRUCT(RIGID_BODY_COMP, RIGID_BODY_COMP_DEFAULT,
    YPROPERTY_ENUM(RIGID_BODY_COMP, type, rigid_body_types, YPROP_ALL, .tooltip = YHELP("Dynamic: falls and is pushed. Kinematic: only moved by the game, and pushes others. Static: stays")),
    YPROPERTY_F32(RIGID_BODY_COMP, mass, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("In kg. 0: from the size and the density of its colliders")),
    YPROPERTY_F32(RIGID_BODY_COMP, linear_damping, YPROP_ALL, .max = INFINITY, .step = 0.01, .tooltip = YHELP("The part of its speed that it loses per second. With 0, a ball rolls forever")),
    YPROPERTY_F32(RIGID_BODY_COMP, angular_damping, YPROP_ALL, .max = INFINITY, .step = 0.01, .tooltip = YHELP("The same for turning")),
    YPROPERTY_F32(RIGID_BODY_COMP, gravity_factor, YPROP_ALL, .min = -INFINITY, .max = INFINITY, .step = 0.1, .tooltip = YHELP("Times the gravity. 0: it floats. Below 0: it rises")),
    YPROPERTY_VEC3(RIGID_BODY_COMP, linear_velocity, YPROP_ALL, .tooltip = YHELP("In m/s. What it begins with, and while the game runs how fast it is. Dynamic only")),
    YPROPERTY_VEC3(RIGID_BODY_COMP, angular_velocity, YPROP_ALL, .tooltip = YHELP("In radians per second around each axis. The same as above")),
    YPROPERTY_VEC3(RIGID_BODY_COMP, constant_force, YPROP_ALL, .tooltip = YHELP("In newtons, all the time, such as wind. Dynamic only")),
    YPROPERTY_BOOL(RIGID_BODY_COMP, is_continuous, YPROP_ALL, .label = "Continuous", .tooltip = YHELP("For small fast things such as bullets, so that they don't go through thin walls. Costs more")),
    YPROPERTY_BOOL(RIGID_BODY_COMP, never_sleeps, YPROP_ALL, .tooltip = YHELP("Otherwise it costs nothing while it lies still")),
    YPROPERTY_BOOL(RIGID_BODY_COMP, reports_contacts, YPROP_ALL, .tooltip = YHELP("Tells the game's code what it begins and ends to touch")),
    YPROPERTY_BOOL(RIGID_BODY_COMP, reports_stay, YPROP_ALL, .tooltip = YHELP("With the one above: also in every step what it still touches")));

static const YENUM_VALUE collider_shapes[] = {YENUM("box", COLLIDER_BOX, .label = "Box"), YENUM("sphere", COLLIDER_SPHERE, .label = "Sphere"), YENUM("capsule", COLLIDER_CAPSULE, .label = "Capsule"), YENUM("cylinder", COLLIDER_CYLINDER, .label = "Cylinder"), YENUM("hull", COLLIDER_HULL, .label = "Hull"), YENUM("mesh", COLLIDER_MESH, .label = "Mesh")};
static const YENUM_VALUE layers[] = {
    YENUM("1", 1LL << 0), YENUM("2", 1LL << 1), YENUM("3", 1LL << 2), YENUM("4", 1LL << 3), YENUM("5", 1LL << 4), YENUM("6", 1LL << 5), YENUM("7", 1LL << 6), YENUM("8", 1LL << 7),
    YENUM("9", 1LL << 8), YENUM("10", 1LL << 9), YENUM("11", 1LL << 10), YENUM("12", 1LL << 11), YENUM("13", 1LL << 12), YENUM("14", 1LL << 13), YENUM("15", 1LL << 14), YENUM("16", 1LL << 15),
    YENUM("17", 1LL << 16), YENUM("18", 1LL << 17), YENUM("19", 1LL << 18), YENUM("20", 1LL << 19), YENUM("21", 1LL << 20), YENUM("22", 1LL << 21), YENUM("23", 1LL << 22), YENUM("24", 1LL << 23),
    YENUM("25", 1LL << 24), YENUM("26", 1LL << 25), YENUM("27", 1LL << 26), YENUM("28", 1LL << 27), YENUM("29", 1LL << 28), YENUM("30", 1LL << 29), YENUM("31", 1LL << 30), YENUM("32", 1LL << 31)};
YPROPERTY_STRUCT(COLLIDER_COMP, COLLIDER_COMP_DEFAULT,
    YPROPERTY_ENUM(COLLIDER_COMP, shape, collider_shapes, YPROP_ALL, .tooltip = YHELP("Hull: the model's outline without hollows, for things that move. Mesh: every triangle, for things that stay")),
    YPROPERTY_VEC3(COLLIDER_COMP, center, YPROP_ALL | YPROP_POINT, .tooltip = YHELP("Where its middle is, from the entity")),
    YPROPERTY_VEC3(COLLIDER_COMP, size, YPROP_ALL, .min = 0.0, .max = INFINITY, .tooltip = YHELP("Box: from side to side, before the entity's scale")),
    YPROPERTY_F32(COLLIDER_COMP, radius, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("Sphere, capsule and cylinder")),
    YPROPERTY_F32(COLLIDER_COMP, height, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("Capsule with its round ends, and cylinder. Along Y")),
    YPROPERTY_ASSET_ID(COLLIDER_COMP, mesh, YPROP_ALL, .asset_type = ASSET_TYPE_MODEL, .tooltip = YHELP("Hull and mesh: the model. Empty: that of the entity's MeshInstance")),
    YPROPERTY_F32(COLLIDER_COMP, density, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("In kg per cubic meter, for a RigidBody without a mass. Water: 1000. Wood: about 600")),
    YPROPERTY_F32(COLLIDER_COMP, friction, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("0: like ice. 1: like rubber")),
    YPROPERTY_F32(COLLIDER_COMP, restitution, YPROP_ALL, .max = 1.0, .step = 0.05, .label = "Bounce", .tooltip = YHELP("0: doesn't bounce. 1: keeps all its speed")),
    YPROPERTY_FLAGS(COLLIDER_COMP, layer, layers, YPROP_ALL, .tooltip = YHELP("What it is. Usually one of them")),
    YPROPERTY_FLAGS(COLLIDER_COMP, mask, layers, YPROP_ALL, .tooltip = YHELP("The layers that it collides with. Both sides have to want it")));

YPROPERTY_STRUCT(TRIGGER_AREA_COMP, TRIGGER_AREA_COMP_DEFAULT,
    YPROPERTY_BOOL(TRIGGER_AREA_COMP, is_active, YPROP_ALL, .label = "Active", .tooltip = YHELP("Switched off, everything in it goes out")),
    YPROPERTY_BOOL(TRIGGER_AREA_COMP, detects_static, YPROP_ALL, .tooltip = YHELP("Also what stands still, such as walls. Costs more")),
    YPROPERTY_BOOL(TRIGGER_AREA_COMP, reports_stay, YPROP_ALL, .tooltip = YHELP("Also tells in every step who is still inside")));

YPROPERTY_STRUCT(AREA_SWITCH_COMP, ((AREA_SWITCH_COMP){0}),
    YPROPERTY_ENTITY_HANDLE(AREA_SWITCH_COMP, on_inside, YPROP_ALL, .tooltip = YHELP("Only seen while a character is in the area, with everything below it")),
    YPROPERTY_ENTITY_HANDLE(AREA_SWITCH_COMP, off_inside, YPROP_ALL, .tooltip = YHELP("Only seen while no character is in the area, with everything below it")));

static const YENUM_VALUE character_motions[] = {YENUM("walking", CHARACTER_WALKING, .label = "Walking"), YENUM("floating", CHARACTER_FLOATING, .label = "Floating")};
YPROPERTY_STRUCT(CHARACTER_CONTROLLER_COMP, CHARACTER_CONTROLLER_COMP_DEFAULT,
    YPROPERTY_VEC3(CHARACTER_CONTROLLER_COMP, velocity, YPROP_ALL, .tooltip = YHELP("In m/s. The game's code writes how fast it should go, and reads what walls left of it")),
    YPROPERTY_ENUM(CHARACTER_CONTROLLER_COMP, motion, character_motions, YPROP_ALL, .tooltip = YHELP("Walking: with gravity, slopes and steps. Floating: for flying, swimming and space")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, height, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("In meters, all of it. The entity is at its feet. A smaller one while the game runs is crouching")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, radius, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("In meters. Half as wide as it is")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, slope_limit, YPROP_ALL, .max = 90.0, .step = 1.0, .tooltip = YHELP("In degrees. It can't walk up what is steeper, and slides down there")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, step_height, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("In meters. It walks up and down stairs with steps of up to this height")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, gravity_factor, YPROP_ALL, .min = -INFINITY, .max = INFINITY, .step = 0.1, .tooltip = YHELP("Times the gravity. 0: the game's code does the falling")),
    YPROPERTY_VEC3(CHARACTER_CONTROLLER_COMP, up, YPROP_ALL, .tooltip = YHELP("Where its head is. Gravity pulls it the other way, such as for walking around a planet")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, mass, YPROP_ALL, .max = INFINITY, .tooltip = YHELP("In kg: how hard it presses on what it stands on")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, push_force, YPROP_ALL, .max = INFINITY, .step = 10.0, .tooltip = YHELP("In newtons: how hard it pushes things out of its way. 0: they are like walls")),
    YPROPERTY_FLAGS(CHARACTER_CONTROLLER_COMP, layer, layers, YPROP_ALL, .tooltip = YHELP("What it is. Usually one of them")),
    YPROPERTY_FLAGS(CHARACTER_CONTROLLER_COMP, mask, layers, YPROP_ALL, .tooltip = YHELP("The layers that it collides with. Both sides have to want it")),
    YPROPERTY_BOOL(CHARACTER_CONTROLLER_COMP, is_solid, YPROP_ALL, .label = "Solid", .tooltip = YHELP("Others bump into it, and rays hit it. Without, only a TriggerArea notices it")),
    YPROPERTY_BOOL(CHARACTER_CONTROLLER_COMP, turns_with_ground, YPROP_ALL, .tooltip = YHELP("On a turning platform, it turns with it")),
    YPROPERTY_BOOL(CHARACTER_CONTROLLER_COMP, is_on_ground, YPROP_INSPECT | YPROP_READONLY, .label = "On ground", .tooltip = YHELP("Whether it stands on something, while the game runs")),
    YPROPERTY_F32(CHARACTER_CONTROLLER_COMP, air_time, YPROP_INSPECT | YPROP_READONLY, .max = INFINITY, .tooltip = YHELP("How many seconds ago it stood on something. 0 on the ground and while floating")));
//END Physics

//START Sound
static const YENUM_VALUE audio_falloffs[] = {YENUM("natural", AUDIO_FALLOFF_NATURAL, .label = "Natural"), YENUM("linear", AUDIO_FALLOFF_LINEAR, .label = "Linear")};
YPROPERTY_STRUCT(AUDIO_SOURCE_COMP, AUDIO_SOURCE_COMP_DEFAULT,
    YPROPERTY_ASSET_ID(AUDIO_SOURCE_COMP, sound, YPROP_ALL, .asset_type = ASSET_TYPE_AUDIO, .tooltip = YHELP("A .wav, .flac, .ogg or .mp3 file")),
    YPROPERTY_F32(AUDIO_SOURCE_COMP, volume, YPROP_ALL, .max = INFINITY, .step = 0.05, .tooltip = YHELP("1: as in the file. 0: silent")),
    YPROPERTY_F32(AUDIO_SOURCE_COMP, pitch, YPROP_ALL, .min = 0.0625, .max = 8.0, .step = 0.05, .tooltip = YHELP("2: an octave higher, and twice as fast")),
    YPROPERTY_BOOL(AUDIO_SOURCE_COMP, is_looping, YPROP_ALL, .label = "Looping", .tooltip = YHELP("From the beginning again after the end")),
    YPROPERTY_BOOL(AUDIO_SOURCE_COMP, plays_at_start, YPROP_ALL, .label = "Plays At Start", .tooltip = YHELP("When the game starts, or when the entity is made. Without, the game's code starts it")),
    YPROPERTY_BOOL(AUDIO_SOURCE_COMP, is_3d, YPROP_ALL, .label = "3D", .tooltip = YHELP("It comes from where the entity is, and is quieter farther away. Without, it is the same everywhere, such as music")),
    YPROPERTY_ENUM(AUDIO_SOURCE_COMP, falloff, audio_falloffs, YPROP_ALL, .tooltip = YHELP("Natural: half as loud at twice the distance. Linear: evenly quieter up to the maximal distance")),
    YPROPERTY_F32(AUDIO_SOURCE_COMP, min_distance, YPROP_ALL, .max = INFINITY, .step = 0.1, .tooltip = YHELP("In meters. Up to here it has its full volume")),
    YPROPERTY_F32(AUDIO_SOURCE_COMP, max_distance, YPROP_ALL, .max = INFINITY, .step = 1.0, .tooltip = YHELP("In meters. From here on it isn't heard. 0: it is never too far")),
    YPROPERTY_U32(AUDIO_SOURCE_COMP, max_voices, YPROP_ALL, .min = 1.0, .max = 64.0, .tooltip = YHELP("How many of it can be heard at once if it is played again before it ends. 1: it begins again")),
    YPROPERTY_YNAME(AUDIO_SOURCE_COMP, bus, YPROP_ALL, .tooltip = YHELP("Mixer bus name (Master, Music, SFX, Voice, UI). Empty: Master")));

YPROPERTY_STRUCT(AUDIO_LISTENER_COMP, AUDIO_LISTENER_COMP_DEFAULT,
    YPROPERTY_BOOL(AUDIO_LISTENER_COMP, is_active, YPROP_ALL, .label = "Active", .tooltip = YHELP("Whether it hears in place of the camera")));
//END Sound

YPROPERTY_STRUCT(ANIMATOR_CLIP_OVERRIDE, ((ANIMATOR_CLIP_OVERRIDE){0}),
    YPROPERTY_YNAME(ANIMATOR_CLIP_OVERRIDE, clip, YPROP_ALL, .tooltip = YHELP("Clip name in the animation graph")),
    YPROPERTY_YNAME(ANIMATOR_CLIP_OVERRIDE, replacement, YPROP_ALL, .tooltip = YHELP("Clip name in the model to play instead")));

static const YENUM_VALUE root_motion_modes[] = {
    YENUM("off", YANIM_ROOT_MOTION_OFF, .label = "Off"),
    YENUM("xz_yaw", YANIM_ROOT_MOTION_XZ_YAW, .label = "XZ + Yaw"),
    YENUM("full_3d", YANIM_ROOT_MOTION_FULL_3D, .label = "Full 3D")};
static const YENUM_VALUE root_motion_applies[] = {
    YENUM("manual", YANIM_ROOT_APPLY_MANUAL, .label = "Manual"),
    YENUM("transform", YANIM_ROOT_APPLY_TRANSFORM, .label = "Transform"),
    YENUM("character", YANIM_ROOT_APPLY_CHARACTER, .label = "Character Controller"),
    YENUM("rigid_body", YANIM_ROOT_APPLY_RIGID_BODY, .label = "Rigid Body")};
static const YENUM_VALUE animator_lod_modes[] = {
    YENUM("auto", ANIMATOR_LOD_AUTO, .label = "Auto"),
    YENUM("always_full", ANIMATOR_LOD_ALWAYS_FULL, .label = "Always Full"),
    YENUM("cull_pose", ANIMATOR_LOD_CULL_POSE, .label = "Cull Pose"),
    YENUM("cull_completely", ANIMATOR_LOD_CULL_COMPLETELY, .label = "Cull Completely")};

YPROPERTY_STRUCT(ANIMATOR_COMP, ANIMATOR_COMP_DEFAULT,
    YPROPERTY_YNAME(ANIMATOR_COMP, clip, YPROP_ALL, .tooltip = YHELP("An animation of the model. Empty: its first one")),
    YPROPERTY_F32(ANIMATOR_COMP, speed, YPROP_ALL, .min = -INFINITY, .max = INFINITY, .step = 0.05, .tooltip = YHELP("2: twice as fast. 0: it stands still. Below 0: backwards")),
    YPROPERTY_BOOL(ANIMATOR_COMP, is_looping, YPROP_ALL, .label = "Looping", .tooltip = YHELP("From the beginning again after the end")),
    YPROPERTY_BOOL(ANIMATOR_COMP, plays_at_start, YPROP_ALL, .label = "Plays At Start", .tooltip = YHELP("When the game starts, or when the entity is made. Without, the game's code starts it")),
    YPROPERTY_ASSET_ID(ANIMATOR_COMP, graph, YPROP_ALL, .asset_type = ASSET_TYPE_ANIM_GRAPH, .tooltip = YHELP("A .y_anim_graph file. When set, drives the animation instead of clip")),
    YPROPERTY_LIST(ANIMATOR_COMP, clip_overrides, YPROPERTY_NESTED(ANIMATOR_COMP, clip_overrides.items[0], ANIMATOR_CLIP_OVERRIDE, 0), YPROP_ALL, .tooltip = YHELP("Remap graph clip names to different clips on this character")),
    YPROPERTY_LIST(ANIMATOR_COMP, extra_clips, YPROPERTY_ASSET_ID(ANIMATOR_COMP, extra_clips.items[0], 0, .asset_type = ASSET_TYPE_ANIM_CLIP), YPROP_ALL, .tooltip = YHELP("Additional .y_anim skeletal clips usable beside the model's own clips")),
    YPROPERTY_ENUM(ANIMATOR_COMP, root_motion, root_motion_modes, YPROP_ALL, .label = "Root Motion", .tooltip = YHELP("Extract root bone deltas (XZ+Yaw preserves hip bob; Full 3D extracts all axes)")),
    YPROPERTY_YNAME(ANIMATOR_COMP, root_joint, YPROP_ALL, .label = "Root Joint", .tooltip = YHELP("Root joint name for extraction. Empty: auto-detect root/hips")),
    YPROPERTY_ENUM(ANIMATOR_COMP, root_motion_apply, root_motion_applies, YPROP_ALL, .label = "Apply Root Motion", .tooltip = YHELP("Where extracted root deltas are applied")),
    YPROPERTY_ENTITY_HANDLE(ANIMATOR_COMP, root_motion_target, YPROP_ALL, .label = "Root Motion Target", .tooltip = YHELP("Entity driven by root motion. Empty: self")),
    YPROPERTY_ENUM(ANIMATOR_COMP, lod_mode, animator_lod_modes, YPROP_ALL, .label = "LOD Mode", .tooltip = YHELP("Distance/frustum update-rate throttling policy")));

YPROPERTY_STRUCT(JOINT_ATTACHMENT_COMP, JOINT_ATTACHMENT_COMP_DEFAULT,
    YPROPERTY_ENTITY_HANDLE(JOINT_ATTACHMENT_COMP, target, YPROP_ALL, .tooltip = YHELP("Animated entity with the skeleton. Empty: parent entity")),
    YPROPERTY_YNAME(JOINT_ATTACHMENT_COMP, joint, YPROP_ALL, .tooltip = YHELP("Socket name (preferred) or skeleton joint name")),
    YPROPERTY_BOOL(JOINT_ATTACHMENT_COMP, inherit_rotation, YPROP_ALL, .label = "Inherit Rotation"),
    YPROPERTY_BOOL(JOINT_ATTACHMENT_COMP, inherit_scale, YPROP_ALL, .label = "Inherit Scale"));

YPROPERTY_STRUCT(TIMELINE_PLAYER_COMP, TIMELINE_PLAYER_COMP_DEFAULT,
    YPROPERTY_ASSET_ID(TIMELINE_PLAYER_COMP, clip, YPROP_ALL, .asset_type = ASSET_TYPE_ANIM_CLIP, .tooltip = YHELP("A .y_anim timeline clip")),
    YPROPERTY_F32(TIMELINE_PLAYER_COMP, speed, YPROP_ALL, .min = -INFINITY, .max = INFINITY, .step = 0.05),
    YPROPERTY_BOOL(TIMELINE_PLAYER_COMP, is_looping, YPROP_ALL, .label = "Looping"),
    YPROPERTY_BOOL(TIMELINE_PLAYER_COMP, plays_at_start, YPROP_ALL, .label = "Plays At Start"));

const BUILTIN_PROPERTIES builtin_properties = {
    .transform = YSTRUCT_OF(TRANSFORM_COMP),
    .name = YSTRUCT_OF(NAME_COMP),
    .mesh_instance = YSTRUCT_OF(MESH_INSTANCE_COMP),
    .directional_light = YSTRUCT_OF(DIRECTIONAL_LIGHT_COMP),
    .point_light = YSTRUCT_OF(POINT_LIGHT_COMP),
    .camera = YSTRUCT_OF(CAMERA_COMP),
    .sky = YSTRUCT_OF(SKY_COMP),
    .surroundings = YSTRUCT_OF(SURROUNDINGS_COMP),
    .picture_effect = YSTRUCT_OF(PICTURE_EFFECT_COMP),
    .mesh_materials = YSTRUCT_OF(MESH_MATERIALS_COMP),
    .rigid_body = YSTRUCT_OF(RIGID_BODY_COMP),
    .collider = YSTRUCT_OF(COLLIDER_COMP),
    .trigger_area = YSTRUCT_OF(TRIGGER_AREA_COMP),
    .character_controller = YSTRUCT_OF(CHARACTER_CONTROLLER_COMP),
    .audio_source = YSTRUCT_OF(AUDIO_SOURCE_COMP),
    .audio_listener = YSTRUCT_OF(AUDIO_LISTENER_COMP),
    .animator = YSTRUCT_OF(ANIMATOR_COMP),
    .joint_attachment = YSTRUCT_OF(JOINT_ATTACHMENT_COMP),
    .timeline_player = YSTRUCT_OF(TIMELINE_PLAYER_COMP),
    .text = YSTRUCT_OF(TEXT_COMP),
    .area_switch = YSTRUCT_OF(AREA_SWITCH_COMP),
};
