#include "net/net_transport_ws.h"

#ifdef YNET_DISABLED

b8 net_transport_ws_create(const NET_TRANSPORT_WS_CONFIG* config, NET_TRANSPORT* out_transport) {
    (void)config;
    if (out_transport) *out_transport = (NET_TRANSPORT){0};
    return false;
}

NET_PEER_ID net_transport_ws_connect(NET_TRANSPORT* transport, const char* url) {
    (void)transport;
    (void)url;
    return NET_PEER_ID_INVALID;
}

NET_ADDRESS net_transport_ws_local_address(const NET_TRANSPORT* transport) {
    (void)transport;
    return (NET_ADDRESS){0};
}

u32 net_transport_ws_peer_count(const NET_TRANSPORT* transport) {
    (void)transport;
    return 0;
}

#else

#include "net/net_ws.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define WS_T_DEFAULT_MAX_PEERS 64U
#define WS_T_DEFAULT_RX_CAPACITY 256U
#define WS_T_FREE_NONE 0xFFFFFFFFU

typedef struct WS_T_PEER {
    NET_WS_CONN* conn;
    u32 generation;
    u32 next_free;
    NET_PEER_STATE state;
    f64 last_ping_s;
    b8 occupied;
} WS_T_PEER;

typedef struct WS_T_RX_SLOT {
    NET_PEER_ID peer;
    u32 size;
} WS_T_RX_SLOT;

typedef struct WS_TRANSPORT {
    ALLOCATOR allocator;
    b8 is_server;
    NET_WS_SERVER* server;
    NET_TLS_VERIFY_MODE tls_verify_mode;
    const char* ca_pem;
    u32 ca_pem_size;
    const char* ca_file_path;
    b8 has_pin;
    u8 pinned_sha256[32];
    f64 ping_interval_s;
    f64 now_s;

    WS_T_PEER* peers;
    WS_T_RX_SLOT* rx_slots;
    u8* rx_payloads;
    u32 max_peers;
    u32 rx_capacity;
    u32 max_packet_size;
    u32 free_head;
    u32 active_peers;
    u32 rx_head;
    u32 rx_tail;
    u32 rx_count;
    NET_TRANSPORT_STATS stats;
} WS_TRANSPORT;

static WS_T_PEER* ws_t_resolve(WS_TRANSPORT* t, NET_PEER_ID id) {
    if (!net_peer_id_is_valid(id) || id.index >= t->max_peers) return 0;
    WS_T_PEER* p = &t->peers[id.index];
    if (!p->occupied || p->generation != id.generation) return 0;
    return p;
}

static const WS_T_PEER* ws_t_resolve_const(const WS_TRANSPORT* t, NET_PEER_ID id) {
    if (!net_peer_id_is_valid(id) || id.index >= t->max_peers) return 0;
    const WS_T_PEER* p = &t->peers[id.index];
    if (!p->occupied || p->generation != id.generation) return 0;
    return p;
}

static NET_PEER_ID ws_t_alloc_peer(WS_TRANSPORT* t, NET_WS_CONN* conn, NET_PEER_STATE initial_state) {
    if (t->free_head == WS_T_FREE_NONE) return NET_PEER_ID_INVALID;
    u32 idx = t->free_head;
    WS_T_PEER* p = &t->peers[idx];
    t->free_head = p->next_free;
    p->conn = conn;
    p->state = initial_state;
    p->last_ping_s = t->now_s;
    p->occupied = true;
    p->next_free = WS_T_FREE_NONE;
    if (p->generation == 0) p->generation = 1U;
    t->active_peers++;
    t->stats.active_peers = t->active_peers;
    return (NET_PEER_ID){idx, p->generation};
}

static void ws_t_release_peer(WS_TRANSPORT* t, u32 idx) {
    WS_T_PEER* p = &t->peers[idx];
    if (!p->occupied) return;
    if (p->conn) {
        net_ws_conn_destroy(p->conn);
        p->conn = 0;
    }
    p->occupied = false;
    p->state = NET_PEER_DISCONNECTED;
    p->generation = (p->generation == UINT32_MAX) ? 1U : p->generation + 1U;
    p->next_free = t->free_head;
    t->free_head = idx;
    t->active_peers--;
    t->stats.active_peers = t->active_peers;
}

static void ws_t_poll(void* ctx, f64 now_s) {
    WS_TRANSPORT* t = (WS_TRANSPORT*)ctx;
    t->now_s = now_s;

    if (t->is_server && t->server) {
        net_ws_server_poll(t->server);
        NET_WS_CONN* accepted = 0;
        while ((accepted = net_ws_server_accept(t->server)) != 0) {
            NET_PEER_ID id = ws_t_alloc_peer(t, accepted, NET_PEER_CONNECTED);
            if (!net_peer_id_is_valid(id)) {
                (void)net_ws_conn_close(accepted, 1013, "server full");
                net_ws_conn_destroy(accepted);
            }
        }
    }

    for (u32 i = 0; i < t->max_peers; ++i) {
        WS_T_PEER* p = &t->peers[i];
        if (!p->occupied || !p->conn) continue;

        net_ws_conn_poll(p->conn);
        NET_WS_STATE wst = net_ws_conn_state(p->conn);
        if (wst == NET_WS_STATE_OPEN) {
            p->state = NET_PEER_CONNECTED;
            if (t->ping_interval_s > 0.0 && now_s - p->last_ping_s >= t->ping_interval_s) {
                (void)net_ws_conn_send_ping(p->conn, 0, 0);
                p->last_ping_s = now_s;
            }
        } else if (wst == NET_WS_STATE_CONNECTING) {
            p->state = NET_PEER_CONNECTING;
        } else if (wst == NET_WS_STATE_CLOSING) {
            p->state = NET_PEER_DISCONNECTING;
        }

        // Drain any ready messages into the pre-allocated RX ring before releasing closed peers.
        while (t->rx_count < t->rx_capacity) {
            u8* dst = t->rx_payloads + (u64)t->rx_tail * (u64)t->max_packet_size;
            u32 msg_size = 0;
            NET_WS_MSG_TYPE msg_type = NET_WS_MSG_NONE;
            NET_WS_RESULT rr = net_ws_conn_recv(p->conn, dst, t->max_packet_size, &msg_size, &msg_type);
            if (rr == NET_WS_EMPTY) break;
            if (rr != NET_WS_OK) {
                t->stats.packets_dropped_rx++;
                continue;
            }
            if (msg_size > 0) {
                t->rx_slots[t->rx_tail].peer = (NET_PEER_ID){i, p->generation};
                t->rx_slots[t->rx_tail].size = msg_size;
                t->rx_tail = (t->rx_tail + 1U) % t->rx_capacity;
                t->rx_count++;
            }
        }

        if (wst == NET_WS_STATE_CLOSED) {
            ws_t_release_peer(t, i);
        }
    }
}

static NET_TRANSPORT_RESULT ws_t_send(void* ctx, NET_PEER_ID peer, const void* data, u32 size) {
    WS_TRANSPORT* t = (WS_TRANSPORT*)ctx;
    if (!data || size == 0) return NET_TRANSPORT_ERR_INVALID;
    if (size > t->max_packet_size) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }

    WS_T_PEER* p = ws_t_resolve(t, peer);
    if (!p || !p->conn) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    if (p->state == NET_PEER_CONNECTING) {
        return NET_TRANSPORT_WOULD_BLOCK;
    }
    if (p->state != NET_PEER_CONNECTED) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_DISCONNECTED;
    }

    NET_WS_RESULT sr = net_ws_conn_send(p->conn, NET_WS_MSG_BINARY, data, size);
    if (sr == NET_WS_ERR_NOT_OPEN) return NET_TRANSPORT_WOULD_BLOCK;
    if (sr == NET_WS_ERR_TOO_LARGE) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }
    if (sr != NET_WS_OK) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_IO;
    }

    t->stats.packets_sent++;
    t->stats.bytes_sent += (u64)size;
    return NET_TRANSPORT_OK;
}

static NET_TRANSPORT_RESULT ws_t_recv(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    WS_TRANSPORT* t = (WS_TRANSPORT*)ctx;
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    if (!out_data || capacity == 0) return NET_TRANSPORT_ERR_INVALID;
    if (t->rx_count == 0) return NET_TRANSPORT_EMPTY;

    WS_T_RX_SLOT slot = t->rx_slots[t->rx_head];
    const u8* src = t->rx_payloads + (u64)t->rx_head * (u64)t->max_packet_size;
    t->rx_head = (t->rx_head + 1U) % t->rx_capacity;
    t->rx_count--;

    if (slot.size > capacity) {
        if (out_size) *out_size = slot.size;
        t->stats.packets_dropped_rx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }
    if (slot.size > 0) memcpy(out_data, src, slot.size);
    if (out_size) *out_size = slot.size;
    if (out_peer) *out_peer = slot.peer;
    t->stats.packets_received++;
    t->stats.bytes_received += (u64)slot.size;
    return NET_TRANSPORT_OK;
}

static NET_PEER_STATE ws_t_peer_state(const void* ctx, NET_PEER_ID peer) {
    const WS_TRANSPORT* t = (const WS_TRANSPORT*)ctx;
    const WS_T_PEER* p = ws_t_resolve_const(t, peer);
    return p ? p->state : NET_PEER_DISCONNECTED;
}

static void ws_t_disconnect(void* ctx, NET_PEER_ID peer) {
    WS_TRANSPORT* t = (WS_TRANSPORT*)ctx;
    WS_T_PEER* p = ws_t_resolve(t, peer);
    if (!p) return;
    if (p->conn) {
        (void)net_ws_conn_close(p->conn, 1000, "disconnect");
        net_ws_conn_poll(p->conn);
    }
    ws_t_release_peer(t, peer.index);
}

static void ws_t_stats(const void* ctx, NET_TRANSPORT_STATS* out_stats) {
    const WS_TRANSPORT* t = (const WS_TRANSPORT*)ctx;
    *out_stats = t->stats;
    out_stats->active_peers = t->active_peers;
    out_stats->max_peers = t->max_peers;
}

static u32 ws_t_max_packet_size(const void* ctx) {
    const WS_TRANSPORT* t = (const WS_TRANSPORT*)ctx;
    return t->max_packet_size;
}

static void ws_t_shutdown(void* ctx) {
    WS_TRANSPORT* t = (WS_TRANSPORT*)ctx;
    if (!t) return;
    ALLOCATOR alloc = t->allocator;
    if (t->peers) {
        for (u32 i = 0; i < t->max_peers; ++i) {
            if (t->peers[i].conn) net_ws_conn_destroy(t->peers[i].conn);
        }
        allocator_free(&alloc, t->peers, (u64)t->max_peers * sizeof(WS_T_PEER));
    }
    if (t->server) net_ws_server_destroy(t->server);
    if (t->rx_slots) allocator_free(&alloc, t->rx_slots, (u64)t->rx_capacity * sizeof(WS_T_RX_SLOT));
    if (t->rx_payloads) allocator_free(&alloc, t->rx_payloads, (u64)t->rx_capacity * (u64)t->max_packet_size);
    allocator_free(&alloc, t, sizeof(WS_TRANSPORT));
}

static const NET_TRANSPORT_VTABLE ws_vtable = {
    .name = "ws",
    .poll = ws_t_poll,
    .send = ws_t_send,
    .recv = ws_t_recv,
    .peer_state = ws_t_peer_state,
    .disconnect = ws_t_disconnect,
    .shutdown = ws_t_shutdown,
    .stats = ws_t_stats,
    .max_packet_size = ws_t_max_packet_size,
};

b8 net_transport_ws_create(const NET_TRANSPORT_WS_CONFIG* config, NET_TRANSPORT* out_transport) {
    if (!out_transport) return false;
    *out_transport = (NET_TRANSPORT){0};

    u32 max_peers = (config && config->max_peers > 0) ? config->max_peers : WS_T_DEFAULT_MAX_PEERS;
    u32 rx_cap = (config && config->rx_queue_capacity > 0) ? config->rx_queue_capacity : WS_T_DEFAULT_RX_CAPACITY;
    u32 max_pkt = (config && config->max_packet_size > 0) ? config->max_packet_size : NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE;

    if (max_peers > (1U << 24) || rx_cap > (1U << 24) || max_pkt == 0 || max_pkt > (1U << 20)) {
        return false;
    }

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    WS_TRANSPORT* t = (WS_TRANSPORT*)allocator_allocate(&alloc, sizeof(WS_TRANSPORT), 16, MEMORY_TAG_NET);
    if (!t) return false;
    t->allocator = alloc;
    t->is_server = config ? config->is_server : false;
    t->tls_verify_mode = config ? config->tls_verify_mode : NET_TLS_VERIFY_DEFAULT;
    t->ca_pem = config ? config->ca_pem : 0;
    t->ca_pem_size = config ? config->ca_pem_size : 0;
    t->ca_file_path = config ? config->ca_file_path : 0;
    if (config && config->pinned_cert_sha256) {
        t->has_pin = true;
        memcpy(t->pinned_sha256, config->pinned_cert_sha256, 32);
    }
    t->ping_interval_s = config ? config->ping_interval_s : 0.0;
    t->max_peers = max_peers;
    t->rx_capacity = rx_cap;
    t->max_packet_size = max_pkt;
    t->stats.max_peers = max_peers;

    t->peers = (WS_T_PEER*)allocator_allocate(&alloc, (u64)max_peers * sizeof(WS_T_PEER), 16, MEMORY_TAG_NET);
    t->rx_slots = (WS_T_RX_SLOT*)allocator_allocate(&alloc, (u64)rx_cap * sizeof(WS_T_RX_SLOT), 16, MEMORY_TAG_NET);
    t->rx_payloads = (u8*)allocator_allocate(&alloc, (u64)rx_cap * (u64)max_pkt, 16, MEMORY_TAG_NET);
    if (!t->peers || !t->rx_slots || !t->rx_payloads) {
        ws_t_shutdown(t);
        return false;
    }
    for (u32 i = 0; i < max_peers; ++i) {
        t->peers[i].generation = 1U;
        t->peers[i].next_free = (i + 1U < max_peers) ? (i + 1U) : WS_T_FREE_NONE;
    }
    t->free_head = 0;

    if (t->is_server) {
        NET_WS_SERVER_CONFIG scfg = {0};
        scfg.bind_address = config->server_bind_address;
        scfg.reuse_address = config->reuse_address;
        scfg.use_tls = config->use_tls;
        scfg.cert_pem = config->cert_pem;
        scfg.cert_pem_size = config->cert_pem_size;
        scfg.key_pem = config->key_pem;
        scfg.key_pem_size = config->key_pem_size;
        scfg.max_pending_handshakes = max_peers;
        scfg.max_frame_bytes = max_pkt;
        scfg.max_message_bytes = max_pkt;
        scfg.allocator = alloc;
        t->server = net_ws_server_create(&scfg);
        if (!t->server) {
            ws_t_shutdown(t);
            return false;
        }
    }

    out_transport->vtable = &ws_vtable;
    out_transport->ctx = t;
    return true;
}

NET_PEER_ID net_transport_ws_connect(NET_TRANSPORT* transport, const char* url) {
    if (!transport || transport->vtable != &ws_vtable || !transport->ctx || !url) {
        return NET_PEER_ID_INVALID;
    }
    WS_TRANSPORT* t = (WS_TRANSPORT*)transport->ctx;
    if (t->is_server || t->free_head == WS_T_FREE_NONE) return NET_PEER_ID_INVALID;

    NET_WS_CLIENT_CONFIG ccfg = {0};
    ccfg.url = url;
    ccfg.max_frame_bytes = t->max_packet_size;
    ccfg.max_message_bytes = t->max_packet_size;
    ccfg.tls_verify_mode = t->tls_verify_mode;
    ccfg.ca_pem = t->ca_pem;
    ccfg.ca_pem_size = t->ca_pem_size;
    ccfg.ca_file_path = t->ca_file_path;
    ccfg.pinned_cert_sha256 = t->has_pin ? t->pinned_sha256 : 0;
    ccfg.allocator = t->allocator;

    NET_WS_CONN* conn = net_ws_client_connect(&ccfg);
    if (!conn) return NET_PEER_ID_INVALID;

    NET_WS_STATE wst = net_ws_conn_state(conn);
    if (wst == NET_WS_STATE_CLOSED) {
        net_ws_conn_destroy(conn);
        return NET_PEER_ID_INVALID;
    }
    return ws_t_alloc_peer(t, conn, wst == NET_WS_STATE_OPEN ? NET_PEER_CONNECTED : NET_PEER_CONNECTING);
}

NET_ADDRESS net_transport_ws_local_address(const NET_TRANSPORT* transport) {
    if (!transport || transport->vtable != &ws_vtable || !transport->ctx) {
        return (NET_ADDRESS){0};
    }
    const WS_TRANSPORT* t = (const WS_TRANSPORT*)transport->ctx;
    return t->server ? net_ws_server_local_address(t->server) : (NET_ADDRESS){0};
}

u32 net_transport_ws_peer_count(const NET_TRANSPORT* transport) {
    if (!transport || transport->vtable != &ws_vtable || !transport->ctx) {
        return 0;
    }
    const WS_TRANSPORT* t = (const WS_TRANSPORT*)transport->ctx;
    return t->active_peers;
}

#endif  // !YNET_DISABLED
