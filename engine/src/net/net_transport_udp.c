#include "net/net_transport_udp.h"

#if defined(YNET_DISABLED) || defined(YPLATFORM_WEB)

b8 net_transport_udp_create(const NET_TRANSPORT_UDP_CONFIG* config, NET_TRANSPORT* out_transport) {
    (void)config;
    if (out_transport) *out_transport = (NET_TRANSPORT){0};
    return false;
}

NET_PEER_ID net_transport_udp_add_peer(NET_TRANSPORT* transport, const NET_ADDRESS* address) {
    (void)transport;
    (void)address;
    return NET_PEER_ID_INVALID;
}

b8 net_transport_udp_peer_address(const NET_TRANSPORT* transport, NET_PEER_ID peer, NET_ADDRESS* out_address) {
    (void)transport;
    (void)peer;
    if (out_address) *out_address = (NET_ADDRESS){0};
    return false;
}

NET_ADDRESS net_transport_udp_local_address(const NET_TRANSPORT* transport) {
    (void)transport;
    return (NET_ADDRESS){0};
}

b8 net_transport_udp_wait_readable(NET_TRANSPORT* transport, u32 timeout_ms) {
    (void)transport;
    (void)timeout_ms;
    return false;
}

#else

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define UDP_DEFAULT_MAX_PEERS 64U
#define UDP_DEFAULT_RX_CAPACITY 256U
#define UDP_HASH_EMPTY 0xFFFFFFFFU

typedef struct UDP_PEER {
    NET_ADDRESS address;
    u32 generation;
    u32 next_free;
    f64 last_activity_s;
    NET_PEER_STATE state;
    b8 occupied;
} UDP_PEER;

typedef struct UDP_RX_SLOT {
    NET_PEER_ID peer;
    u32 size;
} UDP_RX_SLOT;

typedef struct UDP_TRANSPORT {
    ALLOCATOR allocator;
    NET_SOCKET sock;
    UDP_PEER* peers;
    u32* hash_slots;
    UDP_RX_SLOT* rx_slots;
    u8* rx_payloads;
    u32 max_peers;
    u32 hash_capacity;
    u32 hash_mask;
    u32 rx_capacity;
    u32 max_packet_size;
    u32 free_head;
    u32 active_peers;
    u32 rx_head;
    u32 rx_tail;
    u32 rx_count;
    f64 now_s;
    b8 accept_unknown_peers;
    NET_TRANSPORT_STATS stats;
} UDP_TRANSPORT;

static u32 next_pow2_u32(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

static u32 hash_find_peer(const UDP_TRANSPORT* t, const NET_ADDRESS* norm_addr) {
    u64 h = net_address_hash(norm_addr);
    u32 slot = (u32)h & t->hash_mask;
    for (u32 i = 0; i < t->hash_capacity; ++i) {
        u32 idx = t->hash_slots[slot];
        if (idx == UDP_HASH_EMPTY) return UDP_HASH_EMPTY;
        if (net_address_equals(&t->peers[idx].address, norm_addr)) return idx;
        slot = (slot + 1U) & t->hash_mask;
    }
    return UDP_HASH_EMPTY;
}

static void hash_insert_peer(UDP_TRANSPORT* t, u32 peer_index) {
    u64 h = net_address_hash(&t->peers[peer_index].address);
    u32 slot = (u32)h & t->hash_mask;
    for (u32 i = 0; i < t->hash_capacity; ++i) {
        if (t->hash_slots[slot] == UDP_HASH_EMPTY) {
            t->hash_slots[slot] = peer_index;
            return;
        }
        slot = (slot + 1U) & t->hash_mask;
    }
}

// Backward-shift deletion keeps probe chains contiguous with zero tombstones.
static void hash_remove_peer(UDP_TRANSPORT* t, const NET_ADDRESS* norm_addr) {
    u64 h = net_address_hash(norm_addr);
    u32 slot = (u32)h & t->hash_mask;
    u32 found = UDP_HASH_EMPTY;

    for (u32 i = 0; i < t->hash_capacity; ++i) {
        u32 idx = t->hash_slots[slot];
        if (idx == UDP_HASH_EMPTY) return;
        if (net_address_equals(&t->peers[idx].address, norm_addr)) {
            found = slot;
            break;
        }
        slot = (slot + 1U) & t->hash_mask;
    }
    if (found == UDP_HASH_EMPTY) return;

    u32 empty = found;
    u32 cur = (empty + 1U) & t->hash_mask;
    while (t->hash_slots[cur] != UDP_HASH_EMPTY) {
        u32 idx = t->hash_slots[cur];
        u32 home = (u32)net_address_hash(&t->peers[idx].address) & t->hash_mask;
        // Move entry into `empty` if `empty` lies cyclically within [home, cur).
        b8 should_move;
        if (cur >= empty) {
            should_move = (home <= empty || home > cur);
        } else {
            should_move = (home <= empty && home > cur);
        }
        if (should_move) {
            t->hash_slots[empty] = idx;
            empty = cur;
        }
        cur = (cur + 1U) & t->hash_mask;
    }
    t->hash_slots[empty] = UDP_HASH_EMPTY;
}

static NET_PEER_ID peer_insert_or_get(UDP_TRANSPORT* t, const NET_ADDRESS* addr) {
    NET_ADDRESS norm = net_address_normalize(*addr);
    if (!net_address_is_valid(&norm)) return NET_PEER_ID_INVALID;

    u32 existing = hash_find_peer(t, &norm);
    if (existing != UDP_HASH_EMPTY) {
        UDP_PEER* p = &t->peers[existing];
        p->last_activity_s = t->now_s;
        return (NET_PEER_ID){existing, p->generation};
    }

    if (t->free_head == UDP_HASH_EMPTY) return NET_PEER_ID_INVALID;

    u32 idx = t->free_head;
    UDP_PEER* p = &t->peers[idx];
    t->free_head = p->next_free;
    p->address = norm;
    p->last_activity_s = t->now_s;
    p->state = NET_PEER_CONNECTED;
    p->occupied = true;
    p->next_free = UDP_HASH_EMPTY;
    if (p->generation == 0) p->generation = 1U;
    hash_insert_peer(t, idx);
    t->active_peers++;
    t->stats.active_peers = t->active_peers;
    return (NET_PEER_ID){idx, p->generation};
}

static UDP_PEER* peer_resolve(UDP_TRANSPORT* t, NET_PEER_ID id) {
    if (!net_peer_id_is_valid(id) || id.index >= t->max_peers) return 0;
    UDP_PEER* p = &t->peers[id.index];
    if (!p->occupied || p->generation != id.generation) return 0;
    return p;
}

static const UDP_PEER* peer_resolve_const(const UDP_TRANSPORT* t, NET_PEER_ID id) {
    if (!net_peer_id_is_valid(id) || id.index >= t->max_peers) return 0;
    const UDP_PEER* p = &t->peers[id.index];
    if (!p->occupied || p->generation != id.generation) return 0;
    return p;
}

static void udp_poll(void* ctx, f64 now_s) {
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)ctx;
    t->now_s = now_s;

    while (t->rx_count < t->rx_capacity) {
        u8* dst = t->rx_payloads + (u64)t->rx_tail * (u64)t->max_packet_size;
        u32 received = 0;
        NET_ADDRESS from = {0};
        NET_SOCKET_RESULT res = net_socket_recv_from(&t->sock, dst, t->max_packet_size, &received, &from);
        if (res == NET_SOCKET_WOULD_BLOCK) {
            break;
        }
        if (res == NET_SOCKET_ERR_CONN_RESET) {
            continue;
        }
        if (res != NET_SOCKET_OK) {
            t->stats.packets_dropped_rx++;
            break;
        }

        NET_ADDRESS norm = net_address_normalize(from);
        u32 peer_idx = hash_find_peer(t, &norm);
        NET_PEER_ID peer_id = NET_PEER_ID_INVALID;
        if (peer_idx != UDP_HASH_EMPTY) {
            t->peers[peer_idx].last_activity_s = now_s;
            peer_id = (NET_PEER_ID){peer_idx, t->peers[peer_idx].generation};
        } else if (t->accept_unknown_peers) {
            peer_id = peer_insert_or_get(t, &norm);
        }

        if (!net_peer_id_is_valid(peer_id)) {
            t->stats.packets_dropped_rx++;
            continue;
        }

        t->rx_slots[t->rx_tail].peer = peer_id;
        t->rx_slots[t->rx_tail].size = received;
        t->rx_tail = (t->rx_tail + 1U) % t->rx_capacity;
        t->rx_count++;
    }
}

static NET_TRANSPORT_RESULT udp_send(void* ctx, NET_PEER_ID peer, const void* data, u32 size) {
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)ctx;
    if (!data || size == 0) return NET_TRANSPORT_ERR_INVALID;
    if (size > t->max_packet_size) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }

    UDP_PEER* p = peer_resolve(t, peer);
    if (!p) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    if (p->state != NET_PEER_CONNECTED) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_DISCONNECTED;
    }

    u32 sent = 0;
    NET_SOCKET_RESULT res = net_socket_send_to(&t->sock, &p->address, data, size, &sent);
    if (res == NET_SOCKET_WOULD_BLOCK) {
        return NET_TRANSPORT_WOULD_BLOCK;
    }
    if (res == NET_SOCKET_ERR_MSG_TOO_LARGE) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }
    if (res != NET_SOCKET_OK || sent != size) {
        t->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_IO;
    }

    p->last_activity_s = t->now_s;
    t->stats.packets_sent++;
    t->stats.bytes_sent += (u64)sent;
    return NET_TRANSPORT_OK;
}

static NET_TRANSPORT_RESULT udp_recv(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)ctx;
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    if (!out_data || capacity == 0) return NET_TRANSPORT_ERR_INVALID;

    if (t->rx_count == 0) {
        return NET_TRANSPORT_EMPTY;
    }

    UDP_RX_SLOT slot = t->rx_slots[t->rx_head];
    const u8* src = t->rx_payloads + (u64)t->rx_head * (u64)t->max_packet_size;
    t->rx_head = (t->rx_head + 1U) % t->rx_capacity;
    t->rx_count--;

    if (slot.size > capacity) {
        if (out_size) *out_size = slot.size;
        t->stats.packets_dropped_rx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }

    if (slot.size > 0) {
        memcpy(out_data, src, (size_t)slot.size);
    }
    if (out_size) *out_size = slot.size;
    if (out_peer) *out_peer = slot.peer;
    t->stats.packets_received++;
    t->stats.bytes_received += (u64)slot.size;
    return NET_TRANSPORT_OK;
}

static NET_PEER_STATE udp_peer_state(const void* ctx, NET_PEER_ID peer) {
    const UDP_TRANSPORT* t = (const UDP_TRANSPORT*)ctx;
    const UDP_PEER* p = peer_resolve_const(t, peer);
    return p ? p->state : NET_PEER_DISCONNECTED;
}

static void udp_disconnect(void* ctx, NET_PEER_ID peer) {
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)ctx;
    UDP_PEER* p = peer_resolve(t, peer);
    if (!p) return;

    hash_remove_peer(t, &p->address);
    p->occupied = false;
    p->state = NET_PEER_DISCONNECTED;
    p->address = (NET_ADDRESS){0};
    p->generation = (p->generation == UINT32_MAX) ? 1U : p->generation + 1U;
    p->next_free = t->free_head;
    t->free_head = peer.index;
    t->active_peers--;
    t->stats.active_peers = t->active_peers;
}

static void udp_stats(const void* ctx, NET_TRANSPORT_STATS* out_stats) {
    const UDP_TRANSPORT* t = (const UDP_TRANSPORT*)ctx;
    *out_stats = t->stats;
    out_stats->active_peers = t->active_peers;
    out_stats->max_peers = t->max_peers;
}

static u32 udp_max_packet_size(const void* ctx) {
    const UDP_TRANSPORT* t = (const UDP_TRANSPORT*)ctx;
    return t->max_packet_size;
}

static void udp_free_buffers(UDP_TRANSPORT* t) {
    ALLOCATOR alloc = t->allocator;
    u64 peers_bytes = (u64)t->max_peers * sizeof(UDP_PEER);
    u64 hash_bytes = (u64)t->hash_capacity * sizeof(u32);
    u64 rx_slots_bytes = (u64)t->rx_capacity * sizeof(UDP_RX_SLOT);
    u64 rx_payload_bytes = (u64)t->rx_capacity * (u64)t->max_packet_size;
    if (t->rx_payloads) allocator_free(&alloc, t->rx_payloads, rx_payload_bytes);
    if (t->rx_slots) allocator_free(&alloc, t->rx_slots, rx_slots_bytes);
    if (t->hash_slots) allocator_free(&alloc, t->hash_slots, hash_bytes);
    if (t->peers) allocator_free(&alloc, t->peers, peers_bytes);
    allocator_free(&alloc, t, sizeof(UDP_TRANSPORT));
}

static void udp_shutdown(void* ctx) {
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)ctx;
    if (!t) return;
    net_socket_close(&t->sock);
    udp_free_buffers(t);
}

static const NET_TRANSPORT_VTABLE udp_vtable = {
    .name = "udp",
    .poll = udp_poll,
    .send = udp_send,
    .recv = udp_recv,
    .peer_state = udp_peer_state,
    .disconnect = udp_disconnect,
    .shutdown = udp_shutdown,
    .stats = udp_stats,
    .max_packet_size = udp_max_packet_size,
};

b8 net_transport_udp_create(const NET_TRANSPORT_UDP_CONFIG* config, NET_TRANSPORT* out_transport) {
    if (!out_transport) return false;
    *out_transport = (NET_TRANSPORT){0};

    u32 max_peers = (config && config->max_peers > 0) ? config->max_peers : UDP_DEFAULT_MAX_PEERS;
    u32 rx_cap = (config && config->rx_queue_capacity > 0) ? config->rx_queue_capacity : UDP_DEFAULT_RX_CAPACITY;
    u32 max_pkt = (config && config->max_packet_size > 0) ? config->max_packet_size : NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE;

    if (max_peers > (1U << 24) || rx_cap > (1U << 24) || max_pkt == 0 || max_pkt > (1U << 20)) {
        return false;
    }

    u32 hash_cap = next_pow2_u32(max_peers * 2U);
    if (hash_cap < 8U) hash_cap = 8U;

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    UDP_TRANSPORT* t = (UDP_TRANSPORT*)allocator_allocate(&alloc, sizeof(UDP_TRANSPORT), 16, MEMORY_TAG_NET);
    if (!t) return false;

    t->allocator = alloc;
    t->max_peers = max_peers;
    t->hash_capacity = hash_cap;
    t->hash_mask = hash_cap - 1U;
    t->rx_capacity = rx_cap;
    t->max_packet_size = max_pkt;
    t->accept_unknown_peers = config ? config->accept_unknown_peers : false;
    t->sock.handle = NET_SOCKET_INVALID_HANDLE;
    t->stats.max_peers = max_peers;

    u64 peers_bytes = (u64)max_peers * sizeof(UDP_PEER);
    u64 hash_bytes = (u64)hash_cap * sizeof(u32);
    u64 rx_slots_bytes = (u64)rx_cap * sizeof(UDP_RX_SLOT);
    u64 rx_payload_bytes = (u64)rx_cap * (u64)max_pkt;

    t->peers = (UDP_PEER*)allocator_allocate(&alloc, peers_bytes, 16, MEMORY_TAG_NET);
    t->hash_slots = (u32*)allocator_allocate(&alloc, hash_bytes, 16, MEMORY_TAG_NET);
    t->rx_slots = (UDP_RX_SLOT*)allocator_allocate(&alloc, rx_slots_bytes, 16, MEMORY_TAG_NET);
    t->rx_payloads = (u8*)allocator_allocate(&alloc, rx_payload_bytes, 16, MEMORY_TAG_NET);
    if (!t->peers || !t->hash_slots || !t->rx_slots || !t->rx_payloads) {
        udp_free_buffers(t);
        return false;
    }

    for (u32 i = 0; i < hash_cap; ++i) {
        t->hash_slots[i] = UDP_HASH_EMPTY;
    }
    for (u32 i = 0; i < max_peers; ++i) {
        t->peers[i].generation = 1U;
        t->peers[i].next_free = (i + 1U < max_peers) ? (i + 1U) : UDP_HASH_EMPTY;
    }
    t->free_head = 0;

    NET_SOCKET_RESULT sock_res = net_socket_open(config ? &config->socket : 0, &t->sock);
    if (sock_res != NET_SOCKET_OK) {
        udp_free_buffers(t);
        return false;
    }

    out_transport->vtable = &udp_vtable;
    out_transport->ctx = t;
    return true;
}

NET_PEER_ID net_transport_udp_add_peer(NET_TRANSPORT* transport, const NET_ADDRESS* address) {
    if (!transport || transport->vtable != &udp_vtable || !transport->ctx || !address) {
        return NET_PEER_ID_INVALID;
    }
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)transport->ctx;
    return peer_insert_or_get(t, address);
}

b8 net_transport_udp_peer_address(const NET_TRANSPORT* transport, NET_PEER_ID peer, NET_ADDRESS* out_address) {
    if (out_address) *out_address = (NET_ADDRESS){0};
    if (!transport || transport->vtable != &udp_vtable || !transport->ctx || !out_address) {
        return false;
    }
    const UDP_TRANSPORT* t = (const UDP_TRANSPORT*)transport->ctx;
    const UDP_PEER* p = peer_resolve_const(t, peer);
    if (!p) return false;
    *out_address = p->address;
    return true;
}

NET_ADDRESS net_transport_udp_local_address(const NET_TRANSPORT* transport) {
    if (!transport || transport->vtable != &udp_vtable || !transport->ctx) {
        return (NET_ADDRESS){0};
    }
    const UDP_TRANSPORT* t = (const UDP_TRANSPORT*)transport->ctx;
    return net_socket_local_address(&t->sock);
}

b8 net_transport_udp_wait_readable(NET_TRANSPORT* transport, u32 timeout_ms) {
    if (!transport || transport->vtable != &udp_vtable || !transport->ctx) {
        return false;
    }
    UDP_TRANSPORT* t = (UDP_TRANSPORT*)transport->ctx;
    return net_socket_wait_readable(&t->sock, timeout_ms);
}

#endif
