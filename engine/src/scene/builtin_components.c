// The names here are in scene files. To change one, keep the old one with .old_name.

#include "builtin_components.h"

#include "assets/asset_types.h"
#include "builtin_properties.h"

#include <math.h>

YPROPERTY_STRUCT(TRANSFORM_COMP, TRANSFORM_COMP_DEFAULT,
    YPROPERTY_VEC3(TRANSFORM_COMP, position, YPROP_ALL),
    YPROPERTY_QUAT(TRANSFORM_COMP, rotation, YPROP_ALL),
    YPROPERTY_VEC3(TRANSFORM_COMP, scale, YPROP_ALL));

YPROPERTY_STRUCT(NAME_COMP, ((NAME_COMP){0}),
    YPROPERTY_YNAME(NAME_COMP, name, YPROP_ALL));

YPROPERTY_STRUCT(MESH_INSTANCE_COMP, ((MESH_INSTANCE_COMP){0}),
    YPROPERTY_ASSET_ID(MESH_INSTANCE_COMP, mesh, YPROP_ALL, .asset_type = ASSET_TYPE_MODEL),
    YPROPERTY_ASSET_ID(MESH_INSTANCE_COMP, material_override, YPROP_ALL, .asset_type = ASSET_TYPE_MATERIAL, .tooltip = "Instead of the material of the model's first part"),
    YPROPERTY_BOOL(MESH_INSTANCE_COMP, is_hidden, YPROP_ALL, .label = "Hidden"));

YPROPERTY_STRUCT(DIRECTIONAL_LIGHT_COMP, DIRECTIONAL_LIGHT_COMP_DEFAULT,
    YPROPERTY_COLOR(DIRECTIONAL_LIGHT_COMP, color, YPROP_ALL));

YPROPERTY_STRUCT(POINT_LIGHT_COMP, POINT_LIGHT_COMP_DEFAULT,
    YPROPERTY_COLOR(POINT_LIGHT_COMP, color, YPROP_ALL),
    YPROPERTY_F32(POINT_LIGHT_COMP, range, YPROP_ALL, .max = INFINITY, .tooltip = "Where the light ends. 0: as far as it can be seen"),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_constant, YPROP_ALL, .max = INFINITY),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_linear, YPROP_ALL, .max = INFINITY),
    YPROPERTY_F32(POINT_LIGHT_COMP, falloff_quadratic, YPROP_ALL, .max = INFINITY));

YPROPERTY_STRUCT(CAMERA_COMP, CAMERA_COMP_DEFAULT,
    YPROPERTY_F32(CAMERA_COMP, fov_degrees, YPROP_ALL, .min = 1.0, .max = 179.0, .label = "Field of view", .tooltip = "From the bottom to the top of the picture, in degrees"),
    YPROPERTY_F32(CAMERA_COMP, near_clip, YPROP_ALL, .min = 0.001, .max = INFINITY),
    YPROPERTY_F32(CAMERA_COMP, far_clip, YPROP_ALL, .min = 0.001, .max = INFINITY),
    YPROPERTY_BOOL(CAMERA_COMP, is_active, YPROP_ALL, .label = "Active"));

YPROPERTY_STRUCT(SKY_COMP, ((SKY_COMP){0}),
    YPROPERTY_ASSET_ID(SKY_COMP, sky, YPROP_ALL, .asset_type = ASSET_TYPE_SKY));

const BUILTIN_PROPERTIES builtin_properties = {
    .transform = YSTRUCT_OF(TRANSFORM_COMP),
    .name = YSTRUCT_OF(NAME_COMP),
    .mesh_instance = YSTRUCT_OF(MESH_INSTANCE_COMP),
    .directional_light = YSTRUCT_OF(DIRECTIONAL_LIGHT_COMP),
    .point_light = YSTRUCT_OF(POINT_LIGHT_COMP),
    .camera = YSTRUCT_OF(CAMERA_COMP),
    .sky = YSTRUCT_OF(SKY_COMP),
};
