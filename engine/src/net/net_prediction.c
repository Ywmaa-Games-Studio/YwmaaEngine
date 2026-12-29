#include "net/net_prediction.h"

#ifdef YNET_DISABLED

b8 net_pred_is_available(void) {
    return false;
}

b8 net_pred_write_input_snapshot(YBITSTREAM* bs, const INPUT_ACTION_SNAPSHOT* snap, u32 action_count) {
    (void)bs;
    (void)snap;
    (void)action_count;
    return false;
}

b8 net_pred_read_input_snapshot(YBITSTREAM* bs, u32 action_count, INPUT_ACTION_SNAPSHOT* out_snap) {
    (void)bs;
    (void)action_count;
    (void)out_snap;
    return false;
}

NET_PRED_CLIENT* net_pred_client_create(const NET_PRED_CLIENT_CONFIG* config, const void* initial_state) {
    (void)config;
    (void)initial_state;
    return 0;
}

void net_pred_client_destroy(NET_PRED_CLIENT* client) {
    (void)client;
}

void net_pred_client_set_server_peer(NET_PRED_CLIENT* client, YNET_PEER_HANDLE server_peer) {
    (void)client;
    (void)server_peer;
}

void net_pred_client_reset(NET_PRED_CLIENT* client, const void* state, u64 tick) {
    (void)client;
    (void)state;
    (void)tick;
}

u64 net_pred_client_step(NET_PRED_CLIENT* client, const INPUT_ACTION_SNAPSHOT* input) {
    (void)client;
    (void)input;
    return 0ULL;
}

b8 net_pred_client_encode_input_bundle(
    const NET_PRED_CLIENT* client,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size) {
    (void)client;
    (void)out_buf;
    (void)out_capacity;
    (void)out_size;
    return false;
}

b8 net_pred_client_send_inputs(NET_PRED_CLIENT* client, f64 now_s) {
    (void)client;
    (void)now_s;
    return false;
}

b8 net_pred_client_on_server_state(
    NET_PRED_CLIENT* client,
    u64 last_processed_input_tick,
    const void* auth_state,
    u32 auth_state_size) {
    (void)client;
    (void)last_processed_input_tick;
    (void)auth_state;
    (void)auth_state_size;
    return false;
}

b8 net_pred_client_handle_message(
    NET_PRED_CLIENT* client,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)client;
    (void)peer;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return false;
}

void net_pred_client_update_smoothing(NET_PRED_CLIENT* client, f32 dt_s) {
    (void)client;
    (void)dt_s;
}

const void* net_pred_client_logical_state(const NET_PRED_CLIENT* client) {
    (void)client;
    return 0;
}

void net_pred_client_visual_pose(const NET_PRED_CLIENT* client, Vector3* out_pos, Quaternion* out_rot) {
    (void)client;
    if (out_pos) *out_pos = (Vector3){0.0f, 0.0f, 0.0f};
    if (out_rot) *out_rot = (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
}

void net_pred_client_visual_offset(const NET_PRED_CLIENT* client, Vector3* out_pos_offset, Quaternion* out_rot_offset) {
    (void)client;
    if (out_pos_offset) *out_pos_offset = (Vector3){0.0f, 0.0f, 0.0f};
    if (out_rot_offset) *out_rot_offset = (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
}

u64 net_pred_client_current_tick(const NET_PRED_CLIENT* client) {
    (void)client;
    return 0ULL;
}

u64 net_pred_client_last_acked_tick(const NET_PRED_CLIENT* client) {
    (void)client;
    return 0ULL;
}

void net_pred_client_stats(const NET_PRED_CLIENT* client, NET_PRED_CLIENT_STATS* out_stats) {
    (void)client;
    if (out_stats) *out_stats = (NET_PRED_CLIENT_STATS){0};
}

NET_PRED_SERVER* net_pred_server_create(const NET_PRED_SERVER_CONFIG* config) {
    (void)config;
    return 0;
}

void net_pred_server_destroy(NET_PRED_SERVER* srv) {
    (void)srv;
}

b8 net_pred_server_on_peer_connected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, f64 now_s) {
    (void)srv;
    (void)peer;
    (void)now_s;
    return false;
}

void net_pred_server_on_peer_disconnected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    (void)srv;
    (void)peer;
}

b8 net_pred_server_handle_message(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)srv;
    (void)peer;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return false;
}

b8 net_pred_server_pop_input(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, INPUT_ACTION_SNAPSHOT* out_input) {
    (void)srv;
    (void)peer;
    (void)out_input;
    return false;
}

u64 net_pred_server_last_processed_tick(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    (void)srv;
    (void)peer;
    return 0ULL;
}

u32 net_pred_server_buffered_count(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    (void)srv;
    (void)peer;
    return 0U;
}

b8 net_pred_server_send_auth_state(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u64 last_processed_input_tick,
    f64 server_time_s,
    const void* state,
    u32 state_size,
    f64 now_s) {
    (void)srv;
    (void)peer;
    (void)last_processed_input_tick;
    (void)server_time_s;
    (void)state;
    (void)state_size;
    (void)now_s;
    return false;
}

void net_pred_server_stats(const NET_PRED_SERVER* srv, NET_PRED_SERVER_STATS* out_stats) {
    (void)srv;
    if (out_stats) *out_stats = (NET_PRED_SERVER_STATS){0};
}

NET_INTERP_CONTEXT* net_interp_create(const NET_INTERP_CONFIG* config) {
    (void)config;
    return 0;
}

void net_interp_destroy(NET_INTERP_CONTEXT* ctx) {
    (void)ctx;
}

b8 net_interp_push_sample(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTERP_SAMPLE* sample,
    f64 local_recv_time_s) {
    (void)ctx;
    (void)net_id;
    (void)sample;
    (void)local_recv_time_s;
    return false;
}

void net_interp_update_network_jitter(NET_INTERP_CONTEXT* ctx, f64 rttvar_s) {
    (void)ctx;
    (void)rttvar_s;
}

void net_interp_remove(NET_INTERP_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
}

b8 net_interp_sample_at(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    f64 render_time_s,
    NET_INTERP_POSE* out_pose) {
    (void)ctx;
    (void)net_id;
    (void)render_time_s;
    (void)out_pose;
    return false;
}

f64 net_interp_current_delay(const NET_INTERP_CONTEXT* ctx) {
    (void)ctx;
    return 0.0;
}

b8 net_interp_latest_timestamp(const NET_INTERP_CONTEXT* ctx, NET_ID net_id, f64* out_timestamp_s) {
    (void)ctx;
    (void)net_id;
    (void)out_timestamp_s;
    return false;
}

void net_interp_stats(const NET_INTERP_CONTEXT* ctx, NET_INTERP_STATS* out_stats) {
    (void)ctx;
    if (out_stats) *out_stats = (NET_INTERP_STATS){0};
}

#else  // !YNET_DISABLED

#include "core/ymemory.h"
#include "math/ymath.h"

#include <math.h>
#include <string.h>

#define NP_DEFAULT_FIXED_DT (1.0f / 60.0f)
#define NP_DEFAULT_POS_DEADZONE 0.005f
#define NP_DEFAULT_ROT_DEADZONE 0.005f
#define NP_DEFAULT_TELEPORT_SNAP 5.0f
#define NP_DEFAULT_HALF_LIFE 0.08f
#define NP_DEFAULT_HISTORY_CAP 128U
#define NP_DEFAULT_REDUNDANT_INPUTS 4U
#define NP_DEFAULT_MAX_CLIENTS 16U
#define NP_DEFAULT_INPUT_BUF_CAP 64U
#define NP_DEFAULT_MAX_FUTURE_JUMP 64U
#define NP_DEFAULT_MAX_ACTION_VAL 1000.0f
#define NP_DEFAULT_MAX_PKTS_PER_SEC 180.0f
#define NP_DEFAULT_PKT_BURST 32U
#define NP_DEFAULT_TX_BUF_SIZE 1280U
#define NP_LN2 0.69314718056f
#define NP_AUTH_HEADER_BYTES 19U  // u8 tag + u64 tick + f64 server_time + u16 state_size

static void* np_alloc(const ALLOCATOR* alloc, u64 size, u32 align) {
    if (size == 0) return 0;
    return allocator_allocate(alloc, size, align ? align : 8U, MEMORY_TAG_NET);
}

static void np_free(const ALLOCATOR* alloc, void* ptr, u64 old_size) {
    if (ptr) allocator_free(alloc, ptr, old_size);
}

static inline u64 np_action_mask(u32 action_count) {
    return action_count >= 64U ? ~0ULL : ((1ULL << action_count) - 1ULL);
}

static inline b8 np_vec3_finite(Vector3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static inline b8 np_quat_finite(Quaternion q) {
    return isfinite(q.x) && isfinite(q.y) && isfinite(q.z) && isfinite(q.w);
}

static inline Quaternion np_quat_identity(void) {
    return (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
}

static Quaternion np_quat_safe_norm(Quaternion q) {
    if (!np_quat_finite(q)) return np_quat_identity();
    f32 len_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len_sq < 1e-12f) return np_quat_identity();
    f32 inv = 1.0f / sqrtf(len_sq);
    return (Quaternion){q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

static f32 np_quat_angle_rad(Quaternion a, Quaternion b) {
    Quaternion na = np_quat_safe_norm(a);
    Quaternion nb = np_quat_safe_norm(b);
    f32 d = fabsf(na.x * nb.x + na.y * nb.y + na.z * nb.z + na.w * nb.w);
    if (d > 1.0f) d = 1.0f;
    return 2.0f * acosf(d);
}

static inline void np_le16_write(u8* p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

static inline u16 np_le16_read(const u8* p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static inline void np_le64_write(u8* p, u64 v) {
    for (u32 i = 0; i < 8U; ++i) {
        p[i] = (u8)((v >> (i * 8U)) & 0xFFULL);
    }
}

static inline u64 np_le64_read(const u8* p) {
    u64 v = 0ULL;
    for (u32 i = 0; i < 8U; ++i) {
        v |= ((u64)p[i]) << (i * 8U);
    }
    return v;
}

static inline void np_f64_write(u8* p, f64 d) {
    u64 bits = 0ULL;
    memcpy(&bits, &d, sizeof(bits));
    np_le64_write(p, bits);
}

static inline f64 np_f64_read(const u8* p) {
    u64 bits = np_le64_read(p);
    f64 d = 0.0;
    memcpy(&d, &bits, sizeof(d));
    return d;
}

static inline u32 np_next_pow2(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

static inline u32 np_net_id_hash(NET_ID id) {
    u64 key = net_id_to_u64(id);
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdULL;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ULL;
    key ^= key >> 33;
    return (u32)key;
}

// ---------------------------------------------------------------------------
// Compact INPUT_ACTION_SNAPSHOT bitstream codec
// ---------------------------------------------------------------------------

b8 net_pred_is_available(void) {
    return true;
}

b8 net_pred_write_input_snapshot(YBITSTREAM* bs, const INPUT_ACTION_SNAPSHOT* snap, u32 action_count) {
    if (!bs || !snap || action_count == 0U || action_count > INPUT_MAX_ACTIONS) return false;
    u64 mask = np_action_mask(action_count);

    u64 non_zero = 0ULL;
    for (u32 i = 0; i < action_count; ++i) {
        if (!isfinite(snap->values[i].x) || !isfinite(snap->values[i].y)) return false;
        if (snap->values[i].x != 0.0f || snap->values[i].y != 0.0f) {
            non_zero |= (1ULL << i);
        }
    }

    if (!ybitstream_write_bits(bs, snap->down & mask, action_count) ||
        !ybitstream_write_bits(bs, snap->previous_down & mask, action_count) ||
        !ybitstream_write_bits(bs, snap->pressed & mask, action_count) ||
        !ybitstream_write_bits(bs, snap->released & mask, action_count) ||
        !ybitstream_write_bits(bs, non_zero, action_count)) {
        return false;
    }

    for (u32 i = 0; i < action_count; ++i) {
        if ((non_zero & (1ULL << i)) == 0ULL) continue;
        b8 has_y = (snap->values[i].y != 0.0f);
        if (!ybitstream_write_f32(bs, snap->values[i].x) ||
            !ybitstream_write_bool(bs, has_y)) {
            return false;
        }
        if (has_y && !ybitstream_write_f32(bs, snap->values[i].y)) {
            return false;
        }
    }
    return !ybitstream_has_error(bs);
}

b8 net_pred_read_input_snapshot(YBITSTREAM* bs, u32 action_count, INPUT_ACTION_SNAPSHOT* out_snap) {
    if (!bs || !out_snap || action_count == 0U || action_count > INPUT_MAX_ACTIONS) return false;
    memset(out_snap, 0, sizeof(*out_snap));

    u64 non_zero = 0ULL;
    if (!ybitstream_read_bits(bs, action_count, &out_snap->down) ||
        !ybitstream_read_bits(bs, action_count, &out_snap->previous_down) ||
        !ybitstream_read_bits(bs, action_count, &out_snap->pressed) ||
        !ybitstream_read_bits(bs, action_count, &out_snap->released) ||
        !ybitstream_read_bits(bs, action_count, &non_zero)) {
        return false;
    }

    for (u32 i = 0; i < action_count; ++i) {
        if ((non_zero & (1ULL << i)) == 0ULL) continue;
        f32 vx = 0.0f, vy = 0.0f;
        b8 has_y = false;
        if (!ybitstream_read_f32(bs, &vx) || !ybitstream_read_bool(bs, &has_y)) {
            return false;
        }
        if (has_y && !ybitstream_read_f32(bs, &vy)) {
            return false;
        }
        if (!isfinite(vx) || !isfinite(vy)) {
            bs->error = true;
            return false;
        }
        out_snap->values[i].x = vx;
        out_snap->values[i].y = vy;
    }
    return !ybitstream_has_error(bs);
}

// ---------------------------------------------------------------------------
// Client-side prediction & reconciliation
// ---------------------------------------------------------------------------

typedef struct NP_CLIENT_SLOT {
    u64 tick;
    INPUT_ACTION_SNAPSHOT input;
    b8 valid;
} NP_CLIENT_SLOT;

struct NET_PRED_CLIENT {
    ALLOCATOR allocator;
    u32 state_size;
    PFN_NET_PRED_SIM_STEP sim_step;
    PFN_NET_PRED_STATE_ERROR state_error;
    void* user_data;

    b8 has_position;
    u32 position_offset;
    b8 has_rotation;
    u32 rotation_offset;

    f32 fixed_dt_s;
    f32 reconcile_pos_deadzone;
    f32 reconcile_rot_deadzone_rad;
    f32 teleport_snap_threshold;
    f32 smooth_half_life_s;

    u32 history_capacity;
    u32 redundant_input_count;
    u32 action_count;

    YNET_ENDPOINT* endpoint;
    YNET_PEER_HANDLE server_peer;
    u8 input_channel;

    u64 current_tick;
    u64 last_acked_tick;
    b8 has_acked;

    u8* logical_state;
    u8* states_buf;          // [history_capacity * state_size]
    NP_CLIENT_SLOT* slots;   // [history_capacity]
    u8* tx_buf;              // [NP_DEFAULT_TX_BUF_SIZE]

    Vector3 visual_pos_offset;
    Quaternion visual_rot_offset;

    NET_PRED_CLIENT_STATS stats;
};

static Vector3 npc_read_pos(const NET_PRED_CLIENT* c, const void* state) {
    Vector3 v = {0};
    if (c->has_position) {
        memcpy(&v, (const u8*)state + c->position_offset, sizeof(v));
    }
    return v;
}

static Quaternion npc_read_rot(const NET_PRED_CLIENT* c, const void* state) {
    Quaternion q = np_quat_identity();
    if (c->has_rotation) {
        memcpy(&q, (const u8*)state + c->rotation_offset, sizeof(q));
        q = np_quat_safe_norm(q);
    }
    return q;
}

NET_PRED_CLIENT* net_pred_client_create(const NET_PRED_CLIENT_CONFIG* config, const void* initial_state) {
    if (!config || !config->sim_step || config->state_size == 0U || config->state_size > NET_PRED_MAX_STATE_BYTES) {
        return 0;
    }
    if (config->has_position && (u64)config->position_offset + sizeof(Vector3) > config->state_size) return 0;
    if (config->has_rotation && (u64)config->rotation_offset + sizeof(Quaternion) > config->state_size) return 0;

    ALLOCATOR alloc = config->allocator;
    if (!alloc.vtable && alloc.default_tag == 0) {
        alloc = allocator_heap(MEMORY_TAG_NET);
    }

    u32 hist = config->history_capacity ? config->history_capacity : NP_DEFAULT_HISTORY_CAP;
    if (hist < 8U) hist = 8U;
    if (hist > 1024U) hist = 1024U;

    u32 red = config->redundant_input_count ? config->redundant_input_count : NP_DEFAULT_REDUNDANT_INPUTS;
    if (red < 1U) red = 1U;
    if (red > NET_PRED_MAX_REDUNDANT_INPUTS) red = NET_PRED_MAX_REDUNDANT_INPUTS;

    u32 actions = config->action_count ? config->action_count : INPUT_MAX_ACTIONS;
    if (actions < 1U) actions = 1U;
    if (actions > INPUT_MAX_ACTIONS) actions = INPUT_MAX_ACTIONS;

    NET_PRED_CLIENT* c = (NET_PRED_CLIENT*)np_alloc(&alloc, sizeof(NET_PRED_CLIENT), 16U);
    if (!c) return 0;

    c->allocator = alloc;
    c->state_size = config->state_size;
    c->sim_step = config->sim_step;
    c->state_error = config->state_error;
    c->user_data = config->user_data;
    c->has_position = config->has_position;
    c->position_offset = config->position_offset;
    c->has_rotation = config->has_rotation;
    c->rotation_offset = config->rotation_offset;
    c->fixed_dt_s = (config->fixed_dt_s > 0.0f && isfinite(config->fixed_dt_s)) ? config->fixed_dt_s : NP_DEFAULT_FIXED_DT;
    c->reconcile_pos_deadzone = (config->reconcile_pos_deadzone > 0.0f && isfinite(config->reconcile_pos_deadzone))
                                    ? config->reconcile_pos_deadzone
                                    : NP_DEFAULT_POS_DEADZONE;
    c->reconcile_rot_deadzone_rad = (config->reconcile_rot_deadzone_rad > 0.0f && isfinite(config->reconcile_rot_deadzone_rad))
                                        ? config->reconcile_rot_deadzone_rad
                                        : NP_DEFAULT_ROT_DEADZONE;
    c->teleport_snap_threshold = (config->teleport_snap_threshold > 0.0f && isfinite(config->teleport_snap_threshold))
                                     ? config->teleport_snap_threshold
                                     : NP_DEFAULT_TELEPORT_SNAP;
    c->smooth_half_life_s = (config->smooth_half_life_s >= 0.0f && isfinite(config->smooth_half_life_s))
                                ? config->smooth_half_life_s
                                : NP_DEFAULT_HALF_LIFE;
    c->history_capacity = hist;
    c->redundant_input_count = red;
    c->action_count = actions;
    c->endpoint = config->endpoint;
    c->server_peer = config->server_peer;
    c->input_channel = config->input_channel;
    c->visual_rot_offset = np_quat_identity();

    c->logical_state = (u8*)np_alloc(&alloc, c->state_size, 16U);
    c->states_buf = (u8*)np_alloc(&alloc, (u64)hist * c->state_size, 16U);
    c->slots = (NP_CLIENT_SLOT*)np_alloc(&alloc, sizeof(NP_CLIENT_SLOT) * hist, 8U);
    c->tx_buf = (u8*)np_alloc(&alloc, NP_DEFAULT_TX_BUF_SIZE, 16U);

    if (!c->logical_state || !c->states_buf || !c->slots || !c->tx_buf) {
        net_pred_client_destroy(c);
        return 0;
    }

    if (initial_state) {
        memcpy(c->logical_state, initial_state, c->state_size);
    }
    return c;
}

void net_pred_client_destroy(NET_PRED_CLIENT* client) {
    if (!client) return;
    ALLOCATOR alloc = client->allocator;
    u32 hist = client->history_capacity;
    u32 ssz = client->state_size;
    np_free(&alloc, client->tx_buf, NP_DEFAULT_TX_BUF_SIZE);
    np_free(&alloc, client->slots, sizeof(NP_CLIENT_SLOT) * hist);
    np_free(&alloc, client->states_buf, (u64)hist * ssz);
    np_free(&alloc, client->logical_state, ssz);
    np_free(&alloc, client, sizeof(NET_PRED_CLIENT));
}

void net_pred_client_set_server_peer(NET_PRED_CLIENT* client, YNET_PEER_HANDLE server_peer) {
    if (!client) return;
    client->server_peer = server_peer;
}

void net_pred_client_reset(NET_PRED_CLIENT* client, const void* state, u64 tick) {
    if (!client) return;
    memset(client->slots, 0, sizeof(NP_CLIENT_SLOT) * client->history_capacity);
    if (state) {
        memcpy(client->logical_state, state, client->state_size);
    } else {
        memset(client->logical_state, 0, client->state_size);
    }
    client->current_tick = tick;
    client->last_acked_tick = tick;
    client->has_acked = (tick > 0ULL);
    client->visual_pos_offset = (Vector3){0.0f, 0.0f, 0.0f};
    client->visual_rot_offset = np_quat_identity();
}

u64 net_pred_client_step(NET_PRED_CLIENT* client, const INPUT_ACTION_SNAPSHOT* input) {
    if (!client || !input) return 0ULL;
    u64 next_tick = client->current_tick + 1ULL;
    if (next_tick == 0ULL) return 0ULL;

    INPUT_ACTION_SNAPSHOT in = *input;
    in.tick = next_tick;
    client->sim_step(client->logical_state, &in, client->fixed_dt_s, client->user_data);

    u32 idx = (u32)(next_tick % client->history_capacity);
    client->slots[idx].tick = next_tick;
    client->slots[idx].input = in;
    client->slots[idx].valid = true;
    memcpy(client->states_buf + (u64)idx * client->state_size, client->logical_state, client->state_size);

    client->current_tick = next_tick;
    client->stats.inputs_predicted++;
    return next_tick;
}

b8 net_pred_client_encode_input_bundle(
    const NET_PRED_CLIENT* client,
    u8* out_buf,
    u32 out_capacity,
    u32* out_size) {
    if (!client || !out_buf || out_capacity < 16U || client->current_tick == 0ULL) return false;

    // Gather up to redundant_input_count most recent consecutive valid ticks.
    u32 count = 0U;
    u64 first_tick = client->current_tick;
    for (u32 back = 0U; back < client->redundant_input_count; ++back) {
        if (back >= client->current_tick) break;
        u64 t = client->current_tick - back;
        u32 idx = (u32)(t % client->history_capacity);
        if (!client->slots[idx].valid || client->slots[idx].tick != t) break;
        first_tick = t;
        count++;
    }
    if (count == 0U) return false;

    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, out_buf, out_capacity)) return false;
    if (!ybitstream_write_u8(&bs, NET_PRED_MSG_INPUT_BUNDLE) ||
        !ybitstream_write_u8(&bs, (u8)client->action_count) ||
        !ybitstream_write_u8(&bs, (u8)count) ||
        !ybitstream_write_u64(&bs, first_tick)) {
        return false;
    }

    for (u32 i = 0U; i < count; ++i) {
        u64 t = first_tick + i;
        u32 idx = (u32)(t % client->history_capacity);
        if (!net_pred_write_input_snapshot(&bs, &client->slots[idx].input, client->action_count)) {
            return false;
        }
    }
    if (ybitstream_has_error(&bs)) return false;
    if (out_size) *out_size = ybitstream_bytes_used(&bs);
    return true;
}

b8 net_pred_client_send_inputs(NET_PRED_CLIENT* client, f64 now_s) {
    if (!client || !client->endpoint || !ynet_peer_handle_is_valid(client->server_peer)) return false;
    u32 size = 0U;
    if (!net_pred_client_encode_input_bundle(client, client->tx_buf, NP_DEFAULT_TX_BUF_SIZE, &size)) {
        return false;
    }
    if (ynet_send(client->endpoint, client->server_peer, client->input_channel, client->tx_buf, size, now_s) != YNET_OK) {
        return false;
    }
    client->stats.input_bundles_sent++;
    return true;
}

b8 net_pred_client_on_server_state(
    NET_PRED_CLIENT* client,
    u64 last_processed_input_tick,
    const void* auth_state,
    u32 auth_state_size) {
    if (!client || !auth_state || auth_state_size != client->state_size) return false;
    client->stats.server_states_received++;

    if (last_processed_input_tick > client->current_tick ||
        (client->has_acked && last_processed_input_tick <= client->last_acked_tick)) {
        client->stats.stale_server_states_dropped++;
        return false;
    }

    client->has_acked = true;
    client->last_acked_tick = last_processed_input_tick;

    u32 ack_idx = (u32)(last_processed_input_tick % client->history_capacity);
    b8 have_pred = (last_processed_input_tick > 0ULL) &&
                   client->slots[ack_idx].valid &&
                   (client->slots[ack_idx].tick == last_processed_input_tick);

    f32 pos_err = 0.0f;
    f32 rot_err = 0.0f;
    f32 custom_err = 0.0f;
    if (have_pred) {
        const void* pred = client->states_buf + (u64)ack_idx * client->state_size;
        if (client->has_position) {
            Vector3 p_pred = npc_read_pos(client, pred);
            Vector3 p_auth = npc_read_pos(client, auth_state);
            pos_err = Vector3_length(Vector3_sub(p_pred, p_auth));
        }
        if (client->has_rotation) {
            rot_err = np_quat_angle_rad(npc_read_rot(client, pred), npc_read_rot(client, auth_state));
        }
        if (client->state_error) {
            custom_err = client->state_error(pred, auth_state, client->user_data);
            if (!isfinite(custom_err)) custom_err = client->teleport_snap_threshold + 1.0f;
        }
    } else if (last_processed_input_tick == 0ULL) {
        if (client->has_position) {
            pos_err = Vector3_length(Vector3_sub(npc_read_pos(client, client->logical_state), npc_read_pos(client, auth_state)));
        }
    } else {
        // Predicted slot evicted from history ring — force resync.
        pos_err = client->reconcile_pos_deadzone + 1.0f;
    }

    client->stats.last_reconcile_pos_error = pos_err;
    if (pos_err > client->stats.max_reconcile_pos_error) {
        client->stats.max_reconcile_pos_error = pos_err;
    }

    b8 needs_replay = (pos_err > client->reconcile_pos_deadzone) ||
                      (rot_err > client->reconcile_rot_deadzone_rad) ||
                      (custom_err > client->reconcile_pos_deadzone);

    if (!needs_replay) {
        client->stats.reconciliations_clean++;
        return true;
    }

    // Preserve current visual pose across reconciliation snap so smoothing absorbs the error seamlessly.
    Vector3 old_vis_pos = {0};
    Quaternion old_vis_rot = np_quat_identity();
    net_pred_client_visual_pose(client, &old_vis_pos, &old_vis_rot);

    memcpy(client->logical_state, auth_state, client->state_size);
    if (last_processed_input_tick > 0ULL && client->slots[ack_idx].tick == last_processed_input_tick) {
        memcpy(client->states_buf + (u64)ack_idx * client->state_size, auth_state, client->state_size);
    }

    // Deterministically replay all unacknowledged inputs.
    for (u64 t = last_processed_input_tick + 1ULL; t <= client->current_tick; ++t) {
        u32 idx = (u32)(t % client->history_capacity);
        if (!client->slots[idx].valid || client->slots[idx].tick != t) continue;
        client->sim_step(client->logical_state, &client->slots[idx].input, client->fixed_dt_s, client->user_data);
        memcpy(client->states_buf + (u64)idx * client->state_size, client->logical_state, client->state_size);
        client->stats.inputs_replayed++;
    }

    // Compute new visual correction offset or hard-snap if exceeding teleport threshold.
    f32 snap_dist = 0.0f;
    Vector3 new_log_pos = npc_read_pos(client, client->logical_state);
    Vector3 pos_delta = {0.0f, 0.0f, 0.0f};
    if (client->has_position) {
        pos_delta = Vector3_sub(old_vis_pos, new_log_pos);
        snap_dist = Vector3_length(pos_delta);
    }

    if (snap_dist > client->teleport_snap_threshold || !np_vec3_finite(pos_delta)) {
        client->visual_pos_offset = (Vector3){0.0f, 0.0f, 0.0f};
        client->visual_rot_offset = np_quat_identity();
        client->stats.hard_snaps++;
    } else {
        if (client->has_position) {
            client->visual_pos_offset = pos_delta;
        }
        if (client->has_rotation) {
            Quaternion new_log_rot = npc_read_rot(client, client->logical_state);
            client->visual_rot_offset = np_quat_safe_norm(Quaternion_multiply(old_vis_rot, Quaternion_inverse(new_log_rot)));
        }
    }

    client->stats.reconciliations_replayed++;
    return true;
}

b8 net_pred_client_handle_message(
    NET_PRED_CLIENT* client,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)peer;
    (void)channel_id;
    (void)now_s;
    if (!client || !data || size == 0U || data[0] != NET_PRED_MSG_AUTH_STATE) return false;
    if (size < NP_AUTH_HEADER_BYTES) return true;

    u64 tick = np_le64_read(data + 1U);
    f64 server_time_s = np_f64_read(data + 9U);
    u16 state_size = np_le16_read(data + 17U);
    if (!isfinite(server_time_s) || state_size != client->state_size ||
        size != NP_AUTH_HEADER_BYTES + (u32)state_size) {
        return true;
    }

    net_pred_client_on_server_state(client, tick, data + NP_AUTH_HEADER_BYTES, state_size);
    return true;
}

void net_pred_client_update_smoothing(NET_PRED_CLIENT* client, f32 dt_s) {
    if (!client || dt_s <= 0.0f || !isfinite(dt_s)) return;
    f32 decay = (client->smooth_half_life_s > 0.0f)
                    ? expf(-NP_LN2 * dt_s / client->smooth_half_life_s)
                    : 0.0f;
    if (decay < 0.0f) decay = 0.0f;
    if (decay > 1.0f) decay = 1.0f;

    client->visual_pos_offset.x *= decay;
    client->visual_pos_offset.y *= decay;
    client->visual_pos_offset.z *= decay;
    if (Vector3_length(client->visual_pos_offset) < 1e-4f) {
        client->visual_pos_offset = (Vector3){0.0f, 0.0f, 0.0f};
    }

    client->visual_rot_offset = np_quat_safe_norm(
        Quaternion_slerp(np_quat_identity(), client->visual_rot_offset, decay));
    if (fabsf(Quaternion_dot(client->visual_rot_offset, np_quat_identity())) > 0.999999f) {
        client->visual_rot_offset = np_quat_identity();
    }
}

const void* net_pred_client_logical_state(const NET_PRED_CLIENT* client) {
    return client ? client->logical_state : 0;
}

void net_pred_client_visual_pose(const NET_PRED_CLIENT* client, Vector3* out_pos, Quaternion* out_rot) {
    if (!client) {
        if (out_pos) *out_pos = (Vector3){0.0f, 0.0f, 0.0f};
        if (out_rot) *out_rot = np_quat_identity();
        return;
    }
    if (out_pos) {
        Vector3 lp = npc_read_pos(client, client->logical_state);
        *out_pos = (Vector3){
            lp.x + client->visual_pos_offset.x,
            lp.y + client->visual_pos_offset.y,
            lp.z + client->visual_pos_offset.z,
        };
    }
    if (out_rot) {
        Quaternion lr = npc_read_rot(client, client->logical_state);
        *out_rot = np_quat_safe_norm(Quaternion_multiply(client->visual_rot_offset, lr));
    }
}

void net_pred_client_visual_offset(const NET_PRED_CLIENT* client, Vector3* out_pos_offset, Quaternion* out_rot_offset) {
    if (!client) {
        if (out_pos_offset) *out_pos_offset = (Vector3){0.0f, 0.0f, 0.0f};
        if (out_rot_offset) *out_rot_offset = np_quat_identity();
        return;
    }
    if (out_pos_offset) *out_pos_offset = client->visual_pos_offset;
    if (out_rot_offset) *out_rot_offset = client->visual_rot_offset;
}

u64 net_pred_client_current_tick(const NET_PRED_CLIENT* client) {
    return client ? client->current_tick : 0ULL;
}

u64 net_pred_client_last_acked_tick(const NET_PRED_CLIENT* client) {
    return client ? client->last_acked_tick : 0ULL;
}

void net_pred_client_stats(const NET_PRED_CLIENT* client, NET_PRED_CLIENT_STATS* out_stats) {
    if (!out_stats) return;
    if (!client) {
        *out_stats = (NET_PRED_CLIENT_STATS){0};
        return;
    }
    *out_stats = client->stats;
}

// ---------------------------------------------------------------------------
// Server-side input buffering, validation & auth state sending
// ---------------------------------------------------------------------------

typedef struct NP_SERVER_INPUT_SLOT {
    u64 tick;
    INPUT_ACTION_SNAPSHOT input;
    b8 valid;
} NP_SERVER_INPUT_SLOT;

typedef struct NP_SERVER_CLIENT {
    YNET_PEER_HANDLE peer;
    b8 connected;
    b8 has_last_processed;
    b8 bucket_init;
    u64 last_processed_tick;
    u64 highest_seen_tick;
    f64 tokens;
    f64 last_token_s;
} NP_SERVER_CLIENT;

struct NET_PRED_SERVER {
    ALLOCATOR allocator;
    YNET_ENDPOINT* endpoint;
    u32 max_clients;
    u32 input_buffer_capacity;
    u32 max_redundant_inputs;
    u32 action_count;
    u32 max_future_tick_jump;
    f32 max_action_value;
    f32 max_packets_per_sec;
    u32 packet_burst;
    u8 state_channel;

    NP_SERVER_CLIENT* clients;
    NP_SERVER_INPUT_SLOT* input_rings;  // [max_clients * input_buffer_capacity]
    INPUT_ACTION_SNAPSHOT* rx_scratch;  // [max_redundant_inputs]
    u8* tx_buf;                         // [NP_AUTH_HEADER_BYTES + NET_PRED_MAX_STATE_BYTES]

    NET_PRED_SERVER_STATS stats;
};

static i32 nps_find_client(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    if (!srv || !ynet_peer_handle_is_valid(peer)) return -1;
    for (u32 i = 0; i < srv->max_clients; ++i) {
        if (srv->clients[i].connected && ynet_peer_handle_equals(srv->clients[i].peer, peer)) {
            return (i32)i;
        }
    }
    return -1;
}

NET_PRED_SERVER* net_pred_server_create(const NET_PRED_SERVER_CONFIG* config) {
    ALLOCATOR alloc = (config && (config->allocator.vtable || config->allocator.default_tag))
                          ? config->allocator
                          : allocator_heap(MEMORY_TAG_NET);

    u32 max_clients = (config && config->max_clients) ? config->max_clients : NP_DEFAULT_MAX_CLIENTS;
    u32 buf_cap = (config && config->input_buffer_capacity) ? config->input_buffer_capacity : NP_DEFAULT_INPUT_BUF_CAP;
    if (buf_cap < 8U) buf_cap = 8U;
    if (buf_cap > 512U) buf_cap = 512U;

    u32 max_red = (config && config->max_redundant_inputs) ? config->max_redundant_inputs : NET_PRED_MAX_REDUNDANT_INPUTS;
    if (max_red < 1U) max_red = 1U;
    if (max_red > NET_PRED_MAX_REDUNDANT_INPUTS) max_red = NET_PRED_MAX_REDUNDANT_INPUTS;

    u32 actions = (config && config->action_count) ? config->action_count : INPUT_MAX_ACTIONS;
    if (actions < 1U) actions = 1U;
    if (actions > INPUT_MAX_ACTIONS) actions = INPUT_MAX_ACTIONS;

    NET_PRED_SERVER* srv = (NET_PRED_SERVER*)np_alloc(&alloc, sizeof(NET_PRED_SERVER), 16U);
    if (!srv) return 0;

    srv->allocator = alloc;
    srv->endpoint = config ? config->endpoint : 0;
    srv->max_clients = max_clients;
    srv->input_buffer_capacity = buf_cap;
    srv->max_redundant_inputs = max_red;
    srv->action_count = actions;
    srv->max_future_tick_jump = (config && config->max_future_tick_jump) ? config->max_future_tick_jump : NP_DEFAULT_MAX_FUTURE_JUMP;
    srv->max_action_value = (config && config->max_action_value > 0.0f && isfinite(config->max_action_value))
                                ? config->max_action_value
                                : NP_DEFAULT_MAX_ACTION_VAL;
    srv->max_packets_per_sec = (config && config->max_packets_per_sec > 0.0f && isfinite(config->max_packets_per_sec))
                                   ? config->max_packets_per_sec
                                   : NP_DEFAULT_MAX_PKTS_PER_SEC;
    srv->packet_burst = (config && config->packet_burst) ? config->packet_burst : NP_DEFAULT_PKT_BURST;
    srv->state_channel = config ? (config->state_channel ? config->state_channel : 1U) : 1U;

    srv->clients = (NP_SERVER_CLIENT*)np_alloc(&alloc, sizeof(NP_SERVER_CLIENT) * max_clients, 8U);
    srv->input_rings = (NP_SERVER_INPUT_SLOT*)np_alloc(&alloc, sizeof(NP_SERVER_INPUT_SLOT) * (u64)max_clients * buf_cap, 8U);
    srv->rx_scratch = (INPUT_ACTION_SNAPSHOT*)np_alloc(&alloc, sizeof(INPUT_ACTION_SNAPSHOT) * max_red, 8U);
    srv->tx_buf = (u8*)np_alloc(&alloc, NP_AUTH_HEADER_BYTES + NET_PRED_MAX_STATE_BYTES, 16U);

    if (!srv->clients || !srv->input_rings || !srv->rx_scratch || !srv->tx_buf) {
        net_pred_server_destroy(srv);
        return 0;
    }
    return srv;
}

void net_pred_server_destroy(NET_PRED_SERVER* srv) {
    if (!srv) return;
    ALLOCATOR alloc = srv->allocator;
    np_free(&alloc, srv->tx_buf, NP_AUTH_HEADER_BYTES + NET_PRED_MAX_STATE_BYTES);
    np_free(&alloc, srv->rx_scratch, sizeof(INPUT_ACTION_SNAPSHOT) * srv->max_redundant_inputs);
    np_free(&alloc, srv->input_rings, sizeof(NP_SERVER_INPUT_SLOT) * (u64)srv->max_clients * srv->input_buffer_capacity);
    np_free(&alloc, srv->clients, sizeof(NP_SERVER_CLIENT) * srv->max_clients);
    np_free(&alloc, srv, sizeof(NET_PRED_SERVER));
}

b8 net_pred_server_on_peer_connected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, f64 now_s) {
    if (!srv || !ynet_peer_handle_is_valid(peer)) return false;
    if (nps_find_client(srv, peer) >= 0) return true;
    for (u32 i = 0; i < srv->max_clients; ++i) {
        if (!srv->clients[i].connected) {
            NP_SERVER_CLIENT* c = &srv->clients[i];
            memset(c, 0, sizeof(*c));
            c->peer = peer;
            c->connected = true;
            c->tokens = (f64)srv->packet_burst;
            c->last_token_s = now_s;
            c->bucket_init = true;
            memset(&srv->input_rings[(u64)i * srv->input_buffer_capacity], 0,
                   sizeof(NP_SERVER_INPUT_SLOT) * srv->input_buffer_capacity);
            return true;
        }
    }
    return false;
}

void net_pred_server_on_peer_disconnected(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    i32 idx = nps_find_client(srv, peer);
    if (idx < 0) return;
    memset(&srv->clients[idx], 0, sizeof(NP_SERVER_CLIENT));
    memset(&srv->input_rings[(u64)idx * srv->input_buffer_capacity], 0,
           sizeof(NP_SERVER_INPUT_SLOT) * srv->input_buffer_capacity);
}

b8 net_pred_server_handle_message(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)channel_id;
    if (!srv || !data || size == 0U || data[0] != NET_PRED_MSG_INPUT_BUNDLE) return false;
    i32 cidx = nps_find_client(srv, peer);
    if (cidx < 0) return true;

    srv->stats.bundles_received++;
    NP_SERVER_CLIENT* c = &srv->clients[cidx];

    // Token-bucket rate limit per client.
    if (!c->bucket_init) {
        c->tokens = (f64)srv->packet_burst;
        c->last_token_s = now_s;
        c->bucket_init = true;
    } else {
        f64 dt = now_s - c->last_token_s;
        if (dt > 0.0) {
            c->tokens += dt * (f64)srv->max_packets_per_sec;
            if (c->tokens > (f64)srv->packet_burst) c->tokens = (f64)srv->packet_burst;
            c->last_token_s = now_s;
        }
    }
    if (c->tokens < 1.0) {
        srv->stats.bundles_rejected_rate_limit++;
        return true;
    }
    c->tokens -= 1.0;

    YBITSTREAM bs;
    if (!ybitstream_reader_init(&bs, data + 1U, size - 1U)) {
        srv->stats.bundles_rejected_malformed++;
        return true;
    }

    u8 action_count = 0U, frame_count = 0U;
    u64 first_tick = 0ULL;
    if (!ybitstream_read_u8(&bs, &action_count) ||
        !ybitstream_read_u8(&bs, &frame_count) ||
        !ybitstream_read_u64(&bs, &first_tick)) {
        srv->stats.bundles_rejected_malformed++;
        return true;
    }

    if (action_count == 0U || action_count > srv->action_count ||
        frame_count == 0U || frame_count > srv->max_redundant_inputs ||
        first_tick == 0ULL || ((~(u64)0ULL) - first_tick) < (u64)(frame_count - 1U)) {
        srv->stats.bundles_rejected_malformed++;
        return true;
    }

    // Atomic decode & bounds check before buffering any frame.
    for (u32 i = 0U; i < frame_count; ++i) {
        INPUT_ACTION_SNAPSHOT* s = &srv->rx_scratch[i];
        if (!net_pred_read_input_snapshot(&bs, action_count, s)) {
            srv->stats.bundles_rejected_malformed++;
            return true;
        }
        s->tick = first_tick + i;
        for (u32 a = 0U; a < action_count; ++a) {
            if (fabsf(s->values[a].x) > srv->max_action_value ||
                fabsf(s->values[a].y) > srv->max_action_value) {
                srv->stats.bundles_rejected_malformed++;
                return true;
            }
        }
    }
    if (ybitstream_has_error(&bs) || ybitstream_bits_remaining(&bs) >= 8U) {
        srv->stats.bundles_rejected_malformed++;
        return true;
    }

    u64 newest_tick = first_tick + (u64)(frame_count - 1U);
    u64 base_tick = c->has_last_processed ? c->last_processed_tick : 0ULL;
    if (newest_tick > base_tick + (u64)srv->max_future_tick_jump) {
        srv->stats.bundles_rejected_out_of_window++;
        return true;
    }

    NP_SERVER_INPUT_SLOT* ring = &srv->input_rings[(u64)cidx * srv->input_buffer_capacity];
    for (u32 i = 0U; i < frame_count; ++i) {
        const INPUT_ACTION_SNAPSHOT* in = &srv->rx_scratch[i];
        if (c->has_last_processed && in->tick <= c->last_processed_tick) {
            srv->stats.inputs_duplicate_skipped++;
            continue;
        }
        u32 slot_idx = (u32)(in->tick % srv->input_buffer_capacity);
        NP_SERVER_INPUT_SLOT* slot = &ring[slot_idx];
        if (slot->valid && slot->tick == in->tick) {
            srv->stats.inputs_duplicate_skipped++;
            continue;
        }
        if (slot->valid && slot->tick > in->tick) {
            continue;
        }
        slot->tick = in->tick;
        slot->input = *in;
        slot->valid = true;
        if (in->tick > c->highest_seen_tick) c->highest_seen_tick = in->tick;
        srv->stats.inputs_accepted++;
    }
    return true;
}

b8 net_pred_server_pop_input(NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer, INPUT_ACTION_SNAPSHOT* out_input) {
    if (!srv || !out_input) return false;
    i32 cidx = nps_find_client(srv, peer);
    if (cidx < 0) return false;

    NP_SERVER_CLIENT* c = &srv->clients[cidx];
    NP_SERVER_INPUT_SLOT* ring = &srv->input_rings[(u64)cidx * srv->input_buffer_capacity];

    u32 best_idx = 0U;
    u64 best_tick = 0ULL;
    b8 found = false;
    for (u32 i = 0U; i < srv->input_buffer_capacity; ++i) {
        if (!ring[i].valid) continue;
        if (c->has_last_processed && ring[i].tick <= c->last_processed_tick) {
            ring[i].valid = false;
            continue;
        }
        if (!found || ring[i].tick < best_tick) {
            found = true;
            best_tick = ring[i].tick;
            best_idx = i;
        }
    }
    if (!found) return false;

    *out_input = ring[best_idx].input;
    ring[best_idx].valid = false;
    c->has_last_processed = true;
    c->last_processed_tick = best_tick;
    return true;
}

u64 net_pred_server_last_processed_tick(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    i32 cidx = nps_find_client(srv, peer);
    if (cidx < 0) return 0ULL;
    return srv->clients[cidx].last_processed_tick;
}

u32 net_pred_server_buffered_count(const NET_PRED_SERVER* srv, YNET_PEER_HANDLE peer) {
    i32 cidx = nps_find_client(srv, peer);
    if (cidx < 0) return 0U;
    const NP_SERVER_CLIENT* c = &srv->clients[cidx];
    const NP_SERVER_INPUT_SLOT* ring = &srv->input_rings[(u64)cidx * srv->input_buffer_capacity];
    u32 count = 0U;
    for (u32 i = 0U; i < srv->input_buffer_capacity; ++i) {
        if (ring[i].valid && (!c->has_last_processed || ring[i].tick > c->last_processed_tick)) {
            count++;
        }
    }
    return count;
}

b8 net_pred_server_send_auth_state(
    NET_PRED_SERVER* srv,
    YNET_PEER_HANDLE peer,
    u64 last_processed_input_tick,
    f64 server_time_s,
    const void* state,
    u32 state_size,
    f64 now_s) {
    if (!srv || !srv->endpoint || !ynet_peer_handle_is_valid(peer) ||
        !state || state_size == 0U || state_size > NET_PRED_MAX_STATE_BYTES ||
        !isfinite(server_time_s)) {
        return false;
    }
    srv->tx_buf[0] = NET_PRED_MSG_AUTH_STATE;
    np_le64_write(srv->tx_buf + 1U, last_processed_input_tick);
    np_f64_write(srv->tx_buf + 9U, server_time_s);
    np_le16_write(srv->tx_buf + 17U, (u16)state_size);
    memcpy(srv->tx_buf + NP_AUTH_HEADER_BYTES, state, state_size);
    u32 total = NP_AUTH_HEADER_BYTES + state_size;
    if (ynet_send(srv->endpoint, peer, srv->state_channel, srv->tx_buf, total, now_s) != YNET_OK) {
        return false;
    }
    srv->stats.auth_states_sent++;
    return true;
}

void net_pred_server_stats(const NET_PRED_SERVER* srv, NET_PRED_SERVER_STATS* out_stats) {
    if (!out_stats) return;
    if (!srv) {
        *out_stats = (NET_PRED_SERVER_STATS){0};
        return;
    }
    *out_stats = srv->stats;
}

// ---------------------------------------------------------------------------
// Remote entity snapshot interpolation
// ---------------------------------------------------------------------------

typedef struct NI_ENTITY_SLOT {
    NET_ID net_id;
    u32 head;
    u32 count;
    f64 latest_ts;
    f64 last_recv_s;
    b8 active;
} NI_ENTITY_SLOT;

typedef struct NI_MAP_ENTRY {
    NET_ID net_id;
    u32 slot;
    b8 occupied;
} NI_MAP_ENTRY;

struct NET_INTERP_CONTEXT {
    ALLOCATOR allocator;
    u32 max_entities;
    u32 samples_per_entity;
    f64 snapshot_interval_s;
    f64 current_delay_s;
    b8 adaptive_delay;
    f64 min_delay_s;
    f64 max_delay_s;
    f64 max_extrapolation_s;
    f32 teleport_snap_distance;

    f64 jitter_ewma_s;
    f64 last_arrival_delta_s;
    b8 has_arrival_delta;

    NI_ENTITY_SLOT* slots;
    u32* free_slots;
    u32 free_top;
    u32 active_entities;

    NI_MAP_ENTRY* map;
    u32 map_mask;

    NET_INTERP_SAMPLE* samples;  // [max_entities * samples_per_entity]
    NET_INTERP_STATS stats;
};

static b8 nit_map_find(const NET_INTERP_CONTEXT* ctx, NET_ID id, u32* out_slot) {
    if (!net_id_is_valid(id) || !ctx->map) return false;
    u32 cap = ctx->map_mask + 1U;
    u32 idx = np_net_id_hash(id) & ctx->map_mask;
    for (u32 p = 0U; p < cap; ++p) {
        const NI_MAP_ENTRY* e = &ctx->map[idx];
        if (!e->occupied) return false;
        if (net_id_equals(e->net_id, id)) {
            if (out_slot) *out_slot = e->slot;
            return true;
        }
        idx = (idx + 1U) & ctx->map_mask;
    }
    return false;
}

static void nit_map_insert(NET_INTERP_CONTEXT* ctx, NET_ID id, u32 slot) {
    u32 idx = np_net_id_hash(id) & ctx->map_mask;
    for (;;) {
        NI_MAP_ENTRY* e = &ctx->map[idx];
        if (!e->occupied || net_id_equals(e->net_id, id)) {
            e->net_id = id;
            e->slot = slot;
            e->occupied = true;
            return;
        }
        idx = (idx + 1U) & ctx->map_mask;
    }
}

static void nit_map_remove(NET_INTERP_CONTEXT* ctx, NET_ID id) {
    u32 cap = ctx->map_mask + 1U;
    u32 idx = np_net_id_hash(id) & ctx->map_mask;
    for (u32 p = 0U; p < cap; ++p) {
        if (!ctx->map[idx].occupied) return;
        if (net_id_equals(ctx->map[idx].net_id, id)) break;
        idx = (idx + 1U) & ctx->map_mask;
        if (p + 1U == cap) return;
    }
    u32 hole = idx;
    u32 next = (hole + 1U) & ctx->map_mask;
    while (ctx->map[next].occupied) {
        u32 ideal = np_net_id_hash(ctx->map[next].net_id) & ctx->map_mask;
        if (((next - ideal) & ctx->map_mask) >= ((next - hole) & ctx->map_mask)) {
            ctx->map[hole] = ctx->map[next];
            hole = next;
        }
        next = (next + 1U) & ctx->map_mask;
    }
    ctx->map[hole].occupied = false;
    ctx->map[hole].net_id = NET_ID_INVALID;
    ctx->map[hole].slot = 0U;
}

NET_INTERP_CONTEXT* net_interp_create(const NET_INTERP_CONFIG* config) {
    ALLOCATOR alloc = (config && (config->allocator.vtable || config->allocator.default_tag))
                          ? config->allocator
                          : allocator_heap(MEMORY_TAG_NET);

    u32 max_ent = (config && config->max_entities) ? config->max_entities : 256U;
    u32 spp = (config && config->samples_per_entity) ? config->samples_per_entity : 16U;
    if (spp < 2U) spp = 2U;
    if (spp > 64U) spp = 64U;

    f64 snap_iv = (config && config->snapshot_interval_s > 0.0 && isfinite(config->snapshot_interval_s))
                      ? config->snapshot_interval_s
                      : 0.050;
    f64 delay = (config && config->interp_delay_s > 0.0 && isfinite(config->interp_delay_s))
                    ? config->interp_delay_s
                    : (2.0 * snap_iv);
    f64 min_delay = (config && config->min_interp_delay_s > 0.0 && isfinite(config->min_interp_delay_s))
                        ? config->min_interp_delay_s
                        : (1.5 * snap_iv);
    f64 max_delay = (config && config->max_interp_delay_s > 0.0 && isfinite(config->max_interp_delay_s))
                        ? config->max_interp_delay_s
                        : 0.300;
    if (max_delay < min_delay) max_delay = min_delay;

    NET_INTERP_CONTEXT* ctx = (NET_INTERP_CONTEXT*)np_alloc(&alloc, sizeof(NET_INTERP_CONTEXT), 16U);
    if (!ctx) return 0;

    ctx->allocator = alloc;
    ctx->max_entities = max_ent;
    ctx->samples_per_entity = spp;
    ctx->snapshot_interval_s = snap_iv;
    ctx->current_delay_s = delay;
    ctx->adaptive_delay = config ? config->adaptive_delay : false;
    ctx->min_delay_s = min_delay;
    ctx->max_delay_s = max_delay;
    ctx->max_extrapolation_s = (config && config->max_extrapolation_s >= 0.0 && isfinite(config->max_extrapolation_s))
                                   ? config->max_extrapolation_s
                                   : 0.150;
    ctx->teleport_snap_distance = (config && config->teleport_snap_distance > 0.0f && isfinite(config->teleport_snap_distance))
                                      ? config->teleport_snap_distance
                                      : 10.0f;
    if (ctx->adaptive_delay) {
        if (ctx->current_delay_s < ctx->min_delay_s) ctx->current_delay_s = ctx->min_delay_s;
        if (ctx->current_delay_s > ctx->max_delay_s) ctx->current_delay_s = ctx->max_delay_s;
    }
    ctx->stats.current_delay_s = ctx->current_delay_s;

    u32 map_cap = np_next_pow2(max_ent * 2U);
    ctx->map_mask = map_cap - 1U;
    ctx->slots = (NI_ENTITY_SLOT*)np_alloc(&alloc, sizeof(NI_ENTITY_SLOT) * max_ent, 8U);
    ctx->free_slots = (u32*)np_alloc(&alloc, sizeof(u32) * max_ent, 8U);
    ctx->map = (NI_MAP_ENTRY*)np_alloc(&alloc, sizeof(NI_MAP_ENTRY) * map_cap, 8U);
    ctx->samples = (NET_INTERP_SAMPLE*)np_alloc(&alloc, sizeof(NET_INTERP_SAMPLE) * (u64)max_ent * spp, 8U);

    if (!ctx->slots || !ctx->free_slots || !ctx->map || !ctx->samples) {
        net_interp_destroy(ctx);
        return 0;
    }

    ctx->free_top = max_ent;
    for (u32 i = 0U; i < max_ent; ++i) {
        ctx->free_slots[i] = (max_ent - 1U) - i;
    }
    return ctx;
}

void net_interp_destroy(NET_INTERP_CONTEXT* ctx) {
    if (!ctx) return;
    ALLOCATOR alloc = ctx->allocator;
    u32 map_cap = ctx->map_mask + 1U;
    np_free(&alloc, ctx->samples, sizeof(NET_INTERP_SAMPLE) * (u64)ctx->max_entities * ctx->samples_per_entity);
    np_free(&alloc, ctx->map, sizeof(NI_MAP_ENTRY) * map_cap);
    np_free(&alloc, ctx->free_slots, sizeof(u32) * ctx->max_entities);
    np_free(&alloc, ctx->slots, sizeof(NI_ENTITY_SLOT) * ctx->max_entities);
    np_free(&alloc, ctx, sizeof(NET_INTERP_CONTEXT));
}

static b8 nit_sample_valid(const NET_INTERP_SAMPLE* s) {
    if (!s || !isfinite(s->timestamp_s) || !np_vec3_finite(s->position) || !np_quat_finite(s->rotation)) {
        return false;
    }
    if (s->has_velocity && !np_vec3_finite(s->velocity)) return false;
    if (s->custom_count > NET_INTERP_MAX_CUSTOM_FLOATS) return false;
    for (u8 i = 0U; i < s->custom_count; ++i) {
        if (!isfinite(s->custom[i])) return false;
    }
    return true;
}

b8 net_interp_push_sample(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTERP_SAMPLE* sample,
    f64 local_recv_time_s) {
    if (!ctx || !net_id_is_valid(net_id)) return false;
    if (!nit_sample_valid(sample) || !isfinite(local_recv_time_s)) {
        ctx->stats.invalid_samples_dropped++;
        return false;
    }

    u32 slot_idx = 0U;
    if (!nit_map_find(ctx, net_id, &slot_idx)) {
        if (ctx->free_top == 0U) return false;
        slot_idx = ctx->free_slots[--ctx->free_top];
        NI_ENTITY_SLOT* s = &ctx->slots[slot_idx];
        memset(s, 0, sizeof(*s));
        s->net_id = net_id;
        s->active = true;
        nit_map_insert(ctx, net_id, slot_idx);
        ctx->active_entities++;
        ctx->stats.active_entities = ctx->active_entities;
    }

    NI_ENTITY_SLOT* slot = &ctx->slots[slot_idx];
    if (slot->count > 0U && sample->timestamp_s <= slot->latest_ts) {
        ctx->stats.stale_samples_dropped++;
        return false;
    }

    NET_INTERP_SAMPLE clean = *sample;
    clean.rotation = np_quat_safe_norm(clean.rotation);

    NET_INTERP_SAMPLE* ring = &ctx->samples[(u64)slot_idx * ctx->samples_per_entity];
    ring[slot->head] = clean;
    slot->head = (slot->head + 1U) % ctx->samples_per_entity;
    if (slot->count < ctx->samples_per_entity) slot->count++;
    slot->latest_ts = clean.timestamp_s;
    slot->last_recv_s = local_recv_time_s;

    if (ctx->adaptive_delay) {
        f64 delta = local_recv_time_s - clean.timestamp_s;
        if (ctx->has_arrival_delta) {
            f64 jitter = fabs(delta - ctx->last_arrival_delta_s);
            ctx->jitter_ewma_s += 0.125 * (jitter - ctx->jitter_ewma_s);
            f64 target = 2.0 * ctx->snapshot_interval_s + 2.0 * ctx->jitter_ewma_s;
            if (target < ctx->min_delay_s) target = ctx->min_delay_s;
            if (target > ctx->max_delay_s) target = ctx->max_delay_s;
            ctx->current_delay_s += 0.1 * (target - ctx->current_delay_s);
            ctx->stats.current_delay_s = ctx->current_delay_s;
        }
        ctx->last_arrival_delta_s = delta;
        ctx->has_arrival_delta = true;
    }

    ctx->stats.samples_pushed++;
    return true;
}

void net_interp_update_network_jitter(NET_INTERP_CONTEXT* ctx, f64 rttvar_s) {
    if (!ctx || !ctx->adaptive_delay || !isfinite(rttvar_s) || rttvar_s < 0.0) return;
    if (rttvar_s > ctx->jitter_ewma_s) {
        ctx->jitter_ewma_s = rttvar_s;
    } else {
        ctx->jitter_ewma_s += 0.125 * (rttvar_s - ctx->jitter_ewma_s);
    }
    f64 target = 2.0 * ctx->snapshot_interval_s + 2.0 * ctx->jitter_ewma_s;
    if (target < ctx->min_delay_s) target = ctx->min_delay_s;
    if (target > ctx->max_delay_s) target = ctx->max_delay_s;
    ctx->current_delay_s = target;
    ctx->stats.current_delay_s = ctx->current_delay_s;
}

void net_interp_remove(NET_INTERP_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id)) return;
    u32 slot_idx = 0U;
    if (!nit_map_find(ctx, net_id, &slot_idx)) return;
    nit_map_remove(ctx, net_id);
    NI_ENTITY_SLOT* slot = &ctx->slots[slot_idx];
    slot->active = false;
    slot->count = 0U;
    slot->head = 0U;
    slot->net_id = NET_ID_INVALID;
    if (ctx->free_top < ctx->max_entities) ctx->free_slots[ctx->free_top++] = slot_idx;
    if (ctx->active_entities > 0U) ctx->active_entities--;
    ctx->stats.active_entities = ctx->active_entities;
}

static void nit_copy_sample_to_pose(const NET_INTERP_SAMPLE* s, NET_INTERP_POSE* out_pose) {
    memset(out_pose, 0, sizeof(*out_pose));
    out_pose->position = s->position;
    out_pose->rotation = s->rotation;
    out_pose->velocity = s->velocity;
    out_pose->custom_count = s->custom_count;
    for (u8 i = 0U; i < s->custom_count; ++i) out_pose->custom[i] = s->custom[i];
}

b8 net_interp_sample_at(
    NET_INTERP_CONTEXT* ctx,
    NET_ID net_id,
    f64 render_time_s,
    NET_INTERP_POSE* out_pose) {
    if (!ctx || !out_pose || !isfinite(render_time_s)) return false;
    u32 slot_idx = 0U;
    if (!nit_map_find(ctx, net_id, &slot_idx)) return false;
    const NI_ENTITY_SLOT* slot = &ctx->slots[slot_idx];
    if (!slot->active || slot->count == 0U) return false;

    const NET_INTERP_SAMPLE* ring = &ctx->samples[(u64)slot_idx * ctx->samples_per_entity];
    u32 spp = ctx->samples_per_entity;
    u32 oldest_idx = (slot->head + spp - slot->count) % spp;
    u32 newest_idx = (slot->head + spp - 1U) % spp;
    const NET_INTERP_SAMPLE* oldest = &ring[oldest_idx];
    const NET_INTERP_SAMPLE* newest = &ring[newest_idx];

    f64 target_ts = render_time_s - ctx->current_delay_s;

    if (slot->count == 1U || target_ts <= oldest->timestamp_s) {
        nit_copy_sample_to_pose(oldest, out_pose);
        ctx->stats.interpolations++;
        return true;
    }

    if (target_ts >= newest->timestamp_s) {
        f64 raw_dt = target_ts - newest->timestamp_s;
        f64 clamped_dt = raw_dt;
        if (clamped_dt > ctx->max_extrapolation_s) clamped_dt = ctx->max_extrapolation_s;
        if (clamped_dt < 0.0) clamped_dt = 0.0;

        nit_copy_sample_to_pose(newest, out_pose);
        if (clamped_dt > 0.0) {
            Vector3 vel = {0.0f, 0.0f, 0.0f};
            if (newest->has_velocity) {
                vel = newest->velocity;
            } else if (slot->count >= 2U) {
                u32 prev_idx = (slot->head + spp - 2U) % spp;
                const NET_INTERP_SAMPLE* prev = &ring[prev_idx];
                f64 dt = newest->timestamp_s - prev->timestamp_s;
                f32 dist = Vector3_length(Vector3_sub(newest->position, prev->position));
                if (dt > 1e-6 && dist <= ctx->teleport_snap_distance) {
                    f32 inv_dt = (f32)(1.0 / dt);
                    vel = (Vector3){
                        (newest->position.x - prev->position.x) * inv_dt,
                        (newest->position.y - prev->position.y) * inv_dt,
                        (newest->position.z - prev->position.z) * inv_dt,
                    };
                }
            }
            f32 edt = (f32)clamped_dt;
            out_pose->position.x += vel.x * edt;
            out_pose->position.y += vel.y * edt;
            out_pose->position.z += vel.z * edt;
            out_pose->velocity = vel;
        }
        out_pose->extrapolated = (raw_dt > 0.0);
        out_pose->extrapolation_s = clamped_dt;
        ctx->stats.extrapolations++;
        return true;
    }

    // Find bracketing pair [a, b] such that a.timestamp_s <= target_ts <= b.timestamp_s.
    for (u32 i = 0U; i + 1U < slot->count; ++i) {
        const NET_INTERP_SAMPLE* a = &ring[(oldest_idx + i) % spp];
        const NET_INTERP_SAMPLE* b = &ring[(oldest_idx + i + 1U) % spp];
        if (target_ts >= a->timestamp_s && target_ts <= b->timestamp_s) {
            f64 span = b->timestamp_s - a->timestamp_s;
            f32 t = (span > 1e-9) ? (f32)((target_ts - a->timestamp_s) / span) : 1.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;

            f32 dist = Vector3_length(Vector3_sub(b->position, a->position));
            if (dist > ctx->teleport_snap_distance) {
                nit_copy_sample_to_pose(t >= 0.5f ? b : a, out_pose);
                ctx->stats.teleport_snaps++;
                return true;
            }

            memset(out_pose, 0, sizeof(*out_pose));
            out_pose->position = (Vector3){
                a->position.x + (b->position.x - a->position.x) * t,
                a->position.y + (b->position.y - a->position.y) * t,
                a->position.z + (b->position.z - a->position.z) * t,
            };
            out_pose->rotation = np_quat_safe_norm(Quaternion_slerp(a->rotation, b->rotation, t));
            out_pose->velocity = (Vector3){
                a->velocity.x + (b->velocity.x - a->velocity.x) * t,
                a->velocity.y + (b->velocity.y - a->velocity.y) * t,
                a->velocity.z + (b->velocity.z - a->velocity.z) * t,
            };
            u8 cc = a->custom_count < b->custom_count ? a->custom_count : b->custom_count;
            out_pose->custom_count = cc;
            for (u8 k = 0U; k < cc; ++k) {
                out_pose->custom[k] = a->custom[k] + (b->custom[k] - a->custom[k]) * t;
            }
            ctx->stats.interpolations++;
            return true;
        }
    }

    nit_copy_sample_to_pose(newest, out_pose);
    return true;
}

f64 net_interp_current_delay(const NET_INTERP_CONTEXT* ctx) {
    return ctx ? ctx->current_delay_s : 0.0;
}

b8 net_interp_latest_timestamp(const NET_INTERP_CONTEXT* ctx, NET_ID net_id, f64* out_timestamp_s) {
    if (!ctx) return false;
    u32 slot_idx = 0U;
    if (!nit_map_find(ctx, net_id, &slot_idx)) return false;
    const NI_ENTITY_SLOT* slot = &ctx->slots[slot_idx];
    if (!slot->active || slot->count == 0U) return false;
    if (out_timestamp_s) *out_timestamp_s = slot->latest_ts;
    return true;
}

void net_interp_stats(const NET_INTERP_CONTEXT* ctx, NET_INTERP_STATS* out_stats) {
    if (!out_stats) return;
    if (!ctx) {
        *out_stats = (NET_INTERP_STATS){0};
        return;
    }
    *out_stats = ctx->stats;
}

#endif  // !YNET_DISABLED
