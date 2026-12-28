#pragma once

// Unified Root Motion Extraction, Root Trajectory Table, Distance Matching, and
// Motion Matching future-horizon sampling foundation.
//
// All runtime evaluation functions are pure, deterministic, and perform zero heap allocations.
// Quaternion convention matches YwmaaEngine's row-vector convention: v' = v * R.

#include "core/yname.h"
#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"
#include "systems/animation_system.h"

#define YANIM_ROOT_TRAJ_SAMPLE_RATE 30.0f
#define YANIM_ROOT_TRAJ_MIN_SAMPLES 2U
#define YANIM_ROOT_TRAJ_MAX_SAMPLES 1024U

typedef enum E_YANIM_ROOT_MOTION_MODE {
    YANIM_ROOT_MOTION_OFF = 0,
    YANIM_ROOT_MOTION_XZ_YAW = 1,   // Extract XZ translation + Y yaw twist; keep Y bob & pitch/roll in pose
    YANIM_ROOT_MOTION_FULL_3D = 2,  // Extract full XYZ translation + full rotation; reset root to rest in pose
} E_YANIM_ROOT_MOTION_MODE;

typedef enum E_YANIM_ROOT_MOTION_APPLY {
    YANIM_ROOT_APPLY_MANUAL = 0,     // Caller reads via scene_animation_root_motion_get()
    YANIM_ROOT_APPLY_TRANSFORM = 1,  // Apply delta directly to target entity's Transform
    YANIM_ROOT_APPLY_CHARACTER = 2,  // Apply velocity to CharacterController (preserving gravity Y in XZ_YAW mode)
    YANIM_ROOT_APPLY_RIGID_BODY = 3, // Apply delta/velocity to kinematic or dynamic RigidBody
} E_YANIM_ROOT_MOTION_APPLY;

typedef enum E_YANIM_DISTANCE_MATCH_MODE {
    YANIM_DIST_MATCH_NONE = 0,
    YANIM_DIST_MATCH_ADVANCE = 1,     // Advance clip time to match delta distance traveled (param = speed or delta_dist)
    YANIM_DIST_MATCH_FROM_START = 2,  // Seek clip time to match distance traveled from clip start (starts/pivots)
    YANIM_DIST_MATCH_TO_END = 3,      // Seek clip time to match remaining distance to clip end (stops)
    YANIM_DIST_MATCH_HEIGHT = 4,      // Seek clip time to match root vertical height Y (jumps/landings)
} E_YANIM_DISTANCE_MATCH_MODE;

/** @brief Local-space root motion delta over one tick, expressed in the start frame's root orientation. */
typedef struct YANIM_ROOT_DELTA {
    Vector3 translation;
    Quaternion rotation;
    f32 weight;  // Accumulated active root weight [0, 1] used during masked/layered blending
} YANIM_ROOT_DELTA;

/** @brief Precomputed flat root trajectory table for one (skeleton, clip, root_joint, mode). Zero pointers to heap ownership. */
typedef struct YANIM_ROOT_TRAJECTORY {
    u32 sample_count;
    f32 duration;
    f32 sample_dt;
    Vector3* positions;      // sample_count
    Quaternion* rotations;   // sample_count
    f32* cum_dist_xz;        // sample_count, monotonically non-decreasing
    f32* cum_dist_3d;        // sample_count, monotonically non-decreasing
    f32* heights;            // sample_count, raw root Y height (before XZ_YAW flattening)
    Vector3 cycle_delta_pos; // Net delta from t=0 to t=duration in t=0's local frame
    Quaternion cycle_delta_rot;
} YANIM_ROOT_TRAJECTORY;

YINLINE YANIM_ROOT_DELTA yanim_root_delta_identity(void) {
    return (YANIM_ROOT_DELTA){.translation = {{{0.0f, 0.0f, 0.0f}}}, .rotation = {{{0.0f, 0.0f, 0.0f, 1.0f}}}, .weight = 0.0f};
}

/** @brief Canonical string helpers for ytext serialization. */
YAPI const char* yanim_root_motion_mode_name(E_YANIM_ROOT_MOTION_MODE mode);
YAPI E_YANIM_ROOT_MOTION_MODE yanim_root_motion_mode_parse(const char* s);
YAPI const char* yanim_distance_match_mode_name(E_YANIM_DISTANCE_MATCH_MODE mode);
YAPI E_YANIM_DISTANCE_MATCH_MODE yanim_distance_match_mode_parse(const char* s);

/** @brief Decomposes q into yaw twist around +Y and residual tilt: q == q_tilt * q_yaw (row-vector convention). */
YAPI void yanim_quat_decompose_yaw(Quaternion q, Quaternion* out_yaw, Quaternion* out_tilt);

/**
 * @brief Resolves the root joint index on `skeleton`.
 * Checks `configured_name` if valid; otherwise auto-detects "root"/"Root"/"Hips"/"hips",
 * then the first joint with parent < 0, then 0. Returns INVALID_ID if joint_count == 0.
 */
YAPI u32 yanim_root_joint_resolve(const SKELETON* skeleton, yname configured_name);

/** @brief Samples raw/projected root transform at `time` according to `mode`. */
YAPI void yanim_root_extract_sample(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    f32 time,
    Vector3* out_pos,
    Quaternion* out_rot);

/**
 * @brief Computes the exact continuous local-space root delta between `t_from` and `t_to`.
 * Correctly stitches forward loop wraps, reverse playback, reverse loop wraps, and multi-loop steps
 * without ever teleporting backward on wrap.
 */
YAPI void yanim_clip_root_delta(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    f32 t_from,
    f32 t_to,
    f32 dt_signed,
    b8 loop,
    YANIM_ROOT_DELTA* out_delta);

/**
 * @brief Strips the extracted root motion channels from `pose[root_joint]`.
 * XZ_YAW resets X/Z to rest (preserving Y bob) and strips yaw twist (preserving pitch/roll).
 * FULL_3D resets translation and rotation to rest.
 */
YAPI void yanim_pose_strip_root(
    const SKELETON* skeleton,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    JOINT_POSE* pose);

/** @brief Blends two local-space root deltas (shortest-hemisphere slerp on rotation). */
YAPI YANIM_ROOT_DELTA yanim_root_delta_blend(const YANIM_ROOT_DELTA* a, const YANIM_ROOT_DELTA* b, f32 weight);

/** @brief Composes two sequential local-space root deltas (a followed by b). */
YAPI YANIM_ROOT_DELTA yanim_root_delta_compose(const YANIM_ROOT_DELTA* a, const YANIM_ROOT_DELTA* b);

/** @brief Number of precomputed samples for a clip of `duration` seconds. */
YAPI u32 yanim_root_trajectory_sample_count(f32 duration);

/** @brief Builds a flat YANIM_ROOT_TRAJECTORY into caller-owned buffers (0 heap allocations). */
YAPI void yanim_root_trajectory_build(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    Vector3* pos_buf,
    Quaternion* rot_buf,
    f32* xz_buf,
    f32* d3_buf,
    f32* h_buf,
    YANIM_ROOT_TRAJECTORY* out_traj);

/** @brief Cumulative distance traveled from t=0 to `time`. */
YAPI f32 yanim_root_trajectory_distance_at_time(const YANIM_ROOT_TRAJECTORY* traj, f32 time, b8 use_3d);

/** @brief Remaining distance from `time` to clip duration. */
YAPI f32 yanim_root_trajectory_remaining_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 time, b8 use_3d);

/** @brief O(log N) binary search mapping cumulative distance from start -> clip time. */
YAPI f32 yanim_root_trajectory_time_for_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 distance, b8 use_3d);

/** @brief O(log N) binary search mapping remaining distance to clip end -> clip time (for stop animations). */
YAPI f32 yanim_root_trajectory_time_for_remaining_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 remaining_dist, b8 use_3d);

/** @brief Finds the clip time closest to `height` searching forward from `hint_time` (for jump/land matching). */
YAPI f32 yanim_root_trajectory_time_for_height(const YANIM_ROOT_TRAJECTORY* traj, f32 height, f32 hint_time);

/**
 * @brief Advances `cur_time` along the trajectory so the root travels `delta_dist`.
 * Optional `min_rate` / `max_rate` (when > 0) clamp the resulting play-rate multiplier over `dt`.
 */
YAPI f32 yanim_root_trajectory_advance_by_distance(
    const YANIM_ROOT_TRAJECTORY* traj,
    f32 cur_time,
    f32 delta_dist,
    f32 dt,
    f32 min_rate,
    f32 max_rate,
    b8 loop);

/**
 * @brief Samples root pose at `base_time + horizon_dt`, expressed in `base_time`'s local frame.
 * Used by future Motion Matching pose-search databases for past/future trajectory horizons.
 * Handles looping wrap continuity accurately in both forward and backward directions.
 */
YAPI void yanim_root_trajectory_sample_relative(
    const YANIM_ROOT_TRAJECTORY* traj,
    f32 base_time,
    f32 horizon_dt,
    b8 loop,
    Vector3* out_local_pos,
    Quaternion* out_local_rot);
