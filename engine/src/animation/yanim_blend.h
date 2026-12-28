#pragma once

// Core pose blending, feathered bone masks, 1D/2D gradient band weights, local/mesh-space additive,
// dead blending (inertialization), and event-marker phase synchronization for YANIM_GRAPH.

#include "core/yname.h"
#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"
#include "systems/animation_system.h"

#define YANIM_BLEND2D_MAX_ACTIVE 4U
#define YANIM_MASK_NONE 0xFFFFU

typedef enum E_YANIM_ADDITIVE_SPACE {
    YANIM_ADDITIVE_NONE = 0,
    YANIM_ADDITIVE_LOCAL = 1,
    YANIM_ADDITIVE_MESH = 2,
} E_YANIM_ADDITIVE_SPACE;

typedef enum E_YANIM_BLEND2D_MODE {
    YANIM_BLEND2D_CARTESIAN = 0,
    YANIM_BLEND2D_DIRECTIONAL = 1,
} E_YANIM_BLEND2D_MODE;

typedef struct YANIM_MASK_RULE {
    yname joint;
    f32 weight;
    u8 fade_depth;
    b8 include_children;
} YANIM_MASK_RULE;

typedef struct YANIM_MASK_DEF {
    yname name;
    u32 rule_offset;
    u32 rule_count;
} YANIM_MASK_DEF;

/** @brief Compiled per-skeleton bone mask with active-joint bitset for zero-weight skipping. */
typedef struct YANIM_BONE_MASK {
    f32* weights;      // joint_count floats in [0, 1]
    u64* active_bits;  // (joint_count + 63) / 64 words; bit set if weights[j] > 1e-5f
    u32 joint_count;
    u32 word_count;
    u32 active_count;
} YANIM_BONE_MASK;

typedef struct YANIM_BLEND_WEIGHT {
    u16 index;
    f32 weight;
} YANIM_BLEND_WEIGHT;

/** @brief Flat POD dead-blend (inertialization) state for one joint. Zero pointers. */
typedef struct YANIM_DEAD_BLEND_JOINT {
    JOINT_POSE pose;
    Vector3 vel_t;
    Vector3 vel_r;  // angular velocity in radians/sec (axis * angle)
    Vector3 vel_s;
} YANIM_DEAD_BLEND_JOINT;

YINLINE u32 yanim_mask_word_count(u32 joint_count) {
    return (joint_count + 63U) / 64U;
}

YINLINE b8 yanim_bone_mask_is_active(const YANIM_BONE_MASK* mask, u32 joint) {
    if (!mask) return true;
    if (joint >= mask->joint_count) return false;
    return ((mask->active_bits[joint >> 6] >> (joint & 63U)) & 1ULL) != 0;
}

/** @brief Builds a feathered bone mask into caller-owned arrays. Missing joints are skipped safely. */
YAPI void yanim_bone_mask_build(
    const SKELETON* skeleton,
    const YANIM_MASK_RULE* rules,
    u32 rule_count,
    f32* out_weights,
    u64* out_active_bits,
    YANIM_BONE_MASK* out_mask);

/** @brief Samples a clip, writing and evaluating only joints active in mask (or all if mask is NULL). */
YAPI void yanim_clip_sample_masked(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    f32 time,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose);

/** @brief Blends from -> to with shortest-hemisphere slerp, skipping zero-weight mask joints. */
YAPI void yanim_pose_blend_masked(
    u32 joint_count,
    const JOINT_POSE* from,
    const JOINT_POSE* to,
    f32 weight,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose);

/** @brief Applies local-space or mesh-space additive pose delta relative to ref_pose onto base. */
YAPI void yanim_pose_apply_additive(
    const SKELETON* skeleton,
    const JOINT_POSE* base,
    const JOINT_POSE* additive,
    const JOINT_POSE* ref_pose,
    f32 weight,
    E_YANIM_ADDITIVE_SPACE space,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose);

/** @brief Computes 1 or 2 normalized weights for sorted ascending 1D blend points. */
YAPI void yanim_blend1d_weights(
    const f32* points,
    u32 count,
    f32 x,
    YANIM_BLEND_WEIGHT out[2],
    u32* out_count);

/** @brief Computes up to 4 normalized gradient-band weights for 2D blend points (Cartesian or Directional). */
YAPI void yanim_blend2d_weights(
    const Vector2* points,
    u32 count,
    Vector2 p,
    E_YANIM_BLEND2D_MODE mode,
    YANIM_BLEND_WEIGHT out[YANIM_BLEND2D_MAX_ACTIVE],
    u32* out_count);

/** @brief Captures dead-blend pose and damped velocity from prev_pose -> curr_pose over prev_dt. */
YAPI void yanim_dead_blend_capture(
    u32 joint_count,
    const JOINT_POSE* prev_pose,
    const JOINT_POSE* curr_pose,
    f32 prev_dt,
    f32 duration,
    YANIM_DEAD_BLEND_JOINT* out_state);

/** @brief Extrapolates dead-blend pose with exponential decay and blends onto target_pose via C2 smoothstep. */
YAPI void yanim_dead_blend_apply(
    u32 joint_count,
    const YANIM_DEAD_BLEND_JOINT* state,
    f32 elapsed,
    f32 duration,
    const JOINT_POSE* target_pose,
    JOINT_POSE* out_pose);

/** @brief Maps leader_time onto follower clip using matching event markers, falling back to normalized phase. */
YAPI f32 yanim_sync_time_from_leader(
    const ANIMATION_CLIP* leader,
    f32 leader_time,
    const ANIMATION_CLIP* follower,
    const yname* markers,
    u32 marker_count);

/** @brief Normalizes a pose delta quaternion into the shortest hemisphere (w >= 0). */
YAPI Quaternion yanim_quat_shortest(Quaternion q);
