#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "memory/pool_allocator.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define YNET_MAX_CHANNELS 8U
#define YNET_DEFAULT_CHANNEL_COUNT 4U
#define YNET_RELIABLE_WINDOW_MAX 256U
#define YNET_MAX_FRAGMENTS 64U
#define YNET_SENT_PACKET_WINDOW 256U
#define YNET_MAX_FRAMES_PER_PACKET 16U
#define YNET_UNRELIABLE_TX_QUEUE_SIZE 128U

#define YNET_DATA_ACK_HEADER_SIZE 12U    // pkt_seq(u16) + ack(u16) + ack_bits(u64)
#define YNET_FRAME_HEADER_SIZE 5U        // meta(u8) + payload_size(u16) + seq(u16)
#define YNET_FRAG_EXTRA_HEADER_SIZE 4U   // frag_group_id(u16) + frag_index(u8) + frag_count(u8)

#define YNET_PKT_FLAG_HAS_ACK 0x01U
#define YNET_PKT_FLAG_ACK_ELICITING 0x02U

typedef enum YNET_CHANNEL_MODE {
    YNET_CHANNEL_UNRELIABLE = 0,
    YNET_CHANNEL_UNRELIABLE_SEQUENCED = 1,
    YNET_CHANNEL_RELIABLE_ORDERED = 2,
    YNET_CHANNEL_RELIABLE_UNORDERED = 3,
} YNET_CHANNEL_MODE;

typedef enum YNET_CH_RESULT {
    YNET_CH_OK = 0,
    YNET_CH_ERR_INVALID = -1,
    YNET_CH_ERR_TOO_LARGE = -2,
    YNET_CH_ERR_WOULD_BLOCK = -3,
    YNET_CH_ERR_NO_BUFFERS = -4,
} YNET_CH_RESULT;

typedef struct YNET_RTT_STATS {
    f64 srtt_s;
    f64 rttvar_s;
    f64 min_rtt_s;
    f64 rto_s;
    f32 packet_loss_estimate;
    u64 rtt_samples;
} YNET_RTT_STATS;

typedef struct YNET_CONGESTION_CONFIG {
    u32 initial_rate_bps;          // 0 => default 128 KiB/s
    u32 min_rate_bps;              // 0 => default 16 KiB/s
    u32 max_rate_bps;              // 0 => default 4 MiB/s
    b8 disable_congestion_control;
} YNET_CONGESTION_CONFIG;

typedef struct YNET_CHANNEL_CONFIG {
    u8 channel_count;
    YNET_CHANNEL_MODE modes[YNET_MAX_CHANNELS];
    u16 reliable_window_size;          // Power of two in [16, 256]; 0 => 64
    u32 max_message_size;              // 0 => 65536
    u32 max_reassembly_bytes_per_peer; // 0 => 65536
    u16 max_reassembly_slots_per_peer; // 0 => 8
    u8 max_fragments_per_message;      // 0 => 64
    f64 fragment_timeout_s;            // 0 => 2.0s
    f64 min_rto_s;                     // 0 => 0.050s
    f64 max_rto_s;                     // 0 => 2.000s
    f64 initial_rto_s;                 // 0 => 0.250s
    YNET_CONGESTION_CONFIG congestion;
} YNET_CHANNEL_CONFIG;

typedef struct YNET_CHANNEL_STATS {
    u64 retransmissions;
    u64 fragments_dropped_cap;
    u64 fragments_timed_out;
    u64 messages_dropped_stale;
    u64 packets_acked;
    u64 packets_lost;
    u64 rate_reductions;
} YNET_CHANNEL_STATS;

/** @brief Delivery callback for a single (unfragmented) message. Returns false if receiver queue is full. */
typedef b8 (*YNET_DELIVER_FN)(void* user_data, u8 channel_id, const u8* data, u32 size);

/** @brief Zero-copy scatter-gather delivery callback for a reassembled fragmented message. Returns false if full. */
typedef b8 (*YNET_DELIVER_FRAGS_FN)(
    void* user_data,
    u8 channel_id,
    const u8* const* frag_ptrs,
    const u16* frag_sizes,
    u32 frag_count,
    u32 total_size);

typedef struct YNET_PEER_CHANNELS YNET_PEER_CHANNELS;

/** @brief Allocates per-peer channel state ONCE during endpoint initialization (never during ticks). */
YAPI YNET_PEER_CHANNELS* ynet_channels_create(
    const YNET_CHANNEL_CONFIG* config,
    u32 max_plaintext_size,
    u32 wire_overhead_size,
    POOL_ALLOCATOR* frame_pool,
    const ALLOCATOR* allocator);

/** @brief Frees all per-peer channel state and releases any held frame pool blocks. */
YAPI void ynet_channels_destroy(YNET_PEER_CHANNELS* ch);

/** @brief Resets all channel state, releasing any held pool blocks without heap allocation. */
YAPI void ynet_channels_reset(YNET_PEER_CHANNELS* ch, u32 max_plaintext_size, f64 now_s);

/** @brief Maximum payload size that fits in a single unfragmented frame. */
YAPI u32 ynet_channels_max_single_payload(const YNET_PEER_CHANNELS* ch);

/** @brief Maximum payload size carried by each fragment frame. */
YAPI u32 ynet_channels_max_frag_payload(const YNET_PEER_CHANNELS* ch);

/** @brief Queues a message on channel_id, fragmenting automatically if larger than one MTU frame. */
YAPI YNET_CH_RESULT ynet_channels_send(YNET_PEER_CHANNELS* ch, u8 channel_id, const void* data, u32 size, f64 now_s);

/** @brief Advances timers, loss detection, token bucket refill, fragment expiry, and pending delivery drain. */
YAPI void ynet_channels_tick(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data);

/** @brief Processes a decrypted DATA packet payload (ACK header + 0..N frames). */
YAPI b8 ynet_channels_process_packet(
    YNET_PEER_CHANNELS* ch,
    u8 pkt_flags,
    const u8* payload,
    u32 payload_size,
    f64 now_s,
    YNET_DELIVER_FN on_deliver,
    YNET_DELIVER_FRAGS_FN on_deliver_frags,
    void* user_data);

/** @brief Builds the next DATA packet plaintext if frames, ACKs, or keepalive are ready to send. */
YAPI b8 ynet_channels_build_packet(
    YNET_PEER_CHANNELS* ch,
    f64 now_s,
    b8 force_keepalive,
    u8* out_flags,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size);

/** @brief Queries current RTT/jitter/RTO estimates. */
YAPI void ynet_channels_rtt_stats(const YNET_PEER_CHANNELS* ch, YNET_RTT_STATS* out_stats);

/** @brief Queries cumulative channel counters. */
YAPI void ynet_channels_stats(const YNET_PEER_CHANNELS* ch, YNET_CHANNEL_STATS* out_stats);

/** @brief Queries current AIMD congestion-paced send rate in bytes/sec. */
YAPI f64 ynet_channels_send_rate_bps(const YNET_PEER_CHANNELS* ch);

/** @brief Returns current bytes held in per-peer fragment reassembly buffers. */
YAPI u32 ynet_channels_reassembly_bytes_used(const YNET_PEER_CHANNELS* ch);

/** @brief Returns number of unacknowledged reliable frames currently buffered for sending/retransmit. */
YAPI u32 ynet_channels_pending_reliable_count(const YNET_PEER_CHANNELS* ch);
