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

YPROPERTY_STRUCT(SKY_COMP, ((SKY_COMP){0}),
    YPROPERTY_ASSET_ID(SKY_COMP, sky, YPROP_ALL, .asset_type = ASSET_TYPE_SKY, .tooltip = YHELP("A .y_sky file")));

const BUILTIN_PROPERTIES builtin_properties = {
    .transform = YSTRUCT_OF(TRANSFORM_COMP),
    .name = YSTRUCT_OF(NAME_COMP),
    .mesh_instance = YSTRUCT_OF(MESH_INSTANCE_COMP),
    .directional_light = YSTRUCT_OF(DIRECTIONAL_LIGHT_COMP),
    .point_light = YSTRUCT_OF(POINT_LIGHT_COMP),
    .camera = YSTRUCT_OF(CAMERA_COMP),
    .sky = YSTRUCT_OF(SKY_COMP),
    .mesh_materials = YSTRUCT_OF(MESH_MATERIALS_COMP),
};
