#pragma once

#include "memory/allocator.h"
#include "net/net_tls.h"
#include "net/net_transport.h"

typedef struct NET_TRANSPORT_WS_CONFIG {
    b8 is_server;                         // True for ws:// / wss:// server; false for client
    NET_ADDRESS server_bind_address;      // Server only (port 0 for ephemeral)
    b8 reuse_address;                     // Server only
    b8 use_tls;                           // Server only (wss://)
    const char* cert_pem;                 // Server TLS cert (wss://)
    u32 cert_pem_size;
    const char* key_pem;                  // Server TLS private key (wss://)
    u32 key_pem_size;
    const char* ca_pem;                   // Client optional custom CA bundle (wss://)
    u32 ca_pem_size;
    const char* ca_file_path;             // Client optional CA file path (wss://)
    const u8* pinned_cert_sha256;         // Client optional leaf cert SHA-256 pin
    NET_TLS_VERIFY_MODE tls_verify_mode;  // Client TLS verification (default: verified)
    u32 max_peers;                        // 0 => default 64
    u32 max_packet_size;                  // 0 => default NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE (1400)
    u32 rx_queue_capacity;                // 0 => default 256
    f64 ping_interval_s;                  // 0 => disabled (client/server keepalive ping interval)
    ALLOCATOR allocator;                  // Zero-init => engine heap with MEMORY_TAG_NET
} NET_TRANSPORT_WS_CONFIG;

/** @brief Creates a WebSocket NET_TRANSPORT wrapping net_ws (zero backend leaks into upper layers). */
YAPI b8 net_transport_ws_create(const NET_TRANSPORT_WS_CONFIG* config, NET_TRANSPORT* out_transport);

/** @brief Client mode: initiates a ws:// or wss:// connection and returns its generational NET_PEER_ID. */
YAPI NET_PEER_ID net_transport_ws_connect(NET_TRANSPORT* transport, const char* url);

/** @brief Server mode: returns the actual local bound address (useful when binding port 0). */
YAPI NET_ADDRESS net_transport_ws_local_address(const NET_TRANSPORT* transport);

/** @brief Returns the number of active (connecting or connected) WebSocket peers. */
YAPI u32 net_transport_ws_peer_count(const NET_TRANSPORT* transport);
