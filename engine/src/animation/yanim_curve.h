#pragma once

// Shared zero-allocation curve & keyframe evaluator for skeletal clips, morph targets,
// and reflected YPROPERTY_DESC timelines.
//
// Supported interpolation modes:
// - YANIM_INTERP_STEP: holds the previous key's value until the next key time.
// - YANIM_INTERP_LINEAR: linear interpolation (with optional easing per segment, or shortest-hemisphere slerp for quats).
// - YANIM_INTERP_HERMITE: glTF cubic spline layout per key: (in_tangent, value, out_tangent).
// - YANIM_INTERP_CUBIC_BEZIER: per-key layout: (in_dt, in_dv, value, out_dt, out_dv) — wait,
//   for compact flat storage across N components we store per-key stride (components * 3):
//   (in_tangent, value, out_tangent) for HERMITE, and (in_handle_x_y, value, out_handle_x_y)
//   for CUBIC_BEZIER using a fixed normalized handle weight layout:
//   Specifically, for CUBIC_BEZIER with `components` channels, stride = components * 3:
//     [in_dy (components), value (components), out_dy (components)]
//   where the 2D Bezier control points in normalized segment time u ∈ [0,1] are
//   P0=(0, v0), P1=(1/3, v0 + out_dy*span/3), P2=(2/3, v1 - in_dy*span/3), P3=(1, v1)
//   OR when optional explicit handle times `handles` are provided (4 floats per key-component),
//   exact 2D Bezier (out_dt, out_dv, in_dt, in_dv) is solved via bounded Newton-Raphson + bisection.

#include "defines.h"
#include "math/math_types.h"

typedef enum E_YANIM_INTERP {
    YANIM_INTERP_LINEAR = 0,
    YANIM_INTERP_STEP = 1,
    YANIM_INTERP_HERMITE = 2,
    YANIM_INTERP_CUBIC_BEZIER = 3,
} E_YANIM_INTERP;

typedef enum E_YANIM_EASING {
    YANIM_EASE_LINEAR = 0,
    YANIM_EASE_QUAD_IN,
    YANIM_EASE_QUAD_OUT,
    YANIM_EASE_QUAD_IN_OUT,
    YANIM_EASE_CUBIC_IN,
    YANIM_EASE_CUBIC_OUT,
    YANIM_EASE_CUBIC_IN_OUT,
    YANIM_EASE_SINE_IN,
    YANIM_EASE_SINE_OUT,
    YANIM_EASE_SINE_IN_OUT,
    YANIM_EASE_EXPO_IN,
    YANIM_EASE_EXPO_OUT,
    YANIM_EASE_EXPO_IN_OUT,
    YANIM_EASE_BACK_IN,
    YANIM_EASE_BACK_OUT,
    YANIM_EASE_BACK_IN_OUT,
    YANIM_EASE_ELASTIC_OUT,
    YANIM_EASE_BOUNCE_OUT,
    YANIM_EASE_COUNT,
} E_YANIM_EASING;

/** @brief Number of floats stored per key for a given interpolation mode and component count. */
YINLINE u32 yanim_curve_key_stride(E_YANIM_INTERP interp, u32 components) {
    return (interp == YANIM_INTERP_HERMITE || interp == YANIM_INTERP_CUBIC_BEZIER) ? components * 3U : components;
}

/** @brief Evaluates a standard easing function for u clamped to [0, 1]. */
YAPI f32 yanim_ease(E_YANIM_EASING easing, f32 u);

/** @brief String name of an easing mode (canonical ytext). */
YAPI const char* yanim_ease_name(E_YANIM_EASING easing);

/** @brief Parses an easing mode name (returns YANIM_EASE_LINEAR if unknown). */
YAPI E_YANIM_EASING yanim_ease_parse(const char* name);

/** @brief String name of an interpolation mode (canonical ytext). */
YAPI const char* yanim_interp_name(E_YANIM_INTERP interp);

/** @brief Parses an interpolation mode name (returns YANIM_INTERP_LINEAR if unknown). */
YAPI E_YANIM_INTERP yanim_interp_parse(const char* name);

/**
 * @brief Finds the index of the last key at or before `time` (clamped to [0, key_count - 1]).
 * Uses O(1) hint checking when `io_hint` is non-NULL, falling back to binary search.
 */
YAPI u32 yanim_curve_find_segment(const f32* times, u32 key_count, f32 time, u32* io_hint);

/**
 * @brief Evaluates a 2D cubic Bezier curve from (t0, v0) with out-handle (t0 + out_dt, v0 + out_dv)
 * to (t1, v1) with in-handle (t1 + in_dt, v1 + in_dv) at time t using bounded Newton-Raphson
 * with deterministic bisection fallback.
 */
YAPI f32 yanim_curve_eval_bezier_2d(
    f32 t0, f32 v0, f32 out_dt, f32 out_dv,
    f32 t1, f32 v1, f32 in_dt, f32 in_dv,
    f32 t);

/**
 * @brief Evaluates a multi-component float curve at `time`.
 * `easings` is optional (per-key E_YANIM_EASING stored as u8; applies to the segment starting at that key).
 * For HERMITE and CUBIC_BEZIER, each key holds [in_tangent(c), value(c), out_tangent(c)].
 */
YAPI void yanim_curve_eval_floats(
    E_YANIM_INTERP interp,
    const f32* times,
    const f32* values,
    const u8* easings,
    u32 key_count,
    u32 components,
    f32 time,
    u32* io_hint,
    f32* out_values);

/**
 * @brief Evaluates a quaternion curve at `time`, returning a normalized unit quaternion.
 * Uses shortest-hemisphere slerp for LINEAR and normalized cubic interpolation for HERMITE/CUBIC_BEZIER.
 */
YAPI Quaternion yanim_curve_eval_quat(
    E_YANIM_INTERP interp,
    const f32* times,
    const f32* values,
    const u8* easings,
    u32 key_count,
    f32 time,
    u32* io_hint);
