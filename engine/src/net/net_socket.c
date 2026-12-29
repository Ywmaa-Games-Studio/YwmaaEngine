#include "net/net_socket.h"

#ifdef YNET_DISABLED

b8 net_is_available(void) { return false; }
b8 net_sockets_available(void) { return false; }
b8 net_socket_system_init(void) { return false; }
void net_socket_system_shutdown(void) {}

b8 net_address_is_valid(const NET_ADDRESS* addr) {
    (void)addr;
    return false;
}

NET_ADDRESS net_address_ipv4(u8 a, u8 b, u8 c, u8 d, u16 port) {
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    (void)port;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_address_any_v4(u16 port) {
    (void)port;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_address_any_v6(u16 port) {
    (void)port;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_address_loopback_v4(u16 port) {
    (void)port;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_address_loopback_v6(u16 port) {
    (void)port;
    return (NET_ADDRESS){0};
}

b8 net_address_is_ipv4_mapped_v6(const NET_ADDRESS* addr) {
    (void)addr;
    return false;
}

NET_ADDRESS net_address_normalize(NET_ADDRESS addr) {
    (void)addr;
    return (NET_ADDRESS){0};
}

b8 net_address_equals(const NET_ADDRESS* a, const NET_ADDRESS* b) {
    (void)a;
    (void)b;
    return false;
}

u64 net_address_hash(const NET_ADDRESS* addr) {
    (void)addr;
    return 0;
}

b8 net_address_parse(const char* str, NET_ADDRESS* out_addr) {
    (void)str;
    if (out_addr) *out_addr = (NET_ADDRESS){0};
    return false;
}

b8 net_address_format(const NET_ADDRESS* addr, char* out_buf, u32 out_capacity) {
    (void)addr;
    if (out_buf && out_capacity > 0) out_buf[0] = '\0';
    return false;
}

NET_SOCKET_RESULT net_socket_open(const NET_SOCKET_CONFIG* config, NET_SOCKET* out_socket) {
    (void)config;
    if (out_socket) {
        *out_socket = (NET_SOCKET){0};
        out_socket->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

void net_socket_close(NET_SOCKET* sock) {
    if (sock) {
        *sock = (NET_SOCKET){0};
        sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
}

b8 net_socket_is_open(const NET_SOCKET* sock) {
    (void)sock;
    return false;
}

NET_ADDRESS net_socket_local_address(const NET_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

NET_SOCKET_RESULT net_socket_send_to(NET_SOCKET* sock, const NET_ADDRESS* dest, const void* data, u32 size, u32* out_sent) {
    (void)sock;
    (void)dest;
    (void)data;
    (void)size;
    if (out_sent) *out_sent = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_socket_recv_from(NET_SOCKET* sock, void* out_data, u32 capacity, u32* out_size, NET_ADDRESS* out_from) {
    (void)sock;
    (void)out_data;
    (void)capacity;
    if (out_size) *out_size = 0;
    if (out_from) *out_from = (NET_ADDRESS){0};
    return NET_SOCKET_ERR_UNSUPPORTED;
}

b8 net_socket_wait_readable(NET_SOCKET* sock, u32 timeout_ms) {
    (void)sock;
    (void)timeout_ms;
    return false;
}

NET_SOCKET_RESULT net_resolve_host(const char* host, u16 port, NET_ADDRESS* out_addrs, u32 max_addrs, u32* out_count) {
    (void)host;
    (void)port;
    (void)out_addrs;
    (void)max_addrs;
    if (out_count) *out_count = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_connect_begin(const NET_ADDRESS* remote, NET_TCP_SOCKET* out_sock) {
    (void)remote;
    if (out_sock) {
        *out_sock = (NET_TCP_SOCKET){0};
        out_sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_connect_poll(NET_TCP_SOCKET* sock) {
    (void)sock;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_listen(const NET_ADDRESS* bind_addr, u32 backlog, b8 reuse_address, NET_TCP_SOCKET* out_listener) {
    (void)bind_addr;
    (void)backlog;
    (void)reuse_address;
    if (out_listener) {
        *out_listener = (NET_TCP_SOCKET){0};
        out_listener->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_accept(NET_TCP_SOCKET* listener, NET_TCP_SOCKET* out_client) {
    (void)listener;
    if (out_client) {
        *out_client = (NET_TCP_SOCKET){0};
        out_client->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_send(NET_TCP_SOCKET* sock, const void* data, u32 size, u32* out_sent) {
    (void)sock;
    (void)data;
    (void)size;
    if (out_sent) *out_sent = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_recv(NET_TCP_SOCKET* sock, void* out_data, u32 capacity, u32* out_received) {
    (void)sock;
    (void)out_data;
    (void)capacity;
    if (out_received) *out_received = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

void net_tcp_close(NET_TCP_SOCKET* sock) {
    if (sock) {
        *sock = (NET_TCP_SOCKET){0};
        sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
}

b8 net_tcp_is_open(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return false;
}

NET_ADDRESS net_tcp_local_address(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_tcp_remote_address(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

u32 net_tcp_wait(NET_TCP_SOCKET* sock, b8 want_read, b8 want_write, u32 timeout_ms) {
    (void)sock;
    (void)want_read;
    (void)want_write;
    (void)timeout_ms;
    return 0;
}

#else  // !YNET_DISABLED

#include <limits.h>
#include <stdio.h>
#include <string.h>

b8 net_is_available(void) { return true; }

// ---------------------------------------------------------------------------
// Pure-C NET_ADDRESS helpers (available on all non-disabled platforms, incl. Web)
// ---------------------------------------------------------------------------

b8 net_address_is_valid(const NET_ADDRESS* addr) {
    if (!addr) return false;
    return addr->family == NET_ADDR_IPV4 || addr->family == NET_ADDR_IPV6;
}

NET_ADDRESS net_address_ipv4(u8 a, u8 b, u8 c, u8 d, u16 port) {
    NET_ADDRESS out = {0};
    out.family = NET_ADDR_IPV4;
    out.port = port;
    out.bytes.ipv4[0] = a;
    out.bytes.ipv4[1] = b;
    out.bytes.ipv4[2] = c;
    out.bytes.ipv4[3] = d;
    return out;
}

NET_ADDRESS net_address_any_v4(u16 port) {
    return net_address_ipv4(0, 0, 0, 0, port);
}

NET_ADDRESS net_address_any_v6(u16 port) {
    NET_ADDRESS out = {0};
    out.family = NET_ADDR_IPV6;
    out.port = port;
    return out;
}

NET_ADDRESS net_address_loopback_v4(u16 port) {
    return net_address_ipv4(127, 0, 0, 1, port);
}

NET_ADDRESS net_address_loopback_v6(u16 port) {
    NET_ADDRESS out = {0};
    out.family = NET_ADDR_IPV6;
    out.port = port;
    out.bytes.ipv6[15] = 1;
    return out;
}

b8 net_address_is_ipv4_mapped_v6(const NET_ADDRESS* addr) {
    if (!addr || addr->family != NET_ADDR_IPV6) return false;
    for (u32 i = 0; i < 10U; ++i) {
        if (addr->bytes.ipv6[i] != 0) return false;
    }
    return addr->bytes.ipv6[10] == 0xFFU && addr->bytes.ipv6[11] == 0xFFU;
}

NET_ADDRESS net_address_normalize(NET_ADDRESS addr) {
    NET_ADDRESS out = {0};
    if (addr.family == NET_ADDR_IPV4) {
        out.family = NET_ADDR_IPV4;
        out.port = addr.port;
        memcpy(out.bytes.ipv4, addr.bytes.ipv4, 4);
    } else if (addr.family == NET_ADDR_IPV6) {
        if (net_address_is_ipv4_mapped_v6(&addr)) {
            out.family = NET_ADDR_IPV4;
            out.port = addr.port;
            memcpy(out.bytes.ipv4, &addr.bytes.ipv6[12], 4);
        } else {
            out.family = NET_ADDR_IPV6;
            out.port = addr.port;
            memcpy(out.bytes.ipv6, addr.bytes.ipv6, 16);
        }
    }
    return out;
}

b8 net_address_equals(const NET_ADDRESS* a, const NET_ADDRESS* b) {
    if (!a && !b) return true;
    if (!a || !b) return false;
    NET_ADDRESS na = net_address_normalize(*a);
    NET_ADDRESS nb = net_address_normalize(*b);
    if (na.family != nb.family || na.port != nb.port) return false;
    if (na.family == NET_ADDR_NONE) return true;
    if (na.family == NET_ADDR_IPV4) {
        return memcmp(na.bytes.ipv4, nb.bytes.ipv4, 4) == 0;
    }
    return memcmp(na.bytes.ipv6, nb.bytes.ipv6, 16) == 0;
}

u64 net_address_hash(const NET_ADDRESS* addr) {
    if (!addr) return 0;
    NET_ADDRESS n = net_address_normalize(*addr);
    if (n.family == NET_ADDR_NONE) return 0;

    u64 h = 14695981039346656037ULL;
    const u64 prime = 1099511628211ULL;

    h ^= (u64)n.family;
    h *= prime;
    h ^= (u64)(n.port & 0xFFU);
    h *= prime;
    h ^= (u64)((n.port >> 8) & 0xFFU);
    h *= prime;

    u32 byte_count = (n.family == NET_ADDR_IPV4) ? 4U : 16U;
    for (u32 i = 0; i < byte_count; ++i) {
        h ^= (u64)n.bytes.ipv6[i];
        h *= prime;
    }
    return h;
}

static b8 parse_port_exact(const char* s, u32 len, u16* out_port) {
    if (!s || len == 0 || len > 5U) return false;
    if (len > 1U && s[0] == '0') return false;
    u32 value = 0;
    for (u32 i = 0; i < len; ++i) {
        char c = s[i];
        if (c < '0' || c > '9') return false;
        value = value * 10U + (u32)(c - '0');
    }
    if (value > 65535U) return false;
    *out_port = (u16)value;
    return true;
}

static b8 parse_ipv4_exact(const char* s, u32 len, u8 out_bytes[4]) {
    if (!s || len < 7U || len > 15U) return false;
    u32 idx = 0;
    for (u32 octet = 0; octet < 4U; ++octet) {
        if (idx >= len) return false;
        u32 start = idx;
        u32 value = 0;
        while (idx < len && s[idx] >= '0' && s[idx] <= '9') {
            value = value * 10U + (u32)(s[idx] - '0');
            if (value > 255U) return false;
            ++idx;
        }
        u32 digits = idx - start;
        if (digits == 0 || digits > 3U) return false;
        if (digits > 1U && s[start] == '0') return false;  // Reject leading zeroes.
        out_bytes[octet] = (u8)value;
        if (octet < 3U) {
            if (idx >= len || s[idx] != '.') return false;
            ++idx;
        }
    }
    return idx == len;
}

static i32 hex_digit_value(char c) {
    if (c >= '0' && c <= '9') return (i32)(c - '0');
    if (c >= 'a' && c <= 'f') return (i32)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (i32)(c - 'A' + 10);
    return -1;
}

static b8 parse_ipv6_exact(const char* s, u32 len, u8 out_bytes[16]) {
    if (!s || len < 2U || len > 45U) return false;

    u16 head[8] = {0};
    u16 tail[8] = {0};
    u32 head_count = 0;
    u32 tail_count = 0;
    b8 seen_compress = false;
    u32 idx = 0;

    if (s[0] == ':') {
        if (len < 2U || s[1] != ':') return false;
        seen_compress = true;
        idx = 2U;
    }

    while (idx < len) {
        if (seen_compress && s[idx] == ':') return false;  // Multiple '::'.

        // Look ahead to check if this group is an embedded IPv4 tail.
        u32 seg_start = idx;
        b8 has_dot = false;
        while (idx < len && s[idx] != ':') {
            if (s[idx] == '.') has_dot = true;
            ++idx;
        }
        u32 seg_len = idx - seg_start;

        if (has_dot) {
            if (idx != len) return false;  // Embedded IPv4 must be at the end.
            u8 v4[4] = {0};
            if (!parse_ipv4_exact(s + seg_start, seg_len, v4)) return false;
            u16 w0 = (u16)(((u16)v4[0] << 8) | (u16)v4[1]);
            u16 w1 = (u16)(((u16)v4[2] << 8) | (u16)v4[3]);
            if (seen_compress) {
                if (tail_count + 2U > 8U) return false;
                tail[tail_count++] = w0;
                tail[tail_count++] = w1;
            } else {
                if (head_count + 2U > 8U) return false;
                head[head_count++] = w0;
                head[head_count++] = w1;
            }
            break;
        }

        if (seg_len == 0 || seg_len > 4U) return false;
        u32 value = 0;
        for (u32 k = 0; k < seg_len; ++k) {
            i32 d = hex_digit_value(s[seg_start + k]);
            if (d < 0) return false;
            value = (value << 4) | (u32)d;
        }
        if (seen_compress) {
            if (tail_count >= 8U) return false;
            tail[tail_count++] = (u16)value;
        } else {
            if (head_count >= 8U) return false;
            head[head_count++] = (u16)value;
        }

        if (idx == len) break;

        // Consume ':'.
        ++idx;
        if (idx == len) return false;  // Trailing single ':'.
        if (s[idx] == ':') {
            if (seen_compress) return false;  // Multiple '::'.
            seen_compress = true;
            ++idx;
        }
    }

    if (seen_compress) {
        if (head_count + tail_count >= 8U) return false;  // '::' must compress at least 1 group.
    } else {
        if (head_count != 8U) return false;
    }

    u16 groups[8] = {0};
    for (u32 i = 0; i < head_count; ++i) {
        groups[i] = head[i];
    }
    u32 tail_start = 8U - tail_count;
    for (u32 i = 0; i < tail_count; ++i) {
        groups[tail_start + i] = tail[i];
    }
    for (u32 i = 0; i < 8U; ++i) {
        out_bytes[i * 2U] = (u8)((groups[i] >> 8) & 0xFFU);
        out_bytes[i * 2U + 1U] = (u8)(groups[i] & 0xFFU);
    }
    return true;
}

b8 net_address_parse(const char* str, NET_ADDRESS* out_addr) {
    if (out_addr) *out_addr = (NET_ADDRESS){0};
    if (!str || !out_addr) return false;
    u32 len = (u32)strlen(str);
    if (len == 0 || len >= NET_ADDRESS_STR_MAX) return false;

    NET_ADDRESS result = {0};

    // Bracketed IPv6: "[ipv6]" or "[ipv6]:port".
    if (str[0] == '[') {
        const char* close = memchr(str + 1, ']', (size_t)(len - 1U));
        if (!close) return false;
        u32 ip_len = (u32)(close - (str + 1));
        if (!parse_ipv6_exact(str + 1, ip_len, result.bytes.ipv6)) return false;
        u32 after = (u32)((close - str) + 1);
        if (after < len) {
            if (str[after] != ':') return false;
            if (!parse_port_exact(str + after + 1, len - (after + 1U), &result.port)) return false;
        }
        result.family = NET_ADDR_IPV6;
        *out_addr = result;
        return true;
    }

    // Count colons to distinguish IPv4[:port] from bare IPv6.
    u32 colon_count = 0;
    const char* first_colon = 0;
    for (u32 i = 0; i < len; ++i) {
        if (str[i] == ':') {
            if (!first_colon) first_colon = str + i;
            ++colon_count;
        }
    }

    if (colon_count >= 2U) {
        // Bare IPv6 address (no port).
        if (!parse_ipv6_exact(str, len, result.bytes.ipv6)) return false;
        result.family = NET_ADDR_IPV6;
        *out_addr = result;
        return true;
    }

    if (colon_count == 1U) {
        // IPv4:port.
        u32 ip_len = (u32)(first_colon - str);
        if (!parse_ipv4_exact(str, ip_len, result.bytes.ipv4)) return false;
        if (!parse_port_exact(first_colon + 1, len - (ip_len + 1U), &result.port)) return false;
        result.family = NET_ADDR_IPV4;
        *out_addr = result;
        return true;
    }

    // Bare IPv4 address (no port).
    if (!parse_ipv4_exact(str, len, result.bytes.ipv4)) return false;
    result.family = NET_ADDR_IPV4;
    *out_addr = result;
    return true;
}

static b8 format_ipv6_canonical(const NET_ADDRESS* addr, char* out, u32 cap, u32* out_len) {
    char tmp[NET_ADDRESS_STR_MAX];
    u32 pos = 0;

    if (net_address_is_ipv4_mapped_v6(addr)) {
        int n = snprintf(tmp, sizeof(tmp), "::ffff:%u.%u.%u.%u",
                         (u32)addr->bytes.ipv6[12], (u32)addr->bytes.ipv6[13],
                         (u32)addr->bytes.ipv6[14], (u32)addr->bytes.ipv6[15]);
        if (n <= 0 || (u32)n >= sizeof(tmp)) return false;
        pos = (u32)n;
    } else {
        u16 g[8];
        for (u32 i = 0; i < 8U; ++i) {
            g[i] = (u16)(((u16)addr->bytes.ipv6[i * 2U] << 8) | (u16)addr->bytes.ipv6[i * 2U + 1U]);
        }

        // RFC 5952: compress the longest run of zeroes with length >= 2 (first tie wins).
        i32 best_start = -1;
        u32 best_len = 0;
        u32 i = 0;
        while (i < 8U) {
            if (g[i] == 0) {
                u32 start = i;
                while (i < 8U && g[i] == 0) ++i;
                u32 run_len = i - start;
                if (run_len >= 2U && run_len > best_len) {
                    best_start = (i32)start;
                    best_len = run_len;
                }
            } else {
                ++i;
            }
        }

        for (i = 0; i < 8U;) {
            if ((i32)i == best_start) {
                if (pos + 2U >= sizeof(tmp)) return false;
                tmp[pos++] = ':';
                tmp[pos++] = ':';
                i += best_len;
                continue;
            }
            if (pos > 0 && tmp[pos - 1U] != ':') {
                if (pos + 1U >= sizeof(tmp)) return false;
                tmp[pos++] = ':';
            }
            int n = snprintf(tmp + pos, sizeof(tmp) - pos, "%x", (u32)g[i]);
            if (n <= 0 || pos + (u32)n >= sizeof(tmp)) return false;
            pos += (u32)n;
            ++i;
        }
        tmp[pos] = '\0';
    }

    if (pos >= cap) return false;
    memcpy(out, tmp, pos + 1U);
    if (out_len) *out_len = pos;
    return true;
}

b8 net_address_format(const NET_ADDRESS* addr, char* out_buf, u32 out_capacity) {
    if (!out_buf || out_capacity == 0) return false;
    out_buf[0] = '\0';
    if (!net_address_is_valid(addr)) return false;

    char tmp[NET_ADDRESS_STR_MAX];
    int n = 0;

    if (addr->family == NET_ADDR_IPV4) {
        if (addr->port != 0) {
            n = snprintf(tmp, sizeof(tmp), "%u.%u.%u.%u:%u",
                         (u32)addr->bytes.ipv4[0], (u32)addr->bytes.ipv4[1],
                         (u32)addr->bytes.ipv4[2], (u32)addr->bytes.ipv4[3],
                         (u32)addr->port);
        } else {
            n = snprintf(tmp, sizeof(tmp), "%u.%u.%u.%u",
                         (u32)addr->bytes.ipv4[0], (u32)addr->bytes.ipv4[1],
                         (u32)addr->bytes.ipv4[2], (u32)addr->bytes.ipv4[3]);
        }
        if (n <= 0 || (u32)n >= sizeof(tmp) || (u32)n >= out_capacity) return false;
        memcpy(out_buf, tmp, (u32)n + 1U);
        return true;
    }

    char ip6[NET_ADDRESS_STR_MAX];
    u32 ip6_len = 0;
    if (!format_ipv6_canonical(addr, ip6, sizeof(ip6), &ip6_len)) return false;
    if (addr->port != 0) {
        n = snprintf(tmp, sizeof(tmp), "[%s]:%u", ip6, (u32)addr->port);
        if (n <= 0 || (u32)n >= sizeof(tmp) || (u32)n >= out_capacity) return false;
        memcpy(out_buf, tmp, (u32)n + 1U);
    } else {
        if (ip6_len >= out_capacity) return false;
        memcpy(out_buf, ip6, ip6_len + 1U);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Native non-blocking UDP socket backend
// ---------------------------------------------------------------------------

#if defined(YPLATFORM_WINDOWS)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

b8 net_sockets_available(void) { return true; }

b8 net_socket_system_init(void) {
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}

void net_socket_system_shutdown(void) {
    WSACleanup();
}

static NET_SOCKET_RESULT map_wsa_error(int err) {
    switch (err) {
        case WSAEWOULDBLOCK: return NET_SOCKET_WOULD_BLOCK;
        case WSAEINPROGRESS:
        case WSAEALREADY: return NET_SOCKET_IN_PROGRESS;
        case WSAEADDRINUSE: return NET_SOCKET_ERR_ADDR_IN_USE;
        case WSAEMSGSIZE: return NET_SOCKET_ERR_MSG_TOO_LARGE;
        case WSAECONNRESET: return NET_SOCKET_ERR_CONN_RESET;
        case WSAECONNREFUSED: return NET_SOCKET_ERR_CONN_REFUSED;
        case WSAETIMEDOUT: return NET_SOCKET_ERR_TIMEOUT;
        case WSAEAFNOSUPPORT:
        case WSAEPROTONOSUPPORT: return NET_SOCKET_ERR_UNSUPPORTED;
        case WSAEINVAL: return NET_SOCKET_ERR_INVALID;
        default: return NET_SOCKET_ERR_SYSTEM;
    }
}

static int net_address_to_sockaddr(const NET_ADDRESS* addr, u8 target_family, b8 dual_stack, struct sockaddr_storage* out_ss, int* out_len) {
    memset(out_ss, 0, sizeof(*out_ss));
    if (target_family == NET_ADDR_IPV4) {
        NET_ADDRESS norm = *addr;
        if (norm.family == NET_ADDR_IPV6) {
            if (!net_address_is_ipv4_mapped_v6(&norm)) return 0;
            norm = net_address_normalize(norm);
        }
        if (norm.family != NET_ADDR_IPV4) return 0;
        struct sockaddr_in* sin = (struct sockaddr_in*)out_ss;
        sin->sin_family = AF_INET;
        sin->sin_port = htons(norm.port);
        memcpy(&sin->sin_addr, norm.bytes.ipv4, 4);
        *out_len = (int)sizeof(*sin);
        return 1;
    }
    if (target_family == NET_ADDR_IPV6) {
        struct sockaddr_in6* sin6 = (struct sockaddr_in6*)out_ss;
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons(addr->port);
        if (addr->family == NET_ADDR_IPV6) {
            memcpy(&sin6->sin6_addr, addr->bytes.ipv6, 16);
        } else if (addr->family == NET_ADDR_IPV4 && dual_stack) {
            u8 mapped[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 0, 0};
            memcpy(&mapped[12], addr->bytes.ipv4, 4);
            memcpy(&sin6->sin6_addr, mapped, 16);
        } else {
            return 0;
        }
        *out_len = (int)sizeof(*sin6);
        return 1;
    }
    return 0;
}

static NET_ADDRESS sockaddr_to_net_address(const struct sockaddr_storage* ss, b8 normalize_mapped) {
    NET_ADDRESS out = {0};
    if (ss->ss_family == AF_INET) {
        const struct sockaddr_in* sin = (const struct sockaddr_in*)ss;
        out.family = NET_ADDR_IPV4;
        out.port = ntohs(sin->sin_port);
        memcpy(out.bytes.ipv4, &sin->sin_addr, 4);
    } else if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6* sin6 = (const struct sockaddr_in6*)ss;
        out.family = NET_ADDR_IPV6;
        out.port = ntohs(sin6->sin6_port);
        memcpy(out.bytes.ipv6, &sin6->sin6_addr, 16);
        if (normalize_mapped) out = net_address_normalize(out);
    }
    return out;
}

static NET_SOCKET_RESULT open_native_socket(const NET_ADDRESS* bind_addr, u8 family, b8 dual_stack, const NET_SOCKET_CONFIG* cfg, NET_SOCKET* out_sock) {
    int af = (family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    SOCKET s = socket(af, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return map_wsa_error(WSAGetLastError());
    }

    if (family == NET_ADDR_IPV6) {
        DWORD v6only = dual_stack ? 0 : 1;
        if (setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char*)&v6only, (int)sizeof(v6only)) == SOCKET_ERROR) {
            if (dual_stack) {
                int err = WSAGetLastError();
                closesocket(s);
                return map_wsa_error(err);
            }
        }
    }

    if (cfg && cfg->reuse_address) {
        BOOL reuse = TRUE;
        (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, (int)sizeof(reuse));
    }
    if (cfg && cfg->send_buffer_bytes > 0) {
        int val = cfg->send_buffer_bytes > (u32)INT_MAX ? INT_MAX : (int)cfg->send_buffer_bytes;
        (void)setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&val, (int)sizeof(val));
    }
    if (cfg && cfg->recv_buffer_bytes > 0) {
        int val = cfg->recv_buffer_bytes > (u32)INT_MAX ? INT_MAX : (int)cfg->recv_buffer_bytes;
        (void)setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&val, (int)sizeof(val));
    }

    u_long non_blocking = 1;
    if (ioctlsocket(s, FIONBIO, &non_blocking) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        closesocket(s);
        return map_wsa_error(err);
    }

    BOOL new_behavior = FALSE;
    DWORD bytes_returned = 0;
    (void)WSAIoctl(s, SIO_UDP_CONNRESET, &new_behavior, sizeof(new_behavior), 0, 0, &bytes_returned, 0, 0);

    struct sockaddr_storage ss;
    int ss_len = 0;
    if (!net_address_to_sockaddr(bind_addr, family, dual_stack, &ss, &ss_len)) {
        closesocket(s);
        return NET_SOCKET_ERR_INVALID;
    }

    if (bind(s, (const struct sockaddr*)&ss, ss_len) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        closesocket(s);
        return map_wsa_error(err);
    }

    struct sockaddr_storage local_ss;
    int local_len = (int)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = *bind_addr;
    if (getsockname(s, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, false);
    }

    out_sock->handle = (u64)s;
    out_sock->local_address = local_addr;
    out_sock->family = family;
    out_sock->dual_stack = (family == NET_ADDR_IPV6) ? dual_stack : false;
    out_sock->is_open = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_socket_open(const NET_SOCKET_CONFIG* config, NET_SOCKET* out_socket) {
    if (!out_socket) return NET_SOCKET_ERR_INVALID;
    *out_socket = (NET_SOCKET){0};
    out_socket->handle = NET_SOCKET_INVALID_HANDLE;

    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    NET_SOCKET_RESULT res;
    if (!config || config->bind_address.family == NET_ADDR_NONE) {
        NET_ADDRESS v6_any = net_address_any_v6(0);
        res = open_native_socket(&v6_any, NET_ADDR_IPV6, true, config, out_socket);
        if (res != NET_SOCKET_OK && res != NET_SOCKET_ERR_ADDR_IN_USE) {
            NET_ADDRESS v4_any = net_address_any_v4(0);
            res = open_native_socket(&v4_any, NET_ADDR_IPV4, false, config, out_socket);
        }
    } else if (config->bind_address.family == NET_ADDR_IPV4) {
        res = open_native_socket(&config->bind_address, NET_ADDR_IPV4, false, config, out_socket);
    } else if (config->bind_address.family == NET_ADDR_IPV6) {
        res = open_native_socket(&config->bind_address, NET_ADDR_IPV6, config->dual_stack, config, out_socket);
    } else {
        res = NET_SOCKET_ERR_INVALID;
    }

    if (res != NET_SOCKET_OK) {
        net_socket_system_shutdown();
    }
    return res;
}

void net_socket_close(NET_SOCKET* sock) {
    if (!sock) return;
    if (sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE) {
        closesocket((SOCKET)sock->handle);
        net_socket_system_shutdown();
    }
    *sock = (NET_SOCKET){0};
    sock->handle = NET_SOCKET_INVALID_HANDLE;
}

b8 net_socket_is_open(const NET_SOCKET* sock) {
    return sock && sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE;
}

NET_ADDRESS net_socket_local_address(const NET_SOCKET* sock) {
    if (!net_socket_is_open(sock)) return (NET_ADDRESS){0};
    return sock->local_address;
}

NET_SOCKET_RESULT net_socket_send_to(NET_SOCKET* sock, const NET_ADDRESS* dest, const void* data, u32 size, u32* out_sent) {
    if (out_sent) *out_sent = 0;
    if (!net_socket_is_open(sock) || !net_address_is_valid(dest)) return NET_SOCKET_ERR_INVALID;
    if (!data && size > 0) return NET_SOCKET_ERR_INVALID;
    if (size > (u32)INT_MAX) return NET_SOCKET_ERR_MSG_TOO_LARGE;

    struct sockaddr_storage ss;
    int ss_len = 0;
    if (!net_address_to_sockaddr(dest, sock->family, sock->dual_stack, &ss, &ss_len)) {
        return NET_SOCKET_ERR_INVALID;
    }

    int sent = sendto((SOCKET)sock->handle, (const char*)data, (int)size, 0, (const struct sockaddr*)&ss, ss_len);
    if (sent == SOCKET_ERROR) {
        return map_wsa_error(WSAGetLastError());
    }
    if (out_sent) *out_sent = (u32)sent;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_socket_recv_from(NET_SOCKET* sock, void* out_data, u32 capacity, u32* out_size, NET_ADDRESS* out_from) {
    if (out_size) *out_size = 0;
    if (out_from) *out_from = (NET_ADDRESS){0};
    if (!net_socket_is_open(sock) || !out_data || capacity == 0) return NET_SOCKET_ERR_INVALID;

    int cap = capacity > (u32)INT_MAX ? INT_MAX : (int)capacity;
    struct sockaddr_storage ss;
    int ss_len = (int)sizeof(ss);
    memset(&ss, 0, sizeof(ss));

    int received = recvfrom((SOCKET)sock->handle, (char*)out_data, cap, 0, (struct sockaddr*)&ss, &ss_len);
    if (received == SOCKET_ERROR) {
        return map_wsa_error(WSAGetLastError());
    }
    if (out_size) *out_size = (u32)received;
    if (out_from) *out_from = sockaddr_to_net_address(&ss, sock->family == NET_ADDR_IPV6 && sock->dual_stack);
    return NET_SOCKET_OK;
}

b8 net_socket_wait_readable(NET_SOCKET* sock, u32 timeout_ms) {
    if (!net_socket_is_open(sock)) return false;
    WSAPOLLFD pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (SOCKET)sock->handle;
    pfd.events = POLLRDNORM;
    int timeout = timeout_ms > (u32)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc = WSAPoll(&pfd, 1, timeout);
    return rc > 0 && (pfd.revents & (POLLRDNORM | POLLERR | POLLHUP)) != 0;
}

NET_SOCKET_RESULT net_resolve_host(const char* host, u16 port, NET_ADDRESS* out_addrs, u32 max_addrs, u32* out_count) {
    if (out_count) *out_count = 0;
    if (!host || host[0] == '\0' || !out_addrs || max_addrs == 0) return NET_SOCKET_ERR_INVALID;

    NET_ADDRESS literal = {0};
    if (net_address_parse(host, &literal)) {
        literal.port = port;
        out_addrs[0] = net_address_normalize(literal);
        if (out_count) *out_count = 1U;
        return NET_SOCKET_OK;
    }

    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (u32)port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = 0;
    int rc = getaddrinfo(host, port_str, &hints, &res);
    if (rc != 0 || !res) {
        net_socket_system_shutdown();
        return NET_SOCKET_ERR_RESOLVE;
    }

    u32 count = 0;
    for (struct addrinfo* it = res; it && count < max_addrs; it = it->ai_next) {
        if (it->ai_family == AF_INET || it->ai_family == AF_INET6) {
            struct sockaddr_storage ss;
            memset(&ss, 0, sizeof(ss));
            size_t copy_len = (size_t)it->ai_addrlen;
            if (copy_len > sizeof(ss)) copy_len = sizeof(ss);
            memcpy(&ss, it->ai_addr, copy_len);
            NET_ADDRESS a = sockaddr_to_net_address(&ss, true);
            a.port = port;
            out_addrs[count++] = a;
        }
    }
    freeaddrinfo(res);
    net_socket_system_shutdown();

    if (out_count) *out_count = count;
    return count > 0 ? NET_SOCKET_OK : NET_SOCKET_ERR_RESOLVE;
}

static void win_tcp_configure_nodelay_and_nb(SOCKET s) {
    u_long non_blocking = 1;
    (void)ioctlsocket(s, FIONBIO, &non_blocking);
    BOOL nodelay = TRUE;
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, (int)sizeof(nodelay));
}

NET_SOCKET_RESULT net_tcp_connect_begin(const NET_ADDRESS* remote, NET_TCP_SOCKET* out_sock) {
    if (!out_sock) return NET_SOCKET_ERR_INVALID;
    *out_sock = (NET_TCP_SOCKET){0};
    out_sock->handle = NET_SOCKET_INVALID_HANDLE;
    if (!net_address_is_valid(remote)) return NET_SOCKET_ERR_INVALID;

    NET_ADDRESS norm = net_address_normalize(*remote);
    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    int af = (norm.family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    SOCKET s = socket(af, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        int err = WSAGetLastError();
        net_socket_system_shutdown();
        return map_wsa_error(err);
    }

    win_tcp_configure_nodelay_and_nb(s);

    struct sockaddr_storage ss;
    int ss_len = 0;
    if (!net_address_to_sockaddr(&norm, norm.family, false, &ss, &ss_len)) {
        closesocket(s);
        net_socket_system_shutdown();
        return NET_SOCKET_ERR_INVALID;
    }

    int rc = connect(s, (const struct sockaddr*)&ss, ss_len);
    if (rc == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            closesocket(s);
            net_socket_system_shutdown();
            return map_wsa_error(err);
        }
        out_sock->handle = (u64)s;
        out_sock->remote_address = norm;
        out_sock->family = norm.family;
        out_sock->is_open = true;
        out_sock->is_connected = false;
        return NET_SOCKET_IN_PROGRESS;
    }

    struct sockaddr_storage local_ss;
    int local_len = (int)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    if (getsockname(s, (struct sockaddr*)&local_ss, &local_len) == 0) {
        out_sock->local_address = sockaddr_to_net_address(&local_ss, true);
    }
    out_sock->handle = (u64)s;
    out_sock->remote_address = norm;
    out_sock->family = norm.family;
    out_sock->is_open = true;
    out_sock->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_connect_poll(NET_TCP_SOCKET* sock) {
    if (!net_tcp_is_open(sock) || sock->is_listener) return NET_SOCKET_ERR_INVALID;
    if (sock->is_connected) return NET_SOCKET_OK;

    WSAPOLLFD pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (SOCKET)sock->handle;
    pfd.events = POLLWRNORM;
    int rc = WSAPoll(&pfd, 1, 0);
    if (rc < 0) {
        return map_wsa_error(WSAGetLastError());
    }
    if (rc == 0) {
        return NET_SOCKET_IN_PROGRESS;
    }

    int so_err = 0;
    int opt_len = (int)sizeof(so_err);
    if (getsockopt((SOCKET)sock->handle, SOL_SOCKET, SO_ERROR, (char*)&so_err, &opt_len) == SOCKET_ERROR) {
        return map_wsa_error(WSAGetLastError());
    }
    if (so_err != 0) {
        return map_wsa_error(so_err);
    }

    struct sockaddr_storage local_ss;
    int local_len = (int)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    if (getsockname((SOCKET)sock->handle, (struct sockaddr*)&local_ss, &local_len) == 0) {
        sock->local_address = sockaddr_to_net_address(&local_ss, true);
    }
    sock->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_listen(const NET_ADDRESS* bind_addr, u32 backlog, b8 reuse_address, NET_TCP_SOCKET* out_listener) {
    if (!out_listener) return NET_SOCKET_ERR_INVALID;
    *out_listener = (NET_TCP_SOCKET){0};
    out_listener->handle = NET_SOCKET_INVALID_HANDLE;

    NET_ADDRESS target = (bind_addr && net_address_is_valid(bind_addr)) ? net_address_normalize(*bind_addr) : net_address_any_v4(0);
    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    int af = (target.family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    SOCKET s = socket(af, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        int err = WSAGetLastError();
        net_socket_system_shutdown();
        return map_wsa_error(err);
    }

    if (target.family == NET_ADDR_IPV6) {
        DWORD v6only = 0;
        (void)setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char*)&v6only, (int)sizeof(v6only));
    }
    if (reuse_address) {
        BOOL reuse = TRUE;
        (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, (int)sizeof(reuse));
    }
    u_long non_blocking = 1;
    if (ioctlsocket(s, FIONBIO, &non_blocking) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        closesocket(s);
        net_socket_system_shutdown();
        return map_wsa_error(err);
    }

    struct sockaddr_storage ss;
    int ss_len = 0;
    if (!net_address_to_sockaddr(&target, target.family, target.family == NET_ADDR_IPV6, &ss, &ss_len)) {
        closesocket(s);
        net_socket_system_shutdown();
        return NET_SOCKET_ERR_INVALID;
    }

    if (bind(s, (const struct sockaddr*)&ss, ss_len) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        closesocket(s);
        net_socket_system_shutdown();
        return map_wsa_error(err);
    }
    int bl = backlog > 0 ? (backlog > (u32)INT_MAX ? INT_MAX : (int)backlog) : 16;
    if (listen(s, bl) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        closesocket(s);
        net_socket_system_shutdown();
        return map_wsa_error(err);
    }

    struct sockaddr_storage local_ss;
    int local_len = (int)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = target;
    if (getsockname(s, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, true);
    }

    out_listener->handle = (u64)s;
    out_listener->local_address = local_addr;
    out_listener->family = target.family;
    out_listener->is_open = true;
    out_listener->is_listener = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_accept(NET_TCP_SOCKET* listener, NET_TCP_SOCKET* out_client) {
    if (!out_client) return NET_SOCKET_ERR_INVALID;
    *out_client = (NET_TCP_SOCKET){0};
    out_client->handle = NET_SOCKET_INVALID_HANDLE;
    if (!net_tcp_is_open(listener) || !listener->is_listener) return NET_SOCKET_ERR_INVALID;

    struct sockaddr_storage ss;
    int ss_len = (int)sizeof(ss);
    memset(&ss, 0, sizeof(ss));
    SOCKET c = accept((SOCKET)listener->handle, (struct sockaddr*)&ss, &ss_len);
    if (c == INVALID_SOCKET) {
        return map_wsa_error(WSAGetLastError());
    }

    if (!net_socket_system_init()) {
        closesocket(c);
        return NET_SOCKET_ERR_SYSTEM;
    }

    win_tcp_configure_nodelay_and_nb(c);
    struct sockaddr_storage local_ss;
    int local_len = (int)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = listener->local_address;
    if (getsockname(c, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, true);
    }
    NET_ADDRESS remote_addr = sockaddr_to_net_address(&ss, true);

    out_client->handle = (u64)c;
    out_client->local_address = local_addr;
    out_client->remote_address = remote_addr;
    out_client->family = remote_addr.family;
    out_client->is_open = true;
    out_client->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_send(NET_TCP_SOCKET* sock, const void* data, u32 size, u32* out_sent) {
    if (out_sent) *out_sent = 0;
    if (!net_tcp_is_open(sock) || sock->is_listener) return NET_SOCKET_ERR_INVALID;
    if (!data && size > 0) return NET_SOCKET_ERR_INVALID;
    if (size == 0) return NET_SOCKET_OK;

    int to_send = size > (u32)INT_MAX ? INT_MAX : (int)size;
    int sent = send((SOCKET)sock->handle, (const char*)data, to_send, 0);
    if (sent == SOCKET_ERROR) {
        return map_wsa_error(WSAGetLastError());
    }
    if (out_sent) *out_sent = (u32)sent;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_recv(NET_TCP_SOCKET* sock, void* out_data, u32 capacity, u32* out_received) {
    if (out_received) *out_received = 0;
    if (!net_tcp_is_open(sock) || sock->is_listener || !out_data || capacity == 0) return NET_SOCKET_ERR_INVALID;

    int cap = capacity > (u32)INT_MAX ? INT_MAX : (int)capacity;
    int recvd = recv((SOCKET)sock->handle, (char*)out_data, cap, 0);
    if (recvd == 0) {
        return NET_SOCKET_CLOSED;
    }
    if (recvd == SOCKET_ERROR) {
        return map_wsa_error(WSAGetLastError());
    }
    if (out_received) *out_received = (u32)recvd;
    return NET_SOCKET_OK;
}

void net_tcp_close(NET_TCP_SOCKET* sock) {
    if (!sock) return;
    if (sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE) {
        closesocket((SOCKET)sock->handle);
        net_socket_system_shutdown();
    }
    *sock = (NET_TCP_SOCKET){0};
    sock->handle = NET_SOCKET_INVALID_HANDLE;
}

b8 net_tcp_is_open(const NET_TCP_SOCKET* sock) {
    return sock && sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE;
}

NET_ADDRESS net_tcp_local_address(const NET_TCP_SOCKET* sock) {
    return net_tcp_is_open(sock) ? sock->local_address : (NET_ADDRESS){0};
}

NET_ADDRESS net_tcp_remote_address(const NET_TCP_SOCKET* sock) {
    return net_tcp_is_open(sock) ? sock->remote_address : (NET_ADDRESS){0};
}

u32 net_tcp_wait(NET_TCP_SOCKET* sock, b8 want_read, b8 want_write, u32 timeout_ms) {
    if (!net_tcp_is_open(sock) || (!want_read && !want_write)) return 0;
    WSAPOLLFD pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (SOCKET)sock->handle;
    if (want_read) pfd.events |= POLLRDNORM;
    if (want_write) pfd.events |= POLLWRNORM;
    int timeout = timeout_ms > (u32)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc = WSAPoll(&pfd, 1, timeout);
    if (rc <= 0) return 0;
    u32 mask = 0;
    if (pfd.revents & (POLLRDNORM | POLLHUP)) mask |= NET_WAIT_READ;
    if (pfd.revents & POLLWRNORM) mask |= NET_WAIT_WRITE;
    if (pfd.revents & (POLLERR | POLLNVAL)) mask |= NET_WAIT_ERROR;
    return mask;
}

#elif defined(YPLATFORM_LINUX) || defined(YPLATFORM_APPLE) || defined(YPLATFORM_ANDROID) || defined(YPLATFORM_UNIX) || defined(YPLATFORM_POSIX)

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef YMEMORY_NO_THREADS
#include <stdatomic.h>
static _Atomic u32 net_socket_init_count = 0;
#else
static u32 net_socket_init_count = 0;
#endif

b8 net_sockets_available(void) { return true; }

b8 net_socket_system_init(void) {
#ifndef YMEMORY_NO_THREADS
    atomic_fetch_add_explicit(&net_socket_init_count, 1U, memory_order_relaxed);
#else
    net_socket_init_count++;
#endif
    return true;
}

void net_socket_system_shutdown(void) {
#ifndef YMEMORY_NO_THREADS
    u32 cur = atomic_load_explicit(&net_socket_init_count, memory_order_relaxed);
    while (cur > 0) {
        if (atomic_compare_exchange_weak_explicit(&net_socket_init_count, &cur, cur - 1U, memory_order_relaxed, memory_order_relaxed)) {
            break;
        }
    }
#else
    if (net_socket_init_count > 0) net_socket_init_count--;
#endif
}

static NET_SOCKET_RESULT map_errno(int err) {
    if (err == EAGAIN || err == EWOULDBLOCK) return NET_SOCKET_WOULD_BLOCK;
    if (err == EINPROGRESS || err == EALREADY) return NET_SOCKET_IN_PROGRESS;
    if (err == EADDRINUSE) return NET_SOCKET_ERR_ADDR_IN_USE;
    if (err == EMSGSIZE) return NET_SOCKET_ERR_MSG_TOO_LARGE;
    if (err == ECONNRESET || err == EPIPE) return NET_SOCKET_ERR_CONN_RESET;
    if (err == ECONNREFUSED) return NET_SOCKET_ERR_CONN_REFUSED;
    if (err == ETIMEDOUT) return NET_SOCKET_ERR_TIMEOUT;
    if (err == EAFNOSUPPORT || err == EPROTONOSUPPORT) return NET_SOCKET_ERR_UNSUPPORTED;
    if (err == EINVAL) return NET_SOCKET_ERR_INVALID;
    return NET_SOCKET_ERR_SYSTEM;
}

static int net_address_to_sockaddr(const NET_ADDRESS* addr, u8 target_family, b8 dual_stack, struct sockaddr_storage* out_ss, socklen_t* out_len) {
    memset(out_ss, 0, sizeof(*out_ss));
    if (target_family == NET_ADDR_IPV4) {
        NET_ADDRESS norm = *addr;
        if (norm.family == NET_ADDR_IPV6) {
            if (!net_address_is_ipv4_mapped_v6(&norm)) return 0;
            norm = net_address_normalize(norm);
        }
        if (norm.family != NET_ADDR_IPV4) return 0;
        struct sockaddr_in* sin = (struct sockaddr_in*)out_ss;
        sin->sin_family = AF_INET;
        sin->sin_port = htons(norm.port);
        memcpy(&sin->sin_addr, norm.bytes.ipv4, 4);
        *out_len = (socklen_t)sizeof(*sin);
        return 1;
    }
    if (target_family == NET_ADDR_IPV6) {
        struct sockaddr_in6* sin6 = (struct sockaddr_in6*)out_ss;
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons(addr->port);
        if (addr->family == NET_ADDR_IPV6) {
            memcpy(&sin6->sin6_addr, addr->bytes.ipv6, 16);
        } else if (addr->family == NET_ADDR_IPV4 && dual_stack) {
            u8 mapped[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 0, 0};
            memcpy(&mapped[12], addr->bytes.ipv4, 4);
            memcpy(&sin6->sin6_addr, mapped, 16);
        } else {
            return 0;
        }
        *out_len = (socklen_t)sizeof(*sin6);
        return 1;
    }
    return 0;
}

static NET_ADDRESS sockaddr_to_net_address(const struct sockaddr_storage* ss, b8 normalize_mapped) {
    NET_ADDRESS out = {0};
    if (ss->ss_family == AF_INET) {
        const struct sockaddr_in* sin = (const struct sockaddr_in*)ss;
        out.family = NET_ADDR_IPV4;
        out.port = ntohs(sin->sin_port);
        memcpy(out.bytes.ipv4, &sin->sin_addr, 4);
    } else if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6* sin6 = (const struct sockaddr_in6*)ss;
        out.family = NET_ADDR_IPV6;
        out.port = ntohs(sin6->sin6_port);
        memcpy(out.bytes.ipv6, &sin6->sin6_addr, 16);
        if (normalize_mapped) out = net_address_normalize(out);
    }
    return out;
}

static NET_SOCKET_RESULT open_native_socket(const NET_ADDRESS* bind_addr, u8 family, b8 dual_stack, const NET_SOCKET_CONFIG* cfg, NET_SOCKET* out_sock) {
    int af = (family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    int fd = socket(af, SOCK_DGRAM, 0);
    if (fd < 0) {
        return map_errno(errno);
    }

    int fd_flags = fcntl(fd, F_GETFD, 0);
    if (fd_flags >= 0) {
        (void)fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC);
    }

    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) {
        int err = errno;
        close(fd);
        return map_errno(err);
    }

    if (family == NET_ADDR_IPV6) {
        int v6only = dual_stack ? 0 : 1;
        if (setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, (socklen_t)sizeof(v6only)) < 0) {
            if (dual_stack) {
                int err = errno;
                close(fd);
                return map_errno(err);
            }
        }
    }

    if (cfg && cfg->reuse_address) {
        int reuse = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, (socklen_t)sizeof(reuse));
    }
    if (cfg && cfg->send_buffer_bytes > 0) {
        int val = cfg->send_buffer_bytes > (u32)INT_MAX ? INT_MAX : (int)cfg->send_buffer_bytes;
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &val, (socklen_t)sizeof(val));
    }
    if (cfg && cfg->recv_buffer_bytes > 0) {
        int val = cfg->recv_buffer_bytes > (u32)INT_MAX ? INT_MAX : (int)cfg->recv_buffer_bytes;
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &val, (socklen_t)sizeof(val));
    }

    struct sockaddr_storage ss;
    socklen_t ss_len = 0;
    if (!net_address_to_sockaddr(bind_addr, family, dual_stack, &ss, &ss_len)) {
        close(fd);
        return NET_SOCKET_ERR_INVALID;
    }

    if (bind(fd, (const struct sockaddr*)&ss, ss_len) < 0) {
        int err = errno;
        close(fd);
        return map_errno(err);
    }

    struct sockaddr_storage local_ss;
    socklen_t local_len = (socklen_t)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = *bind_addr;
    if (getsockname(fd, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, false);
    }

    out_sock->handle = (u64)(u32)fd;
    out_sock->local_address = local_addr;
    out_sock->family = family;
    out_sock->dual_stack = (family == NET_ADDR_IPV6) ? dual_stack : false;
    out_sock->is_open = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_socket_open(const NET_SOCKET_CONFIG* config, NET_SOCKET* out_socket) {
    if (!out_socket) return NET_SOCKET_ERR_INVALID;
    *out_socket = (NET_SOCKET){0};
    out_socket->handle = NET_SOCKET_INVALID_HANDLE;

    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    NET_SOCKET_RESULT res;
    if (!config || config->bind_address.family == NET_ADDR_NONE) {
        NET_ADDRESS v6_any = net_address_any_v6(0);
        res = open_native_socket(&v6_any, NET_ADDR_IPV6, true, config, out_socket);
        if (res != NET_SOCKET_OK && res != NET_SOCKET_ERR_ADDR_IN_USE) {
            NET_ADDRESS v4_any = net_address_any_v4(0);
            res = open_native_socket(&v4_any, NET_ADDR_IPV4, false, config, out_socket);
        }
    } else if (config->bind_address.family == NET_ADDR_IPV4) {
        res = open_native_socket(&config->bind_address, NET_ADDR_IPV4, false, config, out_socket);
    } else if (config->bind_address.family == NET_ADDR_IPV6) {
        res = open_native_socket(&config->bind_address, NET_ADDR_IPV6, config->dual_stack, config, out_socket);
    } else {
        res = NET_SOCKET_ERR_INVALID;
    }

    if (res != NET_SOCKET_OK) {
        net_socket_system_shutdown();
    }
    return res;
}

void net_socket_close(NET_SOCKET* sock) {
    if (!sock) return;
    if (sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE) {
        close((int)sock->handle);
        net_socket_system_shutdown();
    }
    *sock = (NET_SOCKET){0};
    sock->handle = NET_SOCKET_INVALID_HANDLE;
}

b8 net_socket_is_open(const NET_SOCKET* sock) {
    return sock && sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE;
}

NET_ADDRESS net_socket_local_address(const NET_SOCKET* sock) {
    if (!net_socket_is_open(sock)) return (NET_ADDRESS){0};
    return sock->local_address;
}

NET_SOCKET_RESULT net_socket_send_to(NET_SOCKET* sock, const NET_ADDRESS* dest, const void* data, u32 size, u32* out_sent) {
    if (out_sent) *out_sent = 0;
    if (!net_socket_is_open(sock) || !net_address_is_valid(dest)) return NET_SOCKET_ERR_INVALID;
    if (!data && size > 0) return NET_SOCKET_ERR_INVALID;

    struct sockaddr_storage ss;
    socklen_t ss_len = 0;
    if (!net_address_to_sockaddr(dest, sock->family, sock->dual_stack, &ss, &ss_len)) {
        return NET_SOCKET_ERR_INVALID;
    }

    ssize_t sent = sendto((int)sock->handle, data, (size_t)size, 0, (const struct sockaddr*)&ss, ss_len);
    if (sent < 0) {
        return map_errno(errno);
    }
    if (out_sent) *out_sent = (u32)sent;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_socket_recv_from(NET_SOCKET* sock, void* out_data, u32 capacity, u32* out_size, NET_ADDRESS* out_from) {
    if (out_size) *out_size = 0;
    if (out_from) *out_from = (NET_ADDRESS){0};
    if (!net_socket_is_open(sock) || !out_data || capacity == 0) return NET_SOCKET_ERR_INVALID;

    struct sockaddr_storage ss;
    socklen_t ss_len = (socklen_t)sizeof(ss);
    memset(&ss, 0, sizeof(ss));

    ssize_t received = recvfrom((int)sock->handle, out_data, (size_t)capacity, 0, (struct sockaddr*)&ss, &ss_len);
    if (received < 0) {
        return map_errno(errno);
    }
    if (out_size) *out_size = (u32)received;
    if (out_from) *out_from = sockaddr_to_net_address(&ss, sock->family == NET_ADDR_IPV6 && sock->dual_stack);
    return NET_SOCKET_OK;
}

b8 net_socket_wait_readable(NET_SOCKET* sock, u32 timeout_ms) {
    if (!net_socket_is_open(sock)) return false;
    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (int)sock->handle;
    pfd.events = POLLIN;
    int timeout = timeout_ms > (u32)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc;
    do {
        rc = poll(&pfd, 1, timeout);
    } while (rc < 0 && errno == EINTR);
    return rc > 0 && (pfd.revents & (POLLIN | POLLERR | POLLHUP)) != 0;
}

NET_SOCKET_RESULT net_resolve_host(const char* host, u16 port, NET_ADDRESS* out_addrs, u32 max_addrs, u32* out_count) {
    if (out_count) *out_count = 0;
    if (!host || host[0] == '\0' || !out_addrs || max_addrs == 0) return NET_SOCKET_ERR_INVALID;

    NET_ADDRESS literal = {0};
    if (net_address_parse(host, &literal)) {
        literal.port = port;
        out_addrs[0] = net_address_normalize(literal);
        if (out_count) *out_count = 1U;
        return NET_SOCKET_OK;
    }

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (u32)port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = 0;
    int rc = getaddrinfo(host, port_str, &hints, &res);
    if (rc != 0 || !res) {
        return NET_SOCKET_ERR_RESOLVE;
    }

    u32 count = 0;
    for (struct addrinfo* it = res; it && count < max_addrs; it = it->ai_next) {
        if (it->ai_family == AF_INET || it->ai_family == AF_INET6) {
            struct sockaddr_storage ss;
            memset(&ss, 0, sizeof(ss));
            size_t copy_len = (size_t)it->ai_addrlen;
            if (copy_len > sizeof(ss)) copy_len = sizeof(ss);
            memcpy(&ss, it->ai_addr, copy_len);
            NET_ADDRESS a = sockaddr_to_net_address(&ss, true);
            a.port = port;
            out_addrs[count++] = a;
        }
    }
    freeaddrinfo(res);
    if (out_count) *out_count = count;
    return count > 0 ? NET_SOCKET_OK : NET_SOCKET_ERR_RESOLVE;
}

static void posix_tcp_configure(int fd) {
    int fd_flags = fcntl(fd, F_GETFD, 0);
    if (fd_flags >= 0) {
        (void)fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC);
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }
    int nodelay = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, (socklen_t)sizeof(nodelay));
#ifdef SO_NOSIGPIPE
    int nosig = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, (socklen_t)sizeof(nosig));
#endif
}

NET_SOCKET_RESULT net_tcp_connect_begin(const NET_ADDRESS* remote, NET_TCP_SOCKET* out_sock) {
    if (!out_sock) return NET_SOCKET_ERR_INVALID;
    *out_sock = (NET_TCP_SOCKET){0};
    out_sock->handle = NET_SOCKET_INVALID_HANDLE;
    if (!net_address_is_valid(remote)) return NET_SOCKET_ERR_INVALID;

    NET_ADDRESS norm = net_address_normalize(*remote);
    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    int af = (norm.family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    int fd = socket(af, SOCK_STREAM, 0);
    if (fd < 0) {
        int err = errno;
        net_socket_system_shutdown();
        return map_errno(err);
    }

    posix_tcp_configure(fd);

    struct sockaddr_storage ss;
    socklen_t ss_len = 0;
    if (!net_address_to_sockaddr(&norm, norm.family, false, &ss, &ss_len)) {
        close(fd);
        net_socket_system_shutdown();
        return NET_SOCKET_ERR_INVALID;
    }

    int rc = connect(fd, (const struct sockaddr*)&ss, ss_len);
    if (rc < 0) {
        int err = errno;
        if (err != EINPROGRESS && err != EAGAIN && err != EWOULDBLOCK) {
            close(fd);
            net_socket_system_shutdown();
            return map_errno(err);
        }
        out_sock->handle = (u64)(u32)fd;
        out_sock->remote_address = norm;
        out_sock->family = norm.family;
        out_sock->is_open = true;
        out_sock->is_connected = false;
        return NET_SOCKET_IN_PROGRESS;
    }

    struct sockaddr_storage local_ss;
    socklen_t local_len = (socklen_t)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    if (getsockname(fd, (struct sockaddr*)&local_ss, &local_len) == 0) {
        out_sock->local_address = sockaddr_to_net_address(&local_ss, true);
    }
    out_sock->handle = (u64)(u32)fd;
    out_sock->remote_address = norm;
    out_sock->family = norm.family;
    out_sock->is_open = true;
    out_sock->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_connect_poll(NET_TCP_SOCKET* sock) {
    if (!net_tcp_is_open(sock) || sock->is_listener) return NET_SOCKET_ERR_INVALID;
    if (sock->is_connected) return NET_SOCKET_OK;

    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (int)sock->handle;
    pfd.events = POLLOUT;
    int rc;
    do {
        rc = poll(&pfd, 1, 0);
    } while (rc < 0 && errno == EINTR);
    if (rc < 0) return map_errno(errno);
    if (rc == 0) return NET_SOCKET_IN_PROGRESS;

    int so_err = 0;
    socklen_t opt_len = (socklen_t)sizeof(so_err);
    if (getsockopt((int)sock->handle, SOL_SOCKET, SO_ERROR, &so_err, &opt_len) < 0) {
        return map_errno(errno);
    }
    if (so_err != 0) {
        return map_errno(so_err);
    }

    struct sockaddr_storage local_ss;
    socklen_t local_len = (socklen_t)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    if (getsockname((int)sock->handle, (struct sockaddr*)&local_ss, &local_len) == 0) {
        sock->local_address = sockaddr_to_net_address(&local_ss, true);
    }
    sock->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_listen(const NET_ADDRESS* bind_addr, u32 backlog, b8 reuse_address, NET_TCP_SOCKET* out_listener) {
    if (!out_listener) return NET_SOCKET_ERR_INVALID;
    *out_listener = (NET_TCP_SOCKET){0};
    out_listener->handle = NET_SOCKET_INVALID_HANDLE;

    NET_ADDRESS target = (bind_addr && net_address_is_valid(bind_addr)) ? net_address_normalize(*bind_addr) : net_address_any_v4(0);
    if (!net_socket_system_init()) return NET_SOCKET_ERR_SYSTEM;

    int af = (target.family == NET_ADDR_IPV6) ? AF_INET6 : AF_INET;
    int fd = socket(af, SOCK_STREAM, 0);
    if (fd < 0) {
        int err = errno;
        net_socket_system_shutdown();
        return map_errno(err);
    }

    posix_tcp_configure(fd);
    if (target.family == NET_ADDR_IPV6) {
        int v6only = 0;
        (void)setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, (socklen_t)sizeof(v6only));
    }
    if (reuse_address) {
        int reuse = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, (socklen_t)sizeof(reuse));
    }

    struct sockaddr_storage ss;
    socklen_t ss_len = 0;
    if (!net_address_to_sockaddr(&target, target.family, target.family == NET_ADDR_IPV6, &ss, &ss_len)) {
        close(fd);
        net_socket_system_shutdown();
        return NET_SOCKET_ERR_INVALID;
    }

    if (bind(fd, (const struct sockaddr*)&ss, ss_len) < 0) {
        int err = errno;
        close(fd);
        net_socket_system_shutdown();
        return map_errno(err);
    }
    int bl = backlog > 0 ? (backlog > (u32)INT_MAX ? INT_MAX : (int)backlog) : 16;
    if (listen(fd, bl) < 0) {
        int err = errno;
        close(fd);
        net_socket_system_shutdown();
        return map_errno(err);
    }

    struct sockaddr_storage local_ss;
    socklen_t local_len = (socklen_t)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = target;
    if (getsockname(fd, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, true);
    }

    out_listener->handle = (u64)(u32)fd;
    out_listener->local_address = local_addr;
    out_listener->family = target.family;
    out_listener->is_open = true;
    out_listener->is_listener = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_accept(NET_TCP_SOCKET* listener, NET_TCP_SOCKET* out_client) {
    if (!out_client) return NET_SOCKET_ERR_INVALID;
    *out_client = (NET_TCP_SOCKET){0};
    out_client->handle = NET_SOCKET_INVALID_HANDLE;
    if (!net_tcp_is_open(listener) || !listener->is_listener) return NET_SOCKET_ERR_INVALID;

    struct sockaddr_storage ss;
    socklen_t ss_len = (socklen_t)sizeof(ss);
    memset(&ss, 0, sizeof(ss));
    int cfd;
    do {
        cfd = accept((int)listener->handle, (struct sockaddr*)&ss, &ss_len);
    } while (cfd < 0 && errno == EINTR);
    if (cfd < 0) {
        return map_errno(errno);
    }

    if (!net_socket_system_init()) {
        close(cfd);
        return NET_SOCKET_ERR_SYSTEM;
    }

    posix_tcp_configure(cfd);
    struct sockaddr_storage local_ss;
    socklen_t local_len = (socklen_t)sizeof(local_ss);
    memset(&local_ss, 0, sizeof(local_ss));
    NET_ADDRESS local_addr = listener->local_address;
    if (getsockname(cfd, (struct sockaddr*)&local_ss, &local_len) == 0) {
        local_addr = sockaddr_to_net_address(&local_ss, true);
    }
    NET_ADDRESS remote_addr = sockaddr_to_net_address(&ss, true);

    out_client->handle = (u64)(u32)cfd;
    out_client->local_address = local_addr;
    out_client->remote_address = remote_addr;
    out_client->family = remote_addr.family;
    out_client->is_open = true;
    out_client->is_connected = true;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_send(NET_TCP_SOCKET* sock, const void* data, u32 size, u32* out_sent) {
    if (out_sent) *out_sent = 0;
    if (!net_tcp_is_open(sock) || sock->is_listener) return NET_SOCKET_ERR_INVALID;
    if (!data && size > 0) return NET_SOCKET_ERR_INVALID;
    if (size == 0) return NET_SOCKET_OK;

    int flags = 0;
#ifdef MSG_NOSIGNAL
    flags |= MSG_NOSIGNAL;
#endif
    ssize_t sent;
    do {
        sent = send((int)sock->handle, data, (size_t)size, flags);
    } while (sent < 0 && errno == EINTR);
    if (sent < 0) {
        return map_errno(errno);
    }
    if (out_sent) *out_sent = (u32)sent;
    return NET_SOCKET_OK;
}

NET_SOCKET_RESULT net_tcp_recv(NET_TCP_SOCKET* sock, void* out_data, u32 capacity, u32* out_received) {
    if (out_received) *out_received = 0;
    if (!net_tcp_is_open(sock) || sock->is_listener || !out_data || capacity == 0) return NET_SOCKET_ERR_INVALID;

    ssize_t recvd;
    do {
        recvd = recv((int)sock->handle, out_data, (size_t)capacity, 0);
    } while (recvd < 0 && errno == EINTR);
    if (recvd == 0) {
        return NET_SOCKET_CLOSED;
    }
    if (recvd < 0) {
        return map_errno(errno);
    }
    if (out_received) *out_received = (u32)recvd;
    return NET_SOCKET_OK;
}

void net_tcp_close(NET_TCP_SOCKET* sock) {
    if (!sock) return;
    if (sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE) {
        close((int)sock->handle);
        net_socket_system_shutdown();
    }
    *sock = (NET_TCP_SOCKET){0};
    sock->handle = NET_SOCKET_INVALID_HANDLE;
}

b8 net_tcp_is_open(const NET_TCP_SOCKET* sock) {
    return sock && sock->is_open && sock->handle != NET_SOCKET_INVALID_HANDLE;
}

NET_ADDRESS net_tcp_local_address(const NET_TCP_SOCKET* sock) {
    return net_tcp_is_open(sock) ? sock->local_address : (NET_ADDRESS){0};
}

NET_ADDRESS net_tcp_remote_address(const NET_TCP_SOCKET* sock) {
    return net_tcp_is_open(sock) ? sock->remote_address : (NET_ADDRESS){0};
}

u32 net_tcp_wait(NET_TCP_SOCKET* sock, b8 want_read, b8 want_write, u32 timeout_ms) {
    if (!net_tcp_is_open(sock) || (!want_read && !want_write)) return 0;
    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = (int)sock->handle;
    if (want_read) pfd.events |= POLLIN;
    if (want_write) pfd.events |= POLLOUT;
    int timeout = timeout_ms > (u32)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc;
    do {
        rc = poll(&pfd, 1, timeout);
    } while (rc < 0 && errno == EINTR);
    if (rc <= 0) return 0;
    u32 mask = 0;
    if (pfd.revents & (POLLIN | POLLHUP)) mask |= NET_WAIT_READ;
    if (pfd.revents & POLLOUT) mask |= NET_WAIT_WRITE;
    if (pfd.revents & (POLLERR | POLLNVAL)) mask |= NET_WAIT_ERROR;
    return mask;
}

#else  // Web / unsupported socket platforms

b8 net_sockets_available(void) { return false; }
b8 net_socket_system_init(void) { return false; }
void net_socket_system_shutdown(void) {}

NET_SOCKET_RESULT net_socket_open(const NET_SOCKET_CONFIG* config, NET_SOCKET* out_socket) {
    (void)config;
    if (out_socket) {
        *out_socket = (NET_SOCKET){0};
        out_socket->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

void net_socket_close(NET_SOCKET* sock) {
    if (sock) {
        *sock = (NET_SOCKET){0};
        sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
}

b8 net_socket_is_open(const NET_SOCKET* sock) {
    (void)sock;
    return false;
}

NET_ADDRESS net_socket_local_address(const NET_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

NET_SOCKET_RESULT net_socket_send_to(NET_SOCKET* sock, const NET_ADDRESS* dest, const void* data, u32 size, u32* out_sent) {
    (void)sock;
    (void)dest;
    (void)data;
    (void)size;
    if (out_sent) *out_sent = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_socket_recv_from(NET_SOCKET* sock, void* out_data, u32 capacity, u32* out_size, NET_ADDRESS* out_from) {
    (void)sock;
    (void)out_data;
    (void)capacity;
    if (out_size) *out_size = 0;
    if (out_from) *out_from = (NET_ADDRESS){0};
    return NET_SOCKET_ERR_UNSUPPORTED;
}

b8 net_socket_wait_readable(NET_SOCKET* sock, u32 timeout_ms) {
    (void)sock;
    (void)timeout_ms;
    return false;
}

NET_SOCKET_RESULT net_resolve_host(const char* host, u16 port, NET_ADDRESS* out_addrs, u32 max_addrs, u32* out_count) {
    if (out_count) *out_count = 0;
    if (!host || host[0] == '\0' || !out_addrs || max_addrs == 0) return NET_SOCKET_ERR_INVALID;
    NET_ADDRESS literal = {0};
    if (net_address_parse(host, &literal)) {
        literal.port = port;
        out_addrs[0] = net_address_normalize(literal);
        if (out_count) *out_count = 1U;
        return NET_SOCKET_OK;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_connect_begin(const NET_ADDRESS* remote, NET_TCP_SOCKET* out_sock) {
    (void)remote;
    if (out_sock) {
        *out_sock = (NET_TCP_SOCKET){0};
        out_sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_connect_poll(NET_TCP_SOCKET* sock) {
    (void)sock;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_listen(const NET_ADDRESS* bind_addr, u32 backlog, b8 reuse_address, NET_TCP_SOCKET* out_listener) {
    (void)bind_addr;
    (void)backlog;
    (void)reuse_address;
    if (out_listener) {
        *out_listener = (NET_TCP_SOCKET){0};
        out_listener->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_accept(NET_TCP_SOCKET* listener, NET_TCP_SOCKET* out_client) {
    (void)listener;
    if (out_client) {
        *out_client = (NET_TCP_SOCKET){0};
        out_client->handle = NET_SOCKET_INVALID_HANDLE;
    }
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_send(NET_TCP_SOCKET* sock, const void* data, u32 size, u32* out_sent) {
    (void)sock;
    (void)data;
    (void)size;
    if (out_sent) *out_sent = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

NET_SOCKET_RESULT net_tcp_recv(NET_TCP_SOCKET* sock, void* out_data, u32 capacity, u32* out_received) {
    (void)sock;
    (void)out_data;
    (void)capacity;
    if (out_received) *out_received = 0;
    return NET_SOCKET_ERR_UNSUPPORTED;
}

void net_tcp_close(NET_TCP_SOCKET* sock) {
    if (sock) {
        *sock = (NET_TCP_SOCKET){0};
        sock->handle = NET_SOCKET_INVALID_HANDLE;
    }
}

b8 net_tcp_is_open(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return false;
}

NET_ADDRESS net_tcp_local_address(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

NET_ADDRESS net_tcp_remote_address(const NET_TCP_SOCKET* sock) {
    (void)sock;
    return (NET_ADDRESS){0};
}

u32 net_tcp_wait(NET_TCP_SOCKET* sock, b8 want_read, b8 want_write, u32 timeout_ms) {
    (void)sock;
    (void)want_read;
    (void)want_write;
    (void)timeout_ms;
    return 0;
}

#endif

#endif  // !YNET_DISABLED
