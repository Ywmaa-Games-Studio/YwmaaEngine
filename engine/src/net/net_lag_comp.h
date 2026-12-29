#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "memory/allocator.h"
#include "net/net_replication.h"
#include "net/ynet.h"
#include "scene/yworld.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_LAG_COMP_DEFAULT_MAX_REWIND_S 0.250
#define NET_LAG_COMP_HARD_MAX_REWIND_S 0.500

typedef enum NET_LAG_SHAPE_TYPE {
    NET_LAG_SHAPE_SPHERE = 0,
    NET_LAG_SHAPE_AABB = 1,
    NET_LAG_SHAPE_CAPSULE = 2,
} NET_LAG_SHAPE_TYPE;

typedef struct NET_LAG_BOUNDS {
    NET_LAG_SHAPE_TYPE type;
    Vector3 local_offset;
    Vector3 half_extents;  // AABB
    f32 radius;            // Sphere, Capsule
    f32 half_height;       // Capsule half-length of central segment along local Y axis
    u32 layer_mask;        // 0 => 0xFFFFFFFFU
} NET_LAG_BOUNDS;

typedef struct NET_LAG_POSE {
    NET_ID net_id;
    Vector3 position;
    Quaternion rotation;
    NET_LAG_BOUNDS bounds;
} NET_LAG_POSE;

typedef struct NET_LAG_COMP_CONFIG {
    u32 max_entities;               // 0 => 256
    u32 history_frames;             // 0 => 64 (clamped [2, 512])
    f64 max_rewind_s;               // 0 => 0.250s (strictly clamped to [0, 0.500s])
    const NET_REPL_CONTEXT* repl;   // Optional: additionally verify live NET_ID resolution
    ALLOCATOR allocator;            // Zero-init => engine heap with MEMORY_TAG_NET
} NET_LAG_COMP_CONFIG;

typedef struct NET_LAG_QUERY_PARAMS {
    f64 target_time_s;
    NET_ID ignore_net_id;           // NET_ID_INVALID => ignore none
    u32 layer_mask;                 // 0 => 0xFFFFFFFFU
    b8 clamp_to_window;             // true => clamp to [max(oldest, latest-max_rewind), latest]; false => reject out-of-range
} NET_LAG_QUERY_PARAMS;

typedef struct NET_LAG_HIT {
    b8 hit;
    NET_ID net_id;
    f32 distance;
    Vector3 hit_point;
    Vector3 hit_normal;
    f64 rewound_time_s;
    b8 was_clamped;
} NET_LAG_HIT;

typedef b8 (*PFN_NET_LAG_CAPTURE_POSE)(
    const YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    NET_LAG_POSE* out_pose,
    void* user_data);

typedef void (*PFN_NET_LAG_APPLY_POSE)(
    YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    const NET_LAG_POSE* pose,
    void* user_data);

typedef struct NET_LAG_COMP_CONTEXT NET_LAG_COMP_CONTEXT;

typedef struct NET_LAG_REWIND_SCOPE {
    NET_LAG_COMP_CONTEXT* ctx;
    YWORLD* world;
    const NET_REPL_CONTEXT* repl;
    PFN_NET_LAG_APPLY_POSE apply_fn;
    void* user_data;
    u32 saved_count;
    f64 rewound_time_s;
    b8 was_clamped;
    b8 active;
} NET_LAG_REWIND_SCOPE;

typedef struct NET_LAG_COMP_STATS {
    u64 frames_recorded;
    u64 queries_total;
    u64 queries_hit;
    u64 queries_clamped;
    u64 queries_out_of_range;
    u64 stale_entities_skipped;
    u64 scoped_rewinds;
    u32 buffered_frames;
    u32 tracked_entities;
} NET_LAG_COMP_STATS;

/** @brief Returns false when compiled with YNET_DISABLED / YPLATFORM_NONE. */
YAPI b8 net_lag_comp_is_available(void);

/** @brief Creates a zero-global, fixed-memory server lag compensation ring buffer. */
YAPI NET_LAG_COMP_CONTEXT* net_lag_comp_create(const NET_LAG_COMP_CONFIG* config);

/** @brief Destroys a lag compensation context and frees all pre-allocated buffers. */
YAPI void net_lag_comp_destroy(NET_LAG_COMP_CONTEXT* ctx);

/** @brief Opens a new history frame for recording authoritative entity poses. */
YAPI b8 net_lag_comp_begin_frame(NET_LAG_COMP_CONTEXT* ctx, u32 tick, f64 timestamp_s);

/** @brief Records one authoritative entity pose/bounds into the currently open frame. */
YAPI b8 net_lag_comp_record_entity(NET_LAG_COMP_CONTEXT* ctx, const NET_LAG_POSE* pose);

/** @brief Commits the currently open frame into the ring buffer. */
YAPI b8 net_lag_comp_end_frame(NET_LAG_COMP_CONTEXT* ctx);

/** @brief Convenience wrapper: begins frame, records poses[0..pose_count-1], and ends frame. */
YAPI b8 net_lag_comp_record_frame(
    NET_LAG_COMP_CONTEXT* ctx,
    u32 tick,
    f64 timestamp_s,
    const NET_LAG_POSE* poses,
    u32 pose_count);

/** @brief Marks net_id destroyed/stale so future rewind queries immediately exclude it. */
YAPI void net_lag_comp_remove_entity(NET_LAG_COMP_CONTEXT* ctx, NET_ID net_id);

YAPI f64 net_lag_comp_max_rewind(const NET_LAG_COMP_CONTEXT* ctx);

/** @brief Computes clamped rewind timestamp from ynet peer SRTT + client interpolation delay. */
YAPI f64 net_lag_comp_compute_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    const YNET_ENDPOINT* endpoint,
    YNET_PEER_HANDLE client_peer,
    f64 client_interp_delay_s,
    b8* out_was_clamped);

/** @brief Clamps requested_time_s to [now_s - max_rewind_s, now_s]. */
YAPI f64 net_lag_comp_clamp_rewind_time(
    const NET_LAG_COMP_CONTEXT* ctx,
    f64 now_s,
    f64 requested_time_s,
    b8* out_was_clamped);

/** @brief Interpolates a single live entity's historical pose at target_time_s. */
YAPI b8 net_lag_comp_sample_entity(
    NET_LAG_COMP_CONTEXT* ctx,
    NET_ID net_id,
    f64 target_time_s,
    b8 clamp_to_window,
    NET_LAG_POSE* out_pose,
    b8* out_was_clamped);

/** @brief Performs a lag-compensated raycast against historical entity bounds. */
YAPI b8 net_lag_comp_raycast(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 origin,
    Vector3 direction,
    f32 max_distance,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hit);

/** @brief Performs a lag-compensated sphere overlap query. Returns number of hits written. */
YAPI u32 net_lag_comp_overlap_sphere(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits);

/** @brief Performs a lag-compensated capsule overlap query. Returns number of hits written. */
YAPI u32 net_lag_comp_overlap_capsule(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 seg_a,
    Vector3 seg_b,
    f32 radius,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits);

/** @brief Performs a lag-compensated AABB overlap query. Returns number of hits written. */
YAPI u32 net_lag_comp_overlap_aabb(
    NET_LAG_COMP_CONTEXT* ctx,
    Vector3 center,
    Vector3 half_extents,
    const NET_LAG_QUERY_PARAMS* params,
    NET_LAG_HIT* out_hits,
    u32 max_hits);

/** @brief Temporarily rewinds live YWORLD entities to target_time_s (zero heap allocations). Must pair with net_lag_comp_rewind_end. */
YAPI b8 net_lag_comp_rewind_begin(
    NET_LAG_COMP_CONTEXT* ctx,
    YWORLD* world,
    const NET_REPL_CONTEXT* repl,
    f64 target_time_s,
    b8 clamp_to_window,
    PFN_NET_LAG_CAPTURE_POSE capture_fn,
    PFN_NET_LAG_APPLY_POSE apply_fn,
    void* user_data,
    NET_LAG_REWIND_SCOPE* out_scope);

/** @brief Restores all live YWORLD entities modified by net_lag_comp_rewind_begin bit-identically. */
YAPI void net_lag_comp_rewind_end(NET_LAG_REWIND_SCOPE* scope);

/** @brief Copies aggregate lag compensation statistics. */
YAPI void net_lag_comp_stats(const NET_LAG_COMP_CONTEXT* ctx, NET_LAG_COMP_STATS* out_stats);
