#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_tls.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_WS_DEFAULT_MAX_FRAME_BYTES (1024U * 1024U)
#define NET_WS_DEFAULT_MAX_MESSAGE_BYTES (4U * 1024U * 1024U)
#define NET_WS_DEFAULT_MAX_PENDING_HANDSHAKES 16U

typedef enum NET_WS_OPCODE {
    NET_WS_OP_CONTINUATION = 0x0,
    NET_WS_OP_TEXT = 0x1,
    NET_WS_OP_BINARY = 0x2,
    NET_WS_OP_CLOSE = 0x8,
    NET_WS_OP_PING = 0x9,
    NET_WS_OP_PONG = 0xA,
} NET_WS_OPCODE;

typedef enum NET_WS_STATE {
    NET_WS_STATE_CLOSED = 0,
    NET_WS_STATE_CONNECTING = 1,
    NET_WS_STATE_OPEN = 2,
    NET_WS_STATE_CLOSING = 3,
} NET_WS_STATE;

typedef enum NET_WS_MSG_TYPE {
    NET_WS_MSG_NONE = 0,
    NET_WS_MSG_TEXT = 1,
    NET_WS_MSG_BINARY = 2,
} NET_WS_MSG_TYPE;

typedef enum NET_WS_RESULT {
    NET_WS_OK = 0,
    NET_WS_EMPTY = 1,
    NET_WS_WOULD_BLOCK = 2,
    NET_WS_CLOSED = 3,
    NET_WS_ERR_INVALID = -1,
    NET_WS_ERR_UNSUPPORTED = -2,
    NET_WS_ERR_NO_MEMORY = -3,
    NET_WS_ERR_TOO_LARGE = -4,
    NET_WS_ERR_PROTOCOL = -5,
    NET_WS_ERR_TLS = -6,
    NET_WS_ERR_CERT_VERIFY = -7,
    NET_WS_ERR_IO = -8,
    NET_WS_ERR_NOT_OPEN = -9,
} NET_WS_RESULT;

typedef struct NET_WS_FRAME_HEADER {
    b8 fin;
    b8 rsv_zero;
    b8 masked;
    u8 opcode;
    u32 header_size;
    u64 payload_length;
    u8 mask_key[4];
} NET_WS_FRAME_HEADER;

typedef struct NET_WS_CLIENT_CONFIG {
    const char* url;                  // Required: ws:// or wss://
    const char* subprotocol;          // Optional Sec-WebSocket-Protocol
    u32 max_frame_bytes;              // 0 => NET_WS_DEFAULT_MAX_FRAME_BYTES
    u32 max_message_bytes;            // 0 => NET_WS_DEFAULT_MAX_MESSAGE_BYTES
    NET_TLS_VERIFY_MODE tls_verify_mode;  // 0 => NET_TLS_VERIFY_DEFAULT (verified)
    const char* ca_pem;
    u32 ca_pem_size;
    const char* ca_file_path;
    const u8* pinned_cert_sha256;
    ALLOCATOR allocator;              // Zero-init => engine heap with MEMORY_TAG_NET
} NET_WS_CLIENT_CONFIG;

typedef struct NET_WS_SERVER_CONFIG {
    NET_ADDRESS bind_address;         // e.g. net_address_loopback_v4(0)
    u32 backlog;                      // 0 => 16
    b8 reuse_address;
    b8 use_tls;                       // True for wss:// listener
    const char* cert_pem;
    u32 cert_pem_size;
    const char* key_pem;
    u32 key_pem_size;
    u32 max_pending_handshakes;       // 0 => NET_WS_DEFAULT_MAX_PENDING_HANDSHAKES
    u32 max_frame_bytes;              // 0 => NET_WS_DEFAULT_MAX_FRAME_BYTES
    u32 max_message_bytes;            // 0 => NET_WS_DEFAULT_MAX_MESSAGE_BYTES
    ALLOCATOR allocator;
} NET_WS_SERVER_CONFIG;

typedef struct NET_WS_CONN NET_WS_CONN;
typedef struct NET_WS_SERVER NET_WS_SERVER;

// ---------------------------------------------------------------------------
// Pure-C RFC 6455 helpers (exported for deterministic unit testing)
// ---------------------------------------------------------------------------

/** @brief Computes Sec-WebSocket-Accept (Base64(SHA1(client_key + RFC 6455 GUID))). */
YAPI b8 net_ws_compute_accept_key(const char* client_key, char out_accept[32]);

/** @brief XOR-applies a 4-byte RFC 6455 masking key in place. */
YAPI void net_ws_apply_mask(u8* data, u32 len, const u8 mask_key[4]);

/** @brief Encodes an RFC 6455 frame into out_buf. Returns total encoded size, or 0 on error/insufficient space. */
YAPI u32 net_ws_encode_frame(
    u8 opcode,
    b8 fin,
    b8 masked,
    const u8 mask_key[4],
    const u8* payload,
    u32 payload_len,
    u8* out_buf,
    u32 out_capacity);

/** @brief Decodes and strictly validates an RFC 6455 frame header. Returns NET_WS_OK, NET_WS_EMPTY (need more bytes), or error. */
YAPI NET_WS_RESULT net_ws_decode_frame_header(
    const u8* data,
    u32 size,
    u32 max_payload_bytes,
    NET_WS_FRAME_HEADER* out_hdr);

// ---------------------------------------------------------------------------
// WebSocket client & connection API
// ---------------------------------------------------------------------------

/** @brief Returns true when WebSocket client support is compiled in and available. */
YAPI b8 net_ws_is_available(void);

/** @brief Initiates a non-blocking ws:// or wss:// client connection. */
YAPI NET_WS_CONN* net_ws_client_connect(const NET_WS_CLIENT_CONFIG* config);

/** @brief Destroys a WebSocket connection and frees all memory (closes socket/TLS if native). */
YAPI void net_ws_conn_destroy(NET_WS_CONN* conn);

/** @brief Non-blocking poll driving DNS, TCP, TLS, HTTP Upgrade, pings, and frame RX/TX. */
YAPI void net_ws_conn_poll(NET_WS_CONN* conn);

/** @brief Current state of a WebSocket connection. */
YAPI NET_WS_STATE net_ws_conn_state(const NET_WS_CONN* conn);

/** @brief Last close status code (e.g. 1000 normal, 1002 protocol error) or 0 if none. */
YAPI u16 net_ws_conn_close_code(const NET_WS_CONN* conn);

/** @brief Last fatal connection error (e.g. NET_WS_ERR_CERT_VERIFY) or NET_WS_OK. */
YAPI NET_WS_RESULT net_ws_conn_last_error(const NET_WS_CONN* conn);

/** @brief Sends a complete text or binary WebSocket message. */
YAPI NET_WS_RESULT net_ws_conn_send(NET_WS_CONN* conn, NET_WS_MSG_TYPE type, const void* data, u32 size);

/** @brief Sends a raw WebSocket frame (useful for testing fragmentation/control frames). */
YAPI NET_WS_RESULT net_ws_conn_send_raw_frame(NET_WS_CONN* conn, u8 opcode, b8 fin, const void* data, u32 size);

/** @brief Sends a Ping control frame (payload <= 125 bytes). */
YAPI NET_WS_RESULT net_ws_conn_send_ping(NET_WS_CONN* conn, const void* payload, u32 size);

/** @brief Initiates a graceful WebSocket close handshake with RFC 6455 status code (e.g. 1000). */
YAPI NET_WS_RESULT net_ws_conn_close(NET_WS_CONN* conn, u16 code, const char* reason);

/** @brief Pops the next completed message (text or binary). Returns NET_WS_EMPTY when none ready. */
YAPI NET_WS_RESULT net_ws_conn_recv(
    NET_WS_CONN* conn,
    void* out_data,
    u32 capacity,
    u32* out_size,
    NET_WS_MSG_TYPE* out_type);

/** @brief Returns true if a Pong was received since the last call (clears the flag). */
YAPI b8 net_ws_conn_take_pong(NET_WS_CONN* conn, u8* out_payload, u32 capacity, u32* out_size);

// ---------------------------------------------------------------------------
// Native WebSocket server API (stubs on Web and YNET_DISABLED)
// ---------------------------------------------------------------------------

/** @brief Creates a non-blocking ws:// or wss:// server listener. */
YAPI NET_WS_SERVER* net_ws_server_create(const NET_WS_SERVER_CONFIG* config);

/** @brief Destroys a WebSocket server and any unaccepted pending handshakes. */
YAPI void net_ws_server_destroy(NET_WS_SERVER* server);

/** @brief Returns the actual local bound address of the listener (useful when binding port 0). */
YAPI NET_ADDRESS net_ws_server_local_address(const NET_WS_SERVER* server);

/** @brief Accepts new TCP clients and advances pending TLS + HTTP Upgrade handshakes. */
YAPI void net_ws_server_poll(NET_WS_SERVER* server);

/** @brief Returns the next upgraded WebSocket connection (caller owns it), or NULL if none ready. */
YAPI NET_WS_CONN* net_ws_server_accept(NET_WS_SERVER* server);
