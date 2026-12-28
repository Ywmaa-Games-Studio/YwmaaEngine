#include "yanim_root_motion.h"

#include "animation/yanim_blend.h"
#include "animation/yanim_curve.h"
#include "math/ymath.h"
#include "systems/animation_clip.h"

#include <math.h>
#include <string.h>

static f32 clampf(f32 x, f32 lo, f32 hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static u32 clamp_u32(u32 x, u32 lo, u32 hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

const char* yanim_root_motion_mode_name(E_YANIM_ROOT_MOTION_MODE mode) {
    switch (mode) {
        case YANIM_ROOT_MOTION_XZ_YAW: return "xz_yaw";
        case YANIM_ROOT_MOTION_FULL_3D: return "full_3d";
        default: return "off";
    }
}

E_YANIM_ROOT_MOTION_MODE yanim_root_motion_mode_parse(const char* s) {
    if (!s) return YANIM_ROOT_MOTION_OFF;
    if (strcmp(s, "xz_yaw") == 0) return YANIM_ROOT_MOTION_XZ_YAW;
    if (strcmp(s, "full_3d") == 0) return YANIM_ROOT_MOTION_FULL_3D;
    return YANIM_ROOT_MOTION_OFF;
}

const char* yanim_distance_match_mode_name(E_YANIM_DISTANCE_MATCH_MODE mode) {
    switch (mode) {
        case YANIM_DIST_MATCH_ADVANCE: return "advance";
        case YANIM_DIST_MATCH_FROM_START: return "from_start";
        case YANIM_DIST_MATCH_TO_END: return "to_end";
        case YANIM_DIST_MATCH_HEIGHT: return "height";
        default: return "none";
    }
}

E_YANIM_DISTANCE_MATCH_MODE yanim_distance_match_mode_parse(const char* s) {
    if (!s) return YANIM_DIST_MATCH_NONE;
    if (strcmp(s, "advance") == 0) return YANIM_DIST_MATCH_ADVANCE;
    if (strcmp(s, "from_start") == 0) return YANIM_DIST_MATCH_FROM_START;
    if (strcmp(s, "to_end") == 0) return YANIM_DIST_MATCH_TO_END;
    if (strcmp(s, "height") == 0) return YANIM_DIST_MATCH_HEIGHT;
    return YANIM_DIST_MATCH_NONE;
}

// Row-vector quaternion rotation: v' = v * R (matches Quaternion_to_Matrice4 in math/ymath.h).
static Vector3 quat_rotate_vec(Quaternion q, Vector3 v) {
    const Vector3 u = {{{q.x, q.y, q.z}}};
    const f32 s = q.w;
    const Vector3 uv = Vector3_cross(u, v);
    const Vector3 uuv = Vector3_cross(u, uv);
    return Vector3_add(v, Vector3_multiply_scalar(Vector3_add(Vector3_multiply_scalar(uv, s), uuv), 2.0f));
}

static Quaternion quat_mul_row(Quaternion a, Quaternion b) {
    // In row-vector convention, applying a then b is Quaternion_multiply(b, a).
    return Quaternion_normalize(Quaternion_multiply(b, a));
}

static Quaternion quat_inv(Quaternion q) {
    return Quaternion_conjugate(Quaternion_normalize(q));
}

void yanim_quat_decompose_yaw(Quaternion q, Quaternion* out_yaw, Quaternion* out_tilt) {
    q = Quaternion_normalize(q);
    if (q.w < 0.0f) {
        q.x = -q.x;
        q.y = -q.y;
        q.z = -q.z;
        q.w = -q.w;
    }
    const f32 len_sq = q.y * q.y + q.w * q.w;
    Quaternion yaw;
    if (len_sq > 1e-10f) {
        const f32 inv = 1.0f / sqrtf(len_sq);
        yaw = (Quaternion){{{0.0f, q.y * inv, 0.0f, q.w * inv}}};
    } else {
        yaw = Quaternion_identity();
    }
    if (out_yaw) *out_yaw = yaw;
    if (out_tilt) {
        // q = tilt * yaw in row-vector convention => tilt = q * inv(yaw).
        *out_tilt = yanim_quat_shortest(quat_mul_row(q, quat_inv(yaw)));
    }
}

u32 yanim_root_joint_resolve(const SKELETON* skeleton, yname configured_name) {
    if (!skeleton || !skeleton->joint_count) return INVALID_ID;
    if (configured_name != YNAME_NONE) {
        const u32 idx = animation_joint_find(skeleton, yname_string(configured_name));
        if (idx != INVALID_ID) return idx;
    }
    static const char* const common_roots[] = {"root", "Root", "Hips", "hips"};
    for (u32 i = 0; i < 4U; ++i) {
        const u32 idx = animation_joint_find(skeleton, common_roots[i]);
        if (idx != INVALID_ID) return idx;
    }
    for (u32 i = 0; i < skeleton->joint_count; ++i) {
        if (skeleton->joints[i].parent < 0) return i;
    }
    return 0U;
}

static void sample_raw_joint_tr(const SKELETON* skeleton, const ANIMATION_CLIP* clip, u32 joint, f32 time, Vector3* out_t, Quaternion* out_r) {
    *out_t = skeleton->joints[joint].translation;
    *out_r = Quaternion_normalize(skeleton->joints[joint].rotation);
    if (!clip) return;
    for (u32 i = 0; i < clip->channel_count; ++i) {
        const ANIMATION_CHANNEL* ch = &clip->channels[i];
        if (ch->joint != joint || !ch->key_count) continue;
        E_YANIM_INTERP interp = YANIM_INTERP_LINEAR;
        if (ch->interpolation == ANIMATION_INTERPOLATION_STEP) interp = YANIM_INTERP_STEP;
        else if (ch->interpolation == ANIMATION_INTERPOLATION_CUBIC) interp = YANIM_INTERP_HERMITE;
        if (ch->path == ANIMATION_PATH_TRANSLATION) {
            yanim_curve_eval_floats(interp, ch->times, ch->values, 0, ch->key_count, 3U, time, 0, out_t->elements);
        } else if (ch->path == ANIMATION_PATH_ROTATION) {
            *out_r = yanim_curve_eval_quat(interp, ch->times, ch->values, 0, ch->key_count, time, 0);
        }
    }
}

void yanim_root_extract_sample(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    f32 time,
    Vector3* out_pos,
    Quaternion* out_rot) {
    Vector3 t = Vector3_zero();
    Quaternion r = Quaternion_identity();
    if (skeleton && root_joint < skeleton->joint_count) {
        sample_raw_joint_tr(skeleton, clip, root_joint, time, &t, &r);
    }
    if (mode == YANIM_ROOT_MOTION_XZ_YAW) {
        t.y = 0.0f;
        yanim_quat_decompose_yaw(r, &r, 0);
    }
    if (out_pos) *out_pos = t;
    if (out_rot) *out_rot = r;
}

YANIM_ROOT_DELTA yanim_root_delta_compose(const YANIM_ROOT_DELTA* a, const YANIM_ROOT_DELTA* b) {
    const Vector3 rotated_b = quat_rotate_vec(a->rotation, b->translation);
    return (YANIM_ROOT_DELTA){
        .translation = Vector3_add(a->translation, rotated_b),
        .rotation = yanim_quat_shortest(quat_mul_row(b->rotation, a->rotation)),
        .weight = YMAX(a->weight, b->weight),
    };
}

static YANIM_ROOT_DELTA delta_between_poses(Vector3 p0, Quaternion q0, Vector3 p1, Quaternion q1) {
    const Quaternion inv_q0 = quat_inv(q0);
    const Vector3 dp = Vector3_sub(p1, p0);
    return (YANIM_ROOT_DELTA){
        .translation = quat_rotate_vec(inv_q0, dp),
        .rotation = yanim_quat_shortest(quat_mul_row(q1, inv_q0)),
        .weight = 1.0f,
    };
}

void yanim_clip_root_delta(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    f32 t_from,
    f32 t_to,
    f32 dt_signed,
    b8 loop,
    YANIM_ROOT_DELTA* out_delta) {
    *out_delta = yanim_root_delta_identity();
    if (!skeleton || !clip || root_joint >= skeleton->joint_count || mode == YANIM_ROOT_MOTION_OFF) return;
    if (clip->duration <= 1e-6f || fabsf(dt_signed) <= 1e-8f) return;

    const f32 dur = clip->duration;
    if (!loop) {
        if (fabsf(t_to - t_from) <= 1e-8f) return;
        Vector3 p0, p1;
        Quaternion q0, q1;
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_from, &p0, &q0);
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_to, &p1, &q1);
        *out_delta = delta_between_poses(p0, q0, p1, q1);
        return;
    }

    // Looping: stitch exact segments across wraps without backward teleports.
    const f32 goal = t_from + dt_signed;
    const b8 backward = dt_signed < 0.0f;
    f32 wrapped_to = fmodf(goal, dur);
    if (wrapped_to < 0.0f) wrapped_to += dur;

    const f32 total_travel = backward ? (t_from - goal) : (goal - t_from);
    if (!backward) {
        if (t_from + total_travel < dur) {
            Vector3 p0, p1;
            Quaternion q0, q1;
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_from, &p0, &q0);
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_to, &p1, &q1);
            *out_delta = delta_between_poses(p0, q0, p1, q1);
            return;
        }
        Vector3 ps, pe, p0, p1;
        Quaternion qs, qe, q0, q1;
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_from, &p0, &q0);
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, dur, &pe, &qe);
        YANIM_ROOT_DELTA acc = delta_between_poses(p0, q0, pe, qe);

        const f32 remaining = total_travel - (dur - t_from);
        const u32 full_cycles = (u32)YMIN(floorf(remaining / dur), 100.0f);
        if (full_cycles > 0U) {
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, 0.0f, &ps, &qs);
            const YANIM_ROOT_DELTA cycle = delta_between_poses(ps, qs, pe, qe);
            for (u32 c = 0; c < full_cycles; ++c) acc = yanim_root_delta_compose(&acc, &cycle);
        }
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, 0.0f, &ps, &qs);
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, wrapped_to, &p1, &q1);
        const YANIM_ROOT_DELTA tail = delta_between_poses(ps, qs, p1, q1);
        *out_delta = yanim_root_delta_compose(&acc, &tail);
    } else {
        if (t_from - total_travel >= 0.0f) {
            Vector3 p0, p1;
            Quaternion q0, q1;
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_from, &p0, &q0);
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_to, &p1, &q1);
            *out_delta = delta_between_poses(p0, q0, p1, q1);
            return;
        }
        Vector3 ps, pe, p0, p1;
        Quaternion qs, qe, q0, q1;
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, t_from, &p0, &q0);
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, 0.0f, &ps, &qs);
        YANIM_ROOT_DELTA acc = delta_between_poses(p0, q0, ps, qs);

        const f32 remaining = total_travel - t_from;
        const u32 full_cycles = (u32)YMIN(floorf(remaining / dur), 100.0f);
        if (full_cycles > 0U) {
            yanim_root_extract_sample(skeleton, clip, root_joint, mode, dur, &pe, &qe);
            const YANIM_ROOT_DELTA rev_cycle = delta_between_poses(pe, qe, ps, qs);
            for (u32 c = 0; c < full_cycles; ++c) acc = yanim_root_delta_compose(&acc, &rev_cycle);
        }
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, dur, &pe, &qe);
        yanim_root_extract_sample(skeleton, clip, root_joint, mode, wrapped_to, &p1, &q1);
        const YANIM_ROOT_DELTA tail = delta_between_poses(pe, qe, p1, q1);
        *out_delta = yanim_root_delta_compose(&acc, &tail);
    }
}

void yanim_pose_strip_root(
    const SKELETON* skeleton,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    JOINT_POSE* pose) {
    if (!skeleton || !pose || root_joint >= skeleton->joint_count || mode == YANIM_ROOT_MOTION_OFF) return;
    const SKELETON_JOINT* rest = &skeleton->joints[root_joint];
    JOINT_POSE* jp = &pose[root_joint];
    if (mode == YANIM_ROOT_MOTION_XZ_YAW) {
        jp->translation.x = rest->translation.x;
        jp->translation.z = rest->translation.z;
        Quaternion yaw, tilt;
        yanim_quat_decompose_yaw(jp->rotation, &yaw, &tilt);
        jp->rotation = tilt;
    } else if (mode == YANIM_ROOT_MOTION_FULL_3D) {
        jp->translation = rest->translation;
        jp->rotation = rest->rotation;
    }
}

YANIM_ROOT_DELTA yanim_root_delta_blend(const YANIM_ROOT_DELTA* a, const YANIM_ROOT_DELTA* b, f32 weight) {
    const f32 w = clampf(weight, 0.0f, 1.0f);
    if (w <= 0.0f) return *a;
    if (w >= 1.0f) return *b;
    return (YANIM_ROOT_DELTA){
        .translation = Vector3_add(a->translation, Vector3_multiply_scalar(Vector3_sub(b->translation, a->translation), w)),
        .rotation = yanim_quat_shortest(Quaternion_slerp(a->rotation, b->rotation, w)),
        .weight = a->weight + (b->weight - a->weight) * w,
    };
}

u32 yanim_root_trajectory_sample_count(f32 duration) {
    if (duration <= 1e-6f) return YANIM_ROOT_TRAJ_MIN_SAMPLES;
    const u32 n = (u32)ceilf(duration * YANIM_ROOT_TRAJ_SAMPLE_RATE) + 1U;
    return clamp_u32(n, YANIM_ROOT_TRAJ_MIN_SAMPLES, YANIM_ROOT_TRAJ_MAX_SAMPLES);
}

void yanim_root_trajectory_build(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    u32 root_joint,
    E_YANIM_ROOT_MOTION_MODE mode,
    Vector3* pos_buf,
    Quaternion* rot_buf,
    f32* xz_buf,
    f32* d3_buf,
    f32* h_buf,
    YANIM_ROOT_TRAJECTORY* out_traj) {
    yzero_memory(out_traj, sizeof(*out_traj));
    if (!skeleton || !clip || root_joint >= skeleton->joint_count) return;
    const u32 count = yanim_root_trajectory_sample_count(clip->duration);
    const f32 dur = clip->duration > 1e-6f ? clip->duration : 0.0f;
    const f32 dt = count > 1U ? (dur / (f32)(count - 1U)) : 0.0f;

    out_traj->sample_count = count;
    out_traj->duration = dur;
    out_traj->sample_dt = dt;
    out_traj->positions = pos_buf;
    out_traj->rotations = rot_buf;
    out_traj->cum_dist_xz = xz_buf;
    out_traj->cum_dist_3d = d3_buf;
    out_traj->heights = h_buf;
    out_traj->cycle_delta_rot = Quaternion_identity();

    const E_YANIM_ROOT_MOTION_MODE sample_mode = mode == YANIM_ROOT_MOTION_OFF ? YANIM_ROOT_MOTION_XZ_YAW : mode;
    f32 acc_xz = 0.0f;
    f32 acc_3d = 0.0f;

    for (u32 i = 0; i < count; ++i) {
        const f32 t = (i + 1U == count) ? dur : (f32)i * dt;
        Vector3 raw_t;
        Quaternion raw_r;
        sample_raw_joint_tr(skeleton, clip, root_joint, t, &raw_t, &raw_r);
        h_buf[i] = raw_t.y;

        Vector3 p = raw_t;
        Quaternion r = raw_r;
        if (sample_mode == YANIM_ROOT_MOTION_XZ_YAW) {
            p.y = 0.0f;
            yanim_quat_decompose_yaw(r, &r, 0);
        }
        pos_buf[i] = p;
        rot_buf[i] = r;

        if (i > 0U) {
            const f32 dx = p.x - pos_buf[i - 1U].x;
            const f32 dy = raw_t.y - h_buf[i - 1U];
            const f32 dz = p.z - pos_buf[i - 1U].z;
            acc_xz += sqrtf(dx * dx + dz * dz);
            acc_3d += sqrtf(dx * dx + dy * dy + dz * dz);
        }
        xz_buf[i] = acc_xz;
        d3_buf[i] = acc_3d;
    }

    const YANIM_ROOT_DELTA cycle = delta_between_poses(pos_buf[0], rot_buf[0], pos_buf[count - 1U], rot_buf[count - 1U]);
    out_traj->cycle_delta_pos = cycle.translation;
    out_traj->cycle_delta_rot = cycle.rotation;
}

static void traj_sample_at(const YANIM_ROOT_TRAJECTORY* traj, f32 time, Vector3* out_pos, Quaternion* out_rot, f32* out_h) {
    if (!traj || traj->sample_count == 0U) {
        if (out_pos) *out_pos = Vector3_zero();
        if (out_rot) *out_rot = Quaternion_identity();
        if (out_h) *out_h = 0.0f;
        return;
    }
    if (traj->duration <= 1e-6f || traj->sample_count == 1U || time <= 0.0f) {
        if (out_pos) *out_pos = traj->positions[0];
        if (out_rot) *out_rot = traj->rotations[0];
        if (out_h) *out_h = traj->heights[0];
        return;
    }
    if (time >= traj->duration) {
        const u32 last = traj->sample_count - 1U;
        if (out_pos) *out_pos = traj->positions[last];
        if (out_rot) *out_rot = traj->rotations[last];
        if (out_h) *out_h = traj->heights[last];
        return;
    }
    const f32 fidx = time / traj->sample_dt;
    const u32 i0 = YMIN((u32)fidx, traj->sample_count - 2U);
    const f32 a = clampf(fidx - (f32)i0, 0.0f, 1.0f);
    if (out_pos) *out_pos = Vector3_add(traj->positions[i0], Vector3_multiply_scalar(Vector3_sub(traj->positions[i0 + 1U], traj->positions[i0]), a));
    if (out_rot) *out_rot = yanim_quat_shortest(Quaternion_slerp(traj->rotations[i0], traj->rotations[i0 + 1U], a));
    if (out_h) *out_h = traj->heights[i0] + (traj->heights[i0 + 1U] - traj->heights[i0]) * a;
}

f32 yanim_root_trajectory_distance_at_time(const YANIM_ROOT_TRAJECTORY* traj, f32 time, b8 use_3d) {
    if (!traj || traj->sample_count == 0U || traj->duration <= 1e-6f) return 0.0f;
    const f32* arr = use_3d ? traj->cum_dist_3d : traj->cum_dist_xz;
    if (time <= 0.0f) return arr[0];
    if (time >= traj->duration) return arr[traj->sample_count - 1U];
    const f32 fidx = time / traj->sample_dt;
    const u32 i0 = YMIN((u32)fidx, traj->sample_count - 2U);
    const f32 a = clampf(fidx - (f32)i0, 0.0f, 1.0f);
    return arr[i0] + (arr[i0 + 1U] - arr[i0]) * a;
}

f32 yanim_root_trajectory_remaining_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 time, b8 use_3d) {
    if (!traj || traj->sample_count == 0U) return 0.0f;
    const f32* arr = use_3d ? traj->cum_dist_3d : traj->cum_dist_xz;
    const f32 total = arr[traj->sample_count - 1U];
    return YMAX(total - yanim_root_trajectory_distance_at_time(traj, time, use_3d), 0.0f);
}

f32 yanim_root_trajectory_time_for_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 distance, b8 use_3d) {
    if (!traj || traj->sample_count < 2U || traj->duration <= 1e-6f) return 0.0f;
    const f32* arr = use_3d ? traj->cum_dist_3d : traj->cum_dist_xz;
    const u32 last = traj->sample_count - 1U;
    if (distance <= arr[0]) return 0.0f;
    if (distance >= arr[last]) return traj->duration;

    u32 lo = 0U;
    u32 hi = last;
    while (lo + 1U < hi) {
        const u32 mid = (lo + hi) >> 1U;
        if (arr[mid] <= distance) lo = mid;
        else hi = mid;
    }
    const f32 span = arr[hi] - arr[lo];
    const f32 frac = span > 1e-6f ? (distance - arr[lo]) / span : 0.0f;
    return ((f32)lo + clampf(frac, 0.0f, 1.0f)) * traj->sample_dt;
}

f32 yanim_root_trajectory_time_for_remaining_distance(const YANIM_ROOT_TRAJECTORY* traj, f32 remaining_dist, b8 use_3d) {
    if (!traj || traj->sample_count < 2U) return 0.0f;
    const f32* arr = use_3d ? traj->cum_dist_3d : traj->cum_dist_xz;
    const f32 total = arr[traj->sample_count - 1U];
    return yanim_root_trajectory_time_for_distance(traj, total - YMAX(remaining_dist, 0.0f), use_3d);
}

f32 yanim_root_trajectory_time_for_height(const YANIM_ROOT_TRAJECTORY* traj, f32 height, f32 hint_time) {
    if (!traj || traj->sample_count < 2U || traj->duration <= 1e-6f) return 0.0f;
    const u32 start_idx = YMIN((u32)(YMAX(hint_time, 0.0f) / traj->sample_dt), traj->sample_count - 2U);
    for (u32 i = start_idx; i + 1U < traj->sample_count; ++i) {
        const f32 h0 = traj->heights[i];
        const f32 h1 = traj->heights[i + 1U];
        if ((h0 <= height && height <= h1) || (h1 <= height && height <= h0)) {
            const f32 dh = h1 - h0;
            const f32 frac = fabsf(dh) > 1e-6f ? (height - h0) / dh : 0.0f;
            return ((f32)i + clampf(frac, 0.0f, 1.0f)) * traj->sample_dt;
        }
    }
    // Fallback: closest sample from start_idx onward.
    u32 best = start_idx;
    f32 best_err = fabsf(traj->heights[start_idx] - height);
    for (u32 i = start_idx + 1U; i < traj->sample_count; ++i) {
        const f32 err = fabsf(traj->heights[i] - height);
        if (err < best_err) {
            best_err = err;
            best = i;
        }
    }
    return YMIN((f32)best * traj->sample_dt, traj->duration);
}

f32 yanim_root_trajectory_advance_by_distance(
    const YANIM_ROOT_TRAJECTORY* traj,
    f32 cur_time,
    f32 delta_dist,
    f32 dt,
    f32 min_rate,
    f32 max_rate,
    b8 loop) {
    if (!traj || traj->sample_count < 2U || traj->duration <= 1e-6f) return cur_time;
    const f32 total = traj->cum_dist_xz[traj->sample_count - 1U];
    if (total <= 1e-5f) {
        // Clip has no horizontal root travel: advance normally by dt.
        f32 next = cur_time + YMAX(dt, 0.0f);
        if (loop) {
            next = fmodf(next, traj->duration);
            if (next < 0.0f) next += traj->duration;
        } else {
            next = clampf(next, 0.0f, traj->duration);
        }
        return next;
    }

    const f32 cur_dist = yanim_root_trajectory_distance_at_time(traj, cur_time, false);
    f32 target_dist = cur_dist + delta_dist;
    f32 next_time;
    if (loop) {
        target_dist = fmodf(target_dist, total);
        if (target_dist < 0.0f) target_dist += total;
        next_time = yanim_root_trajectory_time_for_distance(traj, target_dist, false);
    } else {
        target_dist = clampf(target_dist, 0.0f, total);
        next_time = yanim_root_trajectory_time_for_distance(traj, target_dist, false);
    }

    if (dt > 1e-6f && (min_rate > 0.0f || max_rate > 0.0f)) {
        f32 step = next_time - cur_time;
        if (loop) {
            if (step < -traj->duration * 0.5f) step += traj->duration;
            else if (step > traj->duration * 0.5f) step -= traj->duration;
        }
        if (min_rate > 0.0f && step < min_rate * dt) step = min_rate * dt;
        if (max_rate > 0.0f && step > max_rate * dt) step = max_rate * dt;
        next_time = cur_time + step;
        if (loop) {
            next_time = fmodf(next_time, traj->duration);
            if (next_time < 0.0f) next_time += traj->duration;
        } else {
            next_time = clampf(next_time, 0.0f, traj->duration);
        }
    }
    return next_time;
}

void yanim_root_trajectory_sample_relative(
    const YANIM_ROOT_TRAJECTORY* traj,
    f32 base_time,
    f32 horizon_dt,
    b8 loop,
    Vector3* out_local_pos,
    Quaternion* out_local_rot) {
    if (!traj || traj->sample_count == 0U || traj->duration <= 1e-6f) {
        if (out_local_pos) *out_local_pos = Vector3_zero();
        if (out_local_rot) *out_local_rot = Quaternion_identity();
        return;
    }
    const f32 dur = traj->duration;
    const f32 clamped_base = loop ? (fmodf(base_time, dur) < 0.0f ? fmodf(base_time, dur) + dur : fmodf(base_time, dur)) : clampf(base_time, 0.0f, dur);
    const f32 raw_target = clamped_base + horizon_dt;

    Vector3 p0, p1;
    Quaternion q0, q1;
    traj_sample_at(traj, clamped_base, &p0, &q0, 0);

    if (!loop || (raw_target >= 0.0f && raw_target <= dur)) {
        traj_sample_at(traj, clampf(raw_target, 0.0f, dur), &p1, &q1, 0);
        const YANIM_ROOT_DELTA d = delta_between_poses(p0, q0, p1, q1);
        if (out_local_pos) *out_local_pos = d.translation;
        if (out_local_rot) *out_local_rot = d.rotation;
        return;
    }

    const u32 last = traj->sample_count - 1U;
    const YANIM_ROOT_DELTA cycle = {.translation = traj->cycle_delta_pos, .rotation = traj->cycle_delta_rot, .weight = 1.0f};
    if (horizon_dt > 0.0f) {
        YANIM_ROOT_DELTA acc = delta_between_poses(p0, q0, traj->positions[last], traj->rotations[last]);
        f32 rem = raw_target - dur;
        while (rem >= dur) {
            acc = yanim_root_delta_compose(&acc, &cycle);
            rem -= dur;
        }
        traj_sample_at(traj, rem, &p1, &q1, 0);
        const YANIM_ROOT_DELTA tail = delta_between_poses(traj->positions[0], traj->rotations[0], p1, q1);
        acc = yanim_root_delta_compose(&acc, &tail);
        if (out_local_pos) *out_local_pos = acc.translation;
        if (out_local_rot) *out_local_rot = acc.rotation;
    } else {
        YANIM_ROOT_DELTA acc = delta_between_poses(p0, q0, traj->positions[0], traj->rotations[0]);
        const YANIM_ROOT_DELTA rev_cycle = delta_between_poses(traj->positions[last], traj->rotations[last], traj->positions[0], traj->rotations[0]);
        f32 rem = -raw_target;
        while (rem >= dur) {
            acc = yanim_root_delta_compose(&acc, &rev_cycle);
            rem -= dur;
        }
        traj_sample_at(traj, dur - rem, &p1, &q1, 0);
        const YANIM_ROOT_DELTA tail = delta_between_poses(traj->positions[last], traj->rotations[last], p1, q1);
        acc = yanim_root_delta_compose(&acc, &tail);
        if (out_local_pos) *out_local_pos = acc.translation;
        if (out_local_rot) *out_local_rot = acc.rotation;
    }
}
