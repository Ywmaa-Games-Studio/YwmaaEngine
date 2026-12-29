#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_transport_webrtc.h"
#include "net/net_ws.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_WEBRTC_SIGNAL_MAX_ID_LEN 64U
#define NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN 32768U
#define NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES 40960U

typedef enum NET_WEBRTC_SIGNAL_MSG_TYPE {
    NET_WEBRTC_SIGNAL_MSG_NONE = 0,
    NET_WEBRTC_SIGNAL_MSG_JOIN = 1,
    NET_WEBRTC_SIGNAL_MSG_LEAVE = 2,
    NET_WEBRTC_SIGNAL_MSG_OFFER = 3,
    NET_WEBRTC_SIGNAL_MSG_ANSWER = 4,
    NET_WEBRTC_SIGNAL_MSG_ICE = 5,
} NET_WEBRTC_SIGNAL_MSG_TYPE;

typedef enum NET_WEBRTC_SIGNAL_RESULT {
    NET_WEBRTC_SIGNAL_OK = 0,
    NET_WEBRTC_SIGNAL_EMPTY = 1,
    NET_WEBRTC_SIGNAL_WOULD_BLOCK = 2,
    NET_WEBRTC_SIGNAL_ERR_INVALID = -1,
    NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED = -2,
    NET_WEBRTC_SIGNAL_ERR_NO_MEMORY = -3,
    NET_WEBRTC_SIGNAL_ERR_TOO_LARGE = -4,
    NET_WEBRTC_SIGNAL_ERR_MALFORMED = -5,
    NET_WEBRTC_SIGNAL_ERR_IO = -6,
} NET_WEBRTC_SIGNAL_RESULT;

typedef struct NET_WEBRTC_SIGNAL_MSG {
    NET_WEBRTC_SIGNAL_MSG_TYPE type;
    char room[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    char from[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    char to[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    char mid[NET_WEBRTC_MAX_MID_BYTES];
    const char* payload; // SDP (for offer/answer) or candidate (for ice)
    u32 payload_len;
} NET_WEBRTC_SIGNAL_MSG;

typedef struct NET_WEBRTC_SIGNAL_CLIENT_CONFIG {
    const char* url;                 // ws:// or wss:// signaling endpoint
    const char* room;                // Required room name
    const char* local_id;            // Required local peer ID
    NET_TLS_VERIFY_MODE tls_verify_mode;
    const char* ca_pem;
    u32 ca_pem_size;
    const char* ca_file_path;
    const u8* pinned_cert_sha256;
    ALLOCATOR allocator;             // Zero-init => engine heap with MEMORY_TAG_NET
} NET_WEBRTC_SIGNAL_CLIENT_CONFIG;

typedef struct NET_WEBRTC_SIGNAL_RELAY_CONFIG {
    NET_ADDRESS bind_address;
    b8 reuse_address;
    b8 use_tls;
    const char* cert_pem;
    u32 cert_pem_size;
    const char* key_pem;
    u32 key_pem_size;
    u32 max_clients;                 // 0 => default 16
    ALLOCATOR allocator;
} NET_WEBRTC_SIGNAL_RELAY_CONFIG;

typedef struct NET_WEBRTC_SIGNAL_CLIENT NET_WEBRTC_SIGNAL_CLIENT;
typedef struct NET_WEBRTC_SIGNAL_RELAY NET_WEBRTC_SIGNAL_RELAY;

// ---------------------------------------------------------------------------
// Pure-C vendor-agnostic JSON signaling message codec
// ---------------------------------------------------------------------------

/** @brief Encodes a signaling message as a compact JSON object into out_buf (NUL-terminated). */
YAPI NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_encode(
    const NET_WEBRTC_SIGNAL_MSG* msg,
    char* out_buf,
    u32 out_capacity,
    u32* out_len);

/** @brief Strictly decodes and validates a JSON signaling message. out_msg->payload points into out_payload_buf. */
YAPI NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_decode(
    const char* wire,
    u32 wire_len,
    NET_WEBRTC_SIGNAL_MSG* out_msg,
    char* out_payload_buf,
    u32 out_payload_cap);

// ---------------------------------------------------------------------------
// Signaling client over net_ws (ws:// / wss://)
// ---------------------------------------------------------------------------

/** @brief Creates a signaling client and starts connecting (automatically sends JOIN once open). */
YAPI NET_WEBRTC_SIGNAL_CLIENT* net_webrtc_signal_client_create(const NET_WEBRTC_SIGNAL_CLIENT_CONFIG* config);

/** @brief Destroys a signaling client (best-effort LEAVE if open). */
YAPI void net_webrtc_signal_client_destroy(NET_WEBRTC_SIGNAL_CLIENT* client);

/** @brief Advances the underlying WebSocket connection and sends initial JOIN when opened. */
YAPI void net_webrtc_signal_client_poll(NET_WEBRTC_SIGNAL_CLIENT* client);

/** @brief Current underlying WebSocket connection state. */
YAPI NET_WS_STATE net_webrtc_signal_client_state(const NET_WEBRTC_SIGNAL_CLIENT* client);

/** @brief Sends an encoded signaling message over the WebSocket. */
YAPI NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send(NET_WEBRTC_SIGNAL_CLIENT* client, const NET_WEBRTC_SIGNAL_MSG* msg);

/** @brief Convenience helper to send a local offer/answer/ICE event from net_transport_webrtc_poll_signal. */
YAPI NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send_event(
    NET_WEBRTC_SIGNAL_CLIENT* client,
    const char* to_peer_id,
    const NET_WEBRTC_SIGNAL_EVENT* event,
    const char* payload);

/** @brief Receives and decodes the next signaling message. Returns NET_WEBRTC_SIGNAL_EMPTY when none ready. */
YAPI NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_recv(
    NET_WEBRTC_SIGNAL_CLIENT* client,
    NET_WEBRTC_SIGNAL_MSG* out_msg,
    char* out_payload_buf,
    u32 out_payload_cap);

// ---------------------------------------------------------------------------
// In-process localhost signaling relay over net_ws_server (native only)
// ---------------------------------------------------------------------------

/** @brief Creates an in-process WebSocket signaling relay (intended for offline deterministic tests & LAN dev). */
YAPI NET_WEBRTC_SIGNAL_RELAY* net_webrtc_signal_relay_create(const NET_WEBRTC_SIGNAL_RELAY_CONFIG* config);

/** @brief Destroys a signaling relay and disconnects all clients. */
YAPI void net_webrtc_signal_relay_destroy(NET_WEBRTC_SIGNAL_RELAY* relay);

/** @brief Accepts new clients and routes JOIN/LEAVE/OFFER/ANSWER/ICE messages within rooms. */
YAPI void net_webrtc_signal_relay_poll(NET_WEBRTC_SIGNAL_RELAY* relay);

/** @brief Returns the local bound address of the relay listener (useful for port 0). */
YAPI NET_ADDRESS net_webrtc_signal_relay_local_address(const NET_WEBRTC_SIGNAL_RELAY* relay);

/** @brief Returns the number of currently connected relay clients. */
YAPI u32 net_webrtc_signal_relay_client_count(const NET_WEBRTC_SIGNAL_RELAY* relay);
