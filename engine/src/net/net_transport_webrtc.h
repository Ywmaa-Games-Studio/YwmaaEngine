#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_transport.h"
#include "net/net_webrtc_plugin.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_WEBRTC_MAX_ICE_SERVERS 8U
#define NET_WEBRTC_DEFAULT_CHANNEL_LABEL "ynet"
#define NET_WEBRTC_DEFAULT_MAX_PEERS 32U
#define NET_WEBRTC_DEFAULT_RX_CAPACITY 256U
#define NET_WEBRTC_DEFAULT_SIGNAL_QUEUE_CAPACITY 128U
#define NET_WEBRTC_MAX_SDP_BYTES 32768U
#define NET_WEBRTC_MAX_CANDIDATE_BYTES 1024U
#define NET_WEBRTC_MAX_MID_BYTES 64U

typedef struct NET_WEBRTC_ICE_SERVER {
    const char* url;        // stun:, stuns:, turn:, or turns:
    const char* username;   // Optional (TURN)
    const char* credential; // Optional (TURN)
} NET_WEBRTC_ICE_SERVER;

typedef struct NET_WEBRTC_CHANNEL_CONFIG {
    const char* label;          // NULL/empty => NET_WEBRTC_DEFAULT_CHANNEL_LABEL ("ynet")
    b8 ordered;                 // Ignored when reliable == true (forced true)
    i32 max_retransmits;        // Used when !reliable; 0 with max_packet_lifetime_ms <= 0 => 0 retransmits (UDP-like)
    i32 max_packet_lifetime_ms; // Used when !reliable; -1 or 0 if unused
    b8 reliable;                // True => ordered, unlimited retransmits; false (default) => unreliable/unordered
} NET_WEBRTC_CHANNEL_CONFIG;

typedef struct NET_TRANSPORT_WEBRTC_CONFIG {
    const NET_WEBRTC_ICE_SERVER* ice_servers;
    u32 ice_server_count;
    NET_WEBRTC_CHANNEL_CONFIG channel;
    u32 max_peers;              // 0 => NET_WEBRTC_DEFAULT_MAX_PEERS
    u32 max_packet_size;        // 0 => NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE (1400)
    u32 rx_queue_capacity;      // 0 => NET_WEBRTC_DEFAULT_RX_CAPACITY
    u32 signal_queue_capacity;  // 0 => NET_WEBRTC_DEFAULT_SIGNAL_QUEUE_CAPACITY
    const NET_WEBRTC_PLUGIN* plugin; // Optional override (mock/loopback or custom backend)
    ALLOCATOR allocator;        // Zero-init => engine heap with MEMORY_TAG_NET
} NET_TRANSPORT_WEBRTC_CONFIG;

typedef struct NET_WEBRTC_SIGNAL_EVENT {
    NET_WEBRTC_SIGNAL_EVENT_TYPE type;
    NET_PEER_ID peer;
    u32 payload_size;
    char mid[NET_WEBRTC_MAX_MID_BYTES];
} NET_WEBRTC_SIGNAL_EVENT;

/** @brief Returns true when a WebRTC backend is available (browser, registered plugin, or -Dwebrtc=true). */
YAPI b8 net_transport_webrtc_is_available(void);

/** @brief Pure-C validation for STUN/TURN ICE server entries (rejects bad schemes, control chars, bad ports). */
YAPI b8 net_transport_webrtc_validate_ice_server(const NET_WEBRTC_ICE_SERVER* server);

/** @brief Registers or clears (NULL) a process-wide custom NET_WEBRTC_PLUGIN backend. */
YAPI b8 net_transport_webrtc_register_plugin(const NET_WEBRTC_PLUGIN* plugin);

/** @brief Creates a WebRTC DataChannel NET_TRANSPORT (zero backend leaks into upper layers). */
YAPI b8 net_transport_webrtc_create(const NET_TRANSPORT_WEBRTC_CONFIG* config, NET_TRANSPORT* out_transport);

/** @brief Creates a peer connection slot (offerer creates the DataChannel & emits offer; answerer waits for offer). */
YAPI NET_PEER_ID net_transport_webrtc_create_peer(NET_TRANSPORT* transport, b8 is_offerer);

/** @brief Applies a remote SDP offer or answer to a peer connection. */
YAPI b8 net_transport_webrtc_set_remote_description(NET_TRANSPORT* transport, NET_PEER_ID peer, b8 is_offer, const char* sdp);

/** @brief Adds a remote ICE candidate to a peer connection. */
YAPI b8 net_transport_webrtc_add_ice_candidate(NET_TRANSPORT* transport, NET_PEER_ID peer, const char* candidate, const char* mid);

/** @brief Pops the next local signaling event (SDP offer/answer or ICE candidate). Returns false if empty.
 *  If out_payload is non-NULL and payload_capacity > payload_size, copies NUL-terminated payload into out_payload. */
YAPI b8 net_transport_webrtc_poll_signal(
    NET_TRANSPORT* transport,
    NET_WEBRTC_SIGNAL_EVENT* out_event,
    char* out_payload,
    u32 payload_capacity);

/** @brief Returns the number of active (non-disconnected) peer slots. */
YAPI u32 net_transport_webrtc_peer_count(const NET_TRANSPORT* transport);
