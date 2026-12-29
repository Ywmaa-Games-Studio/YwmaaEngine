#include "net/net_lag_comp.h"

#ifdef YNET_DISABLED

b8 net_lag_comp_is_available(void) {
    return false;
}

NET_LAG_COMP_CONTEXT* net_lag_comp_create(const NET_LAG_COMP_CONFIG* config) {
    (void)config;
    return 0;
}

void net_lag_comp_destroy(NET_LAG_COMP_CONTEXT* ctx) {
    (void)ctx;
}

b8 net_lag_comp_begin_frame(NET_LAG_COMP_CONTEXT* ctx, u32 tick, f64 timestamp_s) {
    (void)ctx;
    (void)tick;
    (void)timestamp_s;
    return false;
}

b8 net_lag_comp_record_entity(NET_LAG_COMP_CONTEXT* ctx, const NET_LAG_POSE* pose) {
    (void)ctx;
    (void)pose;
    return false;
}

b8 net_lag_comp_end_frame(NET_LAG_COMP_CONTEXT* ctx) {
    (void)ctx;
    return false;
}

b8 net_lag_comp_record_frame(
    NET_LAG_COMP_CONTEXT* ctx,
    u32 tick,
    f64 timestamp_s,
    const NET_LAG_POSE* poses,
    u32 pose_count) {
    (void)ctx;
    (void)tick;
    (void)timestamp_s;
    (void)poses;
    (void)pose_count;
    return false;
}

void net_lag_comp_remove_entity(NET_LAG_COMP_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
}

f64 net_lag_comp_max_rewind(const NET_LAG_COMP_CONTEXT* ctx) {
    (void)ctx;
    return 0.0;
}

f64 net_lag_comp_compute_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    const YNET_ENDPOINT* endpoint,
    YNET_PEER_HANDLE client_peer,
    f64 client_interp_delay_s,
    b8* out_was_clamped) {
    (void)ctx;
    (void)endpoint;
    (void)client_peer;
    (void)client_interp_delay_s;
    if (out_was_clamped) *out_was_clamped = false;
    return now_s;
}

f64 net_lag_comp_clamp_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    f64 requested_time_s,
    b8* out_was_clamped) {
    (void)ctx;
    (void)now_s;
    if (out_was_clamped) *out_was_clamped = false;
    return requested_time_s;
}

b8 net_lag_comp_sample_entity(
    NET_LAG_COMP_CONTEXT* ctx,
    NET_ID net_id,
    f64 target_time_s,
    b8 clamp_to_window,
    NET_LAG_POSE* out_pose,
    b8* out_was_clamped) {
    (void)ctx;
    (void)net_id;
    (void)target_time_s;
    (void)clamp_to_window;
    (void)out_pose;
    if (out_was_clamped) *out_was_clamped = false;
    return false;
}

b8 net_lag_comp_raycast(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 origin,
    Vector3 direction,
    f32 max_distance,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hit) {
    (void)ctx;
    (void)origin;
    (void)direction;
    (void)max_distance;
    (void)params;
    if (out_hit) *out_hit = (NET_LAG_HIT){0};
    return false;
}

u32 net_lag_comp_overlap_sphere(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    (void)ctx;
    (void)center;
    (void)radius;
    (void)params;
    (void)out_hits;
    (void)max_hits;
    return 0U;
}

u32 net_lag_comp_overlap_capsule(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 seg_a,
    Vector3 seg_b,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    (void)ctx;
    (void)seg_a;
    (void)seg_b;
    (void)radius;
    (void)params;
    (void)out_hits;
    (void)max_hits;
    return 0U;
}

u32 net_lag_comp_overlap_aabb(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    Vector3 half_extents,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    (void)ctx;
    (void)center;
    (void)half_extents;
    (void)params;
    (void)out_hits;
    (void)max_hits;
    return 0U;
}

b8 net_lag_comp_rewind_begin(
    NET_LAG_COMP_CONTEXT* ctx,
    YWORLD* world,
    const NET_REPL_CONTEXT* repl,
    f64 target_time_s,
    b8 clamp_to_window,
    PFN_NET_LAG_CAPTURE_POSE capture_fn,
    PFN_NET_LAG_APPLY_POSE apply_fn,
    void* user_data,
    NET_LAG_REWIND_SCOPE* out_scope) {
    (void)ctx;
    (void)world;
    (void)repl;
    (void)target_time_s;
    (void)clamp_to_window;
    (void)capture_fn;
    (void)apply_fn;
    (void)user_data;
    if (out_scope) *out_scope = (NET_LAG_REWIND_SCOPE){0};
    return false;
}

void net_lag_comp_rewind_end(NET_LAG_REWIND_SCOPE* scope) {
    (void)scope;
}

void net_lag_comp_stats(const NET_LAG_COMP_CONTEXT* ctx, NET_LAG_COMP_STATS* out_stats) {
    (void)ctx;
    if (out_stats) *out_stats = (NET_LAG_COMP_STATS){0};
}

#else  // !YNET_DISABLED

#include "core/ymemory.h"
#include "math/ymath.h"

#include <math.h>
#include <string.h>

static void* nlc_alloc(const ALLOCATOR* alloc, u64 size, u32 align) {
    if (size == 0) return 0;
    return allocator_allocate(alloc, size, align ? align : 8U, MEMORY_TAG_NET);
}

static void nlc_free(const ALLOCATOR* alloc, void* ptr, u64 old_size) {
    if (ptr) allocator_free(alloc, ptr, old_size);
}

static inline u32 nlc_next_pow2(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

static inline u32 nlc_net_id_hash(NET_ID id) {
    u64 key = net_id_to_u64(id);
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdULL;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ULL;
    key ^= key >> 33;
    return (u32)key;
}

static inline b8 nlc_vec3_finite(Vector3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static inline b8 nlc_quat_finite(Quaternion q) {
    return isfinite(q.x) && isfinite(q.y) && isfinite(q.z) && isfinite(q.w);
}

static inline Quaternion nlc_quat_identity(void) {
    return (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
}

static Quaternion nlc_quat_safe_norm(Quaternion q) {
    if (!nlc_quat_finite(q)) return nlc_quat_identity();
    f32 ls = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (ls < 1e-12f) return nlc_quat_identity();
    f32 inv = 1.0f / sqrtf(ls);
    return (Quaternion){q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

static Vector3 nlc_vadd(Vector3 a, Vector3 b) {
    return (Vector3){a.x + b.x, a.y + b.y, a.z + b.z};
}

static Vector3 nlc_vsub(Vector3 a, Vector3 b) {
    return (Vector3){a.x - b.x, a.y - b.y, a.z - b.z};
}

static Vector3 nlc_vscale(Vector3 a, f32 s) {
    return (Vector3){a.x * s, a.y * s, a.z * s};
}

static f32 nlc_vdot(Vector3 a, Vector3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Vector3 nlc_vcross(Vector3 a, Vector3 b) {
    return (Vector3){
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

static f32 nlc_vlen_sq(Vector3 a) {
    return nlc_vdot(a, a);
}

static Vector3 nlc_vnorm_safe(Vector3 v, Vector3 fallback) {
    f32 ls = nlc_vlen_sq(v);
    if (ls < 1e-12f) return fallback;
    f32 inv = 1.0f / sqrtf(ls);
    return nlc_vscale(v, inv);
}

static Vector3 nlc_quat_rotate(Quaternion q, Vector3 v) {
    Vector3 u = {q.x, q.y, q.z};
    Vector3 t = nlc_vscale(nlc_vcross(u, v), 2.0f);
    return nlc_vadd(v, nlc_vadd(nlc_vscale(t, q.w), nlc_vcross(u, t)));
}

static f32 nlc_clampf(f32 v, f32 lo, f32 hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ---------------------------------------------------------------------------
// Geometry & intersection helpers
// ---------------------------------------------------------------------------

static b8 nlc_bounds_valid(const NET_LAG_BOUNDS* b) {
    if (!b || !nlc_vec3_finite(b->local_offset)) return false;
    switch (b->type) {
        case NET_LAG_SHAPE_SPHERE:
            return isfinite(b->radius) && b->radius >= 0.0f;
        case NET_LAG_SHAPE_AABB:
            return nlc_vec3_finite(b->half_extents) &&
                   b->half_extents.x >= 0.0f && b->half_extents.y >= 0.0f && b->half_extents.z >= 0.0f;
        case NET_LAG_SHAPE_CAPSULE:
            return isfinite(b->radius) && b->radius >= 0.0f &&
                   isfinite(b->half_height) && b->half_height >= 0.0f;
        default:
            return false;
    }
}

static void nlc_capsule_world_segment(const NET_LAG_POSE* pose, Vector3* out_a, Vector3* out_b) {
    Vector3 center = nlc_vadd(pose->position, nlc_quat_rotate(pose->rotation, pose->bounds.local_offset));
    Vector3 axis = nlc_quat_rotate(pose->rotation, (Vector3){0.0f, 1.0f, 0.0f});
    Vector3 off = nlc_vscale(axis, pose->bounds.half_height);
    *out_a = nlc_vsub(center, off);
    *out_b = nlc_vadd(center, off);
}

static Vector3 nlc_closest_point_on_seg(Vector3 a, Vector3 b, Vector3 p) {
    Vector3 ab = nlc_vsub(b, a);
    f32 ab_sq = nlc_vlen_sq(ab);
    if (ab_sq < 1e-12f) return a;
    f32 t = nlc_clampf(nlc_vdot(nlc_vsub(p, a), ab) / ab_sq, 0.0f, 1.0f);
    return nlc_vadd(a, nlc_vscale(ab, t));
}

static Vector3 nlc_closest_point_on_aabb(Vector3 bmin, Vector3 bmax, Vector3 p) {
    return (Vector3){
        nlc_clampf(p.x, bmin.x, bmax.x),
        nlc_clampf(p.y, bmin.y, bmax.y),
        nlc_clampf(p.z, bmin.z, bmax.z),
    };
}

// Ericson, Real-Time Collision Detection (5.1.9): closest squared distance between segments AB and CD.
static f32 nlc_seg_seg_dist_sq(Vector3 p1, Vector3 q1, Vector3 p2, Vector3 q2, Vector3* out_c1, Vector3* out_c2) {
    Vector3 d1 = nlc_vsub(q1, p1);
    Vector3 d2 = nlc_vsub(q2, p2);
    Vector3 r = nlc_vsub(p1, p2);
    f32 a = nlc_vdot(d1, d1);
    f32 e = nlc_vdot(d2, d2);
    f32 f = nlc_vdot(d2, r);
    f32 s = 0.0f, t = 0.0f;

    if (a <= 1e-12f && e <= 1e-12f) {
        s = t = 0.0f;
    } else if (a <= 1e-12f) {
        s = 0.0f;
        t = nlc_clampf(f / e, 0.0f, 1.0f);
    } else {
        f32 c = nlc_vdot(d1, r);
        if (e <= 1e-12f) {
            t = 0.0f;
            s = nlc_clampf(-c / a, 0.0f, 1.0f);
        } else {
            f32 b = nlc_vdot(d1, d2);
            f32 denom = a * e - b * b;
            s = (denom != 0.0f) ? nlc_clampf((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = nlc_clampf(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = nlc_clampf((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    Vector3 c1 = nlc_vadd(p1, nlc_vscale(d1, s));
    Vector3 c2 = nlc_vadd(p2, nlc_vscale(d2, t));
    if (out_c1) *out_c1 = c1;
    if (out_c2) *out_c2 = c2;
    return nlc_vlen_sq(nlc_vsub(c1, c2));
}

static b8 nlc_ray_sphere(Vector3 ro, Vector3 rd, f32 max_d, Vector3 center, f32 radius, f32* out_t, Vector3* out_n) {
    Vector3 m = nlc_vsub(ro, center);
    f32 b = nlc_vdot(m, rd);
    f32 c = nlc_vdot(m, m) - radius * radius;
    if (c <= 0.0f) {
        *out_t = 0.0f;
        *out_n = nlc_vnorm_safe(m, nlc_vscale(rd, -1.0f));
        return true;
    }
    if (b > 0.0f) return false;
    f32 disc = b * b - c;
    if (disc < 0.0f) return false;
    f32 t = -b - sqrtf(disc);
    if (t < 0.0f) t = 0.0f;
    if (t > max_d) return false;
    Vector3 hp = nlc_vadd(ro, nlc_vscale(rd, t));
    *out_t = t;
    *out_n = nlc_vnorm_safe(nlc_vsub(hp, center), nlc_vscale(rd, -1.0f));
    return true;
}

static b8 nlc_ray_aabb(Vector3 ro, Vector3 rd, f32 max_d, Vector3 bmin, Vector3 bmax, f32* out_t, Vector3* out_n) {
    f32 tmin = 0.0f;
    f32 tmax = max_d;
    Vector3 normal = nlc_vscale(rd, -1.0f);

    const f32 o[3] = {ro.x, ro.y, ro.z};
    const f32 d[3] = {rd.x, rd.y, rd.z};
    const f32 mn[3] = {bmin.x, bmin.y, bmin.z};
    const f32 mx[3] = {bmax.x, bmax.y, bmax.z};

    for (u32 axis = 0U; axis < 3U; ++axis) {
        if (fabsf(d[axis]) < 1e-8f) {
            if (o[axis] < mn[axis] || o[axis] > mx[axis]) return false;
        } else {
            f32 inv_d = 1.0f / d[axis];
            f32 t1 = (mn[axis] - o[axis]) * inv_d;
            f32 t2 = (mx[axis] - o[axis]) * inv_d;
            f32 sign = -1.0f;
            if (t1 > t2) {
                f32 tmp = t1;
                t1 = t2;
                t2 = tmp;
                sign = 1.0f;
            }
            if (t1 > tmin) {
                tmin = t1;
                normal = (Vector3){0.0f, 0.0f, 0.0f};
                normal.elements[axis] = sign;
            }
            if (t2 < tmax) tmax = t2;
            if (tmin > tmax) return false;
        }
    }
    if (tmin < 0.0f || tmin > max_d) return false;
    *out_t = tmin;
    *out_n = normal;
    return true;
}

static b8 nlc_ray_capsule(
    Vector3 ro,
    Vector3 rd,
    f32 max_d,
    const NET_LAG_POSE* pose,
    f32* out_t,
    Vector3* out_n) {
    Vector3 world_center = nlc_vadd(pose->position, nlc_quat_rotate(pose->rotation, pose->bounds.local_offset));
    Quaternion inv_rot = Quaternion_inverse(pose->rotation);
    Vector3 lo = nlc_quat_rotate(inv_rot, nlc_vsub(ro, world_center));
    Vector3 ld = nlc_quat_rotate(inv_rot, rd);

    f32 r = pose->bounds.radius;
    f32 hh = pose->bounds.half_height;
    b8 hit = false;
    f32 best_t = max_d + 1.0f;
    Vector3 best_ln = {0.0f, 1.0f, 0.0f};

    // Cylinder wall along local Y in [-hh, +hh].
    f32 a = ld.x * ld.x + ld.z * ld.z;
    f32 b = 2.0f * (lo.x * ld.x + lo.z * ld.z);
    f32 c = lo.x * lo.x + lo.z * lo.z - r * r;
    if (c <= 0.0f && lo.y >= -hh && lo.y <= hh) {
        best_t = 0.0f;
        best_ln = nlc_vnorm_safe((Vector3){lo.x, 0.0f, lo.z}, nlc_vscale(ld, -1.0f));
        hit = true;
    } else if (a > 1e-8f) {
        f32 disc = b * b - 4.0f * a * c;
        if (disc >= 0.0f) {
            f32 sq = sqrtf(disc);
            f32 t = (-b - sq) / (2.0f * a);
            if (t >= 0.0f && t <= max_d) {
                f32 y = lo.y + ld.y * t;
                if (y >= -hh && y <= hh && t < best_t) {
                    best_t = t;
                    best_ln = nlc_vnorm_safe((Vector3){lo.x + ld.x * t, 0.0f, lo.z + ld.z * t}, nlc_vscale(ld, -1.0f));
                    hit = true;
                }
            }
        }
    }

    // Endcap spheres at (0, +hh, 0) and (0, -hh, 0).
    f32 cap_t = 0.0f;
    Vector3 cap_n = {0};
    if (nlc_ray_sphere(lo, ld, max_d, (Vector3){0.0f, hh, 0.0f}, r, &cap_t, &cap_n) && cap_t < best_t) {
        best_t = cap_t;
        best_ln = cap_n;
        hit = true;
    }
    if (nlc_ray_sphere(lo, ld, max_d, (Vector3){0.0f, -hh, 0.0f}, r, &cap_t, &cap_n) && cap_t < best_t) {
        best_t = cap_t;
        best_ln = cap_n;
        hit = true;
    }

    if (!hit) return false;
    *out_t = best_t;
    *out_n = nlc_vnorm_safe(nlc_quat_rotate(pose->rotation, best_ln), (Vector3){0.0f, 1.0f, 0.0f});
    return true;
}

static f32 nlc_seg_aabb_dist_sq(Vector3 a, Vector3 b, Vector3 bmin, Vector3 bmax, Vector3* out_pt) {
    Vector3 ab = nlc_vsub(b, a);
    f32 len = sqrtf(nlc_vlen_sq(ab));
    if (len > 1e-6f) {
        f32 t = 0.0f;
        Vector3 n = {0};
        if (nlc_ray_aabb(a, nlc_vscale(ab, 1.0f / len), len, bmin, bmax, &t, &n)) {
            if (out_pt) *out_pt = nlc_vadd(a, nlc_vscale(ab, t / len));
            return 0.0f;
        }
    }

    Vector3 best_pt = nlc_closest_point_on_aabb(bmin, bmax, a);
    f32 best_sq = nlc_vlen_sq(nlc_vsub(a, best_pt));

    Vector3 pb = nlc_closest_point_on_aabb(bmin, bmax, b);
    f32 sq_b = nlc_vlen_sq(nlc_vsub(b, pb));
    if (sq_b < best_sq) {
        best_sq = sq_b;
        best_pt = pb;
    }

    const Vector3 corners[8] = {
        {bmin.x, bmin.y, bmin.z}, {bmax.x, bmin.y, bmin.z},
        {bmin.x, bmax.y, bmin.z}, {bmax.x, bmax.y, bmin.z},
        {bmin.x, bmin.y, bmax.z}, {bmax.x, bmin.y, bmax.z},
        {bmin.x, bmax.y, bmax.z}, {bmax.x, bmax.y, bmax.z},
    };
    static const u8 edges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7},
        {0, 2}, {1, 3}, {4, 6}, {5, 7},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (u32 i = 0U; i < 12U; ++i) {
        Vector3 c1 = {0}, c2 = {0};
        f32 sq = nlc_seg_seg_dist_sq(a, b, corners[edges[i][0]], corners[edges[i][1]], &c1, &c2);
        if (sq < best_sq) {
            best_sq = sq;
            best_pt = c2;
        }
    }
    if (out_pt) *out_pt = best_pt;
    return best_sq;
}

static b8 nlc_overlap_pose_sphere(const NET_LAG_POSE* pose, Vector3 sc, f32 sr, f32* out_dist, Vector3* out_pt, Vector3* out_n) {
    Vector3 wc = nlc_vadd(pose->position, nlc_quat_rotate(pose->rotation, pose->bounds.local_offset));
    if (pose->bounds.type == NET_LAG_SHAPE_SPHERE) {
        Vector3 d = nlc_vsub(wc, sc);
        f32 dist = sqrtf(nlc_vlen_sq(d));
        if (dist > sr + pose->bounds.radius) return false;
        *out_dist = dist;
        *out_n = nlc_vnorm_safe(nlc_vsub(sc, wc), (Vector3){0.0f, 1.0f, 0.0f});
        *out_pt = nlc_vadd(wc, nlc_vscale(*out_n, pose->bounds.radius));
        return true;
    }
    if (pose->bounds.type == NET_LAG_SHAPE_AABB) {
        Vector3 bmin = nlc_vsub(wc, pose->bounds.half_extents);
        Vector3 bmax = nlc_vadd(wc, pose->bounds.half_extents);
        Vector3 cp = nlc_closest_point_on_aabb(bmin, bmax, sc);
        Vector3 d = nlc_vsub(sc, cp);
        f32 dist = sqrtf(nlc_vlen_sq(d));
        if (dist > sr) return false;
        *out_dist = dist;
        *out_pt = cp;
        *out_n = nlc_vnorm_safe(d, (Vector3){0.0f, 1.0f, 0.0f});
        return true;
    }
    Vector3 ca = {0}, cb = {0};
    nlc_capsule_world_segment(pose, &ca, &cb);
    Vector3 cp = nlc_closest_point_on_seg(ca, cb, sc);
    Vector3 d = nlc_vsub(sc, cp);
    f32 dist = sqrtf(nlc_vlen_sq(d));
    if (dist > sr + pose->bounds.radius) return false;
    *out_dist = dist;
    *out_n = nlc_vnorm_safe(d, (Vector3){0.0f, 1.0f, 0.0f});
    *out_pt = nlc_vadd(cp, nlc_vscale(*out_n, pose->bounds.radius));
    return true;
}

static b8 nlc_overlap_pose_capsule(
    const NET_LAG_POSE* pose,
    Vector3 qa,
    Vector3 qb,
    f32 qr,
    f32* out_dist,
    Vector3* out_pt,
    Vector3* out_n) {
    Vector3 wc = nlc_vadd(pose->position, nlc_quat_rotate(pose->rotation, pose->bounds.local_offset));
    if (pose->bounds.type == NET_LAG_SHAPE_SPHERE) {
        Vector3 cp = nlc_closest_point_on_seg(qa, qb, wc);
        Vector3 d = nlc_vsub(cp, wc);
        f32 dist = sqrtf(nlc_vlen_sq(d));
        if (dist > qr + pose->bounds.radius) return false;
        *out_dist = dist;
        *out_n = nlc_vnorm_safe(d, (Vector3){0.0f, 1.0f, 0.0f});
        *out_pt = nlc_vadd(wc, nlc_vscale(*out_n, pose->bounds.radius));
        return true;
    }
    if (pose->bounds.type == NET_LAG_SHAPE_AABB) {
        Vector3 bmin = nlc_vsub(wc, pose->bounds.half_extents);
        Vector3 bmax = nlc_vadd(wc, pose->bounds.half_extents);
        Vector3 pt = {0};
        f32 sq = nlc_seg_aabb_dist_sq(qa, qb, bmin, bmax, &pt);
        if (sq > qr * qr) return false;
        *out_dist = sqrtf(sq);
        *out_pt = pt;
        Vector3 cp = nlc_closest_point_on_seg(qa, qb, pt);
        *out_n = nlc_vnorm_safe(nlc_vsub(cp, pt), (Vector3){0.0f, 1.0f, 0.0f});
        return true;
    }
    Vector3 ca = {0}, cb = {0};
    nlc_capsule_world_segment(pose, &ca, &cb);
    Vector3 c1 = {0}, c2 = {0};
    f32 sq = nlc_seg_seg_dist_sq(qa, qb, ca, cb, &c1, &c2);
    f32 sum_r = qr + pose->bounds.radius;
    if (sq > sum_r * sum_r) return false;
    *out_dist = sqrtf(sq);
    *out_n = nlc_vnorm_safe(nlc_vsub(c1, c2), (Vector3){0.0f, 1.0f, 0.0f});
    *out_pt = nlc_vadd(c2, nlc_vscale(*out_n, pose->bounds.radius));
    return true;
}

static b8 nlc_overlap_pose_aabb(
    const NET_LAG_POSE* pose,
    Vector3 qcenter,
    Vector3 qhalf,
    f32* out_dist,
    Vector3* out_pt,
    Vector3* out_n) {
    Vector3 qmin = nlc_vsub(qcenter, qhalf);
    Vector3 qmax = nlc_vadd(qcenter, qhalf);
    Vector3 wc = nlc_vadd(pose->position, nlc_quat_rotate(pose->rotation, pose->bounds.local_offset));

    if (pose->bounds.type == NET_LAG_SHAPE_SPHERE) {
        Vector3 cp = nlc_closest_point_on_aabb(qmin, qmax, wc);
        Vector3 d = nlc_vsub(cp, wc);
        f32 dist = sqrtf(nlc_vlen_sq(d));
        if (dist > pose->bounds.radius) return false;
        *out_dist = dist;
        *out_pt = cp;
        *out_n = nlc_vnorm_safe(d, (Vector3){0.0f, 1.0f, 0.0f});
        return true;
    }
    if (pose->bounds.type == NET_LAG_SHAPE_AABB) {
        Vector3 bmin = nlc_vsub(wc, pose->bounds.half_extents);
        Vector3 bmax = nlc_vadd(wc, pose->bounds.half_extents);
        if (bmax.x < qmin.x || bmin.x > qmax.x ||
            bmax.y < qmin.y || bmin.y > qmax.y ||
            bmax.z < qmin.z || bmin.z > qmax.z) {
            return false;
        }
        *out_pt = nlc_closest_point_on_aabb(bmin, bmax, qcenter);
        *out_dist = sqrtf(nlc_vlen_sq(nlc_vsub(wc, qcenter)));
        *out_n = nlc_vnorm_safe(nlc_vsub(qcenter, wc), (Vector3){0.0f, 1.0f, 0.0f});
        return true;
    }
    Vector3 ca = {0}, cb = {0};
    nlc_capsule_world_segment(pose, &ca, &cb);
    Vector3 pt = {0};
    f32 sq = nlc_seg_aabb_dist_sq(ca, cb, qmin, qmax, &pt);
    if (sq > pose->bounds.radius * pose->bounds.radius) return false;
    *out_dist = sqrtf(sq);
    *out_pt = pt;
    Vector3 cp = nlc_closest_point_on_seg(ca, cb, pt);
    *out_n = nlc_vnorm_safe(nlc_vsub(pt, cp), (Vector3){0.0f, 1.0f, 0.0f});
    return true;
}

// ---------------------------------------------------------------------------
// Lag compensation ring buffer
// ---------------------------------------------------------------------------

typedef struct NLC_MAP_ENTRY {
    NET_ID net_id;
    u32 slot;
    b8 occupied;
} NLC_MAP_ENTRY;

struct NET_LAG_COMP_CONTEXT {
    ALLOCATOR allocator;
    u32 max_entities;
    u32 history_frames;
    f64 max_rewind_s;
    const NET_REPL_CONTEXT* repl;

    u32* frame_ticks;          // [history_frames]
    f64* frame_timestamps;     // [history_frames]
    u32 head;                  // Next frame index to write
    u32 frame_count;
    b8 frame_open;
    u32 open_frame_slot;
    b8 scope_active;

    // Live entity slot directory
    NET_ID* slot_ids;          // [max_entities]
    u32* live_gen;             // [max_entities] (0 = removed/unused)
    u32* free_slots;           // [max_entities]
    u32 free_top;
    u32 tracked_entities;

    NLC_MAP_ENTRY* map;
    u32 map_mask;

    // Flat ring storage [history_frames * max_entities]
    NET_LAG_POSE* frame_poses;
    u32* frame_present_gen;

    // Zero-alloc scoped rewind save buffer [max_entities]
    NET_LAG_POSE* saved_poses;

    NET_LAG_COMP_STATS stats;
};

static b8 nlc_map_find(const NET_LAG_COMP_CONTEXT* ctx, NET_ID id, u32* out_slot) {
    if (!net_id_is_valid(id) || !ctx->map) return false;
    u32 cap = ctx->map_mask + 1U;
    u32 idx = nlc_net_id_hash(id) & ctx->map_mask;
    for (u32 p = 0U; p < cap; ++p) {
        const NLC_MAP_ENTRY* e = &ctx->map[idx];
        if (!e->occupied) return false;
        if (net_id_equals(e->net_id, id)) {
            if (out_slot) *out_slot = e->slot;
            return true;
        }
        idx = (idx + 1U) & ctx->map_mask;
    }
    return false;
}

static void nlc_map_insert(NET_LAG_COMP_CONTEXT* ctx, NET_ID id, u32 slot) {
    u32 idx = nlc_net_id_hash(id) & ctx->map_mask;
    for (;;) {
        NLC_MAP_ENTRY* e = &ctx->map[idx];
        if (!e->occupied || net_id_equals(e->net_id, id)) {
            e->net_id = id;
            e->slot = slot;
            e->occupied = true;
            return;
        }
        idx = (idx + 1U) & ctx->map_mask;
    }
}

static void nlc_map_remove(NET_LAG_COMP_CONTEXT* ctx, NET_ID id) {
    u32 cap = ctx->map_mask + 1U;
    u32 idx = nlc_net_id_hash(id) & ctx->map_mask;
    for (u32 p = 0U; p < cap; ++p) {
        if (!ctx->map[idx].occupied) return;
        if (net_id_equals(ctx->map[idx].net_id, id)) break;
        idx = (idx + 1U) & ctx->map_mask;
        if (p + 1U == cap) return;
    }
    u32 hole = idx;
    u32 next = (hole + 1U) & ctx->map_mask;
    while (ctx->map[next].occupied) {
        u32 ideal = nlc_net_id_hash(ctx->map[next].net_id) & ctx->map_mask;
        if (((next - ideal) & ctx->map_mask) >= ((next - hole) & ctx->map_mask)) {
            ctx->map[hole] = ctx->map[next];
            hole = next;
        }
        next = (next + 1U) & ctx->map_mask;
    }
    ctx->map[hole].occupied = false;
    ctx->map[hole].net_id = NET_ID_INVALID;
    ctx->map[hole].slot = 0U;
}

b8 net_lag_comp_is_available(void) {
    return true;
}

NET_LAG_COMP_CONTEXT* net_lag_comp_create(const NET_LAG_COMP_CONFIG* config) {
    ALLOCATOR alloc = (config && (config->allocator.vtable || config->allocator.default_tag))
                          ? config->allocator
                          : allocator_heap(MEMORY_TAG_NET);

    u32 max_ent = (config && config->max_entities) ? config->max_entities : 256U;
    u32 hist = (config && config->history_frames) ? config->history_frames : 64U;
    if (hist < 2U) hist = 2U;
    if (hist > 512U) hist = 512U;

    f64 max_rw = (config && config->max_rewind_s > 0.0 && isfinite(config->max_rewind_s))
                     ? config->max_rewind_s
                     : NET_LAG_COMP_DEFAULT_MAX_REWIND_S;
    if (max_rw > NET_LAG_COMP_HARD_MAX_REWIND_S) max_rw = NET_LAG_COMP_HARD_MAX_REWIND_S;
    if (max_rw < 0.0) max_rw = 0.0;

    NET_LAG_COMP_CONTEXT* ctx = (NET_LAG_COMP_CONTEXT*)nlc_alloc(&alloc, sizeof(NET_LAG_COMP_CONTEXT), 16U);
    if (!ctx) return 0;

    ctx->allocator = alloc;
    ctx->max_entities = max_ent;
    ctx->history_frames = hist;
    ctx->max_rewind_s = max_rw;
    ctx->repl = config ? config->repl : 0;

    u32 map_cap = nlc_next_pow2(max_ent * 2U);
    ctx->map_mask = map_cap - 1U;
    u64 grid_count = (u64)hist * (u64)max_ent;

    ctx->frame_ticks = (u32*)nlc_alloc(&alloc, sizeof(u32) * hist, 8U);
    ctx->frame_timestamps = (f64*)nlc_alloc(&alloc, sizeof(f64) * hist, 8U);
    ctx->slot_ids = (NET_ID*)nlc_alloc(&alloc, sizeof(NET_ID) * max_ent, 8U);
    ctx->live_gen = (u32*)nlc_alloc(&alloc, sizeof(u32) * max_ent, 8U);
    ctx->free_slots = (u32*)nlc_alloc(&alloc, sizeof(u32) * max_ent, 8U);
    ctx->map = (NLC_MAP_ENTRY*)nlc_alloc(&alloc, sizeof(NLC_MAP_ENTRY) * map_cap, 8U);
    ctx->frame_poses = (NET_LAG_POSE*)nlc_alloc(&alloc, sizeof(NET_LAG_POSE) * grid_count, 8U);
    ctx->frame_present_gen = (u32*)nlc_alloc(&alloc, sizeof(u32) * grid_count, 8U);
    ctx->saved_poses = (NET_LAG_POSE*)nlc_alloc(&alloc, sizeof(NET_LAG_POSE) * max_ent, 8U);

    if (!ctx->frame_ticks || !ctx->frame_timestamps || !ctx->slot_ids || !ctx->live_gen ||
        !ctx->free_slots || !ctx->map || !ctx->frame_poses || !ctx->frame_present_gen || !ctx->saved_poses) {
        net_lag_comp_destroy(ctx);
        return 0;
    }

    ctx->free_top = max_ent;
    for (u32 i = 0U; i < max_ent; ++i) {
        ctx->free_slots[i] = (max_ent - 1U) - i;
    }
    return ctx;
}

void net_lag_comp_destroy(NET_LAG_COMP_CONTEXT* ctx) {
    if (!ctx) return;
    ALLOCATOR alloc = ctx->allocator;
    u32 max_ent = ctx->max_entities;
    u32 hist = ctx->history_frames;
    u32 map_cap = ctx->map_mask + 1U;
    u64 grid_count = (u64)hist * (u64)max_ent;

    nlc_free(&alloc, ctx->saved_poses, sizeof(NET_LAG_POSE) * max_ent);
    nlc_free(&alloc, ctx->frame_present_gen, sizeof(u32) * grid_count);
    nlc_free(&alloc, ctx->frame_poses, sizeof(NET_LAG_POSE) * grid_count);
    nlc_free(&alloc, ctx->map, sizeof(NLC_MAP_ENTRY) * map_cap);
    nlc_free(&alloc, ctx->free_slots, sizeof(u32) * max_ent);
    nlc_free(&alloc, ctx->live_gen, sizeof(u32) * max_ent);
    nlc_free(&alloc, ctx->slot_ids, sizeof(NET_ID) * max_ent);
    nlc_free(&alloc, ctx->frame_timestamps, sizeof(f64) * hist);
    nlc_free(&alloc, ctx->frame_ticks, sizeof(u32) * hist);
    nlc_free(&alloc, ctx, sizeof(NET_LAG_COMP_CONTEXT));
}

b8 net_lag_comp_begin_frame(NET_LAG_COMP_CONTEXT* ctx, u32 tick, f64 timestamp_s) {
    if (!ctx || ctx->frame_open || !isfinite(timestamp_s)) return false;
    if (ctx->frame_count > 0U) {
        u32 newest = (ctx->head + ctx->history_frames - 1U) % ctx->history_frames;
        if (timestamp_s < ctx->frame_timestamps[newest]) return false;
    }
    u32 slot = ctx->head;
    ctx->frame_ticks[slot] = tick;
    ctx->frame_timestamps[slot] = timestamp_s;
    memset(&ctx->frame_present_gen[(u64)slot * ctx->max_entities], 0, sizeof(u32) * ctx->max_entities);
    ctx->open_frame_slot = slot;
    ctx->frame_open = true;
    return true;
}

b8 net_lag_comp_record_entity(NET_LAG_COMP_CONTEXT* ctx, const NET_LAG_POSE* pose) {
    if (!ctx || !ctx->frame_open || !pose || !net_id_is_valid(pose->net_id)) return false;
    if (!nlc_vec3_finite(pose->position) || !nlc_quat_finite(pose->rotation) || !nlc_bounds_valid(&pose->bounds)) {
        return false;
    }

    u32 slot = 0U;
    if (!nlc_map_find(ctx, pose->net_id, &slot)) {
        if (ctx->free_top == 0U) return false;
        slot = ctx->free_slots[--ctx->free_top];
        ctx->slot_ids[slot] = pose->net_id;
        ctx->live_gen[slot] = pose->net_id.generation;
        nlc_map_insert(ctx, pose->net_id, slot);
        ctx->tracked_entities++;
        ctx->stats.tracked_entities = ctx->tracked_entities;
    }

    NET_LAG_POSE clean = *pose;
    clean.rotation = nlc_quat_safe_norm(clean.rotation);
    if (clean.bounds.layer_mask == 0U) clean.bounds.layer_mask = 0xFFFFFFFFU;

    u64 idx = (u64)ctx->open_frame_slot * ctx->max_entities + slot;
    ctx->frame_poses[idx] = clean;
    ctx->frame_present_gen[idx] = pose->net_id.generation;
    return true;
}

b8 net_lag_comp_end_frame(NET_LAG_COMP_CONTEXT* ctx) {
    if (!ctx || !ctx->frame_open) return false;
    ctx->head = (ctx->head + 1U) % ctx->history_frames;
    if (ctx->frame_count < ctx->history_frames) ctx->frame_count++;
    ctx->frame_open = false;
    ctx->stats.frames_recorded++;
    ctx->stats.buffered_frames = ctx->frame_count;
    return true;
}

b8 net_lag_comp_record_frame(
    NET_LAG_COMP_CONTEXT* ctx,
    u32 tick,
    f64 timestamp_s,
    const NET_LAG_POSE* poses,
    u32 pose_count) {
    if (!net_lag_comp_begin_frame(ctx, tick, timestamp_s)) return false;
    for (u32 i = 0U; i < pose_count; ++i) {
        net_lag_comp_record_entity(ctx, &poses[i]);
    }
    return net_lag_comp_end_frame(ctx);
}

void net_lag_comp_remove_entity(NET_LAG_COMP_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id)) return;
    u32 slot = 0U;
    if (!nlc_map_find(ctx, net_id, &slot)) return;
    nlc_map_remove(ctx, net_id);
    ctx->live_gen[slot] = 0U;
    ctx->slot_ids[slot] = NET_ID_INVALID;
    if (ctx->free_top < ctx->max_entities) ctx->free_slots[ctx->free_top++] = slot;
    if (ctx->tracked_entities > 0U) ctx->tracked_entities--;
    ctx->stats.tracked_entities = ctx->tracked_entities;
}

f64 net_lag_comp_max_rewind(const NET_LAG_COMP_CONTEXT* ctx) {
    return ctx ? ctx->max_rewind_s : 0.0;
}

f64 net_lag_comp_clamp_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    f64 requested_time_s,
    b8* out_was_clamped) {
    b8 clamped = false;
    f64 max_rw = ctx ? ctx->max_rewind_s : 0.0;
    f64 result = requested_time_s;
    if (!isfinite(result) || !isfinite(now_s)) {
        if (out_was_clamped) *out_was_clamped = true;
        return now_s;
    }
    f64 min_allowed = now_s - max_rw;
    if (result < min_allowed) {
        result = min_allowed;
        clamped = true;
    } else if (result > now_s) {
        result = now_s;
        clamped = true;
    }
    if (out_was_clamped) *out_was_clamped = clamped;
    return result;
}

f64 net_lag_comp_compute_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    const YNET_ENDPOINT* endpoint,
    YNET_PEER_HANDLE client_peer,
    f64 client_interp_delay_s,
    b8* out_was_clamped) {
    f64 srtt = 0.0;
    if (endpoint && ynet_peer_handle_is_valid(client_peer)) {
        YNET_PEER_INFO info = {0};
        if (ynet_peer_info(endpoint, client_peer, &info) && isfinite(info.rtt.srtt_s) && info.rtt.srtt_s > 0.0) {
            srtt = info.rtt.srtt_s;
        }
    }
    f64 interp = (isfinite(client_interp_delay_s) && client_interp_delay_s > 0.0) ? client_interp_delay_s : 0.0;
    f64 rewind = srtt + interp;
    return net_lag_comp_clamp_rewind_time(ctx, now_s, now_s - rewind, out_was_clamped);
}

static b8 nlc_resolve_bracket(
    NET_LAG_COMP_CONTEXT* ctx,
    f64 target_time_s,
    b8 clamp_to_window,
    u32* out_f0,
    u32* out_f1,
    f32* out_alpha,
    f64* out_time,
    b8* out_clamped) {
    if (!ctx || ctx->frame_count == 0U || !isfinite(target_time_s)) return false;
    u32 h = ctx->history_frames;
    u32 oldest = (ctx->head + h - ctx->frame_count) % h;
    u32 newest = (ctx->head + h - 1U) % h;
    f64 t_oldest = ctx->frame_timestamps[oldest];
    f64 t_newest = ctx->frame_timestamps[newest];
    f64 t_min_allowed = t_newest - ctx->max_rewind_s;
    if (t_min_allowed < t_oldest) t_min_allowed = t_oldest;

    f64 t = target_time_s;
    b8 clamped = false;
    if (t < t_min_allowed) {
        if (!clamp_to_window) {
            ctx->stats.queries_out_of_range++;
            return false;
        }
        t = t_min_allowed;
        clamped = true;
    } else if (t > t_newest) {
        if (!clamp_to_window) {
            ctx->stats.queries_out_of_range++;
            return false;
        }
        t = t_newest;
        clamped = true;
    }
    if (clamped) ctx->stats.queries_clamped++;
    if (out_clamped) *out_clamped = clamped;
    if (out_time) *out_time = t;

    if (ctx->frame_count == 1U || t <= t_oldest) {
        *out_f0 = oldest;
        *out_f1 = oldest;
        *out_alpha = 0.0f;
        return true;
    }
    if (t >= t_newest) {
        *out_f0 = newest;
        *out_f1 = newest;
        *out_alpha = 0.0f;
        return true;
    }

    for (u32 i = 0U; i + 1U < ctx->frame_count; ++i) {
        u32 f0 = (oldest + i) % h;
        u32 f1 = (oldest + i + 1U) % h;
        f64 t0 = ctx->frame_timestamps[f0];
        f64 t1 = ctx->frame_timestamps[f1];
        if (t >= t0 && t <= t1) {
            *out_f0 = f0;
            *out_f1 = f1;
            f64 span = t1 - t0;
            *out_alpha = (span > 1e-9) ? (f32)((t - t0) / span) : 0.0f;
            return true;
        }
    }
    *out_f0 = newest;
    *out_f1 = newest;
    *out_alpha = 0.0f;
    return true;
}

static b8 nlc_entity_is_live(const NET_LAG_COMP_CONTEXT* ctx, u32 slot, NET_ID nid) {
    if (ctx->live_gen[slot] != nid.generation || nid.generation == 0U) return false;
    if (ctx->repl && !entity_handle_is_valid(net_repl_resolve(ctx->repl, nid))) return false;
    return true;
}

static b8 nlc_sample_slot(
    const NET_LAG_COMP_CONTEXT* ctx,
    u32 slot,
    u32 gen,
    u32 f0,
    u32 f1,
    f32 alpha,
    NET_LAG_POSE* out_pose) {
    u64 i0 = (u64)f0 * ctx->max_entities + slot;
    u64 i1 = (u64)f1 * ctx->max_entities + slot;
    b8 p0 = (ctx->frame_present_gen[i0] == gen);
    b8 p1 = (ctx->frame_present_gen[i1] == gen);
    if (!p0 && !p1) return false;
    if (!p0) {
        *out_pose = ctx->frame_poses[i1];
        return true;
    }
    if (!p1 || f0 == f1) {
        *out_pose = ctx->frame_poses[i0];
        return true;
    }
    const NET_LAG_POSE* a = &ctx->frame_poses[i0];
    const NET_LAG_POSE* b = &ctx->frame_poses[i1];
    *out_pose = *a;
    out_pose->position = (Vector3){
        a->position.x + (b->position.x - a->position.x) * alpha,
        a->position.y + (b->position.y - a->position.y) * alpha,
        a->position.z + (b->position.z - a->position.z) * alpha,
    };
    out_pose->rotation = nlc_quat_safe_norm(Quaternion_slerp(a->rotation, b->rotation, alpha));
    return true;
}

b8 net_lag_comp_sample_entity(
    NET_LAG_COMP_CONTEXT* ctx,
    NET_ID net_id,
    f64 target_time_s,
    b8 clamp_to_window,
    NET_LAG_POSE* out_pose,
    b8* out_was_clamped) {
    if (!ctx || !out_pose || !net_id_is_valid(net_id)) return false;
    u32 slot = 0U;
    if (!nlc_map_find(ctx, net_id, &slot) || !nlc_entity_is_live(ctx, slot, net_id)) {
        ctx->stats.stale_entities_skipped++;
        return false;
    }
    u32 f0 = 0U, f1 = 0U;
    f32 alpha = 0.0f;
    f64 rw_time = 0.0;
    if (!nlc_resolve_bracket(ctx, target_time_s, clamp_to_window, &f0, &f1, &alpha, &rw_time, out_was_clamped)) {
        return false;
    }
    (void)rw_time;
    return nlc_sample_slot(ctx, slot, net_id.generation, f0, f1, alpha, out_pose);
}

b8 net_lag_comp_raycast(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 origin,
    Vector3 direction,
    f32 max_distance,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hit) {
    if (out_hit) *out_hit = (NET_LAG_HIT){0};
    if (!ctx || !params || !nlc_vec3_finite(origin) || !nlc_vec3_finite(direction) ||
        !isfinite(max_distance) || max_distance < 0.0f) {
        return false;
    }
    f32 dlen_sq = nlc_vlen_sq(direction);
    if (dlen_sq < 1e-12f) return false;
    Vector3 dir = nlc_vscale(direction, 1.0f / sqrtf(dlen_sq));

    ctx->stats.queries_total++;
    u32 f0 = 0U, f1 = 0U;
    f32 alpha = 0.0f;
    f64 rw_time = 0.0;
    b8 clamped = false;
    if (!nlc_resolve_bracket(ctx, params->target_time_s, params->clamp_to_window, &f0, &f1, &alpha, &rw_time, &clamped)) {
        return false;
    }

    u32 mask = params->layer_mask ? params->layer_mask : 0xFFFFFFFFU;
    b8 found = false;
    f32 best_t = max_distance + 1.0f;
    NET_LAG_HIT best = {0};

    for (u32 slot = 0U; slot < ctx->max_entities; ++slot) {
        u32 gen = ctx->live_gen[slot];
        if (gen == 0U) continue;
        NET_ID nid = ctx->slot_ids[slot];
        if (net_id_is_valid(params->ignore_net_id) && net_id_equals(nid, params->ignore_net_id)) continue;
        if (!nlc_entity_is_live(ctx, slot, nid)) {
            ctx->stats.stale_entities_skipped++;
            continue;
        }
        NET_LAG_POSE pose;
        if (!nlc_sample_slot(ctx, slot, gen, f0, f1, alpha, &pose)) continue;
        if ((pose.bounds.layer_mask & mask) == 0U) continue;

        f32 t = 0.0f;
        Vector3 n = {0};
        b8 hit = false;
        Vector3 wc = nlc_vadd(pose.position, nlc_quat_rotate(pose.rotation, pose.bounds.local_offset));
        if (pose.bounds.type == NET_LAG_SHAPE_SPHERE) {
            hit = nlc_ray_sphere(origin, dir, max_distance, wc, pose.bounds.radius, &t, &n);
        } else if (pose.bounds.type == NET_LAG_SHAPE_AABB) {
            hit = nlc_ray_aabb(origin, dir, max_distance,
                               nlc_vsub(wc, pose.bounds.half_extents),
                               nlc_vadd(wc, pose.bounds.half_extents), &t, &n);
        } else if (pose.bounds.type == NET_LAG_SHAPE_CAPSULE) {
            hit = nlc_ray_capsule(origin, dir, max_distance, &pose, &t, &n);
        }

        if (hit && t < best_t) {
            found = true;
            best_t = t;
            best.hit = true;
            best.net_id = nid;
            best.distance = t;
            best.hit_point = nlc_vadd(origin, nlc_vscale(dir, t));
            best.hit_normal = n;
            best.rewound_time_s = rw_time;
            best.was_clamped = clamped;
        }
    }

    if (found) {
        ctx->stats.queries_hit++;
        if (out_hit) *out_hit = best;
    }
    return found;
}

typedef enum NLC_OVERLAP_KIND {
    NLC_OV_SPHERE = 0,
    NLC_OV_CAPSULE = 1,
    NLC_OV_AABB = 2,
} NLC_OVERLAP_KIND;

static u32 nlc_overlap_common(
    NET_LAG_COMP_CONTEXT* ctx,
    NLC_OVERLAP_KIND kind,
    Vector3 v0,
    Vector3 v1,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    if (!ctx || !params) return 0U;
    ctx->stats.queries_total++;
    u32 f0 = 0U, f1 = 0U;
    f32 alpha = 0.0f;
    f64 rw_time = 0.0;
    b8 clamped = false;
    if (!nlc_resolve_bracket(ctx, params->target_time_s, params->clamp_to_window, &f0, &f1, &alpha, &rw_time, &clamped)) {
        return 0U;
    }

    u32 mask = params->layer_mask ? params->layer_mask : 0xFFFFFFFFU;
    u32 hits = 0U;
    for (u32 slot = 0U; slot < ctx->max_entities; ++slot) {
        u32 gen = ctx->live_gen[slot];
        if (gen == 0U) continue;
        NET_ID nid = ctx->slot_ids[slot];
        if (net_id_is_valid(params->ignore_net_id) && net_id_equals(nid, params->ignore_net_id)) continue;
        if (!nlc_entity_is_live(ctx, slot, nid)) {
            ctx->stats.stale_entities_skipped++;
            continue;
        }
        NET_LAG_POSE pose;
        if (!nlc_sample_slot(ctx, slot, gen, f0, f1, alpha, &pose)) continue;
        if ((pose.bounds.layer_mask & mask) == 0U) continue;

        f32 dist = 0.0f;
        Vector3 pt = {0}, n = {0};
        b8 hit = false;
        if (kind == NLC_OV_SPHERE) {
            hit = nlc_overlap_pose_sphere(&pose, v0, radius, &dist, &pt, &n);
        } else if (kind == NLC_OV_CAPSULE) {
            hit = nlc_overlap_pose_capsule(&pose, v0, v1, radius, &dist, &pt, &n);
        } else {
            hit = nlc_overlap_pose_aabb(&pose, v0, v1, &dist, &pt, &n);
        }
        if (hit) {
            if (out_hits && hits < max_hits) {
                out_hits[hits] = (NET_LAG_HIT){
                    .hit = true,
                    .net_id = nid,
                    .distance = dist,
                    .hit_point = pt,
                    .hit_normal = n,
                    .rewound_time_s = rw_time,
                    .was_clamped = clamped,
                };
            }
            hits++;
        }
    }
    if (hits > 0U) ctx->stats.queries_hit++;
    return hits;
}

u32 net_lag_comp_overlap_sphere(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    if (!nlc_vec3_finite(center) || !isfinite(radius) || radius < 0.0f) return 0U;
    return nlc_overlap_common(ctx, NLC_OV_SPHERE, center, (Vector3){0}, radius, params, out_hits, max_hits);
}

u32 net_lag_comp_overlap_capsule(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 seg_a,
    Vector3 seg_b,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    if (!nlc_vec3_finite(seg_a) || !nlc_vec3_finite(seg_b) || !isfinite(radius) || radius < 0.0f) return 0U;
    return nlc_overlap_common(ctx, NLC_OV_CAPSULE, seg_a, seg_b, radius, params, out_hits, max_hits);
}

u32 net_lag_comp_overlap_aabb(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    Vector3 half_extents,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits) {
    if (!nlc_vec3_finite(center) || !nlc_vec3_finite(half_extents) ||
        half_extents.x < 0.0f || half_extents.y < 0.0f || half_extents.z < 0.0f) {
        return 0U;
    }
    return nlc_overlap_common(ctx, NLC_OV_AABB, center, half_extents, 0.0f, params, out_hits, max_hits);
}

b8 net_lag_comp_rewind_begin(
    NET_LAG_COMP_CONTEXT* ctx,
    YWORLD* world,
    const NET_REPL_CONTEXT* repl,
    f64 target_time_s,
    b8 clamp_to_window,
    PFN_NET_LAG_CAPTURE_POSE capture_fn,
    PFN_NET_LAG_APPLY_POSE apply_fn,
    void* user_data,
    NET_LAG_REWIND_SCOPE* out_scope) {
    if (out_scope) *out_scope = (NET_LAG_REWIND_SCOPE){0};
    if (!ctx || !world || !repl || !capture_fn || !apply_fn || !out_scope || ctx->scope_active) {
        return false;
    }
    u32 f0 = 0U, f1 = 0U;
    f32 alpha = 0.0f;
    f64 rw_time = 0.0;
    b8 clamped = false;
    if (!nlc_resolve_bracket(ctx, target_time_s, clamp_to_window, &f0, &f1, &alpha, &rw_time, &clamped)) {
        return false;
    }

    u32 saved = 0U;
    for (u32 slot = 0U; slot < ctx->max_entities; ++slot) {
        u32 gen = ctx->live_gen[slot];
        if (gen == 0U) continue;
        NET_ID nid = ctx->slot_ids[slot];
        ENTITY_HANDLE eh = net_repl_resolve(repl, nid);
        if (!entity_handle_is_valid(eh)) continue;
        if (ctx->repl && !entity_handle_is_valid(net_repl_resolve(ctx->repl, nid))) continue;

        NET_LAG_POSE hist_pose;
        if (!nlc_sample_slot(ctx, slot, gen, f0, f1, alpha, &hist_pose)) continue;

        NET_LAG_POSE cur_pose = {0};
        if (!capture_fn(world, nid, eh, &cur_pose, user_data)) continue;
        cur_pose.net_id = nid;
        ctx->saved_poses[saved++] = cur_pose;
        apply_fn(world, nid, eh, &hist_pose, user_data);
    }

    ctx->scope_active = true;
    ctx->stats.scoped_rewinds++;
    *out_scope = (NET_LAG_REWIND_SCOPE){
        .ctx = ctx,
        .world = world,
        .repl = repl,
        .apply_fn = apply_fn,
        .user_data = user_data,
        .saved_count = saved,
        .rewound_time_s = rw_time,
        .was_clamped = clamped,
        .active = true,
    };
    return true;
}

void net_lag_comp_rewind_end(NET_LAG_REWIND_SCOPE* scope) {
    if (!scope || !scope->active || !scope->ctx) return;
    NET_LAG_COMP_CONTEXT* ctx = scope->ctx;
    for (u32 i = 0U; i < scope->saved_count; ++i) {
        const NET_LAG_POSE* pose = &ctx->saved_poses[i];
        ENTITY_HANDLE eh = net_repl_resolve(scope->repl, pose->net_id);
        if (entity_handle_is_valid(eh)) {
            scope->apply_fn(scope->world, pose->net_id, eh, pose, scope->user_data);
        }
    }
    ctx->scope_active = false;
    scope->active = false;
    scope->saved_count = 0U;
}

void net_lag_comp_stats(const NET_LAG_COMP_CONTEXT* ctx, NET_LAG_COMP_STATS* out_stats) {
    if (!out_stats) return;
    if (!ctx) {
        *out_stats = (NET_LAG_COMP_STATS){0};
        return;
    }
    *out_stats = ctx->stats;
}

#endif  // !YNET_DISABLED
