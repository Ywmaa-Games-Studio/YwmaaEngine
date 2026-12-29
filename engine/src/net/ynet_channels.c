#include "net/ynet_channels.h"

#ifdef YNET_DISABLED

YNET_PEER_CHANNELS* ynet_channels_create(
    const YNET_CHANNEL_CONFIG* config,
    u32 max_plaintext_size,
    u32 wire_overhead_size,
    POOL_ALLOCATOR* frame_pool,
    const ALLOCATOR* allocator) {
    (void)config;
    (void)max_plaintext_size;
    (void)wire_overhead_size;
    (void)frame_pool;
    (void)allocator;
    return 0;
}

void ynet_channels_destroy(YNET_PEER_CHANNELS* ch) {
    (void)ch;
}

void ynet_channels_reset(YNET_PEER_CHANNELS* ch, u32 max_plaintext_size, f64 now_s) {
    (void)ch;
    (void)max_plaintext_size;
    (void)now_s;
}

u32 ynet_channels_max_single_payload(const YNET_PEER_CHANNELS* ch) {
    (void)ch;
    return 0;
}

u32 ynet_channels_max_frag_payload(const YNET_PEER_CHANNELS* ch) {
    (void)ch;
    return 0;
}

YNET_CH_RESULT ynet_channels_send(YNET_PEER_CHANNELS* ch, u8 channel_id, const void* data, u32 size, f64 now_s) {
    (void)ch;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return YNET_CH_ERR_INVALID;
}

void ynet_channels_tick(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    (void)ch;
    (void)now_s;
    (void)on_deliver;
    (void)on_deliver_frags;
    (void)user_data;
}

b8 ynet_channels_process_packet(
    YNET_PEER_CHANNELS* ch,
    u8 pkt_flags,
    const u8* payload,
    u32 payload_size,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    (void)ch;
    (void)pkt_flags;
    (void)payload;
    (void)payload_size;
    (void)now_s;
    (void)on_deliver;
    (void)on_deliver_frags;
    (void)user_data;
    return false;
}

b8 ynet_channels_build_packet(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    b8 force_keepalive,
    u8* out_flags,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size) {
    (void)ch;
    (void)now_s;
    (void)force_keepalive;
    if (out_flags) *out_flags = 0;
    (void)out_buf;
    (void)out_capacity;
    if (out_size) *out_size = 0;
    return false;
}

void ynet_channels_rtt_stats(const YNET_PEER_CHANNELS* ch, YNET_RTT_STATS* out_stats) {
    (void)ch;
    if (out_stats) *out_stats = (YNET_RTT_STATS){0};
}

void ynet_channels_stats(const YNET_PEER_CHANNELS* ch, YNET_CHANNEL_STATS* out_stats) {
    (void)ch;
    if (out_stats) *out_stats = (YNET_CHANNEL_STATS){0};
}

f64 ynet_channels_send_rate_bps(const YNET_PEER_CHANNELS* ch) {
    (void)ch;
    return 0.0;
}

u32 ynet_channels_reassembly_bytes_used(const YNET_PEER_CHANNELS* ch) {
    (void)ch;
    return 0;
}

u32 ynet_channels_pending_reliable_count(const YNET_PEER_CHANNELS* ch) {
    (void)ch;
    return 0;
}

#else  // !YNET_DISABLED

#include <math.h>
#include <string.h>

#define YNET_DEFAULT_RELIABLE_WINDOW 64U
#define YNET_DEFAULT_MAX_MSG_SIZE 65536U
#define YNET_DEFAULT_MAX_REASM_BYTES 65536U
#define YNET_DEFAULT_MAX_REASM_SLOTS 8U
#define YNET_DEFAULT_FRAG_TIMEOUT_S 2.0
#define YNET_DEFAULT_MIN_RTO_S 0.050
#define YNET_DEFAULT_MAX_RTO_S 2.000
#define YNET_DEFAULT_INITIAL_RTO_S 0.250
#define YNET_DEFAULT_INIT_RATE_BPS (128U * 1024U)
#define YNET_DEFAULT_MIN_RATE_BPS (16U * 1024U)
#define YNET_DEFAULT_MAX_RATE_BPS (4U * 1024U * 1024U)

#define YNET_FRAME_META_FRAG_BIT 0x08U
#define YNET_FRAME_META_RELIABLE_BIT 0x10U
#define YNET_FRAME_META_CH_MASK 0x07U

static inline u16 read_le16(const u8* p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static inline u64 read_le64(const u8* p) {
    return (u64)p[0] |
           ((u64)p[1] << 8) |
           ((u64)p[2] << 16) |
           ((u64)p[3] << 24) |
           ((u64)p[4] << 32) |
           ((u64)p[5] << 40) |
           ((u64)p[6] << 48) |
           ((u64)p[7] << 56);
}

static inline void write_le16(u8* p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

static inline void write_le64(u8* p, u64 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
    p[4] = (u8)((v >> 32) & 0xFFU);
    p[5] = (u8)((v >> 40) & 0xFFU);
    p[6] = (u8)((v >> 48) & 0xFFU);
    p[7] = (u8)((v >> 56) & 0xFFU);
}

static inline b8 seq16_greater(u16 a, u16 b) {
    return (u16)(a - b) != 0U && (u16)(a - b) < 32768U;
}

static inline b8 seq16_ge(u16 a, u16 b) {
    return a == b || seq16_greater(a, b);
}

static inline u16 seq16_diff(u16 newer, u16 older) {
    return (u16)(newer - older);
}

static u16 normalize_window_pow2(u16 w) {
    if (w == 0) return YNET_DEFAULT_RELIABLE_WINDOW;
    if (w < 16U) w = 16U;
    if (w > YNET_RELIABLE_WINDOW_MAX) w = YNET_RELIABLE_WINDOW_MAX;
    u16 p = 16U;
    while (p < w && p < YNET_RELIABLE_WINDOW_MAX) {
        p = (u16)(p << 1);
    }
    return p;
}

static inline b8 ch_is_reliable(YNET_CHANNEL_MODE mode) {
    return mode == YNET_CHANNEL_RELIABLE_ORDERED || mode == YNET_CHANNEL_RELIABLE_UNORDERED;
}

typedef struct YNET_TX_FRAME {
    POOL_HANDLE block;
    u16 seq;
    u16 payload_size;
    u16 frag_group_id;
    u16 last_pkt_seq;
    u8 frag_index;
    u8 frag_count;
    u8 is_fragment;
    u8 occupied;
    u16 send_count;
    f64 last_send_s;
    f64 next_retransmit_s;
} YNET_TX_FRAME;

typedef struct YNET_RX_FRAME {
    POOL_HANDLE block;
    u16 seq;
    u16 payload_size;
    u16 frag_group_id;
    u8 frag_index;
    u8 frag_count;
    u8 is_fragment;
    u8 occupied;
} YNET_RX_FRAME;

typedef struct YNET_UNRELIABLE_TX_ITEM {
    POOL_HANDLE block;
    u16 seq;
    u16 payload_size;
    u16 frag_group_id;
    u8 channel_id;
    u8 frag_index;
    u8 frag_count;
    u8 is_fragment;
} YNET_UNRELIABLE_TX_ITEM;

typedef struct YNET_SENT_FRAME_REF {
    u8 channel_id;
    u16 seq;
} YNET_SENT_FRAME_REF;

typedef struct YNET_SENT_PACKET {
    u16 pkt_seq;
    u16 wire_bytes;
    u8 frame_count;
    b8 in_flight;
    b8 acked;
    b8 lost;
    f64 send_time_s;
    YNET_SENT_FRAME_REF frames[YNET_MAX_FRAMES_PER_PACKET];
} YNET_SENT_PACKET;

typedef struct YNET_REASSEMBLY_SLOT {
    b8 occupied;
    b8 is_reliable;
    b8 complete;
    u8 channel_id;
    u16 frag_group_id;
    u16 msg_seq;
    u8 frag_count;
    u8 received_count;
    u32 bytes_used;
    f64 created_s;
    f64 last_frag_s;
    POOL_HANDLE blocks[YNET_MAX_FRAGMENTS];
    u16 sizes[YNET_MAX_FRAGMENTS];
} YNET_REASSEMBLY_SLOT;

typedef struct YNET_CHANNEL_STATE {
    YNET_CHANNEL_MODE mode;
    u16 window_size;
    u16 window_mask;
    u16 tx_next_seq;
    u16 tx_unacked_seq;
    u16 next_frag_group_id;
    u16 rx_expected_seq;
    u16 rx_highest_seq;
    u16 rx_base_seq;
    b8 rx_has_seq;
    u64 rx_bitset[4];  // Supports up to 256-slot unordered dedup window
    YNET_TX_FRAME* tx_slots;
    YNET_RX_FRAME* rx_slots;
    u32 tx_pending_count;
} YNET_CHANNEL_STATE;

struct YNET_PEER_CHANNELS {
    ALLOCATOR allocator;
    POOL_ALLOCATOR* frame_pool;
    YNET_CHANNEL_CONFIG cfg;
    u32 max_plaintext_size;
    u32 wire_overhead_size;
    u32 max_single_payload;
    u32 max_frag_payload;

    YNET_CHANNEL_STATE channels[YNET_MAX_CHANNELS];

    YNET_UNRELIABLE_TX_ITEM unreliable_tx[YNET_UNRELIABLE_TX_QUEUE_SIZE];
    u32 unreliable_head;
    u32 unreliable_tail;
    u32 unreliable_count;

    YNET_SENT_PACKET sent_pkts[YNET_SENT_PACKET_WINDOW];
    u16 next_pkt_seq;
    b8 has_rx_pkt;
    u16 rx_pkt_seq;
    u64 rx_ack_bits;
    b8 has_last_rx_ack;
    u16 last_rx_ack;
    b8 ack_dirty;
    u32 ack_eliciting_rx_count;
    f64 ack_dirty_since_s;
    u8 round_robin_ch;

    YNET_REASSEMBLY_SLOT* reassembly;
    u32 reassembly_bytes_used;

    YNET_RTT_STATS rtt;
    f64 send_rate_bps;
    f64 bucket_bytes;
    f64 last_tick_s;
    f64 last_cc_increase_s;
    f64 last_cc_decrease_s;
    u64 acked_bytes_since_increase;
    b8 tick_initialized;

    YNET_CHANNEL_STATS stats;
};

static b8 bitset256_get(const u64 bits[4], u32 idx) {
    if (idx >= 256U) return false;
    return ((bits[idx >> 6] >> (idx & 63U)) & 1ULL) != 0ULL;
}

static void bitset256_set(u64 bits[4], u32 idx) {
    if (idx >= 256U) return;
    bits[idx >> 6] |= (1ULL << (idx & 63U));
}

static void bitset256_shift_right1(u64 bits[4]) {
    bits[0] = (bits[0] >> 1) | (bits[1] << 63);
    bits[1] = (bits[1] >> 1) | (bits[2] << 63);
    bits[2] = (bits[2] >> 1) | (bits[3] << 63);
    bits[3] = (bits[3] >> 1);
}

static void release_pool_block(POOL_ALLOCATOR* pool, POOL_HANDLE* handle) {
    if (pool && pool_handle_is_valid(*handle)) {
        (void)pool_allocator_free(pool, *handle);
    }
    *handle = POOL_HANDLE_INVALID;
}

static void reassembly_release_slot(YNET_PEER_CHANNELS* ch, YNET_REASSEMBLY_SLOT* slot) {
    if (!slot->occupied) return;
    for (u32 i = 0; i < YNET_MAX_FRAGMENTS; ++i) {
        if (pool_handle_is_valid(slot->blocks[i])) {
            release_pool_block(ch->frame_pool, &slot->blocks[i]);
            slot->sizes[i] = 0;
        }
    }
    if (ch->reassembly_bytes_used >= slot->bytes_used) {
        ch->reassembly_bytes_used -= slot->bytes_used;
    } else {
        ch->reassembly_bytes_used = 0;
    }
    memset(slot, 0, sizeof(*slot));
}

static void update_max_payloads(YNET_PEER_CHANNELS* ch, u32 max_plaintext_size) {
    ch->max_plaintext_size = max_plaintext_size;
    u32 single_hdr = YNET_DATA_ACK_HEADER_SIZE + YNET_FRAME_HEADER_SIZE;
    u32 frag_hdr = single_hdr + YNET_FRAG_EXTRA_HEADER_SIZE;
    u32 max_single = (max_plaintext_size > single_hdr) ? (max_plaintext_size - single_hdr) : 0U;
    u32 max_frag = (max_plaintext_size > frag_hdr) ? (max_plaintext_size - frag_hdr) : 0U;

    // Clamp to the pre-allocated frame pool element size so every frame fits in one pool block.
    if (ch->frame_pool && ch->frame_pool->element_size > 0) {
        u32 pool_elem = (u32)ch->frame_pool->element_size;
        if (max_single > pool_elem) max_single = pool_elem;
        if (max_frag > pool_elem) max_frag = pool_elem;
    }
    ch->max_single_payload = max_single;
    ch->max_frag_payload = max_frag;
}

YNET_PEER_CHANNELS* ynet_channels_create(
    const YNET_CHANNEL_CONFIG* config,
    u32 max_plaintext_size,
    u32 wire_overhead_size,
    POOL_ALLOCATOR* frame_pool,
    const ALLOCATOR* allocator) {
    if (!frame_pool) return 0;

    ALLOCATOR alloc = (allocator && allocator->vtable) ? *allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    YNET_PEER_CHANNELS* ch = (YNET_PEER_CHANNELS*)allocator_allocate(&alloc, sizeof(YNET_PEER_CHANNELS), 16, MEMORY_TAG_NET);
    if (!ch) return 0;

    ch->allocator = alloc;
    ch->frame_pool = frame_pool;
    ch->wire_overhead_size = wire_overhead_size;

    YNET_CHANNEL_CONFIG cfg = {0};
    if (config) {
        cfg = *config;
    }
    if (cfg.channel_count == 0) {
        cfg.channel_count = YNET_DEFAULT_CHANNEL_COUNT;
        cfg.modes[0] = YNET_CHANNEL_UNRELIABLE;
        cfg.modes[1] = YNET_CHANNEL_UNRELIABLE_SEQUENCED;
        cfg.modes[2] = YNET_CHANNEL_RELIABLE_ORDERED;
        cfg.modes[3] = YNET_CHANNEL_RELIABLE_UNORDERED;
    }
    if (cfg.channel_count > YNET_MAX_CHANNELS) cfg.channel_count = YNET_MAX_CHANNELS;
    cfg.reliable_window_size = normalize_window_pow2(cfg.reliable_window_size);
    if (cfg.max_message_size == 0) cfg.max_message_size = YNET_DEFAULT_MAX_MSG_SIZE;
    if (cfg.max_reassembly_bytes_per_peer == 0) cfg.max_reassembly_bytes_per_peer = YNET_DEFAULT_MAX_REASM_BYTES;
    if (cfg.max_reassembly_slots_per_peer == 0) cfg.max_reassembly_slots_per_peer = YNET_DEFAULT_MAX_REASM_SLOTS;
    if (cfg.max_fragments_per_message == 0 || cfg.max_fragments_per_message > YNET_MAX_FRAGMENTS) {
        cfg.max_fragments_per_message = YNET_MAX_FRAGMENTS;
    }
    if (cfg.fragment_timeout_s <= 0.0) cfg.fragment_timeout_s = YNET_DEFAULT_FRAG_TIMEOUT_S;
    if (cfg.min_rto_s <= 0.0) cfg.min_rto_s = YNET_DEFAULT_MIN_RTO_S;
    if (cfg.max_rto_s <= 0.0) cfg.max_rto_s = YNET_DEFAULT_MAX_RTO_S;
    if (cfg.max_rto_s < cfg.min_rto_s) cfg.max_rto_s = cfg.min_rto_s;
    if (cfg.initial_rto_s <= 0.0) cfg.initial_rto_s = YNET_DEFAULT_INITIAL_RTO_S;
    if (cfg.initial_rto_s < cfg.min_rto_s) cfg.initial_rto_s = cfg.min_rto_s;
    if (cfg.initial_rto_s > cfg.max_rto_s) cfg.initial_rto_s = cfg.max_rto_s;
    if (cfg.congestion.initial_rate_bps == 0) cfg.congestion.initial_rate_bps = YNET_DEFAULT_INIT_RATE_BPS;
    if (cfg.congestion.min_rate_bps == 0) cfg.congestion.min_rate_bps = YNET_DEFAULT_MIN_RATE_BPS;
    if (cfg.congestion.max_rate_bps == 0) cfg.congestion.max_rate_bps = YNET_DEFAULT_MAX_RATE_BPS;
    if (cfg.congestion.max_rate_bps < cfg.congestion.min_rate_bps) {
        cfg.congestion.max_rate_bps = cfg.congestion.min_rate_bps;
    }
    if (cfg.congestion.initial_rate_bps < cfg.congestion.min_rate_bps) {
        cfg.congestion.initial_rate_bps = cfg.congestion.min_rate_bps;
    }
    if (cfg.congestion.initial_rate_bps > cfg.congestion.max_rate_bps) {
        cfg.congestion.initial_rate_bps = cfg.congestion.max_rate_bps;
    }
    ch->cfg = cfg;
    update_max_payloads(ch, max_plaintext_size);

    ch->reassembly = (YNET_REASSEMBLY_SLOT*)allocator_allocate(
        &alloc,
        (u64)cfg.max_reassembly_slots_per_peer * sizeof(YNET_REASSEMBLY_SLOT),
        16,
        MEMORY_TAG_NET);
    if (!ch->reassembly) {
        ynet_channels_destroy(ch);
        return 0;
    }

    for (u32 i = 0; i < cfg.channel_count; ++i) {
        YNET_CHANNEL_STATE* cs = &ch->channels[i];
        cs->mode = cfg.modes[i];
        cs->window_size = cfg.reliable_window_size;
        cs->window_mask = (u16)(cfg.reliable_window_size - 1U);
        if (ch_is_reliable(cs->mode)) {
            cs->tx_slots = (YNET_TX_FRAME*)allocator_allocate(
                &alloc,
                (u64)cs->window_size * sizeof(YNET_TX_FRAME),
                16,
                MEMORY_TAG_NET);
            if (!cs->tx_slots) {
                ynet_channels_destroy(ch);
                return 0;
            }
        }
        if (cs->mode == YNET_CHANNEL_RELIABLE_ORDERED) {
            cs->rx_slots = (YNET_RX_FRAME*)allocator_allocate(
                &alloc,
                (u64)cs->window_size * sizeof(YNET_RX_FRAME),
                16,
                MEMORY_TAG_NET);
            if (!cs->rx_slots) {
                ynet_channels_destroy(ch);
                return 0;
            }
        }
    }

    ynet_channels_reset(ch, max_plaintext_size, 0.0);
    return ch;
}

static void release_all_blocks(YNET_PEER_CHANNELS* ch) {
    if (!ch) return;
    for (u32 i = 0; i < ch->cfg.channel_count; ++i) {
        YNET_CHANNEL_STATE* cs = &ch->channels[i];
        if (cs->tx_slots) {
            for (u32 s = 0; s < cs->window_size; ++s) {
                if (cs->tx_slots[s].occupied) {
                    release_pool_block(ch->frame_pool, &cs->tx_slots[s].block);
                    memset(&cs->tx_slots[s], 0, sizeof(YNET_TX_FRAME));
                }
            }
        }
        if (cs->rx_slots) {
            for (u32 s = 0; s < cs->window_size; ++s) {
                if (cs->rx_slots[s].occupied) {
                    release_pool_block(ch->frame_pool, &cs->rx_slots[s].block);
                    memset(&cs->rx_slots[s], 0, sizeof(YNET_RX_FRAME));
                }
            }
        }
        cs->tx_pending_count = 0;
    }

    while (ch->unreliable_count > 0) {
        YNET_UNRELIABLE_TX_ITEM* item = &ch->unreliable_tx[ch->unreliable_head];
        release_pool_block(ch->frame_pool, &item->block);
        memset(item, 0, sizeof(*item));
        ch->unreliable_head = (ch->unreliable_head + 1U) % YNET_UNRELIABLE_TX_QUEUE_SIZE;
        ch->unreliable_count--;
    }
    ch->unreliable_head = 0;
    ch->unreliable_tail = 0;

    if (ch->reassembly) {
        for (u32 i = 0; i < ch->cfg.max_reassembly_slots_per_peer; ++i) {
            if (ch->reassembly[i].occupied) {
                reassembly_release_slot(ch, &ch->reassembly[i]);
            }
        }
    }
    ch->reassembly_bytes_used = 0;
}

void ynet_channels_destroy(YNET_PEER_CHANNELS* ch) {
    if (!ch) return;
    release_all_blocks(ch);

    ALLOCATOR alloc = ch->allocator;
    for (u32 i = 0; i < ch->cfg.channel_count; ++i) {
        YNET_CHANNEL_STATE* cs = &ch->channels[i];
        if (cs->tx_slots) {
            allocator_free(&alloc, cs->tx_slots, (u64)cs->window_size * sizeof(YNET_TX_FRAME));
            cs->tx_slots = 0;
        }
        if (cs->rx_slots) {
            allocator_free(&alloc, cs->rx_slots, (u64)cs->window_size * sizeof(YNET_RX_FRAME));
            cs->rx_slots = 0;
        }
    }
    if (ch->reassembly) {
        allocator_free(&alloc, ch->reassembly, (u64)ch->cfg.max_reassembly_slots_per_peer * sizeof(YNET_REASSEMBLY_SLOT));
        ch->reassembly = 0;
    }
    allocator_free(&alloc, ch, sizeof(YNET_PEER_CHANNELS));
}

void ynet_channels_reset(YNET_PEER_CHANNELS* ch, u32 max_plaintext_size, f64 now_s) {
    if (!ch) return;
    release_all_blocks(ch);
    update_max_payloads(ch, max_plaintext_size);

    for (u32 i = 0; i < ch->cfg.channel_count; ++i) {
        YNET_CHANNEL_STATE* cs = &ch->channels[i];
        cs->tx_next_seq = 0;
        cs->tx_unacked_seq = 0;
        cs->next_frag_group_id = 1U;
        cs->rx_expected_seq = 0;
        cs->rx_highest_seq = 0;
        cs->rx_base_seq = 0;
        cs->rx_has_seq = false;
        memset(cs->rx_bitset, 0, sizeof(cs->rx_bitset));
        cs->tx_pending_count = 0;
    }

    memset(ch->sent_pkts, 0, sizeof(ch->sent_pkts));
    ch->next_pkt_seq = 1U;
    ch->has_rx_pkt = false;
    ch->rx_pkt_seq = 0;
    ch->rx_ack_bits = 0;
    ch->has_last_rx_ack = false;
    ch->last_rx_ack = 0;
    ch->ack_dirty = false;
    ch->ack_eliciting_rx_count = 0;
    ch->ack_dirty_since_s = now_s;
    ch->round_robin_ch = 0;

    ch->rtt = (YNET_RTT_STATS){
        .srtt_s = 0.0,
        .rttvar_s = 0.0,
        .min_rtt_s = 0.0,
        .rto_s = ch->cfg.initial_rto_s,
        .packet_loss_estimate = 0.0f,
        .rtt_samples = 0,
    };
    ch->send_rate_bps = (f64)ch->cfg.congestion.initial_rate_bps;
    f64 max_burst = (f64)(ch->max_plaintext_size + ch->wire_overhead_size) * 2.0;
    f64 rate_burst = ch->send_rate_bps * 0.10;
    if (rate_burst > max_burst) max_burst = rate_burst;
    ch->bucket_bytes = max_burst;
    ch->last_tick_s = now_s;
    ch->last_cc_increase_s = now_s;
    ch->last_cc_decrease_s = now_s;
    ch->acked_bytes_since_increase = 0;
    ch->tick_initialized = true;

    ch->stats = (YNET_CHANNEL_STATS){0};
}

u32 ynet_channels_max_single_payload(const YNET_PEER_CHANNELS* ch) {
    return ch ? ch->max_single_payload : 0;
}

u32 ynet_channels_max_frag_payload(const YNET_PEER_CHANNELS* ch) {
    return ch ? ch->max_frag_payload : 0;
}

YNET_CH_RESULT ynet_channels_send(YNET_PEER_CHANNELS* ch, u8 channel_id, const void* data, u32 size, f64 now_s) {
    (void)now_s;
    if (!ch || channel_id >= ch->cfg.channel_count) return YNET_CH_ERR_INVALID;
    if (!data && size > 0) return YNET_CH_ERR_INVALID;
    if (size > ch->cfg.max_message_size) return YNET_CH_ERR_TOO_LARGE;
    if (ch->max_single_payload == 0 || ch->max_frag_payload == 0) return YNET_CH_ERR_INVALID;

    YNET_CHANNEL_STATE* cs = &ch->channels[channel_id];
    const u8* bytes = (const u8*)data;
    b8 is_reliable = ch_is_reliable(cs->mode);

    b8 is_fragment = (size > ch->max_single_payload);
    u32 frag_count = 1U;
    if (is_fragment) {
        frag_count = (size + ch->max_frag_payload - 1U) / ch->max_frag_payload;
        if (frag_count > ch->cfg.max_fragments_per_message || frag_count > YNET_MAX_FRAGMENTS) {
            return YNET_CH_ERR_TOO_LARGE;
        }
    }

    if (is_reliable) {
        u32 in_flight = (u32)seq16_diff(cs->tx_next_seq, cs->tx_unacked_seq);
        if (in_flight + frag_count > cs->window_size) {
            return YNET_CH_ERR_WOULD_BLOCK;
        }
    } else {
        if (ch->unreliable_count + frag_count > YNET_UNRELIABLE_TX_QUEUE_SIZE) {
            return YNET_CH_ERR_WOULD_BLOCK;
        }
    }

    // Pre-allocate all fragment blocks so send is atomic on pool exhaustion.
    POOL_HANDLE handles[YNET_MAX_FRAGMENTS];
    u16 chunk_sizes[YNET_MAX_FRAGMENTS];
    for (u32 f = 0; f < frag_count; ++f) {
        u32 offset = is_fragment ? (f * ch->max_frag_payload) : 0U;
        u32 remaining = size - offset;
        u32 chunk = is_fragment ? (remaining > ch->max_frag_payload ? ch->max_frag_payload : remaining) : size;
        chunk_sizes[f] = (u16)chunk;
        handles[f] = POOL_HANDLE_INVALID;
        if (chunk > 0) {
            void* ptr = 0;
            POOL_HANDLE h = pool_allocator_allocate(ch->frame_pool, &ptr);
            if (!pool_handle_is_valid(h) || !ptr) {
                for (u32 k = 0; k < f; ++k) {
                    release_pool_block(ch->frame_pool, &handles[k]);
                }
                return YNET_CH_ERR_NO_BUFFERS;
            }
            memcpy(ptr, bytes + offset, (size_t)chunk);
            handles[f] = h;
        }
    }

    u16 group_id = 0;
    if (is_fragment) {
        group_id = cs->next_frag_group_id++;
        if (cs->next_frag_group_id == 0) cs->next_frag_group_id = 1U;
    }

    u16 base_seq = cs->tx_next_seq;
    for (u32 f = 0; f < frag_count; ++f) {
        if (is_reliable) {
            u16 seq = cs->tx_next_seq++;
            YNET_TX_FRAME* slot = &cs->tx_slots[seq & cs->window_mask];
            slot->occupied = 1U;
            slot->seq = seq;
            slot->block = handles[f];
            slot->payload_size = chunk_sizes[f];
            slot->is_fragment = is_fragment ? 1U : 0U;
            slot->frag_group_id = group_id;
            slot->frag_index = (u8)f;
            slot->frag_count = (u8)frag_count;
            slot->send_count = 0;
            slot->last_pkt_seq = 0;
            slot->last_send_s = 0.0;
            slot->next_retransmit_s = 0.0;
            cs->tx_pending_count++;
        } else {
            u16 seq = base_seq;
            if (f == 0 && cs->mode == YNET_CHANNEL_UNRELIABLE_SEQUENCED) {
                cs->tx_next_seq++;
            } else if (cs->mode == YNET_CHANNEL_UNRELIABLE) {
                seq = cs->tx_next_seq++;
            }
            YNET_UNRELIABLE_TX_ITEM* item = &ch->unreliable_tx[ch->unreliable_tail];
            item->block = handles[f];
            item->seq = seq;
            item->payload_size = chunk_sizes[f];
            item->channel_id = channel_id;
            item->is_fragment = is_fragment ? 1U : 0U;
            item->frag_group_id = group_id;
            item->frag_index = (u8)f;
            item->frag_count = (u8)frag_count;
            ch->unreliable_tail = (ch->unreliable_tail + 1U) % YNET_UNRELIABLE_TX_QUEUE_SIZE;
            ch->unreliable_count++;
        }
    }

    return YNET_CH_OK;
}

static void record_rtt_sample(YNET_PEER_CHANNELS* ch, f64 sample_s) {
    if (sample_s < 0.0) sample_s = 0.0;
    YNET_RTT_STATS* r = &ch->rtt;
    if (r->rtt_samples == 0) {
        r->srtt_s = sample_s;
        r->rttvar_s = sample_s * 0.5;
        r->min_rtt_s = sample_s;
    } else {
        f64 err = fabs(r->srtt_s - sample_s);
        r->rttvar_s = 0.75 * r->rttvar_s + 0.25 * err;
        r->srtt_s = 0.875 * r->srtt_s + 0.125 * sample_s;
        if (sample_s < r->min_rtt_s) r->min_rtt_s = sample_s;
    }
    r->rtt_samples++;

    f64 g = 0.010;
    f64 v = 4.0 * r->rttvar_s;
    f64 rto = r->srtt_s + (v > g ? v : g);
    if (rto < ch->cfg.min_rto_s) rto = ch->cfg.min_rto_s;
    if (rto > ch->cfg.max_rto_s) rto = ch->cfg.max_rto_s;
    r->rto_s = rto;
}

static void ack_reliable_frame(YNET_PEER_CHANNELS* ch, u8 channel_id, u16 seq) {
    if (channel_id >= ch->cfg.channel_count) return;
    YNET_CHANNEL_STATE* cs = &ch->channels[channel_id];
    if (!cs->tx_slots) return;
    YNET_TX_FRAME* slot = &cs->tx_slots[seq & cs->window_mask];
    if (!slot->occupied || slot->seq != seq) return;

    release_pool_block(ch->frame_pool, &slot->block);
    memset(slot, 0, sizeof(*slot));
    if (cs->tx_pending_count > 0) cs->tx_pending_count--;

    while (cs->tx_unacked_seq != cs->tx_next_seq) {
        YNET_TX_FRAME* oldest = &cs->tx_slots[cs->tx_unacked_seq & cs->window_mask];
        if (oldest->occupied && oldest->seq == cs->tx_unacked_seq) break;
        cs->tx_unacked_seq++;
    }
}

static void accelerate_retransmit_for_lost_packet(YNET_PEER_CHANNELS* ch, const YNET_SENT_PACKET* pkt, f64 now_s) {
    for (u8 i = 0; i < pkt->frame_count; ++i) {
        u8 cid = pkt->frames[i].channel_id;
        u16 seq = pkt->frames[i].seq;
        if (cid >= ch->cfg.channel_count) continue;
        YNET_CHANNEL_STATE* cs = &ch->channels[cid];
        if (!cs->tx_slots) continue;
        YNET_TX_FRAME* slot = &cs->tx_slots[seq & cs->window_mask];
        if (slot->occupied && slot->seq == seq && slot->last_pkt_seq == pkt->pkt_seq) {
            if (slot->next_retransmit_s > now_s) {
                slot->next_retransmit_s = now_s;
            }
        }
    }
}

static void detect_packet_losses(YNET_PEER_CHANNELS* ch, f64 now_s) {
    f64 base_rto = ch->rtt.rto_s > 0.080 ? ch->rtt.rto_s : 0.080;
    f64 early_timeout = ch->rtt.srtt_s * 1.25;
    if (early_timeout < 0.040) early_timeout = 0.040;
    f64 cc_cooldown = ch->rtt.srtt_s > 0.100 ? ch->rtt.srtt_s : 0.100;

    for (u32 i = 0; i < YNET_SENT_PACKET_WINDOW; ++i) {
        YNET_SENT_PACKET* pkt = &ch->sent_pkts[i];
        if (!pkt->in_flight || pkt->acked || pkt->lost) continue;
        f64 age = now_s - pkt->send_time_s;
        b8 timed_out = (age > base_rto);
        b8 gap_lost = (ch->has_last_rx_ack &&
                       seq16_greater(ch->last_rx_ack, pkt->pkt_seq) &&
                       seq16_diff(ch->last_rx_ack, pkt->pkt_seq) >= 16U &&
                       age > early_timeout);
        if (!timed_out && !gap_lost) continue;

        pkt->in_flight = false;
        pkt->lost = true;
        ch->stats.packets_lost++;
        ch->rtt.packet_loss_estimate = ch->rtt.packet_loss_estimate * 0.90f + 0.10f;
        accelerate_retransmit_for_lost_packet(ch, pkt, now_s);

        if (!ch->cfg.congestion.disable_congestion_control &&
            (now_s - ch->last_cc_decrease_s >= cc_cooldown)) {
            f64 next_rate = ch->send_rate_bps * 0.70;
            f64 min_rate = (f64)ch->cfg.congestion.min_rate_bps;
            if (next_rate < min_rate) next_rate = min_rate;
            ch->send_rate_bps = next_rate;
            ch->last_cc_decrease_s = now_s;
            ch->last_cc_increase_s = now_s;
            ch->acked_bytes_since_increase = 0;
            ch->stats.rate_reductions++;
        }
    }
}

static void process_incoming_ack(YNET_PEER_CHANNELS* ch, u16 ack, u64 ack_bits, f64 now_s) {
    if (!ch->has_last_rx_ack || seq16_greater(ack, ch->last_rx_ack)) {
        ch->has_last_rx_ack = true;
        ch->last_rx_ack = ack;
    }

    b8 any_acked = false;
    for (u32 k = 0; k <= 64U; ++k) {
        if (k > 0U && ((ack_bits >> (k - 1U)) & 1ULL) == 0ULL) continue;
        u16 s = (u16)(ack - (u16)k);
        YNET_SENT_PACKET* pkt = &ch->sent_pkts[s & (YNET_SENT_PACKET_WINDOW - 1U)];
        if (!pkt->in_flight || pkt->pkt_seq != s || pkt->acked) continue;

        pkt->acked = true;
        pkt->in_flight = false;
        any_acked = true;
        ch->stats.packets_acked++;
        ch->rtt.packet_loss_estimate *= 0.90f;
        ch->acked_bytes_since_increase += (u64)pkt->wire_bytes;

        record_rtt_sample(ch, now_s - pkt->send_time_s);

        for (u8 fi = 0; fi < pkt->frame_count; ++fi) {
            ack_reliable_frame(ch, pkt->frames[fi].channel_id, pkt->frames[fi].seq);
        }
    }

    if (any_acked && !ch->cfg.congestion.disable_congestion_control) {
        f64 inc_interval = ch->rtt.srtt_s > 0.050 ? ch->rtt.srtt_s : 0.050;
        if (now_s - ch->last_cc_increase_s >= inc_interval && ch->acked_bytes_since_increase > 0) {
            f64 bump = (f64)(ch->max_plaintext_size + ch->wire_overhead_size) * 4.0;
            f64 prop = (f64)ch->acked_bytes_since_increase * 0.15;
            if (prop > bump) bump = prop;
            f64 max_rate = (f64)ch->cfg.congestion.max_rate_bps;
            ch->send_rate_bps += bump;
            if (ch->send_rate_bps > max_rate) ch->send_rate_bps = max_rate;
            ch->last_cc_increase_s = now_s;
            ch->acked_bytes_since_increase = 0;
        }
    }

    detect_packet_losses(ch, now_s);
}

static void record_rx_pkt_seq(YNET_PEER_CHANNELS* ch, u16 pkt_seq, b8 ack_eliciting, f64 now_s) {
    if (!ch->has_rx_pkt) {
        ch->has_rx_pkt = true;
        ch->rx_pkt_seq = pkt_seq;
        ch->rx_ack_bits = 0;
    } else if (seq16_greater(pkt_seq, ch->rx_pkt_seq)) {
        u16 diff = seq16_diff(pkt_seq, ch->rx_pkt_seq);
        ch->rx_ack_bits = (diff >= 64U) ? 0ULL : (ch->rx_ack_bits << diff);
        if (diff >= 1U && diff <= 64U) {
            ch->rx_ack_bits |= (1ULL << (diff - 1U));
        }
        ch->rx_pkt_seq = pkt_seq;
    } else {
        u16 diff = seq16_diff(ch->rx_pkt_seq, pkt_seq);
        if (diff >= 1U && diff <= 64U) {
            ch->rx_ack_bits |= (1ULL << (diff - 1U));
        }
    }

    if (ack_eliciting) {
        if (!ch->ack_dirty) {
            ch->ack_dirty = true;
            ch->ack_dirty_since_s = now_s;
        }
        ch->ack_eliciting_rx_count++;
    }
}

static b8 deliver_reassembly_slot(
    YNET_PEER_CHANNELS* ch,
    YNET_REASSEMBLY_SLOT* slot,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    if (!slot->complete || !on_deliver_frags) return false;
    YNET_CHANNEL_STATE* cs = &ch->channels[slot->channel_id];

    if (cs->mode == YNET_CHANNEL_UNRELIABLE_SEQUENCED) {
        if (cs->rx_has_seq && !seq16_greater(slot->msg_seq, cs->rx_highest_seq)) {
            ch->stats.messages_dropped_stale++;
            reassembly_release_slot(ch, slot);
            return true;
        }
    }

    const u8* ptrs[YNET_MAX_FRAGMENTS];
    u16 sizes[YNET_MAX_FRAGMENTS];
    u32 total = 0;
    for (u32 i = 0; i < slot->frag_count; ++i) {
        const u8* p = (const u8*)pool_allocator_get(ch->frame_pool, slot->blocks[i]);
        if (!p) {
            reassembly_release_slot(ch, slot);
            return true;
        }
        ptrs[i] = p;
        sizes[i] = slot->sizes[i];
        total += (u32)slot->sizes[i];
    }

    if (total > ch->cfg.max_message_size) {
        ch->stats.fragments_dropped_cap++;
        reassembly_release_slot(ch, slot);
        return true;
    }

    if (!on_deliver_frags(user_data, slot->channel_id, ptrs, sizes, (u32)slot->frag_count, total)) {
        return false;
    }

    if (cs->mode == YNET_CHANNEL_UNRELIABLE_SEQUENCED) {
        cs->rx_has_seq = true;
        cs->rx_highest_seq = slot->msg_seq;
    }
    reassembly_release_slot(ch, slot);
    return true;
}

typedef enum REASM_RESULT {
    REASM_DUP_OR_INVALID = 0,
    REASM_DROPPED_CAP = 1,
    REASM_BUFFERED = 2,
    REASM_COMPLETE = 3,
} REASM_RESULT;

static REASM_RESULT reassembly_insert_fragment(
    YNET_PEER_CHANNELS* ch,
    u8 channel_id,
    b8 is_reliable,
    u16 frag_group_id,
    u16 msg_seq,
    u8 frag_index,
    u8 frag_count,
    const u8* data,
    u16 data_size,
    f64 now_s,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    if (frag_count < 2U || frag_count > ch->cfg.max_fragments_per_message || frag_count > YNET_MAX_FRAGMENTS ||
        frag_index >= frag_count || data_size == 0 || data_size > ch->max_frag_payload) {
        return REASM_DUP_OR_INVALID;
    }

    // Strict per-peer reassembly memory cap BEFORE allocating a pool block.
    if (ch->reassembly_bytes_used + (u32)data_size > ch->cfg.max_reassembly_bytes_per_peer) {
        ch->stats.fragments_dropped_cap++;
        return REASM_DROPPED_CAP;
    }

    YNET_REASSEMBLY_SLOT* slot = 0;
    YNET_REASSEMBLY_SLOT* free_slot = 0;
    for (u32 i = 0; i < ch->cfg.max_reassembly_slots_per_peer; ++i) {
        YNET_REASSEMBLY_SLOT* s = &ch->reassembly[i];
        if (s->occupied) {
            if (s->channel_id == channel_id && s->frag_group_id == frag_group_id) {
                if (s->frag_count != frag_count || s->is_reliable != is_reliable) {
                    return REASM_DUP_OR_INVALID;
                }
                slot = s;
                break;
            }
        } else if (!free_slot) {
            free_slot = s;
        }
    }

    if (!slot) {
        if (!free_slot) {
            ch->stats.fragments_dropped_cap++;
            return REASM_DROPPED_CAP;
        }
        slot = free_slot;
        memset(slot, 0, sizeof(*slot));
        slot->occupied = true;
        slot->is_reliable = is_reliable;
        slot->channel_id = channel_id;
        slot->frag_group_id = frag_group_id;
        slot->msg_seq = msg_seq;
        slot->frag_count = frag_count;
        slot->created_s = now_s;
        slot->last_frag_s = now_s;
    }

    if (pool_handle_is_valid(slot->blocks[frag_index])) {
        return REASM_DUP_OR_INVALID;
    }

    void* dst = 0;
    POOL_HANDLE h = pool_allocator_allocate(ch->frame_pool, &dst);
    if (!pool_handle_is_valid(h) || !dst) {
        ch->stats.fragments_dropped_cap++;
        // Clean up empty newly allocated slot.
        if (slot->received_count == 0) {
            memset(slot, 0, sizeof(*slot));
        }
        return REASM_DROPPED_CAP;
    }

    memcpy(dst, data, (size_t)data_size);
    slot->blocks[frag_index] = h;
    slot->sizes[frag_index] = data_size;
    slot->bytes_used += (u32)data_size;
    slot->received_count++;
    slot->last_frag_s = now_s;
    ch->reassembly_bytes_used += (u32)data_size;

    if (slot->received_count == slot->frag_count) {
        slot->complete = true;
        (void)deliver_reassembly_slot(ch, slot, on_deliver_frags, user_data);
        return REASM_COMPLETE;
    }
    return REASM_BUFFERED;
}

static void drain_reliable_ordered_channel(
    YNET_PEER_CHANNELS* ch,
    u8 channel_id,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    YNET_CHANNEL_STATE* cs = &ch->channels[channel_id];
    if (!cs->rx_slots) return;

    while (true) {
        u16 head_seq = cs->rx_expected_seq;
        YNET_RX_FRAME* head = &cs->rx_slots[head_seq & cs->window_mask];
        if (!head->occupied || head->seq != head_seq) break;

        if (!head->is_fragment) {
            const u8* ptr = 0;
            if (head->payload_size > 0) {
                ptr = (const u8*)pool_allocator_get(ch->frame_pool, head->block);
                if (!ptr) {
                    release_pool_block(ch->frame_pool, &head->block);
                    memset(head, 0, sizeof(*head));
                    cs->rx_expected_seq++;
                    continue;
                }
            }
            if (on_deliver && !on_deliver(user_data, channel_id, ptr, (u32)head->payload_size)) {
                break;  // App RX queue full; retry next tick.
            }
            release_pool_block(ch->frame_pool, &head->block);
            memset(head, 0, sizeof(*head));
            cs->rx_expected_seq++;
            continue;
        }

        // Fragmented RELIABLE_ORDERED message occupies consecutive sequences [head_seq, head_seq + frag_count - 1].
        if (head->frag_index != 0 || head->frag_count < 2U || head->frag_count > ch->cfg.max_fragments_per_message ||
            head->frag_count > cs->window_size) {
            if (ch->reassembly_bytes_used >= head->payload_size) {
                ch->reassembly_bytes_used -= head->payload_size;
            } else {
                ch->reassembly_bytes_used = 0;
            }
            release_pool_block(ch->frame_pool, &head->block);
            memset(head, 0, sizeof(*head));
            cs->rx_expected_seq++;
            continue;
        }

        u16 group_id = head->frag_group_id;
        u8 frag_count = head->frag_count;
        b8 ready = true;
        b8 corrupt = false;
        u32 total = 0;
        const u8* ptrs[YNET_MAX_FRAGMENTS];
        u16 sizes[YNET_MAX_FRAGMENTS];

        for (u8 k = 0; k < frag_count; ++k) {
            u16 seq = (u16)(head_seq + (u16)k);
            YNET_RX_FRAME* f = &cs->rx_slots[seq & cs->window_mask];
            if (!f->occupied || f->seq != seq) {
                ready = false;
                break;
            }
            if (!f->is_fragment || f->frag_group_id != group_id || f->frag_count != frag_count || f->frag_index != k) {
                corrupt = true;
                break;
            }
            const u8* p = (const u8*)pool_allocator_get(ch->frame_pool, f->block);
            if (!p) {
                corrupt = true;
                break;
            }
            ptrs[k] = p;
            sizes[k] = f->payload_size;
            total += (u32)f->payload_size;
        }

        if (corrupt) {
            if (ch->reassembly_bytes_used >= head->payload_size) {
                ch->reassembly_bytes_used -= head->payload_size;
            } else {
                ch->reassembly_bytes_used = 0;
            }
            release_pool_block(ch->frame_pool, &head->block);
            memset(head, 0, sizeof(*head));
            cs->rx_expected_seq++;
            continue;
        }
        if (!ready) break;

        if (total <= ch->cfg.max_message_size && on_deliver_frags) {
            if (!on_deliver_frags(user_data, channel_id, ptrs, sizes, (u32)frag_count, total)) {
                break;  // App RX queue full; retry next tick.
            }
        }

        for (u8 k = 0; k < frag_count; ++k) {
            u16 seq = (u16)(head_seq + (u16)k);
            YNET_RX_FRAME* f = &cs->rx_slots[seq & cs->window_mask];
            if (ch->reassembly_bytes_used >= f->payload_size) {
                ch->reassembly_bytes_used -= f->payload_size;
            } else {
                ch->reassembly_bytes_used = 0;
            }
            release_pool_block(ch->frame_pool, &f->block);
            memset(f, 0, sizeof(*f));
        }
        cs->rx_expected_seq = (u16)(head_seq + (u16)frag_count);
    }
}

static void handle_incoming_frame(
    YNET_PEER_CHANNELS* ch,
    u8 channel_id,
    b8 is_reliable_flag,
    b8 is_fragment,
    u16 seq,
    u16 frag_group_id,
    u8 frag_index,
    u8 frag_count,
    const u8* data,
    u16 data_size,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    if (channel_id >= ch->cfg.channel_count) return;
    YNET_CHANNEL_STATE* cs = &ch->channels[channel_id];
    b8 expect_reliable = ch_is_reliable(cs->mode);
    if (is_reliable_flag != expect_reliable) return;

    switch (cs->mode) {
        case YNET_CHANNEL_UNRELIABLE: {
            if (!is_fragment) {
                if (on_deliver) (void)on_deliver(user_data, channel_id, data, (u32)data_size);
            } else {
                (void)reassembly_insert_fragment(ch, channel_id, false, frag_group_id, seq, frag_index, frag_count, data, data_size, now_s, on_deliver_frags, user_data);
            }
            break;
        }
        case YNET_CHANNEL_UNRELIABLE_SEQUENCED: {
            if (cs->rx_has_seq && !seq16_greater(seq, cs->rx_highest_seq)) {
                ch->stats.messages_dropped_stale++;
                return;
            }
            if (!is_fragment) {
                if (on_deliver && on_deliver(user_data, channel_id, data, (u32)data_size)) {
                    cs->rx_has_seq = true;
                    cs->rx_highest_seq = seq;
                }
            } else {
                (void)reassembly_insert_fragment(ch, channel_id, false, frag_group_id, seq, frag_index, frag_count, data, data_size, now_s, on_deliver_frags, user_data);
            }
            break;
        }
        case YNET_CHANNEL_RELIABLE_ORDERED: {
            if (!cs->rx_slots) return;
            if (!seq16_ge(seq, cs->rx_expected_seq)) return;
            u16 dist = seq16_diff(seq, cs->rx_expected_seq);
            if (dist >= cs->window_size) return;

            YNET_RX_FRAME* slot = &cs->rx_slots[seq & cs->window_mask];
            if (slot->occupied && slot->seq == seq) return;  // Duplicate

            if (is_fragment) {
                if (frag_count < 2U || frag_count > ch->cfg.max_fragments_per_message || frag_count > YNET_MAX_FRAGMENTS ||
                    frag_index >= frag_count || data_size == 0 || data_size > ch->max_frag_payload) {
                    return;
                }
                if (ch->reassembly_bytes_used + (u32)data_size > ch->cfg.max_reassembly_bytes_per_peer) {
                    ch->stats.fragments_dropped_cap++;
                    return;
                }
            } else if (data_size > ch->max_single_payload) {
                return;
            }

            POOL_HANDLE h = POOL_HANDLE_INVALID;
            if (data_size > 0) {
                void* dst = 0;
                h = pool_allocator_allocate(ch->frame_pool, &dst);
                if (!pool_handle_is_valid(h) || !dst) {
                    ch->stats.fragments_dropped_cap++;
                    return;
                }
                memcpy(dst, data, (size_t)data_size);
                if (is_fragment) ch->reassembly_bytes_used += (u32)data_size;
            }

            slot->occupied = 1U;
            slot->seq = seq;
            slot->block = h;
            slot->payload_size = data_size;
            slot->is_fragment = is_fragment ? 1U : 0U;
            slot->frag_group_id = frag_group_id;
            slot->frag_index = frag_index;
            slot->frag_count = frag_count;

            drain_reliable_ordered_channel(ch, channel_id, on_deliver, on_deliver_frags, user_data);
            break;
        }
        case YNET_CHANNEL_RELIABLE_UNORDERED: {
            if (!seq16_ge(seq, cs->rx_base_seq)) return;  // Duplicate (behind base)
            u16 diff = seq16_diff(seq, cs->rx_base_seq);
            if (diff >= cs->window_size) return;
            if (bitset256_get(cs->rx_bitset, (u32)diff)) return;  // Duplicate

            if (!is_fragment) {
                if (on_deliver && !on_deliver(user_data, channel_id, data, (u32)data_size)) {
                    return;  // Don't mark received so sender retransmits when queue frees.
                }
            } else {
                REASM_RESULT r = reassembly_insert_fragment(ch, channel_id, true, frag_group_id, seq, frag_index, frag_count, data, data_size, now_s, on_deliver_frags, user_data);
                if (r == REASM_DROPPED_CAP) {
                    return;  // Leave un-marked so sender retries once cap frees.
                }
                if (r == REASM_DUP_OR_INVALID) {
                    return;
                }
            }

            bitset256_set(cs->rx_bitset, (u32)diff);
            while (bitset256_get(cs->rx_bitset, 0U)) {
                bitset256_shift_right1(cs->rx_bitset);
                cs->rx_base_seq++;
            }
            break;
        }
    }
}

void ynet_channels_tick(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    if (!ch) return;

    if (!ch->tick_initialized) {
        ch->last_tick_s = now_s;
        ch->tick_initialized = true;
    }
    f64 dt = now_s - ch->last_tick_s;
    if (dt < 0.0) dt = 0.0;
    ch->last_tick_s = now_s;

    // Refill token bucket for congestion pacing.
    f64 max_burst = (f64)(ch->max_plaintext_size + ch->wire_overhead_size) * 2.0;
    f64 rate_burst = ch->send_rate_bps * 0.10;
    if (rate_burst > max_burst) max_burst = rate_burst;
    ch->bucket_bytes += ch->send_rate_bps * dt;
    if (ch->bucket_bytes > max_burst) ch->bucket_bytes = max_burst;

    detect_packet_losses(ch, now_s);

    // Retry any pending RELIABLE_ORDERED deliveries and completed reassembly slots.
    for (u32 i = 0; i < ch->cfg.channel_count; ++i) {
        if (ch->channels[i].mode == YNET_CHANNEL_RELIABLE_ORDERED) {
            drain_reliable_ordered_channel(ch, (u8)i, on_deliver, on_deliver_frags, user_data);
        }
    }

    if (ch->reassembly) {
        for (u32 i = 0; i < ch->cfg.max_reassembly_slots_per_peer; ++i) {
            YNET_REASSEMBLY_SLOT* slot = &ch->reassembly[i];
            if (!slot->occupied) continue;
            if (slot->complete) {
                (void)deliver_reassembly_slot(ch, slot, on_deliver_frags, user_data);
            } else if (!slot->is_reliable && (now_s - slot->last_frag_s >= ch->cfg.fragment_timeout_s)) {
                ch->stats.fragments_timed_out++;
                reassembly_release_slot(ch, slot);
            }
        }
    }
}

b8 ynet_channels_process_packet(
    YNET_PEER_CHANNELS* ch,
    u8 pkt_flags,
    const u8* payload,
    u32 payload_size,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data) {
    if (!ch || !payload || payload_size < YNET_DATA_ACK_HEADER_SIZE) return false;

    u16 pkt_seq = read_le16(payload);
    u16 ack = read_le16(payload + 2U);
    u64 ack_bits = read_le64(payload + 4U);

    record_rx_pkt_seq(ch, pkt_seq, (pkt_flags & YNET_PKT_FLAG_ACK_ELICITING) != 0U, now_s);
    if ((pkt_flags & YNET_PKT_FLAG_HAS_ACK) != 0U) {
        process_incoming_ack(ch, ack, ack_bits, now_s);
    }

    u32 offset = YNET_DATA_ACK_HEADER_SIZE;
    while (offset < payload_size) {
        if (payload_size - offset < YNET_FRAME_HEADER_SIZE) return false;
        u8 meta = payload[offset];
        u8 channel_id = (u8)(meta & YNET_FRAME_META_CH_MASK);
        b8 is_fragment = (meta & YNET_FRAME_META_FRAG_BIT) != 0U;
        b8 is_reliable = (meta & YNET_FRAME_META_RELIABLE_BIT) != 0U;
        u16 data_size = read_le16(payload + offset + 1U);
        u16 seq = read_le16(payload + offset + 3U);
        offset += YNET_FRAME_HEADER_SIZE;

        u16 frag_group_id = 0;
        u8 frag_index = 0;
        u8 frag_count = 1U;
        if (is_fragment) {
            if (payload_size - offset < YNET_FRAG_EXTRA_HEADER_SIZE) return false;
            frag_group_id = read_le16(payload + offset);
            frag_index = payload[offset + 2U];
            frag_count = payload[offset + 3U];
            offset += YNET_FRAG_EXTRA_HEADER_SIZE;
        }

        if (payload_size - offset < (u32)data_size) return false;

        handle_incoming_frame(
            ch, channel_id, is_reliable, is_fragment, seq,
            frag_group_id, frag_index, frag_count,
            payload + offset, data_size, now_s,
            on_deliver, on_deliver_frags, user_data);
        offset += (u32)data_size;
    }

    return true;
}

static u32 write_frame_to_buf(
    u8* dst,
    u32 cap,
    u8 channel_id,
    b8 is_reliable,
    b8 is_fragment,
    u16 seq,
    u16 frag_group_id,
    u8 frag_index,
    u8 frag_count,
    const u8* payload,
    u16 payload_size) {
    u32 hdr = YNET_FRAME_HEADER_SIZE + (is_fragment ? YNET_FRAG_EXTRA_HEADER_SIZE : 0U);
    if (hdr + (u32)payload_size > cap) return 0U;

    u8 meta = (u8)(channel_id & YNET_FRAME_META_CH_MASK);
    if (is_fragment) meta |= YNET_FRAME_META_FRAG_BIT;
    if (is_reliable) meta |= YNET_FRAME_META_RELIABLE_BIT;

    dst[0] = meta;
    write_le16(dst + 1U, payload_size);
    write_le16(dst + 3U, seq);
    u32 pos = YNET_FRAME_HEADER_SIZE;
    if (is_fragment) {
        write_le16(dst + pos, frag_group_id);
        dst[pos + 2U] = frag_index;
        dst[pos + 3U] = frag_count;
        pos += YNET_FRAG_EXTRA_HEADER_SIZE;
    }
    if (payload_size > 0 && payload) {
        memcpy(dst + pos, payload, (size_t)payload_size);
        pos += (u32)payload_size;
    }
    return pos;
}

b8 ynet_channels_build_packet(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    b8 force_keepalive,
    u8* out_flags,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size) {
    if (out_flags) *out_flags = 0;
    if (out_size) *out_size = 0;
    if (!ch || !out_buf || out_capacity < YNET_DATA_ACK_HEADER_SIZE) return false;

    u32 limit = out_capacity < ch->max_plaintext_size ? out_capacity : ch->max_plaintext_size;
    if (limit < YNET_DATA_ACK_HEADER_SIZE) return false;

    b8 allow_data = ch->cfg.congestion.disable_congestion_control || (ch->bucket_bytes > 0.0);

    u32 offset = YNET_DATA_ACK_HEADER_SIZE;
    u8 frame_count = 0;
    u8 reliable_ref_count = 0;
    YNET_SENT_FRAME_REF sent_refs[YNET_MAX_FRAMES_PER_PACKET];
    u16 pkt_seq = ch->next_pkt_seq;

    if (allow_data) {
        // 1. Pack due reliable frames first (round-robin across reliable channels for fairness).
        for (u32 pass = 0; pass < ch->cfg.channel_count && frame_count < YNET_MAX_FRAMES_PER_PACKET; ++pass) {
            u8 cid = (u8)((ch->round_robin_ch + pass) % ch->cfg.channel_count);
            YNET_CHANNEL_STATE* cs = &ch->channels[cid];
            if (!cs->tx_slots || cs->tx_pending_count == 0) continue;

            u16 seq = cs->tx_unacked_seq;
            u16 end = cs->tx_next_seq;
            while (seq != end && frame_count < YNET_MAX_FRAMES_PER_PACKET) {
                YNET_TX_FRAME* slot = &cs->tx_slots[seq & cs->window_mask];
                if (slot->occupied && slot->seq == seq) {
                    b8 due = (slot->send_count == 0) || (now_s >= slot->next_retransmit_s);
                    if (due) {
                        u32 need = YNET_FRAME_HEADER_SIZE +
                                   (slot->is_fragment ? YNET_FRAG_EXTRA_HEADER_SIZE : 0U) +
                                   (u32)slot->payload_size;
                        if (offset + need <= limit) {
                            const u8* payload_ptr = 0;
                            if (slot->payload_size > 0) {
                                payload_ptr = (const u8*)pool_allocator_get(ch->frame_pool, slot->block);
                            }
                            u32 written = write_frame_to_buf(
                                out_buf + offset, limit - offset,
                                cid, true, slot->is_fragment != 0U,
                                slot->seq, slot->frag_group_id, slot->frag_index, slot->frag_count,
                                payload_ptr, slot->payload_size);
                            if (written > 0) {
                                offset += written;
                                sent_refs[reliable_ref_count].channel_id = cid;
                                sent_refs[reliable_ref_count].seq = slot->seq;
                                reliable_ref_count++;
                                frame_count++;

                                if (slot->send_count > 0) {
                                    ch->stats.retransmissions++;
                                }
                                slot->send_count++;
                                slot->last_pkt_seq = pkt_seq;
                                slot->last_send_s = now_s;
                                u32 shift = slot->send_count > 1U ? (slot->send_count - 1U) : 0U;
                                if (shift > 3U) shift = 3U;
                                f64 backoff = ch->rtt.rto_s * (f64)(1U << shift);
                                if (backoff < ch->cfg.min_rto_s) backoff = ch->cfg.min_rto_s;
                                if (backoff > ch->cfg.max_rto_s) backoff = ch->cfg.max_rto_s;
                                slot->next_retransmit_s = now_s + backoff;
                            }
                        }
                    }
                }
                seq++;
            }
        }
        if (ch->cfg.channel_count > 0) {
            ch->round_robin_ch = (u8)((ch->round_robin_ch + 1U) % ch->cfg.channel_count);
        }

        // 2. Pack unreliable frames while space remains.
        while (ch->unreliable_count > 0 && frame_count < YNET_MAX_FRAMES_PER_PACKET) {
            YNET_UNRELIABLE_TX_ITEM* item = &ch->unreliable_tx[ch->unreliable_head];
            u32 need = YNET_FRAME_HEADER_SIZE +
                       (item->is_fragment ? YNET_FRAG_EXTRA_HEADER_SIZE : 0U) +
                       (u32)item->payload_size;
            if (offset + need > limit) break;

            const u8* payload_ptr = 0;
            if (item->payload_size > 0) {
                payload_ptr = (const u8*)pool_allocator_get(ch->frame_pool, item->block);
            }
            u32 written = write_frame_to_buf(
                out_buf + offset, limit - offset,
                item->channel_id, false, item->is_fragment != 0U,
                item->seq, item->frag_group_id, item->frag_index, item->frag_count,
                payload_ptr, item->payload_size);
            if (written == 0) break;

            offset += written;
            frame_count++;
            release_pool_block(ch->frame_pool, &item->block);
            memset(item, 0, sizeof(*item));
            ch->unreliable_head = (ch->unreliable_head + 1U) % YNET_UNRELIABLE_TX_QUEUE_SIZE;
            ch->unreliable_count--;
        }
    }

    b8 need_ack_only = (ch->ack_dirty && (ch->ack_eliciting_rx_count >= 2U || (now_s - ch->ack_dirty_since_s >= 0.010)));
    if (frame_count == 0 && !force_keepalive && !need_ack_only) {
        return false;
    }

    b8 ack_eliciting = (frame_count > 0) || force_keepalive;
    u8 flags = 0;
    if (ch->has_rx_pkt) flags |= YNET_PKT_FLAG_HAS_ACK;
    if (ack_eliciting) flags |= YNET_PKT_FLAG_ACK_ELICITING;

    write_le16(out_buf, pkt_seq);
    write_le16(out_buf + 2U, ch->rx_pkt_seq);
    write_le64(out_buf + 4U, ch->rx_ack_bits);
    ch->next_pkt_seq++;

    ch->ack_dirty = false;
    ch->ack_eliciting_rx_count = 0;

    u32 wire_size = offset + ch->wire_overhead_size;
    if (ack_eliciting) {
        YNET_SENT_PACKET* rec = &ch->sent_pkts[pkt_seq & (YNET_SENT_PACKET_WINDOW - 1U)];
        rec->pkt_seq = pkt_seq;
        rec->wire_bytes = (u16)(wire_size > 65535U ? 65535U : wire_size);
        rec->frame_count = reliable_ref_count;
        rec->in_flight = true;
        rec->acked = false;
        rec->lost = false;
        rec->send_time_s = now_s;
        for (u8 i = 0; i < reliable_ref_count; ++i) {
            rec->frames[i] = sent_refs[i];
        }
    }

    if (frame_count > 0 && !ch->cfg.congestion.disable_congestion_control) {
        ch->bucket_bytes -= (f64)wire_size;
    }

    if (out_flags) *out_flags = flags;
    if (out_size) *out_size = offset;
    return true;
}

void ynet_channels_rtt_stats(const YNET_PEER_CHANNELS* ch, YNET_RTT_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = ch ? ch->rtt : (YNET_RTT_STATS){0};
}

void ynet_channels_stats(const YNET_PEER_CHANNELS* ch, YNET_CHANNEL_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = ch ? ch->stats : (YNET_CHANNEL_STATS){0};
}

f64 ynet_channels_send_rate_bps(const YNET_PEER_CHANNELS* ch) {
    return ch ? ch->send_rate_bps : 0.0;
}

u32 ynet_channels_reassembly_bytes_used(const YNET_PEER_CHANNELS* ch) {
    return ch ? ch->reassembly_bytes_used : 0;
}

u32 ynet_channels_pending_reliable_count(const YNET_PEER_CHANNELS* ch) {
    if (!ch) return 0;
    u32 total = 0;
    for (u32 i = 0; i < ch->cfg.channel_count; ++i) {
        total += ch->channels[i].tx_pending_count;
    }
    return total;
}

#endif  // !YNET_DISABLED
