#include "net/net_webrtc_signal.h"

#ifdef YNET_DISABLED

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_encode(const NET_WEBRTC_SIGNAL_MSG* msg, char* out_buf, u32 out_capacity, u32* out_len) {
    (void)msg;
    if (out_buf && out_capacity > 0) out_buf[0] = '\0';
    if (out_len) *out_len = 0;
    return NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_decode(const char* wire, u32 wire_len, NET_WEBRTC_SIGNAL_MSG* out_msg, char* out_payload_buf, u32 out_payload_cap) {
    (void)wire;
    (void)wire_len;
    if (out_msg) *out_msg = (NET_WEBRTC_SIGNAL_MSG){0};
    if (out_payload_buf && out_payload_cap > 0) out_payload_buf[0] = '\0';
    return NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED;
}

NET_WEBRTC_SIGNAL_CLIENT* net_webrtc_signal_client_create(const NET_WEBRTC_SIGNAL_CLIENT_CONFIG* config) {
    (void)config;
    return 0;
}

void net_webrtc_signal_client_destroy(NET_WEBRTC_SIGNAL_CLIENT* client) { (void)client; }
void net_webrtc_signal_client_poll(NET_WEBRTC_SIGNAL_CLIENT* client) { (void)client; }
NET_WS_STATE net_webrtc_signal_client_state(const NET_WEBRTC_SIGNAL_CLIENT* client) { (void)client; return NET_WS_STATE_CLOSED; }

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send(NET_WEBRTC_SIGNAL_CLIENT* client, const NET_WEBRTC_SIGNAL_MSG* msg) {
    (void)client;
    (void)msg;
    return NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send_event(NET_WEBRTC_SIGNAL_CLIENT* client, const char* to_peer_id, const NET_WEBRTC_SIGNAL_EVENT* event, const char* payload) {
    (void)client;
    (void)to_peer_id;
    (void)event;
    (void)payload;
    return NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_recv(NET_WEBRTC_SIGNAL_CLIENT* client, NET_WEBRTC_SIGNAL_MSG* out_msg, char* out_payload_buf, u32 out_payload_cap) {
    (void)client;
    if (out_msg) *out_msg = (NET_WEBRTC_SIGNAL_MSG){0};
    if (out_payload_buf && out_payload_cap > 0) out_payload_buf[0] = '\0';
    return NET_WEBRTC_SIGNAL_ERR_UNSUPPORTED;
}

NET_WEBRTC_SIGNAL_RELAY* net_webrtc_signal_relay_create(const NET_WEBRTC_SIGNAL_RELAY_CONFIG* config) { (void)config; return 0; }
void net_webrtc_signal_relay_destroy(NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; }
void net_webrtc_signal_relay_poll(NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; }
NET_ADDRESS net_webrtc_signal_relay_local_address(const NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; return (NET_ADDRESS){0}; }
u32 net_webrtc_signal_relay_client_count(const NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; return 0; }

#else  // !YNET_DISABLED

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Validation & RFC 8259 JSON helpers
// ---------------------------------------------------------------------------

static b8 sig_is_valid_id(const char* s, b8 allow_empty) {
    if (!s) return allow_empty;
    u32 len = (u32)strlen(s);
    if (len == 0) return allow_empty;
    if (len >= NET_WEBRTC_SIGNAL_MAX_ID_LEN) return false;
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

static const char* sig_type_to_str(NET_WEBRTC_SIGNAL_MSG_TYPE type) {
    switch (type) {
        case NET_WEBRTC_SIGNAL_MSG_JOIN:   return "join";
        case NET_WEBRTC_SIGNAL_MSG_LEAVE:  return "leave";
        case NET_WEBRTC_SIGNAL_MSG_OFFER:  return "offer";
        case NET_WEBRTC_SIGNAL_MSG_ANSWER: return "answer";
        case NET_WEBRTC_SIGNAL_MSG_ICE:    return "ice";
        default: return 0;
    }
}

static NET_WEBRTC_SIGNAL_MSG_TYPE sig_str_to_type(const char* s) {
    if (strcmp(s, "join") == 0) return NET_WEBRTC_SIGNAL_MSG_JOIN;
    if (strcmp(s, "leave") == 0) return NET_WEBRTC_SIGNAL_MSG_LEAVE;
    if (strcmp(s, "offer") == 0) return NET_WEBRTC_SIGNAL_MSG_OFFER;
    if (strcmp(s, "answer") == 0) return NET_WEBRTC_SIGNAL_MSG_ANSWER;
    if (strcmp(s, "ice") == 0) return NET_WEBRTC_SIGNAL_MSG_ICE;
    return NET_WEBRTC_SIGNAL_MSG_NONE;
}

typedef struct JSON_WRITER {
    char* buf;
    u32 cap;
    u32 pos;
    b8 overflow;
} JSON_WRITER;

static void jw_put_char(JSON_WRITER* w, char c) {
    if (w->pos + 1U >= w->cap) {
        w->overflow = true;
        return;
    }
    w->buf[w->pos++] = c;
}

static void jw_put_raw(JSON_WRITER* w, const char* s) {
    while (*s) jw_put_char(w, *s++);
}

static void jw_put_string(JSON_WRITER* w, const char* s, u32 len) {
    static const char hex[] = "0123456789abcdef";
    jw_put_char(w, '"');
    for (u32 i = 0; i < len && !w->overflow; ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  jw_put_raw(w, "\\\""); break;
            case '\\': jw_put_raw(w, "\\\\"); break;
            case '\b': jw_put_raw(w, "\\b"); break;
            case '\f': jw_put_raw(w, "\\f"); break;
            case '\n': jw_put_raw(w, "\\n"); break;
            case '\r': jw_put_raw(w, "\\r"); break;
            case '\t': jw_put_raw(w, "\\t"); break;
            default:
                if (c < 0x20U) {
                    char esc[7] = {'\\', 'u', '0', '0', hex[(c >> 4) & 0xFU], hex[c & 0xFU], '\0'};
                    jw_put_raw(w, esc);
                } else {
                    jw_put_char(w, (char)c);
                }
                break;
        }
    }
    jw_put_char(w, '"');
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_encode(
    const NET_WEBRTC_SIGNAL_MSG* msg,
    char* out_buf,
    u32 out_capacity,
    u32* out_len) {
    if (out_len) *out_len = 0;
    if (out_buf && out_capacity > 0) out_buf[0] = '\0';
    if (!msg || !out_buf || out_capacity < 2U) return NET_WEBRTC_SIGNAL_ERR_INVALID;

    const char* type_str = sig_type_to_str(msg->type);
    if (!type_str) return NET_WEBRTC_SIGNAL_ERR_INVALID;
    if (!sig_is_valid_id(msg->room, false) || !sig_is_valid_id(msg->from, false) || !sig_is_valid_id(msg->to, true)) {
        return NET_WEBRTC_SIGNAL_ERR_INVALID;
    }

    u32 plen = msg->payload ? msg->payload_len : 0;
    if (msg->payload && plen == 0) {
        plen = (u32)strlen(msg->payload);
    }
    if (plen > NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;

    if ((msg->type == NET_WEBRTC_SIGNAL_MSG_OFFER ||
         msg->type == NET_WEBRTC_SIGNAL_MSG_ANSWER ||
         msg->type == NET_WEBRTC_SIGNAL_MSG_ICE) &&
        (!msg->payload || plen == 0)) {
        return NET_WEBRTC_SIGNAL_ERR_INVALID;
    }

    JSON_WRITER w = { .buf = out_buf, .cap = out_capacity, .pos = 0, .overflow = false };
    jw_put_raw(&w, "{\"type\":");
    jw_put_string(&w, type_str, (u32)strlen(type_str));
    jw_put_raw(&w, ",\"room\":");
    jw_put_string(&w, msg->room, (u32)strlen(msg->room));
    jw_put_raw(&w, ",\"from\":");
    jw_put_string(&w, msg->from, (u32)strlen(msg->from));
    if (msg->to[0] != '\0') {
        jw_put_raw(&w, ",\"to\":");
        jw_put_string(&w, msg->to, (u32)strlen(msg->to));
    }
    if (msg->type == NET_WEBRTC_SIGNAL_MSG_OFFER || msg->type == NET_WEBRTC_SIGNAL_MSG_ANSWER) {
        jw_put_raw(&w, ",\"sdp\":");
        jw_put_string(&w, msg->payload, plen);
    } else if (msg->type == NET_WEBRTC_SIGNAL_MSG_ICE) {
        jw_put_raw(&w, ",\"candidate\":");
        jw_put_string(&w, msg->payload, plen);
        if (msg->mid[0] != '\0') {
            jw_put_raw(&w, ",\"mid\":");
            jw_put_string(&w, msg->mid, (u32)strlen(msg->mid));
        }
    }
    jw_put_char(&w, '}');

    if (w.overflow || w.pos > NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES) {
        out_buf[0] = '\0';
        return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;
    }
    out_buf[w.pos] = '\0';
    if (out_len) *out_len = w.pos;
    return NET_WEBRTC_SIGNAL_OK;
}

typedef struct JSON_READER {
    const char* s;
    u32 len;
    u32 pos;
} JSON_READER;

static void jr_skip_ws(JSON_READER* r) {
    while (r->pos < r->len) {
        char c = r->s[r->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') r->pos++;
        else break;
    }
}

static i32 jr_hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static NET_WEBRTC_SIGNAL_RESULT jr_parse_string(JSON_READER* r, char* dst, u32 cap, u32* out_len) {
    jr_skip_ws(r);
    if (r->pos >= r->len || r->s[r->pos] != '"') return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    r->pos++;

    u32 written = 0;
    while (r->pos < r->len) {
        unsigned char c = (unsigned char)r->s[r->pos++];
        if (c == '"') {
            if (dst && cap > 0) dst[written] = '\0';
            if (out_len) *out_len = written;
            return NET_WEBRTC_SIGNAL_OK;
        }
        if (c < 0x20U) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        if (c == '\\') {
            if (r->pos >= r->len) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            char esc = r->s[r->pos++];
            char out_c = 0;
            switch (esc) {
                case '"':  out_c = '"'; break;
                case '\\': out_c = '\\'; break;
                case '/':  out_c = '/'; break;
                case 'b':  out_c = '\b'; break;
                case 'f':  out_c = '\f'; break;
                case 'n':  out_c = '\n'; break;
                case 'r':  out_c = '\r'; break;
                case 't':  out_c = '\t'; break;
                case 'u': {
                    if (r->pos + 4U > r->len) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
                    i32 h0 = jr_hex_val(r->s[r->pos + 0]);
                    i32 h1 = jr_hex_val(r->s[r->pos + 1]);
                    i32 h2 = jr_hex_val(r->s[r->pos + 2]);
                    i32 h3 = jr_hex_val(r->s[r->pos + 3]);
                    if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
                    u32 cp = (u32)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                    r->pos += 4U;
                    if (cp > 0x7FU || cp == 0U) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
                    out_c = (char)cp;
                    break;
                }
                default:
                    return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            }
            if (dst) {
                if (written + 1U >= cap) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;
                dst[written] = out_c;
            }
            written++;
        } else {
            if (dst) {
                if (written + 1U >= cap) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;
                dst[written] = (char)c;
            }
            written++;
        }
    }
    return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_decode(
    const char* wire,
    u32 wire_len,
    NET_WEBRTC_SIGNAL_MSG* out_msg,
    char* out_payload_buf,
    u32 out_payload_cap) {
    if (out_msg) *out_msg = (NET_WEBRTC_SIGNAL_MSG){0};
    if (out_payload_buf && out_payload_cap > 0) out_payload_buf[0] = '\0';
    if (!wire || !out_msg || wire_len == 0) return NET_WEBRTC_SIGNAL_ERR_INVALID;
    if (wire_len > NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;

    JSON_READER r = { .s = wire, .len = wire_len, .pos = 0 };
    jr_skip_ws(&r);
    if (r.pos >= r.len || r.s[r.pos] != '{') return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    r.pos++;

    b8 has_type = false, has_room = false, has_from = false, has_sdp = false, has_cand = false;
    u32 sdp_len = 0, cand_len = 0;
    char type_buf[16] = {0};

    jr_skip_ws(&r);
    if (r.pos < r.len && r.s[r.pos] == '}') return NET_WEBRTC_SIGNAL_ERR_MALFORMED;

    while (r.pos < r.len) {
        char key[32] = {0};
        u32 key_len = 0;
        NET_WEBRTC_SIGNAL_RESULT kr = jr_parse_string(&r, key, sizeof(key), &key_len);
        if (kr != NET_WEBRTC_SIGNAL_OK) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;

        jr_skip_ws(&r);
        if (r.pos >= r.len || r.s[r.pos] != ':') return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        r.pos++;

        if (strcmp(key, "type") == 0) {
            if (has_type) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, type_buf, sizeof(type_buf), 0);
            if (vr != NET_WEBRTC_SIGNAL_OK) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            has_type = true;
        } else if (strcmp(key, "room") == 0) {
            if (has_room) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_msg->room, sizeof(out_msg->room), 0);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr == NET_WEBRTC_SIGNAL_ERR_TOO_LARGE ? NET_WEBRTC_SIGNAL_ERR_MALFORMED : vr;
            has_room = true;
        } else if (strcmp(key, "from") == 0) {
            if (has_from) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_msg->from, sizeof(out_msg->from), 0);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr == NET_WEBRTC_SIGNAL_ERR_TOO_LARGE ? NET_WEBRTC_SIGNAL_ERR_MALFORMED : vr;
            has_from = true;
        } else if (strcmp(key, "to") == 0) {
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_msg->to, sizeof(out_msg->to), 0);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr == NET_WEBRTC_SIGNAL_ERR_TOO_LARGE ? NET_WEBRTC_SIGNAL_ERR_MALFORMED : vr;
        } else if (strcmp(key, "mid") == 0) {
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_msg->mid, sizeof(out_msg->mid), 0);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr == NET_WEBRTC_SIGNAL_ERR_TOO_LARGE ? NET_WEBRTC_SIGNAL_ERR_MALFORMED : vr;
        } else if (strcmp(key, "sdp") == 0) {
            if (has_sdp || has_cand) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_payload_buf, out_payload_cap, &sdp_len);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr;
            if (sdp_len > NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;
            has_sdp = true;
        } else if (strcmp(key, "candidate") == 0) {
            if (has_sdp || has_cand) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
            NET_WEBRTC_SIGNAL_RESULT vr = jr_parse_string(&r, out_payload_buf, out_payload_cap, &cand_len);
            if (vr != NET_WEBRTC_SIGNAL_OK) return vr;
            if (cand_len > NET_WEBRTC_MAX_CANDIDATE_BYTES) return NET_WEBRTC_SIGNAL_ERR_TOO_LARGE;
            has_cand = true;
        } else {
            // Unknown string fields are rejected to keep signaling strictly typed.
            return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        }

        jr_skip_ws(&r);
        if (r.pos >= r.len) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        if (r.s[r.pos] == ',') {
            r.pos++;
            continue;
        }
        if (r.s[r.pos] == '}') {
            r.pos++;
            break;
        }
        return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    }

    jr_skip_ws(&r);
    if (r.pos != r.len) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;

    if (!has_type || !has_room || !has_from) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    out_msg->type = sig_str_to_type(type_buf);
    if (out_msg->type == NET_WEBRTC_SIGNAL_MSG_NONE) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    if (!sig_is_valid_id(out_msg->room, false) || !sig_is_valid_id(out_msg->from, false) || !sig_is_valid_id(out_msg->to, true)) {
        return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
    }

    if (out_msg->type == NET_WEBRTC_SIGNAL_MSG_OFFER || out_msg->type == NET_WEBRTC_SIGNAL_MSG_ANSWER) {
        if (!has_sdp || sdp_len == 0) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        out_msg->payload = out_payload_buf;
        out_msg->payload_len = sdp_len;
    } else if (out_msg->type == NET_WEBRTC_SIGNAL_MSG_ICE) {
        if (!has_cand || cand_len == 0) return NET_WEBRTC_SIGNAL_ERR_MALFORMED;
        out_msg->payload = out_payload_buf;
        out_msg->payload_len = cand_len;
    }
    return NET_WEBRTC_SIGNAL_OK;
}

// ---------------------------------------------------------------------------
// Signaling Client over net_ws
// ---------------------------------------------------------------------------

struct NET_WEBRTC_SIGNAL_CLIENT {
    ALLOCATOR allocator;
    NET_WS_CONN* ws;
    char room[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    char local_id[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    b8 join_sent;
    char* wire_buf;
};

NET_WEBRTC_SIGNAL_CLIENT* net_webrtc_signal_client_create(const NET_WEBRTC_SIGNAL_CLIENT_CONFIG* config) {
    if (!config || !config->url || !config->room || !config->local_id) return 0;
    if (!sig_is_valid_id(config->room, false) || !sig_is_valid_id(config->local_id, false)) return 0;

    ALLOCATOR alloc = config->allocator.vtable ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_WEBRTC_SIGNAL_CLIENT* c = (NET_WEBRTC_SIGNAL_CLIENT*)allocator_allocate(&alloc, sizeof(NET_WEBRTC_SIGNAL_CLIENT), 16, MEMORY_TAG_NET);
    if (!c) return 0;
    memset(c, 0, sizeof(*c));
    c->allocator = alloc;
    strncpy(c->room, config->room, NET_WEBRTC_SIGNAL_MAX_ID_LEN - 1U);
    strncpy(c->local_id, config->local_id, NET_WEBRTC_SIGNAL_MAX_ID_LEN - 1U);

    c->wire_buf = (char*)allocator_allocate(&alloc, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, 1, MEMORY_TAG_NET);
    if (!c->wire_buf) {
        allocator_free(&alloc, c, sizeof(NET_WEBRTC_SIGNAL_CLIENT));
        return 0;
    }

    NET_WS_CLIENT_CONFIG wcfg = {0};
    wcfg.url = config->url;
    wcfg.max_frame_bytes = NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES;
    wcfg.max_message_bytes = NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES;
    wcfg.tls_verify_mode = config->tls_verify_mode;
    wcfg.ca_pem = config->ca_pem;
    wcfg.ca_pem_size = config->ca_pem_size;
    wcfg.ca_file_path = config->ca_file_path;
    wcfg.pinned_cert_sha256 = config->pinned_cert_sha256;
    wcfg.allocator = alloc;
    c->ws = net_ws_client_connect(&wcfg);
    if (!c->ws) {
        allocator_free(&alloc, c->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U);
        allocator_free(&alloc, c, sizeof(NET_WEBRTC_SIGNAL_CLIENT));
        return 0;
    }
    return c;
}

void net_webrtc_signal_client_destroy(NET_WEBRTC_SIGNAL_CLIENT* client) {
    if (!client) return;
    if (client->ws) {
        if (net_ws_conn_state(client->ws) == NET_WS_STATE_OPEN && client->join_sent) {
            NET_WEBRTC_SIGNAL_MSG leave = {0};
            leave.type = NET_WEBRTC_SIGNAL_MSG_LEAVE;
            strncpy(leave.room, client->room, sizeof(leave.room) - 1U);
            strncpy(leave.from, client->local_id, sizeof(leave.from) - 1U);
            (void)net_webrtc_signal_client_send(client, &leave);
            (void)net_ws_conn_close(client->ws, 1000, "leave");
            net_ws_conn_poll(client->ws);
        }
        net_ws_conn_destroy(client->ws);
    }
    ALLOCATOR alloc = client->allocator;
    if (client->wire_buf) allocator_free(&alloc, client->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U);
    allocator_free(&alloc, client, sizeof(NET_WEBRTC_SIGNAL_CLIENT));
}

void net_webrtc_signal_client_poll(NET_WEBRTC_SIGNAL_CLIENT* client) {
    if (!client || !client->ws) return;
    net_ws_conn_poll(client->ws);
    if (!client->join_sent && net_ws_conn_state(client->ws) == NET_WS_STATE_OPEN) {
        NET_WEBRTC_SIGNAL_MSG join = {0};
        join.type = NET_WEBRTC_SIGNAL_MSG_JOIN;
        strncpy(join.room, client->room, sizeof(join.room) - 1U);
        strncpy(join.from, client->local_id, sizeof(join.from) - 1U);
        if (net_webrtc_signal_client_send(client, &join) == NET_WEBRTC_SIGNAL_OK) {
            client->join_sent = true;
        }
    }
}

NET_WS_STATE net_webrtc_signal_client_state(const NET_WEBRTC_SIGNAL_CLIENT* client) {
    return (client && client->ws) ? net_ws_conn_state(client->ws) : NET_WS_STATE_CLOSED;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send(NET_WEBRTC_SIGNAL_CLIENT* client, const NET_WEBRTC_SIGNAL_MSG* msg) {
    if (!client || !client->ws || !msg) return NET_WEBRTC_SIGNAL_ERR_INVALID;
    NET_WS_STATE st = net_ws_conn_state(client->ws);
    if (st == NET_WS_STATE_CONNECTING) return NET_WEBRTC_SIGNAL_WOULD_BLOCK;
    if (st != NET_WS_STATE_OPEN) return NET_WEBRTC_SIGNAL_ERR_IO;

    NET_WEBRTC_SIGNAL_MSG filled = *msg;
    if (filled.room[0] == '\0') strncpy(filled.room, client->room, sizeof(filled.room) - 1U);
    if (filled.from[0] == '\0') strncpy(filled.from, client->local_id, sizeof(filled.from) - 1U);

    u32 wire_len = 0;
    NET_WEBRTC_SIGNAL_RESULT er = net_webrtc_signal_encode(&filled, client->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, &wire_len);
    if (er != NET_WEBRTC_SIGNAL_OK) return er;

    NET_WS_RESULT wr = net_ws_conn_send(client->ws, NET_WS_MSG_TEXT, client->wire_buf, wire_len);
    return (wr == NET_WS_OK) ? NET_WEBRTC_SIGNAL_OK : NET_WEBRTC_SIGNAL_ERR_IO;
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_send_event(
    NET_WEBRTC_SIGNAL_CLIENT* client,
    const char* to_peer_id,
    const NET_WEBRTC_SIGNAL_EVENT* event,
    const char* payload) {
    if (!client || !event) return NET_WEBRTC_SIGNAL_ERR_INVALID;
    NET_WEBRTC_SIGNAL_MSG msg = {0};
    switch (event->type) {
        case NET_WEBRTC_SIG_LOCAL_OFFER:  msg.type = NET_WEBRTC_SIGNAL_MSG_OFFER; break;
        case NET_WEBRTC_SIG_LOCAL_ANSWER: msg.type = NET_WEBRTC_SIGNAL_MSG_ANSWER; break;
        case NET_WEBRTC_SIG_LOCAL_ICE:    msg.type = NET_WEBRTC_SIGNAL_MSG_ICE; break;
        case NET_WEBRTC_SIG_ICE_GATHERING_DONE:
            return NET_WEBRTC_SIGNAL_OK;
        default:
            return NET_WEBRTC_SIGNAL_ERR_INVALID;
    }
    strncpy(msg.room, client->room, sizeof(msg.room) - 1U);
    strncpy(msg.from, client->local_id, sizeof(msg.from) - 1U);
    if (to_peer_id && to_peer_id[0] != '\0') {
        strncpy(msg.to, to_peer_id, sizeof(msg.to) - 1U);
    }
    strncpy(msg.mid, event->mid, sizeof(msg.mid) - 1U);
    msg.payload = payload;
    msg.payload_len = event->payload_size;
    return net_webrtc_signal_client_send(client, &msg);
}

NET_WEBRTC_SIGNAL_RESULT net_webrtc_signal_client_recv(
    NET_WEBRTC_SIGNAL_CLIENT* client,
    NET_WEBRTC_SIGNAL_MSG* out_msg,
    char* out_payload_buf,
    u32 out_payload_cap) {
    if (out_msg) *out_msg = (NET_WEBRTC_SIGNAL_MSG){0};
    if (out_payload_buf && out_payload_cap > 0) out_payload_buf[0] = '\0';
    if (!client || !client->ws || !out_msg) return NET_WEBRTC_SIGNAL_ERR_INVALID;

    u32 msg_len = 0;
    NET_WS_MSG_TYPE msg_type = NET_WS_MSG_NONE;
    NET_WS_RESULT rr = net_ws_conn_recv(client->ws, client->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES, &msg_len, &msg_type);
    if (rr == NET_WS_EMPTY) return NET_WEBRTC_SIGNAL_EMPTY;
    if (rr != NET_WS_OK) return NET_WEBRTC_SIGNAL_ERR_IO;
    client->wire_buf[msg_len] = '\0';
    return net_webrtc_signal_decode(client->wire_buf, msg_len, out_msg, out_payload_buf, out_payload_cap);
}

// ---------------------------------------------------------------------------
// In-process localhost signaling relay (native only; stubbed on Web)
// ---------------------------------------------------------------------------

#if defined(YPLATFORM_WEB)

NET_WEBRTC_SIGNAL_RELAY* net_webrtc_signal_relay_create(const NET_WEBRTC_SIGNAL_RELAY_CONFIG* config) { (void)config; return 0; }
void net_webrtc_signal_relay_destroy(NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; }
void net_webrtc_signal_relay_poll(NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; }
NET_ADDRESS net_webrtc_signal_relay_local_address(const NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; return (NET_ADDRESS){0}; }
u32 net_webrtc_signal_relay_client_count(const NET_WEBRTC_SIGNAL_RELAY* relay) { (void)relay; return 0; }

#else

#define SIG_RELAY_DEFAULT_MAX_CLIENTS 16U

typedef struct SIG_RELAY_CLIENT {
    NET_WS_CONN* conn;
    char room[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    char id[NET_WEBRTC_SIGNAL_MAX_ID_LEN];
    b8 joined;
    b8 occupied;
} SIG_RELAY_CLIENT;

struct NET_WEBRTC_SIGNAL_RELAY {
    ALLOCATOR allocator;
    NET_WS_SERVER* server;
    SIG_RELAY_CLIENT* clients;
    u32 max_clients;
    u32 active_clients;
    char* wire_buf;
    char* payload_buf;
};

static void relay_broadcast_room(NET_WEBRTC_SIGNAL_RELAY* r, u32 sender_idx, const char* room, const char* wire, u32 wire_len) {
    for (u32 i = 0; i < r->max_clients; ++i) {
        if (i == sender_idx || !r->clients[i].occupied || !r->clients[i].joined) continue;
        if (strcmp(r->clients[i].room, room) != 0) continue;
        if (net_ws_conn_state(r->clients[i].conn) == NET_WS_STATE_OPEN) {
            (void)net_ws_conn_send(r->clients[i].conn, NET_WS_MSG_TEXT, wire, wire_len);
        }
    }
}

static void relay_remove_client(NET_WEBRTC_SIGNAL_RELAY* r, u32 idx) {
    SIG_RELAY_CLIENT* c = &r->clients[idx];
    if (!c->occupied) return;
    if (c->joined) {
        NET_WEBRTC_SIGNAL_MSG leave = {0};
        leave.type = NET_WEBRTC_SIGNAL_MSG_LEAVE;
        strncpy(leave.room, c->room, sizeof(leave.room) - 1U);
        strncpy(leave.from, c->id, sizeof(leave.from) - 1U);
        u32 len = 0;
        if (net_webrtc_signal_encode(&leave, r->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, &len) == NET_WEBRTC_SIGNAL_OK) {
            relay_broadcast_room(r, idx, c->room, r->wire_buf, len);
        }
    }
    if (c->conn) {
        net_ws_conn_destroy(c->conn);
        c->conn = 0;
    }
    memset(c, 0, sizeof(*c));
    if (r->active_clients > 0) r->active_clients--;
}

NET_WEBRTC_SIGNAL_RELAY* net_webrtc_signal_relay_create(const NET_WEBRTC_SIGNAL_RELAY_CONFIG* config) {
    u32 max_clients = (config && config->max_clients > 0) ? config->max_clients : SIG_RELAY_DEFAULT_MAX_CLIENTS;
    if (max_clients > 1024U) return 0;

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_WEBRTC_SIGNAL_RELAY* r = (NET_WEBRTC_SIGNAL_RELAY*)allocator_allocate(&alloc, sizeof(NET_WEBRTC_SIGNAL_RELAY), 16, MEMORY_TAG_NET);
    if (!r) return 0;
    memset(r, 0, sizeof(*r));
    r->allocator = alloc;
    r->max_clients = max_clients;

    r->clients = (SIG_RELAY_CLIENT*)allocator_allocate(&alloc, (u64)max_clients * sizeof(SIG_RELAY_CLIENT), 16, MEMORY_TAG_NET);
    r->wire_buf = (char*)allocator_allocate(&alloc, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, 1, MEMORY_TAG_NET);
    r->payload_buf = (char*)allocator_allocate(&alloc, NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U, 1, MEMORY_TAG_NET);
    if (!r->clients || !r->wire_buf || !r->payload_buf) {
        net_webrtc_signal_relay_destroy(r);
        return 0;
    }
    memset(r->clients, 0, (u64)max_clients * sizeof(SIG_RELAY_CLIENT));

    NET_WS_SERVER_CONFIG scfg = {0};
    scfg.bind_address = config ? config->bind_address : net_address_loopback_v4(0);
    scfg.reuse_address = config ? config->reuse_address : true;
    scfg.use_tls = config ? config->use_tls : false;
    scfg.cert_pem = config ? config->cert_pem : 0;
    scfg.cert_pem_size = config ? config->cert_pem_size : 0;
    scfg.key_pem = config ? config->key_pem : 0;
    scfg.key_pem_size = config ? config->key_pem_size : 0;
    scfg.max_pending_handshakes = max_clients;
    scfg.max_frame_bytes = NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES;
    scfg.max_message_bytes = NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES;
    scfg.allocator = alloc;
    r->server = net_ws_server_create(&scfg);
    if (!r->server) {
        net_webrtc_signal_relay_destroy(r);
        return 0;
    }
    return r;
}

void net_webrtc_signal_relay_destroy(NET_WEBRTC_SIGNAL_RELAY* relay) {
    if (!relay) return;
    ALLOCATOR alloc = relay->allocator;
    if (relay->clients) {
        for (u32 i = 0; i < relay->max_clients; ++i) {
            if (relay->clients[i].conn) net_ws_conn_destroy(relay->clients[i].conn);
        }
        allocator_free(&alloc, relay->clients, (u64)relay->max_clients * sizeof(SIG_RELAY_CLIENT));
    }
    if (relay->server) net_ws_server_destroy(relay->server);
    if (relay->wire_buf) allocator_free(&alloc, relay->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U);
    if (relay->payload_buf) allocator_free(&alloc, relay->payload_buf, NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U);
    allocator_free(&alloc, relay, sizeof(NET_WEBRTC_SIGNAL_RELAY));
}

void net_webrtc_signal_relay_poll(NET_WEBRTC_SIGNAL_RELAY* relay) {
    if (!relay || !relay->server) return;
    net_ws_server_poll(relay->server);

    NET_WS_CONN* accepted = 0;
    while ((accepted = net_ws_server_accept(relay->server)) != 0) {
        u32 slot = relay->max_clients;
        for (u32 i = 0; i < relay->max_clients; ++i) {
            if (!relay->clients[i].occupied) {
                slot = i;
                break;
            }
        }
        if (slot >= relay->max_clients) {
            (void)net_ws_conn_close(accepted, 1013, "relay full");
            net_ws_conn_destroy(accepted);
            continue;
        }
        memset(&relay->clients[slot], 0, sizeof(SIG_RELAY_CLIENT));
        relay->clients[slot].conn = accepted;
        relay->clients[slot].occupied = true;
        relay->active_clients++;
    }

    for (u32 i = 0; i < relay->max_clients; ++i) {
        SIG_RELAY_CLIENT* c = &relay->clients[i];
        if (!c->occupied || !c->conn) continue;

        net_ws_conn_poll(c->conn);
        u32 msg_len = 0;
        NET_WS_MSG_TYPE msg_type = NET_WS_MSG_NONE;
        while (net_ws_conn_recv(c->conn, relay->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES, &msg_len, &msg_type) == NET_WS_OK) {
            relay->wire_buf[msg_len] = '\0';
            NET_WEBRTC_SIGNAL_MSG msg;
            if (net_webrtc_signal_decode(relay->wire_buf, msg_len, &msg, relay->payload_buf, NET_WEBRTC_SIGNAL_MAX_PAYLOAD_LEN + 1U) != NET_WEBRTC_SIGNAL_OK) {
                continue;
            }
            if (msg.type == NET_WEBRTC_SIGNAL_MSG_JOIN) {
                strncpy(c->room, msg.room, sizeof(c->room) - 1U);
                strncpy(c->id, msg.from, sizeof(c->id) - 1U);
                c->joined = true;
                relay_broadcast_room(relay, i, c->room, relay->wire_buf, msg_len);
                // Inform the newly joined client about peers already in the room.
                for (u32 j = 0; j < relay->max_clients; ++j) {
                    if (j == i || !relay->clients[j].occupied || !relay->clients[j].joined) continue;
                    if (strcmp(relay->clients[j].room, c->room) != 0) continue;
                    NET_WEBRTC_SIGNAL_MSG existing = {0};
                    existing.type = NET_WEBRTC_SIGNAL_MSG_JOIN;
                    strncpy(existing.room, relay->clients[j].room, sizeof(existing.room) - 1U);
                    strncpy(existing.from, relay->clients[j].id, sizeof(existing.from) - 1U);
                    u32 ex_len = 0;
                    if (net_webrtc_signal_encode(&existing, relay->wire_buf, NET_WEBRTC_SIGNAL_MAX_WIRE_BYTES + 1U, &ex_len) == NET_WEBRTC_SIGNAL_OK) {
                        (void)net_ws_conn_send(c->conn, NET_WS_MSG_TEXT, relay->wire_buf, ex_len);
                    }
                }
            } else if (msg.type == NET_WEBRTC_SIGNAL_MSG_LEAVE) {
                relay_remove_client(relay, i);
                break;
            } else if (c->joined && strcmp(msg.room, c->room) == 0) {
                if (msg.to[0] != '\0') {
                    for (u32 j = 0; j < relay->max_clients; ++j) {
                        if (j == i || !relay->clients[j].occupied || !relay->clients[j].joined) continue;
                        if (strcmp(relay->clients[j].room, c->room) == 0 && strcmp(relay->clients[j].id, msg.to) == 0) {
                            if (net_ws_conn_state(relay->clients[j].conn) == NET_WS_STATE_OPEN) {
                                (void)net_ws_conn_send(relay->clients[j].conn, NET_WS_MSG_TEXT, relay->wire_buf, msg_len);
                            }
                            break;
                        }
                    }
                } else {
                    relay_broadcast_room(relay, i, c->room, relay->wire_buf, msg_len);
                }
            }
        }

        if (c->occupied && net_ws_conn_state(c->conn) == NET_WS_STATE_CLOSED) {
            relay_remove_client(relay, i);
        }
    }
}

NET_ADDRESS net_webrtc_signal_relay_local_address(const NET_WEBRTC_SIGNAL_RELAY* relay) {
    return (relay && relay->server) ? net_ws_server_local_address(relay->server) : (NET_ADDRESS){0};
}

u32 net_webrtc_signal_relay_client_count(const NET_WEBRTC_SIGNAL_RELAY* relay) {
    return relay ? relay->active_clients : 0;
}

#endif  // !YPLATFORM_WEB
#endif  // !YNET_DISABLED
