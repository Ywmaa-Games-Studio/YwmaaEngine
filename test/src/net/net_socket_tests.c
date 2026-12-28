#include "../expect.h"
#include "../test_manager.h"

#include <net/net_socket.h>

#include <string.h>

#ifndef YMEMORY_NO_THREADS
#include <core/ythread.h>
#endif

#ifndef YNET_DISABLED

static u8 should_parse_format_normalize_and_hash_addresses(void) {
    NET_ADDRESS a = {0}, b = {0};
    char buf[NET_ADDRESS_STR_MAX];

    // IPv4 with and without port.
    expect_to_be_true(net_address_parse("127.0.0.1:7777", &a));
    expect_should_be(NET_ADDR_IPV4, (i64)a.family);
    expect_should_be(7777, (i64)a.port);
    expect_to_be_true(net_address_format(&a, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "127.0.0.1:7777"));

    expect_to_be_true(net_address_parse("192.168.10.25", &b));
    expect_should_be(0, (i64)b.port);
    expect_to_be_true(net_address_format(&b, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "192.168.10.25"));

    // IPv6 compression & formatting.
    expect_to_be_true(net_address_parse("[::1]:9000", &a));
    expect_should_be(NET_ADDR_IPV6, (i64)a.family);
    expect_should_be(9000, (i64)a.port);
    expect_to_be_true(net_address_format(&a, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "[::1]:9000"));

    expect_to_be_true(net_address_parse("::", &a));
    expect_to_be_true(net_address_format(&a, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "::"));

    expect_to_be_true(net_address_parse("2001:0db8:0000:0000:0000:0000:0000:0001", &a));
    expect_to_be_true(net_address_format(&a, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "2001:db8::1"));

    // IPv4-mapped IPv6 normalizes equal to IPv4 with identical hash.
    expect_to_be_true(net_address_parse("[::ffff:127.0.0.1]:7777", &a));
    expect_to_be_true(net_address_is_ipv4_mapped_v6(&a));
    b = net_address_loopback_v4(7777);
    expect_to_be_true(net_address_equals(&a, &b));
    expect_to_be_true(net_address_hash(&a) == net_address_hash(&b));
    expect_to_be_true(net_address_format(&a, buf, sizeof(buf)));
    expect_should_be(0, (i64)strcmp(buf, "[::ffff:127.0.0.1]:7777"));

    // Small buffer rejection.
    expect_to_be_false(net_address_format(&b, buf, 4U));

    // Malformed address rejections.
    const char* bad[] = {
        "",
        "999.0.0.1",
        "127.0.0.01",
        "127.0.0.1:99999",
        "127.0.0.1:01",
        "127.0.0.1:abc",
        "127.0.0",
        "127.0.0.1.2",
        "[::1",
        "::1]",
        "2001::db8::1",
        "1:2:3:4:5:6:7:8:9",
        "1:2:3:4:5:6:7",
        ":::",
        "1:2:3:4:5:6:7:8::",
        "[::1]:",
        "[::1]extra",
    };
    for (u32 i = 0; i < (u32)(sizeof(bad) / sizeof(bad[0])); ++i) {
        expect_to_be_false(net_address_parse(bad[i], &a));
    }
    return true;
}

static u8 should_loopback_udp_ipv4(void) {
    if (!net_sockets_available()) return BYPASS;

    NET_SOCKET a = {0}, b = {0};
    NET_SOCKET_CONFIG cfg = {.bind_address = net_address_loopback_v4(0)};
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg, &a));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg, &b));
    expect_to_be_true(net_socket_is_open(&a) && net_socket_is_open(&b));

    NET_ADDRESS addr_a = net_socket_local_address(&a);
    NET_ADDRESS addr_b = net_socket_local_address(&b);
    expect_should_not_be(0, (i32)addr_a.port);
    expect_should_not_be(0, (i32)addr_b.port);

    // Non-blocking empty recv returns WOULD_BLOCK.
    u8 rx[64];
    u32 rx_size = 0;
    NET_ADDRESS from = {0};
    expect_should_be(NET_SOCKET_WOULD_BLOCK, (i64)net_socket_recv_from(&b, rx, sizeof(rx), &rx_size, &from));

    const char msg[] = "ping-v4";
    u32 sent = 0;
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_send_to(&a, &addr_b, msg, (u32)sizeof(msg), &sent));
    expect_should_be((i64)sizeof(msg), (i64)sent);

    expect_to_be_true(net_socket_wait_readable(&b, 1000U));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_recv_from(&b, rx, sizeof(rx), &rx_size, &from));
    expect_should_be((i64)sizeof(msg), (i64)rx_size);
    expect_should_be(0, (i64)memcmp(rx, msg, sizeof(msg)));
    expect_to_be_true(net_address_equals(&from, &addr_a));

    const char reply[] = "pong-v4";
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_send_to(&b, &from, reply, (u32)sizeof(reply), &sent));
    expect_to_be_true(net_socket_wait_readable(&a, 1000U));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_recv_from(&a, rx, sizeof(rx), &rx_size, &from));
    expect_should_be((i64)sizeof(reply), (i64)rx_size);
    expect_should_be(0, (i64)memcmp(rx, reply, sizeof(reply)));
    expect_to_be_true(net_address_equals(&from, &addr_b));

    net_socket_close(&a);
    net_socket_close(&b);
    expect_to_be_false(net_socket_is_open(&a));
    return true;
}

static u8 should_loopback_udp_ipv6_and_dual_stack(void) {
    if (!net_sockets_available()) return BYPASS;

    // Pure IPv6 loopback.
    NET_SOCKET a = {0}, b = {0};
    NET_SOCKET_CONFIG cfg6 = {.bind_address = net_address_loopback_v6(0), .dual_stack = false};
    NET_SOCKET_RESULT r_open = net_socket_open(&cfg6, &a);
    if (r_open == NET_SOCKET_ERR_UNSUPPORTED || r_open == NET_SOCKET_ERR_SYSTEM) {
        return BYPASS;  // Host kernel may have IPv6 disabled.
    }
    expect_should_be(NET_SOCKET_OK, (i64)r_open);
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg6, &b));

    NET_ADDRESS addr_a = net_socket_local_address(&a);
    NET_ADDRESS addr_b = net_socket_local_address(&b);
    const char msg6[] = "ping-v6";
    u32 sent = 0, rx_size = 0;
    u8 rx[64];
    NET_ADDRESS from = {0};

    expect_should_be(NET_SOCKET_OK, (i64)net_socket_send_to(&a, &addr_b, msg6, (u32)sizeof(msg6), &sent));
    expect_to_be_true(net_socket_wait_readable(&b, 1000U));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_recv_from(&b, rx, sizeof(rx), &rx_size, &from));
    expect_should_be((i64)sizeof(msg6), (i64)rx_size);
    expect_should_be(0, (i64)memcmp(rx, msg6, sizeof(msg6)));
    expect_to_be_true(net_address_equals(&from, &addr_a));

    net_socket_close(&a);
    net_socket_close(&b);

    // Dual-stack IPv6 socket receiving from IPv4 loopback.
    NET_SOCKET ds = {0}, v4 = {0};
    NET_SOCKET_CONFIG cfg_ds = {.bind_address = net_address_any_v6(0), .dual_stack = true};
    NET_SOCKET_RESULT ds_res = net_socket_open(&cfg_ds, &ds);
    if (ds_res != NET_SOCKET_OK) {
        return BYPASS;
    }
    NET_SOCKET_CONFIG cfg_v4 = {.bind_address = net_address_loopback_v4(0)};
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg_v4, &v4));

    NET_ADDRESS ds_target = net_address_loopback_v4(net_socket_local_address(&ds).port);
    const char msg_ds[] = "v4-to-dual";
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_send_to(&v4, &ds_target, msg_ds, (u32)sizeof(msg_ds), &sent));
    expect_to_be_true(net_socket_wait_readable(&ds, 1000U));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_recv_from(&ds, rx, sizeof(rx), &rx_size, &from));
    expect_should_be((i64)sizeof(msg_ds), (i64)rx_size);
    expect_should_be(0, (i64)memcmp(rx, msg_ds, sizeof(msg_ds)));
    // Dual-stack normalizes IPv4-mapped peers back to NET_ADDR_IPV4.
    expect_should_be(NET_ADDR_IPV4, (i64)from.family);
    expect_to_be_true(net_address_equals(&from, &v4.local_address));

    net_socket_close(&ds);
    net_socket_close(&v4);
    return true;
}

#ifndef YMEMORY_NO_THREADS
typedef struct SOCKET_THREAD_CTX {
    NET_SOCKET sock;
    NET_ADDRESS peer_addr;
    b8 is_sender;
    b8 ok;
} SOCKET_THREAD_CTX;

static u32 socket_worker_fn(void* params) {
    SOCKET_THREAD_CTX* ctx = (SOCKET_THREAD_CTX*)params;
    if (!net_socket_system_init()) {
        ctx->ok = false;
        return 1;
    }

    ctx->ok = true;
    for (u32 i = 0; i < 16U; ++i) {
        if (ctx->is_sender) {
            u32 val = i + 100U;
            u32 sent = 0;
            if (net_socket_send_to(&ctx->sock, &ctx->peer_addr, &val, sizeof(val), &sent) != NET_SOCKET_OK || sent != sizeof(val)) {
                ctx->ok = false;
                break;
            }
        } else {
            if (!net_socket_wait_readable(&ctx->sock, 1000U)) {
                ctx->ok = false;
                break;
            }
            u32 val = 0, rx_size = 0;
            NET_ADDRESS from = {0};
            if (net_socket_recv_from(&ctx->sock, &val, sizeof(val), &rx_size, &from) != NET_SOCKET_OK || rx_size != sizeof(val) || val != i + 100U) {
                ctx->ok = false;
                break;
            }
        }
    }

    net_socket_system_shutdown();
    return ctx->ok ? 0 : 1;
}

static u8 should_exchange_udp_packets_across_threads(void) {
    if (!net_sockets_available()) return BYPASS;

    SOCKET_THREAD_CTX tx = {.is_sender = true};
    SOCKET_THREAD_CTX rx = {.is_sender = false};
    NET_SOCKET_CONFIG cfg = {.bind_address = net_address_loopback_v4(0)};
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg, &tx.sock));
    expect_should_be(NET_SOCKET_OK, (i64)net_socket_open(&cfg, &rx.sock));
    tx.peer_addr = net_socket_local_address(&rx.sock);
    rx.peer_addr = net_socket_local_address(&tx.sock);

    YTHREAD t_rx = {0}, t_tx = {0};
    expect_to_be_true(ythread_create(socket_worker_fn, &rx, false, &t_rx));
    expect_to_be_true(ythread_create(socket_worker_fn, &tx, false, &t_tx));
    expect_to_be_true(ythread_join(&t_tx));
    expect_to_be_true(ythread_join(&t_rx));

    net_socket_close(&tx.sock);
    net_socket_close(&rx.sock);
    expect_to_be_true(tx.ok && rx.ok);
    return true;
}
#endif

void net_socket_register_tests(void) {
    test_manager_register_test(should_parse_format_normalize_and_hash_addresses, "Net: NET_ADDRESS parse/format/normalize/hash");
    test_manager_register_test(should_loopback_udp_ipv4, "Net: UDP IPv4 non-blocking loopback");
    test_manager_register_test(should_loopback_udp_ipv6_and_dual_stack, "Net: UDP IPv6 and dual-stack loopback");
#ifndef YMEMORY_NO_THREADS
    test_manager_register_test(should_exchange_udp_packets_across_threads, "Net: UDP multithreaded send/recv");
#endif
}

#endif
