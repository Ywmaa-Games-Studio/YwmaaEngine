#include "net/net_transport.h"

#ifdef YNET_DISABLED

b8 net_transport_is_valid(const NET_TRANSPORT* transport) {
    (void)transport;
    return false;
}

const char* net_transport_name(const NET_TRANSPORT* transport) {
    (void)transport;
    return "disabled";
}

void net_transport_poll(NET_TRANSPORT* transport, f64 now_s) {
    (void)transport;
    (void)now_s;
}

NET_TRANSPORT_RESULT net_transport_send(NET_TRANSPORT* transport, NET_PEER_ID peer, const void* data, u32 size) {
    (void)transport;
    (void)peer;
    (void)data;
    (void)size;
    return NET_TRANSPORT_ERR_UNSUPPORTED;
}

NET_TRANSPORT_RESULT net_transport_recv(NET_TRANSPORT* transport, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    (void)transport;
    (void)out_data;
    (void)capacity;
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    return NET_TRANSPORT_ERR_UNSUPPORTED;
}

NET_PEER_STATE net_transport_peer_state(const NET_TRANSPORT* transport, NET_PEER_ID peer) {
    (void)transport;
    (void)peer;
    return NET_PEER_DISCONNECTED;
}

void net_transport_disconnect(NET_TRANSPORT* transport, NET_PEER_ID peer) {
    (void)transport;
    (void)peer;
}

void net_transport_shutdown(NET_TRANSPORT* transport) {
    if (transport) *transport = (NET_TRANSPORT){0};
}

void net_transport_stats(const NET_TRANSPORT* transport, NET_TRANSPORT_STATS* out_stats) {
    (void)transport;
    if (out_stats) *out_stats = (NET_TRANSPORT_STATS){0};
}

u32 net_transport_max_packet_size(const NET_TRANSPORT* transport) {
    (void)transport;
    return 0;
}

#else  // !YNET_DISABLED

b8 net_transport_is_valid(const NET_TRANSPORT* transport) {
    return transport && transport->vtable && transport->ctx;
}

const char* net_transport_name(const NET_TRANSPORT* transport) {
    if (!net_transport_is_valid(transport) || !transport->vtable->name) return "none";
    return transport->vtable->name;
}

void net_transport_poll(NET_TRANSPORT* transport, f64 now_s) {
    if (!net_transport_is_valid(transport) || !transport->vtable->poll) return;
    transport->vtable->poll(transport->ctx, now_s);
}

NET_TRANSPORT_RESULT net_transport_send(NET_TRANSPORT* transport, NET_PEER_ID peer, const void* data, u32 size) {
    if (!net_transport_is_valid(transport) || !transport->vtable->send) return NET_TRANSPORT_ERR_INVALID;
    return transport->vtable->send(transport->ctx, peer, data, size);
}

NET_TRANSPORT_RESULT net_transport_recv(NET_TRANSPORT* transport, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    if (!net_transport_is_valid(transport) || !transport->vtable->recv) return NET_TRANSPORT_ERR_INVALID;
    return transport->vtable->recv(transport->ctx, out_data, capacity, out_size, out_peer);
}

NET_PEER_STATE net_transport_peer_state(const NET_TRANSPORT* transport, NET_PEER_ID peer) {
    if (!net_transport_is_valid(transport) || !transport->vtable->peer_state) return NET_PEER_DISCONNECTED;
    return transport->vtable->peer_state(transport->ctx, peer);
}

void net_transport_disconnect(NET_TRANSPORT* transport, NET_PEER_ID peer) {
    if (!net_transport_is_valid(transport) || !transport->vtable->disconnect) return;
    transport->vtable->disconnect(transport->ctx, peer);
}

void net_transport_shutdown(NET_TRANSPORT* transport) {
    if (!transport) return;
    if (transport->vtable && transport->vtable->shutdown && transport->ctx) {
        transport->vtable->shutdown(transport->ctx);
    }
    *transport = (NET_TRANSPORT){0};
}

void net_transport_stats(const NET_TRANSPORT* transport, NET_TRANSPORT_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = (NET_TRANSPORT_STATS){0};
    if (!net_transport_is_valid(transport) || !transport->vtable->stats) return;
    transport->vtable->stats(transport->ctx, out_stats);
}

u32 net_transport_max_packet_size(const NET_TRANSPORT* transport) {
    if (!net_transport_is_valid(transport) || !transport->vtable->max_packet_size) return 0;
    return transport->vtable->max_packet_size(transport->ctx);
}

#endif  // !YNET_DISABLED
