#include "../expect.h"
#include "../test_manager.h"

#include "net_test_certs.h"

#include <core/ymemory.h>
#include <core/ythread.h>
#include <net/net_http.h>
#include <net/net_socket.h>
#include <net/net_tls.h>
#include <platform/platform.h>
#include <systems/job_system.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(YNET_DISABLED) && !defined(YPLATFORM_WEB)

// ---------------------------------------------------------------------------
// Pure-C URL parser, serializer, and incremental response parser tests
// ---------------------------------------------------------------------------

static u8 should_parse_urls_and_serialize_requests(void) {
    NET_URL u;
    expect_to_be_true(net_http_parse_url("http://example.com/api/v1?a=1#frag", &u));
    expect_to_be_false(u.is_tls);
    expect_should_be(80U, (u32)u.port);
    expect_to_be_true(strcmp(u.host, "example.com") == 0);
    expect_to_be_true(strcmp(u.path, "/api/v1?a=1") == 0);

    expect_to_be_true(net_http_parse_url("HTTPS://[::1]:8443/hello", &u));
    expect_to_be_true(u.is_tls);
    expect_to_be_true(u.is_ipv6_literal);
    expect_should_be(8443U, (u32)u.port);
    expect_to_be_true(strcmp(u.host, "::1") == 0);
    expect_to_be_true(strcmp(u.path, "/hello") == 0);

    expect_to_be_true(net_http_parse_url("wss://127.0.0.1:9001", &u));
    expect_to_be_true(u.is_tls);
    expect_should_be(9001U, (u32)u.port);
    expect_to_be_true(strcmp(u.path, "/") == 0);

    // Reject CR/LF, unknown scheme, invalid port.
    expect_to_be_false(net_http_parse_url("http://evil.com/\r\nX-Injected: 1", &u));
    expect_to_be_false(net_http_parse_url("ftp://example.com/", &u));
    expect_to_be_false(net_http_parse_url("http://example.com:99999/", &u));
    expect_to_be_false(net_http_parse_url("http://example.com:0/", &u));

    NET_HTTP_HEADER hdrs[] = {{"X-Test", "abc123"}};
    NET_HTTP_REQUEST_DESC desc = {0};
    desc.method = NET_HTTP_POST;
    desc.headers = hdrs;
    desc.header_count = 1;
    desc.body = "hi";
    desc.body_size = 2;
    expect_to_be_true(net_http_parse_url("http://127.0.0.1:8080/echo", &u));

    char buf[512];
    u32 sz = 0;
    expect_should_be(NET_HTTP_OK, net_http_serialize_request(&desc, &u, buf, sizeof(buf), &sz));
    expect_to_be_true(strstr(buf, "POST /echo HTTP/1.1\r\n") == buf);
    expect_to_be_true(strstr(buf, "Host: 127.0.0.1:8080\r\n") != 0);
    expect_to_be_true(strstr(buf, "X-Test: abc123\r\n") != 0);
    expect_to_be_true(strstr(buf, "Content-Length: 2\r\n") != 0);
    expect_to_be_true(strstr(buf, "\r\n\r\nhi") != 0);

    // Reject CR/LF header injection.
    NET_HTTP_HEADER bad_hdr[] = {{"X-Bad", "val\r\nEvil: 1"}};
    desc.headers = bad_hdr;
    expect_should_be(NET_HTTP_ERR_INVALID, net_http_serialize_request(&desc, &u, buf, sizeof(buf), &sz));
    return true;
}

static u8 should_parse_fixed_chunked_and_reject_malformed_or_oversized(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    // 1. Content-Length fed 1 byte at a time.
    {
        const char raw[] =
            "HTTP/1.1 201 Created\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: 5\r\n\r\nhello";
        NET_HTTP_PARSER p;
        expect_to_be_true(net_http_parser_init(&p, 0, 0, 0, false));
        NET_HTTP_STATUS st = NET_HTTP_PENDING;
        for (u32 i = 0; i < (u32)(sizeof(raw) - 1U); ++i) {
            st = net_http_parser_feed(&p, raw + i, 1);
        }
        expect_should_be(NET_HTTP_OK, st);
        NET_HTTP_RESPONSE r;
        expect_to_be_true(net_http_parser_take_response(&p, &r));
        expect_should_be(201, r.http_status_code);
        expect_should_be(5U, r.body_size);
        expect_to_be_true(strcmp((const char*)r.body, "hello") == 0);
        expect_to_be_true(strcmp(net_http_response_header(&r, "content-type"), "text/plain") == 0);
        net_http_response_destroy(&r);
        net_http_parser_destroy(&p);
    }

    // 2. Chunked transfer with extension & trailer fed 1 byte at a time.
    {
        const char raw[] =
            "HTTP/1.1 200 OK\r\n"
            "Transfer-Encoding: chunked\r\n\r\n"
            "5;ext=1\r\nHello\r\n"
            "7\r\n, World\r\n"
            "0\r\n"
            "X-Trailer: done\r\n\r\n";
        NET_HTTP_PARSER p;
        expect_to_be_true(net_http_parser_init(&p, 0, 0, 0, false));
        NET_HTTP_STATUS st = NET_HTTP_PENDING;
        for (u32 i = 0; i < (u32)(sizeof(raw) - 1U); ++i) {
            st = net_http_parser_feed(&p, raw + i, 1);
            if (st == NET_HTTP_OK) break;
        }
        expect_should_be(NET_HTTP_OK, st);
        NET_HTTP_RESPONSE r;
        expect_to_be_true(net_http_parser_take_response(&p, &r));
        expect_should_be(200, r.http_status_code);
        expect_should_be(12U, r.body_size);
        expect_to_be_true(strcmp((const char*)r.body, "Hello, World") == 0);
        net_http_response_destroy(&r);
        net_http_parser_destroy(&p);
    }

    // 3. Reject conflicting Transfer-Encoding + Content-Length.
    {
        const char bad[] =
            "HTTP/1.1 200 OK\r\n"
            "Transfer-Encoding: chunked\r\n"
            "Content-Length: 4\r\n\r\n0\r\n\r\n";
        NET_HTTP_PARSER p;
        expect_to_be_true(net_http_parser_init(&p, 0, 0, 0, false));
        expect_should_be(NET_HTTP_ERR_PROTOCOL, net_http_parser_feed(&p, bad, (u32)sizeof(bad) - 1U));
        net_http_parser_destroy(&p);
    }

    // 4. Reject oversized Content-Length and oversized header.
    {
        const char big_body[] = "HTTP/1.1 200 OK\r\nContent-Length: 1024\r\n\r\n";
        NET_HTTP_PARSER p;
        expect_to_be_true(net_http_parser_init(&p, 0, 256, 64, false));
        expect_should_be(NET_HTTP_ERR_RESPONSE_TOO_LARGE, net_http_parser_feed(&p, big_body, (u32)sizeof(big_body) - 1U));
        net_http_parser_destroy(&p);

        const char big_hdr[] = "HTTP/1.1 200 OK\r\nX-Big: 0123456789012345678901234567890123456789\r\n\r\n";
        expect_to_be_true(net_http_parser_init(&p, 0, 24, 64, false));
        expect_should_be(NET_HTTP_ERR_RESPONSE_TOO_LARGE, net_http_parser_feed(&p, big_hdr, (u32)sizeof(big_hdr) - 1U));
        net_http_parser_destroy(&p);
    }

    // 5. Reject invalid chunk size.
    {
        const char bad_chunk[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\nab\r\n0\r\n\r\n";
        NET_HTTP_PARSER p;
        expect_to_be_true(net_http_parser_init(&p, 0, 0, 0, false));
        expect_should_be(NET_HTTP_ERR_PROTOCOL, net_http_parser_feed(&p, bad_chunk, (u32)sizeof(bad_chunk) - 1U));
        net_http_parser_destroy(&p);
    }

    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_http parser"));
    return true;
}

// ---------------------------------------------------------------------------
// In-process localhost HTTP & HTTPS server helper
// ---------------------------------------------------------------------------

#if !defined(YMEMORY_NO_THREADS)
#include <stdatomic.h>
#endif

typedef struct TEST_HTTP_SERVER {
    NET_TCP_SOCKET listener;
    u16 port;
    b8 use_tls;
    b8 use_untrusted_cert;
#if !defined(YMEMORY_NO_THREADS)
    _Atomic u32 stop;
#else
    u32 stop;
#endif
    b8 active_conn;
    NET_TCP_SOCKET conn;
    NET_TLS_SESSION* tls;
    b8 hs_done;
    char req_buf[4096];
    u32 req_len;
    char resp_buf[8192];
    u32 resp_len;
    u32 resp_sent;
    b8 resp_ready;
#if !defined(YMEMORY_NO_THREADS)
    YTHREAD thread;
    b8 threaded;
#endif
} TEST_HTTP_SERVER;

static void test_http_srv_close_conn(TEST_HTTP_SERVER* s) {
    if (s->tls) {
        net_tls_session_destroy(s->tls);
        s->tls = 0;
    }
    if (net_tcp_is_open(&s->conn)) {
        net_tcp_close(&s->conn);
    }
    s->active_conn = false;
    s->hs_done = false;
    s->req_len = 0;
    s->resp_len = 0;
    s->resp_sent = 0;
    s->resp_ready = false;
}

static void test_http_srv_build_response(TEST_HTTP_SERVER* s) {
    const char* hdr_end = strstr(s->req_buf, "\r\n\r\n");
    const char* body = hdr_end ? hdr_end + 4 : "";
    u32 body_len = (u32)(s->req_buf + s->req_len - body);

    if (strncmp(s->req_buf, "GET /chunked ", 13) == 0) {
        const char resp[] =
            "HTTP/1.1 200 OK\r\n"
            "Transfer-Encoding: chunked\r\n"
            "Content-Type: text/plain\r\n\r\n"
            "5\r\nchunk\r\n"
            "3\r\n-ok\r\n"
            "0\r\n\r\n";
        s->resp_len = (u32)sizeof(resp) - 1U;
        memcpy(s->resp_buf, resp, s->resp_len);
    } else if (strncmp(s->req_buf, "GET /big ", 9) == 0) {
        int n = snprintf(s->resp_buf, sizeof(s->resp_buf),
                         "HTTP/1.1 200 OK\r\nContent-Length: 4096\r\n\r\n");
        memset(s->resp_buf + n, 'A', 4096);
        s->resp_len = (u32)n + 4096U;
    } else if (strncmp(s->req_buf, "POST /echo ", 11) == 0 ||
               strncmp(s->req_buf, "PUT /echo ", 10) == 0 ||
               strncmp(s->req_buf, "DELETE /echo ", 13) == 0) {
        const char* hdr_val = strstr(s->req_buf, "X-Client: ");
        char xhdr[64] = "none";
        if (hdr_val) {
            hdr_val += 10;
            u32 k = 0;
            while (hdr_val[k] && hdr_val[k] != '\r' && k + 1U < sizeof(xhdr)) {
                xhdr[k] = hdr_val[k];
                k++;
            }
            xhdr[k] = '\0';
        }
        int n = snprintf(s->resp_buf, sizeof(s->resp_buf),
                         "HTTP/1.1 200 OK\r\n"
                         "Content-Type: text/plain\r\n"
                         "X-Echo: %s\r\n"
                         "Content-Length: %u\r\n\r\n",
                         xhdr, body_len);
        if (body_len > 0 && (u32)n + body_len <= sizeof(s->resp_buf)) {
            memcpy(s->resp_buf + n, body, body_len);
            n += (int)body_len;
        }
        s->resp_len = (u32)n;
    } else {
        const char resp[] =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: 2\r\n\r\nOK";
        s->resp_len = (u32)sizeof(resp) - 1U;
        memcpy(s->resp_buf, resp, s->resp_len);
    }
    s->resp_ready = true;
}

static void test_http_srv_poll(TEST_HTTP_SERVER* s) {
    if (!s->active_conn) {
        NET_TCP_SOCKET c = {0};
        if (net_tcp_accept(&s->listener, &c) == NET_SOCKET_OK) {
            s->conn = c;
            s->active_conn = true;
            s->hs_done = !s->use_tls;
            s->req_len = 0;
            s->resp_len = 0;
            s->resp_sent = 0;
            s->resp_ready = false;
            if (s->use_tls) {
                NET_TLS_SERVER_CONFIG scfg = {0};
                scfg.cert_pem = s->use_untrusted_cert ? NET_TEST_UNTRUSTED_CERT_PEM : NET_TEST_SERVER_CERT_PEM;
                scfg.cert_pem_size = (u32)((s->use_untrusted_cert ? sizeof(NET_TEST_UNTRUSTED_CERT_PEM) : sizeof(NET_TEST_SERVER_CERT_PEM)) - 1U);
                scfg.key_pem = s->use_untrusted_cert ? NET_TEST_UNTRUSTED_KEY_PEM : NET_TEST_SERVER_KEY_PEM;
                scfg.key_pem_size = (u32)((s->use_untrusted_cert ? sizeof(NET_TEST_UNTRUSTED_KEY_PEM) : sizeof(NET_TEST_SERVER_KEY_PEM)) - 1U);
                s->tls = net_tls_server_create(&s->conn, &scfg, 0);
                if (!s->tls) {
                    test_http_srv_close_conn(s);
                }
            }
        }
        return;
    }

    if (s->use_tls && !s->hs_done) {
        NET_TLS_RESULT hr = net_tls_handshake_step(s->tls);
        if (hr == NET_TLS_OK) s->hs_done = true;
        else if (hr < 0) test_http_srv_close_conn(s);
        return;
    }

    if (!s->resp_ready) {
        u32 got = 0;
        b8 fatal = false;
        if (s->tls) {
            NET_TLS_RESULT rr = net_tls_recv(s->tls, s->req_buf + s->req_len, (u32)sizeof(s->req_buf) - 1U - s->req_len, &got);
            if (rr != NET_TLS_OK && rr != NET_TLS_WANT_READ && rr != NET_TLS_WANT_WRITE) fatal = true;
        } else {
            NET_SOCKET_RESULT rr = net_tcp_recv(&s->conn, s->req_buf + s->req_len, (u32)sizeof(s->req_buf) - 1U - s->req_len, &got);
            if (rr != NET_SOCKET_OK && rr != NET_SOCKET_WOULD_BLOCK) fatal = true;
        }
        if (fatal) {
            test_http_srv_close_conn(s);
            return;
        }
        if (got > 0) {
            s->req_len += got;
            s->req_buf[s->req_len] = '\0';
            const char* hdr_end = strstr(s->req_buf, "\r\n\r\n");
            if (hdr_end) {
                u32 want_body = 0;
                const char* cl = strstr(s->req_buf, "Content-Length: ");
                if (cl && cl < hdr_end) want_body = (u32)atoi(cl + 16);
                u32 have_body = (u32)(s->req_buf + s->req_len - (hdr_end + 4));
                if (have_body >= want_body) {
                    test_http_srv_build_response(s);
                }
            }
        }
    }

    if (s->resp_ready) {
        if (s->resp_sent < s->resp_len) {
            u32 sent = 0;
            b8 fatal = false;
            if (s->tls) {
                NET_TLS_RESULT sr = net_tls_send(s->tls, s->resp_buf + s->resp_sent, s->resp_len - s->resp_sent, &sent);
                if (sr != NET_TLS_OK && sr != NET_TLS_WANT_READ && sr != NET_TLS_WANT_WRITE) fatal = true;
            } else {
                NET_SOCKET_RESULT sr = net_tcp_send(&s->conn, s->resp_buf + s->resp_sent, s->resp_len - s->resp_sent, &sent);
                if (sr != NET_SOCKET_OK && sr != NET_SOCKET_WOULD_BLOCK) fatal = true;
            }
            if (fatal) {
                test_http_srv_close_conn(s);
                return;
            }
            s->resp_sent += sent;
        }
        if (s->resp_sent >= s->resp_len) {
            if (s->tls) (void)net_tls_close_notify(s->tls);
            test_http_srv_close_conn(s);
        }
    }
}

#if !defined(YMEMORY_NO_THREADS)
static u32 test_http_srv_thread_fn(void* params) {
    TEST_HTTP_SERVER* s = (TEST_HTTP_SERVER*)params;
    while (!atomic_load_explicit(&s->stop, memory_order_acquire)) {
        test_http_srv_poll(s);
        platform_sleep(1);
    }
    test_http_srv_close_conn(s);
    return 0;
}
#endif

static b8 test_http_srv_start(TEST_HTTP_SERVER* s, b8 use_tls, b8 use_untrusted) {
    memset(s, 0, sizeof(*s));
    s->listener.handle = NET_SOCKET_INVALID_HANDLE;
    s->conn.handle = NET_SOCKET_INVALID_HANDLE;
    s->use_tls = use_tls;
    s->use_untrusted_cert = use_untrusted;
    NET_ADDRESS bind = net_address_loopback_v4(0);
    if (net_tcp_listen(&bind, 8, true, &s->listener) != NET_SOCKET_OK) return false;
    s->port = net_tcp_local_address(&s->listener).port;
#if !defined(YMEMORY_NO_THREADS)
    s->threaded = ythread_create(test_http_srv_thread_fn, s, false, &s->thread);
    if (!s->threaded) {
        net_tcp_close(&s->listener);
        return false;
    }
#endif
    return true;
}

static void test_http_srv_stop(TEST_HTTP_SERVER* s) {
#if !defined(YMEMORY_NO_THREADS)
    atomic_store_explicit(&s->stop, 1U, memory_order_release);
    if (s->threaded) {
        (void)ythread_join(&s->thread);
        s->threaded = false;
    }
#else
    s->stop = 1U;
#endif
    test_http_srv_close_conn(s);
    net_tcp_close(&s->listener);
}

static b8 wait_http_response(NET_HTTP_CLIENT* client, TEST_HTTP_SERVER* srv, NET_HTTP_RESPONSE* out_resp) {
    f64 deadline = platform_get_absolute_time() + 5.0;
    while (platform_get_absolute_time() < deadline) {
#if defined(YMEMORY_NO_THREADS)
        if (srv) test_http_srv_poll(srv);
#else
        (void)srv;
#endif
        net_http_poll(client);
        if (net_http_poll_response(client, out_resp)) return true;
        platform_sleep(1);
    }
    return false;
}

static void* init_local_job_system(void) {
    JOB_SYSTEM_CONFIG cfg = {0};
#if !defined(YMEMORY_NO_THREADS)
    cfg.frame_worker_count = 1;
    cfg.io_worker_count = 2;
#else
    cfg.single_threaded = true;
#endif
    u64 mem_req = 0;
    if (!job_system_init(&mem_req, 0, &cfg)) return 0;
    void* state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
    if (!state) return 0;
    if (!job_system_init(&mem_req, state, &cfg)) {
        yfree(state);
        return 0;
    }
    return state;
}

static u8 should_perform_async_http_and_https_roundtrips(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* js_state = init_local_job_system();
    expect_to_be_true(js_state != 0);

    NET_HTTP_CLIENT* client = net_http_client_create(0);
    expect_to_be_true(client != 0);

    // 1. Plain HTTP GET (chunked), POST/PUT/DELETE with custom headers & body, oversized cap, cancel.
    TEST_HTTP_SERVER http_srv;
    expect_to_be_true(test_http_srv_start(&http_srv, false, false));

    char url[128];
    NET_HTTP_RESPONSE resp = {0};

    // GET /chunked
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/chunked", (u32)http_srv.port);
    NET_HTTP_REQUEST_DESC d = {0};
    d.method = NET_HTTP_GET;
    d.url = url;
    NET_HTTP_REQUEST_ID rid = net_http_request(client, &d);
    expect_to_be_true(net_http_request_id_is_valid(rid));
    expect_to_be_true(wait_http_response(client, &http_srv, &resp));
    expect_should_be(NET_HTTP_OK, resp.status);
    expect_should_be(200, resp.http_status_code);
    expect_to_be_true(strcmp((const char*)resp.body, "chunk-ok") == 0);
    net_http_response_destroy(&resp);

    // POST /echo
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/echo", (u32)http_srv.port);
    NET_HTTP_HEADER req_hdrs[] = {{"X-Client", "ywmaa-http"}};
    d = (NET_HTTP_REQUEST_DESC){0};
    d.method = NET_HTTP_POST;
    d.url = url;
    d.headers = req_hdrs;
    d.header_count = 1;
    d.body = "payload-123";
    d.body_size = 11;
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &http_srv, &resp));
    expect_should_be(NET_HTTP_OK, resp.status);
    expect_to_be_true(strcmp((const char*)resp.body, "payload-123") == 0);
    expect_to_be_true(strcmp(net_http_response_header(&resp, "x-echo"), "ywmaa-http") == 0);
    net_http_response_destroy(&resp);

    // PUT & DELETE
    d.method = NET_HTTP_PUT;
    d.body = "put-body";
    d.body_size = 8;
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &http_srv, &resp));
    expect_should_be(NET_HTTP_OK, resp.status);
    expect_to_be_true(strcmp((const char*)resp.body, "put-body") == 0);
    net_http_response_destroy(&resp);

    d.method = NET_HTTP_DELETE;
    d.body = 0;
    d.body_size = 0;
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &http_srv, &resp));
    expect_should_be(NET_HTTP_OK, resp.status);
    net_http_response_destroy(&resp);

    // Oversized response cap rejection
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/big", (u32)http_srv.port);
    d = (NET_HTTP_REQUEST_DESC){0};
    d.method = NET_HTTP_GET;
    d.url = url;
    d.max_response_bytes = 512;
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &http_srv, &resp));
    expect_should_be(NET_HTTP_ERR_RESPONSE_TOO_LARGE, resp.status);
    net_http_response_destroy(&resp);

    test_http_srv_stop(&http_srv);

    // 2. HTTPS with verified test CA
    TEST_HTTP_SERVER https_srv;
    expect_to_be_true(test_http_srv_start(&https_srv, true, false));
    snprintf(url, sizeof(url), "https://localhost:%u/echo", (u32)https_srv.port);
    d = (NET_HTTP_REQUEST_DESC){0};
    d.method = NET_HTTP_POST;
    d.url = url;
    d.body = "secure-hello";
    d.body_size = 12;
    d.ca_pem = NET_TEST_CA_CERT_PEM;
    d.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &https_srv, &resp));
    expect_should_be(NET_HTTP_OK, resp.status);
    expect_should_be(200, resp.http_status_code);
    expect_to_be_true(strcmp((const char*)resp.body, "secure-hello") == 0);
    net_http_response_destroy(&resp);

    // Cancel test (immediate cancel after submit)
    d.method = NET_HTTP_GET;
    d.body = 0;
    d.body_size = 0;
    rid = net_http_request(client, &d);
    net_http_cancel(client, rid);
    expect_to_be_true(wait_http_response(client, &https_srv, &resp));
    expect_to_be_true(resp.status == NET_HTTP_CANCELLED || resp.status == NET_HTTP_OK);
    net_http_response_destroy(&resp);
    test_http_srv_stop(&https_srv);

    // 3. HTTPS untrusted cert rejected by default
    TEST_HTTP_SERVER bad_https_srv;
    expect_to_be_true(test_http_srv_start(&bad_https_srv, true, true));
    snprintf(url, sizeof(url), "https://localhost:%u/", (u32)bad_https_srv.port);
    d = (NET_HTTP_REQUEST_DESC){0};
    d.method = NET_HTTP_GET;
    d.url = url;
    d.ca_pem = NET_TEST_CA_CERT_PEM;
    d.ca_pem_size = (u32)(sizeof(NET_TEST_CA_CERT_PEM) - 1U);
    rid = net_http_request(client, &d);
    expect_to_be_true(wait_http_response(client, &bad_https_srv, &resp));
    expect_should_be(NET_HTTP_ERR_CERT_VERIFY, resp.status);
    net_http_response_destroy(&resp);
    test_http_srv_stop(&bad_https_srv);

    net_http_client_destroy(client);
    job_system_shutdown(js_state);
    yfree(js_state);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_http async HTTP/HTTPS"));
    return true;
}

void net_http_register_tests(void) {
    test_manager_register_test(should_parse_urls_and_serialize_requests, "Net HTTP: URL parser & request serializer (incl. CRLF rejection)");
    test_manager_register_test(should_parse_fixed_chunked_and_reject_malformed_or_oversized, "Net HTTP: incremental parser (Content-Length, chunked, malformed, caps)");
    test_manager_register_test(should_perform_async_http_and_https_roundtrips, "Net HTTP: async localhost HTTP & HTTPS round-trips on job_system");
}

#else

void net_http_register_tests(void) {}

#endif
