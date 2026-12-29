#include "net/net_http.h"

#ifdef YNET_DISABLED

b8 net_http_parse_url(const char* url, NET_URL* out_url) {
    (void)url;
    if (out_url) *out_url = (NET_URL){0};
    return false;
}

NET_HTTP_STATUS net_http_serialize_request(
    const NET_HTTP_REQUEST_DESC* desc,
    const NET_URL* parsed_url,
    char* out_buf,
    u32 capacity,
    u32* out_size) {
    (void)desc;
    (void)parsed_url;
    if (out_buf && capacity > 0) out_buf[0] = '\0';
    if (out_size) *out_size = 0;
    return NET_HTTP_ERR_UNSUPPORTED;
}

b8 net_http_parser_init(NET_HTTP_PARSER* parser, const ALLOCATOR* allocator, u32 max_header_bytes, u32 max_body_bytes, b8 is_head_request) {
    (void)allocator;
    (void)max_header_bytes;
    (void)max_body_bytes;
    (void)is_head_request;
    if (parser) *parser = (NET_HTTP_PARSER){0};
    return false;
}

void net_http_parser_destroy(NET_HTTP_PARSER* parser) {
    if (parser) *parser = (NET_HTTP_PARSER){0};
}

NET_HTTP_STATUS net_http_parser_feed(NET_HTTP_PARSER* parser, const void* data, u32 size) {
    (void)parser;
    (void)data;
    (void)size;
    return NET_HTTP_ERR_UNSUPPORTED;
}

NET_HTTP_STATUS net_http_parser_finish_eof(NET_HTTP_PARSER* parser) {
    (void)parser;
    return NET_HTTP_ERR_UNSUPPORTED;
}

b8 net_http_parser_take_response(NET_HTTP_PARSER* parser, NET_HTTP_RESPONSE* out_response) {
    (void)parser;
    if (out_response) *out_response = (NET_HTTP_RESPONSE){0};
    return false;
}

b8 net_http_is_available(void) { return false; }

NET_HTTP_CLIENT* net_http_client_create(const NET_HTTP_CLIENT_CONFIG* config) {
    (void)config;
    return 0;
}

void net_http_client_destroy(NET_HTTP_CLIENT* client) { (void)client; }

NET_HTTP_REQUEST_ID net_http_request(NET_HTTP_CLIENT* client, const NET_HTTP_REQUEST_DESC* desc) {
    (void)client;
    (void)desc;
    return NET_HTTP_REQUEST_ID_INVALID;
}

void net_http_cancel(NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    (void)client;
    (void)req_id;
}

NET_HTTP_STATUS net_http_request_status(const NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    (void)client;
    (void)req_id;
    return NET_HTTP_ERR_UNSUPPORTED;
}

void net_http_poll(NET_HTTP_CLIENT* client) { (void)client; }

b8 net_http_poll_response(NET_HTTP_CLIENT* client, NET_HTTP_RESPONSE* out_response) {
    (void)client;
    if (out_response) *out_response = (NET_HTTP_RESPONSE){0};
    return false;
}

void net_http_response_destroy(NET_HTTP_RESPONSE* response) {
    if (response) *response = (NET_HTTP_RESPONSE){0};
}

const char* net_http_response_header(const NET_HTTP_RESPONSE* response, const char* name) {
    (void)response;
    (void)name;
    return 0;
}

#else  // !YNET_DISABLED

#include "core/ymemory.h"
#include "net/net_socket.h"

#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Shared pure-C URL parser, request serializer, and incremental response parser
// ---------------------------------------------------------------------------

static b8 ascii_ieq(const char* a, const char* b, u32 len) {
    for (u32 i = 0; i < len; ++i) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    }
    return true;
}

static b8 ascii_ieq_z(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static b8 has_ctl_or_crlf(const char* s, u32 len) {
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20U || c == 0x7FU) return true;
    }
    return false;
}

static b8 is_valid_header_name(const char* s, u32 len) {
    if (!s || len == 0) return false;
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20U || c >= 0x7FU || c == ':' || c == '\r' || c == '\n') return false;
    }
    return true;
}

static b8 is_valid_header_value(const char* s, u32 len) {
    if (!s && len > 0) return false;
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\r' || c == '\n' || c == '\0' || (c < 0x20U && c != '\t') || c == 0x7FU) return false;
    }
    return true;
}

static const char* http_method_str(NET_HTTP_METHOD m) {
    switch (m) {
        case NET_HTTP_GET: return "GET";
        case NET_HTTP_POST: return "POST";
        case NET_HTTP_PUT: return "PUT";
        case NET_HTTP_DELETE: return "DELETE";
        case NET_HTTP_HEAD: return "HEAD";
        case NET_HTTP_PATCH: return "PATCH";
        default: return 0;
    }
}

b8 net_http_parse_url(const char* url, NET_URL* out_url) {
    if (out_url) *out_url = (NET_URL){0};
    if (!url || !out_url) return false;
    u32 total_len = (u32)strlen(url);
    if (total_len == 0 || has_ctl_or_crlf(url, total_len)) return false;

    const char* sep = strstr(url, "://");
    if (!sep) return false;
    u32 scheme_len = (u32)(sep - url);
    if (scheme_len == 0 || scheme_len >= NET_URL_SCHEME_MAX) return false;

    NET_URL parsed = {0};
    for (u32 i = 0; i < scheme_len; ++i) {
        parsed.scheme[i] = (char)tolower((unsigned char)url[i]);
    }
    parsed.scheme[scheme_len] = '\0';

    u16 default_port = 0;
    if (strcmp(parsed.scheme, "http") == 0 || strcmp(parsed.scheme, "ws") == 0) {
        parsed.is_tls = false;
        default_port = 80U;
    } else if (strcmp(parsed.scheme, "https") == 0 || strcmp(parsed.scheme, "wss") == 0) {
        parsed.is_tls = true;
        default_port = 443U;
    } else {
        return false;
    }

    const char* auth = sep + 3;
    // Strip fragment '#...' if present.
    const char* hash = strchr(auth, '#');
    const char* end = hash ? hash : (url + total_len);

    // Find end of authority (first '/' or '?').
    const char* path_start = end;
    for (const char* p = auth; p < end; ++p) {
        if (*p == '/' || *p == '?') {
            path_start = p;
            break;
        }
    }

    u32 auth_len = (u32)(path_start - auth);
    if (auth_len == 0) return false;

    const char* host_ptr = auth;
    u32 host_len = 0;
    const char* port_ptr = 0;
    u32 port_len = 0;

    if (auth[0] == '[') {
        const char* close = memchr(auth + 1, ']', (size_t)(auth_len - 1U));
        if (!close) return false;
        host_ptr = auth + 1;
        host_len = (u32)(close - host_ptr);
        if (host_len == 0 || host_len >= NET_URL_HOST_MAX) return false;
        parsed.is_ipv6_literal = true;
        const char* after = close + 1;
        if (after < path_start) {
            if (*after != ':') return false;
            port_ptr = after + 1;
            port_len = (u32)(path_start - port_ptr);
        }
    } else {
        const char* colon = memchr(auth, ':', (size_t)auth_len);
        if (colon) {
            // Multiple colons without brackets is invalid.
            if (memchr(colon + 1, ':', (size_t)(path_start - (colon + 1)))) return false;
            host_len = (u32)(colon - auth);
            port_ptr = colon + 1;
            port_len = (u32)(path_start - port_ptr);
        } else {
            host_len = auth_len;
        }
        if (host_len == 0 || host_len >= NET_URL_HOST_MAX) return false;
    }

    // Reject spaces or '@' (userinfo) in authority.
    for (u32 i = 0; i < host_len; ++i) {
        unsigned char c = (unsigned char)host_ptr[i];
        if (c == ' ' || c == '@' || c == '\\') return false;
    }
    memcpy(parsed.host, host_ptr, host_len);
    parsed.host[host_len] = '\0';

    if (port_ptr) {
        if (port_len == 0 || port_len > 5U) return false;
        u32 port_val = 0;
        for (u32 i = 0; i < port_len; ++i) {
            if (port_ptr[i] < '0' || port_ptr[i] > '9') return false;
            port_val = port_val * 10U + (u32)(port_ptr[i] - '0');
        }
        if (port_val == 0 || port_val > 65535U) return false;
        parsed.port = (u16)port_val;
    } else {
        parsed.port = default_port;
    }

    u32 raw_path_len = (u32)(end - path_start);
    if (raw_path_len == 0) {
        parsed.path[0] = '/';
        parsed.path[1] = '\0';
    } else if (*path_start == '?') {
        if (raw_path_len + 1U >= NET_URL_PATH_MAX) return false;
        parsed.path[0] = '/';
        memcpy(parsed.path + 1, path_start, raw_path_len);
        parsed.path[raw_path_len + 1U] = '\0';
    } else {
        if (raw_path_len >= NET_URL_PATH_MAX) return false;
        memcpy(parsed.path, path_start, raw_path_len);
        parsed.path[raw_path_len] = '\0';
    }

    *out_url = parsed;
    return true;
}

static b8 append_bytes(char* dst, u32 cap, u32* pos, const char* src, u32 len) {
    if (*pos > cap || len > cap - *pos) return false;
    if (len > 0) memcpy(dst + *pos, src, len);
    *pos += len;
    return true;
}

static b8 append_str(char* dst, u32 cap, u32* pos, const char* s) {
    return append_bytes(dst, cap, pos, s, (u32)strlen(s));
}

NET_HTTP_STATUS net_http_serialize_request(
    const NET_HTTP_REQUEST_DESC* desc,
    const NET_URL* parsed_url,
    char* out_buf,
    u32 capacity,
    u32* out_size) {
    if (out_size) *out_size = 0;
    if (!desc || !parsed_url || !out_buf || capacity == 0) return NET_HTTP_ERR_INVALID;
    if (desc->body_size > 0 && !desc->body) return NET_HTTP_ERR_INVALID;
    if (desc->header_count > 0 && !desc->headers) return NET_HTTP_ERR_INVALID;

    const char* method = http_method_str(desc->method);
    if (!method) return NET_HTTP_ERR_INVALID;

    u32 path_len = (u32)strlen(parsed_url->path);
    u32 host_len = (u32)strlen(parsed_url->host);
    if (host_len == 0 || path_len == 0 || has_ctl_or_crlf(parsed_url->host, host_len) || has_ctl_or_crlf(parsed_url->path, path_len)) {
        return NET_HTTP_ERR_INVALID;
    }

    b8 has_host = false;
    b8 has_content_len = false;
    b8 has_connection = false;
    for (u32 i = 0; i < desc->header_count; ++i) {
        const char* name = desc->headers[i].name;
        const char* value = desc->headers[i].value ? desc->headers[i].value : "";
        u32 nlen = name ? (u32)strlen(name) : 0;
        u32 vlen = (u32)strlen(value);
        if (!is_valid_header_name(name, nlen) || !is_valid_header_value(value, vlen)) {
            return NET_HTTP_ERR_INVALID;
        }
        if (ascii_ieq_z(name, "host")) has_host = true;
        else if (ascii_ieq_z(name, "content-length")) has_content_len = true;
        else if (ascii_ieq_z(name, "connection")) has_connection = true;
    }

    u32 pos = 0;
    if (!append_str(out_buf, capacity, &pos, method) ||
        !append_bytes(out_buf, capacity, &pos, " ", 1) ||
        !append_bytes(out_buf, capacity, &pos, parsed_url->path, path_len) ||
        !append_str(out_buf, capacity, &pos, " HTTP/1.1\r\n")) {
        return NET_HTTP_ERR_NO_MEMORY;
    }

    if (!has_host) {
        u16 default_port = parsed_url->is_tls ? 443U : 80U;
        char host_line[NET_URL_HOST_MAX + 32];
        int n;
        if (parsed_url->is_ipv6_literal) {
            if (parsed_url->port != default_port) {
                n = snprintf(host_line, sizeof(host_line), "Host: [%s]:%u\r\n", parsed_url->host, (u32)parsed_url->port);
            } else {
                n = snprintf(host_line, sizeof(host_line), "Host: [%s]\r\n", parsed_url->host);
            }
        } else {
            if (parsed_url->port != default_port) {
                n = snprintf(host_line, sizeof(host_line), "Host: %s:%u\r\n", parsed_url->host, (u32)parsed_url->port);
            } else {
                n = snprintf(host_line, sizeof(host_line), "Host: %s\r\n", parsed_url->host);
            }
        }
        if (n <= 0 || (u32)n >= sizeof(host_line) || !append_bytes(out_buf, capacity, &pos, host_line, (u32)n)) {
            return NET_HTTP_ERR_NO_MEMORY;
        }
    }

    for (u32 i = 0; i < desc->header_count; ++i) {
        const char* name = desc->headers[i].name;
        const char* value = desc->headers[i].value ? desc->headers[i].value : "";
        if (!append_str(out_buf, capacity, &pos, name) ||
            !append_bytes(out_buf, capacity, &pos, ": ", 2) ||
            !append_str(out_buf, capacity, &pos, value) ||
            !append_bytes(out_buf, capacity, &pos, "\r\n", 2)) {
            return NET_HTTP_ERR_NO_MEMORY;
        }
    }

    if (!has_connection) {
        if (!append_str(out_buf, capacity, &pos, "Connection: close\r\n")) {
            return NET_HTTP_ERR_NO_MEMORY;
        }
    }

    if (!has_content_len && (desc->body_size > 0 || desc->method == NET_HTTP_POST || desc->method == NET_HTTP_PUT || desc->method == NET_HTTP_PATCH)) {
        char cl_line[48];
        int n = snprintf(cl_line, sizeof(cl_line), "Content-Length: %u\r\n", desc->body_size);
        if (n <= 0 || (u32)n >= sizeof(cl_line) || !append_bytes(out_buf, capacity, &pos, cl_line, (u32)n)) {
            return NET_HTTP_ERR_NO_MEMORY;
        }
    }

    if (!append_bytes(out_buf, capacity, &pos, "\r\n", 2)) {
        return NET_HTTP_ERR_NO_MEMORY;
    }

    if (desc->body_size > 0) {
        if (!append_bytes(out_buf, capacity, &pos, (const char*)desc->body, desc->body_size)) {
            return NET_HTTP_ERR_NO_MEMORY;
        }
    }

    if (pos < capacity) out_buf[pos] = '\0';
    if (out_size) *out_size = pos;
    return NET_HTTP_OK;
}

static b8 response_append_body(NET_HTTP_PARSER* p, const u8* data, u32 len) {
    if (len == 0) return true;
    NET_HTTP_RESPONSE* r = &p->response;
    if ((u64)r->body_size + (u64)len > (u64)p->max_body_bytes) {
        p->state = NET_HTTP_PARSE_ERROR;
        p->error = NET_HTTP_ERR_RESPONSE_TOO_LARGE;
        return false;
    }
    u32 needed = r->body_size + len + 1U;
    if (needed > r->body_capacity) {
        u32 new_cap = r->body_capacity ? r->body_capacity * 2U : 256U;
        if (new_cap < needed) new_cap = needed;
        u32 max_alloc = p->max_body_bytes + 1U;
        if (new_cap > max_alloc) new_cap = max_alloc;
        u8* next = (u8*)allocator_reallocate(&p->allocator, r->body, r->body_capacity, new_cap, 8, MEMORY_TAG_NET);
        if (!next) {
            p->state = NET_HTTP_PARSE_ERROR;
            p->error = NET_HTTP_ERR_NO_MEMORY;
            return false;
        }
        r->body = next;
        r->body_capacity = new_cap;
    }
    memcpy(r->body + r->body_size, data, len);
    r->body_size += len;
    r->body[r->body_size] = '\0';
    return true;
}

static b8 parse_strict_u64_dec(const char* s, u32 len, u64* out_val) {
    if (!s || len == 0) return false;
    u64 val = 0;
    for (u32 i = 0; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        u64 digit = (u64)(s[i] - '0');
        if (val > (UINT64_MAX - digit) / 10ULL) return false;
        val = val * 10ULL + digit;
    }
    *out_val = val;
    return true;
}

static b8 parse_hex_chunk_size(const char* line, u32 len, u64* out_size) {
    if (!line || len == 0) return false;
    u32 i = 0;
    u64 val = 0;
    u32 digits = 0;
    while (i < len && line[i] != ';' && line[i] != ' ' && line[i] != '\t') {
        char c = line[i];
        u64 d;
        if (c >= '0' && c <= '9') d = (u64)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u64)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u64)(c - 'A' + 10);
        else return false;
        if (val > (UINT64_MAX >> 4)) return false;
        val = (val << 4) | d;
        digits++;
        i++;
    }
    if (digits == 0) return false;
    *out_size = val;
    return true;
}

static b8 value_contains_chunked(const char* val, u32 len) {
    u32 i = 0;
    while (i < len) {
        while (i < len && (val[i] == ' ' || val[i] == '\t' || val[i] == ',')) ++i;
        u32 start = i;
        while (i < len && val[i] != ',') ++i;
        u32 end = i;
        while (end > start && (val[end - 1U] == ' ' || val[end - 1U] == '\t')) --end;
        if (end - start == 7U && ascii_ieq(val + start, "chunked", 7U)) return true;
    }
    return false;
}

static NET_HTTP_STATUS parser_process_headers(NET_HTTP_PARSER* p) {
    const char* buf = p->raw_headers;
    u32 total = p->raw_headers_len;
    if (total < 12U) return NET_HTTP_ERR_PROTOCOL;

    // Parse status line: "HTTP/1.x <code>[ reason]"
    const char* eol = memchr(buf, '\n', total);
    if (!eol) return NET_HTTP_ERR_PROTOCOL;
    u32 line_len = (u32)(eol - buf);
    if (line_len > 0 && buf[line_len - 1U] == '\r') line_len--;
    if (line_len < 12U || memcmp(buf, "HTTP/1.", 7) != 0 || (buf[7] != '0' && buf[7] != '1') || buf[8] != ' ') {
        return NET_HTTP_ERR_PROTOCOL;
    }
    if (!isdigit((unsigned char)buf[9]) || !isdigit((unsigned char)buf[10]) || !isdigit((unsigned char)buf[11])) {
        return NET_HTTP_ERR_PROTOCOL;
    }
    if (line_len > 12U && buf[12] != ' ') {
        return NET_HTTP_ERR_PROTOCOL;
    }
    i32 code = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
    if (code < 100 || code > 599) return NET_HTTP_ERR_PROTOCOL;
    p->response.http_status_code = code;

    // First pass: count headers and validate framing headers.
    u32 hdr_count = 0;
    const char* cur = eol + 1;
    const char* end = buf + total;
    while (cur < end) {
        const char* nl = memchr(cur, '\n', (size_t)(end - cur));
        if (!nl) break;
        u32 llen = (u32)(nl - cur);
        if (llen > 0 && cur[llen - 1U] == '\r') llen--;
        if (llen == 0) break;
        const char* colon = memchr(cur, ':', llen);
        if (!colon || colon == cur) return NET_HTTP_ERR_PROTOCOL;
        hdr_count++;
        cur = nl + 1;
    }

    u32 headers_alloc_bytes = 0;
    if (hdr_count > 0) {
        headers_alloc_bytes = hdr_count * (u32)sizeof(NET_HTTP_RESPONSE_HEADER);
        p->response.headers = (NET_HTTP_RESPONSE_HEADER*)allocator_allocate(&p->allocator, headers_alloc_bytes, 8, MEMORY_TAG_NET);
        if (!p->response.headers) return NET_HTTP_ERR_NO_MEMORY;
        p->response.header_alloc_bytes = headers_alloc_bytes;
    }

    cur = eol + 1;
    u32 idx = 0;
    while (cur < end && idx < hdr_count) {
        const char* nl = memchr(cur, '\n', (size_t)(end - cur));
        if (!nl) break;
        u32 llen = (u32)(nl - cur);
        if (llen > 0 && cur[llen - 1U] == '\r') llen--;
        if (llen == 0) break;
        const char* colon = memchr(cur, ':', llen);
        u32 nlen = (u32)(colon - cur);
        if (!is_valid_header_name(cur, nlen)) return NET_HTTP_ERR_PROTOCOL;

        const char* vstart = colon + 1;
        const char* vend = cur + llen;
        while (vstart < vend && (*vstart == ' ' || *vstart == '\t')) ++vstart;
        while (vend > vstart && (vend[-1] == ' ' || vend[-1] == '\t')) --vend;
        u32 vlen = (u32)(vend - vstart);

        char* name_copy = (char*)allocator_allocate(&p->allocator, nlen + 1U, 1, MEMORY_TAG_NET);
        char* val_copy = (char*)allocator_allocate(&p->allocator, vlen + 1U, 1, MEMORY_TAG_NET);
        if (!name_copy || !val_copy) {
            allocator_free(&p->allocator, name_copy, nlen + 1U);
            allocator_free(&p->allocator, val_copy, vlen + 1U);
            return NET_HTTP_ERR_NO_MEMORY;
        }
        memcpy(name_copy, cur, nlen);
        name_copy[nlen] = '\0';
        if (vlen > 0) memcpy(val_copy, vstart, vlen);
        val_copy[vlen] = '\0';

        p->response.headers[idx].name = name_copy;
        p->response.headers[idx].value = val_copy;
        p->response.headers[idx].name_len = nlen;
        p->response.headers[idx].value_len = vlen;
        p->response.header_count = idx + 1U;
        idx++;

        if (ascii_ieq_z(name_copy, "content-length")) {
            u64 cl = 0;
            if (!parse_strict_u64_dec(val_copy, vlen, &cl)) return NET_HTTP_ERR_PROTOCOL;
            if (p->has_content_length && p->content_length != cl) return NET_HTTP_ERR_PROTOCOL;
            p->has_content_length = true;
            p->content_length = cl;
        } else if (ascii_ieq_z(name_copy, "transfer-encoding")) {
            if (value_contains_chunked(val_copy, vlen)) {
                p->is_chunked = true;
            } else {
                return NET_HTTP_ERR_PROTOCOL;
            }
        }
        cur = nl + 1;
    }

    // RFC 9112: reject responses with both Transfer-Encoding and Content-Length.
    if (p->is_chunked && p->has_content_length) return NET_HTTP_ERR_PROTOCOL;

    if (p->expect_no_body || (code >= 100 && code < 200) || code == 204 || code == 304) {
        p->state = NET_HTTP_PARSE_DONE;
        return NET_HTTP_OK;
    }
    if (p->is_chunked) {
        p->state = NET_HTTP_PARSE_BODY_CHUNK_SIZE;
        p->line_len = 0;
        return NET_HTTP_PENDING;
    }
    if (p->has_content_length) {
        if (p->content_length > (u64)p->max_body_bytes) {
            return NET_HTTP_ERR_RESPONSE_TOO_LARGE;
        }
        p->body_bytes_remaining = p->content_length;
        if (p->content_length == 0) {
            p->state = NET_HTTP_PARSE_DONE;
            return NET_HTTP_OK;
        }
        // Pre-allocate exact body capacity.
        u32 cap = (u32)p->content_length + 1U;
        p->response.body = (u8*)allocator_allocate(&p->allocator, cap, 8, MEMORY_TAG_NET);
        if (!p->response.body) return NET_HTTP_ERR_NO_MEMORY;
        p->response.body_capacity = cap;
        p->response.body[0] = '\0';
        p->state = NET_HTTP_PARSE_BODY_FIXED;
        return NET_HTTP_PENDING;
    }

    p->state = NET_HTTP_PARSE_BODY_EOF;
    return NET_HTTP_PENDING;
}

b8 net_http_parser_init(
    NET_HTTP_PARSER* parser,
    const ALLOCATOR* allocator,
    u32 max_header_bytes,
    u32 max_body_bytes,
    b8 is_head_request) {
    if (!parser) return false;
    memset(parser, 0, sizeof(*parser));
    ALLOCATOR alloc = (allocator && allocator->vtable) ? *allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;
    parser->allocator = alloc;
    parser->response.allocator = alloc;
    parser->response.status = NET_HTTP_PENDING;
    parser->max_header_bytes = max_header_bytes > 0 ? max_header_bytes : NET_HTTP_DEFAULT_MAX_HEADER_BYTES;
    parser->max_body_bytes = max_body_bytes > 0 ? max_body_bytes : NET_HTTP_DEFAULT_MAX_BODY_BYTES;
    parser->expect_no_body = is_head_request;
    parser->state = NET_HTTP_PARSE_HEADERS;
    return true;
}

void net_http_response_destroy(NET_HTTP_RESPONSE* response) {
    if (!response) return;
    ALLOCATOR alloc = response->allocator;
    if (response->headers) {
        for (u32 i = 0; i < response->header_count; ++i) {
            if (response->headers[i].name) allocator_free(&alloc, response->headers[i].name, response->headers[i].name_len + 1U);
            if (response->headers[i].value) allocator_free(&alloc, response->headers[i].value, response->headers[i].value_len + 1U);
        }
        allocator_free(&alloc, response->headers, response->header_alloc_bytes);
    }
    if (response->body) {
        allocator_free(&alloc, response->body, response->body_capacity);
    }
    memset(response, 0, sizeof(*response));
}

const char* net_http_response_header(const NET_HTTP_RESPONSE* response, const char* name) {
    if (!response || !name || !response->headers) return 0;
    for (u32 i = 0; i < response->header_count; ++i) {
        if (response->headers[i].name && ascii_ieq_z(response->headers[i].name, name)) {
            return response->headers[i].value;
        }
    }
    return 0;
}

void net_http_parser_destroy(NET_HTTP_PARSER* parser) {
    if (!parser) return;
    if (parser->raw_headers) {
        allocator_free(&parser->allocator, parser->raw_headers, parser->raw_headers_cap);
    }
    net_http_response_destroy(&parser->response);
    memset(parser, 0, sizeof(*parser));
}

static b8 parser_append_header_byte(NET_HTTP_PARSER* p, char c) {
    if (p->raw_headers_len >= p->max_header_bytes) {
        p->state = NET_HTTP_PARSE_ERROR;
        p->error = NET_HTTP_ERR_RESPONSE_TOO_LARGE;
        return false;
    }
    if (p->raw_headers_len + 1U >= p->raw_headers_cap) {
        u32 new_cap = p->raw_headers_cap ? p->raw_headers_cap * 2U : 512U;
        if (new_cap > p->max_header_bytes + 1U) new_cap = p->max_header_bytes + 1U;
        char* next = (char*)allocator_reallocate(&p->allocator, p->raw_headers, p->raw_headers_cap, new_cap, 1, MEMORY_TAG_NET);
        if (!next) {
            p->state = NET_HTTP_PARSE_ERROR;
            p->error = NET_HTTP_ERR_NO_MEMORY;
            return false;
        }
        p->raw_headers = next;
        p->raw_headers_cap = new_cap;
    }
    p->raw_headers[p->raw_headers_len++] = c;
    p->raw_headers[p->raw_headers_len] = '\0';
    return true;
}

NET_HTTP_STATUS net_http_parser_feed(NET_HTTP_PARSER* p, const void* data, u32 size) {
    if (!p) return NET_HTTP_ERR_INVALID;
    if (p->state == NET_HTTP_PARSE_DONE) return NET_HTTP_OK;
    if (p->state == NET_HTTP_PARSE_ERROR) return p->error;
    if (size == 0) return NET_HTTP_PENDING;
    if (!data) return NET_HTTP_ERR_INVALID;

    const u8* bytes = (const u8*)data;
    u32 pos = 0;

    while (pos < size) {
        if (p->state == NET_HTTP_PARSE_HEADERS) {
            if (!parser_append_header_byte(p, (char)bytes[pos++])) return p->error;
            u32 len = p->raw_headers_len;
            b8 found_end = (len >= 4U && memcmp(p->raw_headers + len - 4U, "\r\n\r\n", 4) == 0) ||
                           (len >= 2U && memcmp(p->raw_headers + len - 2U, "\n\n", 2) == 0);
            if (found_end) {
                NET_HTTP_STATUS st = parser_process_headers(p);
                if (st < 0) {
                    p->state = NET_HTTP_PARSE_ERROR;
                    p->error = st;
                    return st;
                }
                if (st == NET_HTTP_OK) return NET_HTTP_OK;
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_FIXED) {
            u32 avail = size - pos;
            u32 take = ((u64)avail > p->body_bytes_remaining) ? (u32)p->body_bytes_remaining : avail;
            if (!response_append_body(p, bytes + pos, take)) return p->error;
            pos += take;
            p->body_bytes_remaining -= take;
            if (p->body_bytes_remaining == 0) {
                p->state = NET_HTTP_PARSE_DONE;
                return NET_HTTP_OK;
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_CHUNK_SIZE) {
            char c = (char)bytes[pos++];
            if (c == '\n') {
                u32 llen = p->line_len;
                if (llen > 0 && p->line_buf[llen - 1U] == '\r') llen--;
                u64 chunk_sz = 0;
                if (!parse_hex_chunk_size(p->line_buf, llen, &chunk_sz)) {
                    p->state = NET_HTTP_PARSE_ERROR;
                    p->error = NET_HTTP_ERR_PROTOCOL;
                    return p->error;
                }
                p->line_len = 0;
                if (chunk_sz == 0) {
                    p->state = NET_HTTP_PARSE_BODY_TRAILERS;
                } else {
                    if (chunk_sz > (u64)p->max_body_bytes || (u64)p->response.body_size + chunk_sz > (u64)p->max_body_bytes) {
                        p->state = NET_HTTP_PARSE_ERROR;
                        p->error = NET_HTTP_ERR_RESPONSE_TOO_LARGE;
                        return p->error;
                    }
                    p->chunk_bytes_remaining = chunk_sz;
                    p->state = NET_HTTP_PARSE_BODY_CHUNK_DATA;
                }
            } else {
                if (p->line_len + 1U >= sizeof(p->line_buf)) {
                    p->state = NET_HTTP_PARSE_ERROR;
                    p->error = NET_HTTP_ERR_PROTOCOL;
                    return p->error;
                }
                p->line_buf[p->line_len++] = c;
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_CHUNK_DATA) {
            u32 avail = size - pos;
            u32 take = ((u64)avail > p->chunk_bytes_remaining) ? (u32)p->chunk_bytes_remaining : avail;
            if (!response_append_body(p, bytes + pos, take)) return p->error;
            pos += take;
            p->chunk_bytes_remaining -= take;
            if (p->chunk_bytes_remaining == 0) {
                p->crlf_expect_lf = false;
                p->state = NET_HTTP_PARSE_BODY_CHUNK_CRLF;
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_CHUNK_CRLF) {
            char c = (char)bytes[pos++];
            if (!p->crlf_expect_lf) {
                if (c == '\r') {
                    p->crlf_expect_lf = true;
                } else if (c == '\n') {
                    p->state = NET_HTTP_PARSE_BODY_CHUNK_SIZE;
                } else {
                    p->state = NET_HTTP_PARSE_ERROR;
                    p->error = NET_HTTP_ERR_PROTOCOL;
                    return p->error;
                }
            } else {
                if (c != '\n') {
                    p->state = NET_HTTP_PARSE_ERROR;
                    p->error = NET_HTTP_ERR_PROTOCOL;
                    return p->error;
                }
                p->state = NET_HTTP_PARSE_BODY_CHUNK_SIZE;
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_TRAILERS) {
            char c = (char)bytes[pos++];
            if (c == '\n') {
                u32 llen = p->line_len;
                if (llen > 0 && p->line_buf[llen - 1U] == '\r') llen--;
                p->line_len = 0;
                if (llen == 0) {
                    p->state = NET_HTTP_PARSE_DONE;
                    return NET_HTTP_OK;
                }
            } else {
                if (p->line_len + 1U >= sizeof(p->line_buf)) {
                    // Skip overly long trailer line cleanly by keeping a sentinel char.
                    p->line_buf[0] = 'x';
                    p->line_len = 1U;
                } else {
                    p->line_buf[p->line_len++] = c;
                }
            }
        } else if (p->state == NET_HTTP_PARSE_BODY_EOF) {
            u32 avail = size - pos;
            if (!response_append_body(p, bytes + pos, avail)) return p->error;
            pos += avail;
        } else {
            break;
        }
    }

    return NET_HTTP_PENDING;
}

NET_HTTP_STATUS net_http_parser_finish_eof(NET_HTTP_PARSER* p) {
    if (!p) return NET_HTTP_ERR_INVALID;
    if (p->state == NET_HTTP_PARSE_DONE) return NET_HTTP_OK;
    if (p->state == NET_HTTP_PARSE_ERROR) return p->error;
    if (p->state == NET_HTTP_PARSE_BODY_EOF) {
        p->state = NET_HTTP_PARSE_DONE;
        return NET_HTTP_OK;
    }
    p->state = NET_HTTP_PARSE_ERROR;
    p->error = NET_HTTP_ERR_PROTOCOL;
    return p->error;
}

b8 net_http_parser_take_response(NET_HTTP_PARSER* p, NET_HTTP_RESPONSE* out_response) {
    if (out_response) *out_response = (NET_HTTP_RESPONSE){0};
    if (!p || !out_response) return false;
    *out_response = p->response;
    memset(&p->response, 0, sizeof(p->response));
    return true;
}

// ---------------------------------------------------------------------------
// Platform async HTTP client backends
// ---------------------------------------------------------------------------

#if defined(YPLATFORM_WEB)

#include <emscripten.h>

EM_JS(int, js_net_http_start, (
    const char* method_str,
    const char* url,
    u32 url_len,
    const char* headers_json,
    u32 headers_json_len,
    const void* body,
    u32 body_len,
    u32 timeout_ms,
    u32 max_response_bytes), {
    if (!Module.netHttp) return 0;
    return Module.netHttp.start(UTF8ToString(method_str), url, url_len, headers_json, headers_json_len, body, body_len, timeout_ms, max_response_bytes);
})
EM_JS(void, js_net_http_cancel, (int js_id), {
    if (Module.netHttp) Module.netHttp.cancel(js_id);
})
EM_JS(int, js_net_http_status, (int js_id), {
    return Module.netHttp ? Module.netHttp.getStatus(js_id) : -12;
})
EM_JS(int, js_net_http_peek_completed, (u32* out_meta), {
    return Module.netHttp ? Module.netHttp.peekCompletedSizes(out_meta) : 0;
})
EM_JS(int, js_net_http_pop_completed, (char* headers_buf, u32 headers_cap, u8* body_buf, u32 body_cap), {
    return Module.netHttp ? Module.netHttp.popCompletedData(headers_buf, headers_cap, body_buf, body_cap) : 0;
})
EM_JS(void, js_net_http_destroy_all, (void), {
    if (Module.netHttp) Module.netHttp.destroyAll();
})

typedef struct WEB_HTTP_SLOT {
    int js_id;
    u32 generation;
    b8 occupied;
} WEB_HTTP_SLOT;

struct NET_HTTP_CLIENT {
    ALLOCATOR allocator;
    WEB_HTTP_SLOT* slots;
    u32 max_concurrent;
};

b8 net_http_is_available(void) { return true; }

NET_HTTP_CLIENT* net_http_client_create(const NET_HTTP_CLIENT_CONFIG* config) {
    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;
    u32 max_c = (config && config->max_concurrent_requests > 0) ? config->max_concurrent_requests : NET_HTTP_DEFAULT_MAX_CONCURRENT;
    NET_HTTP_CLIENT* c = (NET_HTTP_CLIENT*)allocator_allocate(&alloc, sizeof(NET_HTTP_CLIENT), 16, MEMORY_TAG_NET);
    if (!c) return 0;
    c->allocator = alloc;
    c->max_concurrent = max_c;
    c->slots = (WEB_HTTP_SLOT*)allocator_allocate(&alloc, (u64)max_c * sizeof(WEB_HTTP_SLOT), 8, MEMORY_TAG_NET);
    if (!c->slots) {
        allocator_free(&alloc, c, sizeof(NET_HTTP_CLIENT));
        return 0;
    }
    for (u32 i = 0; i < max_c; ++i) c->slots[i].generation = 1U;
    return c;
}

void net_http_client_destroy(NET_HTTP_CLIENT* client) {
    if (!client) return;
    js_net_http_destroy_all();
    ALLOCATOR alloc = client->allocator;
    allocator_free(&alloc, client->slots, (u64)client->max_concurrent * sizeof(WEB_HTTP_SLOT));
    allocator_free(&alloc, client, sizeof(NET_HTTP_CLIENT));
}

static b8 append_json_escaped(char* dst, u32 cap, u32* pos, const char* s) {
    if (!s) return true;
    for (; *s; ++s) {
        char c = *s;
        if (c == '"' || c == '\\') {
            if (*pos + 2U >= cap) return false;
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = c;
        } else if ((unsigned char)c >= 0x20U) {
            if (*pos + 1U >= cap) return false;
            dst[(*pos)++] = c;
        } else {
            return false;
        }
    }
    return true;
}

NET_HTTP_REQUEST_ID net_http_request(NET_HTTP_CLIENT* client, const NET_HTTP_REQUEST_DESC* desc) {
    if (!client || !desc || !desc->url) return NET_HTTP_REQUEST_ID_INVALID;
    NET_URL parsed;
    if (!net_http_parse_url(desc->url, &parsed)) return NET_HTTP_REQUEST_ID_INVALID;
    const char* method = http_method_str(desc->method);
    if (!method) return NET_HTTP_REQUEST_ID_INVALID;

    u32 slot_idx = UINT32_MAX;
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        if (!client->slots[i].occupied) { slot_idx = i; break; }
    }
    if (slot_idx == UINT32_MAX) return NET_HTTP_REQUEST_ID_INVALID;

    char headers_json[4096];
    u32 pos = 0;
    headers_json[pos++] = '{';
    for (u32 i = 0; i < desc->header_count; ++i) {
        if (!desc->headers[i].name) continue;
        if (pos > 1U && pos + 1U < sizeof(headers_json)) headers_json[pos++] = ',';
        if (pos + 2U >= sizeof(headers_json)) return NET_HTTP_REQUEST_ID_INVALID;
        headers_json[pos++] = '"';
        if (!append_json_escaped(headers_json, (u32)sizeof(headers_json) - 2U, &pos, desc->headers[i].name)) return NET_HTTP_REQUEST_ID_INVALID;
        if (pos + 3U >= sizeof(headers_json)) return NET_HTTP_REQUEST_ID_INVALID;
        headers_json[pos++] = '"';
        headers_json[pos++] = ':';
        headers_json[pos++] = '"';
        if (!append_json_escaped(headers_json, (u32)sizeof(headers_json) - 2U, &pos, desc->headers[i].value ? desc->headers[i].value : "")) return NET_HTTP_REQUEST_ID_INVALID;
        if (pos + 2U >= sizeof(headers_json)) return NET_HTTP_REQUEST_ID_INVALID;
        headers_json[pos++] = '"';
    }
    headers_json[pos++] = '}';
    headers_json[pos] = '\0';

    int js_id = js_net_http_start(
        method,
        desc->url, (u32)strlen(desc->url),
        headers_json, pos,
        desc->body, desc->body_size,
        desc->timeout_ms > 0 ? desc->timeout_ms : NET_HTTP_DEFAULT_TIMEOUT_MS,
        desc->max_response_bytes > 0 ? desc->max_response_bytes : NET_HTTP_DEFAULT_MAX_BODY_BYTES);
    if (js_id <= 0) return NET_HTTP_REQUEST_ID_INVALID;

    client->slots[slot_idx].occupied = true;
    client->slots[slot_idx].js_id = js_id;
    return (NET_HTTP_REQUEST_ID){slot_idx, client->slots[slot_idx].generation};
}

void net_http_cancel(NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    if (!client || !net_http_request_id_is_valid(req_id) || req_id.index >= client->max_concurrent) return;
    WEB_HTTP_SLOT* s = &client->slots[req_id.index];
    if (!s->occupied || s->generation != req_id.generation) return;
    js_net_http_cancel(s->js_id);
}

NET_HTTP_STATUS net_http_request_status(const NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    if (!client || !net_http_request_id_is_valid(req_id) || req_id.index >= client->max_concurrent) return NET_HTTP_ERR_INVALID;
    const WEB_HTTP_SLOT* s = &client->slots[req_id.index];
    if (!s->occupied || s->generation != req_id.generation) return NET_HTTP_ERR_INVALID;
    return (NET_HTTP_STATUS)js_net_http_status(s->js_id);
}

void net_http_poll(NET_HTTP_CLIENT* client) { (void)client; }

static void parse_web_header_lines(NET_HTTP_RESPONSE* resp, const char* raw, u32 len) {
    if (!raw || len == 0) return;
    u32 count = 0;
    for (u32 i = 0; i < len; ++i) {
        if (raw[i] == '\n') count++;
    }
    if (count == 0) return;
    u32 arr_bytes = count * (u32)sizeof(NET_HTTP_RESPONSE_HEADER);
    resp->headers = (NET_HTTP_RESPONSE_HEADER*)allocator_allocate(&resp->allocator, arr_bytes, 8, MEMORY_TAG_NET);
    if (!resp->headers) return;
    resp->header_alloc_bytes = arr_bytes;

    u32 pos = 0;
    u32 idx = 0;
    while (pos < len && idx < count) {
        const char* nl = memchr(raw + pos, '\n', len - pos);
        if (!nl) break;
        u32 llen = (u32)(nl - (raw + pos));
        if (llen > 0 && raw[pos + llen - 1U] == '\r') llen--;
        const char* colon = memchr(raw + pos, ':', llen);
        if (colon) {
            u32 nlen = (u32)(colon - (raw + pos));
            const char* vs = colon + 1;
            const char* ve = raw + pos + llen;
            while (vs < ve && (*vs == ' ' || *vs == '\t')) ++vs;
            u32 vlen = (u32)(ve - vs);
            char* nc = (char*)allocator_allocate(&resp->allocator, nlen + 1U, 1, MEMORY_TAG_NET);
            char* vc = (char*)allocator_allocate(&resp->allocator, vlen + 1U, 1, MEMORY_TAG_NET);
            if (nc && vc) {
                memcpy(nc, raw + pos, nlen);
                nc[nlen] = '\0';
                if (vlen > 0) memcpy(vc, vs, vlen);
                vc[vlen] = '\0';
                resp->headers[idx].name = nc;
                resp->headers[idx].value = vc;
                resp->headers[idx].name_len = nlen;
                resp->headers[idx].value_len = vlen;
                idx++;
                resp->header_count = idx;
            } else {
                allocator_free(&resp->allocator, nc, nlen + 1U);
                allocator_free(&resp->allocator, vc, vlen + 1U);
            }
        }
        pos = (u32)((nl - raw) + 1);
    }
}

b8 net_http_poll_response(NET_HTTP_CLIENT* client, NET_HTTP_RESPONSE* out_response) {
    if (out_response) *out_response = (NET_HTTP_RESPONSE){0};
    if (!client || !out_response) return false;
    u32 meta[5] = {0};
    if (!js_net_http_peek_completed(meta)) return false;

    int js_id = (int)meta[0];
    NET_HTTP_STATUS status = (NET_HTTP_STATUS)(i32)meta[1];
    i32 http_code = (i32)meta[2];
    u32 headers_len = meta[3];
    u32 body_len = meta[4];

    char* raw_hdrs = headers_len > 0 ? (char*)allocator_allocate(&client->allocator, headers_len + 1U, 1, MEMORY_TAG_NET) : 0;
    u8* body = (u8*)allocator_allocate(&client->allocator, body_len + 1U, 8, MEMORY_TAG_NET);
    js_net_http_pop_completed(raw_hdrs, headers_len, body, body_len);

    NET_HTTP_REQUEST_ID req_id = NET_HTTP_REQUEST_ID_INVALID;
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        if (client->slots[i].occupied && client->slots[i].js_id == js_id) {
            req_id = (NET_HTTP_REQUEST_ID){i, client->slots[i].generation};
            client->slots[i].occupied = false;
            client->slots[i].js_id = 0;
            client->slots[i].generation = (client->slots[i].generation == UINT32_MAX) ? 1U : client->slots[i].generation + 1U;
            break;
        }
    }

    out_response->request_id = req_id;
    out_response->status = status;
    out_response->http_status_code = http_code;
    out_response->allocator = client->allocator;
    if (body) {
        body[body_len] = '\0';
        out_response->body = body;
        out_response->body_size = body_len;
        out_response->body_capacity = body_len + 1U;
    }
    if (raw_hdrs) {
        raw_hdrs[headers_len] = '\0';
        parse_web_header_lines(out_response, raw_hdrs, headers_len);
        allocator_free(&client->allocator, raw_hdrs, headers_len + 1U);
    }
    return true;
}

#else  // Native async HTTP/HTTPS client (job_system Background/I/O pool + cooperative fallback)

#include "core/clock.h"
#include "core/ymutex.h"
#include "platform/platform.h"
#include "systems/job_system.h"

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include <stdatomic.h>
#define HTTP_ATOMIC_U32 _Atomic u32
#define http_atomic_load(p) atomic_load_explicit((p), memory_order_acquire)
#define http_atomic_store(p, v) atomic_store_explicit((p), (v), memory_order_release)
#else
#define HTTP_ATOMIC_U32 u32
#define http_atomic_load(p) (*(p))
#define http_atomic_store(p, v) (*(p) = (v))
#endif

typedef enum HTTP_IO_STATE {
    HTTP_IO_IDLE = 0,
    HTTP_IO_RESOLVE = 1,
    HTTP_IO_CONNECTING = 2,
    HTTP_IO_TLS_HANDSHAKE = 3,
    HTTP_IO_SENDING = 4,
    HTTP_IO_RECEIVING = 5,
    HTTP_IO_DONE = 6,
} HTTP_IO_STATE;

typedef struct HTTP_SLOT {
    NET_HTTP_CLIENT* client;
    u32 index;
    u32 generation;
    b8 occupied;
    b8 runs_on_worker;
    HTTP_ATOMIC_U32 cancel_requested;
    HTTP_ATOMIC_U32 status;
    HTTP_IO_STATE io_state;

    NET_URL url;
    u32 timeout_ms;
    f64 deadline_s;
    NET_TLS_VERIFY_MODE tls_verify_mode;
    char* ca_pem;
    u32 ca_pem_size;
    char* ca_file_path;
    u32 ca_file_path_cap;
    b8 has_pin;
    u8 pinned_sha256[32];

    u8* req_buf;
    u32 req_size;
    u32 req_sent;

    NET_ADDRESS addrs[8];
    u32 addr_count;
    u32 addr_index;

    NET_TCP_SOCKET sock;
    NET_TLS_SESSION* tls;
    NET_HTTP_PARSER parser;
    b8 parser_ready;
    b8 close_after;
} HTTP_SLOT;

struct NET_HTTP_CLIENT {
    ALLOCATOR allocator;
    u32 max_concurrent;
    u32 job_owner_tag;
    HTTP_SLOT* slots;
    NET_HTTP_RESPONSE* completed;
    u32 completed_head;
    u32 completed_tail;
    u32 completed_count;
    YMUTEX mutex;
    b8 mutex_ready;
    YJOB_COUNTER active_jobs;
};

static f64 http_now_s(void) {
    return platform_get_absolute_time();
}

b8 net_http_is_available(void) { return true; }

static void http_slot_cleanup_io(HTTP_SLOT* s) {
    if (s->tls) {
        net_tls_session_destroy(s->tls);
        s->tls = 0;
    }
    if (net_tcp_is_open(&s->sock)) {
        net_tcp_close(&s->sock);
    }
}

static void http_slot_free_request_buffers(HTTP_SLOT* s, const ALLOCATOR* alloc) {
    if (s->req_buf) {
        allocator_free(alloc, s->req_buf, s->req_size);
        s->req_buf = 0;
        s->req_size = 0;
    }
    if (s->ca_pem) {
        allocator_free(alloc, s->ca_pem, s->ca_pem_size);
        s->ca_pem = 0;
        s->ca_pem_size = 0;
    }
    if (s->ca_file_path) {
        allocator_free(alloc, s->ca_file_path, s->ca_file_path_cap);
        s->ca_file_path = 0;
        s->ca_file_path_cap = 0;
    }
    if (s->parser_ready) {
        net_http_parser_destroy(&s->parser);
        s->parser_ready = false;
    }
}

static void http_slot_finish(HTTP_SLOT* s, NET_HTTP_STATUS final_status) {
    NET_HTTP_CLIENT* c = s->client;
    http_slot_cleanup_io(s);

    NET_HTTP_RESPONSE resp = {0};
    if (s->parser_ready && net_http_parser_take_response(&s->parser, &resp)) {
        // Ownership transferred.
    } else {
        resp.allocator = c->allocator;
    }
    resp.request_id = (NET_HTTP_REQUEST_ID){s->index, s->generation};
    resp.status = final_status;
    http_slot_free_request_buffers(s, &c->allocator);
    s->io_state = HTTP_IO_DONE;
    http_atomic_store(&s->status, (u32)(i32)final_status);

    if (c->mutex_ready) ymutex_lock(&c->mutex);
    if (c->completed_count < c->max_concurrent) {
        c->completed[c->completed_tail] = resp;
        c->completed_tail = (c->completed_tail + 1U) % c->max_concurrent;
        c->completed_count++;
    } else {
        net_http_response_destroy(&resp);
    }
    s->occupied = false;
    s->runs_on_worker = false;
    s->generation = (s->generation == UINT32_MAX) ? 1U : s->generation + 1U;
    if (c->mutex_ready) ymutex_unlock(&c->mutex);
}

static b8 http_slot_step(HTTP_SLOT* s, b8 allow_wait) {
    if (http_atomic_load(&s->cancel_requested)) {
        http_slot_finish(s, NET_HTTP_CANCELLED);
        return true;
    }
    f64 now = http_now_s();
    if (now >= s->deadline_s) {
        http_slot_finish(s, NET_HTTP_ERR_TIMEOUT);
        return true;
    }

    switch (s->io_state) {
        case HTTP_IO_RESOLVE: {
            u32 count = 0;
            NET_SOCKET_RESULT rr = net_resolve_host(s->url.host, s->url.port, s->addrs, 8U, &count);
            if (rr != NET_SOCKET_OK || count == 0) {
                http_slot_finish(s, NET_HTTP_ERR_DNS);
                return true;
            }
            s->addr_count = count;
            s->addr_index = 0;
            NET_SOCKET_RESULT cr = net_tcp_connect_begin(&s->addrs[0], &s->sock);
            if (cr == NET_SOCKET_OK) {
                s->io_state = s->url.is_tls ? HTTP_IO_TLS_HANDSHAKE : HTTP_IO_SENDING;
            } else if (cr == NET_SOCKET_IN_PROGRESS) {
                s->io_state = HTTP_IO_CONNECTING;
            } else {
                http_slot_finish(s, NET_HTTP_ERR_CONNECT);
                return true;
            }
            break;
        }
        case HTTP_IO_CONNECTING: {
            NET_SOCKET_RESULT cr = net_tcp_connect_poll(&s->sock);
            if (cr == NET_SOCKET_IN_PROGRESS) {
                if (allow_wait) (void)net_tcp_wait(&s->sock, false, true, 15U);
                return false;
            }
            if (cr != NET_SOCKET_OK) {
                http_slot_cleanup_io(s);
                s->addr_index++;
                if (s->addr_index < s->addr_count) {
                    NET_SOCKET_RESULT nr = net_tcp_connect_begin(&s->addrs[s->addr_index], &s->sock);
                    if (nr == NET_SOCKET_OK) {
                        s->io_state = s->url.is_tls ? HTTP_IO_TLS_HANDSHAKE : HTTP_IO_SENDING;
                        return false;
                    } else if (nr == NET_SOCKET_IN_PROGRESS) {
                        return false;
                    }
                }
                http_slot_finish(s, NET_HTTP_ERR_CONNECT);
                return true;
            }
            s->io_state = s->url.is_tls ? HTTP_IO_TLS_HANDSHAKE : HTTP_IO_SENDING;
            break;
        }
        case HTTP_IO_TLS_HANDSHAKE: {
            if (!s->tls) {
                NET_TLS_CLIENT_CONFIG tcfg = {0};
                tcfg.server_name = s->url.host;
                tcfg.verify_mode = s->tls_verify_mode;
                tcfg.ca_pem = s->ca_pem;
                tcfg.ca_pem_size = s->ca_pem_size;
                tcfg.ca_file_path = s->ca_file_path;
                tcfg.pinned_cert_sha256 = s->has_pin ? s->pinned_sha256 : 0;
                tcfg.allocator = s->client->allocator;
                NET_TLS_RESULT terr = NET_TLS_OK;
                s->tls = net_tls_client_create(&s->sock, &tcfg, &terr);
                if (!s->tls) {
                    http_slot_finish(s, terr == NET_TLS_ERR_CERT_VERIFY ? NET_HTTP_ERR_CERT_VERIFY : NET_HTTP_ERR_TLS);
                    return true;
                }
            }
            NET_TLS_RESULT hr = net_tls_handshake_step(s->tls);
            if (hr == NET_TLS_OK) {
                s->io_state = HTTP_IO_SENDING;
                return false;
            }
            if (hr == NET_TLS_WANT_READ || hr == NET_TLS_WANT_WRITE) {
                if (allow_wait) (void)net_tcp_wait(&s->sock, hr == NET_TLS_WANT_READ, hr == NET_TLS_WANT_WRITE, 15U);
                return false;
            }
            http_slot_finish(s, hr == NET_TLS_ERR_CERT_VERIFY ? NET_HTTP_ERR_CERT_VERIFY : NET_HTTP_ERR_TLS);
            return true;
        }
        case HTTP_IO_SENDING: {
            while (s->req_sent < s->req_size) {
                u32 sent = 0;
                if (s->tls) {
                    NET_TLS_RESULT sr = net_tls_send(s->tls, s->req_buf + s->req_sent, s->req_size - s->req_sent, &sent);
                    if (sr == NET_TLS_WANT_READ || sr == NET_TLS_WANT_WRITE) {
                        if (allow_wait) (void)net_tcp_wait(&s->sock, sr == NET_TLS_WANT_READ, sr == NET_TLS_WANT_WRITE, 15U);
                        return false;
                    }
                    if (sr != NET_TLS_OK) {
                        http_slot_finish(s, NET_HTTP_ERR_IO);
                        return true;
                    }
                } else {
                    NET_SOCKET_RESULT sr = net_tcp_send(&s->sock, s->req_buf + s->req_sent, s->req_size - s->req_sent, &sent);
                    if (sr == NET_SOCKET_WOULD_BLOCK) {
                        if (allow_wait) (void)net_tcp_wait(&s->sock, false, true, 15U);
                        return false;
                    }
                    if (sr != NET_SOCKET_OK) {
                        http_slot_finish(s, NET_HTTP_ERR_IO);
                        return true;
                    }
                }
                s->req_sent += sent;
            }
            s->io_state = HTTP_IO_RECEIVING;
            break;
        }
        case HTTP_IO_RECEIVING: {
            u8 buf[4096];
            for (u32 iter = 0; iter < 16U; ++iter) {
                u32 recvd = 0;
                b8 eof = false;
                if (s->tls) {
                    NET_TLS_RESULT rr = net_tls_recv(s->tls, buf, sizeof(buf), &recvd);
                    if (rr == NET_TLS_WANT_READ || rr == NET_TLS_WANT_WRITE) {
                        if (allow_wait && net_tls_pending_bytes(s->tls) == 0) {
                            (void)net_tcp_wait(&s->sock, rr == NET_TLS_WANT_READ, rr == NET_TLS_WANT_WRITE, 15U);
                        }
                        return false;
                    }
                    if (rr == NET_TLS_CLOSED) {
                        eof = true;
                    } else if (rr != NET_TLS_OK) {
                        http_slot_finish(s, NET_HTTP_ERR_IO);
                        return true;
                    }
                } else {
                    NET_SOCKET_RESULT rr = net_tcp_recv(&s->sock, buf, sizeof(buf), &recvd);
                    if (rr == NET_SOCKET_WOULD_BLOCK) {
                        if (allow_wait) (void)net_tcp_wait(&s->sock, true, false, 15U);
                        return false;
                    }
                    if (rr == NET_SOCKET_CLOSED) {
                        eof = true;
                    } else if (rr != NET_SOCKET_OK) {
                        http_slot_finish(s, NET_HTTP_ERR_IO);
                        return true;
                    }
                }

                if (eof) {
                    NET_HTTP_STATUS st = net_http_parser_finish_eof(&s->parser);
                    http_slot_finish(s, st);
                    return true;
                }
                if (recvd > 0) {
                    NET_HTTP_STATUS st = net_http_parser_feed(&s->parser, buf, recvd);
                    if (st == NET_HTTP_OK) {
                        http_slot_finish(s, NET_HTTP_OK);
                        return true;
                    }
                    if (st < 0) {
                        http_slot_finish(s, st);
                        return true;
                    }
                }
                if (http_atomic_load(&s->cancel_requested)) {
                    http_slot_finish(s, NET_HTTP_CANCELLED);
                    return true;
                }
            }
            break;
        }
        default:
            return true;
    }
    return false;
}

static void http_io_worker_job(void* ctx, u32 worker_index) {
    (void)worker_index;
    HTTP_SLOT* s = (HTTP_SLOT*)ctx;
    while (!http_slot_step(s, true)) {
    }
}

NET_HTTP_CLIENT* net_http_client_create(const NET_HTTP_CLIENT_CONFIG* config) {
    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;
    u32 max_c = (config && config->max_concurrent_requests > 0) ? config->max_concurrent_requests : NET_HTTP_DEFAULT_MAX_CONCURRENT;

    NET_HTTP_CLIENT* c = (NET_HTTP_CLIENT*)allocator_allocate(&alloc, sizeof(NET_HTTP_CLIENT), 16, MEMORY_TAG_NET);
    if (!c) return 0;
    c->allocator = alloc;
    c->max_concurrent = max_c;
    c->job_owner_tag = config ? config->job_owner_tag : 0;
    job_counter_init(&c->active_jobs);

    c->slots = (HTTP_SLOT*)allocator_allocate(&alloc, (u64)max_c * sizeof(HTTP_SLOT), 16, MEMORY_TAG_NET);
    c->completed = (NET_HTTP_RESPONSE*)allocator_allocate(&alloc, (u64)max_c * sizeof(NET_HTTP_RESPONSE), 16, MEMORY_TAG_NET);
    if (!c->slots || !c->completed || !ymutex_create(&c->mutex)) {
        if (c->slots) allocator_free(&alloc, c->slots, (u64)max_c * sizeof(HTTP_SLOT));
        if (c->completed) allocator_free(&alloc, c->completed, (u64)max_c * sizeof(NET_HTTP_RESPONSE));
        allocator_free(&alloc, c, sizeof(NET_HTTP_CLIENT));
        return 0;
    }
    c->mutex_ready = true;
    for (u32 i = 0; i < max_c; ++i) {
        c->slots[i].client = c;
        c->slots[i].index = i;
        c->slots[i].generation = 1U;
        c->slots[i].sock.handle = NET_SOCKET_INVALID_HANDLE;
    }
    return c;
}

void net_http_client_destroy(NET_HTTP_CLIENT* client) {
    if (!client) return;

    // Request cancellation on all active slots first so I/O workers exit promptly.
    ymutex_lock(&client->mutex);
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        if (client->slots[i].occupied) {
            http_atomic_store(&client->slots[i].cancel_requested, 1U);
        }
    }
    ymutex_unlock(&client->mutex);

    job_counter_wait(&client->active_jobs);

    // Clean up any poll-driven slots that were not running on workers.
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        if (client->slots[i].occupied) {
            http_slot_cleanup_io(&client->slots[i]);
            http_slot_free_request_buffers(&client->slots[i], &client->allocator);
            client->slots[i].occupied = false;
        }
    }

    // Drain any unpolled responses.
    NET_HTTP_RESPONSE resp;
    while (net_http_poll_response(client, &resp)) {
        net_http_response_destroy(&resp);
    }

    if (client->mutex_ready) {
        ymutex_destroy(&client->mutex);
        client->mutex_ready = false;
    }
    ALLOCATOR alloc = client->allocator;
    allocator_free(&alloc, client->slots, (u64)client->max_concurrent * sizeof(HTTP_SLOT));
    allocator_free(&alloc, client->completed, (u64)client->max_concurrent * sizeof(NET_HTTP_RESPONSE));
    allocator_free(&alloc, client, sizeof(NET_HTTP_CLIENT));
}

NET_HTTP_REQUEST_ID net_http_request(NET_HTTP_CLIENT* client, const NET_HTTP_REQUEST_DESC* desc) {
    if (!client || !desc || !desc->url) return NET_HTTP_REQUEST_ID_INVALID;
    NET_URL parsed;
    if (!net_http_parse_url(desc->url, &parsed)) return NET_HTTP_REQUEST_ID_INVALID;

    // Compute upper bound for serialized request buffer.
    u32 est = (u32)strlen(parsed.path) + (u32)strlen(parsed.host) + 256U + desc->body_size;
    for (u32 i = 0; i < desc->header_count; ++i) {
        if (desc->headers[i].name) est += (u32)strlen(desc->headers[i].name);
        if (desc->headers[i].value) est += (u32)strlen(desc->headers[i].value);
        est += 8U;
    }

    ymutex_lock(&client->mutex);
    HTTP_SLOT* s = 0;
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        if (!client->slots[i].occupied) {
            s = &client->slots[i];
            break;
        }
    }
    if (!s) {
        ymutex_unlock(&client->mutex);
        return NET_HTTP_REQUEST_ID_INVALID;
    }

    s->occupied = true;
    s->url = parsed;
    s->timeout_ms = desc->timeout_ms > 0 ? desc->timeout_ms : NET_HTTP_DEFAULT_TIMEOUT_MS;
    s->deadline_s = http_now_s() + (f64)s->timeout_ms * 0.001;
    s->tls_verify_mode = desc->tls_verify_mode;
    s->has_pin = desc->pinned_cert_sha256 != 0;
    if (s->has_pin) memcpy(s->pinned_sha256, desc->pinned_cert_sha256, 32);
    s->req_sent = 0;
    s->addr_count = 0;
    s->addr_index = 0;
    s->sock = (NET_TCP_SOCKET){0};
    s->sock.handle = NET_SOCKET_INVALID_HANDLE;
    s->tls = 0;
    http_atomic_store(&s->cancel_requested, 0U);
    http_atomic_store(&s->status, (u32)NET_HTTP_PENDING);
    s->io_state = HTTP_IO_RESOLVE;
    NET_HTTP_REQUEST_ID id = {s->index, s->generation};
    ymutex_unlock(&client->mutex);

    u8* req_buf = (u8*)allocator_allocate(&client->allocator, est, 8, MEMORY_TAG_NET);
    u32 req_size = 0;
    if (!req_buf || net_http_serialize_request(desc, &parsed, (char*)req_buf, est, &req_size) != NET_HTTP_OK) {
        if (req_buf) allocator_free(&client->allocator, req_buf, est);
        ymutex_lock(&client->mutex);
        s->occupied = false;
        s->generation = (s->generation == UINT32_MAX) ? 1U : s->generation + 1U;
        ymutex_unlock(&client->mutex);
        return NET_HTTP_REQUEST_ID_INVALID;
    }
    // Shrink or record exact allocation size for clean free.
    if (req_size < est) {
        u8* shrunk = (u8*)allocator_reallocate(&client->allocator, req_buf, est, req_size, 8, MEMORY_TAG_NET);
        if (shrunk) {
            req_buf = shrunk;
        } else {
            // Keep est via copy? Just store exact size by keeping a tiny allocation match:
            u8* exact = (u8*)allocator_allocate(&client->allocator, req_size, 8, MEMORY_TAG_NET);
            if (!exact) {
                allocator_free(&client->allocator, req_buf, est);
                ymutex_lock(&client->mutex);
                s->occupied = false;
                s->generation = (s->generation == UINT32_MAX) ? 1U : s->generation + 1U;
                ymutex_unlock(&client->mutex);
                return NET_HTTP_REQUEST_ID_INVALID;
            }
            memcpy(exact, req_buf, req_size);
            allocator_free(&client->allocator, req_buf, est);
            req_buf = exact;
        }
    }
    s->req_buf = req_buf;
    s->req_size = req_size;

    if (desc->ca_pem && (desc->ca_pem_size > 0 || desc->ca_pem[0] != '\0')) {
        u32 clen = desc->ca_pem_size > 0 ? desc->ca_pem_size : (u32)strlen(desc->ca_pem);
        s->ca_pem = (char*)allocator_allocate(&client->allocator, clen + 1U, 1, MEMORY_TAG_NET);
        if (!s->ca_pem) goto alloc_fail;
        memcpy(s->ca_pem, desc->ca_pem, clen);
        s->ca_pem[clen] = '\0';
        s->ca_pem_size = clen + 1U;
    }
    if (desc->ca_file_path && desc->ca_file_path[0] != '\0') {
        u32 plen = (u32)strlen(desc->ca_file_path) + 1U;
        s->ca_file_path = (char*)allocator_allocate(&client->allocator, plen, 1, MEMORY_TAG_NET);
        if (!s->ca_file_path) goto alloc_fail;
        memcpy(s->ca_file_path, desc->ca_file_path, plen);
        s->ca_file_path_cap = plen;
    }
    if (!net_http_parser_init(&s->parser, &client->allocator, desc->max_header_bytes, desc->max_response_bytes, desc->method == NET_HTTP_HEAD)) {
        goto alloc_fail;
    }
    s->parser_ready = true;

    if (job_system_io_worker_count() > 0) {
        ymutex_lock(&client->mutex);
        s->runs_on_worker = true;
        ymutex_unlock(&client->mutex);
        job_dispatch_io(http_io_worker_job, s, &client->active_jobs, client->job_owner_tag);
    } else {
        ymutex_lock(&client->mutex);
        s->runs_on_worker = false;
        ymutex_unlock(&client->mutex);
    }
    return id;

alloc_fail:
    http_slot_free_request_buffers(s, &client->allocator);
    ymutex_lock(&client->mutex);
    s->occupied = false;
    s->generation = (s->generation == UINT32_MAX) ? 1U : s->generation + 1U;
    ymutex_unlock(&client->mutex);
    return NET_HTTP_REQUEST_ID_INVALID;
}

void net_http_cancel(NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    if (!client || !net_http_request_id_is_valid(req_id) || req_id.index >= client->max_concurrent) return;
    ymutex_lock(&client->mutex);
    HTTP_SLOT* s = &client->slots[req_id.index];
    if (s->occupied && s->generation == req_id.generation) {
        http_atomic_store(&s->cancel_requested, 1U);
    }
    ymutex_unlock(&client->mutex);
}

NET_HTTP_STATUS net_http_request_status(const NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id) {
    if (!client || !net_http_request_id_is_valid(req_id) || req_id.index >= client->max_concurrent) return NET_HTTP_ERR_INVALID;
    NET_HTTP_CLIENT* mut = (NET_HTTP_CLIENT*)client;
    ymutex_lock(&mut->mutex);
    const HTTP_SLOT* s = &mut->slots[req_id.index];
    NET_HTTP_STATUS st = (s->occupied && s->generation == req_id.generation)
        ? (NET_HTTP_STATUS)(i32)http_atomic_load(&s->status)
        : NET_HTTP_ERR_INVALID;
    ymutex_unlock(&mut->mutex);
    return st;
}

void net_http_poll(NET_HTTP_CLIENT* client) {
    if (!client) return;
    for (u32 i = 0; i < client->max_concurrent; ++i) {
        HTTP_SLOT* s = &client->slots[i];
        ymutex_lock(&client->mutex);
        b8 should_step = (s->occupied && !s->runs_on_worker && s->io_state != HTTP_IO_DONE);
        ymutex_unlock(&client->mutex);
        if (should_step) {
            http_slot_step(s, false);
        }
    }
}

b8 net_http_poll_response(NET_HTTP_CLIENT* client, NET_HTTP_RESPONSE* out_response) {
    if (out_response) *out_response = (NET_HTTP_RESPONSE){0};
    if (!client || !out_response) return false;
    b8 got = false;
    ymutex_lock(&client->mutex);
    if (client->completed_count > 0) {
        *out_response = client->completed[client->completed_head];
        memset(&client->completed[client->completed_head], 0, sizeof(NET_HTTP_RESPONSE));
        client->completed_head = (client->completed_head + 1U) % client->max_concurrent;
        client->completed_count--;
        got = true;
    }
    ymutex_unlock(&client->mutex);
    return got;
}

#endif  // Native backend
#endif  // !YNET_DISABLED
