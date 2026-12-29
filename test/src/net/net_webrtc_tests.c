#include "../expect.h"
#include "../test_manager.h"

#include "net_test_certs.h"

#include <core/ymemory.h>
#include <net/net_transport_webrtc.h>
#include <net/net_webrtc_plugin.h>
#include <net/net_webrtc_signal.h>
#include <net/ynet.h>
#include <platform/platform.h>

#include <stdio.h>
#include <string.h>

#if !defined(YNET_DISABLED)

// ---------------------------------------------------------------------------
// Test 1: Pure-C signaling JSON codec & strict validation
// ---------------------------------------------------------------------------

static u8 should_encode_decode_and_validate_webrtc_signal_messages(void) {
    char wire[1024];
    char payload_buf[1024];
    u32 wire_len = 0;

    // JOIN
    NET_WEBRTC_SIGNAL_MSG join = {0};
    join.type = NET_WEBRTC_SIGNAL_MSG_JOIN;
    strcpy(join.room, "lobby-1");
    strcpy(join.from, "alice");
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_encode(&join, wire, sizeof(wire), &wire_len));

    NET_WEBRTC_SIGNAL_MSG dec = {0};
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_decode(wire, wire_len, &dec, payload_buf, sizeof(payload_buf)));
    expect_should_be(NET_WEBRTC_SIGNAL_MSG_JOIN, dec.type);
    expect_to_be_true(strcmp(dec.room, "lobby-1") == 0);
    expect_to_be_true(strcmp(dec.from, "alice") == 0);
    expect_should_be(0U, dec.payload_len);

    // OFFER with \r\n, quotes, and backslash
    const char* sdp = "v=0\r\no=- 123 2 IN IP4 127.0.0.1\r\ns=\"test\\sdp\"\r\n";
    NET_WEBRTC_SIGNAL_MSG offer = {0};
    offer.type = NET_WEBRTC_SIGNAL_MSG_OFFER;
    strcpy(offer.room, "lobby-1");
    strcpy(offer.from, "alice");
    strcpy(offer.to, "bob");
    offer.payload = sdp;
    offer.payload_len = (u32)strlen(sdp);
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_encode(&offer, wire, sizeof(wire), &wire_len));
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_decode(wire, wire_len, &dec, payload_buf, sizeof(payload_buf)));
    expect_should_be(NET_WEBRTC_SIGNAL_MSG_OFFER, dec.type);
    expect_to_be_true(strcmp(dec.to, "bob") == 0);
    expect_to_be_true(dec.payload != 0 && strcmp(dec.payload, sdp) == 0);

    // ICE with mid
    const char* cand = "candidate:1 1 UDP 2122252543 127.0.0.1 54321 typ host";
    NET_WEBRTC_SIGNAL_MSG ice = {0};
    ice.type = NET_WEBRTC_SIGNAL_MSG_ICE;
    strcpy(ice.room, "lobby-1");
    strcpy(ice.from, "bob");
    strcpy(ice.to, "alice");
    strcpy(ice.mid, "0");
    ice.payload = cand;
    ice.payload_len = (u32)strlen(cand);
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_encode(&ice, wire, sizeof(wire), &wire_len));
    expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_decode(wire, wire_len, &dec, payload_buf, sizeof(payload_buf)));
    expect_should_be(NET_WEBRTC_SIGNAL_MSG_ICE, dec.type);
    expect_to_be_true(strcmp(dec.mid, "0") == 0);
    expect_to_be_true(strcmp(dec.payload, cand) == 0);

    // Reject insufficient encode buffer
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_TOO_LARGE, net_webrtc_signal_encode(&offer, wire, 12, &wire_len));

    // Reject malformed/invalid inputs
    const char* bad_cases[] = {
        "{}",
        "{\"type\":\"join\",\"room\":\"r1\"}",                              // missing from
        "{\"type\":\"bogus\",\"room\":\"r1\",\"from\":\"a\"}",              // unknown type
        "{\"type\":\"offer\",\"room\":\"r1\",\"from\":\"a\"}",              // missing sdp
        "{\"type\":\"ice\",\"room\":\"r1\",\"from\":\"a\",\"candidate\":\"\"}", // empty candidate
        "{\"type\":\"join\",\"room\":\"bad room\",\"from\":\"a\"}",         // space in room ID
        "{\"type\":\"join\",\"room\":\"r1\",\"from\":\"a\"} trailing",      // trailing garbage
        "{\"type\":\"join\",\"room\":\"r1\",\"from\":\"a\",\"x\":\"y\"}",   // unknown field
        "{\"type\":\"join\",\"room\":\"r1\n\",\"from\":\"a\"}",             // unescaped control char
    };
    for (u32 i = 0; i < (u32)(sizeof(bad_cases) / sizeof(bad_cases[0])); ++i) {
        expect_should_be(
            NET_WEBRTC_SIGNAL_ERR_MALFORMED,
            net_webrtc_signal_decode(bad_cases[i], (u32)strlen(bad_cases[i]), &dec, payload_buf, sizeof(payload_buf)));
    }

    // Reject oversized wire
    expect_should_be(
        NET_WEBRTC_SIGNAL_ERR_TOO_LARGE,
        net_webrtc_signal_decode(wire, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, &dec, payload_buf, sizeof(payload_buf)));

    return true;
}

// ---------------------------------------------------------------------------
// Test 2: ICE validation, -Dwebrtc=false stub, and mock loopback + ynet
// ---------------------------------------------------------------------------

typedef struct MOCK_RTC_PEER {
    NET_WEBRTC_PEER_CALLBACKS cbs;
    struct MOCK_RTC_PEER* remote;
    b8 is_offerer;
    b8 connected;
} MOCK_RTC_PEER;

static MOCK_RTC_PEER* g_mock_slot_a = 0;
static MOCK_RTC_PEER* g_mock_slot_b = 0;

static void* mock_peer_create(const NET_WEBRTC_PEER_CREATE_PARAMS* params, const NET_WEBRTC_PEER_CALLBACKS* cbs) {
    MOCK_RTC_PEER* p = (MOCK_RTC_PEER*)yallocate(sizeof(MOCK_RTC_PEER), MEMORY_TAG_NET);
    if (!p) return 0;
    yzero_memory(p, sizeof(*p));
    p->cbs = *cbs;
    p->is_offerer = params->is_offerer;
    if (!g_mock_slot_a) g_mock_slot_a = p;
    else if (!g_mock_slot_b) g_mock_slot_b = p;

    if (params->is_offerer && cbs->on_signal) {
        cbs->on_signal(cbs->user_data, NET_WEBRTC_SIG_LOCAL_OFFER, "mock-offer-sdp", "");
    }
    return p;
}

static void mock_peer_destroy(void* handle) {
    MOCK_RTC_PEER* p = (MOCK_RTC_PEER*)handle;
    if (!p) return;
    if (p->remote) {
        p->remote->remote = 0;
        p->remote = 0;
    }
    if (g_mock_slot_a == p) g_mock_slot_a = 0;
    if (g_mock_slot_b == p) g_mock_slot_b = 0;
    yfree(p);
}

static b8 mock_peer_set_remote_desc(void* handle, b8 is_offer, const char* sdp) {
    (void)sdp;
    MOCK_RTC_PEER* p = (MOCK_RTC_PEER*)handle;
    if (!p) return false;
    if (is_offer) {
        if (p->cbs.on_signal) {
            p->cbs.on_signal(p->cbs.user_data, NET_WEBRTC_SIG_LOCAL_ANSWER, "mock-answer-sdp", "");
        }
    } else if (g_mock_slot_a && g_mock_slot_b) {
        g_mock_slot_a->remote = g_mock_slot_b;
        g_mock_slot_b->remote = g_mock_slot_a;
        g_mock_slot_a->connected = true;
        g_mock_slot_b->connected = true;
        if (g_mock_slot_a->cbs.on_state) g_mock_slot_a->cbs.on_state(g_mock_slot_a->cbs.user_data, NET_PEER_CONNECTED);
        if (g_mock_slot_b->cbs.on_state) g_mock_slot_b->cbs.on_state(g_mock_slot_b->cbs.user_data, NET_PEER_CONNECTED);
    }
    return true;
}

static b8 mock_peer_add_ice(void* handle, const char* candidate, const char* mid) {
    (void)handle;
    (void)candidate;
    (void)mid;
    return true;
}

static NET_TRANSPORT_RESULT mock_peer_send(void* handle, const void* data, u32 size) {
    MOCK_RTC_PEER* p = (MOCK_RTC_PEER*)handle;
    if (!p || !p->connected || !p->remote) return NET_TRANSPORT_ERR_DISCONNECTED;
    if (p->remote->cbs.on_message) {
        p->remote->cbs.on_message(p->remote->cbs.user_data, (const u8*)data, size);
    }
    return NET_TRANSPORT_OK;
}

static void mock_peer_close(void* handle) {
    MOCK_RTC_PEER* p = (MOCK_RTC_PEER*)handle;
    if (!p) return;
    p->connected = false;
    if (p->cbs.on_state) p->cbs.on_state(p->cbs.user_data, NET_PEER_DISCONNECTED);
}

static const NET_WEBRTC_PLUGIN g_mock_plugin = {
    .version = NET_WEBRTC_PLUGIN_VERSION,
    .name = "mock_webrtc",
    .set_random = 0,
    .peer_create = mock_peer_create,
    .peer_destroy = mock_peer_destroy,
    .peer_set_remote_description = mock_peer_set_remote_desc,
    .peer_add_remote_candidate = mock_peer_add_ice,
    .peer_send = mock_peer_send,
    .peer_close = mock_peer_close,
    .runtime_cleanup = 0,
};

static u8 should_validate_ice_and_run_ynet_over_mock_webrtc(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    // Valid ICE URLs
    const char* valid_urls[] = {
        "stun:stun.example.org:3478",
        "stuns:stun.example.org",
        "turn:127.0.0.1:3478?transport=udp",
        "turns:[::1]:5349?transport=tcp",
        "STUN:localhost:19302",
    };
    for (u32 i = 0; i < (u32)(sizeof(valid_urls) / sizeof(valid_urls[0])); ++i) {
        NET_WEBRTC_ICE_SERVER s = { .url = valid_urls[i], .username = "user", .credential = "pass" };
        expect_to_be_true(net_transport_webrtc_validate_ice_server(&s));
    }

    // Invalid ICE URLs
    const char* invalid_urls[] = {
        "",
        "http://stun.example.org:3478",
        "stun:",
        "stun:host:0",
        "stun:host:99999",
        "stun:host:abc",
        "stun:host with space",
        "stun:host\r\n",
        "stun:host?transport=ws",
        "stun:[::1",
    };
    for (u32 i = 0; i < (u32)(sizeof(invalid_urls) / sizeof(invalid_urls[0])); ++i) {
        NET_WEBRTC_ICE_SERVER s = { .url = invalid_urls[i] };
        expect_to_be_false(net_transport_webrtc_validate_ice_server(&s));
    }

#if !defined(YNET_WEBRTC_NATIVE) && !defined(YPLATFORM_WEB)
    expect_to_be_false(net_transport_webrtc_is_available());
    NET_TRANSPORT empty = {0};
    expect_to_be_false(net_transport_webrtc_create(0, &empty));
#endif

    // Reject conflicting max_retransmits & max_packet_lifetime_ms
    NET_TRANSPORT_WEBRTC_CONFIG bad_cfg = {0};
    bad_cfg.plugin = &g_mock_plugin;
    bad_cfg.channel.max_retransmits = 2;
    bad_cfg.channel.max_packet_lifetime_ms = 50;
    NET_TRANSPORT bad_tr = {0};
    expect_to_be_false(net_transport_webrtc_create(&bad_cfg, &bad_tr));

    // Create two mock transports
    NET_WEBRTC_ICE_SERVER ice = { .url = "stun:127.0.0.1:3478" };
    NET_TRANSPORT_WEBRTC_CONFIG tcfg = {0};
    tcfg.plugin = &g_mock_plugin;
    tcfg.ice_servers = &ice;
    tcfg.ice_server_count = 1;
    tcfg.max_peers = 4;

    NET_TRANSPORT ta = {0}, tb = {0};
    expect_to_be_true(net_transport_webrtc_create(&tcfg, &ta));
    expect_to_be_true(net_transport_webrtc_create(&tcfg, &tb));
    expect_to_be_true(strcmp(net_transport_name(&ta), "webrtc") == 0);

    NET_PEER_ID pa = net_transport_webrtc_create_peer(&ta, true);
    NET_PEER_ID pb = net_transport_webrtc_create_peer(&tb, false);
    expect_to_be_true(net_peer_id_is_valid(pa));
    expect_to_be_true(net_peer_id_is_valid(pb));
    expect_should_be(NET_PEER_CONNECTING, net_transport_peer_state(&ta, pa));
    expect_should_be(NET_TRANSPORT_WOULD_BLOCK, net_transport_send(&ta, pa, "x", 1));

    // Exchange mock SDP
    NET_WEBRTC_SIGNAL_EVENT ev;
    char sdp[256];
    expect_to_be_true(net_transport_webrtc_poll_signal(&ta, &ev, sdp, sizeof(sdp)));
    expect_should_be(NET_WEBRTC_SIG_LOCAL_OFFER, ev.type);
    expect_to_be_true(net_transport_webrtc_set_remote_description(&tb, pb, true, sdp));

    expect_to_be_true(net_transport_webrtc_poll_signal(&tb, &ev, sdp, sizeof(sdp)));
    expect_should_be(NET_WEBRTC_SIG_LOCAL_ANSWER, ev.type);
    expect_to_be_true(net_transport_webrtc_set_remote_description(&ta, pa, false, sdp));

    expect_should_be(NET_PEER_CONNECTED, net_transport_peer_state(&ta, pa));
    expect_should_be(NET_PEER_CONNECTED, net_transport_peer_state(&tb, pb));

    // Oversized packet rejected
    u8 huge[NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE + 16];
    memset(huge, 0x5A, sizeof(huge));
    expect_should_be(NET_TRANSPORT_ERR_TOO_LARGE, net_transport_send(&ta, pa, huge, sizeof(huge)));

    // Run unmodified ynet over mock WebRTC transport
    YNET_CONFIG y_srv_cfg = { .transport = &tb, .accept_incoming = true, .max_peers = 4 };
    YNET_CONFIG y_cli_cfg = { .transport = &ta, .max_peers = 4 };
    YNET_ENDPOINT* srv_ep = ynet_endpoint_create(&y_srv_cfg);
    YNET_ENDPOINT* cli_ep = ynet_endpoint_create(&y_cli_cfg);
    expect_to_be_true(srv_ep != 0 && cli_ep != 0);

    f64 now = 0.0;
    YNET_PEER_HANDLE cli_h = YNET_PEER_HANDLE_INVALID;
    YNET_PEER_HANDLE srv_h = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli_ep, pa, now, &cli_h));

    b8 c_ok = false, s_ok = false;
    for (u32 step = 0; step < 50 && (!c_ok || !s_ok); ++step) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT yev;
        while (ynet_poll_event(cli_ep, &yev)) {
            if (yev.type == YNET_EVENT_CONNECTED) c_ok = true;
        }
        while (ynet_poll_event(srv_ep, &yev)) {
            if (yev.type == YNET_EVENT_CONNECTED) {
                s_ok = true;
                srv_h = yev.peer;
            }
        }
    }
    expect_to_be_true(c_ok && s_ok);

    u8 large[4096];
    for (u32 i = 0; i < sizeof(large); ++i) large[i] = (u8)((i * 13U + 7U) & 0xFFU);
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_h, YNET_CHANNEL_UNRELIABLE, "unrel", 5, now));
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_h, YNET_CHANNEL_RELIABLE_ORDERED, large, sizeof(large), now));
    expect_should_be(YNET_OK, ynet_send(srv_ep, srv_h, YNET_CHANNEL_RELIABLE_UNORDERED, "reply", 5, now));

    b8 got_u = false, got_l = false, got_r = false;
    for (u32 step = 0; step < 100 && (!got_u || !got_l || !got_r); ++step) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT yev;
        while (ynet_poll_event(srv_ep, &yev)) {
            if (yev.type == YNET_EVENT_MESSAGE) {
                if (yev.channel_id == YNET_CHANNEL_UNRELIABLE && yev.data_size == 5 && memcmp(yev.data, "unrel", 5) == 0) got_u = true;
                if (yev.channel_id == YNET_CHANNEL_RELIABLE_ORDERED && yev.data_size == sizeof(large) && memcmp(yev.data, large, sizeof(large)) == 0) got_l = true;
            }
        }
        while (ynet_poll_event(cli_ep, &yev)) {
            if (yev.type == YNET_EVENT_MESSAGE && yev.channel_id == YNET_CHANNEL_RELIABLE_UNORDERED && yev.data_size == 5 && memcmp(yev.data, "reply", 5) == 0) got_r = true;
        }
    }
    expect_to_be_true(got_u && got_l && got_r);

    // Verify generational peer handle invalidation on disconnect & slot reuse
    ynet_endpoint_destroy(cli_ep);
    ynet_endpoint_destroy(srv_ep);
    net_transport_disconnect(&ta, pa);
    expect_should_be(NET_PEER_DISCONNECTED, net_transport_peer_state(&ta, pa));
    expect_should_be(NET_TRANSPORT_ERR_UNKNOWN_PEER, net_transport_send(&ta, pa, "stale", 5));
    NET_PEER_ID pa2 = net_transport_webrtc_create_peer(&ta, true);
    expect_to_be_true(net_peer_id_is_valid(pa2));
    expect_to_be_false(net_peer_id_equals(pa, pa2));
    expect_should_be(NET_PEER_DISCONNECTED, net_transport_peer_state(&ta, pa));

    net_transport_shutdown(&ta);
    net_transport_shutdown(&tb);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "webrtc mock & ynet"));
    return true;
}

#if !defined(YPLATFORM_WEB)

// ---------------------------------------------------------------------------
// Test 3: Localhost signaling relay over net_ws (ws:// & wss://)
// ---------------------------------------------------------------------------

static u8 run_signaling_relay_test(b8 use_tls) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_WEBRTC_SIGNAL_RELAY_CONFIG rcfg = {0};
    rcfg.bind_address = net_address_loopback_v4(0);
    rcfg.reuse_address = true;
    rcfg.use_tls = use_tls;
    if (use_tls) {
        rcfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
        rcfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
        rcfg.key_pem = NET_TEST_SERVER_KEY_PEM;
        rcfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
    }
    NET_WEBRTC_SIGNAL_RELAY* relay = net_webrtc_signal_relay_create(&rcfg);
    expect_to_be_true(relay != 0);
    u16 port = net_webrtc_signal_relay_local_address(relay).port;

    char url[128];
    snprintf(url, sizeof(url), "%s://%s:%u/sig", use_tls ? "wss" : "ws", use_tls ? "localhost" : "127.0.0.1", (u32)port);

    NET_WEBRTC_SIGNAL_CLIENT_CONFIG acfg = {0};
    acfg.url = url;
    acfg.room = "match-1";
    acfg.local_id = "alice";
    if (use_tls) {
        acfg.ca_pem = NET_TEST_CA_CERT_PEM;
        acfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    }
    NET_WEBRTC_SIGNAL_CLIENT_CONFIG bcfg = acfg;
    bcfg.local_id = "bob";

    NET_WEBRTC_SIGNAL_CLIENT* alice = net_webrtc_signal_client_create(&acfg);
    NET_WEBRTC_SIGNAL_CLIENT* bob = net_webrtc_signal_client_create(&bcfg);
    expect_to_be_true(alice != 0 && bob != 0);

    b8 alice_saw_bob_join = false;
    b8 bob_saw_alice_join = false;
    b8 bob_got_offer = false;
    b8 alice_got_answer = false;
    b8 offer_sent = false;
    b8 answer_sent = false;
    char pbuf[1024];

    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!bob_got_offer || !alice_got_answer)) {
        net_webrtc_signal_relay_poll(relay);
        net_webrtc_signal_client_poll(alice);
        net_webrtc_signal_client_poll(bob);

        NET_WEBRTC_SIGNAL_MSG msg;
        while (net_webrtc_signal_client_recv(alice, &msg, pbuf, sizeof(pbuf)) == NET_WEBRTC_SIGNAL_OK) {
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_JOIN && strcmp(msg.from, "bob") == 0) alice_saw_bob_join = true;
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_ANSWER && strcmp(msg.from, "bob") == 0 && strcmp(msg.payload, "sdp-ans") == 0) alice_got_answer = true;
        }
        while (net_webrtc_signal_client_recv(bob, &msg, pbuf, sizeof(pbuf)) == NET_WEBRTC_SIGNAL_OK) {
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_JOIN && strcmp(msg.from, "alice") == 0) bob_saw_alice_join = true;
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_OFFER && strcmp(msg.from, "alice") == 0 && strcmp(msg.payload, "sdp-off") == 0) bob_got_offer = true;
        }

        if (alice_saw_bob_join && !offer_sent) {
            NET_WEBRTC_SIGNAL_MSG off = { .type = NET_WEBRTC_SIGNAL_MSG_OFFER, .payload = "sdp-off", .payload_len = 7 };
            strcpy(off.to, "bob");
            expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_client_send(alice, &off));
            offer_sent = true;
        }
        if (bob_got_offer && !answer_sent) {
            NET_WEBRTC_SIGNAL_MSG ans = { .type = NET_WEBRTC_SIGNAL_MSG_ANSWER, .payload = "sdp-ans", .payload_len = 7 };
            strcpy(ans.to, "alice");
            expect_should_be(NET_WEBRTC_SIGNAL_OK, net_webrtc_signal_client_send(bob, &ans));
            answer_sent = true;
        }
        platform_sleep(1);
    }

    expect_to_be_true(alice_saw_bob_join && bob_saw_alice_join && bob_got_offer && alice_got_answer);

    // Verify LEAVE notification when bob disconnects
    net_webrtc_signal_client_destroy(bob);
    b8 alice_saw_bob_leave = false;
    deadline = platform_get_absolute_time() + 3.0;
    while (platform_get_absolute_time() < deadline && !alice_saw_bob_leave) {
        net_webrtc_signal_relay_poll(relay);
        net_webrtc_signal_client_poll(alice);
        NET_WEBRTC_SIGNAL_MSG msg;
        while (net_webrtc_signal_client_recv(alice, &msg, pbuf, sizeof(pbuf)) == NET_WEBRTC_SIGNAL_OK) {
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_LEAVE && strcmp(msg.from, "bob") == 0) alice_saw_bob_leave = true;
        }
        platform_sleep(1);
    }
    expect_to_be_true(alice_saw_bob_leave);

    net_webrtc_signal_client_destroy(alice);
    net_webrtc_signal_relay_destroy(relay);
    expect_to_be_true(ymemory_checkpoint_end(&cp, use_tls ? "webrtc signal relay wss" : "webrtc signal relay ws"));
    return true;
}

static u8 should_route_signaling_over_localhost_ws_and_wss_relay(void) {
    if (!run_signaling_relay_test(false)) return false;
    if (!run_signaling_relay_test(true)) return false;
    return true;
}

#endif  // !YPLATFORM_WEB

// ---------------------------------------------------------------------------
// Test 4: Real libdatachannel localhost WebRTC DataChannel + relay + ynet
// ---------------------------------------------------------------------------

#if defined(YNET_WEBRTC_NATIVE) && !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_WEB)

#if !defined(YNET_WEBRTC_DIRECT)
#include <core/plugin_loader.h>
extern b8 net_webrtc_create(void* out_interface);
#endif

static void pump_webrtc_signals(
    NET_WEBRTC_SIGNAL_RELAY* relay,
    NET_WEBRTC_SIGNAL_CLIENT* c_offer,
    NET_WEBRTC_SIGNAL_CLIENT* c_answer,
    NET_TRANSPORT* t_offer,
    NET_PEER_ID p_offer,
    NET_TRANSPORT* t_answer,
    NET_PEER_ID p_answer,
    char* sig_buf,
    u32 sig_cap) {
    net_webrtc_signal_relay_poll(relay);
    net_webrtc_signal_client_poll(c_offer);
    net_webrtc_signal_client_poll(c_answer);

    NET_WEBRTC_SIGNAL_EVENT sev;
    while (net_transport_webrtc_poll_signal(t_offer, &sev, sig_buf, sig_cap)) {
        if (sev.type != NET_WEBRTC_SIG_ICE_GATHERING_DONE && net_webrtc_signal_client_state(c_offer) == NET_WS_STATE_OPEN) {
            (void)net_webrtc_signal_client_send_event(c_offer, "answerer", &sev, sig_buf);
        }
    }
    while (net_transport_webrtc_poll_signal(t_answer, &sev, sig_buf, sig_cap)) {
        if (sev.type != NET_WEBRTC_SIG_ICE_GATHERING_DONE && net_webrtc_signal_client_state(c_answer) == NET_WS_STATE_OPEN) {
            (void)net_webrtc_signal_client_send_event(c_answer, "offerer", &sev, sig_buf);
        }
    }

    NET_WEBRTC_SIGNAL_MSG msg;
    while (net_webrtc_signal_client_recv(c_answer, &msg, sig_buf, sig_cap) == NET_WEBRTC_SIGNAL_OK) {
        if (msg.type == NET_WEBRTC_SIGNAL_MSG_OFFER) {
            (void)net_transport_webrtc_set_remote_description(t_answer, p_answer, true, msg.payload);
        } else if (msg.type == NET_WEBRTC_SIGNAL_MSG_ICE) {
            (void)net_transport_webrtc_add_ice_candidate(t_answer, p_answer, msg.payload, msg.mid);
        }
    }
    while (net_webrtc_signal_client_recv(c_offer, &msg, sig_buf, sig_cap) == NET_WEBRTC_SIGNAL_OK) {
        if (msg.type == NET_WEBRTC_SIGNAL_MSG_ANSWER) {
            (void)net_transport_webrtc_set_remote_description(t_offer, p_offer, false, msg.payload);
        } else if (msg.type == NET_WEBRTC_SIGNAL_MSG_ICE) {
            (void)net_transport_webrtc_add_ice_candidate(t_offer, p_offer, msg.payload, msg.mid);
        }
    }
}

static u8 should_exchange_ynet_over_real_libdatachannel_localhost(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

#if !defined(YNET_WEBRTC_DIRECT)
    plugin_builtin_register("net_webrtc", net_webrtc_create);
#endif
    expect_to_be_true(net_transport_webrtc_is_available());

    NET_WEBRTC_SIGNAL_RELAY_CONFIG rcfg = {0};
    rcfg.bind_address = net_address_loopback_v4(0);
    rcfg.reuse_address = true;
    NET_WEBRTC_SIGNAL_RELAY* relay = net_webrtc_signal_relay_create(&rcfg);
    expect_to_be_true(relay != 0);

    char url[128];
    snprintf(url, sizeof(url), "ws://127.0.0.1:%u/sig", (u32)net_webrtc_signal_relay_local_address(relay).port);
    NET_WEBRTC_SIGNAL_CLIENT_CONFIG off_scfg = { .url = url, .room = "rtc-test", .local_id = "offerer" };
    NET_WEBRTC_SIGNAL_CLIENT_CONFIG ans_scfg = { .url = url, .room = "rtc-test", .local_id = "answerer" };
    NET_WEBRTC_SIGNAL_CLIENT* c_offer = net_webrtc_signal_client_create(&off_scfg);
    NET_WEBRTC_SIGNAL_CLIENT* c_answer = net_webrtc_signal_client_create(&ans_scfg);
    expect_to_be_true(c_offer != 0 && c_answer != 0);

    // Wait for both signaling clients to connect before creating WebRTC peers (so initial offer isn't missed).
    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline) {
        net_webrtc_signal_relay_poll(relay);
        net_webrtc_signal_client_poll(c_offer);
        net_webrtc_signal_client_poll(c_answer);
        if (net_webrtc_signal_client_state(c_offer) == NET_WS_STATE_OPEN &&
            net_webrtc_signal_client_state(c_answer) == NET_WS_STATE_OPEN) {
            break;
        }
        platform_sleep(1);
    }
    expect_should_be(NET_WS_STATE_OPEN, net_webrtc_signal_client_state(c_offer));
    expect_should_be(NET_WS_STATE_OPEN, net_webrtc_signal_client_state(c_answer));

    // Unreliable/unordered DataChannel (UDP-like for ynet).
    NET_TRANSPORT_WEBRTC_CONFIG tcfg = {0};
    tcfg.channel.ordered = false;
    tcfg.channel.max_retransmits = 0;
    tcfg.channel.reliable = false;
    tcfg.max_peers = 4;

    NET_TRANSPORT t_offer = {0}, t_answer = {0};
    expect_to_be_true(net_transport_webrtc_create(&tcfg, &t_offer));
    expect_to_be_true(net_transport_webrtc_create(&tcfg, &t_answer));

    NET_PEER_ID p_answer = net_transport_webrtc_create_peer(&t_answer, false);
    NET_PEER_ID p_offer = net_transport_webrtc_create_peer(&t_offer, true);
    expect_to_be_true(net_peer_id_is_valid(p_offer) && net_peer_id_is_valid(p_answer));

    char* sig_buf = (char*)yallocate(NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U, MEMORY_TAG_NET);
    expect_to_be_true(sig_buf != 0);

    deadline = platform_get_absolute_time() + 10.0;
    while (platform_get_absolute_time() < deadline) {
        pump_webrtc_signals(relay, c_offer, c_answer, &t_offer, p_offer, &t_answer, p_answer, sig_buf, NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U);
        net_transport_poll(&t_offer, 0.0);
        net_transport_poll(&t_answer, 0.0);
        if (net_transport_peer_state(&t_offer, p_offer) == NET_PEER_CONNECTED &&
            net_transport_peer_state(&t_answer, p_answer) == NET_PEER_CONNECTED) {
            break;
        }
        platform_sleep(2);
    }
    expect_should_be(NET_PEER_CONNECTED, net_transport_peer_state(&t_offer, p_offer));
    expect_should_be(NET_PEER_CONNECTED, net_transport_peer_state(&t_answer, p_answer));

    // Run unmodified ynet over real WebRTC DataChannels!
    YNET_CONFIG y_srv_cfg = { .transport = &t_answer, .accept_incoming = true, .max_peers = 4 };
    YNET_CONFIG y_cli_cfg = { .transport = &t_offer, .max_peers = 4 };
    YNET_ENDPOINT* srv_ep = ynet_endpoint_create(&y_srv_cfg);
    YNET_ENDPOINT* cli_ep = ynet_endpoint_create(&y_cli_cfg);
    expect_to_be_true(srv_ep != 0 && cli_ep != 0);

    f64 now = 0.0;
    YNET_PEER_HANDLE cli_h = YNET_PEER_HANDLE_INVALID;
    YNET_PEER_HANDLE srv_h = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli_ep, p_offer, now, &cli_h));

    b8 cli_ok = false, srv_ok = false;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!cli_ok || !srv_ok)) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT yev;
        while (ynet_poll_event(cli_ep, &yev)) {
            if (yev.type == YNET_EVENT_CONNECTED) cli_ok = true;
        }
        while (ynet_poll_event(srv_ep, &yev)) {
            if (yev.type == YNET_EVENT_CONNECTED) {
                srv_ok = true;
                srv_h = yev.peer;
            }
        }
        platform_sleep(2);
    }
    expect_to_be_true(cli_ok && srv_ok);

    // Exchange all 4 channels incl. a 4 KB fragmented reliable message
    u8 big[4096];
    for (u32 i = 0; i < sizeof(big); ++i) big[i] = (u8)((i * 29U + 11U) & 0xFFU);
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_h, YNET_CHANNEL_UNRELIABLE, "rtc-u0", 6, now));
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_h, YNET_CHANNEL_UNRELIABLE_SEQUENCED, "rtc-u1", 6, now));
    expect_should_be(YNET_OK, ynet_send(cli_ep, cli_h, YNET_CHANNEL_RELIABLE_ORDERED, big, sizeof(big), now));
    expect_should_be(YNET_OK, ynet_send(srv_ep, srv_h, YNET_CHANNEL_RELIABLE_UNORDERED, "rtc-ru", 6, now));

    b8 got_u0 = false, got_u1 = false, got_ro = false, got_ru = false;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && (!got_u0 || !got_u1 || !got_ro || !got_ru)) {
        now += 0.01;
        ynet_update(cli_ep, now);
        ynet_update(srv_ep, now);
        YNET_EVENT yev;
        while (ynet_poll_event(srv_ep, &yev)) {
            if (yev.type == YNET_EVENT_MESSAGE) {
                if (yev.channel_id == YNET_CHANNEL_UNRELIABLE && yev.data_size == 6 && memcmp(yev.data, "rtc-u0", 6) == 0) got_u0 = true;
                if (yev.channel_id == YNET_CHANNEL_UNRELIABLE_SEQUENCED && yev.data_size == 6 && memcmp(yev.data, "rtc-u1", 6) == 0) got_u1 = true;
                if (yev.channel_id == YNET_CHANNEL_RELIABLE_ORDERED && yev.data_size == sizeof(big) && memcmp(yev.data, big, sizeof(big)) == 0) got_ro = true;
            }
        }
        while (ynet_poll_event(cli_ep, &yev)) {
            if (yev.type == YNET_EVENT_MESSAGE && yev.channel_id == YNET_CHANNEL_RELIABLE_UNORDERED && yev.data_size == 6 && memcmp(yev.data, "rtc-ru", 6) == 0) got_ru = true;
        }
        platform_sleep(2);
    }
    expect_to_be_true(got_u0 && got_u1 && got_ro && got_ru);

    ynet_endpoint_destroy(cli_ep);
    ynet_endpoint_destroy(srv_ep);
    net_transport_shutdown(&t_offer);
    net_transport_shutdown(&t_answer);

    // Quick reliable-channel smoke test
    NET_TRANSPORT_WEBRTC_CONFIG r_cfg = {0};
    r_cfg.channel.reliable = true;
    r_cfg.max_peers = 2;
    expect_to_be_true(net_transport_webrtc_create(&r_cfg, &t_offer));
    expect_to_be_true(net_transport_webrtc_create(&r_cfg, &t_answer));
    p_answer = net_transport_webrtc_create_peer(&t_answer, false);
    p_offer = net_transport_webrtc_create_peer(&t_offer, true);
    deadline = platform_get_absolute_time() + 10.0;
    while (platform_get_absolute_time() < deadline) {
        pump_webrtc_signals(relay, c_offer, c_answer, &t_offer, p_offer, &t_answer, p_answer, sig_buf, NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U);
        if (net_transport_peer_state(&t_offer, p_offer) == NET_PEER_CONNECTED &&
            net_transport_peer_state(&t_answer, p_answer) == NET_PEER_CONNECTED) {
            break;
        }
        platform_sleep(2);
    }
    expect_should_be(NET_PEER_CONNECTED, net_transport_peer_state(&t_offer, p_offer));
    expect_should_be(NET_TRANSPORT_OK, net_transport_send(&t_offer, p_offer, "reliable-ok", 11));
    u8 rx[64] = {0};
    u32 rx_sz = 0;
    NET_PEER_ID from = NET_PEER_ID_INVALID;
    b8 got_rel = false;
    deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline && !got_rel) {
        if (net_transport_recv(&t_answer, rx, sizeof(rx), &rx_sz, &from) == NET_TRANSPORT_OK) got_rel = true;
        else platform_sleep(2);
    }
    expect_to_be_true(got_rel && rx_sz == 11 && memcmp(rx, "reliable-ok", 11) == 0);

    net_transport_shutdown(&t_offer);
    net_transport_shutdown(&t_answer);
    yfree(sig_buf);
    net_webrtc_signal_client_destroy(c_offer);
    net_webrtc_signal_client_destroy(c_answer);
    net_webrtc_signal_relay_destroy(relay);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "real libdatachannel localhost ynet"));
    return true;
}

#endif  // defined(YNET_WEBRTC_NATIVE) && !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_WEB)

void net_webrtc_register_tests(void) {
    test_manager_register_test(should_encode_decode_and_validate_webrtc_signal_messages, "Net WebRTC: signaling JSON codec & strict validation");
    test_manager_register_test(should_validate_ice_and_run_ynet_over_mock_webrtc, "Net WebRTC: ICE validation, generational handles & ynet over mock plugin");
#if !defined(YPLATFORM_WEB)
    test_manager_register_test(should_route_signaling_over_localhost_ws_and_wss_relay, "Net WebRTC: localhost ws:// & wss:// signaling relay");
#endif
#if defined(YNET_WEBRTC_NATIVE) && !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_WEB)
    test_manager_register_test(should_exchange_ynet_over_real_libdatachannel_localhost, "Net WebRTC: real libdatachannel DataChannel + relay + ynet");
#endif
}

#else

void net_webrtc_register_tests(void) {}

#endif
