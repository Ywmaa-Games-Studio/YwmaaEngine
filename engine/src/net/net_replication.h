#pragma once

#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "memory/allocator.h"
#include "net/ybitstream.h"
#include "net/ynet.h"
#include "scene/yworld.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_REPL_MAX_COMPONENTS 64U
#define NET_REPL_MAX_FIELDS_PER_COMP 64U

// Wire message tag namespace (first byte of every ynet message).
#define NET_REPL_MSG_SCHEMA 0x10U
#define NET_REPL_MSG_SPAWN 0x11U
#define NET_REPL_MSG_DESPAWN 0x12U
#define NET_REPL_MSG_SNAPSHOT 0x13U
#define NET_REPL_MSG_SNAPSHOT_ACK 0x14U

/** @brief Generational network entity ID unique within one NET_REPL_CONTEXT / YWORLD. */
typedef struct NET_ID {
    u32 index;
    u32 generation;  // 0 => invalid
} NET_ID;

#define NET_ID_INVALID ((NET_ID){0, 0})

static inline b8 net_id_is_valid(NET_ID id) {
    return id.generation != 0;
}

static inline b8 net_id_equals(NET_ID a, NET_ID b) {
    return a.index == b.index && a.generation == b.generation;
}

static inline u64 net_id_to_u64(NET_ID id) {
    return ((u64)id.generation << 32) | (u64)id.index;
}

static inline NET_ID net_id_from_u64(u64 v) {
    return (NET_ID){(u32)(v & 0xFFFFFFFFULL), (u32)(v >> 32)};
}

typedef enum NET_QUANT_MODE {
    NET_QUANT_NONE = 0,
    NET_QUANT_FLOAT = 1,               // Bounded f32 via ybitstream_write_float_quantized
    NET_QUANT_VEC3 = 2,                // Bounded Vector3 via ybitstream_write_vec3_quantized
    NET_QUANT_QUAT_SMALLEST_THREE = 3, // Quaternion via ybitstream_write_quat_smallest_three
    NET_QUANT_UNIT_VEC3_OCT = 4,       // Unit Vector3 via ybitstream_write_unit_vec3_oct
} NET_QUANT_MODE;

typedef struct NET_PROP_QUANT {
    NET_QUANT_MODE mode;
    Vector3 min_v;  // min_v.x is used for NET_QUANT_FLOAT
    Vector3 max_v;  // max_v.x is used for NET_QUANT_FLOAT
    u32 bits;       // Bits per component/axis
} NET_PROP_QUANT;

/** @brief Called on a client when a server SPAWN message arrives. May return ENTITY_HANDLE_INVALID to fall back to default spawning. */
typedef ENTITY_HANDLE (*PFN_NET_REPL_RECIPE_SPAWN)(
    YWORLD* world,
    NET_ID net_id,
    ASSET_ID recipe_id,
    b8 is_locally_owned,
    void* user_data);

/** @brief Called on a client when a server DESPAWN message arrives (before slot invalidation). */
typedef void (*PFN_NET_REPL_RECIPE_DESPAWN)(
    YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    ASSET_ID recipe_id,
    void* user_data);

typedef struct NET_REPL_CONFIG {
    YWORLD* world;                 // Required; non-owning.
    YNET_ENDPOINT* endpoint;       // Required; non-owning.
    b8 is_server;
    /** @brief If both reliable_channel and snapshot_channel are 0, defaults to reliable=2, snapshot=1. */
    u8 reliable_channel;
    u8 snapshot_channel;
    u32 max_entities;              // 0 => default 256
    u32 max_clients;               // 0 => default 16 (server only; ignored on client)
    u32 snapshot_history_len;      // 0 => default 32 (server shared snapshot ring)
    u32 pending_snapshot_history;  // 0 => default 32 (per-client unacked snapshot tracking)
    u32 max_entities_per_snapshot; // 0 => default 64 (per-packet entity cap)
    u32 max_entity_state_bytes;    // 0 => default 512 (sum of aligned registered comp sizes)
    u32 max_snapshot_bytes;        // 0 => min(ynet_max_single_payload(ep), 1100U)
    u32 max_reliable_msg_bytes;    // 0 => 4096U
    u8 default_quat_bits;          // 0 => 10 bits/component (32 bits total)
    b8 exact_quaternions;          // true => lossless 4xf32 quats unless overridden per field
    PFN_NET_REPL_RECIPE_SPAWN on_recipe_spawn;
    PFN_NET_REPL_RECIPE_DESPAWN on_recipe_despawn;
    void* user_data;
    ALLOCATOR allocator;           // Zero-init => engine heap with MEMORY_TAG_NET
} NET_REPL_CONFIG;

typedef struct NET_REPL_STATS {
    u64 snapshots_sent;
    u64 snapshots_received;
    u64 snapshot_bytes_sent;
    u64 snapshot_bytes_received;
    u64 spawns_sent;
    u64 spawns_received;
    u64 despawns_sent;
    u64 despawns_received;
    u64 acks_sent;
    u64 acks_received;
    u64 entity_deltas_sent;
    u64 entity_deltas_applied;
    u64 stale_updates_rejected;
    u64 malformed_packets_rejected;
    u64 budget_deferred_entities;
    u32 active_entities;
    u32 connected_clients;
    u32 current_tick;
} NET_REPL_STATS;

typedef struct NET_REPL_CONTEXT NET_REPL_CONTEXT;
struct NET_INTEREST_CONTEXT;

/** @brief Returns false when compiled with YNET_DISABLED / YPLATFORM_NONE. */
YAPI b8 net_repl_is_available(void);

/** @brief Creates a zero-global replication context attached to one YWORLD and YNET_ENDPOINT. */
YAPI NET_REPL_CONTEXT* net_repl_create(const NET_REPL_CONFIG* config);

/** @brief Destroys a replication context and frees all pre-allocated pools. */
YAPI void net_repl_destroy(NET_REPL_CONTEXT* ctx);

/** @brief Registers a YWORLD component whose YSTRUCT_DESC contains at least one YPROP_NETWORK property. */
YAPI b8 net_repl_register_component(NET_REPL_CONTEXT* ctx, COMPONENT_ID comp_id);

/** @brief Registers all components in ctx->world that have at least one YPROP_NETWORK property. Returns count registered. */
YAPI u32 net_repl_register_all_components(NET_REPL_CONTEXT* ctx);

/** @brief Overrides quantization settings for a single YPROP_NETWORK field on a registered component. */
YAPI b8 net_repl_set_field_quantization(
    NET_REPL_CONTEXT* ctx,
    COMPONENT_ID comp_id,
    const char* property_name,
    const NET_PROP_QUANT* quant);

// ---- Server entity management ----

/** @brief Registers an existing server entity for replication with an ASSET_ID recipe and optional owner peer. */
YAPI NET_ID net_repl_spawn(NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity, ASSET_ID recipe_id, YNET_PEER_HANDLE owner_peer);

/** @brief Marks a replicated entity as despawned (queued for reliable DESPAWN to clients; bumps slot generation on reuse). */
YAPI b8 net_repl_despawn(NET_REPL_CONTEXT* ctx, NET_ID net_id);

/** @brief Updates the owning peer of a replicated entity on the server. */
YAPI b8 net_repl_set_owner(NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE owner_peer);

// ---- Bidirectional lookup & queries ----

/** @brief Resolves a generational NET_ID to a live ENTITY_HANDLE in ctx->world, or ENTITY_HANDLE_INVALID if stale/unknown. */
YAPI ENTITY_HANDLE net_repl_resolve(const NET_REPL_CONTEXT* ctx, NET_ID net_id);

/** @brief Looks up the active NET_ID for a local ENTITY_HANDLE, or NET_ID_INVALID if not replicated. */
YAPI NET_ID net_repl_find_net_id(const NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity);

/** @brief Returns the owning peer handle for a live NET_ID (YNET_PEER_HANDLE_INVALID if server-owned or invalid). */
YAPI YNET_PEER_HANDLE net_repl_get_owner(const NET_REPL_CONTEXT* ctx, NET_ID net_id);

/** @brief Returns true if net_id is live and owned by peer. */
YAPI b8 net_repl_is_owned_by(const NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE peer);

/** @brief Returns the ASSET_ID recipe associated with a live NET_ID, or ASSET_ID_NONE if invalid. */
YAPI ASSET_ID net_repl_get_recipe(const NET_REPL_CONTEXT* ctx, NET_ID net_id);

YAPI b8 net_repl_is_server(const NET_REPL_CONTEXT* ctx);
YAPI YWORLD* net_repl_world(const NET_REPL_CONTEXT* ctx);
YAPI YNET_ENDPOINT* net_repl_endpoint(const NET_REPL_CONTEXT* ctx);
YAPI u32 net_repl_connected_clients(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE* out_peers, u32 max_peers);
YAPI b8 net_repl_client_slot(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, u32* out_slot);
YAPI u32 net_repl_max_clients(const NET_REPL_CONTEXT* ctx);
YAPI u32 net_repl_max_entities(const NET_REPL_CONTEXT* ctx);
YAPI NET_ID net_repl_slot_net_id(const NET_REPL_CONTEXT* ctx, u32 slot_index);
YAPI u32 net_repl_current_tick(const NET_REPL_CONTEXT* ctx);
YAPI u32 net_repl_slot_last_dirty_tick(const NET_REPL_CONTEXT* ctx, u32 slot_index);

/** @brief Attaches (or detaches when NULL) a per-world interest management context on a server replicator. */
YAPI void net_repl_set_interest(NET_REPL_CONTEXT* ctx, struct NET_INTEREST_CONTEXT* interest);

/** @brief Returns the currently attached interest management context, or NULL if none. */
YAPI struct NET_INTEREST_CONTEXT* net_repl_get_interest(const NET_REPL_CONTEXT* ctx);

// ---- Connection events, message dispatch & ticking ----

YAPI b8 net_repl_on_peer_connected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, f64 now_s);
YAPI void net_repl_on_peer_disconnected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer);

/** @brief Handles replication wire messages (tags 0x10..0x14). Returns false for unrelated tags. */
YAPI b8 net_repl_handle_message(
    NET_REPL_CONTEXT* ctx,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s);

/** @brief Advances server tick, captures canonical snapshots, sends SCHEMA/SPAWN/DESPAWN, and emits budgeted delta snapshots. */
YAPI void net_repl_server_tick(NET_REPL_CONTEXT* ctx, f64 now_s);

/** @brief Advances client-side replication housekeeping. */
YAPI void net_repl_client_tick(NET_REPL_CONTEXT* ctx, f64 now_s);

/** @brief Copies aggregate replication statistics. */
YAPI void net_repl_stats(const NET_REPL_CONTEXT* ctx, NET_REPL_STATS* out_stats);

// ---- Shared yreflect <-> ybitstream codec (reused by net_rpc) ----

YAPI b8 net_reflect_write_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    const void* value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map);

YAPI b8 net_reflect_read_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    void* out_value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map);

YAPI b8 net_reflect_write_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    const void* data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map);

YAPI b8 net_reflect_read_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    void* out_data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map);
