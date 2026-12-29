#include "net/ynet.h"

#ifdef YNET_DISABLED

YNET_ENDPOINT* ynet_endpoint_create(const YNET_CONFIG* config) {
    (void)config;
    return 0;
}

void ynet_endpoint_destroy(YNET_ENDPOINT* ep) {
    (void)ep;
}

YNET_RESULT ynet_connect(YNET_ENDPOINT* ep, NET_PEER_ID transport_peer, f64 now_s, YNET_PEER_HANDLE* out_peer) {
    (void)ep;
    (void)transport_peer;
    (void)now_s;
    if (out_peer) *out_peer = YNET_PEER_HANDLE_INVALID;
    return YNET_ERR_UNSUPPORTED;
}

YNET_RESULT ynet_disconnect(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, f64 now_s) {
    (void)ep;
    (void)peer;
    (void)now_s;
    return YNET_ERR_UNSUPPORTED;
}

void ynet_disconnect_immediate(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer) {
    (void)ep;
    (void)peer;
}

YNET_RESULT ynet_send(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, u8 channel_id, const void* data, u32 size, f64 now_s) {
    (void)ep;
    (void)peer;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return YNET_ERR_UNSUPPORTED;
}

void ynet_update(YNET_ENDPOINT* ep, f64 now_s) {
    (void)ep;
    (void)now_s;
}

b8 ynet_poll_event(YNET_ENDPOINT* ep, YNET_EVENT* out_event) {
    (void)ep;
    if (out_event) *out_event = (YNET_EVENT){0};
    return false;
}

YNET_PEER_STATE ynet_peer_state(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer) {
    (void)ep;
    (void)peer;
    return YNET_PEER_DISCONNECTED;
}

b8 ynet_peer_info(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, YNET_PEER_INFO* out_info) {
    (void)ep;
    (void)peer;
    if (out_info) *out_info = (YNET_PEER_INFO){0};
    return false;
}

u32 ynet_peer_count(const YNET_ENDPOINT* ep) {
    (void)ep;
    return 0;
}

void ynet_stats(const YNET_ENDPOINT* ep, YNET_STATS* out_stats) {
    (void)ep;
    if (out_stats) *out_stats = (YNET_STATS){0};
}

u32 ynet_max_single_payload(const YNET_ENDPOINT* ep) {
    (void)ep;
    return 0;
}

#else  // !YNET_DISABLED

#include <limits.h>
#include <string.h>

#define YNET_WIRE_VERSION 1U

#define YNET_PKT_CLIENT_HELLO 0x01U
#define YNET_PKT_SERVER_COOKIE 0x02U
#define YNET_PKT_CLIENT_AUTH 0x03U
#define YNET_PKT_SERVER_ACCEPT 0x04U
#define YNET_PKT_DATA 0x05U
#define YNET_PKT_DISCONNECT 0x06U

// Handshake packet sizes (ServerCookie < ClientHello prevents amplification).
#define YNET_CLIENT_HELLO_SIZE 128U
#define YNET_SERVER_COOKIE_SIZE 74U
#define YNET_CLIENT_AUTH_AAD_SIZE 74U
#define YNET_CLIENT_AUTH_PLAIN_SIZE 16U
#define YNET_CLIENT_AUTH_SIZE (YNET_CLIENT_AUTH_AAD_SIZE + YNET_CLIENT_AUTH_PLAIN_SIZE + YNET_CRYPTO_TAG_SIZE)  // 106
#define YNET_SERVER_ACCEPT_PLAIN_SIZE 4U
#define YNET_SERVER_ACCEPT_SIZE (YNET_PROTECTED_HEADER_SIZE + YNET_SERVER_ACCEPT_PLAIN_SIZE + YNET_CRYPTO_TAG_SIZE)  // 36
#define YNET_DISCONNECT_PLAIN_SIZE 2U
#define YNET_DISCONNECT_SIZE (YNET_PROTECTED_HEADER_SIZE + YNET_DISCONNECT_PLAIN_SIZE + YNET_CRYPTO_TAG_SIZE)  // 34
#define YNET_MIN_MTU 256U

#define YNET_DEFAULT_MAX_PEERS 32U
#define YNET_DEFAULT_EVENT_CAP 256U
#define YNET_DEFAULT_RX_BUF_BYTES (256U * 1024U)
#define YNET_DEFAULT_CONNECT_TIMEOUT_S 5.0
#define YNET_DEFAULT_HANDSHAKE_RETRY_S 0.25
#define YNET_DEFAULT_IDLE_TIMEOUT_S 10.0
#define YNET_DEFAULT_KEEPALIVE_INTERVAL_S 0.5
#define YNET_DEFAULT_DISCONNECT_LINGER_S 0.25
#define YNET_DEFAULT_COOKIE_ROTATE_S 60.0
#define YNET_DEFAULT_COOKIE_MAX_AGE_S 10.0

static inline u32 ynet_le32_read(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static inline u64 ynet_le64_read(const u8* p) {
    return (u64)p[0] | ((u64)p[1] << 8) | ((u64)p[2] << 16) | ((u64)p[3] << 24) |
           ((u64)p[4] << 32) | ((u64)p[5] << 40) | ((u64)p[6] << 48) | ((u64)p[7] << 56);
}

static inline void ynet_le16_write(u8* p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

static inline void ynet_le32_write(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
}

static inline void ynet_le64_write(u8* p, u64 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
    p[4] = (u8)((v >> 32) & 0xFFU);
    p[5] = (u8)((v >> 40) & 0xFFU);
    p[6] = (u8)((v >> 48) & 0xFFU);
    p[7] = (u8)((v >> 56) & 0xFFU);
}

static inline u64 make_transport_peer_tag(NET_PEER_ID pid) {
    return ((u64)pid.generation << 32) | (u64)pid.index;
}

static inline u32 next_gen_u32(u32 gen) {
    gen++;
    return gen ? gen : 1U;
}

static u32 next_pow2_u32(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

typedef enum YNET_HS_STAGE {
    YNET_HS_NONE = 0,
    YNET_HS_WAIT_COOKIE = 1,
    YNET_HS_WAIT_ACCEPT = 2,
} YNET_HS_STAGE;

typedef struct YNET_PEER {
    u32 generation;
    YNET_PEER_STATE state;
    YNET_HS_STAGE hs_stage;
    NET_PEER_ID transport_peer;
    u32 connection_id;
    u32 negotiated_mtu;
    u64 client_salt;
    u64 server_salt;
    u32 cookie_ts_bucket;
    u8 cookie_mac[YNET_CRYPTO_COOKIE_MAC_SIZE];
    u8 remote_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE];
    YNET_SESSION_KEYS keys;
    YNET_REPLAY_WINDOW replay;
    u64 tx_nonce;
    f64 connect_start_s;
    f64 last_hs_send_s;
    f64 last_recv_s;
    f64 last_send_s;
    f64 disconnect_start_s;
    f64 last_disconnect_send_s;
    YNET_PEER_CHANNELS* channels;
} YNET_PEER;

typedef struct YNET_QUEUED_EVENT {
    YNET_EVENT_TYPE type;
    YNET_PEER_HANDLE peer;
    u8 channel_id;
    YNET_DISCONNECT_REASON reason;
    u32 rx_offset;
    u32 rx_size;
} YNET_QUEUED_EVENT;

struct YNET_ENDPOINT {
    ALLOCATOR allocator;
    NET_TRANSPORT* transport;
    u32 protocol_id;
    u32 max_peers;
    u32 max_packet_size;
    u32 max_plaintext_size;
    u32 active_peers;
    b8 accept_incoming;

    u8 local_secret[YNET_CRYPTO_SECRET_KEY_SIZE];
    u8 local_public[YNET_CRYPTO_PUBLIC_KEY_SIZE];
    u8 preshared_key[YNET_MAX_PSK_SIZE];
    u32 preshared_key_size;
    YNET_COOKIE_SECRETS cookie_secrets;

    f64 connect_timeout_s;
    f64 handshake_retry_s;
    f64 idle_timeout_s;
    f64 keepalive_interval_s;
    f64 disconnect_linger_s;
    f64 cookie_max_age_s;

    YNET_PEER* peers;
    POOL_ALLOCATOR frame_pool;
    b8 frame_pool_ready;

    YNET_QUEUED_EVENT* events;
    u32 event_capacity;
    u32 event_head;
    u32 event_tail;
    u32 event_count;

    u8* rx_ring;
    u32 rx_capacity;
    u32 rx_head;
    u32 rx_tail;
    u32 rx_used;
    u32 rx_wrap_pad;
    b8 has_active_rx_slice;
    u32 active_rx_offset;
    u32 active_rx_size;

    u8* wire_tx_buf;
    u8* wire_rx_buf;
    u8* plaintext_buf;

    YNET_STATS stats;
};

static void release_active_rx_slice(YNET_ENDPOINT* ep) {
    if (!ep || !ep->has_active_rx_slice) return;
    u32 off = ep->active_rx_offset;
    u32 sz = ep->active_rx_size;
    ep->has_active_rx_slice = false;
    ep->active_rx_offset = 0;
    ep->active_rx_size = 0;
    if (sz == 0) return;

    if (off == 0 && ep->rx_wrap_pad > 0 && ep->rx_head != 0) {
        if (ep->rx_used >= ep->rx_wrap_pad) {
            ep->rx_used -= ep->rx_wrap_pad;
        } else {
            ep->rx_used = 0;
        }
        ep->rx_wrap_pad = 0;
        ep->rx_head = 0;
    }
    ep->rx_head = off + sz;
    if (ep->rx_head >= ep->rx_capacity) ep->rx_head = 0;
    if (ep->rx_used >= sz) {
        ep->rx_used -= sz;
    } else {
        ep->rx_used = 0;
    }
    if (ep->rx_used == 0) {
        ep->rx_head = 0;
        ep->rx_tail = 0;
        ep->rx_wrap_pad = 0;
    }
}

static b8 rx_ring_reserve(YNET_ENDPOINT* ep, u32 size, u32* out_offset) {
    if (size == 0) {
        *out_offset = 0;
        return true;
    }
    if (size > ep->rx_capacity || ep->rx_used == ep->rx_capacity) return false;

    if (ep->rx_used == 0) {
        ep->rx_head = 0;
        ep->rx_tail = 0;
        ep->rx_wrap_pad = 0;
        *out_offset = 0;
        ep->rx_tail = size;
        ep->rx_used = size;
        return true;
    }

    if (ep->rx_tail > ep->rx_head) {
        u32 end_space = ep->rx_capacity - ep->rx_tail;
        if (size <= end_space) {
            *out_offset = ep->rx_tail;
            ep->rx_tail += size;
            ep->rx_used += size;
            return true;
        }
        if (size <= ep->rx_head) {
            ep->rx_wrap_pad = end_space;
            *out_offset = 0;
            ep->rx_tail = size;
            ep->rx_used += end_space + size;
            return true;
        }
        return false;
    }

    // rx_tail <= rx_head and rx_used > 0
    u32 mid_space = ep->rx_head - ep->rx_tail;
    if (size <= mid_space) {
        *out_offset = ep->rx_tail;
        ep->rx_tail += size;
        ep->rx_used += size;
        return true;
    }
    return false;
}

static b8 push_event(YNET_ENDPOINT* ep, YNET_EVENT_TYPE type, YNET_PEER_HANDLE peer, u8 channel_id, YNET_DISCONNECT_REASON reason, u32 rx_offset, u32 rx_size) {
    if (ep->event_count >= ep->event_capacity) {
        ep->stats.events_dropped_full++;
        return false;
    }
    YNET_QUEUED_EVENT* ev = &ep->events[ep->event_tail];
    ev->type = type;
    ev->peer = peer;
    ev->channel_id = channel_id;
    ev->reason = reason;
    ev->rx_offset = rx_offset;
    ev->rx_size = rx_size;
    ep->event_tail = (ep->event_tail + 1U) % ep->event_capacity;
    ep->event_count++;
    return true;
}

typedef struct YNET_DELIVERY_CTX {
    YNET_ENDPOINT* ep;
    YNET_PEER_HANDLE peer;
} YNET_DELIVERY_CTX;

static b8 on_channel_deliver_single(void* user_data, u8 channel_id, const u8* data, u32 size) {
    YNET_DELIVERY_CTX* ctx = (YNET_DELIVERY_CTX*)user_data;
    YNET_ENDPOINT* ep = ctx->ep;
    if (ep->event_count >= ep->event_capacity) return false;

    u32 offset = 0;
    if (!rx_ring_reserve(ep, size, &offset)) return false;
    if (size > 0 && data) {
        memcpy(ep->rx_ring + offset, data, (size_t)size);
    }
    return push_event(ep, YNET_EVENT_MESSAGE, ctx->peer, channel_id, YNET_DISCONNECT_NONE, offset, size);
}

static b8 on_channel_deliver_frags(
    void* user_data,
    u8 channel_id,
    const u8* const* frag_ptrs,
    const u16* frag_sizes,
    u32 frag_count,
    u32 total_size) {
    YNET_DELIVERY_CTX* ctx = (YNET_DELIVERY_CTX*)user_data;
    YNET_ENDPOINT* ep = ctx->ep;
    if (ep->event_count >= ep->event_capacity) return false;

    u32 offset = 0;
    if (!rx_ring_reserve(ep, total_size, &offset)) return false;
    u32 pos = offset;
    for (u32 i = 0; i < frag_count; ++i) {
        if (frag_sizes[i] > 0 && frag_ptrs[i]) {
            memcpy(ep->rx_ring + pos, frag_ptrs[i], (size_t)frag_sizes[i]);
            pos += (u32)frag_sizes[i];
        }
    }
    return push_event(ep, YNET_EVENT_MESSAGE, ctx->peer, channel_id, YNET_DISCONNECT_NONE, offset, total_size);
}

static YNET_PEER* resolve_peer(YNET_ENDPOINT* ep, YNET_PEER_HANDLE handle) {
    if (!ep || !ynet_peer_handle_is_valid(handle) || handle.index >= ep->max_peers) return 0;
    YNET_PEER* p = &ep->peers[handle.index];
    if (p->state == YNET_PEER_DISCONNECTED || p->generation != handle.generation) return 0;
    return p;
}

static const YNET_PEER* resolve_peer_const(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE handle) {
    if (!ep || !ynet_peer_handle_is_valid(handle) || handle.index >= ep->max_peers) return 0;
    const YNET_PEER* p = &ep->peers[handle.index];
    if (p->state == YNET_PEER_DISCONNECTED || p->generation != handle.generation) return 0;
    return p;
}

static YNET_PEER* find_peer_by_transport(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, u32* out_index) {
    for (u32 i = 0; i < ep->max_peers; ++i) {
        YNET_PEER* p = &ep->peers[i];
        if (p->state != YNET_PEER_DISCONNECTED && net_peer_id_equals(p->transport_peer, tpeer)) {
            if (out_index) *out_index = i;
            return p;
        }
    }
    return 0;
}

static YNET_PEER* allocate_peer_slot(YNET_ENDPOINT* ep, u32* out_index) {
    for (u32 i = 0; i < ep->max_peers; ++i) {
        if (ep->peers[i].state == YNET_PEER_DISCONNECTED) {
            if (out_index) *out_index = i;
            return &ep->peers[i];
        }
    }
    return 0;
}

static void release_peer_slot(YNET_ENDPOINT* ep, u32 peer_index, b8 emit_event, YNET_DISCONNECT_REASON reason) {
    YNET_PEER* p = &ep->peers[peer_index];
    if (p->state == YNET_PEER_DISCONNECTED) return;

    YNET_PEER_HANDLE old_handle = {peer_index, p->generation};
    YNET_CHANNEL_STATS ch_stats = {0};
    ynet_channels_stats(p->channels, &ch_stats);
    ep->stats.retransmissions += ch_stats.retransmissions;
    ep->stats.fragments_dropped_cap += ch_stats.fragments_dropped_cap;
    ep->stats.fragments_timed_out += ch_stats.fragments_timed_out;
    ep->stats.messages_dropped_stale += ch_stats.messages_dropped_stale;

    ynet_channels_reset(p->channels, ep->max_plaintext_size, 0.0);
    ynet_crypto_wipe(&p->keys, (u32)sizeof(p->keys));
    ynet_replay_window_reset(&p->replay);

    p->state = YNET_PEER_DISCONNECTED;
    p->hs_stage = YNET_HS_NONE;
    p->transport_peer = NET_PEER_ID_INVALID;
    p->connection_id = 0;
    p->negotiated_mtu = 0;
    p->client_salt = 0;
    p->server_salt = 0;
    p->cookie_ts_bucket = 0;
    ynet_crypto_wipe(p->cookie_mac, (u32)sizeof(p->cookie_mac));
    ynet_crypto_wipe(p->remote_pub, (u32)sizeof(p->remote_pub));
    p->tx_nonce = 0;
    p->generation = next_gen_u32(p->generation);

    if (ep->active_peers > 0) ep->active_peers--;
    ep->stats.active_peers = ep->active_peers;

    if (emit_event) {
        (void)push_event(ep, YNET_EVENT_DISCONNECTED, old_handle, 0, reason, 0, 0);
    }
}

static NET_TRANSPORT_RESULT send_wire(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, const void* data, u32 size) {
    NET_TRANSPORT_RESULT r = net_transport_send(ep->transport, tpeer, data, size);
    if (r == NET_TRANSPORT_OK) {
        ep->stats.packets_sent++;
        ep->stats.bytes_sent += (u64)size;
    }
    return r;
}

static void send_client_hello(YNET_ENDPOINT* ep, YNET_PEER* p, f64 now_s) {
    u8 pkt[YNET_CLIENT_HELLO_SIZE];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = YNET_WIRE_VERSION;
    pkt[1] = YNET_PKT_CLIENT_HELLO;
    ynet_le32_write(pkt + 4U, ep->protocol_id);
    ynet_le64_write(pkt + 8U, p->client_salt);
    memcpy(pkt + 16U, ep->local_public, YNET_CRYPTO_PUBLIC_KEY_SIZE);

    if (send_wire(ep, p->transport_peer, pkt, sizeof(pkt)) == NET_TRANSPORT_OK) {
        p->last_send_s = now_s;
    }
    p->last_hs_send_s = now_s;
}

static void send_client_auth(YNET_ENDPOINT* ep, YNET_PEER* p, f64 now_s) {
    u8 pkt[YNET_CLIENT_AUTH_SIZE];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = YNET_WIRE_VERSION;
    pkt[1] = YNET_PKT_CLIENT_AUTH;
    ynet_le32_write(pkt + 2U, ep->protocol_id);
    ynet_le64_write(pkt + 6U, p->client_salt);
    ynet_le64_write(pkt + 14U, p->server_salt);
    ynet_le32_write(pkt + 22U, p->cookie_ts_bucket);
    memcpy(pkt + 26U, ep->local_public, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    memcpy(pkt + 58U, p->cookie_mac, YNET_CRYPTO_COOKIE_MAC_SIZE);

    u8 plain[YNET_CLIENT_AUTH_PLAIN_SIZE];
    memset(plain, 0, sizeof(plain));
    ynet_le64_write(plain, p->client_salt ^ p->server_salt);
    ynet_le32_write(plain + 8U, ep->max_packet_size);

    u8 nonce[YNET_CRYPTO_NONCE_SIZE];
    ynet_crypto_make_nonce(p->keys.tx_nonce_prefix, 0ULL, nonce);
    if (ynet_crypto_aead_encrypt(
            p->keys.tx_key, nonce,
            pkt, YNET_CLIENT_AUTH_AAD_SIZE,
            plain, sizeof(plain),
            pkt + YNET_CLIENT_AUTH_AAD_SIZE,
            pkt + YNET_CLIENT_AUTH_AAD_SIZE + YNET_CLIENT_AUTH_PLAIN_SIZE)) {
        if (send_wire(ep, p->transport_peer, pkt, sizeof(pkt)) == NET_TRANSPORT_OK) {
            p->last_send_s = now_s;
        }
    }
    ynet_crypto_wipe(plain, sizeof(plain));
    p->last_hs_send_s = now_s;
}

static b8 send_protected_packet(
    YNET_ENDPOINT* ep,
    YNET_PEER* p,
    u8 pkt_type,
    u8 flags,
    const u8* plaintext,
    u32 plaintext_size,
    f64 now_s) {
    u32 wire_size = YNET_PROTECTED_HEADER_SIZE + plaintext_size + YNET_CRYPTO_TAG_SIZE;
    if (wire_size > ep->max_packet_size) return false;

    u64 pkt_nonce = p->tx_nonce++;
    u8* out = ep->wire_tx_buf;
    out[0] = YNET_WIRE_VERSION;
    out[1] = pkt_type;
    out[2] = flags;
    out[3] = 0;
    ynet_le32_write(out + 4U, p->connection_id);
    ynet_le64_write(out + 8U, pkt_nonce);

    u8 nonce[YNET_CRYPTO_NONCE_SIZE];
    ynet_crypto_make_nonce(p->keys.tx_nonce_prefix, pkt_nonce, nonce);
    if (!ynet_crypto_aead_encrypt(
            p->keys.tx_key, nonce,
            out, YNET_PROTECTED_HEADER_SIZE,
            plaintext, plaintext_size,
            out + YNET_PROTECTED_HEADER_SIZE,
            out + YNET_PROTECTED_HEADER_SIZE + plaintext_size)) {
        return false;
    }

    if (send_wire(ep, p->transport_peer, out, wire_size) == NET_TRANSPORT_OK) {
        p->last_send_s = now_s;
        return true;
    }
    return false;
}

static void send_server_accept(YNET_ENDPOINT* ep, YNET_PEER* p, f64 now_s) {
    u8 plain[YNET_SERVER_ACCEPT_PLAIN_SIZE];
    ynet_le32_write(plain, p->negotiated_mtu);
    (void)send_protected_packet(ep, p, YNET_PKT_SERVER_ACCEPT, 0, plain, sizeof(plain), now_s);
}

static void send_disconnect_packet(YNET_ENDPOINT* ep, YNET_PEER* p, u16 reason, f64 now_s) {
    u8 plain[YNET_DISCONNECT_PLAIN_SIZE];
    ynet_le16_write(plain, reason);
    (void)send_protected_packet(ep, p, YNET_PKT_DISCONNECT, 0, plain, sizeof(plain), now_s);
    p->last_disconnect_send_s = now_s;
}

static b8 derive_stateless_server_salt(
    const YNET_ENDPOINT* ep,
    u64 transport_peer_tag,
    u64 client_salt,
    u32 ts_bucket,
    u64* out_server_salt) {
    static const u8 salt_domain[12] = "ynet-v1-salt";
    u8 msg[12 + 8 + 8 + 4];
    memcpy(msg, salt_domain, 12);
    ynet_le64_write(msg + 12, transport_peer_tag);
    ynet_le64_write(msg + 20, client_salt);
    ynet_le32_write(msg + 28, ts_bucket);
    u8 hash[8];
    if (!ynet_crypto_blake2b_keyed(hash, sizeof(hash), ep->cookie_secrets.current_secret, YNET_CRYPTO_COOKIE_SECRET_SIZE, msg, sizeof(msg))) {
        return false;
    }
    *out_server_salt = ynet_le64_read(hash);
    return true;
}

static void handle_client_hello(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, const u8* raw, u32 size, f64 now_s) {
    if (!ep->accept_incoming || size < YNET_CLIENT_HELLO_SIZE) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u32 proto = ynet_le32_read(raw + 4U);
    if (proto != ep->protocol_id) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u64 client_salt = ynet_le64_read(raw + 8U);
    const u8* client_pub = raw + 16U;

    (void)ynet_cookie_secrets_maybe_rotate(&ep->cookie_secrets, now_s);
    u32 ts_bucket = (u32)(now_s >= 0.0 ? (u64)now_s : 0ULL);
    u64 peer_tag = make_transport_peer_tag(tpeer);
    u64 server_salt = 0;
    if (!derive_stateless_server_salt(ep, peer_tag, client_salt, ts_bucket, &server_salt)) {
        return;
    }

    u8 mac[YNET_CRYPTO_COOKIE_MAC_SIZE];
    if (!ynet_cookie_compute(ep->cookie_secrets.current_secret, peer_tag, client_salt, server_salt, client_pub, ts_bucket, mac)) {
        return;
    }

    u8 reply[YNET_SERVER_COOKIE_SIZE];
    reply[0] = YNET_WIRE_VERSION;
    reply[1] = YNET_PKT_SERVER_COOKIE;
    ynet_le32_write(reply + 2U, ep->protocol_id);
    ynet_le64_write(reply + 6U, client_salt);
    ynet_le64_write(reply + 14U, server_salt);
    ynet_le32_write(reply + 22U, ts_bucket);
    memcpy(reply + 26U, ep->local_public, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    memcpy(reply + 58U, mac, YNET_CRYPTO_COOKIE_MAC_SIZE);

    // Strictly stateless: zero peer table slots touched!
    if (send_wire(ep, tpeer, reply, sizeof(reply)) == NET_TRANSPORT_OK) {
        ep->stats.cookies_sent++;
    }
}

static void handle_server_cookie(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, const u8* raw, u32 size, f64 now_s) {
    if (size != YNET_SERVER_COOKIE_SIZE) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u32 proto = ynet_le32_read(raw + 2U);
    if (proto != ep->protocol_id) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u64 client_salt = ynet_le64_read(raw + 6U);
    u64 server_salt = ynet_le64_read(raw + 14U);
    u32 ts_bucket = ynet_le32_read(raw + 22U);
    const u8* server_pub = raw + 26U;
    const u8* mac = raw + 58U;

    YNET_PEER* p = find_peer_by_transport(ep, tpeer, 0);
    if (!p || p->state != YNET_PEER_CONNECTING || p->hs_stage != YNET_HS_WAIT_COOKIE || p->client_salt != client_salt) {
        ep->stats.packets_dropped_unauth++;
        return;
    }

    u8 shared[YNET_CRYPTO_KEY_SIZE];
    if (!ynet_crypto_x25519_shared(shared, ep->local_secret, server_pub)) {
        ep->stats.packets_dropped_crypto++;
        return;
    }

    YNET_SESSION_KEYS keys;
    b8 kdf_ok = ynet_crypto_derive_session_keys(
        shared, ep->local_public, server_pub,
        ep->preshared_key_size > 0 ? ep->preshared_key : 0, ep->preshared_key_size,
        client_salt, server_salt, false, &keys);
    ynet_crypto_wipe(shared, sizeof(shared));
    if (!kdf_ok) {
        ep->stats.packets_dropped_crypto++;
        return;
    }

    p->keys = keys;
    ynet_crypto_wipe(&keys, sizeof(keys));
    p->server_salt = server_salt;
    p->cookie_ts_bucket = ts_bucket;
    memcpy(p->cookie_mac, mac, YNET_CRYPTO_COOKIE_MAC_SIZE);
    memcpy(p->remote_pub, server_pub, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    p->tx_nonce = 1ULL;  // Nonce 0 is reserved for ClientAuth
    p->hs_stage = YNET_HS_WAIT_ACCEPT;
    p->last_recv_s = now_s;
    send_client_auth(ep, p, now_s);
}

static void handle_client_auth(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, const u8* raw, u32 size, f64 now_s) {
    if (!ep->accept_incoming || size != YNET_CLIENT_AUTH_SIZE) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u32 proto = ynet_le32_read(raw + 2U);
    if (proto != ep->protocol_id) {
        ep->stats.packets_dropped_unauth++;
        return;
    }
    u64 client_salt = ynet_le64_read(raw + 6U);
    u64 server_salt = ynet_le64_read(raw + 14U);
    u32 ts_bucket = ynet_le32_read(raw + 22U);
    const u8* client_pub = raw + 26U;
    const u8* cookie_mac = raw + 58U;

    (void)ynet_cookie_secrets_maybe_rotate(&ep->cookie_secrets, now_s);
    u64 peer_tag = make_transport_peer_tag(tpeer);
    if (!ynet_cookie_verify(&ep->cookie_secrets, now_s, ep->cookie_max_age_s, peer_tag, client_salt, server_salt, client_pub, ts_bucket, cookie_mac)) {
        ep->stats.cookies_rejected++;
        return;
    }

    // Handle duplicate ClientAuth retransmit for an already-connected session.
    u32 existing_idx = 0;
    YNET_PEER* existing = find_peer_by_transport(ep, tpeer, &existing_idx);
    if (existing && existing->state == YNET_PEER_CONNECTED &&
        existing->client_salt == client_salt && existing->server_salt == server_salt) {
        send_server_accept(ep, existing, now_s);
        return;
    }

    // Verify X25519 + AEAD BEFORE mutating or allocating any peer table slot!
    u8 shared[YNET_CRYPTO_KEY_SIZE];
    if (!ynet_crypto_x25519_shared(shared, ep->local_secret, client_pub)) {
        ep->stats.packets_dropped_crypto++;
        return;
    }

    YNET_SESSION_KEYS keys;
    b8 kdf_ok = ynet_crypto_derive_session_keys(
        shared, client_pub, ep->local_public,
        ep->preshared_key_size > 0 ? ep->preshared_key : 0, ep->preshared_key_size,
        client_salt, server_salt, true, &keys);
    ynet_crypto_wipe(shared, sizeof(shared));
    if (!kdf_ok) {
        ep->stats.packets_dropped_crypto++;
        return;
    }

    u8 nonce[YNET_CRYPTO_NONCE_SIZE];
    u8 plain[YNET_CLIENT_AUTH_PLAIN_SIZE];
    ynet_crypto_make_nonce(keys.rx_nonce_prefix, 0ULL, nonce);
    if (!ynet_crypto_aead_decrypt(
            keys.rx_key, nonce,
            raw, YNET_CLIENT_AUTH_AAD_SIZE,
            raw + YNET_CLIENT_AUTH_AAD_SIZE, YNET_CLIENT_AUTH_PLAIN_SIZE,
            raw + YNET_CLIENT_AUTH_AAD_SIZE + YNET_CLIENT_AUTH_PLAIN_SIZE,
            plain)) {
        ynet_crypto_wipe(&keys, sizeof(keys));
        ep->stats.packets_dropped_crypto++;
        return;
    }

    u64 magic = ynet_le64_read(plain);
    u32 client_mtu = ynet_le32_read(plain + 8U);
    ynet_crypto_wipe(plain, sizeof(plain));
    if (magic != (client_salt ^ server_salt) || client_mtu < YNET_MIN_MTU) {
        ynet_crypto_wipe(&keys, sizeof(keys));
        ep->stats.packets_dropped_crypto++;
        return;
    }

    // Authenticated! If an older peer exists for this transport handle (reconnect), replace it cleanly.
    if (existing) {
        release_peer_slot(ep, existing_idx, true, YNET_DISCONNECT_REPLACED);
    }

    u32 slot_idx = 0;
    YNET_PEER* p = allocate_peer_slot(ep, &slot_idx);
    if (!p) {
        ynet_crypto_wipe(&keys, sizeof(keys));
        ep->stats.packets_dropped_unauth++;
        return;
    }

    u32 conn_id = 0;
    (void)ynet_crypto_random_bytes((u8*)&conn_id, sizeof(conn_id));
    if (conn_id == 0) conn_id = 1U;

    u32 negotiated_mtu = client_mtu < ep->max_packet_size ? client_mtu : ep->max_packet_size;
    u32 negotiated_plain = negotiated_mtu > YNET_WIRE_OVERHEAD_SIZE ? (negotiated_mtu - YNET_WIRE_OVERHEAD_SIZE) : 0U;

    p->state = YNET_PEER_CONNECTED;
    p->hs_stage = YNET_HS_NONE;
    p->transport_peer = tpeer;
    p->connection_id = conn_id;
    p->negotiated_mtu = negotiated_mtu;
    p->client_salt = client_salt;
    p->server_salt = server_salt;
    p->cookie_ts_bucket = ts_bucket;
    memcpy(p->remote_pub, client_pub, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    p->keys = keys;
    ynet_crypto_wipe(&keys, sizeof(keys));
    ynet_replay_window_reset(&p->replay);
    ynet_replay_window_accept(&p->replay, 0ULL);  // Nonce 0 used by ClientAuth
    p->tx_nonce = 1ULL;
    p->last_recv_s = now_s;
    p->last_send_s = now_s;
    ynet_channels_reset(p->channels, negotiated_plain, now_s);

    ep->active_peers++;
    ep->stats.active_peers = ep->active_peers;

    send_server_accept(ep, p, now_s);
    (void)push_event(ep, YNET_EVENT_CONNECTED, (YNET_PEER_HANDLE){slot_idx, p->generation}, 0, YNET_DISCONNECT_NONE, 0, 0);
}

static void handle_protected_packet(YNET_ENDPOINT* ep, NET_PEER_ID tpeer, const u8* raw, u32 size, f64 now_s) {
    if (size < YNET_WIRE_OVERHEAD_SIZE) {
        ep->stats.packets_dropped_unauth++;
        return;
    }

    u8 pkt_type = raw[1];
    u8 pkt_flags = raw[2];
    u32 conn_id = ynet_le32_read(raw + 4U);
    u64 pkt_nonce = ynet_le64_read(raw + 8U);
    u32 ct_size = size - YNET_WIRE_OVERHEAD_SIZE;
    const u8* ct = raw + YNET_PROTECTED_HEADER_SIZE;
    const u8* tag = raw + YNET_PROTECTED_HEADER_SIZE + ct_size;

    u32 peer_idx = 0;
    YNET_PEER* p = find_peer_by_transport(ep, tpeer, &peer_idx);
    if (!p) {
        ep->stats.packets_dropped_unauth++;
        return;
    }

    if (pkt_type == YNET_PKT_SERVER_ACCEPT) {
        if (p->state != YNET_PEER_CONNECTING || p->hs_stage != YNET_HS_WAIT_ACCEPT || ct_size != YNET_SERVER_ACCEPT_PLAIN_SIZE) {
            ep->stats.packets_dropped_unauth++;
            return;
        }
    } else {
        if ((p->state != YNET_PEER_CONNECTED && p->state != YNET_PEER_DISCONNECTING) || conn_id != p->connection_id) {
            ep->stats.packets_dropped_unauth++;
            return;
        }
    }

    if (!ynet_replay_window_check(&p->replay, pkt_nonce)) {
        ep->stats.packets_dropped_replay++;
        return;
    }

    u8 nonce[YNET_CRYPTO_NONCE_SIZE];
    ynet_crypto_make_nonce(p->keys.rx_nonce_prefix, pkt_nonce, nonce);
    if (!ynet_crypto_aead_decrypt(
            p->keys.rx_key, nonce,
            raw, YNET_PROTECTED_HEADER_SIZE,
            ct, ct_size,
            tag, ep->plaintext_buf)) {
        ep->stats.packets_dropped_crypto++;
        return;
    }

    // Authenticated! Advance replay window and activity timestamp.
    ynet_replay_window_accept(&p->replay, pkt_nonce);
    p->last_recv_s = now_s;

    if (pkt_type == YNET_PKT_SERVER_ACCEPT) {
        u32 server_mtu = ynet_le32_read(ep->plaintext_buf);
        if (server_mtu < YNET_MIN_MTU) {
            ep->stats.packets_dropped_crypto++;
            return;
        }
        p->connection_id = conn_id;
        p->negotiated_mtu = server_mtu < ep->max_packet_size ? server_mtu : ep->max_packet_size;
        u32 negotiated_plain = p->negotiated_mtu > YNET_WIRE_OVERHEAD_SIZE ? (p->negotiated_mtu - YNET_WIRE_OVERHEAD_SIZE) : 0U;
        p->state = YNET_PEER_CONNECTED;
        p->hs_stage = YNET_HS_NONE;
        ynet_channels_reset(p->channels, negotiated_plain, now_s);
        (void)push_event(ep, YNET_EVENT_CONNECTED, (YNET_PEER_HANDLE){peer_idx, p->generation}, 0, YNET_DISCONNECT_NONE, 0, 0);
        return;
    }

    if (pkt_type == YNET_PKT_DISCONNECT) {
        if (ct_size < YNET_DISCONNECT_PLAIN_SIZE) return;
        release_peer_slot(ep, peer_idx, true, YNET_DISCONNECT_REMOTE);
        return;
    }

    if (pkt_type == YNET_PKT_DATA) {
        YNET_DELIVERY_CTX dctx = {.ep = ep, .peer = {peer_idx, p->generation}};
        (void)ynet_channels_process_packet(
            p->channels, pkt_flags,
            ep->plaintext_buf, ct_size, now_s,
            on_channel_deliver_single, on_channel_deliver_frags, &dctx);
    }
}

YNET_ENDPOINT* ynet_endpoint_create(const YNET_CONFIG* config) {
    if (!config || !config->transport || !net_transport_is_valid(config->transport)) return 0;
    if (config->preshared_key_size > YNET_MAX_PSK_SIZE) return 0;
    if (config->preshared_key_size > 0 && !config->preshared_key) return 0;

    u32 transport_max = net_transport_max_packet_size(config->transport);
    u32 default_mtu = transport_max < NET_TRANSPORT_DEFAULT_MTU ? transport_max : NET_TRANSPORT_DEFAULT_MTU;
    u32 max_pkt = config->max_packet_size > 0 ? config->max_packet_size : default_mtu;
    if (max_pkt > transport_max) max_pkt = transport_max;
    if (max_pkt < YNET_MIN_MTU) return 0;

    u32 max_peers = config->max_peers > 0 ? config->max_peers : YNET_DEFAULT_MAX_PEERS;
    if (max_peers > 4096U) return 0;
    u32 event_cap = config->event_queue_capacity > 0 ? config->event_queue_capacity : YNET_DEFAULT_EVENT_CAP;
    u32 rx_cap = config->rx_buffer_bytes > 0 ? config->rx_buffer_bytes : YNET_DEFAULT_RX_BUF_BYTES;
    u32 max_plain = max_pkt - YNET_WIRE_OVERHEAD_SIZE;

    u32 pool_elem = max_plain;
    if (pool_elem < 64U) pool_elem = 64U;
    u32 min_pool_blocks = max_peers * 128U;
    if (min_pool_blocks < 256U) min_pool_blocks = 256U;
    u32 pool_blocks = config->frame_pool_blocks > 0 ? config->frame_pool_blocks : min_pool_blocks;
    pool_blocks = next_pow2_u32(pool_blocks);

    ALLOCATOR alloc = config->allocator.vtable ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    YNET_ENDPOINT* ep = (YNET_ENDPOINT*)allocator_allocate(&alloc, sizeof(YNET_ENDPOINT), 16, MEMORY_TAG_NET);
    if (!ep) return 0;

    ep->allocator = alloc;
    ep->transport = config->transport;
    ep->protocol_id = config->protocol_id > 0 ? config->protocol_id : YNET_DEFAULT_PROTOCOL_ID;
    ep->max_peers = max_peers;
    ep->max_packet_size = max_pkt;
    ep->max_plaintext_size = max_plain;
    ep->accept_incoming = config->accept_incoming;
    ep->event_capacity = event_cap;
    ep->rx_capacity = rx_cap;
    ep->connect_timeout_s = config->connect_timeout_s > 0.0 ? config->connect_timeout_s : YNET_DEFAULT_CONNECT_TIMEOUT_S;
    ep->handshake_retry_s = config->handshake_retry_s > 0.0 ? config->handshake_retry_s : YNET_DEFAULT_HANDSHAKE_RETRY_S;
    ep->idle_timeout_s = config->idle_timeout_s > 0.0 ? config->idle_timeout_s : YNET_DEFAULT_IDLE_TIMEOUT_S;
    ep->keepalive_interval_s = config->keepalive_interval_s > 0.0 ? config->keepalive_interval_s : YNET_DEFAULT_KEEPALIVE_INTERVAL_S;
    ep->disconnect_linger_s = config->disconnect_linger_s > 0.0 ? config->disconnect_linger_s : YNET_DEFAULT_DISCONNECT_LINGER_S;
    ep->cookie_max_age_s = config->cookie_max_age_s > 0.0 ? config->cookie_max_age_s : YNET_DEFAULT_COOKIE_MAX_AGE_S;
    ep->stats.max_peers = max_peers;

    if (config->preshared_key_size > 0) {
        memcpy(ep->preshared_key, config->preshared_key, (size_t)config->preshared_key_size);
        ep->preshared_key_size = config->preshared_key_size;
    }

    if (!ynet_crypto_x25519_keypair(ep->local_secret, ep->local_public)) {
        ynet_endpoint_destroy(ep);
        return 0;
    }

    if (ep->accept_incoming) {
        f64 rotate_s = config->cookie_rotate_interval_s > 0.0 ? config->cookie_rotate_interval_s : YNET_DEFAULT_COOKIE_ROTATE_S;
        if (!ynet_cookie_secrets_init(&ep->cookie_secrets, 0.0, rotate_s)) {
            ynet_endpoint_destroy(ep);
            return 0;
        }
    }

    POOL_ALLOCATOR_CONFIG pool_cfg = {
        .element_size = pool_elem,
        .element_alignment = 16U,
        .page_capacity = pool_blocks,
        .max_pages = 1U,
        .allocator = alloc,
    };
    if (!pool_allocator_create(&pool_cfg, &ep->frame_pool)) {
        ynet_endpoint_destroy(ep);
        return 0;
    }
    ep->frame_pool_ready = true;

    // Pre-warm the single pool page upfront so steady-state ticks perform zero heap allocations.
    void* warm_ptr = 0;
    POOL_HANDLE warm = pool_allocator_allocate(&ep->frame_pool, &warm_ptr);
    if (!pool_handle_is_valid(warm)) {
        ynet_endpoint_destroy(ep);
        return 0;
    }
    pool_allocator_clear(&ep->frame_pool);

    ep->peers = (YNET_PEER*)allocator_allocate(&alloc, (u64)max_peers * sizeof(YNET_PEER), 16, MEMORY_TAG_NET);
    ep->events = (YNET_QUEUED_EVENT*)allocator_allocate(&alloc, (u64)event_cap * sizeof(YNET_QUEUED_EVENT), 16, MEMORY_TAG_NET);
    ep->rx_ring = (u8*)allocator_allocate(&alloc, (u64)rx_cap, 16, MEMORY_TAG_NET);
    ep->wire_tx_buf = (u8*)allocator_allocate(&alloc, (u64)max_pkt, 16, MEMORY_TAG_NET);
    ep->wire_rx_buf = (u8*)allocator_allocate(&alloc, (u64)max_pkt, 16, MEMORY_TAG_NET);
    ep->plaintext_buf = (u8*)allocator_allocate(&alloc, (u64)max_pkt, 16, MEMORY_TAG_NET);
    if (!ep->peers || !ep->events || !ep->rx_ring || !ep->wire_tx_buf || !ep->wire_rx_buf || !ep->plaintext_buf) {
        ynet_endpoint_destroy(ep);
        return 0;
    }

    for (u32 i = 0; i < max_peers; ++i) {
        ep->peers[i].generation = 1U;
        ep->peers[i].state = YNET_PEER_DISCONNECTED;
        ep->peers[i].channels = ynet_channels_create(
            &config->channels, max_plain, YNET_WIRE_OVERHEAD_SIZE, &ep->frame_pool, &alloc);
        if (!ep->peers[i].channels) {
            ynet_endpoint_destroy(ep);
            return 0;
        }
    }

    return ep;
}

void ynet_endpoint_destroy(YNET_ENDPOINT* ep) {
    if (!ep) return;

    ALLOCATOR alloc = ep->allocator;
    if (ep->peers) {
        for (u32 i = 0; i < ep->max_peers; ++i) {
            ynet_crypto_wipe(&ep->peers[i].keys, (u32)sizeof(ep->peers[i].keys));
            ynet_crypto_wipe(ep->peers[i].cookie_mac, (u32)sizeof(ep->peers[i].cookie_mac));
            ynet_crypto_wipe(ep->peers[i].remote_pub, (u32)sizeof(ep->peers[i].remote_pub));
            if (ep->peers[i].channels) {
                ynet_channels_destroy(ep->peers[i].channels);
                ep->peers[i].channels = 0;
            }
        }
        allocator_free(&alloc, ep->peers, (u64)ep->max_peers * sizeof(YNET_PEER));
        ep->peers = 0;
    }

    if (ep->frame_pool_ready) {
        pool_allocator_destroy(&ep->frame_pool);
        ep->frame_pool_ready = false;
    }

    if (ep->events) allocator_free(&alloc, ep->events, (u64)ep->event_capacity * sizeof(YNET_QUEUED_EVENT));
    if (ep->rx_ring) allocator_free(&alloc, ep->rx_ring, (u64)ep->rx_capacity);
    if (ep->wire_tx_buf) allocator_free(&alloc, ep->wire_tx_buf, (u64)ep->max_packet_size);
    if (ep->wire_rx_buf) allocator_free(&alloc, ep->wire_rx_buf, (u64)ep->max_packet_size);
    if (ep->plaintext_buf) allocator_free(&alloc, ep->plaintext_buf, (u64)ep->max_packet_size);

    ynet_crypto_wipe(ep->local_secret, (u32)sizeof(ep->local_secret));
    ynet_crypto_wipe(ep->preshared_key, (u32)sizeof(ep->preshared_key));
    ynet_cookie_secrets_wipe(&ep->cookie_secrets);

    allocator_free(&alloc, ep, sizeof(YNET_ENDPOINT));
}

YNET_RESULT ynet_connect(YNET_ENDPOINT* ep, NET_PEER_ID transport_peer, f64 now_s, YNET_PEER_HANDLE* out_peer) {
    if (out_peer) *out_peer = YNET_PEER_HANDLE_INVALID;
    if (!ep || !net_peer_id_is_valid(transport_peer)) return YNET_ERR_INVALID;

    if (find_peer_by_transport(ep, transport_peer, 0) != 0) {
        return YNET_ERR_INVALID;
    }

    u32 idx = 0;
    YNET_PEER* p = allocate_peer_slot(ep, &idx);
    if (!p) return YNET_ERR_PEER_LIMIT;

    u64 client_salt = 0;
    if (!ynet_crypto_random_bytes((u8*)&client_salt, sizeof(client_salt))) {
        return YNET_ERR_CRYPTO;
    }
    if (client_salt == 0) client_salt = 1ULL;

    p->state = YNET_PEER_CONNECTING;
    p->hs_stage = YNET_HS_WAIT_COOKIE;
    p->transport_peer = transport_peer;
    p->connection_id = 0;
    p->negotiated_mtu = ep->max_packet_size;
    p->client_salt = client_salt;
    p->server_salt = 0;
    p->cookie_ts_bucket = 0;
    p->tx_nonce = 0;
    p->connect_start_s = now_s;
    p->last_hs_send_s = now_s;
    p->last_recv_s = now_s;
    p->last_send_s = now_s;
    ynet_replay_window_reset(&p->replay);
    ynet_channels_reset(p->channels, ep->max_plaintext_size, now_s);

    ep->active_peers++;
    ep->stats.active_peers = ep->active_peers;

    send_client_hello(ep, p, now_s);
    if (out_peer) *out_peer = (YNET_PEER_HANDLE){idx, p->generation};
    return YNET_OK;
}

YNET_RESULT ynet_disconnect(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, f64 now_s) {
    if (!ep) return YNET_ERR_INVALID;
    YNET_PEER* p = resolve_peer(ep, peer);
    if (!p) return YNET_ERR_UNKNOWN_PEER;

    if (p->state == YNET_PEER_CONNECTING) {
        release_peer_slot(ep, peer.index, true, YNET_DISCONNECT_LOCAL);
        return YNET_OK;
    }
    if (p->state == YNET_PEER_DISCONNECTING) {
        return YNET_OK;
    }

    p->state = YNET_PEER_DISCONNECTING;
    p->disconnect_start_s = now_s;
    send_disconnect_packet(ep, p, (u16)YNET_DISCONNECT_REMOTE, now_s);
    return YNET_OK;
}

void ynet_disconnect_immediate(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer) {
    if (!ep) return;
    YNET_PEER* p = resolve_peer(ep, peer);
    if (!p) return;
    release_peer_slot(ep, peer.index, true, YNET_DISCONNECT_LOCAL);
}

YNET_RESULT ynet_send(YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, u8 channel_id, const void* data, u32 size, f64 now_s) {
    if (!ep) return YNET_ERR_INVALID;
    YNET_PEER* p = resolve_peer(ep, peer);
    if (!p) return YNET_ERR_UNKNOWN_PEER;
    if (p->state != YNET_PEER_CONNECTED) return YNET_ERR_NOT_CONNECTED;

    YNET_CH_RESULT r = ynet_channels_send(p->channels, channel_id, data, size, now_s);
    switch (r) {
        case YNET_CH_OK: return YNET_OK;
        case YNET_CH_ERR_TOO_LARGE: return YNET_ERR_TOO_LARGE;
        case YNET_CH_ERR_WOULD_BLOCK: return YNET_ERR_WOULD_BLOCK;
        case YNET_CH_ERR_NO_BUFFERS: return YNET_ERR_NO_MEMORY;
        default: return YNET_ERR_INVALID;
    }
}

void ynet_update(YNET_ENDPOINT* ep, f64 now_s) {
    if (!ep) return;
    release_active_rx_slice(ep);

    if (ep->accept_incoming && ep->cookie_secrets.initialized) {
        if (ep->cookie_secrets.last_rotate_s == 0.0 && now_s > 0.0) {
            ep->cookie_secrets.last_rotate_s = now_s;
        }
        (void)ynet_cookie_secrets_maybe_rotate(&ep->cookie_secrets, now_s);
    }

    net_transport_poll(ep->transport, now_s);

    // 1. Drain incoming packets from transport.
    for (;;) {
        u32 rx_size = 0;
        NET_PEER_ID from_peer = NET_PEER_ID_INVALID;
        NET_TRANSPORT_RESULT tr = net_transport_recv(ep->transport, ep->wire_rx_buf, ep->max_packet_size, &rx_size, &from_peer);
        if (tr == NET_TRANSPORT_EMPTY) break;
        if (tr != NET_TRANSPORT_OK) {
            ep->stats.packets_dropped_unauth++;
            break;
        }

        ep->stats.packets_received++;
        ep->stats.bytes_received += (u64)rx_size;

        if (rx_size < 2U || ep->wire_rx_buf[0] != YNET_WIRE_VERSION) {
            ep->stats.packets_dropped_unauth++;
            continue;
        }

        u8 pkt_type = ep->wire_rx_buf[1];
        switch (pkt_type) {
            case YNET_PKT_CLIENT_HELLO:
                handle_client_hello(ep, from_peer, ep->wire_rx_buf, rx_size, now_s);
                break;
            case YNET_PKT_SERVER_COOKIE:
                handle_server_cookie(ep, from_peer, ep->wire_rx_buf, rx_size, now_s);
                break;
            case YNET_PKT_CLIENT_AUTH:
                handle_client_auth(ep, from_peer, ep->wire_rx_buf, rx_size, now_s);
                break;
            case YNET_PKT_SERVER_ACCEPT:
            case YNET_PKT_DATA:
            case YNET_PKT_DISCONNECT:
                handle_protected_packet(ep, from_peer, ep->wire_rx_buf, rx_size, now_s);
                break;
            default:
                ep->stats.packets_dropped_unauth++;
                break;
        }
    }

    // 2. Drive peer state machines, timers, keepalives, and outgoing DATA packets.
    for (u32 i = 0; i < ep->max_peers; ++i) {
        YNET_PEER* p = &ep->peers[i];
        if (p->state == YNET_PEER_DISCONNECTED) continue;

        if (net_transport_peer_state(ep->transport, p->transport_peer) == NET_PEER_DISCONNECTED) {
            release_peer_slot(ep, i, true, YNET_DISCONNECT_TRANSPORT_LOST);
            continue;
        }

        if (p->state == YNET_PEER_CONNECTING) {
            if (now_s - p->connect_start_s >= ep->connect_timeout_s) {
                release_peer_slot(ep, i, true, YNET_DISCONNECT_CONNECT_TIMEOUT);
                continue;
            }
            if (now_s - p->last_hs_send_s >= ep->handshake_retry_s) {
                if (p->hs_stage == YNET_HS_WAIT_COOKIE) {
                    send_client_hello(ep, p, now_s);
                } else if (p->hs_stage == YNET_HS_WAIT_ACCEPT) {
                    send_client_auth(ep, p, now_s);
                }
            }
            continue;
        }

        if (p->state == YNET_PEER_DISCONNECTING) {
            if (now_s - p->disconnect_start_s >= ep->disconnect_linger_s) {
                release_peer_slot(ep, i, true, YNET_DISCONNECT_LOCAL);
                continue;
            }
            if (now_s - p->last_disconnect_send_s >= 0.05) {
                send_disconnect_packet(ep, p, (u16)YNET_DISCONNECT_REMOTE, now_s);
            }
            continue;
        }

        // YNET_PEER_CONNECTED
        if (now_s - p->last_recv_s >= ep->idle_timeout_s) {
            release_peer_slot(ep, i, true, YNET_DISCONNECT_TIMEOUT);
            continue;
        }

        YNET_DELIVERY_CTX dctx = {.ep = ep, .peer = {i, p->generation}};
        ynet_channels_tick(p->channels, now_s, on_channel_deliver_single, on_channel_deliver_frags, &dctx);

        b8 need_keepalive = (now_s - p->last_send_s >= ep->keepalive_interval_s);
        for (u32 burst = 0; burst < 16U; ++burst) {
            u8 flags = 0;
            u32 out_size = 0;
            if (!ynet_channels_build_packet(
                    p->channels, now_s, (burst == 0 && need_keepalive),
                    &flags, ep->plaintext_buf, ep->max_plaintext_size, &out_size)) {
                break;
            }
            if (!send_protected_packet(ep, p, YNET_PKT_DATA, flags, ep->plaintext_buf, out_size, now_s)) {
                break;
            }
            need_keepalive = false;
        }
    }
}

b8 ynet_poll_event(YNET_ENDPOINT* ep, YNET_EVENT* out_event) {
    if (out_event) *out_event = (YNET_EVENT){0};
    if (!ep || !out_event) return false;

    release_active_rx_slice(ep);

    if (ep->event_count == 0) return false;

    YNET_QUEUED_EVENT ev = ep->events[ep->event_head];
    ep->event_head = (ep->event_head + 1U) % ep->event_capacity;
    ep->event_count--;

    out_event->type = ev.type;
    out_event->peer = ev.peer;
    out_event->channel_id = ev.channel_id;
    out_event->reason = ev.reason;
    out_event->data_size = ev.rx_size;
    if (ev.type == YNET_EVENT_MESSAGE && ev.rx_size > 0) {
        out_event->data = ep->rx_ring + ev.rx_offset;
        ep->has_active_rx_slice = true;
        ep->active_rx_offset = ev.rx_offset;
        ep->active_rx_size = ev.rx_size;
    } else {
        out_event->data = 0;
    }
    return true;
}

YNET_PEER_STATE ynet_peer_state(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer) {
    const YNET_PEER* p = resolve_peer_const(ep, peer);
    return p ? p->state : YNET_PEER_DISCONNECTED;
}

b8 ynet_peer_info(const YNET_ENDPOINT* ep, YNET_PEER_HANDLE peer, YNET_PEER_INFO* out_info) {
    if (out_info) *out_info = (YNET_PEER_INFO){0};
    if (!ep || !out_info) return false;
    const YNET_PEER* p = resolve_peer_const(ep, peer);
    if (!p) return false;

    out_info->state = p->state;
    out_info->transport_peer = p->transport_peer;
    out_info->connection_id = p->connection_id;
    out_info->negotiated_mtu = p->negotiated_mtu;
    out_info->last_recv_s = p->last_recv_s;
    out_info->last_send_s = p->last_send_s;
    ynet_channels_rtt_stats(p->channels, &out_info->rtt);
    ynet_channels_stats(p->channels, &out_info->channels);
    out_info->send_rate_bps = ynet_channels_send_rate_bps(p->channels);
    out_info->reassembly_bytes_used = ynet_channels_reassembly_bytes_used(p->channels);
    out_info->pending_reliable_frames = ynet_channels_pending_reliable_count(p->channels);
    return true;
}

u32 ynet_peer_count(const YNET_ENDPOINT* ep) {
    return ep ? ep->active_peers : 0;
}

void ynet_stats(const YNET_ENDPOINT* ep, YNET_STATS* out_stats) {
    if (!out_stats) return;
    if (!ep) {
        *out_stats = (YNET_STATS){0};
        return;
    }
    *out_stats = ep->stats;
    out_stats->active_peers = ep->active_peers;
    out_stats->max_peers = ep->max_peers;
    for (u32 i = 0; i < ep->max_peers; ++i) {
        if (ep->peers[i].state == YNET_PEER_DISCONNECTED) continue;
        YNET_CHANNEL_STATS ch = {0};
        ynet_channels_stats(ep->peers[i].channels, &ch);
        out_stats->retransmissions += ch.retransmissions;
        out_stats->fragments_dropped_cap += ch.fragments_dropped_cap;
        out_stats->fragments_timed_out += ch.fragments_timed_out;
        out_stats->messages_dropped_stale += ch.messages_dropped_stale;
    }
}

u32 ynet_max_single_payload(const YNET_ENDPOINT* ep) {
    if (!ep || !ep->peers || ep->max_peers == 0) return 0;
    return ynet_channels_max_single_payload(ep->peers[0].channels);
}

#endif  // !YNET_DISABLED
