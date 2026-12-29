#include "../expect.h"
#include "../test_manager.h"

#include "net_test_certs.h"

#include <core/ymemory.h>
#include <net/net_socket.h>
#include <net/net_tls.h>
#include <platform/platform.h>

#include <string.h>

#if !defined(YNET_DISABLED) && !defined(YPLATFORM_WEB)

static b8 wait_tcp_connected(NET_TCP_SOCKET* client, NET_TCP_SOCKET* listener, NET_TCP_SOCKET* server_out) {
    f64 deadline = platform_get_absolute_time() + 5.0;
    b8 client_ok = false;
    b8 accepted = false;
    while (platform_get_absolute_time() < deadline && (!client_ok || !accepted)) {
        if (!client_ok) {
            NET_SOCKET_RESULT cr = net_tcp_connect_poll(client);
            if (cr == NET_SOCKET_OK) client_ok = true;
            else if (cr != NET_SOCKET_IN_PROGRESS) return false;
        }
        if (!accepted) {
            NET_SOCKET_RESULT ar = net_tcp_accept(listener, server_out);
            if (ar == NET_SOCKET_OK) accepted = true;
            else if (ar != NET_SOCKET_WOULD_BLOCK) return false;
        }
        if (!client_ok || !accepted) platform_sleep(1);
    }
    return client_ok && accepted;
}

static u8 should_loopback_nonblocking_tcp_and_resolve_literal(void) {
    NET_ADDRESS addrs[4];
    u32 count = 0;
    expect_should_be(NET_SOCKET_OK, net_resolve_host("127.0.0.1", 8080, addrs, 4, &count));
    expect_should_be(1U, count);
    expect_should_be(8080U, (u32)addrs[0].port);

    expect_should_be(NET_SOCKET_OK, net_resolve_host("::1", 443, addrs, 4, &count));
    expect_should_be(1U, count);
    expect_should_be(NET_ADDR_IPV6, (u32)addrs[0].family);

    NET_ADDRESS bind_addr = net_address_loopback_v4(0);
    NET_TCP_SOCKET listener = {0};
    expect_should_be(NET_SOCKET_OK, net_tcp_listen(&bind_addr, 4, true, &listener));
    NET_ADDRESS local = net_tcp_local_address(&listener);
    expect_to_be_true(local.port != 0);

    NET_TCP_SOCKET client = {0};
    NET_SOCKET_RESULT cr = net_tcp_connect_begin(&local, &client);
    expect_to_be_true(cr == NET_SOCKET_OK || cr == NET_SOCKET_IN_PROGRESS);

    NET_TCP_SOCKET server = {0};
    expect_to_be_true(wait_tcp_connected(&client, &listener, &server));

    const char msg[] = "hello-nonblocking-tcp";
    u32 sent = 0;
    expect_should_be(NET_SOCKET_OK, net_tcp_send(&client, msg, (u32)sizeof(msg) - 1U, &sent));
    expect_should_be((u32)sizeof(msg) - 1U, sent);

    char rx[64] = {0};
    u32 total = 0;
    f64 deadline = platform_get_absolute_time() + 2.0;
    while (total < sent && platform_get_absolute_time() < deadline) {
        u32 got = 0;
        NET_SOCKET_RESULT rr = net_tcp_recv(&server, rx + total, (u32)sizeof(rx) - 1U - total, &got);
        if (rr == NET_SOCKET_OK) total += got;
        else if (rr == NET_SOCKET_WOULD_BLOCK) platform_sleep(1);
        else break;
    }
    expect_should_be(sent, total);
    expect_to_be_true(memcmp(rx, msg, sent) == 0);

    // Close client and confirm server observes EOF.
    net_tcp_close(&client);
    NET_SOCKET_RESULT eof = NET_SOCKET_WOULD_BLOCK;
    deadline = platform_get_absolute_time() + 2.0;
    while (eof == NET_SOCKET_WOULD_BLOCK && platform_get_absolute_time() < deadline) {
        u32 got = 0;
        eof = net_tcp_recv(&server, rx, sizeof(rx), &got);
        if (eof == NET_SOCKET_WOULD_BLOCK) platform_sleep(1);
    }
    expect_should_be(NET_SOCKET_CLOSED, eof);

    net_tcp_close(&server);
    net_tcp_close(&listener);
    return true;
}

static NET_TLS_RESULT run_dual_tls_handshake(NET_TLS_SESSION* client, NET_TLS_SESSION* server, NET_TLS_RESULT* out_client_res) {
    NET_TLS_RESULT cr = NET_TLS_WANT_READ;
    NET_TLS_RESULT sr = NET_TLS_WANT_READ;
    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline) {
        if (cr == NET_TLS_WANT_READ || cr == NET_TLS_WANT_WRITE) {
            cr = net_tls_handshake_step(client);
        }
        if (sr == NET_TLS_WANT_READ || sr == NET_TLS_WANT_WRITE) {
            sr = net_tls_handshake_step(server);
        }
        if (cr < 0) break;
        if (cr == NET_TLS_OK && sr == NET_TLS_OK) break;
        platform_sleep(1);
    }
    if (out_client_res) *out_client_res = cr;
    return sr;
}

static u8 should_handshake_tls_with_verified_ca_and_exchange_data(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    expect_to_be_true(net_tls_is_available());

    NET_ADDRESS bind_addr = net_address_loopback_v4(0);
    NET_TCP_SOCKET listener = {0};
    expect_should_be(NET_SOCKET_OK, net_tcp_listen(&bind_addr, 4, true, &listener));
    NET_ADDRESS local = net_tcp_local_address(&listener);

    NET_TCP_SOCKET c_sock = {0}, s_sock = {0};
    NET_SOCKET_RESULT cr = net_tcp_connect_begin(&local, &c_sock);
    expect_to_be_true(cr == NET_SOCKET_OK || cr == NET_SOCKET_IN_PROGRESS);
    expect_to_be_true(wait_tcp_connected(&c_sock, &listener, &s_sock));

    NET_TLS_SERVER_CONFIG scfg = {0};
    scfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
    scfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
    scfg.key_pem = NET_TEST_SERVER_KEY_PEM;
    scfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
    NET_TLS_RESULT err = NET_TLS_OK;
    NET_TLS_SESSION* server = net_tls_server_create(&s_sock, &scfg, &err);
    expect_to_be_true(server != 0);

    NET_TLS_CLIENT_CONFIG ccfg = {0};
    ccfg.server_name = "localhost";
    ccfg.verify_mode = NET_TLS_VERIFY_DEFAULT;
    ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
    ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    NET_TLS_SESSION* client = net_tls_client_create(&c_sock, &ccfg, &err);
    expect_to_be_true(client != 0);

    NET_TLS_RESULT client_hs = NET_TLS_WANT_READ;
    NET_TLS_RESULT server_hs = run_dual_tls_handshake(client, server, &client_hs);
    expect_should_be(NET_TLS_OK, client_hs);
    expect_should_be(NET_TLS_OK, server_hs);
    expect_to_be_true(net_tls_is_handshake_done(client));
    expect_to_be_true(net_tls_is_handshake_done(server));
    expect_should_be(0U, net_tls_verify_flags(client));

    // Exchange encrypted payload both directions.
    const char req[] = "PING-OVER-TLS-1.3";
    u32 sent = 0;
    expect_should_be(NET_TLS_OK, net_tls_send(client, req, (u32)sizeof(req) - 1U, &sent));
    expect_should_be((u32)sizeof(req) - 1U, sent);

    char buf[64] = {0};
    u32 got = 0;
    f64 deadline = platform_get_absolute_time() + 2.0;
    while (got < sent && platform_get_absolute_time() < deadline) {
        u32 n = 0;
        NET_TLS_RESULT rr = net_tls_recv(server, buf + got, (u32)sizeof(buf) - 1U - got, &n);
        if (rr == NET_TLS_OK) got += n;
        else if (rr == NET_TLS_WANT_READ || rr == NET_TLS_WANT_WRITE) platform_sleep(1);
        else break;
    }
    expect_should_be(sent, got);
    expect_to_be_true(memcmp(buf, req, sent) == 0);

    const char reply[] = "PONG-OVER-TLS";
    sent = 0;
    expect_should_be(NET_TLS_OK, net_tls_send(server, reply, (u32)sizeof(reply) - 1U, &sent));
    memset(buf, 0, sizeof(buf));
    got = 0;
    deadline = platform_get_absolute_time() + 2.0;
    while (got < sent && platform_get_absolute_time() < deadline) {
        u32 n = 0;
        NET_TLS_RESULT rr = net_tls_recv(client, buf + got, (u32)sizeof(buf) - 1U - got, &n);
        if (rr == NET_TLS_OK) got += n;
        else if (rr == NET_TLS_WANT_READ || rr == NET_TLS_WANT_WRITE) platform_sleep(1);
        else break;
    }
    expect_should_be(sent, got);
    expect_to_be_true(memcmp(buf, reply, sent) == 0);

    net_tls_session_destroy(client);
    net_tls_session_destroy(server);
    net_tcp_close(&c_sock);
    net_tcp_close(&s_sock);
    net_tcp_close(&listener);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_tls verified handshake"));
    return true;
}

static u8 should_reject_untrusted_cert_hostname_mismatch_and_bad_pin(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_ADDRESS bind_addr = net_address_loopback_v4(0);
    NET_TCP_SOCKET listener = {0};
    expect_should_be(NET_SOCKET_OK, net_tcp_listen(&bind_addr, 8, true, &listener));
    NET_ADDRESS local = net_tcp_local_address(&listener);

    // 1. Untrusted self-signed server cert rejected by default CA verification.
    {
        NET_TCP_SOCKET c_sock = {0}, s_sock = {0};
        (void)net_tcp_connect_begin(&local, &c_sock);
        expect_to_be_true(wait_tcp_connected(&c_sock, &listener, &s_sock));

        NET_TLS_SERVER_CONFIG scfg = {0};
        scfg.cert_pem = NET_TEST_UNTRUSTED_CERT_PEM;
        scfg.cert_pem_size = (u32)(sizeof(NET_TEST_UNTRUSTED_CERT_PEM) - 1U);
        scfg.key_pem = NET_TEST_UNTRUSTED_KEY_PEM;
        scfg.key_pem_size = (u32)(sizeof(NET_TEST_UNTRUSTED_KEY_PEM) - 1U);
        NET_TLS_SESSION* server = net_tls_server_create(&s_sock, &scfg, 0);
        expect_to_be_true(server != 0);

        NET_TLS_CLIENT_CONFIG ccfg = {0};
        ccfg.server_name = "localhost";
        ccfg.verify_mode = NET_TLS_VERIFY_DEFAULT;
        ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
        ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
        NET_TLS_SESSION* client = net_tls_client_create(&c_sock, &ccfg, 0);
        expect_to_be_true(client != 0);

        NET_TLS_RESULT client_hs = NET_TLS_WANT_READ;
        (void)run_dual_tls_handshake(client, server, &client_hs);
        expect_should_be(NET_TLS_ERR_CERT_VERIFY, client_hs);
        expect_to_be_false(net_tls_is_handshake_done(client));

        net_tls_session_destroy(client);
        net_tls_session_destroy(server);
        net_tcp_close(&c_sock);
        net_tcp_close(&s_sock);
    }

    // 2. Hostname mismatch rejected even when signed by trusted CA.
    {
        NET_TCP_SOCKET c_sock = {0}, s_sock = {0};
        (void)net_tcp_connect_begin(&local, &c_sock);
        expect_to_be_true(wait_tcp_connected(&c_sock, &listener, &s_sock));

        NET_TLS_SERVER_CONFIG scfg = {0};
        scfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
        scfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
        scfg.key_pem = NET_TEST_SERVER_KEY_PEM;
        scfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
        NET_TLS_SESSION* server = net_tls_server_create(&s_sock, &scfg, 0);

        NET_TLS_CLIENT_CONFIG ccfg = {0};
        ccfg.server_name = "wrong.example";
        ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
        ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
        NET_TLS_SESSION* client = net_tls_client_create(&c_sock, &ccfg, 0);

        NET_TLS_RESULT client_hs = NET_TLS_WANT_READ;
        (void)run_dual_tls_handshake(client, server, &client_hs);
        expect_should_be(NET_TLS_ERR_CERT_VERIFY, client_hs);

        net_tls_session_destroy(client);
        net_tls_session_destroy(server);
        net_tcp_close(&c_sock);
        net_tcp_close(&s_sock);
    }

    // 3. Valid SHA-256 leaf pin succeeds; corrupted pin fails with NET_TLS_ERR_CERT_VERIFY.
    for (int good = 1; good >= 0; --good) {
        NET_TCP_SOCKET c_sock = {0}, s_sock = {0};
        (void)net_tcp_connect_begin(&local, &c_sock);
        expect_to_be_true(wait_tcp_connected(&c_sock, &listener, &s_sock));

        NET_TLS_SERVER_CONFIG scfg = {0};
        scfg.cert_pem = NET_TEST_SERVER_CERT_PEM;
        scfg.cert_pem_size = (u32)(sizeof(NET_TEST_SERVER_CERT_PEM) - 1U);
        scfg.key_pem = NET_TEST_SERVER_KEY_PEM;
        scfg.key_pem_size = (u32)(sizeof(NET_TEST_SERVER_KEY_PEM) - 1U);
        NET_TLS_SESSION* server = net_tls_server_create(&s_sock, &scfg, 0);

        u8 pin[32];
        memcpy(pin, NET_TEST_SERVER_CERT_SHA256, 32);
        if (!good) pin[0] ^= 0xFFU;

        NET_TLS_CLIENT_CONFIG ccfg = {0};
        ccfg.server_name = "localhost";
        ccfg.ca_pem = NET_TEST_CA_CERT_PEM;
        ccfg.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
        ccfg.pinned_cert_sha256 = pin;
        NET_TLS_SESSION* client = net_tls_client_create(&c_sock, &ccfg, 0);

        NET_TLS_RESULT client_hs = NET_TLS_WANT_READ;
        (void)run_dual_tls_handshake(client, server, &client_hs);
        expect_should_be(good ? NET_TLS_OK : NET_TLS_ERR_CERT_VERIFY, client_hs);

        net_tls_session_destroy(client);
        net_tls_session_destroy(server);
        net_tcp_close(&c_sock);
        net_tcp_close(&s_sock);
    }

    net_tcp_close(&listener);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_tls reject untrusted/mismatch/pin"));
    return true;
}

void net_tls_register_tests(void) {
    test_manager_register_test(should_loopback_nonblocking_tcp_and_resolve_literal, "Net TLS: non-blocking TCP loopback & IP literal resolve");
    test_manager_register_test(should_handshake_tls_with_verified_ca_and_exchange_data, "Net TLS: verified CA handshake & encrypted loopback I/O");
    test_manager_register_test(should_reject_untrusted_cert_hostname_mismatch_and_bad_pin, "Net TLS: reject untrusted cert, hostname mismatch & bad SHA-256 pin");
}

#else

void net_tls_register_tests(void) {}

#endif

