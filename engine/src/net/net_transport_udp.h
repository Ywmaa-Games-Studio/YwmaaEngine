#pragma once

#include "memory/allocator.h"
#include "net/net_socket.h"
#include "net/net_transport.h"

typedef struct NET_TRANSPORT_UDP_CONFIG {
    NET_SOCKET_CONFIG socket;
    u32 max_peers;          // 0 => default 64
    u32 rx_queue_capacity;  // 0 => default 256
    u32 max_packet_size;    // 0 => default NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE (1400)
    b8 accept_unknown_peers;
    ALLOCATOR allocator;    // Zero-initialized => engine heap with MEMORY_TAG_NET
} NET_TRANSPORT_UDP_CONFIG;

/** @brief Creates a non-blocking UDP NET_TRANSPORT with pre-allocated peer table and RX ring. */
YAPI b8 net_transport_udp_create(const NET_TRANSPORT_UDP_CONFIG* config, NET_TRANSPORT* out_transport);

/** @brief Registers or looks up a remote peer address and returns its generational NET_PEER_ID. */
YAPI NET_PEER_ID net_transport_udp_add_peer(NET_TRANSPORT* transport, const NET_ADDRESS* address);

/** @brief Queries the normalized remote address associated with a live peer. */
YAPI b8 net_transport_udp_peer_address(const NET_TRANSPORT* transport, NET_PEER_ID peer, NET_ADDRESS* out_address);

/** @brief Returns the local bound address of the underlying UDP socket. */
YAPI NET_ADDRESS net_transport_udp_local_address(const NET_TRANSPORT* transport);

/** @brief Waits up to timeout_ms for the underlying UDP socket to become readable (for tests/servers). */
YAPI b8 net_transport_udp_wait_readable(NET_TRANSPORT* transport, u32 timeout_ms);
