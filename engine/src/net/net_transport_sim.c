#include "net/net_transport_sim.h"

#ifdef YNET_DISABLED

NET_SIM_NETWORK* net_sim_network_create(const NET_SIM_CONFIG* config) {
    (void)config;
    return 0;
}

void net_sim_network_destroy(NET_SIM_NETWORK* net) {
    (void)net;
}

b8 net_sim_network_add_endpoint(NET_SIM_NETWORK* net, u32* out_endpoint_index, NET_TRANSPORT* out_transport) {
    (void)net;
    if (out_endpoint_index) *out_endpoint_index = 0;
    if (out_transport) *out_transport = (NET_TRANSPORT){0};
    return false;
}

b8 net_sim_network_connect_peers(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, NET_PEER_ID* out_peer_b_on_a, NET_PEER_ID* out_peer_a_on_b) {
    (void)net;
    (void)ep_a;
    (void)ep_b;
    if (out_peer_b_on_a) *out_peer_b_on_a = NET_PEER_ID_INVALID;
    if (out_peer_a_on_b) *out_peer_a_on_b = NET_PEER_ID_INVALID;
    return false;
}

void net_sim_network_set_link(NET_SIM_NETWORK* net, u32 from_ep, u32 to_ep, const NET_SIM_LINK_CONFIG* config) {
    (void)net;
    (void)from_ep;
    (void)to_ep;
    (void)config;
}

void net_sim_network_set_link_both(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, const NET_SIM_LINK_CONFIG* config) {
    (void)net;
    (void)ep_a;
    (void)ep_b;
    (void)config;
}

void net_sim_network_advance(NET_SIM_NETWORK* net, f64 dt_s) {
    (void)net;
    (void)dt_s;
}

void net_sim_network_set_time(NET_SIM_NETWORK* net, f64 now_s) {
    (void)net;
    (void)now_s;
}

f64 net_sim_network_time(const NET_SIM_NETWORK* net) {
    (void)net;
    return 0.0;
}

void net_sim_network_stats(const NET_SIM_NETWORK* net, NET_SIM_STATS* out_stats) {
    (void)net;
    if (out_stats) *out_stats = (NET_SIM_STATS){0};
}

#else  // !YNET_DISABLED

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define SIM_DEFAULT_MAX_ENDPOINTS 8U
#define SIM_DEFAULT_MAX_INFLIGHT 1024U
#define SIM_DEFAULT_RX_CAPACITY 256U
#define SIM_DEFAULT_BURST_EXIT 0.25f
#define SIM_INVALID_INDEX 0xFFFFFFFFU

typedef struct SIM_PEER_SLOT {
    u32 remote_ep;
    u32 generation;
    NET_PEER_STATE state;
} SIM_PEER_SLOT;

typedef struct SIM_RX_SLOT {
    NET_PEER_ID peer;
    u32 size;
} SIM_RX_SLOT;

typedef struct SIM_ENDPOINT {
    NET_SIM_NETWORK* net;
    u32 index;
    b8 active;
    SIM_PEER_SLOT* peer_slots;
    SIM_RX_SLOT* rx_slots;
    u8* rx_payloads;
    u32 rx_head;
    u32 rx_tail;
    u32 rx_count;
    u32 active_peers;
    NET_TRANSPORT_STATS stats;
} SIM_ENDPOINT;

typedef struct SIM_LINK {
    NET_SIM_LINK_CONFIG cfg;
    b8 in_burst_loss;
    f64 next_tx_available_s;
    f64 last_deliver_time_s;
} SIM_LINK;

typedef struct SIM_INFLIGHT_PACKET {
    u32 src_ep;
    u32 dst_ep;
    NET_PEER_ID src_peer_on_dst;
    u32 size;
    f64 deliver_time_s;
    u64 seq_id;
} SIM_INFLIGHT_PACKET;

struct NET_SIM_NETWORK {
    ALLOCATOR allocator;
    u64 prng_state;
    f64 now_s;
    u64 next_seq_id;
    u32 max_endpoints;
    u32 max_inflight;
    u32 rx_capacity;
    u32 max_packet_size;
    u32 endpoint_count;
    NET_SIM_LINK_CONFIG default_link;

    SIM_ENDPOINT* endpoints;
    SIM_PEER_SLOT* all_peer_slots;
    SIM_RX_SLOT* all_rx_slots;
    u8* all_rx_payloads;
    SIM_LINK* links;

    SIM_INFLIGHT_PACKET* inflight;
    u8* inflight_payloads;
    u32* free_stack;
    u32 free_top;
    u32* heap;
    u32 heap_size;

    NET_SIM_STATS stats;
};

// Deterministic SplitMix64 PRNG (no global state, no rand()).
static u64 sim_rand_u64(NET_SIM_NETWORK* net) {
    net->prng_state += 0x9E3779B97F4A7C15ULL;
    u64 z = net->prng_state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static f64 sim_rand_f64(NET_SIM_NETWORK* net) {
    // Exact uniform value in [0.0, 1.0).
    return (f64)(sim_rand_u64(net) >> 11) * (1.0 / 9007199254740992.0);
}

static f32 sim_rand_f32(NET_SIM_NETWORK* net) {
    return (f32)sim_rand_f64(net);
}

static SIM_LINK* sim_link_get(NET_SIM_NETWORK* net, u32 from_ep, u32 to_ep) {
    return &net->links[(u64)from_ep * (u64)net->max_endpoints + (u64)to_ep];
}

static b8 sim_packet_before(const NET_SIM_NETWORK* net, u32 slot_a, u32 slot_b) {
    const SIM_INFLIGHT_PACKET* a = &net->inflight[slot_a];
    const SIM_INFLIGHT_PACKET* b = &net->inflight[slot_b];
    if (a->deliver_time_s != b->deliver_time_s) {
        return a->deliver_time_s < b->deliver_time_s;
    }
    return a->seq_id < b->seq_id;
}

static void sim_heap_push(NET_SIM_NETWORK* net, u32 slot) {
    u32 idx = net->heap_size++;
    net->heap[idx] = slot;
    while (idx > 0) {
        u32 parent = (idx - 1U) >> 1;
        if (!sim_packet_before(net, net->heap[idx], net->heap[parent])) break;
        u32 tmp = net->heap[idx];
        net->heap[idx] = net->heap[parent];
        net->heap[parent] = tmp;
        idx = parent;
    }
    if (net->heap_size > net->stats.inflight_peak) {
        net->stats.inflight_peak = net->heap_size;
    }
    net->stats.inflight_count = net->heap_size;
}

static u32 sim_heap_pop(NET_SIM_NETWORK* net) {
    u32 top = net->heap[0];
    u32 last = net->heap[--net->heap_size];
    if (net->heap_size > 0) {
        u32 idx = 0;
        net->heap[0] = last;
        for (;;) {
            u32 left = idx * 2U + 1U;
            u32 right = left + 1U;
            u32 smallest = idx;
            if (left < net->heap_size && sim_packet_before(net, net->heap[left], net->heap[smallest])) {
                smallest = left;
            }
            if (right < net->heap_size && sim_packet_before(net, net->heap[right], net->heap[smallest])) {
                smallest = right;
            }
            if (smallest == idx) break;
            u32 tmp = net->heap[idx];
            net->heap[idx] = net->heap[smallest];
            net->heap[smallest] = tmp;
            idx = smallest;
        }
    }
    net->stats.inflight_count = net->heap_size;
    return top;
}

static b8 sim_enqueue_inflight(NET_SIM_NETWORK* net, u32 src_ep, u32 dst_ep, NET_PEER_ID src_peer_on_dst, const void* data, u32 size, f64 deliver_time_s) {
    if (net->free_top == 0) {
        net->stats.packets_dropped_queue_full++;
        net->endpoints[src_ep].stats.packets_dropped_tx++;
        return false;
    }

    u32 slot = net->free_stack[--net->free_top];
    SIM_INFLIGHT_PACKET* pkt = &net->inflight[slot];
    pkt->src_ep = src_ep;
    pkt->dst_ep = dst_ep;
    pkt->src_peer_on_dst = src_peer_on_dst;
    pkt->size = size;
    pkt->deliver_time_s = deliver_time_s;
    pkt->seq_id = net->next_seq_id++;

    u8* dst_payload = net->inflight_payloads + (u64)slot * (u64)net->max_packet_size;
    memcpy(dst_payload, data, (size_t)size);
    sim_heap_push(net, slot);
    return true;
}

static void sim_deliver_due(NET_SIM_NETWORK* net, f64 target_time_s) {
    while (net->heap_size > 0) {
        u32 slot = net->heap[0];
        if (net->inflight[slot].deliver_time_s > target_time_s) break;
        slot = sim_heap_pop(net);
        SIM_INFLIGHT_PACKET pkt = net->inflight[slot];
        const u8* payload = net->inflight_payloads + (u64)slot * (u64)net->max_packet_size;

        if (pkt.dst_ep < net->max_endpoints && net->endpoints[pkt.dst_ep].active) {
            SIM_ENDPOINT* dst = &net->endpoints[pkt.dst_ep];
            NET_PEER_ID pid = pkt.src_peer_on_dst;
            b8 peer_ok = net_peer_id_is_valid(pid) &&
                         pid.index < net->max_endpoints &&
                         dst->peer_slots[pid.index].generation == pid.generation &&
                         dst->peer_slots[pid.index].state == NET_PEER_CONNECTED;
            if (!peer_ok) {
                dst->stats.packets_dropped_rx++;
            } else if (dst->rx_count >= net->rx_capacity) {
                dst->stats.packets_dropped_rx++;
                net->stats.packets_dropped_queue_full++;
            } else {
                u8* ring_dst = dst->rx_payloads + (u64)dst->rx_tail * (u64)net->max_packet_size;
                memcpy(ring_dst, payload, (size_t)pkt.size);
                dst->rx_slots[dst->rx_tail].peer = pid;
                dst->rx_slots[dst->rx_tail].size = pkt.size;
                dst->rx_tail = (dst->rx_tail + 1U) % net->rx_capacity;
                dst->rx_count++;
                net->stats.packets_delivered++;
            }
        }

        net->free_stack[net->free_top++] = slot;
    }
}

static NET_PEER_ID sim_find_peer_for_remote(const SIM_ENDPOINT* ep, u32 remote_ep) {
    if (remote_ep >= ep->net->max_endpoints) return NET_PEER_ID_INVALID;
    const SIM_PEER_SLOT* slot = &ep->peer_slots[remote_ep];
    if (slot->state != NET_PEER_CONNECTED || slot->generation == 0) return NET_PEER_ID_INVALID;
    return (NET_PEER_ID){remote_ep, slot->generation};
}

static void sim_ep_poll(void* ctx, f64 now_s) {
    SIM_ENDPOINT* ep = (SIM_ENDPOINT*)ctx;
    if (!ep || !ep->active) return;
    NET_SIM_NETWORK* net = ep->net;
    if (now_s > net->now_s) {
        net->now_s = now_s;
    }
    sim_deliver_due(net, net->now_s);
}

static NET_TRANSPORT_RESULT sim_ep_send(void* ctx, NET_PEER_ID peer, const void* data, u32 size) {
    SIM_ENDPOINT* ep = (SIM_ENDPOINT*)ctx;
    if (!ep || !ep->active || !data || size == 0) return NET_TRANSPORT_ERR_INVALID;
    NET_SIM_NETWORK* net = ep->net;

    if (size > net->max_packet_size) {
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }
    if (!net_peer_id_is_valid(peer) || peer.index >= net->max_endpoints) {
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    SIM_PEER_SLOT* slot = &ep->peer_slots[peer.index];
    if (slot->generation != peer.generation) {
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    if (slot->state != NET_PEER_CONNECTED) {
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_DISCONNECTED;
    }

    u32 dst_ep = slot->remote_ep;
    if (dst_ep >= net->max_endpoints || !net->endpoints[dst_ep].active) {
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_ERR_DISCONNECTED;
    }

    ep->stats.packets_sent++;
    ep->stats.bytes_sent += (u64)size;
    net->stats.packets_sent++;

    SIM_LINK* link = sim_link_get(net, ep->index, dst_ep);

    // 1. Disconnected blackhole.
    if (link->cfg.disconnected) {
        net->stats.packets_dropped_disconnected++;
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_OK;
    }

    // 2. Gilbert-Elliott burst loss state machine.
    if (link->in_burst_loss) {
        f32 exit_p = (link->cfg.burst_loss_exit > 0.0f) ? link->cfg.burst_loss_exit : SIM_DEFAULT_BURST_EXIT;
        if (sim_rand_f32(net) < exit_p) {
            link->in_burst_loss = false;
        } else {
            net->stats.packets_dropped_burst++;
            ep->stats.packets_dropped_tx++;
            return NET_TRANSPORT_OK;
        }
    } else if (link->cfg.burst_loss_enter > 0.0f && sim_rand_f32(net) < link->cfg.burst_loss_enter) {
        link->in_burst_loss = true;
        net->stats.packets_dropped_burst++;
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_OK;
    }

    // 3. Independent uniform packet loss.
    if (link->cfg.packet_loss_chance > 0.0f && sim_rand_f32(net) < link->cfg.packet_loss_chance) {
        net->stats.packets_dropped_loss++;
        ep->stats.packets_dropped_tx++;
        return NET_TRANSPORT_OK;
    }

    // 4. Bandwidth cap serialization + tail-drop queue.
    f64 tx_done = net->now_s;
    if (link->cfg.bandwidth_bytes_per_s > 0U) {
        f64 tx_start = (link->next_tx_available_s > net->now_s) ? link->next_tx_available_s : net->now_s;
        f64 queued_bytes = (tx_start - net->now_s) * (f64)link->cfg.bandwidth_bytes_per_s;
        // Small tolerance prevents IEEE 754 rounding (e.g. 3 * 0.05 * 10000 = 1500.0000000000002) from dropping exact queue fills.
        if (link->cfg.max_queue_bytes > 0U && queued_bytes + (f64)size > (f64)link->cfg.max_queue_bytes + 1e-6) {
            net->stats.packets_dropped_bandwidth++;
            ep->stats.packets_dropped_tx++;
            return NET_TRANSPORT_OK;
        }
        tx_done = tx_start + (f64)size / (f64)link->cfg.bandwidth_bytes_per_s;
        link->next_tx_available_s = tx_done;
    }

    // 5. Latency + jitter + optional reordering.
    f64 jitter = link->cfg.jitter_s > 0.0 ? (sim_rand_f64(net) * 2.0 - 1.0) * link->cfg.jitter_s : 0.0;
    f64 delay = (link->cfg.latency_s > 0.0 ? link->cfg.latency_s : 0.0) + jitter;
    if (delay < 0.0) delay = 0.0;
    f64 deliver_time = tx_done + delay;

    b8 reordered = false;
    if (link->cfg.reorder_chance > 0.0f && sim_rand_f32(net) < link->cfg.reorder_chance) {
        f64 extra = link->cfg.reorder_delay_s > 0.0 ? link->cfg.reorder_delay_s : (0.010 + sim_rand_f64(net) * 0.020);
        deliver_time += extra;
        reordered = true;
        net->stats.packets_reordered++;
    } else if (link->cfg.reorder_chance <= 0.0f && deliver_time < link->last_deliver_time_s) {
        deliver_time = link->last_deliver_time_s;
    }

    if (!reordered && deliver_time > link->last_deliver_time_s) {
        link->last_deliver_time_s = deliver_time;
    }

    NET_PEER_ID src_peer_on_dst = sim_find_peer_for_remote(&net->endpoints[dst_ep], ep->index);
    if (!sim_enqueue_inflight(net, ep->index, dst_ep, src_peer_on_dst, data, size, deliver_time)) {
        return NET_TRANSPORT_OK;
    }

    // 6. Optional packet duplication.
    if (link->cfg.duplicate_chance > 0.0f && sim_rand_f32(net) < link->cfg.duplicate_chance) {
        f64 dup_time = deliver_time + 0.001 + sim_rand_f64(net) * 0.005;
        if (sim_enqueue_inflight(net, ep->index, dst_ep, src_peer_on_dst, data, size, dup_time)) {
            net->stats.packets_duplicated++;
        }
    }

    return NET_TRANSPORT_OK;
}

static NET_TRANSPORT_RESULT sim_ep_recv(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    SIM_ENDPOINT* ep = (SIM_ENDPOINT*)ctx;
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    if (!ep || !ep->active || !out_data || capacity == 0) return NET_TRANSPORT_ERR_INVALID;

    if (ep->rx_count == 0) return NET_TRANSPORT_EMPTY;

    SIM_RX_SLOT slot = ep->rx_slots[ep->rx_head];
    const u8* src = ep->rx_payloads + (u64)ep->rx_head * (u64)ep->net->max_packet_size;
    ep->rx_head = (ep->rx_head + 1U) % ep->net->rx_capacity;
    ep->rx_count--;

    if (slot.size > capacity) {
        if (out_size) *out_size = slot.size;
        ep->stats.packets_dropped_rx++;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }

    memcpy(out_data, src, (size_t)slot.size);
    if (out_size) *out_size = slot.size;
    if (out_peer) *out_peer = slot.peer;
    ep->stats.packets_received++;
    ep->stats.bytes_received += (u64)slot.size;
    return NET_TRANSPORT_OK;
}

static NET_PEER_STATE sim_ep_peer_state(const void* ctx, NET_PEER_ID peer) {
    const SIM_ENDPOINT* ep = (const SIM_ENDPOINT*)ctx;
    if (!ep || !ep->active || !net_peer_id_is_valid(peer) || peer.index >= ep->net->max_endpoints) {
        return NET_PEER_DISCONNECTED;
    }
    const SIM_PEER_SLOT* slot = &ep->peer_slots[peer.index];
    if (slot->generation != peer.generation) return NET_PEER_DISCONNECTED;
    return slot->state;
}

static void sim_ep_disconnect(void* ctx, NET_PEER_ID peer) {
    SIM_ENDPOINT* ep = (SIM_ENDPOINT*)ctx;
    if (!ep || !ep->active || !net_peer_id_is_valid(peer) || peer.index >= ep->net->max_endpoints) {
        return;
    }
    SIM_PEER_SLOT* slot = &ep->peer_slots[peer.index];
    if (slot->generation != peer.generation || slot->state == NET_PEER_DISCONNECTED) return;

    slot->state = NET_PEER_DISCONNECTED;
    slot->generation = (slot->generation == UINT32_MAX) ? 1U : slot->generation + 1U;
    if (ep->active_peers > 0) ep->active_peers--;
    ep->stats.active_peers = ep->active_peers;
}

static void sim_ep_shutdown(void* ctx) {
    SIM_ENDPOINT* ep = (SIM_ENDPOINT*)ctx;
    if (!ep || !ep->active) return;
    for (u32 i = 0; i < ep->net->max_endpoints; ++i) {
        if (ep->peer_slots[i].state != NET_PEER_DISCONNECTED) {
            ep->peer_slots[i].state = NET_PEER_DISCONNECTED;
            ep->peer_slots[i].generation = (ep->peer_slots[i].generation == UINT32_MAX) ? 1U : ep->peer_slots[i].generation + 1U;
        }
    }
    ep->active_peers = 0;
    ep->stats.active_peers = 0;
    ep->rx_head = 0;
    ep->rx_tail = 0;
    ep->rx_count = 0;
    ep->active = false;
}

static void sim_ep_stats(const void* ctx, NET_TRANSPORT_STATS* out_stats) {
    const SIM_ENDPOINT* ep = (const SIM_ENDPOINT*)ctx;
    *out_stats = ep->stats;
    out_stats->active_peers = ep->active_peers;
    out_stats->max_peers = ep->net->max_endpoints;
}

static u32 sim_ep_max_packet_size(const void* ctx) {
    const SIM_ENDPOINT* ep = (const SIM_ENDPOINT*)ctx;
    return ep->net->max_packet_size;
}

static const NET_TRANSPORT_VTABLE sim_vtable = {
    .name = "sim",
    .poll = sim_ep_poll,
    .send = sim_ep_send,
    .recv = sim_ep_recv,
    .peer_state = sim_ep_peer_state,
    .disconnect = sim_ep_disconnect,
    .shutdown = sim_ep_shutdown,
    .stats = sim_ep_stats,
    .max_packet_size = sim_ep_max_packet_size,
};

static void sim_free_network(NET_SIM_NETWORK* net) {
    if (!net) return;
    ALLOCATOR alloc = net->allocator;
    u64 ep_count = (u64)net->max_endpoints;
    u64 inf_count = (u64)net->max_inflight;
    u64 rx_cap = (u64)net->rx_capacity;
    u64 max_pkt = (u64)net->max_packet_size;

    if (net->heap) allocator_free(&alloc, net->heap, inf_count * sizeof(u32));
    if (net->free_stack) allocator_free(&alloc, net->free_stack, inf_count * sizeof(u32));
    if (net->inflight_payloads) allocator_free(&alloc, net->inflight_payloads, inf_count * max_pkt);
    if (net->inflight) allocator_free(&alloc, net->inflight, inf_count * sizeof(SIM_INFLIGHT_PACKET));
    if (net->links) allocator_free(&alloc, net->links, ep_count * ep_count * sizeof(SIM_LINK));
    if (net->all_rx_payloads) allocator_free(&alloc, net->all_rx_payloads, ep_count * rx_cap * max_pkt);
    if (net->all_rx_slots) allocator_free(&alloc, net->all_rx_slots, ep_count * rx_cap * sizeof(SIM_RX_SLOT));
    if (net->all_peer_slots) allocator_free(&alloc, net->all_peer_slots, ep_count * ep_count * sizeof(SIM_PEER_SLOT));
    if (net->endpoints) allocator_free(&alloc, net->endpoints, ep_count * sizeof(SIM_ENDPOINT));
    allocator_free(&alloc, net, sizeof(NET_SIM_NETWORK));
}

NET_SIM_NETWORK* net_sim_network_create(const NET_SIM_CONFIG* config) {
    u32 max_ep = (config && config->max_endpoints > 0) ? config->max_endpoints : SIM_DEFAULT_MAX_ENDPOINTS;
    u32 max_inf = (config && config->max_inflight_packets > 0) ? config->max_inflight_packets : SIM_DEFAULT_MAX_INFLIGHT;
    u32 rx_cap = (config && config->rx_queue_capacity > 0) ? config->rx_queue_capacity : SIM_DEFAULT_RX_CAPACITY;
    u32 max_pkt = (config && config->max_packet_size > 0) ? config->max_packet_size : NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE;

    if (max_ep == 0 || max_ep > 1024U || max_inf == 0 || max_inf > (1U << 24) || rx_cap == 0 || max_pkt == 0 || max_pkt > (1U << 20)) {
        return 0;
    }

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_SIM_NETWORK* net = (NET_SIM_NETWORK*)allocator_allocate(&alloc, sizeof(NET_SIM_NETWORK), 16, MEMORY_TAG_NET);
    if (!net) return 0;

    net->allocator = alloc;
    net->prng_state = (config && config->seed != 0) ? config->seed : 0x6A09E667F3BCC909ULL;
    net->max_endpoints = max_ep;
    net->max_inflight = max_inf;
    net->rx_capacity = rx_cap;
    net->max_packet_size = max_pkt;
    if (config) net->default_link = config->default_link;

    u64 ep_u64 = (u64)max_ep;
    u64 inf_u64 = (u64)max_inf;
    u64 rx_u64 = (u64)rx_cap;
    u64 pkt_u64 = (u64)max_pkt;

    net->endpoints = (SIM_ENDPOINT*)allocator_allocate(&alloc, ep_u64 * sizeof(SIM_ENDPOINT), 16, MEMORY_TAG_NET);
    net->all_peer_slots = (SIM_PEER_SLOT*)allocator_allocate(&alloc, ep_u64 * ep_u64 * sizeof(SIM_PEER_SLOT), 16, MEMORY_TAG_NET);
    net->all_rx_slots = (SIM_RX_SLOT*)allocator_allocate(&alloc, ep_u64 * rx_u64 * sizeof(SIM_RX_SLOT), 16, MEMORY_TAG_NET);
    net->all_rx_payloads = (u8*)allocator_allocate(&alloc, ep_u64 * rx_u64 * pkt_u64, 16, MEMORY_TAG_NET);
    net->links = (SIM_LINK*)allocator_allocate(&alloc, ep_u64 * ep_u64 * sizeof(SIM_LINK), 16, MEMORY_TAG_NET);
    net->inflight = (SIM_INFLIGHT_PACKET*)allocator_allocate(&alloc, inf_u64 * sizeof(SIM_INFLIGHT_PACKET), 16, MEMORY_TAG_NET);
    net->inflight_payloads = (u8*)allocator_allocate(&alloc, inf_u64 * pkt_u64, 16, MEMORY_TAG_NET);
    net->free_stack = (u32*)allocator_allocate(&alloc, inf_u64 * sizeof(u32), 16, MEMORY_TAG_NET);
    net->heap = (u32*)allocator_allocate(&alloc, inf_u64 * sizeof(u32), 16, MEMORY_TAG_NET);

    if (!net->endpoints || !net->all_peer_slots || !net->all_rx_slots || !net->all_rx_payloads ||
        !net->links || !net->inflight || !net->inflight_payloads || !net->free_stack || !net->heap) {
        sim_free_network(net);
        return 0;
    }

    for (u32 i = 0; i < max_ep; ++i) {
        SIM_ENDPOINT* ep = &net->endpoints[i];
        ep->net = net;
        ep->index = i;
        ep->active = false;
        ep->peer_slots = net->all_peer_slots + (u64)i * ep_u64;
        ep->rx_slots = net->all_rx_slots + (u64)i * rx_u64;
        ep->rx_payloads = net->all_rx_payloads + (u64)i * rx_u64 * pkt_u64;
        ep->stats.max_peers = max_ep;
        for (u32 p = 0; p < max_ep; ++p) {
            ep->peer_slots[p].remote_ep = p;
            ep->peer_slots[p].generation = 1U;
            ep->peer_slots[p].state = NET_PEER_DISCONNECTED;
        }
        for (u32 j = 0; j < max_ep; ++j) {
            sim_link_get(net, i, j)->cfg = net->default_link;
        }
    }

    for (u32 i = 0; i < max_inf; ++i) {
        net->free_stack[i] = max_inf - 1U - i;
    }
    net->free_top = max_inf;

    return net;
}

void net_sim_network_destroy(NET_SIM_NETWORK* net) {
    sim_free_network(net);
}

b8 net_sim_network_add_endpoint(NET_SIM_NETWORK* net, u32* out_endpoint_index, NET_TRANSPORT* out_transport) {
    if (out_endpoint_index) *out_endpoint_index = SIM_INVALID_INDEX;
    if (out_transport) *out_transport = (NET_TRANSPORT){0};
    if (!net || !out_transport) return false;

    for (u32 i = 0; i < net->max_endpoints; ++i) {
        if (!net->endpoints[i].active) {
            SIM_ENDPOINT* ep = &net->endpoints[i];
            ep->active = true;
            ep->rx_head = 0;
            ep->rx_tail = 0;
            ep->rx_count = 0;
            ep->active_peers = 0;
            ep->stats = (NET_TRANSPORT_STATS){.max_peers = net->max_endpoints};
            if (out_endpoint_index) *out_endpoint_index = i;
            out_transport->vtable = &sim_vtable;
            out_transport->ctx = ep;
            if (i + 1U > net->endpoint_count) net->endpoint_count = i + 1U;
            return true;
        }
    }
    return false;
}

b8 net_sim_network_connect_peers(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, NET_PEER_ID* out_peer_b_on_a, NET_PEER_ID* out_peer_a_on_b) {
    if (out_peer_b_on_a) *out_peer_b_on_a = NET_PEER_ID_INVALID;
    if (out_peer_a_on_b) *out_peer_a_on_b = NET_PEER_ID_INVALID;
    if (!net || ep_a >= net->max_endpoints || ep_b >= net->max_endpoints || ep_a == ep_b) return false;
    SIM_ENDPOINT* a = &net->endpoints[ep_a];
    SIM_ENDPOINT* b = &net->endpoints[ep_b];
    if (!a->active || !b->active) return false;

    SIM_PEER_SLOT* slot_b_on_a = &a->peer_slots[ep_b];
    if (slot_b_on_a->state == NET_PEER_DISCONNECTED) {
        if (slot_b_on_a->generation == 0) slot_b_on_a->generation = 1U;
        slot_b_on_a->state = NET_PEER_CONNECTED;
        a->active_peers++;
        a->stats.active_peers = a->active_peers;
    }

    SIM_PEER_SLOT* slot_a_on_b = &b->peer_slots[ep_a];
    if (slot_a_on_b->state == NET_PEER_DISCONNECTED) {
        if (slot_a_on_b->generation == 0) slot_a_on_b->generation = 1U;
        slot_a_on_b->state = NET_PEER_CONNECTED;
        b->active_peers++;
        b->stats.active_peers = b->active_peers;
    }

    if (out_peer_b_on_a) *out_peer_b_on_a = (NET_PEER_ID){ep_b, slot_b_on_a->generation};
    if (out_peer_a_on_b) *out_peer_a_on_b = (NET_PEER_ID){ep_a, slot_a_on_b->generation};
    return true;
}

void net_sim_network_set_link(NET_SIM_NETWORK* net, u32 from_ep, u32 to_ep, const NET_SIM_LINK_CONFIG* config) {
    if (!net || !config || from_ep >= net->max_endpoints || to_ep >= net->max_endpoints) return;
    SIM_LINK* link = sim_link_get(net, from_ep, to_ep);
    link->cfg = *config;
    link->in_burst_loss = false;
}

void net_sim_network_set_link_both(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, const NET_SIM_LINK_CONFIG* config) {
    net_sim_network_set_link(net, ep_a, ep_b, config);
    net_sim_network_set_link(net, ep_b, ep_a, config);
}

void net_sim_network_advance(NET_SIM_NETWORK* net, f64 dt_s) {
    if (!net) return;
    if (dt_s > 0.0) {
        net->now_s += dt_s;
    }
    sim_deliver_due(net, net->now_s);
}

void net_sim_network_set_time(NET_SIM_NETWORK* net, f64 now_s) {
    if (!net) return;
    if (now_s > net->now_s) {
        net->now_s = now_s;
    }
    sim_deliver_due(net, net->now_s);
}

f64 net_sim_network_time(const NET_SIM_NETWORK* net) {
    return net ? net->now_s : 0.0;
}

void net_sim_network_stats(const NET_SIM_NETWORK* net, NET_SIM_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = net ? net->stats : (NET_SIM_STATS){0};
}

#endif  // !YNET_DISABLED
