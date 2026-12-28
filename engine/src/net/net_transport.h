#pragma once

#include "defines.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_TRANSPORT_DEFAULT_MTU 1200U
#define NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE 1400U

typedef struct NET_PEER_ID {
    u32 index;
    u32 generation;
} NET_PEER_ID;

#define NET_PEER_ID_INVALID ((NET_PEER_ID){0, 0})

static inline b8 net_peer_id_is_valid(NET_PEER_ID id) {
    return id.generation != 0;
}

static inline b8 net_peer_id_equals(NET_PEER_ID a, NET_PEER_ID b) {
    return a.index == b.index && a.generation == b.generation;
}

typedef enum NET_PEER_STATE {
    NET_PEER_DISCONNECTED = 0,
    NET_PEER_CONNECTING = 1,
    NET_PEER_CONNECTED = 2,
    NET_PEER_DISCONNECTING = 3,
} NET_PEER_STATE;

typedef enum NET_TRANSPORT_RESULT {
    NET_TRANSPORT_OK = 0,
    NET_TRANSPORT_EMPTY = 1,
    NET_TRANSPORT_WOULD_BLOCK = 2,
    NET_TRANSPORT_ERR_INVALID = -1,
    NET_TRANSPORT_ERR_UNSUPPORTED = -2,
    NET_TRANSPORT_ERR_NO_MEMORY = -3,
    NET_TRANSPORT_ERR_TOO_LARGE = -4,
    NET_TRANSPORT_ERR_UNKNOWN_PEER = -5,
    NET_TRANSPORT_ERR_DISCONNECTED = -6,
    NET_TRANSPORT_ERR_IO = -7,
} NET_TRANSPORT_RESULT;

typedef struct NET_TRANSPORT_STATS {
    u64 packets_sent;
    u64 packets_received;
    u64 bytes_sent;
    u64 bytes_received;
    u64 packets_dropped_tx;
    u64 packets_dropped_rx;
    u32 active_peers;
    u32 max_peers;
} NET_TRANSPORT_STATS;

typedef struct NET_TRANSPORT_VTABLE {
    const char* name;
    void (*poll)(void* ctx, f64 now_s);
    NET_TRANSPORT_RESULT (*send)(void* ctx, NET_PEER_ID peer, const void* data, u32 size);
    NET_TRANSPORT_RESULT (*recv)(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer);
    NET_PEER_STATE (*peer_state)(const void* ctx, NET_PEER_ID peer);
    void (*disconnect)(void* ctx, NET_PEER_ID peer);
    void (*shutdown)(void* ctx);
    void (*stats)(const void* ctx, NET_TRANSPORT_STATS* out_stats);
    u32 (*max_packet_size)(const void* ctx);
} NET_TRANSPORT_VTABLE;

typedef struct NET_TRANSPORT {
    const NET_TRANSPORT_VTABLE* vtable;
    void* ctx;
} NET_TRANSPORT;

YAPI b8 net_transport_is_valid(const NET_TRANSPORT* transport);
YAPI const char* net_transport_name(const NET_TRANSPORT* transport);
YAPI void net_transport_poll(NET_TRANSPORT* transport, f64 now_s);
YAPI NET_TRANSPORT_RESULT net_transport_send(NET_TRANSPORT* transport, NET_PEER_ID peer, const void* data, u32 size);
YAPI NET_TRANSPORT_RESULT net_transport_recv(NET_TRANSPORT* transport, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer);
YAPI NET_PEER_STATE net_transport_peer_state(const NET_TRANSPORT* transport, NET_PEER_ID peer);
YAPI void net_transport_disconnect(NET_TRANSPORT* transport, NET_PEER_ID peer);
YAPI void net_transport_shutdown(NET_TRANSPORT* transport);
YAPI void net_transport_stats(const NET_TRANSPORT* transport, NET_TRANSPORT_STATS* out_stats);
YAPI u32 net_transport_max_packet_size(const NET_TRANSPORT* transport);
