#include "net/net_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <net/net_socket.h>
#include <net/net_transport.h>
#include <net/net_transport_sim.h>
#include <net/net_transport_udp.h>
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
    return true;
}

void net_register_tests(void) {
    test_manager_register_test(should_stub_all_networking_when_disabled, "Net: disabled stubs compile cleanly with no sockets or crypto");
}

#else

void ybitstream_register_tests(void);
void net_socket_register_tests(void);
void net_transport_register_tests(void);
void ynet_crypto_register_tests(void);
void ynet_register_tests(void);

void net_register_tests(void) {
    ybitstream_register_tests();
    net_socket_register_tests();
    net_transport_register_tests();
    ynet_crypto_register_tests();
    ynet_register_tests();
}

#endif
