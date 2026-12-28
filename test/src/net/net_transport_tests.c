#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <net/net_transport.h>
#include <net/net_transport_sim.h>
#include <net/net_transport_udp.h>

#include <string.h>

#ifndef YNET_DISABLED

static u8 should_loopback_udp_transport_with_zero_steady_state_allocs(void) {
    if (!net_sockets_available()) return BYPASS;

    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_TRANSPORT a = {0}, b = {0};
    NET_TRANSPORT_UDP_CONFIG cfg = {
        .socket = {.bind_address = net_address_loopback_v4(0)},
        .max_peers = 8U,
        .rx_queue_capacity = 64U,
        .max_packet_size = 1200U,
        .accept_unknown_peers = true,
    };
    expect_to_be_true(net_transport_udp_create(&cfg, &a));
    expect_to_be_true(net_transport_udp_create(&cfg, &b));
    expect_should_be(0, (i64)strcmp(net_transport_name(&a), "udp"));

    NET_ADDRESS addr_b = net_transport_udp_local_address(&b);
    NET_PEER_ID peer_b_on_a = net_transport_udp_add_peer(&a, &addr_b);
    expect_to_be_true(net_peer_id_is_valid(peer_b_on_a));
    expect_should_be(NET_PEER_CONNECTED, (i64)net_transport_peer_state(&a, peer_b_on_a));

    NET_ADDRESS queried = {0};
    expect_to_be_true(net_transport_udp_peer_address(&a, peer_b_on_a, &queried));
    expect_to_be_true(net_address_equals(&queried, &addr_b));

    // Lock the heap during steady-state packet exchange to prove zero allocations.
    memory_system_lock(true);

    for (u32 i = 0; i < 50U; ++i) {
        u32 payload = 0xA000U + i;
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, peer_b_on_a, &payload, sizeof(payload)));
        expect_to_be_true(net_transport_udp_wait_readable(&b, 1000U));
        net_transport_poll(&b, (f64)i * 0.01);

        u32 rx_val = 0, rx_size = 0;
        NET_PEER_ID from_peer = NET_PEER_ID_INVALID;
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_recv(&b, &rx_val, sizeof(rx_val), &rx_size, &from_peer));
        expect_should_be((i64)sizeof(payload), (i64)rx_size);
        expect_should_be((i64)payload, (i64)rx_val);
        expect_to_be_true(net_peer_id_is_valid(from_peer));

        u32 echo = rx_val ^ 0xFFFFU;
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&b, from_peer, &echo, sizeof(echo)));
        expect_to_be_true(net_transport_udp_wait_readable(&a, 1000U));
        net_transport_poll(&a, (f64)i * 0.01 + 0.005);

        u32 echo_rx = 0;
        NET_PEER_ID echo_from = NET_PEER_ID_INVALID;
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_recv(&a, &echo_rx, sizeof(echo_rx), &rx_size, &echo_from));
        expect_should_be((i64)echo, (i64)echo_rx);
        expect_to_be_true(net_peer_id_equals(echo_from, peer_b_on_a));
    }

    memory_system_lock(false);

    NET_TRANSPORT_STATS stats_a = {0}, stats_b = {0};
    net_transport_stats(&a, &stats_a);
    net_transport_stats(&b, &stats_b);
    expect_should_be(50, (i64)stats_a.packets_sent);
    expect_should_be(50, (i64)stats_a.packets_received);
    expect_should_be(50, (i64)stats_b.packets_sent);
    expect_should_be(50, (i64)stats_b.packets_received);

    net_transport_disconnect(&a, peer_b_on_a);
    expect_should_be(NET_PEER_DISCONNECTED, (i64)net_transport_peer_state(&a, peer_b_on_a));
    u8 dummy = 1;
    expect_should_be(NET_TRANSPORT_ERR_UNKNOWN_PEER, (i64)net_transport_send(&a, peer_b_on_a, &dummy, 1));

    net_transport_shutdown(&a);
    net_transport_shutdown(&b);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_transport_udp"));
    return true;
}

static u8 should_sim_deliver_mesh_and_reject_oversize(void) {
    NET_SIM_CONFIG cfg = {
        .seed = 42ULL,
        .max_endpoints = 4U,
        .max_inflight_packets = 64U,
        .rx_queue_capacity = 32U,
        .max_packet_size = 256U,
    };
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    expect_to_be_true(net != 0);

    NET_TRANSPORT ep[4];
    u32 idx[4];
    for (u32 i = 0; i < 4U; ++i) {
        expect_to_be_true(net_sim_network_add_endpoint(net, &idx[i], &ep[i]));
        expect_should_be(0, (i64)strcmp(net_transport_name(&ep[i]), "sim"));
    }

    NET_PEER_ID peers[4][4];
    memset(peers, 0, sizeof(peers));
    for (u32 i = 0; i < 4U; ++i) {
        for (u32 j = i + 1U; j < 4U; ++j) {
            expect_to_be_true(net_sim_network_connect_peers(net, idx[i], idx[j], &peers[i][j], &peers[j][i]));
        }
    }

    u8 big[300] = {0};
    expect_should_be(NET_TRANSPORT_ERR_TOO_LARGE, (i64)net_transport_send(&ep[0], peers[0][1], big, sizeof(big)));

    for (u32 i = 0; i < 4U; ++i) {
        for (u32 j = 0; j < 4U; ++j) {
            if (i == j) continue;
            u32 msg = (i << 8) | j;
            expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&ep[i], peers[i][j], &msg, sizeof(msg)));
        }
    }

    net_sim_network_advance(net, 0.0);
    for (u32 j = 0; j < 4U; ++j) {
        u32 received = 0;
        u32 val = 0, sz = 0;
        NET_PEER_ID from = NET_PEER_ID_INVALID;
        while (net_transport_recv(&ep[j], &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {
            expect_should_be(sizeof(u32), (i64)sz);
            expect_should_be((i64)j, (i64)(val & 0xFFU));
            received++;
        }
        expect_should_be(3, (i64)received);
    }

    net_transport_disconnect(&ep[0], peers[0][1]);
    expect_should_be(NET_PEER_DISCONNECTED, (i64)net_transport_peer_state(&ep[0], peers[0][1]));
    u32 x = 7;
    expect_should_be(NET_TRANSPORT_ERR_UNKNOWN_PEER, (i64)net_transport_send(&ep[0], peers[0][1], &x, sizeof(x)));

    net_sim_network_destroy(net);
    return true;
}

static u8 should_sim_enforce_latency_and_jitter_bounds(void) {
    NET_SIM_LINK_CONFIG link = {.latency_s = 0.050, .jitter_s = 0.015};
    NET_SIM_CONFIG cfg = {.seed = 1001ULL, .max_endpoints = 2U, .default_link = link};
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    NET_TRANSPORT a, b;
    u32 ea, eb;
    NET_PEER_ID pb, pa;
    expect_to_be_true(net_sim_network_add_endpoint(net, &ea, &a));
    expect_to_be_true(net_sim_network_add_endpoint(net, &eb, &b));
    expect_to_be_true(net_sim_network_connect_peers(net, ea, eb, &pb, &pa));

    f64 send_times[64];
    f64 recv_times[64];
    for (u32 i = 0; i < 64U; ++i) {
        send_times[i] = net_sim_network_time(net);
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, &i, sizeof(i)));
        net_sim_network_advance(net, 0.005);
        u32 val = 0, sz = 0;
        NET_PEER_ID from = NET_PEER_ID_INVALID;
        while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {
            recv_times[val] = net_sim_network_time(net);
        }
    }

    for (u32 step = 0; step < 30U; ++step) {
        net_sim_network_advance(net, 0.005);
        u32 val = 0, sz = 0;
        NET_PEER_ID from = NET_PEER_ID_INVALID;
        while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {
            recv_times[val] = net_sim_network_time(net);
        }
    }

    f64 min_d = 10.0, max_d = 0.0;
    for (u32 i = 0; i < 64U; ++i) {
        f64 d = recv_times[i] - send_times[i];
        expect_to_be_true(d >= 0.034);  // >= latency - jitter (with tick rounding tolerance)
        expect_to_be_true(d <= 0.075);  // <= latency + jitter + one 5ms step
        if (d < min_d) min_d = d;
        if (d > max_d) max_d = d;
    }
    expect_to_be_true(max_d > min_d + 0.005);  // Jitter actually varied delays.

    net_sim_network_destroy(net);
    return true;
}

static u8 should_sim_model_loss_and_burst_loss(void) {
    NET_SIM_LINK_CONFIG link = {.packet_loss_chance = 0.25f};
    NET_SIM_CONFIG cfg = {.seed = 7777ULL, .max_endpoints = 2U, .max_inflight_packets = 2048U, .rx_queue_capacity = 2048U, .default_link = link};
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    NET_TRANSPORT a, b;
    u32 ea, eb;
    NET_PEER_ID pb, pa;
    expect_to_be_true(net_sim_network_add_endpoint(net, &ea, &a));
    expect_to_be_true(net_sim_network_add_endpoint(net, &eb, &b));
    expect_to_be_true(net_sim_network_connect_peers(net, ea, eb, &pb, &pa));

    const u32 total = 1000U;
    for (u32 i = 0; i < total; ++i) {
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, &i, sizeof(i)));
    }
    net_sim_network_advance(net, 0.1);

    u32 received = 0, val = 0, sz = 0;
    NET_PEER_ID from = NET_PEER_ID_INVALID;
    while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) received++;
    expect_to_be_true(received >= 650U && received <= 850U);

    NET_SIM_STATS st = {0};
    net_sim_network_stats(net, &st);
    expect_should_be((i64)total, (i64)(received + st.packets_dropped_loss));

    // Burst loss test.
    NET_SIM_LINK_CONFIG burst = {.burst_loss_enter = 0.10f, .burst_loss_exit = 0.25f};
    net_sim_network_set_link(net, ea, eb, &burst);
    b8 seen[500] = {0};
    for (u32 i = 0; i < 500U; ++i) {
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, &i, sizeof(i)));
    }
    net_sim_network_advance(net, 0.1);
    while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {
        if (val < 500U) seen[val] = true;
    }

    u32 max_run = 0, cur_run = 0;
    for (u32 i = 0; i < 500U; ++i) {
        if (!seen[i]) {
            cur_run++;
            if (cur_run > max_run) max_run = cur_run;
        } else {
            cur_run = 0;
        }
    }
    net_sim_network_stats(net, &st);
    expect_to_be_true(st.packets_dropped_burst > 0U);
    expect_to_be_true(max_run >= 2U);

    net_sim_network_destroy(net);
    return true;
}

static u8 should_sim_reorder_and_duplicate_packets(void) {
    NET_SIM_LINK_CONFIG link = {
        .latency_s = 0.010,
        .reorder_chance = 0.35f,
        .reorder_delay_s = 0.040,
        .duplicate_chance = 0.25f,
    };
    NET_SIM_CONFIG cfg = {.seed = 9001ULL, .max_endpoints = 2U, .max_inflight_packets = 1024U, .rx_queue_capacity = 1024U, .default_link = link};
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    NET_TRANSPORT a, b;
    u32 ea, eb;
    NET_PEER_ID pb, pa;
    expect_to_be_true(net_sim_network_add_endpoint(net, &ea, &a));
    expect_to_be_true(net_sim_network_add_endpoint(net, &eb, &b));
    expect_to_be_true(net_sim_network_connect_peers(net, ea, eb, &pb, &pa));

    const u32 total = 200U;
    for (u32 i = 0; i < total; ++i) {
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, &i, sizeof(i)));
        net_sim_network_advance(net, 0.002);
    }
    net_sim_network_advance(net, 0.2);

    u32 counts[200] = {0};
    u32 received = 0, out_of_order = 0, duplicates = 0;
    u32 prev = 0, val = 0, sz = 0;
    b8 has_prev = false;
    NET_PEER_ID from = NET_PEER_ID_INVALID;
    while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {
        if (has_prev && val < prev) out_of_order++;
        prev = val;
        has_prev = true;
        if (val < total) {
            counts[val]++;
            if (counts[val] > 1U) duplicates++;
        }
        received++;
    }

    expect_to_be_true(out_of_order > 0U);
    expect_to_be_true(duplicates > 0U);
    expect_to_be_true(received > total);
    for (u32 i = 0; i < total; ++i) {
        expect_to_be_true(counts[i] >= 1U);
    }

    net_sim_network_destroy(net);
    return true;
}

static u8 should_sim_cap_bandwidth_and_tail_drop(void) {
    NET_SIM_LINK_CONFIG link = {
        .bandwidth_bytes_per_s = 10000U,
        .max_queue_bytes = 2000U,
    };
    NET_SIM_CONFIG cfg = {.seed = 31415ULL, .max_endpoints = 2U, .max_inflight_packets = 1024U, .rx_queue_capacity = 1024U, .default_link = link};
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    NET_TRANSPORT a, b;
    u32 ea, eb;
    NET_PEER_ID pb, pa;
    expect_to_be_true(net_sim_network_add_endpoint(net, &ea, &a));
    expect_to_be_true(net_sim_network_add_endpoint(net, &eb, &b));
    expect_to_be_true(net_sim_network_connect_peers(net, ea, eb, &pb, &pa));

    u8 pkt[500] = {0};
    // Burst of 10 x 500 B = 5000 B into a 2000 B queue => 6 dropped.
    for (u32 i = 0; i < 10U; ++i) {
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, pkt, sizeof(pkt)));
    }
    NET_SIM_STATS st = {0};
    net_sim_network_stats(net, &st);
    expect_should_be(6, (i64)st.packets_dropped_bandwidth);

    // At t = 0.05s, only 500 B can have serialized at 10,000 B/s.
    net_sim_network_advance(net, 0.05);
    u32 rx_bytes = 0, sz = 0;
    NET_PEER_ID from = NET_PEER_ID_INVALID;
    while (net_transport_recv(&b, pkt, sizeof(pkt), &sz, &from) == NET_TRANSPORT_OK) rx_bytes += sz;
    expect_should_be(500, (i64)rx_bytes);

    // After another 0.25s, the remaining 1500 B arrives.
    net_sim_network_advance(net, 0.25);
    while (net_transport_recv(&b, pkt, sizeof(pkt), &sz, &from) == NET_TRANSPORT_OK) rx_bytes += sz;
    expect_should_be(2000, (i64)rx_bytes);

    net_sim_network_destroy(net);
    return true;
}

static u64 run_deterministic_sim_transcript(u64 seed) {
    NET_SIM_LINK_CONFIG link = {
        .latency_s = 0.035,
        .jitter_s = 0.015,
        .packet_loss_chance = 0.12f,
        .burst_loss_enter = 0.02f,
        .burst_loss_exit = 0.30f,
        .reorder_chance = 0.15f,
        .reorder_delay_s = 0.025,
        .duplicate_chance = 0.10f,
        .bandwidth_bytes_per_s = 40000U,
        .max_queue_bytes = 8000U,
    };
    NET_SIM_CONFIG cfg = {
        .seed = seed,
        .max_endpoints = 4U,
        .max_inflight_packets = 1024U,
        .rx_queue_capacity = 256U,
        .max_packet_size = 128U,
        .default_link = link,
    };
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    NET_TRANSPORT ep[4];
    u32 idx[4];
    for (u32 i = 0; i < 4U; ++i) {
        (void)net_sim_network_add_endpoint(net, &idx[i], &ep[i]);
    }
    NET_PEER_ID peers[4][4];
    memset(peers, 0, sizeof(peers));
    for (u32 i = 0; i < 4U; ++i) {
        for (u32 j = i + 1U; j < 4U; ++j) {
            (void)net_sim_network_connect_peers(net, idx[i], idx[j], &peers[i][j], &peers[j][i]);
        }
    }

    u64 hash = 14695981039346656037ULL;
    const u64 prime = 1099511628211ULL;

    for (u32 tick = 0; tick < 500U; ++tick) {
        f64 now = (f64)tick * 0.016;
        for (u32 i = 0; i < 4U; ++i) {
            u32 target = (i + 1U + (tick % 3U)) % 4U;
            u32 payload[2] = {tick, (i << 16) | target};
            (void)net_transport_send(&ep[i], peers[i][target], payload, sizeof(payload));
        }
        net_sim_network_set_time(net, now);
        for (u32 i = 0; i < 4U; ++i) {
            net_transport_poll(&ep[i], now);
            u32 rx[32];
            u32 sz = 0;
            NET_PEER_ID from = NET_PEER_ID_INVALID;
            while (net_transport_recv(&ep[i], rx, sizeof(rx), &sz, &from) == NET_TRANSPORT_OK) {
                hash ^= tick;
                hash *= prime;
                hash ^= i;
                hash *= prime;
                hash ^= from.index;
                hash *= prime;
                hash ^= rx[0];
                hash *= prime;
                hash ^= rx[1];
                hash *= prime;
            }
        }
    }

    NET_SIM_STATS st = {0};
    net_sim_network_stats(net, &st);
    hash ^= st.packets_delivered;
    hash *= prime;
    hash ^= st.packets_dropped_loss;
    hash *= prime;
    hash ^= st.packets_duplicated;
    hash *= prime;

    net_sim_network_destroy(net);
    return hash;
}

static u8 should_sim_be_bit_identical_and_zero_alloc(void) {
    u64 h1 = run_deterministic_sim_transcript(0xCAFEBABE12345678ULL);
    u64 h2 = run_deterministic_sim_transcript(0xCAFEBABE12345678ULL);
    u64 h3 = run_deterministic_sim_transcript(0xDEADBEEF87654321ULL);
    expect_to_be_true(h1 == h2);
    expect_to_be_true(h1 != h3);

    // Zero steady-state allocations over 1,000 simulated ticks under locked heap.
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_SIM_LINK_CONFIG link = {.latency_s = 0.025, .jitter_s = 0.005, .packet_loss_chance = 0.05f, .reorder_chance = 0.05f};
    NET_SIM_CONFIG cfg = {.seed = 12345ULL, .max_endpoints = 2U, .max_inflight_packets = 256U, .rx_queue_capacity = 128U, .max_packet_size = 128U, .default_link = link};
    NET_SIM_NETWORK* net = net_sim_network_create(&cfg);
    expect_to_be_true(net != 0);
    NET_TRANSPORT a, b;
    u32 ea, eb;
    NET_PEER_ID pb, pa;
    expect_to_be_true(net_sim_network_add_endpoint(net, &ea, &a));
    expect_to_be_true(net_sim_network_add_endpoint(net, &eb, &b));
    expect_to_be_true(net_sim_network_connect_peers(net, ea, eb, &pb, &pa));

    memory_system_lock(true);
    for (u32 tick = 0; tick < 1000U; ++tick) {
        f64 now = (f64)tick * 0.01;
        expect_should_be(NET_TRANSPORT_OK, (i64)net_transport_send(&a, pb, &tick, sizeof(tick)));
        net_transport_poll(&b, now);
        u32 val = 0, sz = 0;
        NET_PEER_ID from = NET_PEER_ID_INVALID;
        while (net_transport_recv(&b, &val, sizeof(val), &sz, &from) == NET_TRANSPORT_OK) {}
    }
    memory_system_lock(false);

    net_sim_network_destroy(net);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_transport_sim"));
    return true;
}

void net_transport_register_tests(void) {
    test_manager_register_test(should_loopback_udp_transport_with_zero_steady_state_allocs, "Net: net_transport_udp loopback and zero steady-state allocs");
    test_manager_register_test(should_sim_deliver_mesh_and_reject_oversize, "Net: net_transport_sim 4-peer mesh and oversize rejection");
    test_manager_register_test(should_sim_enforce_latency_and_jitter_bounds, "Net: net_transport_sim latency and jitter bounds");
    test_manager_register_test(should_sim_model_loss_and_burst_loss, "Net: net_transport_sim loss and burst loss");
    test_manager_register_test(should_sim_reorder_and_duplicate_packets, "Net: net_transport_sim reorder and duplication");
    test_manager_register_test(should_sim_cap_bandwidth_and_tail_drop, "Net: net_transport_sim bandwidth cap and tail-drop");
    test_manager_register_test(should_sim_be_bit_identical_and_zero_alloc, "Net: net_transport_sim deterministic replay and zero allocs");
}

#endif
