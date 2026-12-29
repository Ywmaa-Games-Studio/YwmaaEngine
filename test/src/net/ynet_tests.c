#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <net/net_transport_sim.h>
#include <net/net_transport_udp.h>
#include <net/ynet.h>
#include <net/ynet_channels.h>
#include <net/ynet_crypto.h>

#include <string.h>

#ifndef YNET_DISABLED

// Deterministic payload filler so every byte of every message (including multi-KB fragments) is verified.
static void fill_pattern(u8* buf, u32 size, u32 channel_id, u32 msg_id) {
    if (size >= 4U) {
        buf[0] = (u8)(msg_id & 0xFFU);
        buf[1] = (u8)((msg_id >> 8) & 0xFFU);
        buf[2] = (u8)((msg_id >> 16) & 0xFFU);
        buf[3] = (u8)(channel_id & 0xFFU);
    }
    for (u32 i = 4U; i < size; ++i) {
        buf[i] = (u8)((msg_id * 31U + channel_id * 17U + i * 13U) & 0xFFU);
    }
}

static b8 verify_pattern(const u8* buf, u32 size, u32 channel_id, u32* out_msg_id) {
    if (!buf || size < 4U) return false;
    u32 msg_id = (u32)buf[0] | ((u32)buf[1] << 8) | ((u32)buf[2] << 16);
    if ((u32)buf[3] != channel_id) return false;
    for (u32 i = 4U; i < size; ++i) {
        u8 expected = (u8)((msg_id * 31U + channel_id * 17U + i * 13U) & 0xFFU);
        if (buf[i] != expected) return false;
    }
    if (out_msg_id) *out_msg_id = msg_id;
    return true;
}

// ---------------------------------------------------------------------------
// Wire-level proxy transport wrapper for tamper / replay / HOL drop tests
// ---------------------------------------------------------------------------

typedef struct PROXY_TRANSPORT_CTX {
    NET_TRANSPORT* inner;
    b8 drop_next_data_tx;
    u32 drop_data_tx_index;  // 1-based; 0 = disabled
    u32 data_tx_seen;
    b8 capture_data_tx;
    u8 captured_pkt[1400];
    u32 captured_size;
    NET_PEER_ID captured_peer;
    b8 tamper_next_data_tx;
    u8 tamper_offset;
} PROXY_TRANSPORT_CTX;

static void proxy_poll(void* ctx, f64 now_s) {
    PROXY_TRANSPORT_CTX* p = (PROXY_TRANSPORT_CTX*)ctx;
    net_transport_poll(p->inner, now_s);
}

static NET_TRANSPORT_RESULT proxy_send(void* ctx, NET_PEER_ID peer, const void* data, u32 size) {
    PROXY_TRANSPORT_CTX* p = (PROXY_TRANSPORT_CTX*)ctx;
    const u8* bytes = (const u8*)data;
    if (size >= 2U && bytes[1] == 0x05U) {  // YNET_PKT_DATA
        p->data_tx_seen++;
        if (p->capture_data_tx && p->captured_size == 0 && size <= sizeof(p->captured_pkt)) {
            memcpy(p->captured_pkt, bytes, size);
            p->captured_size = size;
            p->captured_peer = peer;
            p->capture_data_tx = false;
        }
        if (p->drop_next_data_tx) {
            p->drop_next_data_tx = false;
            return NET_TRANSPORT_OK;
        }
        if (p->drop_data_tx_index > 0 && p->data_tx_seen == p->drop_data_tx_index) {
            p->drop_data_tx_index = 0;
            return NET_TRANSPORT_OK;
        }
        if (p->tamper_next_data_tx && size > p->tamper_offset) {
            u8 copy[1400];
            if (size <= sizeof(copy)) {
                memcpy(copy, bytes, size);
                copy[p->tamper_offset] ^= 0x55U;
                p->tamper_next_data_tx = false;
                return net_transport_send(p->inner, peer, copy, size);
            }
        }
    }
    return net_transport_send(p->inner, peer, data, size);
}

static NET_TRANSPORT_RESULT proxy_recv(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    PROXY_TRANSPORT_CTX* p = (PROXY_TRANSPORT_CTX*)ctx;
    return net_transport_recv(p->inner, out_data, capacity, out_size, out_peer);
}

static NET_PEER_STATE proxy_peer_state(const void* ctx, NET_PEER_ID peer) {
    const PROXY_TRANSPORT_CTX* p = (const PROXY_TRANSPORT_CTX*)ctx;
    return net_transport_peer_state(p->inner, peer);
}

static void proxy_disconnect(void* ctx, NET_PEER_ID peer) {
    PROXY_TRANSPORT_CTX* p = (PROXY_TRANSPORT_CTX*)ctx;
    net_transport_disconnect(p->inner, peer);
}

static void proxy_shutdown(void* ctx) {
    (void)ctx;
}

static void proxy_stats(const void* ctx, NET_TRANSPORT_STATS* out_stats) {
    const PROXY_TRANSPORT_CTX* p = (const PROXY_TRANSPORT_CTX*)ctx;
    net_transport_stats(p->inner, out_stats);
}

static u32 proxy_max_packet_size(const void* ctx) {
    const PROXY_TRANSPORT_CTX* p = (const PROXY_TRANSPORT_CTX*)ctx;
    return net_transport_max_packet_size(p->inner);
}

static const NET_TRANSPORT_VTABLE proxy_vtable = {
    .name = "proxy",
    .poll = proxy_poll,
    .send = proxy_send,
    .recv = proxy_recv,
    .peer_state = proxy_peer_state,
    .disconnect = proxy_disconnect,
    .shutdown = proxy_shutdown,
    .stats = proxy_stats,
    .max_packet_size = proxy_max_packet_size,
};

static u8 should_complete_handshake_reject_spoofs_timeout_and_reconnect(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_CONFIG sim_cfg = {
        .seed = 20261229ULL,
        .max_endpoints = 4U,
        .max_inflight_packets = 512U,
        .rx_queue_capacity = 256U,
        .max_packet_size = 1200U,
        .default_link = {.latency_s = 0.020},
    };
    NET_SIM_NETWORK* sim = net_sim_network_create(&sim_cfg);
    expect_to_be_true(sim != 0);

    NET_TRANSPORT t_srv, t_cli, t_bad;
    u32 e_srv, e_cli, e_bad;
    NET_PEER_ID srv_on_cli, cli_on_srv, srv_on_bad, bad_on_srv;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_srv, &t_srv));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_cli, &t_cli));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_bad, &t_bad));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_cli, e_srv, &srv_on_cli, &cli_on_srv));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_bad, e_srv, &srv_on_bad, &bad_on_srv));

    PROXY_TRANSPORT_CTX cli_proxy_ctx = {.inner = &t_cli};
    NET_TRANSPORT cli_proxy = {.vtable = &proxy_vtable, .ctx = &cli_proxy_ctx};

    const u8 psk[] = "engine-net-test-psk-v1";
    const u8 wrong_psk[] = "wrong-net-test-psk-v1!";

    YNET_CONFIG srv_cfg = {
        .transport = &t_srv,
        .max_peers = 4U,
        .accept_incoming = true,
        .preshared_key = psk,
        .preshared_key_size = sizeof(psk) - 1U,
        .idle_timeout_s = 1.0,
        .keepalive_interval_s = 0.25,
    };
    YNET_CONFIG cli_cfg = {
        .transport = &cli_proxy,
        .max_peers = 2U,
        .preshared_key = psk,
        .preshared_key_size = sizeof(psk) - 1U,
        .connect_timeout_s = 1.0,
        .handshake_retry_s = 0.15,
        .idle_timeout_s = 1.0,
        .keepalive_interval_s = 0.25,
        .disconnect_linger_s = 0.15,
    };
    YNET_CONFIG bad_cfg = {
        .transport = &t_bad,
        .max_peers = 2U,
        .preshared_key = wrong_psk,
        .preshared_key_size = sizeof(wrong_psk) - 1U,
        .connect_timeout_s = 0.5,
        .handshake_retry_s = 0.15,
    };

    YNET_ENDPOINT* srv = ynet_endpoint_create(&srv_cfg);
    YNET_ENDPOINT* cli = ynet_endpoint_create(&cli_cfg);
    YNET_ENDPOINT* bad = ynet_endpoint_create(&bad_cfg);
    expect_to_be_true(srv != 0 && cli != 0 && bad != 0);

    // 1. Forged ClientAuth cookie & unauthenticated DATA must allocate zero peer slots.
    u8 forged_auth[106];
    memset(forged_auth, 0xAB, sizeof(forged_auth));
    forged_auth[0] = 1U;
    forged_auth[1] = 0x03U;  // ClientAuth
    forged_auth[2] = (u8)(YNET_DEFAULT_PROTOCOL_ID & 0xFFU);
    forged_auth[3] = (u8)((YNET_DEFAULT_PROTOCOL_ID >> 8) & 0xFFU);
    forged_auth[4] = (u8)((YNET_DEFAULT_PROTOCOL_ID >> 16) & 0xFFU);
    forged_auth[5] = (u8)((YNET_DEFAULT_PROTOCOL_ID >> 24) & 0xFFU);
    expect_should_be(NET_TRANSPORT_OK, net_transport_send(&t_bad, srv_on_bad, forged_auth, sizeof(forged_auth)));

    u8 spoof_data[64];
    memset(spoof_data, 0xCD, sizeof(spoof_data));
    spoof_data[0] = 1U;
    spoof_data[1] = 0x05U;  // Data
    expect_should_be(NET_TRANSPORT_OK, net_transport_send(&t_bad, srv_on_bad, spoof_data, sizeof(spoof_data)));

    net_sim_network_advance(sim, 0.05);
    ynet_update(srv, net_sim_network_time(sim));
    expect_should_be(0, (i64)ynet_peer_count(srv));
    YNET_STATS sst = {0};
    ynet_stats(srv, &sst);
    expect_should_be(1, (i64)sst.cookies_rejected);
    expect_should_be(1, (i64)sst.packets_dropped_unauth);

    // 2. Wrong PSK handshake fails cleanly with connect timeout and server stays at 0 peers.
    YNET_PEER_HANDLE bad_peer = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(bad, srv_on_bad, net_sim_network_time(sim), &bad_peer));
    b8 bad_timed_out = false;
    for (u32 step = 0; step < 80U; ++step) {
        f64 now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(bad, now);
        YNET_EVENT ev;
        while (ynet_poll_event(bad, &ev)) {
            expect_should_not_be(YNET_EVENT_CONNECTED, ev.type);
            if (ev.type == YNET_EVENT_DISCONNECTED && ev.reason == YNET_DISCONNECT_CONNECT_TIMEOUT) {
                bad_timed_out = true;
            }
        }
    }
    expect_to_be_true(bad_timed_out);
    expect_should_be(0, (i64)ynet_peer_count(srv));
    ynet_stats(srv, &sst);
    expect_to_be_true(sst.packets_dropped_crypto > 0U);

    // 3. Valid client handshake completes cleanly.
    YNET_PEER_HANDLE c_srv = YNET_PEER_HANDLE_INVALID;
    YNET_PEER_HANDLE s_cli = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, net_sim_network_time(sim), &c_srv));
    expect_should_be(YNET_PEER_CONNECTING, (i64)ynet_peer_state(cli, c_srv));

    b8 cli_connected = false, srv_connected = false;
    for (u32 step = 0; step < 40U && (!cli_connected || !srv_connected); ++step) {
        f64 now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) cli_connected = true;
        }
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                srv_connected = true;
                s_cli = ev.peer;
            }
        }
    }
    expect_to_be_true(cli_connected && srv_connected);
    expect_should_be(YNET_PEER_CONNECTED, (i64)ynet_peer_state(cli, c_srv));
    expect_should_be(YNET_PEER_CONNECTED, (i64)ynet_peer_state(srv, s_cli));

    // 4. Tampered AAD, tampered ciphertext, tampered tag, and replayed packet are dropped silently
    //    without corrupting the live session.
    const char msg[] = "live-session-ok";
    ynet_stats(srv, &sst);
    u64 drop_crypto_before = sst.packets_dropped_crypto;
    u64 drop_replay_before = sst.packets_dropped_replay;

    cli_proxy_ctx.capture_data_tx = true;
    cli_proxy_ctx.captured_size = 0;
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 2, msg, sizeof(msg), net_sim_network_time(sim)));
    f64 now = net_sim_network_time(sim);
    ynet_update(cli, now);
    expect_to_be_true(cli_proxy_ctx.captured_size > YNET_WIRE_OVERHEAD_SIZE);

    // Advance & deliver genuine packet first.
    u32 valid_rx = 0;
    for (u32 step = 0; step < 10U; ++step) {
        now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE && ev.data_size == sizeof(msg)) {
                expect_should_be(0, (i64)memcmp(ev.data, msg, sizeof(msg)));
                valid_rx++;
            }
        }
    }
    expect_should_be(1, (i64)valid_rx);

    // Replay the captured genuine packet -> dropped by replay window.
    expect_should_be(NET_TRANSPORT_OK, net_transport_send(&t_cli, srv_on_cli, cli_proxy_ctx.captured_pkt, cli_proxy_ctx.captured_size));
    // Tamper AAD (flags byte 2), ciphertext (offset 18), and tag (last byte) -> dropped by AEAD.
    cli_proxy_ctx.tamper_next_data_tx = true;
    cli_proxy_ctx.tamper_offset = 2U;
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 0, msg, sizeof(msg), now));
    ynet_update(cli, now);

    cli_proxy_ctx.tamper_next_data_tx = true;
    cli_proxy_ctx.tamper_offset = 18U;
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 0, msg, sizeof(msg), now));
    ynet_update(cli, now);

    cli_proxy_ctx.tamper_next_data_tx = true;
    cli_proxy_ctx.tamper_offset = (u8)(cli_proxy_ctx.captured_size - 1U);
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 0, msg, sizeof(msg), now));
    ynet_update(cli, now);

    for (u32 step = 0; step < 10U; ++step) {
        now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {
            expect_should_not_be(YNET_EVENT_MESSAGE, ev.type);
        }
    }
    ynet_stats(srv, &sst);
    expect_to_be_true(sst.packets_dropped_replay >= drop_replay_before + 1U);
    expect_to_be_true(sst.packets_dropped_crypto >= drop_crypto_before + 3U);

    // 5. Graceful disconnect -> both sides disconnect cleanly.
    expect_should_be(YNET_OK, ynet_disconnect(cli, c_srv, now));
    expect_should_be(YNET_PEER_DISCONNECTING, (i64)ynet_peer_state(cli, c_srv));
    b8 cli_disc = false, srv_disc = false;
    for (u32 step = 0; step < 40U; ++step) {
        now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_DISCONNECTED) cli_disc = true;
        }
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_DISCONNECTED) srv_disc = true;
        }
    }
    expect_to_be_true(cli_disc && srv_disc);
    expect_should_be(0, (i64)ynet_peer_count(cli));
    expect_should_be(0, (i64)ynet_peer_count(srv));

    // 6. Reconnect yields a new generational handle; old handle stays invalid.
    YNET_PEER_HANDLE c_srv2 = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, now, &c_srv2));
    expect_to_be_false(ynet_peer_handle_equals(c_srv, c_srv2));
    expect_should_be(YNET_PEER_DISCONNECTED, (i64)ynet_peer_state(cli, c_srv));

    b8 reconnected = false;
    for (u32 step = 0; step < 40U && !reconnected; ++step) {
        now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) reconnected = true;
        }
        while (ynet_poll_event(srv, &ev)) {}
    }
    expect_to_be_true(reconnected);

    // 7. Idle timeout disconnects silent peer cleanly.
    NET_SIM_LINK_CONFIG cut = {.disconnected = true};
    net_sim_network_set_link_both(sim, e_cli, e_srv, &cut);
    b8 srv_timed_out = false;
    for (u32 step = 0; step < 150U && !srv_timed_out; ++step) {
        now = net_sim_network_time(sim) + 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_DISCONNECTED && ev.reason == YNET_DISCONNECT_TIMEOUT) {
                srv_timed_out = true;
            }
        }
    }
    expect_to_be_true(srv_timed_out);
    expect_should_be(0, (i64)ynet_peer_count(srv));

    ynet_endpoint_destroy(bad);
    ynet_endpoint_destroy(cli);
    ynet_endpoint_destroy(srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ynet_handshake_security"));
    return true;
}

static u8 should_deliver_all_4_channels_and_fragments_under_loss_jitter_reorder(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_LINK_CONFIG harsh = {
        .latency_s = 0.050,
        .jitter_s = 0.040,  // 80 ms peak-to-peak jitter
        .packet_loss_chance = 0.15f,
        .burst_loss_enter = 0.01f,
        .burst_loss_exit = 0.35f,
        .reorder_chance = 0.25f,
        .reorder_delay_s = 0.045,
        .duplicate_chance = 0.15f,
    };
    NET_SIM_CONFIG sim_cfg = {
        .seed = 0x51A7F00DULL,
        .max_endpoints = 2U,
        .max_inflight_packets = 2048U,
        .rx_queue_capacity = 1024U,
        .max_packet_size = 1200U,
        .default_link = harsh,
    };
    NET_SIM_NETWORK* sim = net_sim_network_create(&sim_cfg);
    expect_to_be_true(sim != 0);

    NET_TRANSPORT t_srv, t_cli;
    u32 e_srv, e_cli;
    NET_PEER_ID srv_on_cli, cli_on_srv;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_srv, &t_srv));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_cli, &t_cli));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_cli, e_srv, &srv_on_cli, &cli_on_srv));

    YNET_CONFIG cfg = {
        .max_peers = 2U,
        .max_packet_size = 1200U,
        .rx_buffer_bytes = 512U * 1024U,
        .event_queue_capacity = 512U,
        .frame_pool_blocks = 1024U,
        .idle_timeout_s = 15.0,
        .keepalive_interval_s = 0.25,
        .connect_timeout_s = 10.0,
        .channels = {
            .channel_count = 4U,
            .modes = {
                YNET_CHANNEL_UNRELIABLE,
                YNET_CHANNEL_UNRELIABLE_SEQUENCED,
                YNET_CHANNEL_RELIABLE_ORDERED,
                YNET_CHANNEL_RELIABLE_UNORDERED,
            },
            .reliable_window_size = 128U,
            .max_message_size = 16384U,
            .max_reassembly_bytes_per_peer = 131072U,
            .max_reassembly_slots_per_peer = 16U,
            .fragment_timeout_s = 2.0,
            .congestion = {.disable_congestion_control = true},
        },
    };
    cfg.transport = &t_srv;
    cfg.accept_incoming = true;
    YNET_ENDPOINT* srv = ynet_endpoint_create(&cfg);
    cfg.transport = &t_cli;
    cfg.accept_incoming = false;
    YNET_ENDPOINT* cli = ynet_endpoint_create(&cfg);
    expect_to_be_true(srv != 0 && cli != 0);

    // Connect under the harsh link.
    YNET_PEER_HANDLE c_srv = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, 0.0, &c_srv));
    b8 connected = false;
    f64 now = 0.0;
    for (u32 step = 0; step < 300U && !connected; ++step) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) connected = true;
        }
        while (ynet_poll_event(srv, &ev)) {}
    }
    expect_to_be_true(connected);

    // Lock the heap during the entire harsh 4-channel fragmented transfer!
    memory_system_lock(true);

    const u32 count_ch0 = 120U;
    const u32 count_ch1 = 120U;
    const u32 count_ch2 = 60U;  // Includes 3.5 KB & 10 KB fragmented messages
    const u32 count_ch3 = 60U;  // Includes 3.5 KB & 10 KB fragmented messages

    u32 sent_ch0 = 0, sent_ch1 = 0, sent_ch2 = 0, sent_ch3 = 0;
    u32 rx_ch0 = 0, rx_ch1 = 0;
    u32 rx_ch2_ordered_next = 0;
    b8 has_ch1_prev = false;
    u32 ch1_prev = 0;
    b8 seen_ch3[60] = {0};
    u32 rx_ch3_total = 0;
    u32 rx_ch2_sizes[60] = {0};
    u32 rx_ch3_sizes[60] = {0};

    u8 tx_buf[10240];

    for (u32 step = 0; step < 2500U; ++step) {
        now += 0.010;
        net_sim_network_set_time(sim, now);

        // Pace sends smoothly across ticks.
        if (step % 2U == 0) {
            if (sent_ch0 < count_ch0) {
                u32 sz = (sent_ch0 % 10U == 0) ? 3500U : 120U;
                fill_pattern(tx_buf, sz, 0, sent_ch0);
                if (ynet_send(cli, c_srv, 0, tx_buf, sz, now) == YNET_OK) sent_ch0++;
            }
            if (sent_ch1 < count_ch1) {
                u32 sz = 96U;
                fill_pattern(tx_buf, sz, 1, sent_ch1);
                if (ynet_send(cli, c_srv, 1, tx_buf, sz, now) == YNET_OK) sent_ch1++;
            }
            if (sent_ch2 < count_ch2) {
                u32 sz = (sent_ch2 % 15U == 5U) ? 10000U : (sent_ch2 % 5U == 2U ? 3500U : 180U);
                rx_ch2_sizes[sent_ch2] = sz;
                fill_pattern(tx_buf, sz, 2, sent_ch2);
                if (ynet_send(cli, c_srv, 2, tx_buf, sz, now) == YNET_OK) sent_ch2++;
            }
            if (sent_ch3 < count_ch3) {
                u32 sz = (sent_ch3 % 15U == 7U) ? 10000U : (sent_ch3 % 5U == 3U ? 3500U : 160U);
                rx_ch3_sizes[sent_ch3] = sz;
                fill_pattern(tx_buf, sz, 3, sent_ch3);
                if (ynet_send(cli, c_srv, 3, tx_buf, sz, now) == YNET_OK) sent_ch3++;
            }
        }

        ynet_update(cli, now);
        ynet_update(srv, now);

        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {}
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type != YNET_EVENT_MESSAGE) continue;
            u32 msg_id = 0;
            expect_to_be_true(verify_pattern(ev.data, ev.data_size, ev.channel_id, &msg_id));
            if (ev.channel_id == 0) {
                rx_ch0++;
            } else if (ev.channel_id == 1) {
                if (has_ch1_prev) {
                    expect_to_be_true(msg_id > ch1_prev);  // Strictly newer (no stale/dup!)
                }
                ch1_prev = msg_id;
                has_ch1_prev = true;
                rx_ch1++;
            } else if (ev.channel_id == 2) {
                expect_should_be((i64)rx_ch2_ordered_next, (i64)msg_id);
                expect_should_be((i64)rx_ch2_sizes[msg_id], (i64)ev.data_size);
                rx_ch2_ordered_next++;
            } else if (ev.channel_id == 3) {
                expect_to_be_true(msg_id < count_ch3);
                expect_to_be_false(seen_ch3[msg_id]);  // Zero duplicates!
                expect_should_be((i64)rx_ch3_sizes[msg_id], (i64)ev.data_size);
                seen_ch3[msg_id] = true;
                rx_ch3_total++;
            }
        }

        if (sent_ch0 == count_ch0 && sent_ch1 == count_ch1 &&
            rx_ch2_ordered_next == count_ch2 && rx_ch3_total == count_ch3) {
            break;
        }
    }

    memory_system_lock(false);

    expect_should_be((i64)count_ch0, (i64)sent_ch0);
    expect_should_be((i64)count_ch1, (i64)sent_ch1);
    expect_should_be((i64)count_ch2, (i64)rx_ch2_ordered_next);
    expect_should_be((i64)count_ch3, (i64)rx_ch3_total);
    expect_to_be_true(rx_ch0 > 0U);
    expect_to_be_true(rx_ch1 > 0U);

    YNET_PEER_INFO cinfo = {0};
    expect_to_be_true(ynet_peer_info(cli, c_srv, &cinfo));
    expect_to_be_true(cinfo.channels.retransmissions > 0U);
    expect_to_be_true(cinfo.rtt.rtt_samples > 0U);
    expect_to_be_true(cinfo.rtt.srtt_s > 0.040 && cinfo.rtt.srtt_s < 0.350);

    ynet_endpoint_destroy(cli);
    ynet_endpoint_destroy(srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ynet_4ch_harsh_loss"));
    return true;
}

static u8 should_avoid_hol_blocking_on_reliable_unordered(void) {
    NET_SIM_CONFIG sim_cfg = {.seed = 777ULL, .max_endpoints = 2U, .max_packet_size = 1200U};
    NET_SIM_NETWORK* sim = net_sim_network_create(&sim_cfg);
    NET_TRANSPORT t_srv, t_cli;
    u32 e_srv, e_cli;
    NET_PEER_ID srv_on_cli, cli_on_srv;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_srv, &t_srv));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_cli, &t_cli));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_cli, e_srv, &srv_on_cli, &cli_on_srv));

    PROXY_TRANSPORT_CTX cli_proxy_ctx = {.inner = &t_cli};
    NET_TRANSPORT cli_proxy = {.vtable = &proxy_vtable, .ctx = &cli_proxy_ctx};

    YNET_CONFIG srv_cfg = {.transport = &t_srv, .max_peers = 2U, .accept_incoming = true, .channels = {.congestion = {.disable_congestion_control = true}}};
    YNET_CONFIG cli_cfg = {.transport = &cli_proxy, .max_peers = 2U, .channels = {.initial_rto_s = 0.25, .congestion = {.disable_congestion_control = true}}};
    YNET_ENDPOINT* srv = ynet_endpoint_create(&srv_cfg);
    YNET_ENDPOINT* cli = ynet_endpoint_create(&cli_cfg);

    YNET_PEER_HANDLE c_srv = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, 0.0, &c_srv));
    f64 now = 0.0;
    for (u32 i = 0; i < 10U; ++i) {
        now += 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {}
        while (ynet_poll_event(cli, &ev)) {}
    }

    // Drop the 1st DATA packet (carrying msg 0 on RELIABLE_UNORDERED), let msg 1 arrive immediately.
    cli_proxy_ctx.drop_next_data_tx = true;
    u8 m0[16], m1[16];
    fill_pattern(m0, sizeof(m0), 3, 100);
    fill_pattern(m1, sizeof(m1), 3, 101);
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 3, m0, sizeof(m0), now));
    ynet_update(cli, now);
    expect_should_be(YNET_OK, ynet_send(cli, c_srv, 3, m1, sizeof(m1), now));
    ynet_update(cli, now);

    // Advance only 20ms (well before 250ms RTO): msg 1 must arrive BEFORE msg 0!
    u32 order[2] = {0, 0};
    u32 got = 0;
    for (u32 i = 0; i < 5U; ++i) {
        now += 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE && ev.channel_id == 3 && got < 2U) {
                u32 id = 0;
                expect_to_be_true(verify_pattern(ev.data, ev.data_size, 3, &id));
                order[got++] = id;
            }
        }
    }
    expect_should_be(1, (i64)got);
    expect_should_be(101, (i64)order[0]);

    // Continue until msg 0 is retransmitted and delivered.
    for (u32 i = 0; i < 50U && got < 2U; ++i) {
        now += 0.01;
        net_sim_network_set_time(sim, now);
        ynet_update(cli, now);
        ynet_update(srv, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE && ev.channel_id == 3 && got < 2U) {
                u32 id = 0;
                expect_to_be_true(verify_pattern(ev.data, ev.data_size, 3, &id));
                order[got++] = id;
            }
        }
    }
    expect_should_be(2, (i64)got);
    expect_should_be(100, (i64)order[1]);

    ynet_endpoint_destroy(cli);
    ynet_endpoint_destroy(srv);
    net_sim_network_destroy(sim);
    return true;
}

static u8 should_bound_malicious_fragment_reassembly_memory(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    POOL_ALLOCATOR_CONFIG pcfg = {
        .element_size = 1024U,
        .element_alignment = 16U,
        .page_capacity = 64U,
        .max_pages = 1U,
    };
    POOL_ALLOCATOR pool;
    expect_to_be_true(pool_allocator_create(&pcfg, &pool));
    void* warm = 0;
    POOL_HANDLE wh = pool_allocator_allocate(&pool, &warm);
    expect_to_be_true(pool_handle_is_valid(wh));
    pool_allocator_clear(&pool);

    YNET_CHANNEL_CONFIG ccfg = {
        .channel_count = 4U,
        .modes = {
            YNET_CHANNEL_UNRELIABLE,
            YNET_CHANNEL_UNRELIABLE_SEQUENCED,
            YNET_CHANNEL_RELIABLE_ORDERED,
            YNET_CHANNEL_RELIABLE_UNORDERED,
        },
        .max_reassembly_bytes_per_peer = 2048U,
        .max_reassembly_slots_per_peer = 3U,
        .max_fragments_per_message = 16U,
        .fragment_timeout_s = 1.0,
    };
    YNET_PEER_CHANNELS* ch = ynet_channels_create(&ccfg, 1000U, 32U, &pool, 0);
    expect_to_be_true(ch != 0);

    // Lock heap to prove zero allocations during malicious fragment flood.
    memory_system_lock(true);

    u8 pkt[12 + 9 + 600];
    memset(pkt, 0, sizeof(pkt));
    // Flood 20 incomplete fragmented UNRELIABLE messages (each 600 bytes => 3 fit under 2048 B cap).
    for (u16 g = 1U; g <= 20U; ++g) {
        u16 pkt_seq = g;
        pkt[0] = (u8)(pkt_seq & 0xFFU);
        pkt[1] = (u8)((pkt_seq >> 8) & 0xFFU);
        // Frame header: ch=0, is_fragment=1 (0x08), is_reliable=0
        pkt[12] = 0x08U;
        u16 sz = 600U;
        pkt[13] = (u8)(sz & 0xFFU);
        pkt[14] = (u8)((sz >> 8) & 0xFFU);
        pkt[15] = (u8)(g & 0xFFU);
        pkt[16] = (u8)((g >> 8) & 0xFFU);
        // Frag extra header: group_id=g, frag_index=0, frag_count=4
        pkt[17] = (u8)(g & 0xFFU);
        pkt[18] = (u8)((g >> 8) & 0xFFU);
        pkt[19] = 0U;
        pkt[20] = 4U;
        expect_to_be_true(ynet_channels_process_packet(ch, 0, pkt, sizeof(pkt), 0.1, 0, 0, 0));
        expect_to_be_true(ynet_channels_reassembly_bytes_used(ch) <= 2048U);
    }

    YNET_CHANNEL_STATS st = {0};
    ynet_channels_stats(ch, &st);
    expect_should_be(1800, (i64)ynet_channels_reassembly_bytes_used(ch));
    expect_to_be_true(st.fragments_dropped_cap >= 17U);

    // Advance past fragment_timeout_s => all incomplete unreliable slots freed cleanly.
    ynet_channels_tick(ch, 1.5, 0, 0, 0);
    memory_system_lock(false);

    expect_should_be(0, (i64)ynet_channels_reassembly_bytes_used(ch));
    ynet_channels_stats(ch, &st);
    expect_should_be(3, (i64)st.fragments_timed_out);
    expect_should_be(0, (i64)pool_allocator_count(&pool));

    ynet_channels_destroy(ch);
    pool_allocator_destroy(&pool);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ynet_reassembly_cap"));
    return true;
}

static u8 should_track_rtt_and_pace_congestion(void) {
    NET_SIM_LINK_CONFIG link = {
        .latency_s = 0.040,
        .jitter_s = 0.010,
        .bandwidth_bytes_per_s = 12000U,
        .max_queue_bytes = 3600U,
    };
    NET_SIM_CONFIG sim_cfg = {
        .seed = 424242ULL,
        .max_endpoints = 2U,
        .max_inflight_packets = 1024U,
        .rx_queue_capacity = 512U,
        .max_packet_size = 1200U,
        .default_link = link,
    };
    NET_SIM_NETWORK* sim = net_sim_network_create(&sim_cfg);
    NET_TRANSPORT t_srv, t_cli;
    u32 e_srv, e_cli;
    NET_PEER_ID srv_on_cli, cli_on_srv;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_srv, &t_srv));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_cli, &t_cli));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_cli, e_srv, &srv_on_cli, &cli_on_srv));

    YNET_CONFIG cfg = {
        .max_peers = 2U,
        .max_packet_size = 1200U,
        .frame_pool_blocks = 512U,
        .idle_timeout_s = 15.0,
        .channels = {
            .channel_count = 4U,
            .modes = {
                YNET_CHANNEL_UNRELIABLE,
                YNET_CHANNEL_UNRELIABLE_SEQUENCED,
                YNET_CHANNEL_RELIABLE_ORDERED,
                YNET_CHANNEL_RELIABLE_UNORDERED,
            },
            .reliable_window_size = 64U,
            .congestion = {
                .initial_rate_bps = 64000U,
                .min_rate_bps = 8000U,
                .max_rate_bps = 256000U,
                .disable_congestion_control = false,
            },
        },
    };
    cfg.transport = &t_srv;
    cfg.accept_incoming = true;
    YNET_ENDPOINT* srv = ynet_endpoint_create(&cfg);
    cfg.transport = &t_cli;
    cfg.accept_incoming = false;
    YNET_ENDPOINT* cli = ynet_endpoint_create(&cfg);

    YNET_PEER_HANDLE c_srv = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, 0.0, &c_srv));
    f64 now = 0.0;
    b8 connected = false;
    for (u32 i = 0; i < 60U && !connected; ++i) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) connected = true;
        }
        while (ynet_poll_event(srv, &ev)) {}
    }
    expect_to_be_true(connected);

    // Push heavy traffic into the 12 KB/s bottleneck to trigger tail-drop loss + AIMD rate reduction.
    u8 payload[800];
    fill_pattern(payload, sizeof(payload), 2, 1);
    u32 sent = 0;
    f64 min_rate_seen = 1e9;
    u64 reductions_seen = 0;
    for (u32 i = 0; i < 200U; ++i) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        if (sent < 40U && ynet_send(cli, c_srv, 2, payload, sizeof(payload), now) == YNET_OK) {
            sent++;
        }
        ynet_update(cli, now);
        ynet_update(srv, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {}
        while (ynet_poll_event(srv, &ev)) {}
        YNET_PEER_INFO info = {0};
        if (ynet_peer_info(cli, c_srv, &info)) {
            if (info.send_rate_bps < min_rate_seen) min_rate_seen = info.send_rate_bps;
            reductions_seen = info.channels.rate_reductions;
        }
    }

    YNET_PEER_INFO info = {0};
    expect_to_be_true(ynet_peer_info(cli, c_srv, &info));
    expect_to_be_true(info.rtt.rtt_samples > 0U);
    expect_to_be_true(info.rtt.srtt_s > 0.050);
    expect_to_be_true(info.rtt.rto_s >= info.rtt.srtt_s);
    expect_to_be_true(reductions_seen > 0U);
    expect_to_be_true(min_rate_seen < 64000.0);

    // Remove the bandwidth cap and verify AIMD additive increase recovers the rate.
    NET_SIM_LINK_CONFIG open_link = {.latency_s = 0.025, .jitter_s = 0.005};
    net_sim_network_set_link_both(sim, e_cli, e_srv, &open_link);
    f64 rate_before_recovery = info.send_rate_bps;
    for (u32 i = 0; i < 300U; ++i) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        if (i % 2U == 0) {
            (void)ynet_send(cli, c_srv, 2, payload, sizeof(payload), now);
        }
        ynet_update(cli, now);
        ynet_update(srv, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {}
        while (ynet_poll_event(srv, &ev)) {}
    }
    expect_to_be_true(ynet_peer_info(cli, c_srv, &info));
    expect_to_be_true(info.send_rate_bps > rate_before_recovery);

    ynet_endpoint_destroy(cli);
    ynet_endpoint_destroy(srv);
    net_sim_network_destroy(sim);
    return true;
}

static u8 should_run_zero_alloc_full_lifecycle_and_udp_loopback(void) {
    // Part A: Full zero-alloc lifecycle (handshake + traffic + disconnect + reconnect) over sim.
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_SIM_CONFIG sim_cfg = {.seed = 9999ULL, .max_endpoints = 2U, .max_packet_size = 1200U, .default_link = {.latency_s = 0.010}};
    NET_SIM_NETWORK* sim = net_sim_network_create(&sim_cfg);
    NET_TRANSPORT t_srv, t_cli;
    u32 e_srv, e_cli;
    NET_PEER_ID srv_on_cli, cli_on_srv;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_srv, &t_srv));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &e_cli, &t_cli));
    expect_to_be_true(net_sim_network_connect_peers(sim, e_cli, e_srv, &srv_on_cli, &cli_on_srv));

    YNET_CONFIG cfg = {
        .max_peers = 2U,
        .max_packet_size = 1200U,
        .disconnect_linger_s = 0.05,
        .channels = {.congestion = {.disable_congestion_control = true}},
    };
    cfg.transport = &t_srv;
    cfg.accept_incoming = true;
    YNET_ENDPOINT* srv = ynet_endpoint_create(&cfg);
    cfg.transport = &t_cli;
    cfg.accept_incoming = false;
    YNET_ENDPOINT* cli = ynet_endpoint_create(&cfg);
    expect_to_be_true(srv != 0 && cli != 0);

    memory_system_lock(true);
    f64 now = 0.0;
    YNET_PEER_HANDLE peer = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli, srv_on_cli, now, &peer));
    b8 connected = false;
    u32 rx_msgs = 0;
    u8 big[3000];
    fill_pattern(big, sizeof(big), 2, 7);
    for (u32 i = 0; i < 100U; ++i) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                connected = true;
                expect_should_be(YNET_OK, ynet_send(cli, peer, 2, big, sizeof(big), now));
            }
        }
        while (ynet_poll_event(srv, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                u32 id = 0;
                expect_to_be_true(verify_pattern(ev.data, ev.data_size, 2, &id));
                rx_msgs++;
            }
        }
    }
    expect_to_be_true(connected);
    expect_should_be(1, (i64)rx_msgs);
    expect_should_be(YNET_OK, ynet_disconnect(cli, peer, now));
    for (u32 i = 0; i < 20U; ++i) {
        now += 0.010;
        net_sim_network_set_time(sim, now);
        ynet_update(srv, now);
        ynet_update(cli, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv, &ev)) {}
        while (ynet_poll_event(cli, &ev)) {}
    }
    expect_should_be(0, (i64)ynet_peer_count(cli));
    expect_should_be(0, (i64)ynet_peer_count(srv));
    memory_system_lock(false);

    ynet_endpoint_destroy(cli);
    ynet_endpoint_destroy(srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "ynet_zero_alloc_lifecycle"));

    // Part B: ynet loopback over real net_transport_udp (proves zero backend coupling).
    if (!net_sockets_available()) return BYPASS;

    NET_TRANSPORT u_srv = {0}, u_cli = {0};
    NET_TRANSPORT_UDP_CONFIG ucfg = {
        .socket = {.bind_address = net_address_loopback_v4(0)},
        .max_peers = 4U,
        .rx_queue_capacity = 64U,
        .max_packet_size = 1200U,
        .accept_unknown_peers = true,
    };
    expect_to_be_true(net_transport_udp_create(&ucfg, &u_srv));
    expect_to_be_true(net_transport_udp_create(&ucfg, &u_cli));
    NET_ADDRESS srv_addr = net_transport_udp_local_address(&u_srv);
    NET_PEER_ID udp_srv_peer = net_transport_udp_add_peer(&u_cli, &srv_addr);
    expect_to_be_true(net_peer_id_is_valid(udp_srv_peer));

    YNET_CONFIG y_srv_cfg = {.transport = &u_srv, .max_peers = 2U, .accept_incoming = true};
    YNET_CONFIG y_cli_cfg = {.transport = &u_cli, .max_peers = 2U};
    YNET_ENDPOINT* ys = ynet_endpoint_create(&y_srv_cfg);
    YNET_ENDPOINT* yc = ynet_endpoint_create(&y_cli_cfg);
    expect_to_be_true(ys != 0 && yc != 0);

    YNET_PEER_HANDLE up = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(yc, udp_srv_peer, 0.0, &up));
    b8 udp_connected = false, udp_got_msg = false;
    const char hello[] = "hello-encrypted-udp";
    for (u32 i = 0; i < 50U && (!udp_connected || !udp_got_msg); ++i) {
        f64 t = (f64)i * 0.010;
        (void)net_transport_udp_wait_readable(&u_srv, 20U);
        ynet_update(ys, t);
        (void)net_transport_udp_wait_readable(&u_cli, 20U);
        ynet_update(yc, t);
        YNET_EVENT ev;
        while (ynet_poll_event(yc, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                udp_connected = true;
                expect_should_be(YNET_OK, ynet_send(yc, up, 2, hello, sizeof(hello), t));
            }
        }
        while (ynet_poll_event(ys, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE && ev.data_size == sizeof(hello) && memcmp(ev.data, hello, sizeof(hello)) == 0) {
                udp_got_msg = true;
            }
        }
    }
    expect_to_be_true(udp_connected && udp_got_msg);

    ynet_endpoint_destroy(yc);
    ynet_endpoint_destroy(ys);
    net_transport_shutdown(&u_cli);
    net_transport_shutdown(&u_srv);
    return true;
}

void ynet_register_tests(void) {
    test_manager_register_test(should_complete_handshake_reject_spoofs_timeout_and_reconnect, "Net: ynet handshake, cookie anti-spoof, tamper drop, timeout, and reconnect");
    test_manager_register_test(should_deliver_all_4_channels_and_fragments_under_loss_jitter_reorder, "Net: ynet 4 channels and fragmentation under 15% loss, 80ms jitter, burst, dup, and reorder");
    test_manager_register_test(should_avoid_hol_blocking_on_reliable_unordered, "Net: ynet reliable-unordered avoids head-of-line blocking");
    test_manager_register_test(should_bound_malicious_fragment_reassembly_memory, "Net: ynet reassembly cap bounds malicious incomplete fragment flood");
    test_manager_register_test(should_track_rtt_and_pace_congestion, "Net: ynet RTT/jitter tracking and AIMD congestion pacing");
    test_manager_register_test(should_run_zero_alloc_full_lifecycle_and_udp_loopback, "Net: ynet zero steady-state alloc lifecycle and UDP loopback");
}

#endif
