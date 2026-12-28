#include "net/net_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <net/net_socket.h>
#include <net/net_transport.h>
#include <net/net_transport_sim.h>
#include <net/net_transport_udp.h>
#include <net/ybitstream.h>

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
    return true;
}

void net_register_tests(void) {
    test_manager_register_test(should_stub_all_networking_when_disabled, "Net: disabled stubs compile cleanly with no sockets");
}

#else

void ybitstream_register_tests(void);
void net_socket_register_tests(void);
void net_transport_register_tests(void);

void net_register_tests(void) {
    ybitstream_register_tests();
    net_socket_register_tests();
    net_transport_register_tests();
}

#endif
