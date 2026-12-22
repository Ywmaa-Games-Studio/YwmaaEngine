#pragma once

#include "defines.h"
#include "math/math_types.h"

typedef struct SHADOW_MAP_CONFIG {
    u32 resolution;
    f32 ortho_half_extent;
    f32 near_clip;
    f32 far_clip;
    f32 depth_bias;
} SHADOW_MAP_CONFIG;

//START Directional shadow map helpers.
YAPI SHADOW_MAP_CONFIG shadow_map_config_default(void);
YAPI Matrice4 shadow_map_orthographic_zo(f32 left, f32 right, f32 bottom, f32 top, f32 near_clip, f32 far_clip);
YAPI Matrice4 shadow_map_compute_light_space(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config);
//END Directional shadow map helpers.
