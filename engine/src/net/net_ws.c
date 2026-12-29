#include "net/net_ws.h"

#ifdef YNET_DISABLED

b8 net_ws_compute_accept_key(const char* client_key, char out_accept[32]) {
    (void)client_key;
    if (out_accept) out_accept[0] = '\0';
    return false;
}

void net_ws_apply_mask(u8* data, u32 len, const u8 mask_key[4]) {
    (void)data;
    (void)len;
    (void)mask_key;
}

u32 net_ws_encode_frame(u8 opcode, b8 fin, b8 masked, const u8 mask_key[4], const u8* payload, u32 payload_len, u8* out_buf, u32 out_capacity) {
    (void)opcode;
    (void)fin;
    (void)masked;
    (void)mask_key;
    (void)payload;
    (void)payload_len;
    (void)out_buf;
    (void)out_capacity;
    return 0;
}

NET_WS_RESULT net_ws_decode_frame_header(const u8* data, u32 size, u32 max_payload_bytes, NET_WS_FRAME_HEADER* out_hdr) {
    (void)data;
    (void)size;
    (void)max_payload_bytes;
    if (out_hdr) *out_hdr = (NET_WS_FRAME_HEADER){0};
    return NET_WS_ERR_UNSUPPORTED;
}

b8 net_ws_is_available(void) { return false; }

NET_WS_CONN* net_ws_client_connect(const NET_WS_CLIENT_CONFIG* config) {
    (void)config;
    return 0;
}

void net_ws_conn_destroy(NET_WS_CONN* conn) { (void)conn; }
void net_ws_conn_poll(NET_WS_CONN* conn) { (void)conn; }
NET_WS_STATE net_ws_conn_state(const NET_WS_CONN* conn) { (void)conn; return NET_WS_STATE_CLOSED; }
u16 net_ws_conn_close_code(const NET_WS_CONN* conn) { (void)conn; return 0; }
NET_WS_RESULT net_ws_conn_last_error(const NET_WS_CONN* conn) { (void)conn; return NET_WS_ERR_UNSUPPORTED; }

NET_WS_RESULT net_ws_conn_send(NET_WS_CONN* conn, NET_WS_MSG_TYPE type, const void* data, u32 size) {
    (void)conn; (void)type; (void)data; (void)size;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_send_raw_frame(NET_WS_CONN* conn, u8 opcode, b8 fin, const void* data, u32 size) {
    (void)conn; (void)opcode; (void)fin; (void)data; (void)size;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_send_ping(NET_WS_CONN* conn, const void* payload, u32 size) {
    (void)conn; (void)payload; (void)size;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_close(NET_WS_CONN* conn, u16 code, const char* reason) {
    (void)conn; (void)code; (void)reason;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_recv(NET_WS_CONN* conn, void* out_data, u32 capacity, u32* out_size, NET_WS_MSG_TYPE* out_type) {
    (void)conn; (void)out_data; (void)capacity;
    if (out_size) *out_size = 0;
    if (out_type) *out_type = NET_WS_MSG_NONE;
    return NET_WS_ERR_UNSUPPORTED;
}

b8 net_ws_conn_take_pong(NET_WS_CONN* conn, u8* out_payload, u32 capacity, u32* out_size) {
    (void)conn; (void)out_payload; (void)capacity;
    if (out_size) *out_size = 0;
    return false;
}

NET_WS_SERVER* net_ws_server_create(const NET_WS_SERVER_CONFIG* config) { (void)config; return 0; }
void net_ws_server_destroy(NET_WS_SERVER* server) { (void)server; }
NET_ADDRESS net_ws_server_local_address(const NET_WS_SERVER* server) { (void)server; return (NET_ADDRESS){0}; }
void net_ws_server_poll(NET_WS_SERVER* server) { (void)server; }
NET_WS_CONN* net_ws_server_accept(NET_WS_SERVER* server) { (void)server; return 0; }

#else  // !YNET_DISABLED

#include "net/net_http.h"
#include "net/net_socket.h"
#include "net/ynet_crypto.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Pure-C RFC 6455 framing helpers (shared across native & Web)
// ---------------------------------------------------------------------------

static const char WS_GUID[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

b8 net_ws_compute_accept_key(const char* client_key, char out_accept[32]) {
    if (out_accept) out_accept[0] = '\0';
    if (!client_key || !out_accept) return false;
    u32 key_len = (u32)strlen(client_key);
    if (key_len == 0 || key_len > 128U) return false;

    char concat[192];
    u32 guid_len = (u32)(sizeof(WS_GUID) - 1U);
    if (key_len + guid_len >= sizeof(concat)) return false;
    memcpy(concat, client_key, key_len);
    memcpy(concat + key_len, WS_GUID, guid_len);

    u8 sha1[20];
    if (!net_tls_sha1((const u8*)concat, key_len + guid_len, sha1)) {
        return false;
    }
    return net_tls_base64_encode(sha1, sizeof(sha1), out_accept, 32U, 0);
}

void net_ws_apply_mask(u8* data, u32 len, const u8 mask_key[4]) {
    if (!data || !mask_key || len == 0) return;
    for (u32 i = 0; i < len; ++i) {
        data[i] ^= mask_key[i & 3U];
    }
}

static b8 is_known_ws_opcode(u8 op) {
    return op == NET_WS_OP_CONTINUATION || op == NET_WS_OP_TEXT || op == NET_WS_OP_BINARY ||
           op == NET_WS_OP_CLOSE || op == NET_WS_OP_PING || op == NET_WS_OP_PONG;
}

static b8 is_control_opcode(u8 op) {
    return (op & 0x08U) != 0;
}

u32 net_ws_encode_frame(
    u8 opcode,
    b8 fin,
    b8 masked,
    const u8 mask_key[4],
    const u8* payload,
    u32 payload_len,
    u8* out_buf,
    u32 out_capacity) {
    if (!out_buf || !is_known_ws_opcode(opcode)) return 0;
    if (payload_len > 0 && !payload) return 0;
    if (masked && !mask_key) return 0;
    if (is_control_opcode(opcode) && (!fin || payload_len > 125U)) return 0;

    u32 hdr_len = 2U;
    if (payload_len >= 126U && payload_len <= 65535U) hdr_len += 2U;
    else if (payload_len > 65535U) hdr_len += 8U;
    if (masked) hdr_len += 4U;

    if ((u64)hdr_len + (u64)payload_len > (u64)out_capacity) return 0;

    out_buf[0] = (u8)((fin ? 0x80U : 0x00U) | (opcode & 0x0FU));
    u8 mask_bit = masked ? 0x80U : 0x00U;
    u32 pos = 2U;
    if (payload_len < 126U) {
        out_buf[1] = (u8)(mask_bit | payload_len);
    } else if (payload_len <= 65535U) {
        out_buf[1] = (u8)(mask_bit | 126U);
        out_buf[pos++] = (u8)((payload_len >> 8) & 0xFFU);
        out_buf[pos++] = (u8)(payload_len & 0xFFU);
    } else {
        out_buf[1] = (u8)(mask_bit | 127U);
        u64 plen64 = (u64)payload_len;
        for (i32 s = 56; s >= 0; s -= 8) {
            out_buf[pos++] = (u8)((plen64 >> s) & 0xFFU);
        }
    }

    if (masked) {
        memcpy(out_buf + pos, mask_key, 4);
        pos += 4U;
    }
    if (payload_len > 0) {
        memcpy(out_buf + pos, payload, payload_len);
        if (masked) {
            net_ws_apply_mask(out_buf + pos, payload_len, mask_key);
        }
        pos += payload_len;
    }
    return pos;
}

NET_WS_RESULT net_ws_decode_frame_header(
    const u8* data,
    u32 size,
    u32 max_payload_bytes,
    NET_WS_FRAME_HEADER* out_hdr) {
    if (out_hdr) *out_hdr = (NET_WS_FRAME_HEADER){0};
    if (!out_hdr || (!data && size > 0)) return NET_WS_ERR_INVALID;
    if (size < 2U) return NET_WS_EMPTY;

    u8 b0 = data[0];
    u8 b1 = data[1];
    b8 fin = (b0 & 0x80U) != 0;
    b8 rsv_zero = (b0 & 0x70U) == 0;
    u8 opcode = (u8)(b0 & 0x0FU);
    b8 masked = (b1 & 0x80U) != 0;
    u8 len7 = (u8)(b1 & 0x7FU);

    if (!rsv_zero || !is_known_ws_opcode(opcode)) return NET_WS_ERR_PROTOCOL;
    if (is_control_opcode(opcode) && (!fin || len7 > 125U)) return NET_WS_ERR_PROTOCOL;

    u32 hdr_size = 2U;
    u64 payload_len = 0;
    if (len7 < 126U) {
        payload_len = len7;
    } else if (len7 == 126U) {
        if (size < 4U) return NET_WS_EMPTY;
        payload_len = ((u64)data[2] << 8) | (u64)data[3];
        hdr_size = 4U;
    } else {
        if (size < 10U) return NET_WS_EMPTY;
        // RFC 6455: most significant bit of 64-bit length MUST be 0.
        if (data[2] & 0x80U) return NET_WS_ERR_PROTOCOL;
        for (u32 i = 0; i < 8U; ++i) {
            payload_len = (payload_len << 8) | (u64)data[2U + i];
        }
        hdr_size = 10U;
    }

    if (max_payload_bytes > 0 && payload_len > (u64)max_payload_bytes) {
        return NET_WS_ERR_TOO_LARGE;
    }

    if (masked) {
        if (size < hdr_size + 4U) return NET_WS_EMPTY;
        memcpy(out_hdr->mask_key, data + hdr_size, 4);
        hdr_size += 4U;
    }

    out_hdr->fin = fin;
    out_hdr->rsv_zero = rsv_zero;
    out_hdr->masked = masked;
    out_hdr->opcode = opcode;
    out_hdr->header_size = hdr_size;
    out_hdr->payload_length = payload_len;
    return NET_WS_OK;
}

// ---------------------------------------------------------------------------
// Platform implementations
// ---------------------------------------------------------------------------

#if defined(YPLATFORM_WEB)

#include <emscripten.h>

EM_JS(int, js_net_ws_connect, (const char* url, u32 url_len, const char* proto, u32 proto_len, u32 max_msg_bytes), {
    if (!Module.netWs) return 0;
    return Module.netWs.connect(url, url_len, proto, proto_len, max_msg_bytes);
})
EM_JS(void, js_net_ws_destroy, (int id), {
    if (Module.netWs) Module.netWs.destroy(id);
})
EM_JS(int, js_net_ws_state, (int id), {
    return Module.netWs ? Module.netWs.getState(id) : 0;
})
EM_JS(int, js_net_ws_close_code, (int id), {
    return Module.netWs ? Module.netWs.getCloseCode(id) : 0;
})
EM_JS(int, js_net_ws_send, (int id, int msg_type, const void* data, u32 size), {
    return Module.netWs ? Module.netWs.send(id, msg_type, data, size) : -2;
})
EM_JS(void, js_net_ws_close, (int id, u32 code, const char* reason, u32 reason_len), {
    if (Module.netWs) Module.netWs.close(id, code, reason, reason_len);
})
EM_JS(int, js_net_ws_peek, (int id, u32* out_meta), {
    return Module.netWs ? Module.netWs.peekMessage(id, out_meta) : 0;
})
EM_JS(int, js_net_ws_pop, (int id, void* dst, u32 cap), {
    return Module.netWs ? Module.netWs.popMessage(id, dst, cap) : 0;
})

struct NET_WS_CONN {
    ALLOCATOR allocator;
    int js_id;
};

b8 net_ws_is_available(void) { return true; }

NET_WS_CONN* net_ws_client_connect(const NET_WS_CLIENT_CONFIG* config) {
    if (!config || !config->url) return 0;
    NET_URL parsed;
    if (!net_http_parse_url(config->url, &parsed)) return 0;
    if (strcmp(parsed.scheme, "ws") != 0 && strcmp(parsed.scheme, "wss") != 0) return 0;

    ALLOCATOR alloc = config->allocator.vtable ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    u32 proto_len = config->subprotocol ? (u32)strlen(config->subprotocol) : 0;
    int id = js_net_ws_connect(
        config->url, (u32)strlen(config->url),
        config->subprotocol ? config->subprotocol : "", proto_len,
        config->max_message_bytes > 0 ? config->max_message_bytes : NET_WS_DEFAULT_MAX_MESSAGE_BYTES);
    if (id <= 0) return 0;

    NET_WS_CONN* c = (NET_WS_CONN*)allocator_allocate(&alloc, sizeof(NET_WS_CONN), 8, MEMORY_TAG_NET);
    if (!c) {
        js_net_ws_destroy(id);
        return 0;
    }
    c->allocator = alloc;
    c->js_id = id;
    return c;
}

void net_ws_conn_destroy(NET_WS_CONN* conn) {
    if (!conn) return;
    js_net_ws_destroy(conn->js_id);
    ALLOCATOR alloc = conn->allocator;
    allocator_free(&alloc, conn, sizeof(NET_WS_CONN));
}

void net_ws_conn_poll(NET_WS_CONN* conn) { (void)conn; }

NET_WS_STATE net_ws_conn_state(const NET_WS_CONN* conn) {
    return conn ? (NET_WS_STATE)js_net_ws_state(conn->js_id) : NET_WS_STATE_CLOSED;
}

u16 net_ws_conn_close_code(const NET_WS_CONN* conn) {
    return conn ? (u16)js_net_ws_close_code(conn->js_id) : 0;
}

NET_WS_RESULT net_ws_conn_last_error(const NET_WS_CONN* conn) {
    (void)conn;
    return NET_WS_OK;
}

NET_WS_RESULT net_ws_conn_send(NET_WS_CONN* conn, NET_WS_MSG_TYPE type, const void* data, u32 size) {
    if (!conn || (size > 0 && !data)) return NET_WS_ERR_INVALID;
    return (NET_WS_RESULT)js_net_ws_send(conn->js_id, (int)type, data, size);
}

NET_WS_RESULT net_ws_conn_send_raw_frame(NET_WS_CONN* conn, u8 opcode, b8 fin, const void* data, u32 size) {
    (void)conn; (void)opcode; (void)fin; (void)data; (void)size;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_send_ping(NET_WS_CONN* conn, const void* payload, u32 size) {
    (void)conn; (void)payload; (void)size;
    return NET_WS_ERR_UNSUPPORTED;
}

NET_WS_RESULT net_ws_conn_close(NET_WS_CONN* conn, u16 code, const char* reason) {
    if (!conn) return NET_WS_ERR_INVALID;
    js_net_ws_close(conn->js_id, (u32)code, reason ? reason : "", reason ? (u32)strlen(reason) : 0);
    return NET_WS_OK;
}

NET_WS_RESULT net_ws_conn_recv(NET_WS_CONN* conn, void* out_data, u32 capacity, u32* out_size, NET_WS_MSG_TYPE* out_type) {
    if (out_size) *out_size = 0;
    if (out_type) *out_type = NET_WS_MSG_NONE;
    if (!conn || !out_data || capacity == 0) return NET_WS_ERR_INVALID;
    u32 meta[2] = {0, 0};
    if (!js_net_ws_peek(conn->js_id, meta)) return NET_WS_EMPTY;
    if (meta[0] > capacity) {
        if (out_size) *out_size = meta[0];
        return NET_WS_ERR_TOO_LARGE;
    }
    int rc = js_net_ws_pop(conn->js_id, out_data, capacity);
    if (rc < 0) return (NET_WS_RESULT)rc;
    if (out_size) *out_size = meta[0];
    if (out_type) *out_type = (NET_WS_MSG_TYPE)meta[1];
    return NET_WS_OK;
}

b8 net_ws_conn_take_pong(NET_WS_CONN* conn, u8* out_payload, u32 capacity, u32* out_size) {
    (void)conn; (void)out_payload; (void)capacity;
    if (out_size) *out_size = 0;
    return false;
}

// Browser cannot host a listening WebSocket server.
NET_WS_SERVER* net_ws_server_create(const NET_WS_SERVER_CONFIG* config) { (void)config; return 0; }
void net_ws_server_destroy(NET_WS_SERVER* server) { (void)server; }
NET_ADDRESS net_ws_server_local_address(const NET_WS_SERVER* server) { (void)server; return (NET_ADDRESS){0}; }
void net_ws_server_poll(NET_WS_SERVER* server) { (void)server; }
NET_WS_CONN* net_ws_server_accept(NET_WS_SERVER* server) { (void)server; return 0; }

#else  // Native non-blocking RFC 6455 client & server

#include "systems/job_system.h"

#define WS_MAX_HTTP_HANDSHAKE_BYTES 8192U
#define WS_MAX_MSG_QUEUE 64U

typedef enum WS_PHASE {
    WS_PHASE_DNS = 0,
    WS_PHASE_TCP_CONNECT = 1,
    WS_PHASE_TLS_HANDSHAKE = 2,
    WS_PHASE_HTTP_SEND = 3,
    WS_PHASE_HTTP_RECV = 4,
    WS_PHASE_OPEN = 5,
    WS_PHASE_CLOSING = 6,
    WS_PHASE_CLOSED = 7,
} WS_PHASE;

typedef struct WS_QUEUED_MSG {
    NET_WS_MSG_TYPE type;
    u8* data;
    u32 size;
    u32 cap;
} WS_QUEUED_MSG;

typedef struct WS_DNS_TASK {
    char host[NET_URL_HOST_MAX];
    u16 port;
    NET_ADDRESS addrs[8];
    u32 addr_count;
    NET_SOCKET_RESULT result;
    YJOB_COUNTER done_counter;
    b8 dispatched;
} WS_DNS_TASK;

struct NET_WS_CONN {
    ALLOCATOR allocator;
    b8 is_server;
    WS_PHASE phase;
    NET_WS_RESULT last_error;
    u16 close_code;
    b8 close_sent;
    b8 close_received;
    b8 use_tls;

    NET_URL url;
    char subprotocol[64];
    char expected_accept[32];
    NET_TLS_VERIFY_MODE tls_verify_mode;
    char* ca_pem;
    u32 ca_pem_size;
    char* ca_file_path;
    u32 ca_file_path_cap;
    b8 has_pin;
    u8 pinned_sha256[32];

    u32 max_frame_bytes;
    u32 max_message_bytes;

    WS_DNS_TASK* dns;
    NET_ADDRESS addrs[8];
    u32 addr_count;
    u32 addr_index;

    NET_TCP_SOCKET sock;
    NET_TLS_SESSION* tls;

    u8* rx_buf;
    u32 rx_len;
    u32 rx_cap;

    u8* tx_buf;
    u32 tx_len;
    u32 tx_cap;

    u8* frag_buf;
    u32 frag_len;
    u32 frag_cap;
    NET_WS_MSG_TYPE frag_type;
    b8 frag_active;

    WS_QUEUED_MSG msg_queue[WS_MAX_MSG_QUEUE];
    u32 msg_head;
    u32 msg_tail;
    u32 msg_count;

    b8 pong_ready;
    u8 pong_payload[125];
    u32 pong_len;
};

static b8 ws_ascii_ieq_z(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static b8 ws_ascii_icontains(const char* haystack, const char* needle) {
    u32 nlen = (u32)strlen(needle);
    if (nlen == 0) return true;
    for (const char* p = haystack; *p; ++p) {
        u32 i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

static b8 ws_buf_append(const ALLOCATOR* alloc, u8** buf, u32* len, u32* cap, const void* data, u32 size, u32 max_cap) {
    if (size == 0) return true;
    if ((u64)*len + (u64)size > (u64)max_cap) return false;
    u32 needed = *len + size;
    if (needed > *cap) {
        u32 new_cap = *cap ? *cap * 2U : 4096U;
        if (new_cap < needed) new_cap = needed;
        if (new_cap > max_cap) new_cap = max_cap;
        u8* next = (u8*)allocator_reallocate(alloc, *buf, *cap, new_cap, 8, MEMORY_TAG_NET);
        if (!next) return false;
        *buf = next;
        *cap = new_cap;
    }
    memcpy(*buf + *len, data, size);
    *len += size;
    return true;
}

static void ws_buf_consume(u8* buf, u32* len, u32 count) {
    if (!buf || count == 0) return;
    if (count >= *len) {
        *len = 0;
        return;
    }
    memmove(buf, buf + count, *len - count);
    *len -= count;
}

static void ws_conn_close_transport(NET_WS_CONN* c) {
    if (c->tls) {
        net_tls_session_destroy(c->tls);
        c->tls = 0;
    }
    if (net_tcp_is_open(&c->sock)) {
        net_tcp_close(&c->sock);
    }
}

static void ws_conn_fail(NET_WS_CONN* c, NET_WS_RESULT err, u16 close_code) {
    if (c->last_error == NET_WS_OK) c->last_error = err;
    if (c->close_code == 0 && close_code != 0) c->close_code = close_code;
    ws_conn_close_transport(c);
    c->phase = WS_PHASE_CLOSED;
}

static b8 ws_conn_queue_tx(NET_WS_CONN* c, const void* data, u32 size) {
    u32 max_tx = c->max_message_bytes + 65536U;
    return ws_buf_append(&c->allocator, &c->tx_buf, &c->tx_len, &c->tx_cap, data, size, max_tx);
}

static void ws_conn_flush_tx(NET_WS_CONN* c) {
    while (c->tx_len > 0 && net_tcp_is_open(&c->sock)) {
        u32 sent = 0;
        if (c->tls && net_tls_is_handshake_done(c->tls)) {
            NET_TLS_RESULT r = net_tls_send(c->tls, c->tx_buf, c->tx_len, &sent);
            if (r == NET_TLS_WANT_READ || r == NET_TLS_WANT_WRITE) return;
            if (r != NET_TLS_OK) {
                ws_conn_fail(c, NET_WS_ERR_IO, 1006);
                return;
            }
        } else if (!c->tls) {
            NET_SOCKET_RESULT r = net_tcp_send(&c->sock, c->tx_buf, c->tx_len, &sent);
            if (r == NET_SOCKET_WOULD_BLOCK) return;
            if (r != NET_SOCKET_OK) {
                ws_conn_fail(c, NET_WS_ERR_IO, 1006);
                return;
            }
        } else {
            return;
        }
        ws_buf_consume(c->tx_buf, &c->tx_len, sent);
    }
}

static NET_WS_RESULT ws_conn_read_raw(NET_WS_CONN* c, b8* out_eof) {
    if (out_eof) *out_eof = false;
    u8 tmp[4096];
    u32 max_rx = c->max_frame_bytes + 65536U;
    for (u32 iter = 0; iter < 16U; ++iter) {
        u32 room = max_rx > c->rx_len ? max_rx - c->rx_len : 0;
        if (room == 0) return NET_WS_OK;
        u32 want = room < sizeof(tmp) ? room : (u32)sizeof(tmp);
        u32 recvd = 0;
        if (c->tls) {
            NET_TLS_RESULT r = net_tls_recv(c->tls, tmp, want, &recvd);
            if (r == NET_TLS_WANT_READ || r == NET_TLS_WANT_WRITE) return NET_WS_OK;
            if (r == NET_TLS_CLOSED) {
                if (out_eof) *out_eof = true;
                return NET_WS_CLOSED;
            }
            if (r != NET_TLS_OK) {
                ws_conn_fail(c, NET_WS_ERR_IO, 1006);
                return NET_WS_ERR_IO;
            }
        } else {
            NET_SOCKET_RESULT r = net_tcp_recv(&c->sock, tmp, want, &recvd);
            if (r == NET_SOCKET_WOULD_BLOCK) return NET_WS_OK;
            if (r == NET_SOCKET_CLOSED) {
                if (out_eof) *out_eof = true;
                return NET_WS_CLOSED;
            }
            if (r != NET_SOCKET_OK) {
                ws_conn_fail(c, NET_WS_ERR_IO, 1006);
                return NET_WS_ERR_IO;
            }
        }
        if (recvd > 0) {
            if (!ws_buf_append(&c->allocator, &c->rx_buf, &c->rx_len, &c->rx_cap, tmp, recvd, max_rx)) {
                ws_conn_fail(c, NET_WS_ERR_NO_MEMORY, 1009);
                return NET_WS_ERR_NO_MEMORY;
            }
        }
    }
    return NET_WS_OK;
}

static NET_WS_RESULT ws_conn_enqueue_frame(NET_WS_CONN* c, u8 opcode, b8 fin, const void* payload, u32 size) {
    if (size > c->max_frame_bytes) return NET_WS_ERR_TOO_LARGE;
    u32 max_encoded = size + 14U;
    u8 stack_buf[2048];
    u8* enc = stack_buf;
    b8 heap_enc = false;
    if (max_encoded > sizeof(stack_buf)) {
        enc = (u8*)allocator_allocate(&c->allocator, max_encoded, 8, MEMORY_TAG_NET);
        if (!enc) return NET_WS_ERR_NO_MEMORY;
        heap_enc = true;
    }

    u8 mask_key[4] = {0};
    b8 masked = !c->is_server;
    if (masked && !ynet_crypto_random_bytes(mask_key, 4)) {
        if (heap_enc) allocator_free(&c->allocator, enc, max_encoded);
        return NET_WS_ERR_IO;
    }
    u32 enc_len = net_ws_encode_frame(opcode, fin, masked, masked ? mask_key : 0, (const u8*)payload, size, enc, max_encoded);
    if (enc_len == 0) {
        if (heap_enc) allocator_free(&c->allocator, enc, max_encoded);
        return NET_WS_ERR_INVALID;
    }

    b8 ok = ws_conn_queue_tx(c, enc, enc_len);
    if (heap_enc) allocator_free(&c->allocator, enc, max_encoded);
    if (!ok) return NET_WS_ERR_NO_MEMORY;
    ws_conn_flush_tx(c);
    return NET_WS_OK;
}

static void ws_conn_push_msg(NET_WS_CONN* c, NET_WS_MSG_TYPE type, const u8* data, u32 size) {
    if (c->msg_count >= WS_MAX_MSG_QUEUE) {
        return;
    }
    u32 cap = size + 1U;
    u8* copy = (u8*)allocator_allocate(&c->allocator, cap, 8, MEMORY_TAG_NET);
    if (!copy) return;
    if (size > 0 && data) memcpy(copy, data, size);
    copy[size] = '\0';
    WS_QUEUED_MSG* m = &c->msg_queue[c->msg_tail];
    m->type = type;
    m->data = copy;
    m->size = size;
    m->cap = cap;
    c->msg_tail = (c->msg_tail + 1U) % WS_MAX_MSG_QUEUE;
    c->msg_count++;
}

static void ws_send_protocol_error_close(NET_WS_CONN* c, u16 code) {
    if (!c->close_sent) {
        u8 payload[2] = {(u8)((code >> 8) & 0xFFU), (u8)(code & 0xFFU)};
        (void)ws_conn_enqueue_frame(c, NET_WS_OP_CLOSE, true, payload, 2);
        c->close_sent = true;
    }
    c->close_code = code;
    c->last_error = (code == 1009) ? NET_WS_ERR_TOO_LARGE : NET_WS_ERR_PROTOCOL;
    c->phase = WS_PHASE_CLOSING;
}

static void ws_process_frames(NET_WS_CONN* c) {
    while (c->phase == WS_PHASE_OPEN || c->phase == WS_PHASE_CLOSING) {
        NET_WS_FRAME_HEADER hdr;
        NET_WS_RESULT dr = net_ws_decode_frame_header(c->rx_buf, c->rx_len, c->max_frame_bytes, &hdr);
        if (dr == NET_WS_EMPTY) return;
        if (dr == NET_WS_ERR_TOO_LARGE) {
            ws_send_protocol_error_close(c, 1009);
            return;
        }
        if (dr != NET_WS_OK) {
            ws_send_protocol_error_close(c, 1002);
            return;
        }

        // RFC 6455 masking rule: server MUST receive masked; client MUST receive unmasked.
        if (c->is_server && !hdr.masked) {
            ws_send_protocol_error_close(c, 1002);
            return;
        }
        if (!c->is_server && hdr.masked) {
            ws_send_protocol_error_close(c, 1002);
            return;
        }

        u64 total_frame_bytes = (u64)hdr.header_size + hdr.payload_length;
        if ((u64)c->rx_len < total_frame_bytes) return;

        u8* payload = c->rx_buf + hdr.header_size;
        u32 plen = (u32)hdr.payload_length;
        if (hdr.masked && plen > 0) {
            net_ws_apply_mask(payload, plen, hdr.mask_key);
        }

        switch (hdr.opcode) {
            case NET_WS_OP_PING:
                if (c->phase == WS_PHASE_OPEN) {
                    (void)ws_conn_enqueue_frame(c, NET_WS_OP_PONG, true, payload, plen);
                }
                break;
            case NET_WS_OP_PONG:
                c->pong_ready = true;
                c->pong_len = plen <= 125U ? plen : 125U;
                if (c->pong_len > 0) memcpy(c->pong_payload, payload, c->pong_len);
                break;
            case NET_WS_OP_CLOSE: {
                u16 code = 1005;
                if (plen >= 2U) {
                    code = (u16)(((u16)payload[0] << 8) | (u16)payload[1]);
                }
                c->close_code = code;
                c->close_received = true;
                if (!c->close_sent) {
                    u8 reply[2] = {(u8)((code >> 8) & 0xFFU), (u8)(code & 0xFFU)};
                    (void)ws_conn_enqueue_frame(c, NET_WS_OP_CLOSE, true, plen >= 2U ? reply : 0, plen >= 2U ? 2U : 0U);
                    c->close_sent = true;
                }
                c->phase = WS_PHASE_CLOSING;
                break;
            }
            case NET_WS_OP_TEXT:
            case NET_WS_OP_BINARY:
                if (c->frag_active) {
                    ws_send_protocol_error_close(c, 1002);
                    return;
                }
                {
                    NET_WS_MSG_TYPE mtype = (hdr.opcode == NET_WS_OP_TEXT) ? NET_WS_MSG_TEXT : NET_WS_MSG_BINARY;
                    if (hdr.fin) {
                        if (plen > c->max_message_bytes) {
                            ws_send_protocol_error_close(c, 1009);
                            return;
                        }
                        ws_conn_push_msg(c, mtype, payload, plen);
                    } else {
                        c->frag_len = 0;
                        c->frag_type = mtype;
                        c->frag_active = true;
                        if (!ws_buf_append(&c->allocator, &c->frag_buf, &c->frag_len, &c->frag_cap, payload, plen, c->max_message_bytes)) {
                            ws_send_protocol_error_close(c, 1009);
                            return;
                        }
                    }
                }
                break;
            case NET_WS_OP_CONTINUATION:
                if (!c->frag_active) {
                    ws_send_protocol_error_close(c, 1002);
                    return;
                }
                if (!ws_buf_append(&c->allocator, &c->frag_buf, &c->frag_len, &c->frag_cap, payload, plen, c->max_message_bytes)) {
                    ws_send_protocol_error_close(c, 1009);
                    return;
                }
                if (hdr.fin) {
                    ws_conn_push_msg(c, c->frag_type, c->frag_buf, c->frag_len);
                    c->frag_len = 0;
                    c->frag_active = false;
                }
                break;
            default:
                ws_send_protocol_error_close(c, 1002);
                return;
        }

        ws_buf_consume(c->rx_buf, &c->rx_len, (u32)total_frame_bytes);
    }
}

static void ws_dns_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    WS_DNS_TASK* t = (WS_DNS_TASK*)ctx;
    t->result = net_resolve_host(t->host, t->port, t->addrs, 8U, &t->addr_count);
}

static b8 find_header_value(const char* headers, u32 headers_len, const char* target_name, char* out_val, u32 out_cap) {
    const char* cur = headers;
    const char* end = headers + headers_len;
    const char* first_nl = memchr(cur, '\n', (size_t)(end - cur));
    if (!first_nl) return false;
    cur = first_nl + 1;
    while (cur < end) {
        const char* nl = memchr(cur, '\n', (size_t)(end - cur));
        if (!nl) break;
        u32 llen = (u32)(nl - cur);
        if (llen > 0 && cur[llen - 1U] == '\r') llen--;
        if (llen == 0) break;
        const char* colon = memchr(cur, ':', llen);
        if (colon) {
            u32 nlen = (u32)(colon - cur);
            char name[64];
            if (nlen < sizeof(name)) {
                memcpy(name, cur, nlen);
                name[nlen] = '\0';
                if (ws_ascii_ieq_z(name, target_name)) {
                    const char* vs = colon + 1;
                    const char* ve = cur + llen;
                    while (vs < ve && (*vs == ' ' || *vs == '\t')) ++vs;
                    while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t')) --ve;
                    u32 vlen = (u32)(ve - vs);
                    if (vlen >= out_cap) return false;
                    memcpy(out_val, vs, vlen);
                    out_val[vlen] = '\0';
                    return true;
                }
            }
        }
        cur = nl + 1;
    }
    return false;
}

static b8 ws_build_client_handshake(NET_WS_CONN* c) {
    u8 raw_key[16];
    if (!ynet_crypto_random_bytes(raw_key, sizeof(raw_key))) return false;
    char key_b64[32];
    if (!net_tls_base64_encode(raw_key, sizeof(raw_key), key_b64, sizeof(key_b64), 0)) return false;
    if (!net_ws_compute_accept_key(key_b64, c->expected_accept)) return false;

    u16 default_port = c->url.is_tls ? 443U : 80U;
    char host_hdr[NET_URL_HOST_MAX + 16];
    if (c->url.is_ipv6_literal) {
        if (c->url.port != default_port) snprintf(host_hdr, sizeof(host_hdr), "[%s]:%u", c->url.host, (u32)c->url.port);
        else snprintf(host_hdr, sizeof(host_hdr), "[%s]", c->url.host);
    } else {
        if (c->url.port != default_port) snprintf(host_hdr, sizeof(host_hdr), "%s:%u", c->url.host, (u32)c->url.port);
        else snprintf(host_hdr, sizeof(host_hdr), "%s", c->url.host);
    }

    char req[4096];
    int n;
    if (c->subprotocol[0] != '\0') {
        n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "Upgrade: websocket\r\n"
                     "Connection: Upgrade\r\n"
                     "Sec-WebSocket-Key: %s\r\n"
                     "Sec-WebSocket-Version: 13\r\n"
                     "Sec-WebSocket-Protocol: %s\r\n\r\n",
                     c->url.path, host_hdr, key_b64, c->subprotocol);
    } else {
        n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "Upgrade: websocket\r\n"
                     "Connection: Upgrade\r\n"
                     "Sec-WebSocket-Key: %s\r\n"
                     "Sec-WebSocket-Version: 13\r\n\r\n",
                     c->url.path, host_hdr, key_b64);
    }
    if (n <= 0 || (u32)n >= sizeof(req)) return false;
    return ws_conn_queue_tx(c, req, (u32)n);
}

static i32 find_http_header_end(const u8* buf, u32 len) {
    if (len < 4U) return -1;
    for (u32 i = 0; i + 3U < len; ++i) {
        if (buf[i] == '\r' && buf[i + 1U] == '\n' && buf[i + 2U] == '\r' && buf[i + 3U] == '\n') {
            return (i32)(i + 4U);
        }
    }
    return -1;
}

static NET_WS_CONN* ws_conn_alloc_base(const ALLOCATOR* allocator, u32 max_frame, u32 max_msg) {
    ALLOCATOR alloc = (allocator && allocator->vtable) ? *allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;
    NET_WS_CONN* c = (NET_WS_CONN*)allocator_allocate(&alloc, sizeof(NET_WS_CONN), 16, MEMORY_TAG_NET);
    if (!c) return 0;
    c->allocator = alloc;
    c->sock.handle = NET_SOCKET_INVALID_HANDLE;
    c->max_frame_bytes = max_frame > 0 ? max_frame : NET_WS_DEFAULT_MAX_FRAME_BYTES;
    c->max_message_bytes = max_msg > 0 ? max_msg : NET_WS_DEFAULT_MAX_MESSAGE_BYTES;
    return c;
}

b8 net_ws_is_available(void) { return true; }

NET_WS_CONN* net_ws_client_connect(const NET_WS_CLIENT_CONFIG* config) {
    if (!config || !config->url) return 0;
    NET_URL parsed;
    if (!net_http_parse_url(config->url, &parsed)) return 0;
    if (strcmp(parsed.scheme, "ws") != 0 && strcmp(parsed.scheme, "wss") != 0) return 0;

    NET_WS_CONN* c = ws_conn_alloc_base(&config->allocator, config->max_frame_bytes, config->max_message_bytes);
    if (!c) return 0;
    c->is_server = false;
    c->url = parsed;
    c->use_tls = parsed.is_tls;
    c->tls_verify_mode = config->tls_verify_mode;
    if (config->subprotocol) {
        snprintf(c->subprotocol, sizeof(c->subprotocol), "%s", config->subprotocol);
    }
    if (config->pinned_cert_sha256) {
        c->has_pin = true;
        memcpy(c->pinned_sha256, config->pinned_cert_sha256, 32);
    }
    if (config->ca_pem && (config->ca_pem_size > 0 || config->ca_pem[0] != '\0')) {
        u32 clen = config->ca_pem_size > 0 ? config->ca_pem_size : (u32)strlen(config->ca_pem);
        c->ca_pem = (char*)allocator_allocate(&c->allocator, clen + 1U, 1, MEMORY_TAG_NET);
        if (!c->ca_pem) { net_ws_conn_destroy(c); return 0; }
        memcpy(c->ca_pem, config->ca_pem, clen);
        c->ca_pem[clen] = '\0';
        c->ca_pem_size = clen + 1U;
    }
    if (config->ca_file_path && config->ca_file_path[0] != '\0') {
        u32 plen = (u32)strlen(config->ca_file_path) + 1U;
        c->ca_file_path = (char*)allocator_allocate(&c->allocator, plen, 1, MEMORY_TAG_NET);
        if (!c->ca_file_path) { net_ws_conn_destroy(c); return 0; }
        memcpy(c->ca_file_path, config->ca_file_path, plen);
        c->ca_file_path_cap = plen;
    }

    // Fast path for literal IP addresses (zero DNS or worker dispatch).
    NET_ADDRESS literal;
    if (net_address_parse(parsed.host, &literal)) {
        literal.port = parsed.port;
        c->addrs[0] = net_address_normalize(literal);
        c->addr_count = 1U;
        c->addr_index = 0;
        NET_SOCKET_RESULT cr = net_tcp_connect_begin(&c->addrs[0], &c->sock);
        if (cr == NET_SOCKET_OK) {
            c->phase = c->use_tls ? WS_PHASE_TLS_HANDSHAKE : WS_PHASE_HTTP_SEND;
        } else if (cr == NET_SOCKET_IN_PROGRESS) {
            c->phase = WS_PHASE_TCP_CONNECT;
        } else {
            ws_conn_fail(c, NET_WS_ERR_IO, 1006);
        }
    } else {
        c->dns = (WS_DNS_TASK*)allocator_allocate(&c->allocator, sizeof(WS_DNS_TASK), 8, MEMORY_TAG_NET);
        if (!c->dns) { net_ws_conn_destroy(c); return 0; }
        snprintf(c->dns->host, sizeof(c->dns->host), "%s", parsed.host);
        c->dns->port = parsed.port;
        job_counter_init(&c->dns->done_counter);
        c->phase = WS_PHASE_DNS;
        if (job_system_io_worker_count() > 0) {
            c->dns->dispatched = true;
            job_dispatch_io(ws_dns_job, c->dns, &c->dns->done_counter, 0);
        }
    }

    return c;
}

void net_ws_conn_destroy(NET_WS_CONN* conn) {
    if (!conn) return;
    ALLOCATOR alloc = conn->allocator;
    if (conn->dns) {
        if (conn->dns->dispatched) {
            job_counter_wait(&conn->dns->done_counter);
        }
        allocator_free(&alloc, conn->dns, sizeof(WS_DNS_TASK));
    }
    ws_conn_close_transport(conn);
    if (conn->ca_pem) allocator_free(&alloc, conn->ca_pem, conn->ca_pem_size);
    if (conn->ca_file_path) allocator_free(&alloc, conn->ca_file_path, conn->ca_file_path_cap);
    if (conn->rx_buf) allocator_free(&alloc, conn->rx_buf, conn->rx_cap);
    if (conn->tx_buf) allocator_free(&alloc, conn->tx_buf, conn->tx_cap);
    if (conn->frag_buf) allocator_free(&alloc, conn->frag_buf, conn->frag_cap);
    for (u32 i = 0; i < WS_MAX_MSG_QUEUE; ++i) {
        if (conn->msg_queue[i].data) {
            allocator_free(&alloc, conn->msg_queue[i].data, conn->msg_queue[i].cap);
        }
    }
    allocator_free(&alloc, conn, sizeof(NET_WS_CONN));
}

void net_ws_conn_poll(NET_WS_CONN* c) {
    if (!c || c->phase == WS_PHASE_CLOSED) return;

    if (c->phase == WS_PHASE_DNS) {
        if (c->dns->dispatched) {
            if (job_counter_value(&c->dns->done_counter) > 0) return;
        } else {
            ws_dns_job(c->dns, 0);
        }
        NET_SOCKET_RESULT rr = c->dns->result;
        u32 count = c->dns->addr_count;
        if (rr == NET_SOCKET_OK && count > 0) {
            memcpy(c->addrs, c->dns->addrs, count * sizeof(NET_ADDRESS));
            c->addr_count = count;
            c->addr_index = 0;
        }
        allocator_free(&c->allocator, c->dns, sizeof(WS_DNS_TASK));
        c->dns = 0;
        if (rr != NET_SOCKET_OK || count == 0) {
            ws_conn_fail(c, NET_WS_ERR_IO, 1006);
            return;
        }
        NET_SOCKET_RESULT cr = net_tcp_connect_begin(&c->addrs[0], &c->sock);
        if (cr == NET_SOCKET_OK) {
            c->phase = c->use_tls ? WS_PHASE_TLS_HANDSHAKE : WS_PHASE_HTTP_SEND;
        } else if (cr == NET_SOCKET_IN_PROGRESS) {
            c->phase = WS_PHASE_TCP_CONNECT;
        } else {
            ws_conn_fail(c, NET_WS_ERR_IO, 1006);
            return;
        }
    }

    if (c->phase == WS_PHASE_TCP_CONNECT) {
        NET_SOCKET_RESULT cr = net_tcp_connect_poll(&c->sock);
        if (cr == NET_SOCKET_IN_PROGRESS) return;
        if (cr != NET_SOCKET_OK) {
            net_tcp_close(&c->sock);
            c->addr_index++;
            if (c->addr_index < c->addr_count) {
                NET_SOCKET_RESULT nr = net_tcp_connect_begin(&c->addrs[c->addr_index], &c->sock);
                if (nr == NET_SOCKET_OK) {
                    c->phase = c->use_tls ? WS_PHASE_TLS_HANDSHAKE : WS_PHASE_HTTP_SEND;
                } else if (nr != NET_SOCKET_IN_PROGRESS) {
                    ws_conn_fail(c, NET_WS_ERR_IO, 1006);
                }
                return;
            }
            ws_conn_fail(c, NET_WS_ERR_IO, 1006);
            return;
        }
        c->phase = c->use_tls ? WS_PHASE_TLS_HANDSHAKE : WS_PHASE_HTTP_SEND;
    }

    if (c->phase == WS_PHASE_TLS_HANDSHAKE) {
        if (!c->tls && !c->is_server) {
            NET_TLS_CLIENT_CONFIG tcfg = {0};
            tcfg.server_name = c->url.host;
            tcfg.verify_mode = c->tls_verify_mode;
            tcfg.ca_pem = c->ca_pem;
            tcfg.ca_pem_size = c->ca_pem_size;
            tcfg.ca_file_path = c->ca_file_path;
            tcfg.pinned_cert_sha256 = c->has_pin ? c->pinned_sha256 : 0;
            tcfg.allocator = c->allocator;
            NET_TLS_RESULT terr = NET_TLS_OK;
            c->tls = net_tls_client_create(&c->sock, &tcfg, &terr);
            if (!c->tls) {
                ws_conn_fail(c, terr == NET_TLS_ERR_CERT_VERIFY ? NET_WS_ERR_CERT_VERIFY : NET_WS_ERR_TLS, 1015);
                return;
            }
        }
        NET_TLS_RESULT hr = net_tls_handshake_step(c->tls);
        if (hr == NET_TLS_WANT_READ || hr == NET_TLS_WANT_WRITE) return;
        if (hr != NET_TLS_OK) {
            ws_conn_fail(c, hr == NET_TLS_ERR_CERT_VERIFY ? NET_WS_ERR_CERT_VERIFY : NET_WS_ERR_TLS, 1015);
            return;
        }
        c->phase = c->is_server ? WS_PHASE_HTTP_RECV : WS_PHASE_HTTP_SEND;
    }

    if (c->phase == WS_PHASE_HTTP_SEND) {
        if (c->tx_len == 0 && !ws_build_client_handshake(c)) {
            ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1006);
            return;
        }
        ws_conn_flush_tx(c);
        if (c->phase != WS_PHASE_CLOSED && c->tx_len == 0) {
            c->phase = WS_PHASE_HTTP_RECV;
        }
    }

    if (c->phase == WS_PHASE_HTTP_RECV) {
        if (c->is_server && c->tx_len > 0) {
            ws_conn_flush_tx(c);
            if (c->phase == WS_PHASE_CLOSED) return;
            if (c->tx_len == 0) {
                c->phase = WS_PHASE_OPEN;
            } else {
                return;
            }
        } else {
            b8 eof = false;
            (void)ws_conn_read_raw(c, &eof);
            if (c->phase == WS_PHASE_CLOSED) return;
            i32 hdr_end = find_http_header_end(c->rx_buf, c->rx_len);
            if (hdr_end < 0) {
                if (eof || c->rx_len > WS_MAX_HTTP_HANDSHAKE_BYTES) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                }
                return;
            }

            char hdr_str[WS_MAX_HTTP_HANDSHAKE_BYTES + 1U];
            if ((u32)hdr_end > WS_MAX_HTTP_HANDSHAKE_BYTES) {
                ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                return;
            }
            memcpy(hdr_str, c->rx_buf, (u32)hdr_end);
            hdr_str[hdr_end] = '\0';

            if (!c->is_server) {
                if (strncmp(hdr_str, "HTTP/1.1 101", 12) != 0) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                    return;
                }
                char upgrade[64] = {0}, conn_hdr[128] = {0}, accept[64] = {0};
                if (!find_header_value(hdr_str, (u32)hdr_end, "upgrade", upgrade, sizeof(upgrade)) ||
                    !ws_ascii_ieq_z(upgrade, "websocket") ||
                    !find_header_value(hdr_str, (u32)hdr_end, "connection", conn_hdr, sizeof(conn_hdr)) ||
                    !ws_ascii_icontains(conn_hdr, "upgrade") ||
                    !find_header_value(hdr_str, (u32)hdr_end, "sec-websocket-accept", accept, sizeof(accept)) ||
                    strcmp(accept, c->expected_accept) != 0) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                    return;
                }
                ws_buf_consume(c->rx_buf, &c->rx_len, (u32)hdr_end);
                c->phase = WS_PHASE_OPEN;
            } else {
                if (strncmp(hdr_str, "GET ", 4) != 0) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                    return;
                }
                char upgrade[64] = {0}, conn_hdr[128] = {0}, version[16] = {0}, client_key[128] = {0}, proto[64] = {0};
                if (!find_header_value(hdr_str, (u32)hdr_end, "upgrade", upgrade, sizeof(upgrade)) ||
                    !ws_ascii_ieq_z(upgrade, "websocket") ||
                    !find_header_value(hdr_str, (u32)hdr_end, "connection", conn_hdr, sizeof(conn_hdr)) ||
                    !ws_ascii_icontains(conn_hdr, "upgrade") ||
                    !find_header_value(hdr_str, (u32)hdr_end, "sec-websocket-version", version, sizeof(version)) ||
                    strcmp(version, "13") != 0 ||
                    !find_header_value(hdr_str, (u32)hdr_end, "sec-websocket-key", client_key, sizeof(client_key))) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                    return;
                }
                char accept[32];
                if (!net_ws_compute_accept_key(client_key, accept)) {
                    ws_conn_fail(c, NET_WS_ERR_PROTOCOL, 1002);
                    return;
                }
                b8 has_proto = find_header_value(hdr_str, (u32)hdr_end, "sec-websocket-protocol", proto, sizeof(proto));
                char resp[512];
                int n;
                if (has_proto) {
                    // Echo first requested subprotocol token if present.
                    char* comma = strchr(proto, ',');
                    if (comma) *comma = '\0';
                    n = snprintf(resp, sizeof(resp),
                                 "HTTP/1.1 101 Switching Protocols\r\n"
                                 "Upgrade: websocket\r\n"
                                 "Connection: Upgrade\r\n"
                                 "Sec-WebSocket-Accept: %s\r\n"
                                 "Sec-WebSocket-Protocol: %s\r\n\r\n",
                                 accept, proto);
                } else {
                    n = snprintf(resp, sizeof(resp),
                                 "HTTP/1.1 101 Switching Protocols\r\n"
                                 "Upgrade: websocket\r\n"
                                 "Connection: Upgrade\r\n"
                                 "Sec-WebSocket-Accept: %s\r\n\r\n",
                                 accept);
                }
                ws_buf_consume(c->rx_buf, &c->rx_len, (u32)hdr_end);
                if (n <= 0 || (u32)n >= sizeof(resp) || !ws_conn_queue_tx(c, resp, (u32)n)) {
                    ws_conn_fail(c, NET_WS_ERR_NO_MEMORY, 1006);
                    return;
                }
                ws_conn_flush_tx(c);
                if (c->phase != WS_PHASE_CLOSED && c->tx_len == 0) {
                    c->phase = WS_PHASE_OPEN;
                }
            }
        }
    }

    if (c->phase == WS_PHASE_OPEN || c->phase == WS_PHASE_CLOSING) {
        ws_conn_flush_tx(c);
        if (c->phase == WS_PHASE_CLOSED) return;
        b8 eof = false;
        (void)ws_conn_read_raw(c, &eof);
        if (c->phase == WS_PHASE_CLOSED) return;
        ws_process_frames(c);
        if (c->phase == WS_PHASE_CLOSING && c->tx_len == 0 && (c->close_received || eof)) {
            if (c->tls) (void)net_tls_close_notify(c->tls);
            ws_conn_close_transport(c);
            c->phase = WS_PHASE_CLOSED;
        } else if (eof && c->phase == WS_PHASE_OPEN) {
            if (c->close_code == 0) c->close_code = 1006;
            ws_conn_close_transport(c);
            c->phase = WS_PHASE_CLOSED;
        }
    }
}

NET_WS_STATE net_ws_conn_state(const NET_WS_CONN* c) {
    if (!c) return NET_WS_STATE_CLOSED;
    if (c->phase == WS_PHASE_OPEN) return NET_WS_STATE_OPEN;
    if (c->phase == WS_PHASE_CLOSING) return NET_WS_STATE_CLOSING;
    if (c->phase == WS_PHASE_CLOSED) return NET_WS_STATE_CLOSED;
    return NET_WS_STATE_CONNECTING;
}

u16 net_ws_conn_close_code(const NET_WS_CONN* c) { return c ? c->close_code : 0; }
NET_WS_RESULT net_ws_conn_last_error(const NET_WS_CONN* c) { return c ? c->last_error : NET_WS_ERR_INVALID; }

NET_WS_RESULT net_ws_conn_send(NET_WS_CONN* c, NET_WS_MSG_TYPE type, const void* data, u32 size) {
    if (!c || (size > 0 && !data)) return NET_WS_ERR_INVALID;
    if (c->phase != WS_PHASE_OPEN) return NET_WS_ERR_NOT_OPEN;
    u8 op = (type == NET_WS_MSG_TEXT) ? NET_WS_OP_TEXT : NET_WS_OP_BINARY;
    return ws_conn_enqueue_frame(c, op, true, data, size);
}

NET_WS_RESULT net_ws_conn_send_raw_frame(NET_WS_CONN* c, u8 opcode, b8 fin, const void* data, u32 size) {
    if (!c || (size > 0 && !data)) return NET_WS_ERR_INVALID;
    if (c->phase != WS_PHASE_OPEN) return NET_WS_ERR_NOT_OPEN;
    return ws_conn_enqueue_frame(c, opcode, fin, data, size);
}

NET_WS_RESULT net_ws_conn_send_ping(NET_WS_CONN* c, const void* payload, u32 size) {
    if (!c || size > 125U || (size > 0 && !payload)) return NET_WS_ERR_INVALID;
    if (c->phase != WS_PHASE_OPEN) return NET_WS_ERR_NOT_OPEN;
    return ws_conn_enqueue_frame(c, NET_WS_OP_PING, true, payload, size);
}

NET_WS_RESULT net_ws_conn_close(NET_WS_CONN* c, u16 code, const char* reason) {
    if (!c) return NET_WS_ERR_INVALID;
    if (c->phase == WS_PHASE_CLOSED) return NET_WS_CLOSED;
    if (!c->close_sent) {
        u8 payload[125];
        u32 plen = 2U;
        payload[0] = (u8)((code >> 8) & 0xFFU);
        payload[1] = (u8)(code & 0xFFU);
        if (reason) {
            u32 rlen = (u32)strlen(reason);
            if (rlen > 123U) rlen = 123U;
            memcpy(payload + 2, reason, rlen);
            plen += rlen;
        }
        (void)ws_conn_enqueue_frame(c, NET_WS_OP_CLOSE, true, payload, plen);
        c->close_sent = true;
        c->close_code = code;
    }
    c->phase = WS_PHASE_CLOSING;
    return NET_WS_OK;
}

NET_WS_RESULT net_ws_conn_recv(NET_WS_CONN* c, void* out_data, u32 capacity, u32* out_size, NET_WS_MSG_TYPE* out_type) {
    if (out_size) *out_size = 0;
    if (out_type) *out_type = NET_WS_MSG_NONE;
    if (!c || !out_data || capacity == 0) return NET_WS_ERR_INVALID;
    if (c->msg_count == 0) return NET_WS_EMPTY;

    WS_QUEUED_MSG* m = &c->msg_queue[c->msg_head];
    if (m->size > capacity) {
        if (out_size) *out_size = m->size;
        return NET_WS_ERR_TOO_LARGE;
    }
    if (m->size > 0 && m->data) memcpy(out_data, m->data, m->size);
    if (out_size) *out_size = m->size;
    if (out_type) *out_type = m->type;
    allocator_free(&c->allocator, m->data, m->cap);
    m->data = 0;
    m->size = 0;
    m->cap = 0;
    c->msg_head = (c->msg_head + 1U) % WS_MAX_MSG_QUEUE;
    c->msg_count--;
    return NET_WS_OK;
}

b8 net_ws_conn_take_pong(NET_WS_CONN* c, u8* out_payload, u32 capacity, u32* out_size) {
    if (out_size) *out_size = 0;
    if (!c || !c->pong_ready) return false;
    u32 n = c->pong_len;
    if (out_payload && capacity > 0 && n > 0) {
        u32 copy = n < capacity ? n : capacity;
        memcpy(out_payload, c->pong_payload, copy);
    }
    if (out_size) *out_size = n;
    c->pong_ready = false;
    c->pong_len = 0;
    return true;
}

// ---------------------------------------------------------------------------
// Native WebSocket server listener
// ---------------------------------------------------------------------------

struct NET_WS_SERVER {
    ALLOCATOR allocator;
    NET_TCP_SOCKET listener;
    b8 use_tls;
    char* cert_pem;
    u32 cert_pem_size;
    char* key_pem;
    u32 key_pem_size;
    u32 max_pending;
    u32 max_frame_bytes;
    u32 max_message_bytes;
    NET_WS_CONN** pending;
    NET_WS_CONN** ready;
    u32 ready_head;
    u32 ready_tail;
    u32 ready_count;
};

NET_WS_SERVER* net_ws_server_create(const NET_WS_SERVER_CONFIG* config) {
    if (!config) return 0;
    if (config->use_tls && (!config->cert_pem || !config->key_pem)) return 0;

    ALLOCATOR alloc = config->allocator.vtable ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_WS_SERVER* srv = (NET_WS_SERVER*)allocator_allocate(&alloc, sizeof(NET_WS_SERVER), 16, MEMORY_TAG_NET);
    if (!srv) return 0;
    srv->allocator = alloc;
    srv->listener.handle = NET_SOCKET_INVALID_HANDLE;
    srv->use_tls = config->use_tls;
    srv->max_pending = config->max_pending_handshakes > 0 ? config->max_pending_handshakes : NET_WS_DEFAULT_MAX_PENDING_HANDSHAKES;
    srv->max_frame_bytes = config->max_frame_bytes > 0 ? config->max_frame_bytes : NET_WS_DEFAULT_MAX_FRAME_BYTES;
    srv->max_message_bytes = config->max_message_bytes > 0 ? config->max_message_bytes : NET_WS_DEFAULT_MAX_MESSAGE_BYTES;

    if (config->use_tls) {
        u32 clen = config->cert_pem_size > 0 ? config->cert_pem_size : (u32)strlen(config->cert_pem);
        u32 klen = config->key_pem_size > 0 ? config->key_pem_size : (u32)strlen(config->key_pem);
        srv->cert_pem = (char*)allocator_allocate(&alloc, clen + 1U, 1, MEMORY_TAG_NET);
        srv->key_pem = (char*)allocator_allocate(&alloc, klen + 1U, 1, MEMORY_TAG_NET);
        if (!srv->cert_pem || !srv->key_pem) { net_ws_server_destroy(srv); return 0; }
        memcpy(srv->cert_pem, config->cert_pem, clen);
        srv->cert_pem[clen] = '\0';
        srv->cert_pem_size = clen + 1U;
        memcpy(srv->key_pem, config->key_pem, klen);
        srv->key_pem[klen] = '\0';
        srv->key_pem_size = klen + 1U;
    }

    srv->pending = (NET_WS_CONN**)allocator_allocate(&alloc, (u64)srv->max_pending * sizeof(NET_WS_CONN*), 8, MEMORY_TAG_NET);
    srv->ready = (NET_WS_CONN**)allocator_allocate(&alloc, (u64)srv->max_pending * sizeof(NET_WS_CONN*), 8, MEMORY_TAG_NET);
    if (!srv->pending || !srv->ready) {
        net_ws_server_destroy(srv);
        return 0;
    }

    NET_SOCKET_RESULT lr = net_tcp_listen(&config->bind_address, config->backlog ? config->backlog : 16U, config->reuse_address, &srv->listener);
    if (lr != NET_SOCKET_OK) {
        net_ws_server_destroy(srv);
        return 0;
    }
    return srv;
}

void net_ws_server_destroy(NET_WS_SERVER* srv) {
    if (!srv) return;
    ALLOCATOR alloc = srv->allocator;
    if (net_tcp_is_open(&srv->listener)) net_tcp_close(&srv->listener);
    if (srv->pending) {
        for (u32 i = 0; i < srv->max_pending; ++i) {
            if (srv->pending[i]) net_ws_conn_destroy(srv->pending[i]);
        }
        allocator_free(&alloc, srv->pending, (u64)srv->max_pending * sizeof(NET_WS_CONN*));
    }
    if (srv->ready) {
        for (u32 i = 0; i < srv->max_pending; ++i) {
            if (srv->ready[i]) net_ws_conn_destroy(srv->ready[i]);
        }
        allocator_free(&alloc, srv->ready, (u64)srv->max_pending * sizeof(NET_WS_CONN*));
    }
    if (srv->cert_pem) allocator_free(&alloc, srv->cert_pem, srv->cert_pem_size);
    if (srv->key_pem) {
        ynet_crypto_wipe(srv->key_pem, srv->key_pem_size);
        allocator_free(&alloc, srv->key_pem, srv->key_pem_size);
    }
    allocator_free(&alloc, srv, sizeof(NET_WS_SERVER));
}

NET_ADDRESS net_ws_server_local_address(const NET_WS_SERVER* srv) {
    return srv ? net_tcp_local_address(&srv->listener) : (NET_ADDRESS){0};
}

void net_ws_server_poll(NET_WS_SERVER* srv) {
    if (!srv || !net_tcp_is_open(&srv->listener)) return;

    // 1. Accept any waiting TCP connections into free pending slots.
    for (;;) {
        u32 free_slot = UINT32_MAX;
        for (u32 i = 0; i < srv->max_pending; ++i) {
            if (!srv->pending[i]) { free_slot = i; break; }
        }
        if (free_slot == UINT32_MAX) break;

        NET_TCP_SOCKET client_sock;
        NET_SOCKET_RESULT ar = net_tcp_accept(&srv->listener, &client_sock);
        if (ar != NET_SOCKET_OK) break;

        NET_WS_CONN* c = ws_conn_alloc_base(&srv->allocator, srv->max_frame_bytes, srv->max_message_bytes);
        if (!c) {
            net_tcp_close(&client_sock);
            break;
        }
        c->is_server = true;
        c->sock = client_sock;
        c->use_tls = srv->use_tls;
        if (srv->use_tls) {
            NET_TLS_SERVER_CONFIG tcfg = {0};
            tcfg.cert_pem = srv->cert_pem;
            tcfg.cert_pem_size = srv->cert_pem_size;
            tcfg.key_pem = srv->key_pem;
            tcfg.key_pem_size = srv->key_pem_size;
            tcfg.allocator = srv->allocator;
            NET_TLS_RESULT terr = NET_TLS_OK;
            c->tls = net_tls_server_create(&c->sock, &tcfg, &terr);
            if (!c->tls) {
                net_ws_conn_destroy(c);
                continue;
            }
            c->phase = WS_PHASE_TLS_HANDSHAKE;
        } else {
            c->phase = WS_PHASE_HTTP_RECV;
        }
        srv->pending[free_slot] = c;
    }

    // 2. Drive pending TLS / HTTP Upgrade handshakes.
    for (u32 i = 0; i < srv->max_pending; ++i) {
        NET_WS_CONN* c = srv->pending[i];
        if (!c) continue;
        net_ws_conn_poll(c);
        NET_WS_STATE st = net_ws_conn_state(c);
        if (st == NET_WS_STATE_OPEN) {
            if (srv->ready_count < srv->max_pending) {
                srv->ready[srv->ready_tail] = c;
                srv->ready_tail = (srv->ready_tail + 1U) % srv->max_pending;
                srv->ready_count++;
                srv->pending[i] = 0;
            }
        } else if (st == NET_WS_STATE_CLOSED) {
            net_ws_conn_destroy(c);
            srv->pending[i] = 0;
        }
    }
}

NET_WS_CONN* net_ws_server_accept(NET_WS_SERVER* srv) {
    if (!srv || srv->ready_count == 0) return 0;
    NET_WS_CONN* c = srv->ready[srv->ready_head];
    srv->ready[srv->ready_head] = 0;
    srv->ready_head = (srv->ready_head + 1U) % srv->max_pending;
    srv->ready_count--;
    return c;
}

#endif  // Native backend
#endif  // !YNET_DISABLED
