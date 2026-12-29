#include "net/net_rpc.h"

#ifdef YNET_DISABLED

b8 net_rpc_is_available(void) {
    return false;
}

NET_RPC_CONTEXT* net_rpc_create(const NET_RPC_CONFIG* config) {
    (void)config;
    return 0;
}

void net_rpc_destroy(NET_RPC_CONTEXT* rpc) {
    (void)rpc;
}

b8 net_rpc_register(NET_RPC_CONTEXT* rpc, const NET_RPC_DESC* desc) {
    (void)rpc;
    (void)desc;
    return false;
}

NET_RPC_RESULT net_rpc_call(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE peer,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    f64 now_s) {
    (void)rpc;
    (void)peer;
    (void)target_net_id;
    (void)rpc_id;
    (void)params;
    (void)params_size;
    (void)now_s;
    return NET_RPC_ERR_UNSUPPORTED;
}

u32 net_rpc_broadcast(
    NET_RPC_CONTEXT* rpc,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    YNET_PEER_HANDLE exclude_peer,
    f64 now_s) {
    (void)rpc;
    (void)target_net_id;
    (void)rpc_id;
    (void)params;
    (void)params_size;
    (void)exclude_peer;
    (void)now_s;
    return 0;
}

b8 net_rpc_handle_message(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)rpc;
    (void)sender_peer;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return false;
}

void net_rpc_on_peer_disconnected(NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE peer) {
    (void)rpc;
    (void)peer;
}

void net_rpc_stats(const NET_RPC_CONTEXT* rpc, NET_RPC_STATS* out_stats) {
    (void)rpc;
    if (out_stats) *out_stats = (NET_RPC_STATS){0};
}

#else  // !YNET_DISABLED

#include "core/logger.h"
#include "core/ymemory.h"
#include "net/ybitstream.h"

#include <string.h>

#define NET_RPC_DEFAULT_MAX_RPCS 128U
#define NET_RPC_DEFAULT_MAX_PAYLOAD 1024U
#define NET_RPC_HEADER_RESERVE 64U
#define NET_RPC_DEFAULT_CH_REL_ORDERED 2U
#define NET_RPC_DEFAULT_CH_REL_UNORDERED 3U
#define NET_RPC_DEFAULT_CH_UNRELIABLE 0U
#define NET_RPC_DEFAULT_RATE 60.0f
#define NET_RPC_DEFAULT_BURST 16U
#define NET_RPC_DEFAULT_GLOBAL_RATE 256.0f
#define NET_RPC_DEFAULT_GLOBAL_BURST 64U

static void* rpc_alloc(const ALLOCATOR* alloc, u64 size, u32 align) {
    if (size == 0) return 0;
    return allocator_allocate(alloc, size, align ? align : 8U, MEMORY_TAG_NET);
}

static void rpc_free(const ALLOCATOR* alloc, void* ptr, u64 old_size) {
    if (ptr) allocator_free(alloc, ptr, old_size);
}

typedef struct NET_RPC_BUCKET {
    f64 tokens;
    f64 last_s;
    b8 initialized;
} NET_RPC_BUCKET;

typedef struct NET_RPC_ENTRY {
    NET_RPC_DESC desc;
    b8 active;
} NET_RPC_ENTRY;

struct NET_RPC_CONTEXT {
    ALLOCATOR allocator;
    NET_REPL_CONTEXT* repl;
    b8 is_server;

    u32 max_rpcs;
    u32 max_payload_size;
    u32 max_clients;
    u8 ch_rel_ordered;
    u8 ch_rel_unordered;
    u8 ch_unreliable;
    f32 default_rate;
    u32 default_burst;
    f32 global_rate;
    u32 global_burst;

    NET_RPC_ENTRY* rpcs;
    u32 rpc_count;

    NET_RPC_BUCKET* global_buckets;   // [max_clients]
    NET_RPC_BUCKET* rpc_buckets;      // [max_clients * max_rpcs]
    YNET_PEER_HANDLE* slot_peers;     // [max_clients] for automatic reset when a slot is reused
    YNET_PEER_HANDLE* broadcast_peers;// [max_clients]

    u8* tx_buf;       // [NET_RPC_HEADER_RESERVE + max_payload_size]
    u8* payload_buf;  // [max_payload_size]
    u8* rx_scratch;   // [max_payload_size], 64-byte aligned

    NET_RPC_STATS stats;
};

static u8 rpc_channel_for(const NET_RPC_CONTEXT* rpc, NET_RPC_RELIABILITY rel) {
    switch (rel) {
        case NET_RPC_RELIABLE_ORDERED:
            return rpc->ch_rel_ordered;
        case NET_RPC_RELIABLE_UNORDERED:
            return rpc->ch_rel_unordered;
        case NET_RPC_UNRELIABLE:
        default:
            return rpc->ch_unreliable;
    }
}

static i32 rpc_find_entry(const NET_RPC_CONTEXT* rpc, u16 rpc_id) {
    for (u32 i = 0; i < rpc->rpc_count; ++i) {
        if (rpc->rpcs[i].active && rpc->rpcs[i].desc.rpc_id == rpc_id) {
            return (i32)i;
        }
    }
    return -1;
}

static b8 rpc_bucket_check(NET_RPC_BUCKET* bucket, f64 rate, f64 burst, f64 now_s) {
    if (!bucket->initialized) {
        bucket->tokens = burst;
        bucket->last_s = now_s;
        bucket->initialized = true;
    } else {
        f64 dt = now_s - bucket->last_s;
        if (dt > 0.0) {
            bucket->tokens += dt * rate;
            if (bucket->tokens > burst) bucket->tokens = burst;
            bucket->last_s = now_s;
        }
    }
    return bucket->tokens >= 1.0;
}

static void rpc_bucket_consume(NET_RPC_BUCKET* bucket) {
    if (bucket->tokens >= 1.0) {
        bucket->tokens -= 1.0;
    }
}

b8 net_rpc_is_available(void) {
    return true;
}

NET_RPC_CONTEXT* net_rpc_create(const NET_RPC_CONFIG* config) {
    if (!config || !config->repl) return 0;

    ALLOCATOR alloc = config->allocator;
    if (!alloc.vtable && alloc.default_tag == 0) {
        alloc = allocator_heap(MEMORY_TAG_NET);
    }

    b8 is_server = net_repl_is_server(config->repl);
    u32 max_rpcs = config->max_rpcs ? config->max_rpcs : NET_RPC_DEFAULT_MAX_RPCS;
    u32 max_payload = config->max_payload_size ? config->max_payload_size : NET_RPC_DEFAULT_MAX_PAYLOAD;
    u32 max_clients = is_server ? net_repl_max_clients(config->repl) : 0U;

    NET_RPC_CONTEXT* rpc = (NET_RPC_CONTEXT*)rpc_alloc(&alloc, sizeof(NET_RPC_CONTEXT), 16U);
    if (!rpc) return 0;

    rpc->allocator = alloc;
    rpc->repl = config->repl;
    rpc->is_server = is_server;
    rpc->max_rpcs = max_rpcs;
    rpc->max_payload_size = max_payload;
    rpc->max_clients = max_clients;

    if (config->channel_reliable_ordered == 0 &&
        config->channel_reliable_unordered == 0 &&
        config->channel_unreliable == 0) {
        rpc->ch_rel_ordered = NET_RPC_DEFAULT_CH_REL_ORDERED;
        rpc->ch_rel_unordered = NET_RPC_DEFAULT_CH_REL_UNORDERED;
        rpc->ch_unreliable = NET_RPC_DEFAULT_CH_UNRELIABLE;
    } else {
        rpc->ch_rel_ordered = config->channel_reliable_ordered;
        rpc->ch_rel_unordered = config->channel_reliable_unordered;
        rpc->ch_unreliable = config->channel_unreliable;
    }

    rpc->default_rate = config->default_max_calls_per_sec > 0.0f ? config->default_max_calls_per_sec : NET_RPC_DEFAULT_RATE;
    rpc->default_burst = config->default_burst ? config->default_burst : NET_RPC_DEFAULT_BURST;
    rpc->global_rate = config->client_global_max_calls_per_sec > 0.0f ? config->client_global_max_calls_per_sec : NET_RPC_DEFAULT_GLOBAL_RATE;
    rpc->global_burst = config->client_global_burst ? config->client_global_burst : NET_RPC_DEFAULT_GLOBAL_BURST;

    rpc->rpcs = (NET_RPC_ENTRY*)rpc_alloc(&alloc, sizeof(NET_RPC_ENTRY) * max_rpcs, 8U);
    rpc->tx_buf = (u8*)rpc_alloc(&alloc, NET_RPC_HEADER_RESERVE + max_payload, 16U);
    rpc->payload_buf = (u8*)rpc_alloc(&alloc, max_payload, 16U);
    rpc->rx_scratch = (u8*)rpc_alloc(&alloc, max_payload, 64U);

    if (!rpc->rpcs || !rpc->tx_buf || !rpc->payload_buf || !rpc->rx_scratch) {
        net_rpc_destroy(rpc);
        return 0;
    }

    if (is_server && max_clients > 0) {
        rpc->global_buckets = (NET_RPC_BUCKET*)rpc_alloc(&alloc, sizeof(NET_RPC_BUCKET) * max_clients, 8U);
        rpc->rpc_buckets = (NET_RPC_BUCKET*)rpc_alloc(&alloc, sizeof(NET_RPC_BUCKET) * (u64)max_clients * max_rpcs, 8U);
        rpc->slot_peers = (YNET_PEER_HANDLE*)rpc_alloc(&alloc, sizeof(YNET_PEER_HANDLE) * max_clients, 8U);
        rpc->broadcast_peers = (YNET_PEER_HANDLE*)rpc_alloc(&alloc, sizeof(YNET_PEER_HANDLE) * max_clients, 8U);
        if (!rpc->global_buckets || !rpc->rpc_buckets || !rpc->slot_peers || !rpc->broadcast_peers) {
            net_rpc_destroy(rpc);
            return 0;
        }
    }

    return rpc;
}

void net_rpc_destroy(NET_RPC_CONTEXT* rpc) {
    if (!rpc) return;
    ALLOCATOR alloc = rpc->allocator;
    u32 max_rpcs = rpc->max_rpcs;
    u32 max_payload = rpc->max_payload_size;
    u32 max_clients = rpc->max_clients;
    rpc_free(&alloc, rpc->rx_scratch, max_payload);
    rpc_free(&alloc, rpc->payload_buf, max_payload);
    rpc_free(&alloc, rpc->tx_buf, NET_RPC_HEADER_RESERVE + max_payload);
    rpc_free(&alloc, rpc->broadcast_peers, sizeof(YNET_PEER_HANDLE) * max_clients);
    rpc_free(&alloc, rpc->slot_peers, sizeof(YNET_PEER_HANDLE) * max_clients);
    rpc_free(&alloc, rpc->rpc_buckets, sizeof(NET_RPC_BUCKET) * (u64)max_clients * max_rpcs);
    rpc_free(&alloc, rpc->global_buckets, sizeof(NET_RPC_BUCKET) * max_clients);
    rpc_free(&alloc, rpc->rpcs, sizeof(NET_RPC_ENTRY) * max_rpcs);
    rpc_free(&alloc, rpc, sizeof(NET_RPC_CONTEXT));
}

b8 net_rpc_register(NET_RPC_CONTEXT* rpc, const NET_RPC_DESC* desc) {
    if (!rpc || !desc || desc->rpc_id == 0U || !desc->handler) return false;
    if (desc->params_desc) {
        if (!ystruct_check(desc->params_desc)) return false;
        if (desc->params_desc->size > rpc->max_payload_size) {
            PRINT_ERROR("net_rpc: RPC '%s' (%u) struct size %u exceeds max_payload_size %u.",
                        desc->name ? desc->name : "?", desc->rpc_id, desc->params_desc->size, rpc->max_payload_size);
            return false;
        }
    }
    if (rpc_find_entry(rpc, desc->rpc_id) >= 0) return false;
    if (rpc->rpc_count >= rpc->max_rpcs) return false;

    NET_RPC_ENTRY* e = &rpc->rpcs[rpc->rpc_count++];
    e->desc = *desc;
    if (e->desc.max_payload_size == 0U || e->desc.max_payload_size > rpc->max_payload_size) {
        e->desc.max_payload_size = rpc->max_payload_size;
    }
    if (e->desc.max_calls_per_sec <= 0.0f) e->desc.max_calls_per_sec = rpc->default_rate;
    if (e->desc.burst_capacity == 0U) e->desc.burst_capacity = rpc->default_burst;
    e->active = true;
    return true;
}

static NET_RPC_RESULT rpc_encode_packet(
    NET_RPC_CONTEXT* rpc,
    const NET_RPC_DESC* desc,
    NET_ID target_net_id,
    const void* params,
    u32 params_size,
    u32* out_packet_size) {
    u32 payload_len = 0U;
    if (desc->params_desc) {
        if (!params) return NET_RPC_ERR_INVALID;
        if (params_size != 0U && params_size != desc->params_desc->size) return NET_RPC_ERR_INVALID;
        YBITSTREAM pbs;
        if (!ybitstream_writer_init(&pbs, rpc->payload_buf, desc->max_payload_size)) {
            return NET_RPC_ERR_ENCODE;
        }
        if (!net_reflect_write_struct(&pbs, desc->params_desc, params, false, rpc->repl) ||
            ybitstream_has_error(&pbs)) {
            return NET_RPC_ERR_ENCODE;
        }
        payload_len = ybitstream_bytes_used(&pbs);
    } else {
        if (params_size > desc->max_payload_size) return NET_RPC_ERR_TOO_LARGE;
        if (params_size > 0U) {
            if (!params) return NET_RPC_ERR_INVALID;
            memcpy(rpc->payload_buf, params, params_size);
        }
        payload_len = params_size;
    }

    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, rpc->tx_buf, NET_RPC_HEADER_RESERVE + rpc->max_payload_size)) {
        return NET_RPC_ERR_ENCODE;
    }
    if (!ybitstream_write_u8(&bs, NET_RPC_MSG_CALL) ||
        !ybitstream_write_varuint32(&bs, desc->rpc_id) ||
        !ybitstream_write_varuint32(&bs, target_net_id.index) ||
        !ybitstream_write_varuint32(&bs, target_net_id.generation) ||
        !ybitstream_write_varuint32(&bs, payload_len) ||
        !ybitstream_align_byte(&bs)) {
        return NET_RPC_ERR_ENCODE;
    }
    if (payload_len > 0U && !ybitstream_write_bytes(&bs, rpc->payload_buf, payload_len)) {
        return NET_RPC_ERR_TOO_LARGE;
    }
    if (ybitstream_has_error(&bs)) return NET_RPC_ERR_ENCODE;
    *out_packet_size = ybitstream_bytes_used(&bs);
    return NET_RPC_OK;
}

NET_RPC_RESULT net_rpc_call(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE peer,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    f64 now_s) {
    if (!rpc || !ynet_peer_handle_is_valid(peer) || rpc_id == 0U) return NET_RPC_ERR_INVALID;
    i32 idx = rpc_find_entry(rpc, rpc_id);
    if (idx < 0) return NET_RPC_ERR_UNKNOWN_RPC;
    const NET_RPC_DESC* desc = &rpc->rpcs[idx].desc;

    if (rpc->is_server && desc->direction == NET_RPC_DIR_CLIENT_TO_SERVER) return NET_RPC_ERR_WRONG_DIRECTION;
    if (!rpc->is_server && desc->direction == NET_RPC_DIR_SERVER_TO_CLIENT) return NET_RPC_ERR_WRONG_DIRECTION;
    if (!desc->allow_invalid_net_id && !entity_handle_is_valid(net_repl_resolve(rpc->repl, target_net_id))) {
        return NET_RPC_ERR_STALE_NET_ID;
    }

    u32 pkt_size = 0U;
    NET_RPC_RESULT enc = rpc_encode_packet(rpc, desc, target_net_id, params, params_size, &pkt_size);
    if (enc != NET_RPC_OK) return enc;

    u8 ch = rpc_channel_for(rpc, desc->reliability);
    if (ynet_send(net_repl_endpoint(rpc->repl), peer, ch, rpc->tx_buf, pkt_size, now_s) != YNET_OK) {
        return NET_RPC_ERR_SEND;
    }
    rpc->stats.rpcs_sent++;
    return NET_RPC_OK;
}

u32 net_rpc_broadcast(
    NET_RPC_CONTEXT* rpc,
    NET_ID target_net_id,
    u16 rpc_id,
    const void* params,
    u32 params_size,
    YNET_PEER_HANDLE exclude_peer,
    f64 now_s) {
    if (!rpc || !rpc->is_server || rpc_id == 0U || rpc->max_clients == 0U) return 0U;
    i32 idx = rpc_find_entry(rpc, rpc_id);
    if (idx < 0) return 0U;
    const NET_RPC_DESC* desc = &rpc->rpcs[idx].desc;
    if (desc->direction == NET_RPC_DIR_CLIENT_TO_SERVER) return 0U;
    if (!desc->allow_invalid_net_id && !entity_handle_is_valid(net_repl_resolve(rpc->repl, target_net_id))) {
        return 0U;
    }

    u32 pkt_size = 0U;
    if (rpc_encode_packet(rpc, desc, target_net_id, params, params_size, &pkt_size) != NET_RPC_OK) {
        return 0U;
    }

    u8 ch = rpc_channel_for(rpc, desc->reliability);
    YNET_ENDPOINT* ep = net_repl_endpoint(rpc->repl);
    u32 peer_count = net_repl_connected_clients(rpc->repl, rpc->broadcast_peers, rpc->max_clients);
    u32 sent = 0U;
    for (u32 i = 0; i < peer_count; ++i) {
        YNET_PEER_HANDLE p = rpc->broadcast_peers[i];
        if (ynet_peer_handle_is_valid(exclude_peer) && ynet_peer_handle_equals(p, exclude_peer)) continue;
        if (ynet_send(ep, p, ch, rpc->tx_buf, pkt_size, now_s) == YNET_OK) {
            sent++;
            rpc->stats.rpcs_sent++;
        }
    }
    return sent;
}

b8 net_rpc_handle_message(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)channel_id;
    if (!rpc || !data || size == 0U || data[0] != NET_RPC_MSG_CALL) return false;

    rpc->stats.rpcs_received++;

    YBITSTREAM bs;
    if (!ybitstream_reader_init(&bs, data + 1U, size - 1U)) {
        rpc->stats.rejected_malformed++;
        return true;
    }

    u32 rpc_id = 0U, net_index = 0U, net_gen = 0U, payload_len = 0U;
    if (!ybitstream_read_varuint32(&bs, &rpc_id) ||
        !ybitstream_read_varuint32(&bs, &net_index) ||
        !ybitstream_read_varuint32(&bs, &net_gen) ||
        !ybitstream_read_varuint32(&bs, &payload_len) ||
        !ybitstream_align_byte(&bs)) {
        rpc->stats.rejected_malformed++;
        return true;
    }
    if (rpc_id == 0U || rpc_id > 0xFFFFU || payload_len > rpc->max_payload_size ||
        ybitstream_bits_remaining(&bs) != (u64)payload_len * 8ULL) {
        rpc->stats.rejected_malformed++;
        return true;
    }

    i32 idx = rpc_find_entry(rpc, (u16)rpc_id);
    if (idx < 0) {
        rpc->stats.rejected_unknown_rpc++;
        return true;
    }
    const NET_RPC_DESC* desc = &rpc->rpcs[idx].desc;

    // Direction enforcement.
    if (rpc->is_server && desc->direction == NET_RPC_DIR_SERVER_TO_CLIENT) {
        rpc->stats.rejected_wrong_direction++;
        return true;
    }
    if (!rpc->is_server && desc->direction == NET_RPC_DIR_CLIENT_TO_SERVER) {
        rpc->stats.rejected_wrong_direction++;
        return true;
    }

    if (payload_len > desc->max_payload_size) {
        rpc->stats.rejected_malformed++;
        return true;
    }

    // Server-side per-client rate limiting BEFORE world lookups or payload decoding.
    if (rpc->is_server) {
        u32 client_slot = 0U;
        if (!net_repl_client_slot(rpc->repl, sender_peer, &client_slot) || client_slot >= rpc->max_clients) {
            rpc->stats.rejected_unauthorized++;
            return true;
        }
        // Reset buckets automatically if a new peer generation now occupies this client slot.
        if (!ynet_peer_handle_equals(rpc->slot_peers[client_slot], sender_peer)) {
            memset(&rpc->global_buckets[client_slot], 0, sizeof(NET_RPC_BUCKET));
            memset(&rpc->rpc_buckets[(u64)client_slot * rpc->max_rpcs], 0, sizeof(NET_RPC_BUCKET) * rpc->max_rpcs);
            rpc->slot_peers[client_slot] = sender_peer;
        }
        NET_RPC_BUCKET* gbucket = &rpc->global_buckets[client_slot];
        NET_RPC_BUCKET* rbucket = &rpc->rpc_buckets[(u64)client_slot * rpc->max_rpcs + (u32)idx];
        b8 g_ok = rpc_bucket_check(gbucket, (f64)rpc->global_rate, (f64)rpc->global_burst, now_s);
        b8 r_ok = rpc_bucket_check(rbucket, (f64)desc->max_calls_per_sec, (f64)desc->burst_capacity, now_s);
        if (!g_ok || !r_ok) {
            rpc->stats.rejected_rate_limited++;
            return true;
        }
        rpc_bucket_consume(gbucket);
        rpc_bucket_consume(rbucket);
    }

    // Generational NET_ID liveness check.
    NET_ID target = {net_index, net_gen};
    ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
    if (!desc->allow_invalid_net_id || net_id_is_valid(target)) {
        entity = net_repl_resolve(rpc->repl, target);
        if (!entity_handle_is_valid(entity)) {
            rpc->stats.rejected_stale_net_id++;
            return true;
        }
    }

    // Server-side ownership check for C2S RPCs.
    if (rpc->is_server && desc->auth == NET_RPC_AUTH_OWNER_ONLY) {
        if (!net_repl_is_owned_by(rpc->repl, target, sender_peer)) {
            rpc->stats.rejected_unauthorized++;
            return true;
        }
    }

    // Copy payload bytes and decode typed struct if registered.
    if (payload_len > 0U && !ybitstream_read_bytes(&bs, rpc->payload_buf, payload_len)) {
        rpc->stats.rejected_malformed++;
        return true;
    }

    const void* decoded_ptr = 0;
    u32 decoded_size = 0U;
    if (desc->params_desc) {
        memcpy(rpc->rx_scratch, desc->params_desc->default_value, desc->params_desc->size);
        YBITSTREAM pbs;
        if (!ybitstream_reader_init(&pbs, rpc->payload_buf, payload_len) ||
            !net_reflect_read_struct(&pbs, desc->params_desc, rpc->rx_scratch, false, rpc->repl) ||
            ybitstream_has_error(&pbs) ||
            ybitstream_bits_remaining(&pbs) >= 8U) {
            rpc->stats.rejected_malformed++;
            return true;
        }
        decoded_ptr = rpc->rx_scratch;
        decoded_size = desc->params_desc->size;
    } else {
        decoded_ptr = payload_len > 0U ? rpc->payload_buf : 0;
        decoded_size = payload_len;
    }

    desc->handler(rpc, sender_peer, target, entity, decoded_ptr, decoded_size, desc->user_data);
    rpc->stats.rpcs_dispatched++;
    return true;
}

void net_rpc_on_peer_disconnected(NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE peer) {
    if (!rpc || !rpc->is_server || !ynet_peer_handle_is_valid(peer)) return;
    for (u32 slot = 0; slot < rpc->max_clients; ++slot) {
        if (ynet_peer_handle_equals(rpc->slot_peers[slot], peer)) {
            memset(&rpc->global_buckets[slot], 0, sizeof(NET_RPC_BUCKET));
            memset(&rpc->rpc_buckets[(u64)slot * rpc->max_rpcs], 0, sizeof(NET_RPC_BUCKET) * rpc->max_rpcs);
            rpc->slot_peers[slot] = YNET_PEER_HANDLE_INVALID;
            return;
        }
    }
}

void net_rpc_stats(const NET_RPC_CONTEXT* rpc, NET_RPC_STATS* out_stats) {
    if (!out_stats) return;
    if (!rpc) {
        *out_stats = (NET_RPC_STATS){0};
        return;
    }
    *out_stats = rpc->stats;
}

#endif  // !YNET_DISABLED
