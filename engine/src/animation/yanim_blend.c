#include "yanim_blend.h"

#include "core/ymemory.h"
#include "math/ymath.h"
#include "memory/scratch_arena.h"
#include "systems/animation_clip.h"

#include <math.h>
#include <string.h>

#define YANIM_STACK_JOINTS 128U
#define YANIM_MASK_EPS 1e-5f
#define YANIM_MAX_LINEAR_VEL 25.0f
#define YANIM_MAX_ANGULAR_VEL 20.0f
#define YANIM_MAX_SCALE_VEL 10.0f
#define YANIM_DIR_ANGLE_SCALE 2.0f

static f32 clamp_f32(f32 x, f32 lo, f32 hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static Vector3 vec3_lerp(Vector3 a, Vector3 b, f32 t) {
    return (Vector3){{{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}}};
}

static Vector3 vec3_clamp_len(Vector3 v, f32 max_len) {
    const f32 len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!isfinite(len2) || len2 <= 0.0f) return Vector3_zero();
    if (len2 > max_len * max_len) {
        const f32 s = max_len / sqrtf(len2);
        return (Vector3){{{v.x * s, v.y * s, v.z * s}}};
    }
    return v;
}

static Quaternion quat_identity(void) {
    return (Quaternion){{{0.0f, 0.0f, 0.0f, 1.0f}}};
}

static Quaternion quat_conj(Quaternion q) {
    return (Quaternion){{{-q.x, -q.y, -q.z, q.w}}};
}

Quaternion yanim_quat_shortest(Quaternion q) {
    q = Quaternion_normalize(q);
    if (!isfinite(q.x) || !isfinite(q.y) || !isfinite(q.z) || !isfinite(q.w)) return quat_identity();
    if (q.w < 0.0f) {
        q.x = -q.x;
        q.y = -q.y;
        q.z = -q.z;
        q.w = -q.w;
    }
    return q;
}

static Quaternion quat_slerp_safe(Quaternion from, Quaternion to, f32 t) {
    t = clamp_f32(t, 0.0f, 1.0f);
    if (t <= 0.0f) return Quaternion_normalize(from);
    if (t >= 1.0f) return Quaternion_normalize(to);
    return Quaternion_slerp(from, to, t);
}

static Vector3 quat_to_rotvec(Quaternion q) {
    q = yanim_quat_shortest(q);
    const f32 vlen = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
    if (vlen < 1e-6f) {
        return (Vector3){{{2.0f * q.x, 2.0f * q.y, 2.0f * q.z}}};
    }
    const f32 angle = 2.0f * atan2f(vlen, q.w);
    const f32 scale = angle / vlen;
    return (Vector3){{{q.x * scale, q.y * scale, q.z * scale}}};
}

static Quaternion rotvec_to_quat(Vector3 rv) {
    const f32 angle = sqrtf(rv.x * rv.x + rv.y * rv.y + rv.z * rv.z);
    if (!isfinite(angle) || angle < 1e-6f) {
        return Quaternion_normalize((Quaternion){{{0.5f * rv.x, 0.5f * rv.y, 0.5f * rv.z, 1.0f}}});
    }
    const f32 half = 0.5f * angle;
    const f32 s = sinf(half) / angle;
    return Quaternion_normalize((Quaternion){{{rv.x * s, rv.y * s, rv.z * s, cosf(half)}}});
}

// Reuses the binary-search channel sampling logic with the same glTF Hermite/slerp/step rules.
static void channel_sample(const ANIMATION_CHANNEL* channel, f32 time, f32* out_value) {
    const u32 components = channel->path == ANIMATION_PATH_ROTATION ? 4U : 3U;
    const b8 cubic = channel->interpolation == ANIMATION_INTERPOLATION_CUBIC;
    const u32 stride = cubic ? components * 3U : components;
    const f32* values = channel->values + (cubic ? components : 0U);

    u32 first = 0U;
    u32 last = channel->key_count - 1U;
    while (first < last) {
        const u32 middle = (first + last + 1U) / 2U;
        if (channel->times[middle] <= time) first = middle;
        else last = middle - 1U;
    }

    const f32* v0 = values + (u64)first * stride;
    if (first + 1U >= channel->key_count || time <= channel->times[first] || channel->interpolation == ANIMATION_INTERPOLATION_STEP) {
        for (u32 i = 0; i < components; ++i) out_value[i] = v0[i];
        return;
    }

    const f32* v1 = v0 + stride;
    const f32 span = channel->times[first + 1U] - channel->times[first];
    const f32 s = span > 0.0f ? (time - channel->times[first]) / span : 0.0f;
    if (cubic) {
        const f32 s2 = s * s;
        const f32 s3 = s2 * s;
        for (u32 i = 0; i < components; ++i) {
            const f32 out_tangent = v0[components + i];
            const f32 in_tangent = *(v1 + i - components);
            out_value[i] = (2.0f * s3 - 3.0f * s2 + 1.0f) * v0[i] + span * (s3 - 2.0f * s2 + s) * out_tangent +
                           (-2.0f * s3 + 3.0f * s2) * v1[i] + span * (s3 - s2) * in_tangent;
        }
    } else if (channel->path == ANIMATION_PATH_ROTATION) {
        const Quaternion q = Quaternion_slerp(
            (Quaternion){{{v0[0], v0[1], v0[2], v0[3]}}},
            (Quaternion){{{v1[0], v1[1], v1[2], v1[3]}}},
            s);
        for (u32 i = 0; i < 4U; ++i) out_value[i] = q.elements[i];
    } else {
        for (u32 i = 0; i < components; ++i) out_value[i] = v0[i] + (v1[i] - v0[i]) * s;
    }
}

void yanim_bone_mask_build(
    const SKELETON* skeleton,
    const YANIM_MASK_RULE* rules,
    u32 rule_count,
    f32* out_weights,
    u64* out_active_bits,
    YANIM_BONE_MASK* out_mask) {
    const u32 joint_count = skeleton ? skeleton->joint_count : 0U;
    const u32 word_count = yanim_mask_word_count(joint_count);
    *out_mask = (YANIM_BONE_MASK){
        .weights = out_weights,
        .active_bits = out_active_bits,
        .joint_count = joint_count,
        .word_count = word_count,
        .active_count = 0U,
    };
    if (!joint_count) return;
    memset(out_weights, 0, sizeof(f32) * joint_count);
    memset(out_active_bits, 0, sizeof(u64) * word_count);

    if (!rules || !rule_count) return;

    i32 stack_hops[YANIM_STACK_JOINTS];
    i32* hops = stack_hops;
    SCRATCH_SCOPE scope = {0};
    if (joint_count > YANIM_STACK_JOINTS) {
        scope = scratch_arena_begin(0);
        hops = scope.arena ? scratch_allocate_aligned(&scope, sizeof(i32) * joint_count, 16) : 0;
        if (!hops) {
            scratch_arena_end(scope);
            return;
        }
    }

    for (u32 r = 0; r < rule_count; ++r) {
        const YANIM_MASK_RULE* rule = &rules[r];
        if (rule->joint == YNAME_NONE) continue;
        const u32 root = animation_joint_find(skeleton, yname_string(rule->joint));
        if (root == INVALID_ID || root >= joint_count) continue;
        const f32 w = clamp_f32(rule->weight, 0.0f, 1.0f);
        const f32 fade_denom = (f32)(rule->fade_depth + 1U);

        if (!rule->include_children) {
            out_weights[root] = w;
            continue;
        }

        // Parents always come before children in SKELETON.
        for (u32 j = 0; j < joint_count; ++j) hops[j] = -1;
        hops[root] = 0;
        for (u32 j = root; j < joint_count; ++j) {
            i32 hop = hops[j];
            if (hop < 0) {
                const i32 p = skeleton->joints[j].parent;
                if (p >= 0 && (u32)p < joint_count && hops[p] >= 0) {
                    hop = hops[p] + 1;
                    hops[j] = hop;
                }
            }
            if (hop < 0) continue;
            const f32 factor = rule->fade_depth ? clamp_f32((f32)(hop + 1) / fade_denom, 0.0f, 1.0f) : 1.0f;
            out_weights[j] = w * factor;
        }
    }

    if (scope.arena) scratch_arena_end(scope);

    u32 active = 0U;
    for (u32 j = 0; j < joint_count; ++j) {
        if (out_weights[j] > YANIM_MASK_EPS) {
            out_active_bits[j >> 6] |= 1ULL << (j & 63U);
            ++active;
        }
    }
    out_mask->active_count = active;
}

static u32 ctz64(u64 x) {
#if defined(__GNUC__) || defined(__clang__)
    return (u32)__builtin_ctzll(x);
#else
    u32 n = 0U;
    while ((x & 1ULL) == 0ULL) {
        x >>= 1;
        ++n;
    }
    return n;
#endif
}

void yanim_clip_sample_masked(
    const SKELETON* skeleton,
    const ANIMATION_CLIP* clip,
    f32 time,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose) {
    if (!mask) {
        if (clip) animation_clip_sample(skeleton, clip, time, out_pose);
        else animation_pose_rest(skeleton, out_pose);
        return;
    }
    const u32 joint_count = skeleton->joint_count;
    for (u32 wi = 0; wi < mask->word_count; ++wi) {
        u64 bits = mask->active_bits[wi];
        while (bits) {
            const u32 b = ctz64(bits);
            const u32 j = (wi << 6) + b;
            bits &= bits - 1ULL;
            if (j >= joint_count) break;
            out_pose[j].translation = skeleton->joints[j].translation;
            out_pose[j].rotation = skeleton->joints[j].rotation;
            out_pose[j].scale = skeleton->joints[j].scale;
        }
    }
    if (!clip) return;
    for (u32 i = 0; i < clip->channel_count; ++i) {
        const ANIMATION_CHANNEL* channel = &clip->channels[i];
        if (channel->joint >= joint_count || !channel->key_count) continue;
        if (!yanim_bone_mask_is_active(mask, channel->joint)) continue;
        f32 value[4];
        channel_sample(channel, time, value);
        JOINT_POSE* joint = &out_pose[channel->joint];
        switch (channel->path) {
            case ANIMATION_PATH_TRANSLATION:
                joint->translation = Vector3_create(value[0], value[1], value[2]);
                break;
            case ANIMATION_PATH_ROTATION:
                joint->rotation = Quaternion_normalize((Quaternion){{{value[0], value[1], value[2], value[3]}}});
                break;
            case ANIMATION_PATH_SCALE:
                joint->scale = Vector3_create(value[0], value[1], value[2]);
                break;
        }
    }
}

void yanim_pose_blend_masked(
    u32 joint_count,
    const JOINT_POSE* from,
    const JOINT_POSE* to,
    f32 weight,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose) {
    weight = clamp_f32(weight, 0.0f, 1.0f);
    if (!mask) {
        if (weight <= 0.0f) {
            if (out_pose != from) memcpy(out_pose, from, sizeof(JOINT_POSE) * joint_count);
            return;
        }
        if (weight >= 1.0f) {
            if (out_pose != to) memcpy(out_pose, to, sizeof(JOINT_POSE) * joint_count);
            return;
        }
        for (u32 j = 0; j < joint_count; ++j) {
            out_pose[j].translation = vec3_lerp(from[j].translation, to[j].translation, weight);
            out_pose[j].rotation = quat_slerp_safe(from[j].rotation, to[j].rotation, weight);
            out_pose[j].scale = vec3_lerp(from[j].scale, to[j].scale, weight);
        }
        return;
    }

    if (out_pose != from) memcpy(out_pose, from, sizeof(JOINT_POSE) * joint_count);
    if (weight <= YANIM_MASK_EPS || !mask->active_count) return;

    for (u32 wi = 0; wi < mask->word_count; ++wi) {
        u64 bits = mask->active_bits[wi];
        while (bits) {
            const u32 b = ctz64(bits);
            const u32 j = (wi << 6) + b;
            bits &= bits - 1ULL;
            if (j >= joint_count) break;
            const f32 w = clamp_f32(weight * mask->weights[j], 0.0f, 1.0f);
            if (w <= YANIM_MASK_EPS) continue;
            if (w >= 1.0f - YANIM_MASK_EPS) {
                out_pose[j] = to[j];
            } else {
                out_pose[j].translation = vec3_lerp(from[j].translation, to[j].translation, w);
                out_pose[j].rotation = quat_slerp_safe(from[j].rotation, to[j].rotation, w);
                out_pose[j].scale = vec3_lerp(from[j].scale, to[j].scale, w);
            }
        }
    }
}

void yanim_pose_apply_additive(
    const SKELETON* skeleton,
    const JOINT_POSE* base,
    const JOINT_POSE* additive,
    const JOINT_POSE* ref_pose,
    f32 weight,
    E_YANIM_ADDITIVE_SPACE space,
    const YANIM_BONE_MASK* mask,
    JOINT_POSE* out_pose) {
    const u32 joint_count = skeleton->joint_count;
    if (out_pose != base) memcpy(out_pose, base, sizeof(JOINT_POSE) * joint_count);
    weight = clamp_f32(weight, 0.0f, 1.0f);
    if (space == YANIM_ADDITIVE_NONE || weight <= YANIM_MASK_EPS || (mask && !mask->active_count)) return;

    if (space == YANIM_ADDITIVE_LOCAL) {
        const Quaternion id = quat_identity();
        for (u32 j = 0; j < joint_count; ++j) {
            if (mask && !yanim_bone_mask_is_active(mask, j)) continue;
            const f32 w = mask ? clamp_f32(weight * mask->weights[j], 0.0f, 1.0f) : weight;
            if (w <= YANIM_MASK_EPS) continue;

            const Vector3 dt = Vector3_sub(additive[j].translation, ref_pose[j].translation);
            const Quaternion dr = yanim_quat_shortest(Quaternion_multiply(additive[j].rotation, quat_conj(ref_pose[j].rotation)));
            const Quaternion dr_w = quat_slerp_safe(id, dr, w);
            out_pose[j].translation = Vector3_add(base[j].translation, Vector3_multiply_scalar(dt, w));
            out_pose[j].rotation = Quaternion_normalize(Quaternion_multiply(dr_w, base[j].rotation));
            for (u32 c = 0; c < 3U; ++c) {
                const f32 rs = ref_pose[j].scale.elements[c];
                const f32 ds = fabsf(rs) > 1e-6f ? (additive[j].scale.elements[c] / rs) : 1.0f;
                out_pose[j].scale.elements[c] = base[j].scale.elements[c] * (1.0f + (ds - 1.0f) * w);
            }
        }
        return;
    }

    // Mesh-space additive: preserves world/mesh-space delta axis even when parent bones twist.
    Quaternion stack_base[YANIM_STACK_JOINTS];
    Quaternion stack_ref[YANIM_STACK_JOINTS];
    Quaternion stack_add[YANIM_STACK_JOINTS];
    Quaternion stack_out[YANIM_STACK_JOINTS];
    Quaternion *m_base = stack_base, *m_ref = stack_ref, *m_add = stack_add, *m_out = stack_out;
    SCRATCH_SCOPE scope = {0};
    if (joint_count > YANIM_STACK_JOINTS) {
        scope = scratch_arena_begin(0);
        const u64 bytes = sizeof(Quaternion) * joint_count;
        m_base = scope.arena ? scratch_allocate_aligned(&scope, bytes, 16) : 0;
        m_ref = scope.arena ? scratch_allocate_aligned(&scope, bytes, 16) : 0;
        m_add = scope.arena ? scratch_allocate_aligned(&scope, bytes, 16) : 0;
        m_out = scope.arena ? scratch_allocate_aligned(&scope, bytes, 16) : 0;
        if (!m_base || !m_ref || !m_add || !m_out) {
            scratch_arena_end(scope);
            return;
        }
    }

    const Quaternion id = quat_identity();
    for (u32 j = 0; j < joint_count; ++j) {
        const i32 p = skeleton->joints[j].parent;
        if (p < 0) {
            m_base[j] = Quaternion_normalize(base[j].rotation);
            m_ref[j] = Quaternion_normalize(ref_pose[j].rotation);
            m_add[j] = Quaternion_normalize(additive[j].rotation);
        } else {
            m_base[j] = Quaternion_normalize(Quaternion_multiply(m_base[p], base[j].rotation));
            m_ref[j] = Quaternion_normalize(Quaternion_multiply(m_ref[p], ref_pose[j].rotation));
            m_add[j] = Quaternion_normalize(Quaternion_multiply(m_add[p], additive[j].rotation));
        }

        const f32 w = mask ? (yanim_bone_mask_is_active(mask, j) ? clamp_f32(weight * mask->weights[j], 0.0f, 1.0f) : 0.0f) : weight;
        if (w <= YANIM_MASK_EPS) {
            m_out[j] = p < 0 ? Quaternion_normalize(base[j].rotation) : Quaternion_normalize(Quaternion_multiply(m_out[p], base[j].rotation));
            continue;
        }
        const Quaternion dr_m = yanim_quat_shortest(Quaternion_multiply(m_add[j], quat_conj(m_ref[j])));
        const Quaternion dr_w = quat_slerp_safe(id, dr_m, w);
        m_out[j] = Quaternion_normalize(Quaternion_multiply(dr_w, m_base[j]));

        out_pose[j].rotation = p < 0 ? m_out[j] : Quaternion_normalize(Quaternion_multiply(quat_conj(m_out[p]), m_out[j]));
        const Vector3 dt = Vector3_sub(additive[j].translation, ref_pose[j].translation);
        out_pose[j].translation = Vector3_add(base[j].translation, Vector3_multiply_scalar(dt, w));
        for (u32 c = 0; c < 3U; ++c) {
            const f32 rs = ref_pose[j].scale.elements[c];
            const f32 ds = fabsf(rs) > 1e-6f ? (additive[j].scale.elements[c] / rs) : 1.0f;
            out_pose[j].scale.elements[c] = base[j].scale.elements[c] * (1.0f + (ds - 1.0f) * w);
        }
    }

    if (scope.arena) scratch_arena_end(scope);
}

void yanim_blend1d_weights(
    const f32* points,
    u32 count,
    f32 x,
    YANIM_BLEND_WEIGHT out[2],
    u32* out_count) {
    *out_count = 0U;
    if (!points || !count) return;
    if (count == 1U || x <= points[0]) {
        out[0] = (YANIM_BLEND_WEIGHT){0U, 1.0f};
        *out_count = 1U;
        return;
    }
    if (x >= points[count - 1U]) {
        out[0] = (YANIM_BLEND_WEIGHT){(u16)(count - 1U), 1.0f};
        *out_count = 1U;
        return;
    }
    for (u32 i = 0; i + 1U < count; ++i) {
        if (x <= points[i + 1U]) {
            const f32 span = points[i + 1U] - points[i];
            if (span <= 1e-6f) {
                out[0] = (YANIM_BLEND_WEIGHT){(u16)i, 1.0f};
                *out_count = 1U;
                return;
            }
            const f32 t = clamp_f32((x - points[i]) / span, 0.0f, 1.0f);
            if (t <= 1e-5f) {
                out[0] = (YANIM_BLEND_WEIGHT){(u16)i, 1.0f};
                *out_count = 1U;
            } else if (t >= 1.0f - 1e-5f) {
                out[0] = (YANIM_BLEND_WEIGHT){(u16)(i + 1U), 1.0f};
                *out_count = 1U;
            } else {
                out[0] = (YANIM_BLEND_WEIGHT){(u16)i, 1.0f - t};
                out[1] = (YANIM_BLEND_WEIGHT){(u16)(i + 1U), t};
                *out_count = 2U;
            }
            return;
        }
    }
    out[0] = (YANIM_BLEND_WEIGHT){(u16)(count - 1U), 1.0f};
    *out_count = 1U;
}

static f32 signed_angle_2d(Vector2 a, Vector2 b) {
    const f32 la2 = a.x * a.x + a.y * a.y;
    const f32 lb2 = b.x * b.x + b.y * b.y;
    if (la2 < 1e-10f || lb2 < 1e-10f) return 0.0f;
    const f32 cross = a.x * b.y - a.y * b.x;
    const f32 dot = a.x * b.x + a.y * b.y;
    return atan2f(cross, dot);
}

void yanim_blend2d_weights(
    const Vector2* points,
    u32 count,
    Vector2 p,
    E_YANIM_BLEND2D_MODE mode,
    YANIM_BLEND_WEIGHT out[YANIM_BLEND2D_MAX_ACTIVE],
    u32* out_count) {
    *out_count = 0U;
    if (!points || !count) return;
    if (count == 1U) {
        out[0] = (YANIM_BLEND_WEIGHT){0U, 1.0f};
        *out_count = 1U;
        return;
    }

    // Track top 4 weights directly (zero heap allocations, handles any sample count).
    YANIM_BLEND_WEIGHT top[YANIM_BLEND2D_MAX_ACTIVE];
    u32 top_count = 0U;
    f32 p_len = sqrtf(p.x * p.x + p.y * p.y);
    u32 nearest_idx = 0U;
    f32 nearest_dist2 = 1e30f;

    for (u32 i = 0; i < count; ++i) {
        const f32 dxn = p.x - points[i].x;
        const f32 dyn = p.y - points[i].y;
        const f32 d2 = dxn * dxn + dyn * dyn;
        if (d2 < nearest_dist2) {
            nearest_dist2 = d2;
            nearest_idx = i;
        }

        f32 h = 1.0f;
        const f32 pi_len = sqrtf(points[i].x * points[i].x + points[i].y * points[i].y);
        for (u32 j = 0; j < count; ++j) {
            if (i == j) continue;
            f32 factor = 1.0f;
            if (mode == YANIM_BLEND2D_DIRECTIONAL) {
                const f32 pj_len = sqrtf(points[j].x * points[j].x + points[j].y * points[j].y);
                const f32 avg_len = 0.5f * (pi_len + pj_len);
                const f32 d_len_ip = avg_len > 1e-5f ? (p_len - pi_len) / avg_len : 0.0f;
                const f32 d_len_ij = avg_len > 1e-5f ? (pj_len - pi_len) / avg_len : 0.0f;
                const f32 ang_ip = YANIM_DIR_ANGLE_SCALE * signed_angle_2d(points[i], p);
                const f32 ang_ij = YANIM_DIR_ANGLE_SCALE * signed_angle_2d(points[i], points[j]);
                const f32 denom = d_len_ij * d_len_ij + ang_ij * ang_ij;
                if (denom <= 1e-8f) continue;
                const f32 t = (d_len_ip * d_len_ij + ang_ip * ang_ij) / denom;
                factor = clamp_f32(1.0f - t, 0.0f, 1.0f);
            } else {
                const f32 ix = points[j].x - points[i].x;
                const f32 iy = points[j].y - points[i].y;
                const f32 denom = ix * ix + iy * iy;
                if (denom <= 1e-8f) continue;
                const f32 px = p.x - points[i].x;
                const f32 py = p.y - points[i].y;
                const f32 t = (px * ix + py * iy) / denom;
                factor = clamp_f32(1.0f - t, 0.0f, 1.0f);
            }
            if (factor < h) h = factor;
            if (h <= 1e-4f) {
                h = 0.0f;
                break;
            }
        }

        if (h <= 1e-4f) continue;
        if (top_count < YANIM_BLEND2D_MAX_ACTIVE) {
            u32 pos = top_count++;
            while (pos > 0U && top[pos - 1U].weight < h) {
                top[pos] = top[pos - 1U];
                --pos;
            }
            top[pos] = (YANIM_BLEND_WEIGHT){(u16)i, h};
        } else if (h > top[YANIM_BLEND2D_MAX_ACTIVE - 1U].weight) {
            u32 pos = YANIM_BLEND2D_MAX_ACTIVE - 1U;
            while (pos > 0U && top[pos - 1U].weight < h) {
                top[pos] = top[pos - 1U];
                --pos;
            }
            top[pos] = (YANIM_BLEND_WEIGHT){(u16)i, h};
        }
    }

    f32 sum = 0.0f;
    for (u32 i = 0; i < top_count; ++i) sum += top[i].weight;
    if (sum <= 1e-6f || !top_count) {
        out[0] = (YANIM_BLEND_WEIGHT){(u16)nearest_idx, 1.0f};
        *out_count = 1U;
        return;
    }
    const f32 inv = 1.0f / sum;
    for (u32 i = 0; i < top_count; ++i) {
        out[i] = (YANIM_BLEND_WEIGHT){top[i].index, top[i].weight * inv};
    }
    *out_count = top_count;
}

void yanim_dead_blend_capture(
    u32 joint_count,
    const JOINT_POSE* prev_pose,
    const JOINT_POSE* curr_pose,
    f32 prev_dt,
    f32 duration,
    YANIM_DEAD_BLEND_JOINT* out_state) {
    (void)duration;
    const b8 has_vel = prev_pose && prev_dt > 1e-5f && isfinite(prev_dt);
    const f32 inv_dt = has_vel ? (1.0f / prev_dt) : 0.0f;
    for (u32 j = 0; j < joint_count; ++j) {
        out_state[j].pose = curr_pose[j];
        out_state[j].pose.rotation = Quaternion_normalize(curr_pose[j].rotation);
        if (!has_vel) {
            out_state[j].vel_t = Vector3_zero();
            out_state[j].vel_r = Vector3_zero();
            out_state[j].vel_s = Vector3_zero();
            continue;
        }
        const Vector3 vt = Vector3_multiply_scalar(Vector3_sub(curr_pose[j].translation, prev_pose[j].translation), inv_dt);
        const Quaternion dq = yanim_quat_shortest(Quaternion_multiply(curr_pose[j].rotation, quat_conj(prev_pose[j].rotation)));
        const Vector3 vr = Vector3_multiply_scalar(quat_to_rotvec(dq), inv_dt);
        const Vector3 vs = Vector3_multiply_scalar(Vector3_sub(curr_pose[j].scale, prev_pose[j].scale), inv_dt);
        out_state[j].vel_t = vec3_clamp_len(vt, YANIM_MAX_LINEAR_VEL);
        out_state[j].vel_r = vec3_clamp_len(vr, YANIM_MAX_ANGULAR_VEL);
        out_state[j].vel_s = vec3_clamp_len(vs, YANIM_MAX_SCALE_VEL);
    }
}

void yanim_dead_blend_apply(
    u32 joint_count,
    const YANIM_DEAD_BLEND_JOINT* state,
    f32 elapsed,
    f32 duration,
    const JOINT_POSE* target_pose,
    JOINT_POSE* out_pose) {
    if (duration <= 1e-5f || elapsed >= duration) {
        if (out_pose != target_pose) memcpy(out_pose, target_pose, sizeof(JOINT_POSE) * joint_count);
        return;
    }
    const f32 t = clamp_f32(elapsed, 0.0f, duration);
    const f32 u = t / duration;
    // C2 quintic smoothstep for zero acceleration pop at both ends.
    const f32 alpha = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
    // Exponential velocity decay factor integrated over [0, t].
    const f32 decay = 4.0f / duration;
    const f32 disp = (1.0f - expf(-decay * t)) / decay;

    for (u32 j = 0; j < joint_count; ++j) {
        const YANIM_DEAD_BLEND_JOINT* s = &state[j];
        const Vector3 dead_t = Vector3_add(s->pose.translation, Vector3_multiply_scalar(s->vel_t, disp));
        const Quaternion dead_r = Quaternion_normalize(Quaternion_multiply(rotvec_to_quat(Vector3_multiply_scalar(s->vel_r, disp)), s->pose.rotation));
        const Vector3 dead_s = Vector3_add(s->pose.scale, Vector3_multiply_scalar(s->vel_s, disp));
        out_pose[j].translation = vec3_lerp(dead_t, target_pose[j].translation, alpha);
        out_pose[j].rotation = quat_slerp_safe(dead_r, target_pose[j].rotation, alpha);
        out_pose[j].scale = vec3_lerp(dead_s, target_pose[j].scale, alpha);
    }
}

static b8 event_matches_markers(const ANIMATION_EVENT* ev, const yname* markers, u32 marker_count) {
    if (!ev->name[0]) return false;
    const yname h = yname_hash(ev->name);
    for (u32 i = 0; i < marker_count; ++i) {
        if (markers[i] == h) return true;
    }
    return false;
}

static u32 collect_markers(const ANIMATION_CLIP* clip, const yname* markers, u32 marker_count, f32* out_times, u32 max_out) {
    u32 n = 0U;
    for (u32 i = 0; i < clip->event_count && n < max_out; ++i) {
        if (event_matches_markers(&clip->events[i], markers, marker_count)) {
            out_times[n++] = clip->events[i].time;
        }
    }
    return n;
}

f32 yanim_sync_time_from_leader(
    const ANIMATION_CLIP* leader,
    f32 leader_time,
    const ANIMATION_CLIP* follower,
    const yname* markers,
    u32 marker_count) {
    if (!leader || !follower || leader->duration <= 1e-6f || follower->duration <= 1e-6f) return 0.0f;
    f32 wrapped = fmodf(leader_time, leader->duration);
    if (wrapped < 0.0f) wrapped += leader->duration;

    if (markers && marker_count > 0U && leader->event_count > 0U && follower->event_count > 0U) {
        f32 l_times[32];
        f32 f_times[32];
        const u32 l_count = collect_markers(leader, markers, marker_count, l_times, 32U);
        const u32 f_count = collect_markers(follower, markers, marker_count, f_times, 32U);
        if (l_count > 0U && f_count > 0U) {
            // Find enclosing interval index k in leader, wrapping around clip end to first marker.
            u32 k = l_count - 1U;
            f32 t0 = l_times[l_count - 1U];
            f32 t1 = l_times[0] + leader->duration;
            f32 q = wrapped < l_times[0] ? wrapped + leader->duration : wrapped;
            for (u32 i = 0; i + 1U < l_count; ++i) {
                if (wrapped >= l_times[i] && wrapped < l_times[i + 1U]) {
                    k = i;
                    t0 = l_times[i];
                    t1 = l_times[i + 1U];
                    q = wrapped;
                    break;
                }
            }
            const f32 span = t1 - t0;
            const f32 frac = span > 1e-6f ? clamp_f32((q - t0) / span, 0.0f, 1.0f) : 0.0f;

            const u32 fk = k % f_count;
            const u32 fn = (fk + 1U) % f_count;
            const f32 ft0 = f_times[fk];
            const f32 ft1 = fn > fk ? f_times[fn] : (f_times[fn] + follower->duration);
            f32 out = ft0 + (ft1 - ft0) * frac;
            out = fmodf(out, follower->duration);
            if (out < 0.0f) out += follower->duration;
            return out;
        }
    }

    return (wrapped / leader->duration) * follower->duration;
}
