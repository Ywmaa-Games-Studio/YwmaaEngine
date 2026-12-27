#pragma once

#include "defines.h"
#include "math/math_types.h"

#define SHADOW_MAP_CASCADE_COUNT 4
/** @brief How much larger the drawn boxes of the cascades are than what they have to cover. */
#define SHADOW_MAP_CACHE_MARGIN 1.25f
/** @brief A cascade is redrawn early, one per frame, once the camera used up this part of its margin. */
#define SHADOW_MAP_CACHE_EARLY 0.6f
/** @brief With shadow lag, no cascade shows a changed object more frames late than this. The nearest is never late. */
#define SHADOW_MAP_CACHE_MAX_FRAMES_LATE 3u

typedef struct SHADOW_MAP_CONFIG {
    // Of all cascades together, 2 x 2, without their margin.
    u32 resolution;
    f32 ortho_half_extent;
    f32 near_clip;
    f32 far_clip;
    f32 depth_bias;
} SHADOW_MAP_CONFIG;

/** @brief The boxes the cascades have to cover for one camera position, and what they are drawn with to do so. */
typedef struct SHADOW_CASCADE_DATA {
    Vector3 light_direction;
    Matrice4 needed_spaces[SHADOW_MAP_CASCADE_COUNT];
    // Around the needed boxes, SHADOW_MAP_CACHE_MARGIN times their size, so they stay useful while the camera moves.
    Matrice4 light_spaces[SHADOW_MAP_CASCADE_COUNT];
    Vector4 split_depths;
} SHADOW_CASCADE_DATA;

/** @brief What a cascade was last drawn with. Zeroed means that it wasn't drawn yet. */
typedef struct SHADOW_CASCADE_CACHE {
    b8 valid;
    // An object that is or was in light_space has changed since. waited counts the frames, including the one it changed in.
    b8 objects_changed;
    // The same for one whose shape changes with the time, which can't wait.
    b8 is_animated;
    u32 frames_waited;
    Vector3 light_direction;
    // The world shader has to sample with this, as it is what the shadow map shows.
    Matrice4 light_space;
} SHADOW_CASCADE_CACHE;

typedef struct SHADOW_CACHE {
    SHADOW_CASCADE_CACHE cascades[SHADOW_MAP_CASCADE_COUNT];
} SHADOW_CACHE;

//START Directional shadow map helpers.
YAPI SHADOW_MAP_CONFIG shadow_map_config_default(void);
YAPI Matrice4 shadow_map_orthographic_zo(f32 left, f32 right, f32 bottom, f32 top, f32 near_clip, f32 far_clip);
YAPI Matrice4 shadow_map_compute_light_space(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config);
YAPI void shadow_map_compute_cascades(Vector3 light_direction, Vector3 camera_pos, Vector3 camera_forward, const SHADOW_MAP_CONFIG* config, SHADOW_CASCADE_DATA* out_cascades);
/** @brief Width and height of one cascade's shadow map, including the margin. */
YAPI u32 shadow_map_cascade_resolution(const SHADOW_MAP_CONFIG* config);
YAPI b8 shadow_map_aabb_intersects_light_space(const Matrice4* light_mvp, Vector3 local_min, Vector3 local_max);
/** @brief The six inward planes of a light space's box (dot(n, p) - w >= 0 inside), for culling shadow casters. */
YAPI void shadow_map_cull_planes(const Matrice4* light_space, Vector4 out_planes[6]);
/** @brief Scale (w) and offset (xyz) from positions in a drawn light space to the box that is needed now. */
YAPI Vector4 shadow_map_window(const Matrice4* drawn_space, const Matrice4* needed_space);
/** @brief How much of a cascade's margin is used up: 0 right after it was drawn, over 1 when it doesn't cover all it has to. */
YAPI f32 shadow_map_window_margin_used(Vector4 window);
/**
 * @brief Remembers which cascades show a world-space box that something changed in. If an object moved, call this for
 * the box it was in and for the one it is in now.
 */
YAPI void shadow_cache_box_changed(SHADOW_CACHE* cache, Vector3 center, Vector3 half_extents);
/**
 * @brief The same for an object whose shape changes with the time, in every frame in which that is another one. The cascades
 * that show it are drawn again at once, also with lag. Other cascades keep what they have.
 */
YAPI void shadow_cache_box_animated(SHADOW_CACHE* cache, Vector3 center, Vector3 half_extents);
/**
 * @brief Which cascades have to be drawn again, one bit each. If none of the distant ones has to, it picks the one that is
 * closest to it, so that they take turns instead of all being due at once.
 * Call it once per frame.
 * @param allow_lag Changed objects redraw only the nearest cascade at once, and the distant ones when it is their turn.
 */
YAPI u32 shadow_cache_outdated_cascades(SHADOW_CACHE* cache, const SHADOW_CASCADE_DATA* cascades, b8 allow_lag);
//END Directional shadow map helpers.
