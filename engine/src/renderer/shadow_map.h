#pragma once

#include "defines.h"
#include "math/math_types.h"

#define SHADOW_MAP_CASCADE_COUNT 4

typedef struct SHADOW_MAP_CONFIG {
    u32 resolution;
    f32 ortho_half_extent;
    f32 near_clip;
    f32 far_clip;
    f32 depth_bias;
} SHADOW_MAP_CONFIG;

typedef struct SHADOW_CASCADE_DATA {
    Matrice4 light_spaces[SHADOW_MAP_CASCADE_COUNT];
    Vector4 split_depths;
} SHADOW_CASCADE_DATA;

/** @brief What the shadow atlas was last drawn with. Zeroed means that it wasn't drawn yet. */
typedef struct SHADOW_CACHE {
    b8 valid;
    u64 objects_revision;
    // The world shader has to sample with these, as they are what the atlas shows.
    SHADOW_CASCADE_DATA cascades;
} SHADOW_CACHE;

//START Directional shadow map helpers.
YAPI SHADOW_MAP_CONFIG shadow_map_config_default(void);
YAPI Matrice4 shadow_map_orthographic_zo(f32 left, f32 right, f32 bottom, f32 top, f32 near_clip, f32 far_clip);
YAPI Matrice4 shadow_map_compute_light_space(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config);
YAPI void shadow_map_compute_cascades(Vector3 light_direction, Vector3 camera_pos, Vector3 camera_forward, const SHADOW_MAP_CONFIG* config, SHADOW_CASCADE_DATA* out_cascades);
YAPI b8 shadow_map_aabb_intersects_light_space(const Matrice4* light_mvp, Vector3 local_min, Vector3 local_max);
/** @brief The six inward planes of a light space's box (dot(n, p) - w >= 0 inside), for culling shadow casters. */
YAPI void shadow_map_cull_planes(const Matrice4* light_space, Vector4 out_planes[6]);
/** @brief True if drawing the atlas again would give the same picture. objects_revision is RENDER_OBJECT_LIST's. */
YAPI b8 shadow_cache_is_current(const SHADOW_CACHE* cache, const SHADOW_CASCADE_DATA* cascades, u64 objects_revision);
//END Directional shadow map helpers.
