#include "net/net_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <net/net_http.h>
#include <net/net_interest.h>
#include <net/net_lag_comp.h>
#include <net/net_prediction.h>
#include <net/net_replication.h>
#include <net/net_rpc.h>
#include <net/net_socket.h>
#include <net/net_tls.h>
#include <net/net_transport.h>
#include <net/net_transport_sim.h>
#include <net/net_transport_udp.h>
#include <net/net_transport_webrtc.h>
#include <net/net_transport_ws.h>
#include <net/net_webrtc_signal.h>
#include <net/net_ws.h>
#include <net/ybitstream.h>
#include <net/ynet.h>
#include <net/ynet_channels.h>
#include <net/ynet_crypto.h>

#ifdef YNET_DISABLED

static u8 should_stub_all_networking_when_disabled(void) {
    expect_to_be_false(net_is_available());
    expect_to_be_false(net_sockets_available());
    expect_to_be_false(net_socket_system_init());
    net_socket_system_shutdown();

    NET_ADDRESS addr = net_address_loopback_v4(1234);
    expect_to_be_false(net_address_is_valid(&addr));
    expect_to_be_false(net_address_parse("127.0.0.1:1234", &addr));
    char buf[NET_ADDRESS_STR_MAX];
    expect_to_be_false(net_address_format(&addr, buf, sizeof(buf)));

    NET_SOCKET sock;
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_socket_open(0, &sock));
    expect_to_be_false(net_socket_is_open(&sock));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_socket_send_to(&sock, &addr, "hi", 2, 0));
    u8 rx[16];
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_socket_recv_from(&sock, rx, sizeof(rx), 0, 0));
    expect_to_be_false(net_socket_wait_readable(&sock, 0));
    net_socket_close(&sock);

    NET_TRANSPORT t = {0};
    expect_to_be_false(net_transport_udp_create(0, &t));
    expect_should_be(NET_TRANSPORT_ERR_UNSUPPORTED, net_transport_send(&t, NET_PEER_ID_INVALID, "x", 1));
    expect_should_be(NET_TRANSPORT_ERR_UNSUPPORTED, net_transport_recv(&t, rx, sizeof(rx), 0, 0));
    expect_should_be(NET_PEER_DISCONNECTED, net_transport_peer_state(&t, NET_PEER_ID_INVALID));
    expect_to_be_true(net_sim_network_create(0) == 0);

    YBITSTREAM bs;
    u8 raw[16];
    expect_to_be_false(ybitstream_writer_init(&bs, raw, sizeof(raw)));
    expect_to_be_true(ybitstream_has_error(&bs));
    expect_to_be_false(ybitstream_write_u32(&bs, 42));

    // Step 2: ynet_crypto, ynet_channels, and ynet stubs.
    expect_to_be_false(ynet_crypto_is_available());
    expect_to_be_false(ynet_crypto_random_bytes(rx, sizeof(rx)));
    u8 sk[YNET_CRYPTO_SECRET_KEY_SIZE] = {0}, pk[YNET_CRYPTO_PUBLIC_KEY_SIZE] = {0};
    u8 shared[YNET_CRYPTO_KEY_SIZE] = {0}, nonce[YNET_CRYPTO_NONCE_SIZE] = {0}, tag[YNET_CRYPTO_TAG_SIZE] = {0};
    expect_to_be_false(ynet_crypto_x25519_keypair(sk, pk));
    expect_to_be_false(ynet_crypto_x25519_shared(shared, sk, pk));
    expect_to_be_false(ynet_crypto_aead_encrypt(shared, nonce, 0, 0, rx, 4, rx, tag));
    expect_to_be_false(ynet_crypto_aead_decrypt(shared, nonce, 0, 0, rx, 4, tag, rx));
    YNET_REPLAY_WINDOW rw = {0};
    expect_to_be_false(ynet_replay_window_check(&rw, 1));
    ynet_replay_window_accept(&rw, 1);
    ynet_replay_window_reset(&rw);

    YNET_COOKIE_SECRETS cs = {0};
    expect_to_be_false(ynet_cookie_secrets_init(&cs, 0.0, 60.0));
    expect_to_be_false(ynet_cookie_secrets_maybe_rotate(&cs, 100.0));
    ynet_cookie_secrets_wipe(&cs);

    expect_to_be_true(ynet_channels_create(0, 1000, 32, 0, 0) == 0);
    expect_should_be(YNET_CH_ERR_INVALID, ynet_channels_send(0, 0, rx, 4, 0.0));
    ynet_channels_destroy(0);

    expect_to_be_true(ynet_endpoint_create(0) == 0);
    YNET_PEER_HANDLE ph = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_ERR_UNSUPPORTED, ynet_connect(0, NET_PEER_ID_INVALID, 0.0, &ph));
    expect_should_be(YNET_ERR_UNSUPPORTED, ynet_disconnect(0, ph, 0.0));
    expect_should_be(YNET_ERR_UNSUPPORTED, ynet_send(0, ph, 0, rx, 4, 0.0));
    YNET_EVENT ev;
    expect_to_be_false(ynet_poll_event(0, &ev));
    expect_should_be(YNET_PEER_DISCONNECTED, ynet_peer_state(0, ph));
    ynet_endpoint_destroy(0);

    // Step 3: TCP, DNS, net_tls, net_http, net_ws, and net_transport_ws stubs.
    NET_ADDRESS resolved[2];
    u32 resolved_count = 0;
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_resolve_host("127.0.0.1", 80, resolved, 2, &resolved_count));
    NET_TCP_SOCKET tcp = {0};
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_connect_begin(&addr, &tcp));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_connect_poll(&tcp));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_listen(&addr, 4, true, &tcp));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_accept(&tcp, &tcp));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_send(&tcp, "a", 1, 0));
    expect_should_be(NET_SOCKET_ERR_UNSUPPORTED, net_tcp_recv(&tcp, rx, sizeof(rx), 0));
    expect_should_be(0U, net_tcp_wait(&tcp, true, true, 0));
    expect_to_be_false(net_tcp_is_open(&tcp));
    net_tcp_close(&tcp);

    expect_to_be_false(net_tls_is_available());
    expect_to_be_false(net_tls_system_init());
    net_tls_system_shutdown();
    NET_TLS_RESULT terr = NET_TLS_OK;
    expect_to_be_true(net_tls_client_create(&tcp, 0, &terr) == 0);
    expect_should_be(NET_TLS_ERR_UNSUPPORTED, terr);
    expect_to_be_true(net_tls_server_create(&tcp, 0, &terr) == 0);
    expect_should_be(NET_TLS_ERR_UNSUPPORTED, terr);
    expect_should_be(NET_TLS_ERR_UNSUPPORTED, net_tls_handshake_step(0));
    u8 sha1[20], sha256[32];
    expect_to_be_false(net_tls_sha1(rx, 4, sha1));
    expect_to_be_false(net_tls_sha256(rx, 4, sha256));
    expect_to_be_false(net_tls_base64_encode(rx, 4, buf, sizeof(buf), 0));

    expect_to_be_false(net_http_is_available());
    NET_URL url;
    expect_to_be_false(net_http_parse_url("http://127.0.0.1:80/", &url));
    expect_to_be_true(net_http_client_create(0) == 0);
    NET_HTTP_REQUEST_ID rid = net_http_request(0, 0);
    expect_to_be_false(net_http_request_id_is_valid(rid));
    NET_HTTP_RESPONSE resp = {0};
    expect_to_be_false(net_http_poll_response(0, &resp));
    net_http_response_destroy(&resp);
    net_http_client_destroy(0);

    expect_to_be_false(net_ws_is_available());
    char accept[32];
    expect_to_be_false(net_ws_compute_accept_key("key", accept));
    NET_WS_FRAME_HEADER hdr;
    expect_should_be(NET_WS_ERR_UNSUPPORTED, net_ws_decode_frame_header(rx, 2, 128, &hdr));
    expect_to_be_true(net_ws_client_connect(0) == 0);
    expect_to_be_true(net_ws_server_create(0) == 0);
    expect_to_be_false(net_transport_ws_create(0, &t));
    expect_to_be_false(net_peer_id_is_valid(net_transport_ws_connect(&t, "ws://127.0.0.1:80/")));
    expect_should_be(0U, net_transport_ws_peer_count(&t));

    // Step 4: net_transport_webrtc & net_webrtc_signal stubs.
    expect_to_be_false(net_transport_webrtc_is_available());
    NET_WEBRTC_ICE_SERVER ice = { .url = "stun:127.0.0.1:3478" };
    expect_to_be_false(net_transport_webrtc_validate_ice_server(&ice));
    expect_to_be_false(net_transport_webrtc_register_plugin(0));
    expect_to_be_false(net_transport_webrtc_create(0, &t));
    expect_to_be_false(net_peer_id_is_valid(net_transport_webrtc_create_peer(&t, true)));
    expect_to_be_false(net_transport_webrtc_set_remote_description(&t, NET_PEER_ID_INVALID, true, "sdp"));
    expect_to_be_false(net_transport_webrtc_add_ice_candidate(&t, NET_PEER_ID_INVALID, "cand", "0"));
    NET_WEBRTC_SIGNAL_EVENT sev;
    expect_to_be_false(net_transport_webrtc_poll_signal(&t, &sev, buf, sizeof(buf)));
    expect_should_be(0U, net_transport_webrtc_peer_count(&t));

    NET_WEBRTC_SIGNAL_MSG smsg = { .type = NET_WEBRTC_SIGNAL_MSG_JOIN, .room = "r1", .from = "a" };
    u32 slen = 0;
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED, net_webrtc_signal_encode(&smsg, buf, sizeof(buf), &slen));
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED, net_webrtc_signal_decode("{}", 2, &smsg, buf, sizeof(buf)));
    expect_to_be_true(net_webrtc_signal_client_create(0) == 0);
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED, net_webrtc_signal_client_send(0, &smsg));
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED, net_webrtc_signal_client_send_event(0, "b", &sev, "p"));
    expect_should_be(NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED, net_webrtc_signal_client_recv(0, &smsg, buf, sizeof(buf)));
    net_webrtc_signal_client_destroy(0);
    expect_to_be_true(net_webrtc_signal_relay_create(0) == 0);
    net_webrtc_signal_relay_poll(0);
    expect_should_be(0U, net_webrtc_signal_relay_client_count(0));
    net_webrtc_signal_relay_destroy(0);

    // Step 5: net_replication & net_rpc stubs.
    expect_to_be_false(net_repl_is_available());
    expect_to_be_true(net_repl_create(0) == 0);
    expect_to_be_false(net_repl_register_component(0, 1));
    expect_should_be(0U, net_repl_register_all_components(0));
    expect_to_be_false(net_repl_set_field_quantization(0, 1, "pos", 0));
    expect_to_be_false(net_id_is_valid(net_repl_spawn(0, ENTITY_HANDLE_INVALID, ASSET_ID_NONE, YNET_PEER_HANDLE_INVALID)));
    expect_to_be_false(net_repl_despawn(0, NET_ID_INVALID));
    expect_to_be_false(net_repl_set_owner(0, NET_ID_INVALID, YNET_PEER_HANDLE_INVALID));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(0, NET_ID_INVALID)));
    expect_to_be_false(net_id_is_valid(net_repl_find_net_id(0, ENTITY_HANDLE_INVALID)));
    expect_to_be_false(net_repl_is_owned_by(0, NET_ID_INVALID, YNET_PEER_HANDLE_INVALID));
    expect_to_be_false(net_repl_on_peer_connected(0, YNET_PEER_HANDLE_INVALID, 0.0));
    net_repl_on_peer_disconnected(0, YNET_PEER_HANDLE_INVALID);
    expect_to_be_false(net_repl_handle_message(0, YNET_PEER_HANDLE_INVALID, 0, rx, 1, 0.0));
    net_repl_server_tick(0, 0.0);
    net_repl_client_tick(0, 0.0);
    NET_REPL_STATS rstats = {0};
    net_repl_stats(0, &rstats);
    expect_to_be_false(net_reflect_write_property(&bs, 0, 0, 0, 0));
    expect_to_be_false(net_reflect_read_property(&bs, 0, 0, 0, 0));
    expect_to_be_false(net_reflect_write_struct(&bs, 0, 0, true, 0));
    expect_to_be_false(net_reflect_read_struct(&bs, 0, 0, true, 0));
    net_repl_destroy(0);

    expect_to_be_false(net_rpc_is_available());
    expect_to_be_true(net_rpc_create(0) == 0);
    expect_to_be_false(net_rpc_register(0, 0));
    expect_should_be(NET_RPC_ERR_UNSUPPORTED, net_rpc_call(0, YNET_PEER_HANDLE_INVALID, NET_ID_INVALID, 1, 0, 0, 0.0));
    expect_should_be(0U, net_rpc_broadcast(0, NET_ID_INVALID, 1, 0, 0, YNET_PEER_HANDLE_INVALID, 0.0));
    expect_to_be_false(net_rpc_handle_message(0, YNET_PEER_HANDLE_INVALID, 0, rx, 1, 0.0));
    net_rpc_on_peer_disconnected(0, YNET_PEER_HANDLE_INVALID);
    NET_RPC_STATS rpc_stats = {0};
    net_rpc_stats(0, &rpc_stats);
    net_rpc_destroy(0);

    // Step 6: net_repl interest hooks, net_interest, net_prediction, and net_lag_comp stubs.
    expect_should_be(0U, net_repl_max_entities(0));
    expect_to_be_false(net_id_is_valid(net_repl_slot_net_id(0, 0)));
    expect_should_be(0U, net_repl_current_tick(0));
    expect_should_be(0U, net_repl_slot_last_dirty_tick(0, 0));
    net_repl_set_interest(0, 0);
    expect_to_be_true(net_repl_get_interest(0) == 0);

    expect_to_be_false(net_interest_is_available());
    expect_to_be_true(net_interest_create(0) == 0);
    expect_to_be_false(net_interest_set_client_observer(0, YNET_PEER_HANDLE_INVALID, (Vector3){0}, 1.0f));
    net_interest_clear_client_observer(0, YNET_PEER_HANDLE_INVALID);
    expect_to_be_false(net_interest_set_entity_position(0, NET_ID_INVALID, (Vector3){0}));
    expect_to_be_false(net_interest_set_entity_override(0, NET_ID_INVALID, 0));
    net_interest_clear_entity_override(0, NET_ID_INVALID);
    net_interest_evaluate(0, 0.0);
    expect_to_be_false(net_interest_is_visible(0, YNET_PEER_HANDLE_INVALID, NET_ID_INVALID));
    expect_to_be_false(net_interest_is_visible_slot(0, 0, 0));
    expect_should_be(0.0f, net_interest_get_priority(0, 0, 0));
    expect_should_be(0.0f, net_interest_send_threshold(0));
    net_interest_on_entity_sent(0, 0, 0);
    net_interest_note_throttled(0);
    net_interest_on_peer_disconnected(0, YNET_PEER_HANDLE_INVALID);
    expect_should_be(0U, net_interest_query_radius(0, (Vector3){0}, 10.0f, 0, 0));
    NET_INTEREST_STATS istats = {0};
    net_interest_stats(0, &istats);
    net_interest_destroy(0);

    expect_to_be_false(net_pred_is_available());
    expect_to_be_false(net_pred_write_input_snapshot(&bs, 0, 1));
    expect_to_be_false(net_pred_read_input_snapshot(&bs, 1, 0));
    expect_to_be_true(net_pred_client_create(0, 0) == 0);
    net_pred_client_set_server_peer(0, YNET_PEER_HANDLE_INVALID);
    net_pred_client_reset(0, 0, 0);
    expect_should_be(0ULL, net_pred_client_step(0, 0));
    expect_to_be_false(net_pred_client_encode_input_bundle(0, raw, sizeof(raw), 0));
    expect_to_be_false(net_pred_client_send_inputs(0, 0.0));
    expect_to_be_false(net_pred_client_on_server_state(0, 0, 0, 0));
    expect_to_be_false(net_pred_client_handle_message(0, YNET_PEER_HANDLE_INVALID, 0, rx, 1, 0.0));
    net_pred_client_update_smoothing(0, 0.016f);
    expect_to_be_true(net_pred_client_logical_state(0) == 0);
    Vector3 vpos = {0};
    Quaternion vrot = {0};
    net_pred_client_visual_pose(0, &vpos, &vrot);
    net_pred_client_visual_offset(0, &vpos, &vrot);
    expect_should_be(0ULL, net_pred_client_current_tick(0));
    expect_should_be(0ULL, net_pred_client_last_acked_tick(0));
    NET_PRED_CLIENT_STATS pcstats = {0};
    net_pred_client_stats(0, &pcstats);
    net_pred_client_destroy(0);

    expect_to_be_true(net_pred_server_create(0) == 0);
    expect_to_be_false(net_pred_server_on_peer_connected(0, YNET_PEER_HANDLE_INVALID, 0.0));
    net_pred_server_on_peer_disconnected(0, YNET_PEER_HANDLE_INVALID);
    expect_to_be_false(net_pred_server_handle_message(0, YNET_PEER_HANDLE_INVALID, 0, rx, 1, 0.0));
    expect_to_be_false(net_pred_server_pop_input(0, YNET_PEER_HANDLE_INVALID, 0));
    expect_should_be(0ULL, net_pred_server_last_processed_tick(0, YNET_PEER_HANDLE_INVALID));
    expect_should_be(0U, net_pred_server_buffered_count(0, YNET_PEER_HANDLE_INVALID));
    expect_to_be_false(net_pred_server_send_auth_state(0, YNET_PEER_HANDLE_INVALID, 0, 0.0, 0, 0, 0.0));
    NET_PRED_SERVER_STATS psstats = {0};
    net_pred_server_stats(0, &psstats);
    net_pred_server_destroy(0);

    expect_to_be_true(net_interp_create(0) == 0);
    expect_to_be_false(net_interp_push_sample(0, NET_ID_INVALID, 0, 0.0));
    net_interp_update_network_jitter(0, 0.01);
    net_interp_remove(0, NET_ID_INVALID);
    expect_to_be_false(net_interp_sample_at(0, NET_ID_INVALID, 0.0, 0));
    expect_should_be(0.0, net_interp_current_delay(0));
    expect_to_be_false(net_interp_latest_timestamp(0, NET_ID_INVALID, 0));
    NET_INTERP_STATS ipstats = {0};
    net_interp_stats(0, &ipstats);
    net_interp_destroy(0);

    expect_to_be_false(net_lag_comp_is_available());
    expect_to_be_true(net_lag_comp_create(0) == 0);
    expect_to_be_false(net_lag_comp_begin_frame(0, 1, 0.0));
    expect_to_be_false(net_lag_comp_record_entity(0, 0));
    expect_to_be_false(net_lag_comp_end_frame(0));
    expect_to_be_false(net_lag_comp_record_frame(0, 1, 0.0, 0, 0));
    net_lag_comp_remove_entity(0, NET_ID_INVALID);
    expect_should_be(0.0, net_lag_comp_max_rewind(0));
    expect_should_be(1.0, net_lag_comp_compute_rewind_time(0, 1.0, 0, YNET_PEER_HANDLE_INVALID, 0.1, 0));
    expect_should_be(0.5, net_lag_comp_clamp_rewind_time(0, 1.0, 0.5, 0));
    expect_to_be_false(net_lag_comp_sample_entity(0, NET_ID_INVALID, 0.0, true, 0, 0));
    NET_LAG_HIT lhit = {0};
    expect_to_be_false(net_lag_comp_raycast(0, (Vector3){0}, (Vector3){0, 0, 1}, 10.0f, 0, &lhit));
    expect_should_be(0U, net_lag_comp_overlap_sphere(0, (Vector3){0}, 1.0f, 0, 0, 0));
    expect_should_be(0U, net_lag_comp_overlap_capsule(0, (Vector3){0}, (Vector3){0, 1, 0}, 1.0f, 0, 0, 0));
    expect_should_be(0U, net_lag_comp_overlap_aabb(0, (Vector3){0}, (Vector3){1, 1, 1}, 0, 0, 0));
    NET_LAG_REWIND_SCOPE lscope = {0};
    expect_to_be_false(net_lag_comp_rewind_begin(0, 0, 0, 0.0, true, 0, 0, 0, &lscope));
    net_lag_comp_rewind_end(&lscope);
    NET_LAG_COMP_STATS lstats = {0};
    net_lag_comp_stats(0, &lstats);
    net_lag_comp_destroy(0);
    return true;
}

void net_register_tests(void) {
    test_manager_register_test(should_stub_all_networking_when_disabled, "Net: disabled stubs compile cleanly with no sockets, crypto, TLS, or WebRTC");
}

#else

void ybitstream_register_tests(void);
void net_socket_register_tests(void);
void net_transport_register_tests(void);
void ynet_crypto_register_tests(void);
void ynet_register_tests(void);
void net_tls_register_tests(void);
void net_http_register_tests(void);
void net_ws_register_tests(void);
void net_webrtc_register_tests(void);
void net_replication_register_tests(void);
void net_rpc_register_tests(void);
void net_interest_register_tests(void);
void net_prediction_register_tests(void);
void net_lag_comp_register_tests(void);

void net_register_tests(void) {
    ybitstream_register_tests();
    net_socket_register_tests();
    net_transport_register_tests();
    ynet_crypto_register_tests();
    ynet_register_tests();
    net_tls_register_tests();
    net_http_register_tests();
    net_ws_register_tests();
    net_webrtc_register_tests();
    net_replication_register_tests();
    net_rpc_register_tests();
    net_interest_register_tests();
    net_prediction_register_tests();
    net_lag_comp_register_tests();
}

#endif
