#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_transport.h"
#include "net/ynet_channels.h"
#include "net/ynet_crypto.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define YNET_DEFAULT_PROTOCOL_ID 0x594E4554U  // "YNET"
#define YNET_PROTECTED_HEADER_SIZE 16U        // version(1) + type(1) + flags(1) + reserved(1) + conn_id(4) + nonce(8)
#define YNET_WIRE_OVERHEAD_SIZE (YNET_PROTECTED_HEADER_SIZE + YNET_CRYPTO_TAG_SIZE)  // 32 bytes
#define YNET_MAX_PSK_SIZE 64U

typedef struct YNET_PEER_HANDLE {
    u32 index;
    u32 generation;
} YNET_PEER_HANDLE;

#define YNET_PEER_HANDLE_INVALID ((YNET_PEER_HANDLE){0, 0})

static inline b8 ynet_peer_handle_is_valid(YNET_PEER_HANDLE h) {
    return h.generation != 0;
}

static inline b8 ynet_peer_handle_equals(YNET_PEER_HANDLE a, YNET_PEER_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}

typedef enum YNET_PEER_STATE {
    YNET_PEER_DISCONNECTED = 0,
    YNET_PEER_CONNECTING = 1,
    YNET_PEER_CONNECTED = 2,
    YNET_PEER_DISCONNECTING = 3,
} YNET_PEER_STATE;

typedef enum YNET_RESULT {
    YNET_OK = 0,
    YNET_ERR_INVALID = -1,
    YNET_ERR_UNSUPPORTED = -2,
    YNET_ERR_NO_MEMORY = -3,
    YNET_ERR_PEER_LIMIT = -4,
    YNET_ERR_UNKNOWN_PEER = -5,
    YNET_ERR_NOT_CONNECTED = -6,
    YNET_ERR_TOO_LARGE = -7,
    YNET_ERR_WOULD_BLOCK = -8,
    YNET_ERR_CRYPTO = -9,
} YNET_RESULT;

typedef enum YNET_DISCONNECT_REASON {
    YNET_DISCONNECT_NONE = 0,
    YNET_DISCONNECT_LOCAL = 1,
    YNET_DISCONNECT_REMOTE = 2,
    YNET_DISCONNECT_TIMEOUT = 3,
    YNET_DISCONNECT_CONNECT_TIMEOUT = 4,
    YNET_DISCONNECT_REPLACED = 5,
    YNET_DISCONNECT_TRANSPORT_LOST = 6,
} YNET_DISCONNECT_REASON;

typedef enum YNET_EVENT_TYPE {
    YNET_EVENT_NONE = 0,
    YNET_EVENT_CONNECTED = 1,
    YNET_EVENT_DISCONNECTED = 2,
    YNET_EVENT_MESSAGE = 3,
} YNET_EVENT_TYPE;

typedef struct YNET_EVENT {
    YNET_EVENT_TYPE type;
    YNET_PEER_HANDLE peer;
    u8 channel_id;
    YNET_DISCONNECT_REASON reason;
    /** @brief Valid until the next ynet_poll_event() or ynet_update() call on this endpoint. */
    const u8* data;
    u32 data_size;
} YNET_EVENT;

typedef struct YNET_CONFIG {
    NET_TRANSPORT* transport;          // Required; non-owning. Zero backend leaks.
    u32 protocol_id;                   // 0 => YNET_DEFAULT_PROTOCOL_ID
    u32 max_peers;                     // 0 => 32
    u32 max_packet_size;               // 0 => min(transport_max, NET_TRANSPORT_DEFAULT_MTU)
    u32 event_queue_capacity;          // 0 => 256
    u32 rx_buffer_bytes;               // 0 => 256 KiB
    u32 frame_pool_blocks;             // 0 => max_peers * 128
    b8 accept_incoming;                // True for servers/hosts accepting stateless cookie handshakes
    const u8* preshared_key;           // Optional PSK (up to YNET_MAX_PSK_SIZE bytes)
    u32 preshared_key_size;
    f64 connect_timeout_s;             // 0 => 5.0s
    f64 handshake_retry_s;             // 0 => 0.25s
    f64 idle_timeout_s;                // 0 => 10.0s
    f64 keepalive_interval_s;          // 0 => 0.5s
    f64 disconnect_linger_s;           // 0 => 0.25s
    f64 cookie_rotate_interval_s;      // 0 => 60.0s
    f64 cookie_max_age_s;              // 0 => 10.0s
    YNET_CHANNEL_CONFIG channels;
    ALLOCATOR allocator;               // Zero-initialized => engine heap with MEMORY_TAG_NET
} YNET_CONFIG;

typedef struct YNET_STATS {
    u64 packets_sent;
    u64 packets_received;
    u64 bytes_sent;
    u64 bytes_received;
    u64 packets_dropped_crypto;
    u64 packets_dropped_replay;
    u64 packets_dropped_unauth;
    u64 cookies_sent;
    u64 cookies_rejected;
    u64 retransmissions;
    u64 fragments_dropped_cap;
    u64 fragments_timed_out;
    u64 messages_dropped_stale;
    u64 events_dropped_full;
    u32 active_peers;
    u32 max_peers;
} YNET_STATS;

typedef struct YNET_PEER_INFO {
    YNET_PEER_STATE state;
    NET_PEER_ID transport_peer;
    u32 connection_id;
    u32 negotiated_mtu;
    f64 last_recv_s;
    f64 last_send_s;
    YNET_RTT_STATS rtt;
    YNET_CHANNEL_STATS channels;
    f64 send_rate_bps;
    u32 reassembly_bytes_used;
    u32 pending_reliable_frames;
} YNET_PEER_INFO;

typedef struct YNET_ENDPOINT YNET_ENDPOINT;

/** @brief Creates a ynet endpoint on top of an existing NET_TRANSPORT (all pools pre-allocated upfront). */
YAPI YNET_ENDPOINT* ynet_endpoint_create(const YNET_CONFIG* config);

/** @brief Destroys a ynet endpoint, wipes all secret keys, and frees all pre-allocated memory. */
YAPI void ynet_endpoint_destroy(YNET_ENDPOINT* ep);

/** @brief Initiates a stateless cookie + X25519 authenticated handshake with a remote transport peer. */
YAPI YNET_RESULT ynet_connect(YNET_ENDPOINT* ep, NET_PEER_ID transport_peer, f64 now_s, YNET_PEER_HANDLE* out_peer);

/** @brief Begins graceful disconnect (sends encrypted DISCONNECT packets during linger window). */
YAPI YNET_RESULT ynet_disconnect(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, f64 now_s);

/** @brief Immediately drops peer state and wipes session keys without waiting for linger. */
YAPI void ynet_disconnect_immediate(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer);

/** @brief Queues a message to send on channel_id (auto-fragmented when larger than one MTU frame). */
YAPI YNET_RESULT ynet_send(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, u8 channel_id, const void* data, u32 size, f64 now_s);

/** @brief Polls transport, verifies/decrypts packets, drives handshakes/keepalives/timeouts, and flushes queues. */
YAPI void ynet_update(YNET_ENDPOINT* ep, f64 now_s);

/** @brief Pops the next queued event. Returns false when no events are available. */
YAPI b8 ynet_poll_event(YNET_ENDPOINT* ep, YNET_EVENT* out_event);

/** @brief Queries current connection state for a generational peer handle. */
YAPI YNET_PEER_STATE ynet_peer_state(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer);

/** @brief Queries detailed diagnostics for a live peer handle. */
YAPI b8 ynet_peer_info(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, YNET_PEER_INFO* out_info);

/** @brief Returns number of non-disconnected peers currently allocated in the endpoint table. */
YAPI u32 ynet_peer_count(const YNET_ENDPOINT* ep);

/** @brief Copies aggregate endpoint statistics. */
YAPI void ynet_stats(const YNET_ENDPOINT* ep, YNET_STATS* out_stats);

/** @brief Returns the maximum single-frame (unfragmented) payload size for this endpoint. */
YAPI u32 ynet_max_single_payload(const YNET_ENDPOINT* ep);
