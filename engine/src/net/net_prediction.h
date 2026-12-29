#pragma once

#include "defines.h"
#include "input/input_action.h"
#include "math/math_types.h"
#include "memory/allocator.h"
#include "net/net_replication.h"
#include "net/ybitstream.h"
#include "net/ynet.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

// Wire message tag namespace for Step 6 prediction (distinct from 0x10..0x14 and 0x20).
#define NET_PRED_MSG_INPUT_BUNDLE 0x30U
#define NET_PRED_MSG_AUTH_STATE 0x31U

#define NET_PRED_MAX_REDUNDANT_INPUTS 16U
#define NET_PRED_MAX_STATE_BYTES 4096U
#define NET_INTERP_MAX_CUSTOM_FLOATS 4U

/** @brief Deterministic caller-provided simulation step executed for prediction and replay. */
typedef void (*PFN_NET_PRED_SIM_STEP)(
    void* io_state,
    const INPUT_ACTION_SNAPSHOT* input,
    f32 fixed_dt_s,
    void* user_data);

/** @brief Optional caller-provided state error metric for non-spatial fields. */
typedef f32 (*PFN_NET_PRED_STATE_ERROR)(
    const void* predicted_state,
    const void* auth_state,
    void* user_data);

typedef struct NET_PRED_CLIENT_CONFIG {
    u32 state_size;                  // Required; 1..NET_PRED_MAX_STATE_BYTES
    PFN_NET_PRED_SIM_STEP sim_step;  // Required
    PFN_NET_PRED_STATE_ERROR state_error;
    void* user_data;

    b8 has_position;
    u32 position_offset;
    b8 has_rotation;
    u32 rotation_offset;

    f32 fixed_dt_s;                  // 0 => 1/60s
    f32 reconcile_pos_deadzone;      // 0 => 0.005f
    f32 reconcile_rot_deadzone_rad;  // 0 => 0.005f
    f32 teleport_snap_threshold;     // 0 => 5.0f
    f32 smooth_half_life_s;          // 0 => 0.08f

    u32 history_capacity;            // 0 => 128 (clamped [8, 1024])
    u32 redundant_input_count;       // 0 => 4 (clamped [1, 16])
    u32 action_count;                // 0 => INPUT_MAX_ACTIONS (clamped [1, INPUT_MAX_ACTIONS])

    YNET_ENDPOINT* endpoint;         // Optional; required for net_pred_client_send_inputs
    YNET_PEER_HANDLE server_peer;
    u8 input_channel;                // Default 0 (unreliable)
    ALLOCATOR allocator;             // Zero-init => engine heap with MEMORY_TAG_NET
} NET_PRED_CLIENT_CONFIG;

typedef struct NET_PRED_CLIENT_STATS {
    u64 inputs_predicted;
    u64 input_bundles_sent;
    u64 server_states_received;
    u64 stale_server_states_dropped;
    u64 reconciliations_clean;
    u64 reconciliations_replayed;
    u64 inputs_replayed;
    u64 hard_snaps;
    f32 last_reconcile_pos_error;
    f32 max_reconcile_pos_error;
} NET_PRED_CLIENT_STATS;

typedef struct NET_PRED_SERVER_CONFIG {
    YNET_ENDPOINT* endpoint;         // Optional; required for net_pred_server_send_auth_state
    u32 max_clients;                 // 0 => 16
    u32 input_buffer_capacity;       // 0 => 64 (clamped [8, 512])
    u32 max_redundant_inputs;        // 0 => 16 (clamped [1, 16])
    u32 action_count;                // 0 => INPUT_MAX_ACTIONS (clamped [1, INPUT_MAX_ACTIONS])
    u32 max_future_tick_jump;        // 0 => 64
    f32 max_action_value;            // 0 => 1000.0f
    f32 max_packets_per_sec;         // 0 => 180.0f
    u32 packet_burst;                // 0 => 32
    u8 state_channel;                // Default 1 (unreliable-sequenced)
    ALLOCATOR allocator;             // Zero-init => engine heap with MEMORY_TAG_NET
} NET_PRED_SERVER_CONFIG;

typedef struct NET_PRED_SERVER_STATS {
    u64 bundles_received;
    u64 inputs_accepted;
    u64 inputs_duplicate_skipped;
    u64 bundles_rejected_malformed;
    u64 bundles_rejected_rate_limit;
    u64 bundles_rejected_out_of_window;
    u64 auth_states_sent;
} NET_PRED_SERVER_STATS;

typedef struct NET_INTERP_SAMPLE {
    f64 timestamp_s;
    Vector3 position;
    Quaternion rotation;
    Vector3 velocity;
    f32 custom[NET_INTERP_MAX_CUSTOM_FLOATS];
    u8 custom_count;
    b8 has_velocity;
} NET_INTERP_SAMPLE;

typedef struct NET_INTERP_POSE {
    Vector3 position;
    Quaternion rotation;
    Vector3 velocity;
    f32 custom[NET_INTERP_MAX_CUSTOM_FLOATS];
    u8 custom_count;
    b8 extrapolated;
    f64 extrapolation_s;
} NET_INTERP_POSE;

typedef struct NET_INTERP_CONFIG {
    u32 max_entities;                // 0 => 256
    u32 samples_per_entity;          // 0 => 16 (clamped [2, 64])
    f64 snapshot_interval_s;         // 0 => 0.050s
    f64 interp_delay_s;              // 0 => 2 * snapshot_interval_s
    b8 adaptive_delay;               // true => jitter-aware delay in [min, max]
    f64 min_interp_delay_s;          // 0 => 1.5 * snapshot_interval_s
    f64 max_interp_delay_s;          // 0 => 0.300s
    f64 max_extrapolation_s;         // 0 => 0.150s
    f32 teleport_snap_distance;      // 0 => 10.0f
    ALLOCATOR allocator;             // Zero-init => engine heap with MEMORY_TAG_NET
} NET_INTERP_CONFIG;

typedef struct NET_INTERP_STATS {
    u64 samples_pushed;
    u64 stale_samples_dropped;
    u64 invalid_samples_dropped;
    u64 interpolations;
    u64 extrapolations;
    u64 teleport_snaps;
    u32 active_entities;
    f64 current_delay_s;
} NET_INTERP_STATS;

typedef struct NET_PRED_CLIENT NET_PRED_CLIENT;
typedef struct NET_PRED_SERVER NET_PRED_SERVER;
typedef struct NET_INTERP_CONTEXT NET_INTERP_CONTEXT;

/** @brief Returns false when compiled with YNET_DISABLED / YPLATFORM_NONE. */
YAPI b8 net_pred_is_available(void);

// ---- Compact INPUT_ACTION_SNAPSHOT bitstream serialization ----

YAPI b8 net_pred_write_input_snapshot(YBITSTREAM* bs, const INPUT_ACTION_SNAPSHOT* snap, u32 action_count);
YAPI b8 net_pred_read_input_snapshot(YBITSTREAM* bs, u32 action_count, INPUT_ACTION_SNAPSHOT* out_snap);

// ---- Client-side prediction & reconciliation ----

YAPI NET_PRED_CLIENT* net_pred_client_create(const NET_PRED_CLIENT_CONFIG* config, const void* initial_state);
YAPI void net_pred_client_destroy(NET_PRED_CLIENT* client);
YAPI void net_pred_client_set_server_peer(NET_PRED_CLIENT* client, YNET_PEER_HANDLE server_peer);
YAPI void net_pred_client_reset(NET_PRED_CLIENT* client, const void* state, u64 tick);

/** @brief Advances prediction by one fixed tick and stores (tick, input, predicted_state). Returns new tick (0 on error). */
YAPI u64 net_pred_client_step(NET_PRED_CLIENT* client, const INPUT_ACTION_SNAPSHOT* input);

/** @brief Encodes up to redundant_input_count most recent consecutive inputs into a wire bundle (tag 0x30). */
YAPI b8 net_pred_client_encode_input_bundle(
    const NET_PRED_CLIENT* client,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size);

/** @brief Encodes and sends the redundant input bundle over endpoint to server_peer. */
YAPI b8 net_pred_client_send_inputs(NET_PRED_CLIENT* client, f64 now_s);

/** @brief Reconciles predicted state against an authoritative server state at last_processed_input_tick. */
YAPI b8 net_pred_client_on_server_state(
    NET_PRED_CLIENT* client,
    u64 last_processed_input_tick,
    const void* auth_state,
    u32 auth_state_size);

/** @brief Handles incoming NET_PRED_MSG_AUTH_STATE (0x31) messages. Returns false for unrelated tags. */
YAPI b8 net_pred_client_handle_message(
    NET_PRED_CLIENT* client,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s);

/** @brief Exponentially blends visual correction offset toward zero over dt_s. */
YAPI void net_pred_client_update_smoothing(NET_PRED_CLIENT* client, f32 dt_s);

YAPI const void* net_pred_client_logical_state(const NET_PRED_CLIENT* client);
YAPI void net_pred_client_visual_pose(const NET_PRED_CLIENT* client, Vector3* out_pos, Quaternion* out_rot);
YAPI void net_pred_client_visual_offset(const NET_PRED_CLIENT* client, Vector3* out_pos_offset, Quaternion* out_rot_offset);
YAPI u64 net_pred_client_current_tick(const NET_PRED_CLIENT* client);
YAPI u64 net_pred_client_last_acked_tick(const NET_PRED_CLIENT* client);
YAPI void net_pred_client_stats(const NET_PRED_CLIENT* client, NET_PRED_CLIENT_STATS* out_stats);

// ---- Server-side input validation, buffering & authoritative state sending ----

YAPI NET_PRED_SERVER* net_pred_server_create(const NET_PRED_SERVER_CONFIG* config);
YAPI void net_pred_server_destroy(NET_PRED_SERVER* srv);
YAPI b8 net_pred_server_on_peer_connected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, f64 now_s);
YAPI void net_pred_server_on_peer_disconnected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer);

/** @brief Validates, rate-limits, decodes, and buffers NET_PRED_MSG_INPUT_BUNDLE (0x30). Returns false for unrelated tags. */
YAPI b8 net_pred_server_handle_message(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s);

/** @brief Pops the lowest unprocessed input tick for peer in strict monotonic order. */
YAPI b8 net_pred_server_pop_input(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, INPUT_ACTION_SNAPSHOT* out_input);

YAPI u64 net_pred_server_last_processed_tick(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer);
YAPI u32 net_pred_server_buffered_count(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer);

/** @brief Sends an authoritative state packet (tag 0x31) to peer. */
YAPI b8 net_pred_server_send_auth_state(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u64 last_processed_input_tick,
    f64 server_time_s,
    const void* state,
    u32 state_size,
    f64 now_s);

YAPI void net_pred_server_stats(const NET_PRED_SERVER* srv, NET_PRED_SERVER_STATS* out_stats);

// ---- Remote entity snapshot interpolation ----

YAPI NET_INTERP_CONTEXT* net_interp_create(const NET_INTERP_CONFIG* config);
YAPI void net_interp_destroy(NET_INTERP_CONTEXT* ctx);

/** @brief Pushes a timestamped remote entity snapshot into its fixed-capacity ring buffer. */
YAPI b8 net_interp_push_sample(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTERP_SAMPLE* sample,
    f64 local_recv_time_s);

/** @brief Updates adaptive interpolation delay from observed network RTT variance (rttvar_s). */
YAPI void net_interp_update_network_jitter(NET_INTERP_CONTEXT* ctx, f64 rttvar_s);

/** @brief Removes an entity's interpolation history immediately (e.g. on DESPAWN). */
YAPI void net_interp_remove(NET_INTERP_CONTEXT* ctx, NET_ID net_id);

/** @brief Evaluates smoothly interpolated (or bounded extrapolated) pose at render_time_s - delay. */
YAPI b8 net_interp_sample_at(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    f64 render_time_s,
    NET_INTERP_POSE* out_pose);

YAPI f64 net_interp_current_delay(const NET_INTERP_CONTEXT* ctx);
YAPI b8 net_interp_latest_timestamp(const NET_INTERP_CONTEXT* ctx, NET_ID net_id, f64* out_timestamp_s);
YAPI void net_interp_stats(const NET_INTERP_CONTEXT* ctx, NET_INTERP_STATS* out_stats);
