#pragma once

#include "core/yreflect.h"
#include "defines.h"
#include "memory/allocator.h"
#include "net/net_replication.h"
#include "net/ynet.h"
#include "scene/yworld.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_RPC_MSG_CALL 0x20U

typedef enum NET_RPC_RELIABILITY {
    NET_RPC_RELIABLE_ORDERED = 0,
    NET_RPC_RELIABLE_UNORDERED = 1,
    NET_RPC_UNRELIABLE = 2,
} NET_RPC_RELIABILITY;

typedef enum NET_RPC_DIRECTION {
    NET_RPC_DIR_SERVER_TO_CLIENT = 0,
    NET_RPC_DIR_CLIENT_TO_SERVER = 1,
    NET_RPC_DIR_BOTH = 2,
} NET_RPC_DIRECTION;

typedef enum NET_RPC_AUTH {
    NET_RPC_AUTH_OWNER_ONLY = 0,    // Default: secure by default on C2S RPCs
    NET_RPC_AUTH_ANY_CONNECTED = 1,
} NET_RPC_AUTH;

typedef enum NET_RPC_RESULT {
    NET_RPC_OK = 0,
    NET_RPC_ERR_INVALID = -1,
    NET_RPC_ERR_UNSUPPORTED = -2,
    NET_RPC_ERR_UNKNOWN_RPC = -3,
    NET_RPC_ERR_WRONG_DIRECTION = -4,
    NET_RPC_ERR_STALE_NET_ID = -5,
    NET_RPC_ERR_TOO_LARGE = -6,
    NET_RPC_ERR_ENCODE = -7,
    NET_RPC_ERR_SEND = -8,
} NET_RPC_RESULT;

struct NET_RPC_CONTEXT;

typedef void (*PFN_NET_RPC_HANDLER)(
    struct NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    NET_ID target_net_id,
    ENTITY_HANDLE target_entity,
    const void* params,
    u32 params_size,
    void* user_data);

typedef struct NET_RPC_DESC {
    u16 rpc_id;                      // Unique non-zero ID
    const char* name;                // Optional debug name
    NET_RPC_DIRECTION direction;
    NET_RPC_RELIABILITY reliability;
    NET_RPC_AUTH auth;               // Enforced on C2S (default NET_RPC_AUTH_OWNER_ONLY)
    const YSTRUCT_DESC* params_desc; // Optional: typed yreflect struct; NULL => raw bounded bytes
    u32 max_payload_size;            // 0 => config.max_payload_size
    f32 max_calls_per_sec;           // C2S per-client rate limit; 0 => config.default_max_calls_per_sec
    u32 burst_capacity;              // C2S per-client burst; 0 => config.default_burst
    b8 allow_invalid_net_id;         // false (default) => target_net_id must resolve to live entity
    PFN_NET_RPC_HANDLER handler;
    void* user_data;
} NET_RPC_DESC;

typedef struct NET_RPC_CONFIG {
    NET_REPL_CONTEXT* repl;              // Required; non-owning (endpoint, world, NET_ID, ownership, clients)
    u32 max_rpcs;                        // 0 => 128
    u32 max_payload_size;                // 0 => 1024
    /** @brief If all three channel fields are 0, defaults to reliable_ordered=2, reliable_unordered=3, unreliable=0. */
    u8 channel_reliable_ordered;
    u8 channel_reliable_unordered;
    u8 channel_unreliable;
    f32 default_max_calls_per_sec;       // 0 => 60.0f
    u32 default_burst;                   // 0 => 16
    f32 client_global_max_calls_per_sec; // 0 => 256.0f
    u32 client_global_burst;             // 0 => 64
    ALLOCATOR allocator;                 // Zero-init => engine heap with MEMORY_TAG_NET
} NET_RPC_CONFIG;

typedef struct NET_RPC_STATS {
    u64 rpcs_sent;
    u64 rpcs_received;
    u64 rpcs_dispatched;
    u64 rejected_unknown_rpc;
    u64 rejected_wrong_direction;
    u64 rejected_stale_net_id;
    u64 rejected_unauthorized;
    u64 rejected_rate_limited;
    u64 rejected_malformed;
} NET_RPC_STATS;

typedef struct NET_RPC_CONTEXT NET_RPC_CONTEXT;

/** @brief Returns false when compiled with YNET_DISABLED / YPLATFORM_NONE. */
YAPI b8 net_rpc_is_available(void);

/** @brief Creates a zero-global RPC context bound to one NET_REPL_CONTEXT / YWORLD. */
YAPI NET_RPC_CONTEXT* net_rpc_create(const NET_RPC_CONFIG* config);

/** @brief Destroys an RPC context and frees all pre-allocated tables. */
YAPI void net_rpc_destroy(NET_RPC_CONTEXT* rpc);

/** @brief Registers a typed or raw RPC handler with direction, reliability, ownership auth, and rate limits. */
YAPI b8 net_rpc_register(NET_RPC_CONTEXT* rpc, const NET_RPC_DESC* desc);

/** @brief Sends an RPC bound to target_net_id to peer over the RPC's configured channel. */
YAPI NET_RPC_RESULT net_rpc_call(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE peer,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    f64 now_s);

/** @brief Broadcasts a server-to-client RPC to all connected clients except exclude_peer. Returns peers sent to. */
YAPI u32 net_rpc_broadcast(
    NET_RPC_CONTEXT* rpc,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    YNET_PEER_HANDLE exclude_peer,
    f64 now_s);

/** @brief Validates, rate-limits, authorizes, decodes, and dispatches an incoming RPC message (tag 0x20). */
YAPI b8 net_rpc_handle_message(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s);

/** @brief Resets per-client rate-limit buckets for a disconnecting peer so reused slots start clean. */
YAPI void net_rpc_on_peer_disconnected(NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE peer);

/** @brief Copies aggregate RPC statistics. */
YAPI void net_rpc_stats(const NET_RPC_CONTEXT* rpc, NET_RPC_STATS* out_stats);
