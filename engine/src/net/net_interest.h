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

typedef enum NET_INTEREST_POLICY {
    NET_INTEREST_POLICY_SPATIAL = 0,
    NET_INTEREST_POLICY_ALWAYS = 1,
    NET_INTEREST_POLICY_OWNER_ONLY = 2,
    NET_INTEREST_POLICY_NEVER = 3,
} NET_INTEREST_POLICY;

typedef enum NET_INTEREST_DECISION {
    NET_INTEREST_DEFER = 0,
    NET_INTEREST_FORCE_RELEVANT = 1,
    NET_INTEREST_FORCE_IRRELEVANT = 2,
} NET_INTEREST_DECISION;

typedef struct NET_INTEREST_CONTEXT NET_INTEREST_CONTEXT;

/** @brief Optional callback to pull entity positions each evaluation. Return false if entity has no spatial position. */
typedef b8 (*PFN_NET_INTEREST_GET_POSITION)(
    const YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    Vector3* out_pos,
    void* user_data);

/** @brief Optional custom relevance & priority filter callback. */
typedef NET_INTEREST_DECISION (*PFN_NET_INTEREST_FILTER)(
    const NET_INTEREST_CONTEXT* ctx,
    YNET_PEER_HANDLE client_peer,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    f32* io_priority_mult,
    void* user_data);

typedef struct NET_INTEREST_CONFIG {
    NET_REPL_CONTEXT* repl;          // Required; non-owning; must be server context.
    f32 default_enter_radius;        // 0 => 50.0f
    f32 default_exit_radius;         // 0 => enter_radius * 1.2f (clamped >= enter_radius)
    f32 cell_size;                   // 0 => default_enter_radius
    f32 near_radius;                 // 0 => default_enter_radius * 0.25f
    f32 min_distance_priority;       // 0 => 0.15f
    f32 moving_priority_boost;       // 0 => 2.0f
    f32 moving_speed_threshold;      // 0 => 0.05f units/tick
    f32 owner_priority_boost;        // 0 => 2.0f
    f32 priority_send_threshold;     // 0 => 1.0f
    b8 use_2d_xz;                    // false => 3D distance; true => XZ plane distance
    b8 allow_owner_cull;             // false => owned entities stay relevant unless NEVER or custom-culled
    PFN_NET_INTEREST_GET_POSITION get_position;
    PFN_NET_INTEREST_FILTER custom_filter;
    void* user_data;
    ALLOCATOR allocator;             // Zero-init => engine heap with MEMORY_TAG_NET
} NET_INTEREST_CONFIG;

typedef struct NET_INTEREST_ENTITY_OVERRIDE {
    NET_INTEREST_POLICY policy;
    f32 enter_radius;                // 0 => default
    f32 exit_radius;                 // 0 => default (clamped >= enter_radius)
    f32 base_priority;               // 0 => 1.0f
} NET_INTEREST_ENTITY_OVERRIDE;

typedef struct NET_INTEREST_STATS {
    u64 evaluations;
    u64 visibility_entries;
    u64 visibility_exits;
    u64 grid_insertions;
    u64 custom_filter_calls;
    u64 frequency_throttled_skips;
    u32 visible_pair_count;
} NET_INTEREST_STATS;

/** @brief Returns false when compiled with YNET_DISABLED / YPLATFORM_NONE. */
YAPI b8 net_interest_is_available(void);

/** @brief Creates a zero-global, pre-allocated per-world interest management context. */
YAPI NET_INTEREST_CONTEXT* net_interest_create(const NET_INTEREST_CONFIG* config);

/** @brief Destroys an interest context and frees all pre-allocated buffers. */
YAPI void net_interest_destroy(NET_INTEREST_CONTEXT* ctx);

/** @brief Sets/updates a client's observer position and optional radius scale (<= 0 => 1.0f). */
YAPI b8 net_interest_set_client_observer(
    NET_INTEREST_CONTEXT* ctx,
    YNET_PEER_HANDLE client_peer,
    Vector3 position,
    f32 radius_scale);

/** @brief Clears a client's observer position. */
YAPI void net_interest_clear_client_observer(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer);

/** @brief Manually sets a replicated entity's spatial position (used when get_position is NULL or to override). */
YAPI b8 net_interest_set_entity_position(NET_INTEREST_CONTEXT* ctx, NET_ID net_id, Vector3 position);

/** @brief Sets per-entity relevance policy, radius, and base priority override. */
YAPI b8 net_interest_set_entity_override(
    NET_INTEREST_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTEREST_ENTITY_OVERRIDE* ov);

/** @brief Clears any override for net_id back to defaults. */
YAPI void net_interest_clear_entity_override(NET_INTEREST_CONTEXT* ctx, NET_ID net_id);

/** @brief Rebuilds spatial grid, evaluates visibility with hysteresis, and accumulates priorities. */
YAPI void net_interest_evaluate(NET_INTEREST_CONTEXT* ctx, f64 now_s);

/** @brief Returns true if net_id is currently relevant/visible to client_peer. */
YAPI b8 net_interest_is_visible(const NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer, NET_ID net_id);

/** @brief Slot-indexed visibility check used on the hot replication path. */
YAPI b8 net_interest_is_visible_slot(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot);

/** @brief Slot-indexed accumulated priority for (client_slot, entity_slot). */
YAPI f32 net_interest_get_priority(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot);

/** @brief Returns the configured priority send threshold. */
YAPI f32 net_interest_send_threshold(const NET_INTEREST_CONTEXT* ctx);

/** @brief Resets accumulated priority after an entity delta is successfully sent to a client. */
YAPI void net_interest_on_entity_sent(NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot);

/** @brief Records a dirty-and-visible entity skipped this tick due to priority below threshold. */
YAPI void net_interest_note_throttled(NET_INTEREST_CONTEXT* ctx);

/** @brief Clears observer and visibility state for a disconnecting client peer. */
YAPI void net_interest_on_peer_disconnected(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer);

/** @brief Queries active spatial entities within radius of center using the spatial grid. Returns count written. */
YAPI u32 net_interest_query_radius(
    const NET_INTEREST_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    NET_ID* out_ids,
    u32 max_ids);

/** @brief Copies aggregate interest management statistics. */
YAPI void net_interest_stats(const NET_INTEREST_CONTEXT* ctx, NET_INTEREST_STATS* out_stats);
