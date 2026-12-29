#include "../expect.h"
#include "../test_manager.h"

#include "net_test_certs.h"

#include <core/ymemory.h>
#include <net/net_transport_ws.h>
#include <net/net_ws.h>
#include <net/ynet.h>
#include <platform/platform.h>

#include <stdio.h>
#include <string.h>

#if !defined(YNET_DISABLED) && !defined(YPLATFORM_WEB)

static u8 should_validate_rfc6455_accept_key_and_framing(void) {
    // RFC 6455 section 1.3 official test vector.
    char accept[32] = {0};
    expect_to_be_true(net_ws_compute_accept_key("dGhlIHNhbXBsZSBub25jZQ==", accept));
    expect_to_be_true(strcmp(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);

    // 7-bit masked frame encode/decode round-trip.
    const u8 mask[4] = {0x37, 0xFA, 0x21, 0x3D};
    const u8 msg[] = "Hello";
    u8 wire[256];
    u32 n = net_ws_encode_frame(NET_WS_OP_TEXT, true, true, mask, msg, 5, wire, sizeof(wire));
    expect_should_be(11U, n);

    NET_WS_FRAME_HEADER hdr;
    expect_should_be(NET_WS_OK, net_ws_decode_frame_header(wire, n, 1024, &hdr));
    expect_to_be_true(hdr.fin);
    expect_to_be_true(hdr.masked);
    expect_should_be(NET_WS_OP_TEXT, (u32)hdr.opcode);
    expect_should_be(6U, hdr.header_size);
    expect_should_be(5U, (u32)hdr.payload_length);
    net_ws_apply_mask(wire + hdr.header_size, (u32)hdr.payload_length, hdr.mask_key);
    expect_to_be_true(memcmp(wire + hdr.header_size, msg, 5) == 0);

    // 16-bit extended length (200 bytes).
    u8 p16[200];
    memset(p16, 0xAB, sizeof(p16));
    n = net_ws_encode_frame(NET_WS_OP_BINARY, true, false, 0, p16, sizeof(p16), wire, sizeof(wire));
    expect_should_be(204U, n);
    expect_should_be(NET_WS_OK, net_ws_decode_frame_header(wire, n, 1024, &hdr));
    expect_should_be(4U, hdr.header_size);
    expect_should_be(200U, (u32)hdr.payload_length);

    // Oversized cap rejection.
    expect_should_be(NET_WS_ERR_TOO_LARGE, net_ws_decode_frame_header(wire, n, 100, &hdr));

    // Reject RSV != 0.
    u8 bad_rsv[2] = {0x91, 0x00};
    expect_should_be(NET_WS_ERR_PROTOCOL, net_ws_decode_frame_header(bad_rsv, 2, 1024, &hdr));

    // Reject fragmented control frame (FIN=0, PING).
    u8 bad_ctrl_frag[2] = {0x09, 0x00};
    expect_should_be(NET_WS_ERR_PROTOCOL, net_ws_decode_frame_header(bad_ctrl_frag, 2, 1024, &hdr));

    // Reject >125B control frame.
    u8 bad_ctrl_len[4] = {0x89, 126, 0x00, 126};
    expect_should_be(NET_WS_ERR_PROTOCOL, net_ws_decode_frame_header(bad_ctrl_len, 4, 1024, &hdr));

    // Reject 64-bit length with MSB set.
    u8 bad_msb[10] = {0x82, 127, 0x80, 0, 0, 0, 0, 0, 0, 1};
    expect_should_be(NET_WS_ERR_PROTOCOL, net_ws_decode_frame_header(bad_msb, 10, 0, &hdr));

    return true;
}

static u8 run_ws_echo_roundtrip(b8 use_tls) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_WS_SERVER_CONFIG scfg = {0};
    scfg.bind_address = net_address_loopback_v4(0);
    scfg.reuse_address = true;
    scfg.use_tls = use_tls;
    if (use_tls) {
        scfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
        scfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
        scfg.key_pem = NET_TEST_SERVER_KEY_PEM;
        scfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
    }
    NET_WS_SERVER* srv = net_ws_server_create(&scfg);
    expect_to_be_true(srv != 0);
    u16 port = net_ws_server_local_address(srv).port;

    char url[128];
    snprintf(url, sizeof(url), "%s://%s:%u/ws", use_tls ? "wss" : "ws", use_tls ? "localhost" : "127.0.0.1", (u32)port);

    NET_WS_CLIENT_CONFIG ccfg = {0};
    ccfg.url = url;
    if (use_tls) {
        ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
        ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    }
    NET_WS_CONN* client = net_ws_client_connect(&ccfg);
    expect_to_be_true(client != 0);

    NET_WS_CONN* server_conn = 0;
    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline) {
        net_ws_server_poll(srv);
        if (!server_conn) server_conn = net_ws_server_accept(srv);
        if (server_conn) net_ws_conn_poll(server_conn);
        net_ws_conn_poll(client);
        if (server_conn && net_ws_conn_state(client) == NET_WS_STATE_OPEN && net_ws_conn_state(server_conn) == NET_WS_STATE_OPEN) break;
        platform_sleep(1);
    }
    expect_to_be_true(server_conn != 0);
    expect_should_be(NET_WS_STATE_OPEN, net_ws_conn_state(client));
    expect_should_be(NET_WS_STATE_OPEN, net_ws_conn_state(server_conn));

    // Send fragmented TEXT message with an interleaved PING in between.
    expect_should_be(NET_WS_OK, net_ws_conn_send_raw_frame(client, NET_WS_OP_TEXT, false, "hello-", 6));
    expect_should_be(NET_WS_OK, net_ws_conn_send_ping(client, "kp", 2));
    expect_should_be(NET_WS_OK, net_ws_conn_send_raw_frame(client, NET_WS_OP_CONTINUATION, true, "fragmented-ws", 13));

    char rx[256] = {0};
    u32 rx_sz = 0;
    NET_WS_MSG_TYPE rx_type = NET_WS_MSG_NONE;
    b8 got_msg = false;
    b8 got_pong = false;
    u8 pong[16] = {0};
    u32 pong_sz = 0;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!got_msg || !got_pong)) {
        net_ws_conn_poll(server_conn);
        net_ws_conn_poll(client);
        if (!got_msg && net_ws_conn_recv(server_conn, rx, sizeof(rx), &rx_sz, &rx_type) == NET_WS_OK) {
            got_msg = true;
        }
        if (!got_pong && net_ws_conn_take_pong(client, pong, sizeof(pong), &pong_sz)) {
            got_pong = true;
        }
        platform_sleep(1);
    }
    expect_to_be_true(got_msg);
    expect_should_be(NET_WS_MSG_TEXT, rx_type);
    expect_should_be(19U, rx_sz);
    expect_to_be_true(memcmp(rx, "hello-fragmented-ws", 19) == 0);
    expect_to_be_true(got_pong);
    expect_should_be(2U, pong_sz);
    expect_to_be_true(memcmp(pong, "kp", 2) == 0);

    // Binary echo.
    u8 bin[512];
    for (u32 i = 0; i < sizeof(bin); ++i) bin[i] = (u8)(i * 7U + 3U);
    expect_should_be(NET_WS_OK, net_ws_conn_send(server_conn, NET_WS_MSG_BINARY, bin, sizeof(bin)));
    u8 rx_bin[512] = {0};
    got_msg = false;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && !got_msg) {
        net_ws_conn_poll(server_conn);
        net_ws_conn_poll(client);
        if (net_ws_conn_recv(client, rx_bin, sizeof(rx_bin), &rx_sz, &rx_type) == NET_WS_OK) got_msg = true;
        else platform_sleep(1);
    }
    expect_to_be_true(got_msg);
    expect_should_be(NET_WS_MSG_BINARY, rx_type);
    expect_should_be((u32)sizeof(bin), rx_sz);
    expect_to_be_true(memcmp(rx_bin, bin, sizeof(bin)) == 0);

    // Graceful close with code 1000.
    expect_should_be(NET_WS_OK, net_ws_conn_close(client, 1000, "bye"));
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline) {
        net_ws_conn_poll(server_conn);
        net_ws_conn_poll(client);
        if (net_ws_conn_state(client) == NET_WS_STATE_CLOSED && net_ws_conn_state(server_conn) == NET_WS_STATE_CLOSED) break;
        platform_sleep(1);
    }
    expect_should_be(1000U, (u32)net_ws_conn_close_code(client));
    expect_should_be(1000U, (u32)net_ws_conn_close_code(server_conn));

    net_ws_conn_destroy(client);
    net_ws_conn_destroy(server_conn);
    net_ws_server_destroy(srv);
    expect_to_be_true(ymemory_checkpoint_end(&cp, use_tls ? "net_ws wss echo" : "net_ws ws echo"));
    return true;
}

static u8 should_echo_ws_and_wss_and_reject_untrusted(void) {
    if (!run_ws_echo_roundtrip(false)) return false;
    if (!run_ws_echo_roundtrip(true)) return false;

    // Verify wss:// rejects untrusted self-signed server cert.
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_WS_SERVER_CONFIG scfg = {0};
    scfg.bind_address = net_address_loopback_v4(0);
    scfg.reuse_address = true;
    scfg.use_tls = true;
    scfg.cert_pem = NET_TEST_UNTRUSTED_CERT_PEM;
    scfg.cert_pem_size = (u32)(sizeof(NET_TEST_UNTRUSTED_CERT_PEM) - 1U);
    scfg.key_pem = NET_TEST_UNTRUSTED_KEY_PEM;
    scfg.key_pem_size = (u32)(sizeof(NET_TEST_UNTRUSTED_KEY_PEM) - 1U);
    NET_WS_SERVER* srv = net_ws_server_create(&scfg);
    expect_to_be_true(srv != 0);

    char url[128];
    snprintf(url, sizeof(url), "wss://localhost:%u/", (u32)net_ws_server_local_address(srv).port);
    NET_WS_CLIENT_CONFIG ccfg = {0};
    ccfg.url = url;
    ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
    ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    NET_WS_CONN* client = net_ws_client_connect(&ccfg);
    expect_to_be_true(client != 0);

    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && net_ws_conn_state(client) != NET_WS_STATE_CLOSED) {
        net_ws_server_poll(srv);
        net_ws_conn_poll(client);
        platform_sleep(1);
    }
    expect_should_be(NET_WS_STATE_CLOSED, net_ws_conn_state(client));
    expect_should_be(NET_WS_ERR_CERT_VERIFY, net_ws_conn_last_error(client));

    net_ws_conn_destroy(client);
    net_ws_server_destroy(srv);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_ws wss reject untrusted"));
    return true;
}

static u8 run_ynet_over_ws_transport(b8 use_tls) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_TRANSPORT_WS_CONFIG scfg = {0};
    scfg.is_server = true;
    scfg.server_bind_address = net_address_loopback_v4(0);
    scfg.reuse_address = true;
    scfg.use_tls = use_tls;
    scfg.max_peers = 4;
    if (use_tls) {
        scfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
        scfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
        scfg.key_pem = NET_TEST_SERVER_KEY_PEM;
        scfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
    }
    NET_TRANSPORT s_tr = {0};
    expect_to_be_true(net_transport_ws_create(&scfg, &s_tr));
    u16 port = net_transport_ws_local_address(&s_tr).port;

    NET_TRANSPORT_WS_CONFIG ccfg = {0};
    ccfg.is_server = false;
    ccfg.max_peers = 4;
    if (use_tls) {
        ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
        ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    }
    NET_TRANSPORT c_tr = {0};
    expect_to_be_true(net_transport_ws_create(&ccfg, &c_tr));

    char url[128];
    snprintf(url, sizeof(url), "%s://%s:%u/ynet", use_tls ? "wss" : "ws", use_tls ? "localhost" : "127.0.0.1", (u32)port);
    NET_PEER_ID c_peer_id = net_transport_ws_connect(&c_tr, url);
    expect_to_be_true(net_peer_id_is_valid(c_peer_id));

    YNET_CONFIG ys_cfg = {0};
    ys_cfg.transport = &s_tr;
    ys_cfg.accept_incoming = true;
    ys_cfg.max_peers = 4;
    YNET_ENDPOINT* srv_ep = ynet_endpoint_create(&ys_cfg);
    expect_to_be_true(srv_ep != 0);

    YNET_CONFIG yc_cfg = {0};
    yc_cfg.transport = &c_tr;
    yc_cfg.max_peers = 4;
    YNET_ENDPOINT* cli_ep = ynet_endpoint_create(&yc_cfg);
    expect_to_be_true(cli_ep != 0);

    f64 now = 0.0;
    YNET_PEER_HANDLE cli_handle = YNET_PEER_HANDLE_INVALID;
    YNET_PEER_HANDLE srv_handle = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli_ep, c_peer_id, now, &cli_handle));

    b8 cli_connected = false, srv_connected = false;
    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!cli_connected || !srv_connected)) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT ev;
        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) cli_connected = true;
        }
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                srv_connected = true;
                srv_handle = ev.peer;
            }
        }
        platform_sleep(1);
    }
    expect_to_be_true(cli_connected);
    expect_to_be_true(srv_connected);

    // Send messages on all 4 channels (incl. a 4 KB fragmented reliable message).
    u8 large_payload[4096];
    for (u32 i = 0; i < sizeof(large_payload); ++i) large_payload[i] = (u8)((i * 19U + 5U) & 0xFFU);

    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_handle, YNET_CHANNEL_UNRELIABLE, "u0", 2, now));
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_handle, YNET_CHANNEL_UNRELIABLE_SEQUENCED, "u1", 2, now));
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_handle, YNET_CHANNEL_RELIABLE_ORDERED, large_payload, sizeof(large_payload), now));
    expect_should_be(YNET_OK, ynet_send(srv_ep, srv_handle, YNET_CHANNEL_RELIABLE_UNORDERED, "ru-reply", 8, now));

    b8 got_u0 = false, got_u1 = false, got_ro = false, got_ru = false;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!got_u0 || !got_u1 || !got_ro || !got_ru)) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                if (ev.channel_id == YNET_CHANNEL_UNRELIABLE && ev.data_size == 2 && memcmp(ev.data, "u0", 2) == 0) got_u0 = true;
                if (ev.channel_id == YNET_CHANNEL_UNRELIABLE_SEQUENCED && ev.data_size == 2 && memcmp(ev.data, "u1", 2) == 0) got_u1 = true;
                if (ev.channel_id == YNET_CHANNEL_RELIABLE_ORDERED && ev.data_size == sizeof(large_payload) && memcmp(ev.data, large_payload, sizeof(large_payload)) == 0) got_ro = true;
            }
        }
        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE && ev.channel_id == YNET_CHANNEL_RELIABLE_UNORDERED && ev.data_size == 8 && memcmp(ev.data, "ru-reply", 8) == 0) {
                got_ru = true;
            }
        }
        platform_sleep(1);
    }
    expect_to_be_true(got_u0);
    expect_to_be_true(got_u1);
    expect_to_be_true(got_ro);
    expect_to_be_true(got_ru);

    ynet_endpoint_destroy(cli_ep);
    ynet_endpoint_destroy(srv_ep);
    net_transport_shutdown(&c_tr);
    net_transport_shutdown(&s_tr);
    expect_to_be_true(ymemory_checkpoint_end(&cp, use_tls ? "ynet over wss transport" : "ynet over ws transport"));
    return true;
}

static u8 should_run_ynet_unmodified_over_ws_and_wss_transport(void) {
    if (!run_ynet_over_ws_transport(false)) return false;
    if (!run_ynet_over_ws_transport(true)) return false;
    return true;
}

void net_ws_register_tests(void) {
    test_manager_register_test(should_validate_rfc6455_accept_key_and_framing, "Net WS: RFC 6455 accept key, framing, masking & protocol rejection");
    test_manager_register_test(should_echo_ws_and_wss_and_reject_untrusted, "Net WS: localhost ws:// & wss:// echo, fragmentation, ping/pong & close");
    test_manager_register_test(should_run_ynet_unmodified_over_ws_and_wss_transport, "Net WS: ynet encrypted handshake & 4-channel exchange over net_transport_ws");
}

#else

void net_ws_register_tests(void) {}

#endif
