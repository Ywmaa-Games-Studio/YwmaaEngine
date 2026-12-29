#include "net/net_transport_webrtc.h"

#ifdef YNET_DISABLED

b8 net_transport_webrtc_is_available(void) {
    return false;
}

b8 net_transport_webrtc_validate_ice_server(const NET_WEBRTC_ICE_SERVER* server) {
    (void)server;
    return false;
}

b8 net_transport_webrtc_register_plugin(const NET_WEBRTC_PLUGIN* plugin) {
    (void)plugin;
    return false;
}

b8 net_transport_webrtc_create(const NET_TRANSPORT_WEBRTC_CONFIG* config, NET_TRANSPORT* out_transport) {
    (void)config;
    if (out_transport) *out_transport = (NET_TRANSPORT){0};
    return false;
}

NET_PEER_ID net_transport_webrtc_create_peer(NET_TRANSPORT* transport, b8 is_offerer) {
    (void)transport;
    (void)is_offerer;
    return NET_PEER_ID_INVALID;
}

b8 net_transport_webrtc_set_remote_description(NET_TRANSPORT* transport, NET_PEER_ID peer, b8 is_offer, const char* sdp) {
    (void)transport;
    (void)peer;
    (void)is_offer;
    (void)sdp;
    return false;
}

b8 net_transport_webrtc_add_ice_candidate(NET_TRANSPORT* transport, NET_PEER_ID peer, const char* candidate, const char* mid) {
    (void)transport;
    (void)peer;
    (void)candidate;
    (void)mid;
    return false;
}

b8 net_transport_webrtc_poll_signal(
    NET_TRANSPORT* transport,
    NET_WEBRTC_SIGNAL_EVENT* out_event,
    char* out_payload,
    u32 payload_capacity) {
    (void)transport;
    if (out_event) *out_event = (NET_WEBRTC_SIGNAL_EVENT){0};
    if (out_payload && payload_capacity > 0) out_payload[0] = '\0';
    return false;
}

u32 net_transport_webrtc_peer_count(const NET_TRANSPORT* transport) {
    (void)transport;
    return 0;
}

#else  // !YNET_DISABLED

#include "core/ymutex.h"
#include "net/ynet_crypto.h"

#if defined(YNET_WEBRTC_NATIVE) && !defined(YNET_WEBRTC_DIRECT) && !defined(YPLATFORM_WEB)
#include "core/plugin_loader.h"
#endif

#include <ctype.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RTC_T_FREE_NONE 0xFFFFFFFFU
#define RTC_T_MAX_ICE_URL_LEN 512U
#define RTC_T_MAX_CRED_LEN 256U
#define RTC_T_MAX_LABEL_LEN 128U

// ---------------------------------------------------------------------------
// Pure-C ICE server URL & credential validation
// ---------------------------------------------------------------------------

static b8 rtc_has_bad_ctrl_or_space(const char* s, u32 len, b8 allow_space) {
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20U || c == 0x7FU) return true;
        if (!allow_space && isspace(c)) return true;
    }
    return false;
}

static b8 rtc_match_scheme_ci(const char* s, const char* scheme, u32* out_len) {
    u32 n = (u32)strlen(scheme);
    for (u32 i = 0; i < n; ++i) {
        if (s[i] == '\0') return false;
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)scheme[i])) return false;
    }
    *out_len = n;
    return true;
}

b8 net_transport_webrtc_validate_ice_server(const NET_WEBRTC_ICE_SERVER* server) {
    if (!server || !server->url) return false;
    u32 url_len = (u32)strlen(server->url);
    if (url_len == 0 || url_len > RTC_T_MAX_ICE_URL_LEN) return false;
    if (rtc_has_bad_ctrl_or_space(server->url, url_len, false)) return false;

    u32 scheme_len = 0;
    if (!rtc_match_scheme_ci(server->url, "stun:", &scheme_len) &&
        !rtc_match_scheme_ci(server->url, "stuns:", &scheme_len) &&
        !rtc_match_scheme_ci(server->url, "turn:", &scheme_len) &&
        !rtc_match_scheme_ci(server->url, "turns:", &scheme_len)) {
        return false;
    }

    const char* p = server->url + scheme_len;
    const char* qmark = strchr(p, '?');
    const char* end = qmark ? qmark : (server->url + url_len);
    if (p >= end) return false;

    // Validate host (bracketed IPv6 or hostname/IPv4) and optional :port.
    const char* port_start = 0;
    if (*p == '[') {
        const char* rbr = memchr(p + 1, ']', (size_t)(end - (p + 1)));
        if (!rbr || rbr == p + 1) return false;
        if (rbr + 1 < end) {
            if (*(rbr + 1) != ':') return false;
            port_start = rbr + 2;
        }
    } else {
        const char* colon = memchr(p, ':', (size_t)(end - p));
        if (colon) {
            if (colon == p) return false;
            // Reject multiple colons outside brackets.
            if (memchr(colon + 1, ':', (size_t)(end - (colon + 1))) != 0) return false;
            port_start = colon + 1;
        }
        const char* host_end = colon ? colon : end;
        for (const char* h = p; h < host_end; ++h) {
            unsigned char c = (unsigned char)*h;
            if (!(isalnum(c) || c == '.' || c == '-' || c == '_')) return false;
        }
        if (*p == '.' || *(host_end - 1) == '.') return false;
    }

    if (port_start) {
        if (port_start >= end) return false;
        u32 port = 0;
        for (const char* d = port_start; d < end; ++d) {
            if (!isdigit((unsigned char)*d)) return false;
            port = port * 10U + (u32)(*d - '0');
            if (port > 65535U) return false;
        }
        if (port == 0) return false;
    }

    if (qmark) {
        const char* query = qmark + 1;
        if (strcmp(query, "transport=udp") != 0 && strcmp(query, "transport=tcp") != 0) {
            return false;
        }
    }

    if (server->username) {
        u32 ulen = (u32)strlen(server->username);
        if (ulen > RTC_T_MAX_CRED_LEN || rtc_has_bad_ctrl_or_space(server->username, ulen, true)) {
            return false;
        }
    }
    if (server->credential) {
        u32 clen = (u32)strlen(server->credential);
        if (clen > RTC_T_MAX_CRED_LEN || rtc_has_bad_ctrl_or_space(server->credential, clen, true)) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Plugin registry / native loader
// ---------------------------------------------------------------------------

static b8 rtc_plugin_valid(const NET_WEBRTC_PLUGIN* plugin) {
    return plugin != 0 &&
           plugin->version == NET_WEBRTC_PLUGIN_VERSION &&
           plugin->peer_create != 0 &&
           plugin->peer_destroy != 0 &&
           plugin->peer_set_remote_description != 0 &&
           plugin->peer_add_remote_candidate != 0 &&
           plugin->peer_send != 0 &&
           plugin->peer_close != 0;
}

static _Atomic(const NET_WEBRTC_PLUGIN*) g_registered_plugin = 0;

b8 net_transport_webrtc_register_plugin(const NET_WEBRTC_PLUGIN* plugin) {
    if (plugin && !rtc_plugin_valid(plugin)) return false;
    atomic_store_explicit(&g_registered_plugin, plugin, memory_order_release);
    return true;
}

#if defined(YNET_WEBRTC_NATIVE) && !defined(YPLATFORM_WEB)
#if defined(YNET_WEBRTC_DIRECT)
extern b8 net_webrtc_create(void* out_interface);
#endif

static NET_WEBRTC_PLUGIN g_native_plugin;
static _Atomic b8 g_native_plugin_attempted = false;
static _Atomic b8 g_native_plugin_loaded = false;
static atomic_flag g_native_plugin_lock = ATOMIC_FLAG_INIT;

static const NET_WEBRTC_PLUGIN* rtc_load_native_plugin(void) {
    if (atomic_load_explicit(&g_native_plugin_attempted, memory_order_acquire)) {
        return atomic_load_explicit(&g_native_plugin_loaded, memory_order_relaxed) ? &g_native_plugin : 0;
    }
    while (atomic_flag_test_and_set_explicit(&g_native_plugin_lock, memory_order_acquire)) {
    }
    if (!atomic_load_explicit(&g_native_plugin_attempted, memory_order_relaxed)) {
        b8 ok = false;
#if defined(YNET_WEBRTC_DIRECT)
        memset(&g_native_plugin, 0, sizeof(g_native_plugin));
        ok = net_webrtc_create(&g_native_plugin) && rtc_plugin_valid(&g_native_plugin);
#else
        ok = plugin_create_interface("net_webrtc", &g_native_plugin, sizeof(g_native_plugin)) && rtc_plugin_valid(&g_native_plugin);
#endif
        if (ok && g_native_plugin.set_random) {
            g_native_plugin.set_random(ynet_crypto_random_bytes);
        }
        atomic_store_explicit(&g_native_plugin_loaded, ok, memory_order_relaxed);
        atomic_store_explicit(&g_native_plugin_attempted, true, memory_order_release);
    }
    atomic_flag_clear_explicit(&g_native_plugin_lock, memory_order_release);
    return atomic_load_explicit(&g_native_plugin_loaded, memory_order_relaxed) ? &g_native_plugin : 0;
}
#endif

// ---------------------------------------------------------------------------
// Emscripten browser bridge (YPLATFORM_WEB)
// ---------------------------------------------------------------------------

#if defined(YPLATFORM_WEB)
#include <emscripten.h>

EM_JS(int, js_net_webrtc_available, (void), {
    return Module.netWebRtc ? Module.netWebRtc.isAvailable() : 0;
})
EM_JS(int, js_net_webrtc_create_peer, (
    const char* ice_json, u32 ice_len,
    const char* label, u32 label_len,
    int ordered, int max_retransmits, int max_lifetime_ms,
    u32 max_msg_bytes, int is_offerer), {
    if (!Module.netWebRtc) return 0;
    return Module.netWebRtc.createPeer(ice_json, ice_len, label, label_len, ordered, max_retransmits, max_lifetime_ms, max_msg_bytes, is_offerer);
})
EM_JS(void, js_net_webrtc_destroy_peer, (int id), {
    if (Module.netWebRtc) Module.netWebRtc.destroyPeer(id);
})
EM_JS(int, js_net_webrtc_get_state, (int id), {
    return Module.netWebRtc ? Module.netWebRtc.getState(id) : 0;
})
EM_JS(int, js_net_webrtc_set_remote_desc, (int id, int is_offer, const char* sdp, u32 sdp_len), {
    return Module.netWebRtc ? Module.netWebRtc.setRemoteDescription(id, is_offer, sdp, sdp_len) : 0;
})
EM_JS(int, js_net_webrtc_add_ice, (int id, const char* cand, u32 cand_len, const char* mid, u32 mid_len), {
    return Module.netWebRtc ? Module.netWebRtc.addIceCandidate(id, cand, cand_len, mid, mid_len) : 0;
})
EM_JS(int, js_net_webrtc_send, (int id, const void* data, u32 size), {
    return Module.netWebRtc ? Module.netWebRtc.send(id, data, size) : -2;
})
EM_JS(int, js_net_webrtc_peek_signal, (int id, u32* out_meta), {
    return Module.netWebRtc ? Module.netWebRtc.peekSignal(id, out_meta) : 0;
})
EM_JS(int, js_net_webrtc_pop_signal, (int id, char* payload, u32 payload_cap, char* mid, u32 mid_cap), {
    return Module.netWebRtc ? Module.netWebRtc.popSignal(id, payload, payload_cap, mid, mid_cap) : 0;
})
EM_JS(int, js_net_webrtc_peek_msg, (int id, u32* out_size), {
    return Module.netWebRtc ? Module.netWebRtc.peekMessage(id, out_size) : 0;
})
EM_JS(int, js_net_webrtc_pop_msg, (int id, void* dst, u32 cap), {
    return Module.netWebRtc ? Module.netWebRtc.popMessage(id, dst, cap) : 0;
})
#endif

static const NET_WEBRTC_PLUGIN* rtc_select_plugin(const NET_TRANSPORT_WEBRTC_CONFIG* config) {
    if (config && config->plugin) {
        return rtc_plugin_valid(config->plugin) ? config->plugin : 0;
    }
    const NET_WEBRTC_PLUGIN* reg = atomic_load_explicit(&g_registered_plugin, memory_order_acquire);
    if (reg) return reg;
#if defined(YNET_WEBRTC_NATIVE) && !defined(YPLATFORM_WEB)
    return rtc_load_native_plugin();
#else
    return 0;
#endif
}

b8 net_transport_webrtc_is_available(void) {
    if (atomic_load_explicit(&g_registered_plugin, memory_order_acquire) != 0) return true;
#if defined(YPLATFORM_WEB)
    return js_net_webrtc_available() != 0;
#elif defined(YNET_WEBRTC_NATIVE)
    return rtc_load_native_plugin() != 0;
#else
    return false;
#endif
}

// ---------------------------------------------------------------------------
// Transport state & thread-safe queues
// ---------------------------------------------------------------------------

typedef struct WEBRTC_TRANSPORT WEBRTC_TRANSPORT;

typedef struct WEBRTC_PEER_CB_CTX {
    WEBRTC_TRANSPORT* transport;
    u32 slot_index;
    u32 generation;
} WEBRTC_PEER_CB_CTX;

typedef struct WEBRTC_PEER_SLOT {
    void* backend_handle;
    int js_id;
    u32 generation;
    u32 next_free;
    NET_PEER_STATE state;
    b8 occupied;
    b8 destroying;
    b8 closed_by_backend;
} WEBRTC_PEER_SLOT;

typedef struct WEBRTC_RX_SLOT {
    NET_PEER_ID peer;
    u32 size;
} WEBRTC_RX_SLOT;

typedef struct WEBRTC_SIG_SLOT {
    NET_WEBRTC_SIGNAL_EVENT_TYPE type;
    NET_PEER_ID peer;
    char* payload;
    u32 payload_size;
    char mid[NET_WEBRTC_MAX_MID_BYTES];
} WEBRTC_SIG_SLOT;

struct WEBRTC_TRANSPORT {
    ALLOCATOR allocator;
    YMUTEX mutex;
    b8 mutex_initialized;
    b8 use_web_bridge;
    const NET_WEBRTC_PLUGIN* plugin;

    char* ice_urls[NET_WEBRTC_MAX_ICE_SERVERS];
    char* ice_users[NET_WEBRTC_MAX_ICE_SERVERS];
    char* ice_creds[NET_WEBRTC_MAX_ICE_SERVERS];
    u32 ice_count;
    char* ice_json_web;
    u32 ice_json_web_len;

    char channel_label[RTC_T_MAX_LABEL_LEN];
    b8 channel_ordered;
    i32 channel_max_retransmits;
    i32 channel_max_lifetime_ms;

    WEBRTC_PEER_SLOT* peers;
    WEBRTC_PEER_CB_CTX* cb_ctxs;
    WEBRTC_RX_SLOT* rx_slots;
    u8* rx_payloads;
    WEBRTC_SIG_SLOT* sig_slots;

    u32 max_peers;
    u32 max_packet_size;
    u32 rx_capacity;
    u32 sig_capacity;

    u32 free_head;
    u32 active_peers;
    u32 rx_head;
    u32 rx_tail;
    u32 rx_count;
    u32 sig_head;
    u32 sig_tail;
    u32 sig_count;

    NET_TRANSPORT_STATS stats;
};

static char* rtc_dup_str(ALLOCATOR* alloc, const char* s) {
    if (!s) return 0;
    u32 n = (u32)strlen(s);
    char* copy = (char*)allocator_allocate(alloc, (u64)n + 1U, 1, MEMORY_TAG_NET);
    if (!copy) return 0;
    memcpy(copy, s, n + 1U);
    return copy;
}

static void rtc_free_str(ALLOCATOR* alloc, char* s) {
    if (!s) return;
    u32 n = (u32)strlen(s);
    allocator_free(alloc, s, (u64)n + 1U);
}

static void rtc_enqueue_signal_locked(
    WEBRTC_TRANSPORT* t,
    NET_WEBRTC_SIGNAL_EVENT_TYPE type,
    NET_PEER_ID peer,
    const char* payload,
    const char* mid) {
    if (t->sig_count >= t->sig_capacity) return;
    u32 plen = payload ? (u32)strlen(payload) : 0;
    u32 max_p = (type == NET_WEBRTC_SIG_LOCAL_ICE) ? NET_WEBRTC_MAX_CANDIDATE_BYTES : NET_WEBRTC_MAX_SDP_BYTES;
    if (plen > max_p) return;

    char* pcopy = 0;
    if (plen > 0) {
        pcopy = (char*)allocator_allocate(&t->allocator, (u64)plen + 1U, 1, MEMORY_TAG_NET);
        if (!pcopy) return;
        memcpy(pcopy, payload, plen + 1U);
    }

    WEBRTC_SIG_SLOT* slot = &t->sig_slots[t->sig_tail];
    slot->type = type;
    slot->peer = peer;
    slot->payload = pcopy;
    slot->payload_size = plen;
    slot->mid[0] = '\0';
    if (mid && mid[0] != '\0') {
        u32 mlen = (u32)strlen(mid);
        if (mlen >= NET_WEBRTC_MAX_MID_BYTES) mlen = NET_WEBRTC_MAX_MID_BYTES - 1U;
        memcpy(slot->mid, mid, mlen);
        slot->mid[mlen] = '\0';
    }
    t->sig_tail = (t->sig_tail + 1U) % t->sig_capacity;
    t->sig_count++;
}

static void rtc_enqueue_rx_locked(WEBRTC_TRANSPORT* t, NET_PEER_ID peer, const u8* data, u32 size) {
    if (!data || size == 0 || size > t->max_packet_size || t->rx_count >= t->rx_capacity) {
        t->stats.packets_dropped_rx++;
        return;
    }
    u8* dst = t->rx_payloads + (u64)t->rx_tail * (u64)t->max_packet_size;
    memcpy(dst, data, size);
    t->rx_slots[t->rx_tail].peer = peer;
    t->rx_slots[t->rx_tail].size = size;
    t->rx_tail = (t->rx_tail + 1U) % t->rx_capacity;
    t->rx_count++;
}

// ---------------------------------------------------------------------------
// Backend callbacks (may execute on libdatachannel worker threads!)
// ---------------------------------------------------------------------------

static void rtc_cb_on_signal(void* user_data, NET_WEBRTC_SIGNAL_EVENT_TYPE type, const char* sdp_or_cand, const char* mid) {
    WEBRTC_PEER_CB_CTX* ctx = (WEBRTC_PEER_CB_CTX*)user_data;
    if (!ctx || !ctx->transport) return;
    WEBRTC_TRANSPORT* t = ctx->transport;
    ymutex_lock(&t->mutex);
    if (ctx->slot_index < t->max_peers) {
        WEBRTC_PEER_SLOT* p = &t->peers[ctx->slot_index];
        if (p->occupied && !p->destroying && p->generation == ctx->generation) {
            rtc_enqueue_signal_locked(t, type, (NET_PEER_ID){ctx->slot_index, ctx->generation}, sdp_or_cand, mid);
        }
    }
    ymutex_unlock(&t->mutex);
}

static void rtc_cb_on_state(void* user_data, NET_PEER_STATE state) {
    WEBRTC_PEER_CB_CTX* ctx = (WEBRTC_PEER_CB_CTX*)user_data;
    if (!ctx || !ctx->transport) return;
    WEBRTC_TRANSPORT* t = ctx->transport;
    ymutex_lock(&t->mutex);
    if (ctx->slot_index < t->max_peers) {
        WEBRTC_PEER_SLOT* p = &t->peers[ctx->slot_index];
        if (p->occupied && !p->destroying && p->generation == ctx->generation) {
            p->state = state;
            if (state == NET_PEER_DISCONNECTED) {
                p->closed_by_backend = true;
            }
        }
    }
    ymutex_unlock(&t->mutex);
}

static void rtc_cb_on_message(void* user_data, const u8* data, u32 size) {
    WEBRTC_PEER_CB_CTX* ctx = (WEBRTC_PEER_CB_CTX*)user_data;
    if (!ctx || !ctx->transport) return;
    WEBRTC_TRANSPORT* t = ctx->transport;
    ymutex_lock(&t->mutex);
    if (ctx->slot_index < t->max_peers) {
        WEBRTC_PEER_SLOT* p = &t->peers[ctx->slot_index];
        if (p->occupied && !p->destroying && p->generation == ctx->generation) {
            rtc_enqueue_rx_locked(t, (NET_PEER_ID){ctx->slot_index, ctx->generation}, data, size);
        }
    }
    ymutex_unlock(&t->mutex);
}

static void rtc_release_peer(WEBRTC_TRANSPORT* t, u32 idx) {
    void* handle = 0;
    int js_id = 0;

    ymutex_lock(&t->mutex);
    if (idx >= t->max_peers || !t->peers[idx].occupied || t->peers[idx].destroying) {
        ymutex_unlock(&t->mutex);
        return;
    }
    WEBRTC_PEER_SLOT* p = &t->peers[idx];
    p->destroying = true;
    p->state = NET_PEER_DISCONNECTED;
    handle = p->backend_handle;
    p->backend_handle = 0;
    js_id = p->js_id;
    p->js_id = 0;
    ymutex_unlock(&t->mutex);

    // Destroy backend handle outside t->mutex to prevent deadlock with callback threads.
    if (handle && t->plugin && t->plugin->peer_destroy) {
        t->plugin->peer_destroy(handle);
    }
#if defined(YPLATFORM_WEB)
    if (js_id > 0) {
        js_net_webrtc_destroy_peer(js_id);
    }
#else
    (void)js_id;
#endif

    ymutex_lock(&t->mutex);
    p->occupied = false;
    p->destroying = false;
    p->closed_by_backend = false;
    p->generation = (p->generation == UINT32_MAX) ? 1U : p->generation + 1U;
    p->next_free = t->free_head;
    t->free_head = idx;
    if (t->active_peers > 0) t->active_peers--;
    t->stats.active_peers = t->active_peers;
    ymutex_unlock(&t->mutex);
}

// ---------------------------------------------------------------------------
// NET_TRANSPORT vtable
// ---------------------------------------------------------------------------

static void rtc_t_poll(void* ctx, f64 now_s) {
    (void)now_s;
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;

#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        for (u32 i = 0; i < t->max_peers; ++i) {
            if (!t->peers[i].occupied || t->peers[i].js_id <= 0) continue;
            int id = t->peers[i].js_id;
            NET_PEER_ID pid = {i, t->peers[i].generation};
            t->peers[i].state = (NET_PEER_STATE)js_net_webrtc_get_state(id);

            u32 meta[3] = {0, 0, 0};
            while (t->sig_count < t->sig_capacity && js_net_webrtc_peek_signal(id, meta)) {
                u32 stype = meta[0];
                u32 plen = meta[1];
                u32 cap = plen + 1U;
                char* pbuf = (char*)allocator_allocate(&t->allocator, cap, 1, MEMORY_TAG_NET);
                if (!pbuf) break;
                char mid[NET_WEBRTC_MAX_MID_BYTES] = {0};
                if (js_net_webrtc_pop_signal(id, pbuf, cap, mid, sizeof(mid))) {
                    rtc_enqueue_signal_locked(t, (NET_WEBRTC_SIGNAL_EVENT_TYPE)stype, pid, pbuf, mid);
                }
                allocator_free(&t->allocator, pbuf, cap);
            }

            u32 msg_sz = 0;
            while (t->rx_count < t->rx_capacity && js_net_webrtc_peek_msg(id, &msg_sz)) {
                if (msg_sz == 0 || msg_sz > t->max_packet_size) {
                    (void)js_net_webrtc_pop_msg(id, 0, 0);
                    t->stats.packets_dropped_rx++;
                    continue;
                }
                u8* dst = t->rx_payloads + (u64)t->rx_tail * (u64)t->max_packet_size;
                if (js_net_webrtc_pop_msg(id, dst, t->max_packet_size) == 1) {
                    t->rx_slots[t->rx_tail].peer = pid;
                    t->rx_slots[t->rx_tail].size = msg_sz;
                    t->rx_tail = (t->rx_tail + 1U) % t->rx_capacity;
                    t->rx_count++;
                } else {
                    t->stats.packets_dropped_rx++;
                }
            }

            if (t->peers[i].state == NET_PEER_DISCONNECTED && t->peers[i].closed_by_backend) {
                rtc_release_peer(t, i);
            }
        }
        return;
    }
#endif

    // Collect closed peer indices under lock, then release them outside lock.
    for (u32 i = 0; i < t->max_peers; ++i) {
        b8 should_release = false;
        ymutex_lock(&t->mutex);
        if (t->peers[i].occupied && !t->peers[i].destroying && t->peers[i].closed_by_backend) {
            should_release = true;
        }
        ymutex_unlock(&t->mutex);
        if (should_release) {
            rtc_release_peer(t, i);
        }
    }
}

static NET_TRANSPORT_RESULT rtc_t_send(void* ctx, NET_PEER_ID peer, const void* data, u32 size) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    if (!data || size == 0) return NET_TRANSPORT_ERR_INVALID;
    if (size > t->max_packet_size) {
        ymutex_lock(&t->mutex);
        t->stats.packets_dropped_tx++;
        ymutex_unlock(&t->mutex);
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }

    void* handle = 0;
    int js_id = 0;
    NET_PEER_STATE st = NET_PEER_DISCONNECTED;

    ymutex_lock(&t->mutex);
    if (!net_peer_id_is_valid(peer) || peer.index >= t->max_peers) {
        t->stats.packets_dropped_tx++;
        ymutex_unlock(&t->mutex);
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    WEBRTC_PEER_SLOT* p = &t->peers[peer.index];
    if (!p->occupied || p->destroying || p->generation != peer.generation) {
        t->stats.packets_dropped_tx++;
        ymutex_unlock(&t->mutex);
        return NET_TRANSPORT_ERR_UNKNOWN_PEER;
    }
    st = p->state;
    handle = p->backend_handle;
    js_id = p->js_id;
    ymutex_unlock(&t->mutex);

    if (st == NET_PEER_CONNECTING) return NET_TRANSPORT_WOULD_BLOCK;
    if (st != NET_PEER_CONNECTED) {
        ymutex_lock(&t->mutex);
        t->stats.packets_dropped_tx++;
        ymutex_unlock(&t->mutex);
        return NET_TRANSPORT_ERR_DISCONNECTED;
    }

    NET_TRANSPORT_RESULT res = NET_TRANSPORT_ERR_UNSUPPORTED;
#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        res = (NET_TRANSPORT_RESULT)js_net_webrtc_send(js_id, data, size);
    } else
#endif
    if (handle && t->plugin && t->plugin->peer_send) {
        res = t->plugin->peer_send(handle, data, size);
    }
    (void)js_id;

    ymutex_lock(&t->mutex);
    if (res == NET_TRANSPORT_OK) {
        t->stats.packets_sent++;
        t->stats.bytes_sent += (u64)size;
    } else if (res != NET_TRANSPORT_WOULD_BLOCK) {
        t->stats.packets_dropped_tx++;
    }
    ymutex_unlock(&t->mutex);
    return res;
}

static NET_TRANSPORT_RESULT rtc_t_recv(void* ctx, void* out_data, u32 capacity, u32* out_size, NET_PEER_ID* out_peer) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    if (out_size) *out_size = 0;
    if (out_peer) *out_peer = NET_PEER_ID_INVALID;
    if (!out_data || capacity == 0) return NET_TRANSPORT_ERR_INVALID;

    ymutex_lock(&t->mutex);
    if (t->rx_count == 0) {
        ymutex_unlock(&t->mutex);
        return NET_TRANSPORT_EMPTY;
    }
    WEBRTC_RX_SLOT slot = t->rx_slots[t->rx_head];
    const u8* src = t->rx_payloads + (u64)t->rx_head * (u64)t->max_packet_size;
    t->rx_head = (t->rx_head + 1U) % t->rx_capacity;
    t->rx_count--;

    if (slot.size > capacity) {
        t->stats.packets_dropped_rx++;
        ymutex_unlock(&t->mutex);
        if (out_size) *out_size = slot.size;
        return NET_TRANSPORT_ERR_TOO_LARGE;
    }
    memcpy(out_data, src, slot.size);
    t->stats.packets_received++;
    t->stats.bytes_received += (u64)slot.size;
    ymutex_unlock(&t->mutex);

    if (out_size) *out_size = slot.size;
    if (out_peer) *out_peer = slot.peer;
    return NET_TRANSPORT_OK;
}

static NET_PEER_STATE rtc_t_peer_state(const void* ctx, NET_PEER_ID peer) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    NET_PEER_STATE st = NET_PEER_DISCONNECTED;
    ymutex_lock(&t->mutex);
    if (net_peer_id_is_valid(peer) && peer.index < t->max_peers) {
        const WEBRTC_PEER_SLOT* p = &t->peers[peer.index];
        if (p->occupied && !p->destroying && p->generation == peer.generation) {
            st = p->state;
        }
    }
    ymutex_unlock(&t->mutex);
    return st;
}

static void rtc_t_disconnect(void* ctx, NET_PEER_ID peer) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    ymutex_lock(&t->mutex);
    b8 match = net_peer_id_is_valid(peer) && peer.index < t->max_peers &&
               t->peers[peer.index].occupied && !t->peers[peer.index].destroying &&
               t->peers[peer.index].generation == peer.generation;
    ymutex_unlock(&t->mutex);
    if (match) {
        rtc_release_peer(t, peer.index);
    }
}

static void rtc_t_stats(const void* ctx, NET_TRANSPORT_STATS* out_stats) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    ymutex_lock(&t->mutex);
    *out_stats = t->stats;
    out_stats->active_peers = t->active_peers;
    out_stats->max_peers = t->max_peers;
    ymutex_unlock(&t->mutex);
}

static u32 rtc_t_max_packet_size(const void* ctx) {
    const WEBRTC_TRANSPORT* t = (const WEBRTC_TRANSPORT*)ctx;
    return t->max_packet_size;
}

static void rtc_t_shutdown(void* ctx) {
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)ctx;
    if (!t) return;
    ALLOCATOR alloc = t->allocator;

    if (t->peers) {
        for (u32 i = 0; i < t->max_peers; ++i) {
            if (t->peers[i].occupied) {
                rtc_release_peer(t, i);
            }
        }
        allocator_free(&alloc, t->peers, (u64)t->max_peers * sizeof(WEBRTC_PEER_SLOT));
    }
    if (t->cb_ctxs) {
        allocator_free(&alloc, t->cb_ctxs, (u64)t->max_peers * sizeof(WEBRTC_PEER_CB_CTX));
    }
    if (t->sig_slots) {
        for (u32 i = 0; i < t->sig_capacity; ++i) {
            if (t->sig_slots[i].payload) {
                allocator_free(&alloc, t->sig_slots[i].payload, (u64)t->sig_slots[i].payload_size + 1U);
                t->sig_slots[i].payload = 0;
            }
        }
        allocator_free(&alloc, t->sig_slots, (u64)t->sig_capacity * sizeof(WEBRTC_SIG_SLOT));
    }
    if (t->rx_slots) allocator_free(&alloc, t->rx_slots, (u64)t->rx_capacity * sizeof(WEBRTC_RX_SLOT));
    if (t->rx_payloads) allocator_free(&alloc, t->rx_payloads, (u64)t->rx_capacity * (u64)t->max_packet_size);
    for (u32 i = 0; i < t->ice_count; ++i) {
        rtc_free_str(&alloc, t->ice_urls[i]);
        rtc_free_str(&alloc, t->ice_users[i]);
        rtc_free_str(&alloc, t->ice_creds[i]);
    }
    if (t->ice_json_web) {
        allocator_free(&alloc, t->ice_json_web, (u64)t->ice_json_web_len + 1U);
    }
    if (t->mutex_initialized) {
        ymutex_destroy(&t->mutex);
    }
    allocator_free(&alloc, t, sizeof(WEBRTC_TRANSPORT));
}

static const NET_TRANSPORT_VTABLE webrtc_vtable = {
    .name = "webrtc",
    .poll = rtc_t_poll,
    .send = rtc_t_send,
    .recv = rtc_t_recv,
    .peer_state = rtc_t_peer_state,
    .disconnect = rtc_t_disconnect,
    .shutdown = rtc_t_shutdown,
    .stats = rtc_t_stats,
    .max_packet_size = rtc_t_max_packet_size,
};

#if defined(YPLATFORM_WEB)
static void rtc_json_append_escaped(char* dst, u32 cap, u32* pos, const char* s) {
    for (const char* p = s; p && *p && *pos + 2U < cap; ++p) {
        if (*p == '\\' || *p == '"') {
            dst[(*pos)++] = '\\';
        }
        dst[(*pos)++] = *p;
    }
}

static char* rtc_build_ice_json(ALLOCATOR* alloc, const NET_WEBRTC_ICE_SERVER* servers, u32 count, u32* out_len) {
    u32 cap = 4U + count * 1088U;
    char* buf = (char*)allocator_allocate(alloc, cap, 1, MEMORY_TAG_NET);
    if (!buf) return 0;
    u32 pos = 0;
    buf[pos++] = '[';
    for (u32 i = 0; i < count; ++i) {
        if (i > 0) buf[pos++] = ',';
        pos += (u32)snprintf(buf + pos, cap - pos, "{\"urls\":\"");
        rtc_json_append_escaped(buf, cap, &pos, servers[i].url);
        buf[pos++] = '"';
        if (servers[i].username && servers[i].username[0]) {
            pos += (u32)snprintf(buf + pos, cap - pos, ",\"username\":\"");
            rtc_json_append_escaped(buf, cap, &pos, servers[i].username);
            buf[pos++] = '"';
        }
        if (servers[i].credential && servers[i].credential[0]) {
            pos += (u32)snprintf(buf + pos, cap - pos, ",\"credential\":\"");
            rtc_json_append_escaped(buf, cap, &pos, servers[i].credential);
            buf[pos++] = '"';
        }
        buf[pos++] = '}';
    }
    buf[pos++] = ']';
    buf[pos] = '\0';
    *out_len = pos;
    return buf;
}
#endif

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

b8 net_transport_webrtc_create(const NET_TRANSPORT_WEBRTC_CONFIG* config, NET_TRANSPORT* out_transport) {
    if (!out_transport) return false;
    *out_transport = (NET_TRANSPORT){0};

    u32 max_peers = (config && config->max_peers > 0) ? config->max_peers : NET_WEBRTC_DEFAULT_MAX_PEERS;
    u32 max_pkt = (config && config->max_packet_size > 0) ? config->max_packet_size : NET_TRANSPORT_DEFAULT_MAX_PACKET_SIZE;
    u32 rx_cap = (config && config->rx_queue_capacity > 0) ? config->rx_queue_capacity : NET_WEBRTC_DEFAULT_RX_CAPACITY;
    u32 sig_cap = (config && config->signal_queue_capacity > 0) ? config->signal_queue_capacity : NET_WEBRTC_DEFAULT_SIGNAL_QUEUE_CAPACITY;
    u32 ice_count = config ? config->ice_server_count : 0;

    if (max_peers > (1U << 20) || max_pkt == 0 || max_pkt > (1U << 20) ||
        rx_cap > (1U << 20) || sig_cap > (1U << 20) || ice_count > NET_WEBRTC_MAX_ICE_SERVERS) {
        return false;
    }
    if (ice_count > 0 && (!config || !config->ice_servers)) return false;
    for (u32 i = 0; i < ice_count; ++i) {
        if (!net_transport_webrtc_validate_ice_server(&config->ice_servers[i])) return false;
    }

    // Channel reliability validation.
    b8 ordered = false;
    i32 max_retx = 0;
    i32 max_life = -1;
    const char* label = NET_WEBRTC_DEFAULT_CHANNEL_LABEL;
    if (config) {
        if (config->channel.label && config->channel.label[0] != '\0') {
            if (strlen(config->channel.label) >= RTC_T_MAX_LABEL_LEN) return false;
            label = config->channel.label;
        }
        if (config->channel.reliable) {
            ordered = true;
            max_retx = -1;
            max_life = -1;
        } else {
            ordered = config->channel.ordered;
            if (config->channel.max_retransmits > 0 && config->channel.max_packet_lifetime_ms > 0) {
                return false;
            }
            if (config->channel.max_packet_lifetime_ms > 0) {
                max_retx = -1;
                max_life = config->channel.max_packet_lifetime_ms;
            } else if (config->channel.max_retransmits >= 0) {
                max_retx = config->channel.max_retransmits;
                max_life = -1;
            } else {
                max_retx = -1;
                max_life = -1;
            }
        }
    }

    b8 use_web_bridge = false;
    const NET_WEBRTC_PLUGIN* plugin = rtc_select_plugin(config);
    if (!plugin) {
#if defined(YPLATFORM_WEB)
        if ((!config || !config->plugin) && js_net_webrtc_available() != 0) {
            use_web_bridge = true;
        } else {
            return false;
        }
#else
        return false;
#endif
    }

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)allocator_allocate(&alloc, sizeof(WEBRTC_TRANSPORT), 16, MEMORY_TAG_NET);
    if (!t) return false;
    memset(t, 0, sizeof(*t));
    t->allocator = alloc;
    t->use_web_bridge = use_web_bridge;
    t->plugin = plugin;
    t->max_peers = max_peers;
    t->max_packet_size = max_pkt;
    t->rx_capacity = rx_cap;
    t->sig_capacity = sig_cap;
    t->stats.max_peers = max_peers;
    strncpy(t->channel_label, label, RTC_T_MAX_LABEL_LEN - 1U);
    t->channel_ordered = ordered;
    t->channel_max_retransmits = max_retx;
    t->channel_max_lifetime_ms = max_life;

    if (!ymutex_create(&t->mutex)) {
        allocator_free(&alloc, t, sizeof(WEBRTC_TRANSPORT));
        return false;
    }
    t->mutex_initialized = true;

    t->peers = (WEBRTC_PEER_SLOT*)allocator_allocate(&alloc, (u64)max_peers * sizeof(WEBRTC_PEER_SLOT), 16, MEMORY_TAG_NET);
    t->cb_ctxs = (WEBRTC_PEER_CB_CTX*)allocator_allocate(&alloc, (u64)max_peers * sizeof(WEBRTC_PEER_CB_CTX), 16, MEMORY_TAG_NET);
    t->rx_slots = (WEBRTC_RX_SLOT*)allocator_allocate(&alloc, (u64)rx_cap * sizeof(WEBRTC_RX_SLOT), 16, MEMORY_TAG_NET);
    t->rx_payloads = (u8*)allocator_allocate(&alloc, (u64)rx_cap * (u64)max_pkt, 16, MEMORY_TAG_NET);
    t->sig_slots = (WEBRTC_SIG_SLOT*)allocator_allocate(&alloc, (u64)sig_cap * sizeof(WEBRTC_SIG_SLOT), 16, MEMORY_TAG_NET);
    if (!t->peers || !t->cb_ctxs || !t->rx_slots || !t->rx_payloads || !t->sig_slots) {
        rtc_t_shutdown(t);
        return false;
    }
    memset(t->peers, 0, (u64)max_peers * sizeof(WEBRTC_PEER_SLOT));
    memset(t->cb_ctxs, 0, (u64)max_peers * sizeof(WEBRTC_PEER_CB_CTX));
    memset(t->sig_slots, 0, (u64)sig_cap * sizeof(WEBRTC_SIG_SLOT));
    for (u32 i = 0; i < max_peers; ++i) {
        t->peers[i].generation = 1U;
        t->peers[i].next_free = (i + 1U < max_peers) ? (i + 1U) : RTC_T_FREE_NONE;
    }
    t->free_head = 0;

    for (u32 i = 0; i < ice_count; ++i) {
        t->ice_urls[i] = rtc_dup_str(&alloc, config->ice_servers[i].url);
        if (!t->ice_urls[i]) {
            rtc_t_shutdown(t);
            return false;
        }
        if (config->ice_servers[i].username) {
            t->ice_users[i] = rtc_dup_str(&alloc, config->ice_servers[i].username);
            if (!t->ice_users[i]) {
                t->ice_count = i + 1U;
                rtc_t_shutdown(t);
                return false;
            }
        }
        if (config->ice_servers[i].credential) {
            t->ice_creds[i] = rtc_dup_str(&alloc, config->ice_servers[i].credential);
            if (!t->ice_creds[i]) {
                t->ice_count = i + 1U;
                rtc_t_shutdown(t);
                return false;
            }
        }
        t->ice_count = i + 1U;
    }

#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        t->ice_json_web = rtc_build_ice_json(&alloc, config ? config->ice_servers : 0, ice_count, &t->ice_json_web_len);
        if (!t->ice_json_web) {
            rtc_t_shutdown(t);
            return false;
        }
    }
#endif

    out_transport->vtable = &webrtc_vtable;
    out_transport->ctx = t;
    return true;
}

NET_PEER_ID net_transport_webrtc_create_peer(NET_TRANSPORT* transport, b8 is_offerer) {
    if (!transport || transport->vtable != &webrtc_vtable || !transport->ctx) {
        return NET_PEER_ID_INVALID;
    }
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)transport->ctx;

    ymutex_lock(&t->mutex);
    if (t->free_head == RTC_T_FREE_NONE) {
        ymutex_unlock(&t->mutex);
        return NET_PEER_ID_INVALID;
    }
    u32 idx = t->free_head;
    WEBRTC_PEER_SLOT* p = &t->peers[idx];
    t->free_head = p->next_free;
    p->next_free = RTC_T_FREE_NONE;
    p->occupied = true;
    p->destroying = false;
    p->closed_by_backend = false;
    p->state = NET_PEER_CONNECTING;
    p->backend_handle = 0;
    p->js_id = 0;
    if (p->generation == 0) p->generation = 1U;
    u32 gen = p->generation;
    t->cb_ctxs[idx].transport = t;
    t->cb_ctxs[idx].slot_index = idx;
    t->cb_ctxs[idx].generation = gen;
    t->active_peers++;
    t->stats.active_peers = t->active_peers;
    ymutex_unlock(&t->mutex);

    void* handle = 0;
    int js_id = 0;
#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        js_id = js_net_webrtc_create_peer(
            t->ice_json_web ? t->ice_json_web : "[]",
            t->ice_json_web ? t->ice_json_web_len : 2U,
            t->channel_label,
            (u32)strlen(t->channel_label),
            t->channel_ordered ? 1 : 0,
            t->channel_max_retransmits,
            t->channel_max_lifetime_ms,
            t->max_packet_size,
            is_offerer ? 1 : 0);
        if (js_id <= 0) {
            rtc_release_peer(t, idx);
            return NET_PEER_ID_INVALID;
        }
    } else
#endif
    {
        const char* urls[NET_WEBRTC_MAX_ICE_SERVERS] = {0};
        const char* users[NET_WEBRTC_MAX_ICE_SERVERS] = {0};
        const char* creds[NET_WEBRTC_MAX_ICE_SERVERS] = {0};
        for (u32 i = 0; i < t->ice_count; ++i) {
            urls[i] = t->ice_urls[i];
            users[i] = t->ice_users[i];
            creds[i] = t->ice_creds[i];
        }
        NET_WEBRTC_PEER_CREATE_PARAMS params = {
            .ice_server_urls = t->ice_count > 0 ? urls : 0,
            .ice_usernames = t->ice_count > 0 ? users : 0,
            .ice_credentials = t->ice_count > 0 ? creds : 0,
            .ice_server_count = t->ice_count,
            .channel_label = t->channel_label,
            .ordered = t->channel_ordered,
            .max_retransmits = t->channel_max_retransmits,
            .max_packet_lifetime_ms = t->channel_max_lifetime_ms,
            .max_packet_size = t->max_packet_size,
            .is_offerer = is_offerer,
        };
        NET_WEBRTC_PEER_CALLBACKS cbs = {
            .user_data = &t->cb_ctxs[idx],
            .on_signal = rtc_cb_on_signal,
            .on_state = rtc_cb_on_state,
            .on_message = rtc_cb_on_message,
        };
        handle = t->plugin->peer_create(&params, &cbs);
        if (!handle) {
            rtc_release_peer(t, idx);
            return NET_PEER_ID_INVALID;
        }
    }

    ymutex_lock(&t->mutex);
    p->backend_handle = handle;
    p->js_id = js_id;
    ymutex_unlock(&t->mutex);
    return (NET_PEER_ID){idx, gen};
}

b8 net_transport_webrtc_set_remote_description(NET_TRANSPORT* transport, NET_PEER_ID peer, b8 is_offer, const char* sdp) {
    if (!transport || transport->vtable != &webrtc_vtable || !transport->ctx || !sdp || sdp[0] == '\0') {
        return false;
    }
    if (strlen(sdp) > NET_WEBRTC_MAX_SDP_BYTES) return false;
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)transport->ctx;

    void* handle = 0;
    int js_id = 0;
    ymutex_lock(&t->mutex);
    if (!net_peer_id_is_valid(peer) || peer.index >= t->max_peers ||
        !t->peers[peer.index].occupied || t->peers[peer.index].destroying ||
        t->peers[peer.index].generation != peer.generation) {
        ymutex_unlock(&t->mutex);
        return false;
    }
    handle = t->peers[peer.index].backend_handle;
    js_id = t->peers[peer.index].js_id;
    ymutex_unlock(&t->mutex);

#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        return js_net_webrtc_set_remote_desc(js_id, is_offer ? 1 : 0, sdp, (u32)strlen(sdp)) != 0;
    }
#else
    (void)js_id;
#endif
    return (handle && t->plugin && t->plugin->peer_set_remote_description)
               ? t->plugin->peer_set_remote_description(handle, is_offer, sdp)
               : false;
}

b8 net_transport_webrtc_add_ice_candidate(NET_TRANSPORT* transport, NET_PEER_ID peer, const char* candidate, const char* mid) {
    if (!transport || transport->vtable != &webrtc_vtable || !transport->ctx || !candidate || candidate[0] == '\0') {
        return false;
    }
    if (strlen(candidate) > NET_WEBRTC_MAX_CANDIDATE_BYTES) return false;
    if (mid && strlen(mid) >= NET_WEBRTC_MAX_MID_BYTES) return false;
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)transport->ctx;

    void* handle = 0;
    int js_id = 0;
    ymutex_lock(&t->mutex);
    if (!net_peer_id_is_valid(peer) || peer.index >= t->max_peers ||
        !t->peers[peer.index].occupied || t->peers[peer.index].destroying ||
        t->peers[peer.index].generation != peer.generation) {
        ymutex_unlock(&t->mutex);
        return false;
    }
    handle = t->peers[peer.index].backend_handle;
    js_id = t->peers[peer.index].js_id;
    ymutex_unlock(&t->mutex);

#if defined(YPLATFORM_WEB)
    if (t->use_web_bridge) {
        const char* m = mid ? mid : "";
        return js_net_webrtc_add_ice(js_id, candidate, (u32)strlen(candidate), m, (u32)strlen(m)) != 0;
    }
#else
    (void)js_id;
#endif
    return (handle && t->plugin && t->plugin->peer_add_remote_candidate)
               ? t->plugin->peer_add_remote_candidate(handle, candidate, mid ? mid : "")
               : false;
}

b8 net_transport_webrtc_poll_signal(
    NET_TRANSPORT* transport,
    NET_WEBRTC_SIGNAL_EVENT* out_event,
    char* out_payload,
    u32 payload_capacity) {
    if (out_event) *out_event = (NET_WEBRTC_SIGNAL_EVENT){0};
    if (out_payload && payload_capacity > 0) out_payload[0] = '\0';
    if (!transport || transport->vtable != &webrtc_vtable || !transport->ctx) {
        return false;
    }
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)transport->ctx;

    ymutex_lock(&t->mutex);
    if (t->sig_count == 0) {
        ymutex_unlock(&t->mutex);
        return false;
    }
    WEBRTC_SIG_SLOT slot = t->sig_slots[t->sig_head];
    t->sig_slots[t->sig_head].payload = 0;
    t->sig_slots[t->sig_head].payload_size = 0;
    t->sig_head = (t->sig_head + 1U) % t->sig_capacity;
    t->sig_count--;
    ymutex_unlock(&t->mutex);

    if (out_event) {
        out_event->type = slot.type;
        out_event->peer = slot.peer;
        out_event->payload_size = slot.payload_size;
        memcpy(out_event->mid, slot.mid, NET_WEBRTC_MAX_MID_BYTES);
    }
    if (out_payload && payload_capacity > 0) {
        if (slot.payload && slot.payload_size < payload_capacity) {
            memcpy(out_payload, slot.payload, slot.payload_size + 1U);
        } else {
            out_payload[0] = '\0';
        }
    }
    if (slot.payload) {
        allocator_free(&t->allocator, slot.payload, (u64)slot.payload_size + 1U);
    }
    return true;
}

u32 net_transport_webrtc_peer_count(const NET_TRANSPORT* transport) {
    if (!transport || transport->vtable != &webrtc_vtable || !transport->ctx) {
        return 0;
    }
    WEBRTC_TRANSPORT* t = (WEBRTC_TRANSPORT*)transport->ctx;
    ymutex_lock(&t->mutex);
    u32 count = t->active_peers;
    ymutex_unlock(&t->mutex);
    return count;
}

#endif  // !YNET_DISABLED
