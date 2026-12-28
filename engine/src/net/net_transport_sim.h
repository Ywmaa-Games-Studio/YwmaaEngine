#pragma once

#include "memory/allocator.h"
#include "net/net_transport.h"

typedef struct NET_SIM_LINK_CONFIG {
    f64 latency_s;
    f64 jitter_s;
    f32 packet_loss_chance;
    f32 burst_loss_enter;
    f32 burst_loss_exit;  // 0 => default 0.25f
    f32 reorder_chance;
    f64 reorder_delay_s;
    f32 duplicate_chance;
    u32 bandwidth_bytes_per_s;  // 0 => unlimited
    u32 max_queue_bytes;        // 0 => unlimited (tail-drop when exceeded)
    b8 disconnected;
} NET_SIM_LINK_CONFIG;

typedef struct NET_SIM_CONFIG {
    u64 seed;
    u32 max_endpoints;        // 0 => default 8
    u32 max_inflight_packets; // 0 => default 1024
    u32 rx_queue_capacity;    // 0 => default 256
    u32 max_packet_size;      // 0 => default NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE (1400)
    NET_SIM_LINK_CONFIG default_link;
    ALLOCATOR allocator;      // Zero-initialized => engine heap with MEMORY_TAG_NET
} NET_SIM_CONFIG;

typedef struct NET_SIM_STATS {
    u64 packets_sent;
    u64 packets_delivered;
    u64 packets_dropped_loss;
    u64 packets_dropped_burst;
    u64 packets_dropped_bandwidth;
    u64 packets_dropped_disconnected;
    u64 packets_dropped_queue_full;
    u64 packets_duplicated;
    u64 packets_reordered;
    u32 inflight_count;
    u32 inflight_peak;
} NET_SIM_STATS;

typedef struct NET_SIM_NETWORK NET_SIM_NETWORK;

/** @brief Creates a deterministic in-memory simulated network with zero steady-state allocations. */
YAPI NET_SIM_NETWORK* net_sim_network_create(const NET_SIM_CONFIG* config);

/** @brief Destroys a simulated network and frees all pre-allocated buffers. */
YAPI void net_sim_network_destroy(NET_SIM_NETWORK* net);

/** @brief Allocates a simulated endpoint and returns its NET_TRANSPORT handle. */
YAPI b8 net_sim_network_add_endpoint(NET_SIM_NETWORK* net, u32* out_endpoint_index, NET_TRANSPORT* out_transport);

/** @brief Connects two endpoints bidirectionally, returning each peer's generational NET_PEER_ID on the other. */
YAPI b8 net_sim_network_connect_peers(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, NET_PEER_ID* out_peer_b_on_a, NET_PEER_ID* out_peer_a_on_b);

/** @brief Sets directional impairment parameters for packets travelling from from_ep to to_ep. */
YAPI void net_sim_network_set_link(NET_SIM_NETWORK* net, u32 from_ep, u32 to_ep, const NET_SIM_LINK_CONFIG* config);

/** @brief Sets symmetric impairment parameters for both directions between ep_a and ep_b. */
YAPI void net_sim_network_set_link_both(NET_SIM_NETWORK* net, u32 ep_a, u32 ep_b, const NET_SIM_LINK_CONFIG* config);

/** @brief Advances simulation time by dt_s (>= 0) and delivers all packets due at or before the new time. */
YAPI void net_sim_network_advance(NET_SIM_NETWORK* net, f64 dt_s);

/** @brief Advances simulation time to now_s (never moves backwards) and delivers due packets. */
YAPI void net_sim_network_set_time(NET_SIM_NETWORK* net, f64 now_s);

/** @brief Returns the current simulation clock in seconds. */
YAPI f64 net_sim_network_time(const NET_SIM_NETWORK* net);

/** @brief Copies aggregate simulator statistics. */
YAPI void net_sim_network_stats(const NET_SIM_NETWORK* net, NET_SIM_STATS* out_stats);
