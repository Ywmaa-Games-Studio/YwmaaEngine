#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/ymath.h>
#include <net/net_prediction.h>
#include <net/net_transport_sim.h>
#include <net/ynet.h>

#include <math.h>
#include <stddef.h>
#include <string.h>

#ifndef YNET_DISABLED

#define NP_TEST_ACTIONS 4U
#define NP_ACT_MOVE 0U
#define NP_ACT_JUMP 1U
#define NP_ACT_SPRINT 2U

typedef struct NP_TEST_STATE {
    Vector3 position;
    Quaternion rotation;
    Vector3 velocity;
    f32 jump_timer;
} NP_TEST_STATE;

static void np_test_sim_step(
    void* io_state,
    const INPUT_ACTION_SNAPSHOT* input,
    f32 fixed_dt_s,
    void* user_data) {
    (void)user_data;
    NP_TEST_STATE* s = (NP_TEST_STATE*)io_state;
    f32 speed = (input->down & (1ULL << NP_ACT_SPRINT)) ? 10.0f : 5.0f;
    f32 mx = input->values[NP_ACT_MOVE].x;
    f32 mz = input->values[NP_ACT_MOVE].y;
    s->velocity.x = mx * speed;
    s->velocity.z = mz * speed;
    if ((input->pressed & (1ULL << NP_ACT_JUMP)) && s->jump_timer <= 0.0f) {
        s->velocity.y = 4.0f;
        s->jump_timer = 0.5f;
    }
    if (s->jump_timer > 0.0f) {
        s->jump_timer -= fixed_dt_s;
        if (s->jump_timer < 0.0f) s->jump_timer = 0.0f;
    }
    s->velocity.y *= 0.9f;
    s->position.x += s->velocity.x * fixed_dt_s;
    s->position.y += s->velocity.y * fixed_dt_s;
    s->position.z += s->velocity.z * fixed_dt_s;
}

static f32 np_vec3_dist(Vector3 a, Vector3 b) {
    f32 dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// ---------------------------------------------------------------------------
// Test 1: Input bitstream round-trip & malformed/flood rejection
// ---------------------------------------------------------------------------

static u8 should_validate_input_codec_and_reject_malformed_or_flooded(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    INPUT_ACTION_SNAPSHOT src = {0};
    src.tick = 7ULL;
    src.down = (1ULL << NP_ACT_MOVE) | (1ULL << NP_ACT_SPRINT);
    src.previous_down = (1ULL << NP_ACT_MOVE);
    src.pressed = (1ULL << NP_ACT_SPRINT);
    src.values[NP_ACT_MOVE] = (Vector2){0.75f, -0.5f};
    src.values[NP_ACT_SPRINT] = (Vector2){1.0f, 0.0f};

    u8 buf[64];
    YBITSTREAM ws, rs;
    expect_to_be_true(ybitstream_writer_init(&ws, buf, sizeof(buf)));
    expect_to_be_true(net_pred_write_input_snapshot(&ws, &src, NP_TEST_ACTIONS));

    INPUT_ACTION_SNAPSHOT dst = {0};
    expect_to_be_true(ybitstream_reader_init_bits(&rs, buf, ybitstream_bits_used(&ws)));
    expect_to_be_true(net_pred_read_input_snapshot(&rs, NP_TEST_ACTIONS, &dst));
    expect_should_be(src.down, dst.down);
    expect_should_be(src.previous_down, dst.previous_down);
    expect_should_be(src.pressed, dst.pressed);
    expect_to_be_true(fabsf(src.values[NP_ACT_MOVE].x - dst.values[NP_ACT_MOVE].x) < 1e-6f);
    expect_to_be_true(fabsf(src.values[NP_ACT_MOVE].y - dst.values[NP_ACT_MOVE].y) < 1e-6f);
    expect_to_be_true(fabsf(src.values[NP_ACT_SPRINT].x - dst.values[NP_ACT_SPRINT].x) < 1e-6f);
    expect_to_be_true(fabsf(dst.values[NP_ACT_SPRINT].y) < 1e-6f);

    // Reject NaN on write.
    INPUT_ACTION_SNAPSHOT bad_nan = src;
    bad_nan.values[NP_ACT_MOVE].x = NAN;
    expect_to_be_true(ybitstream_writer_init(&ws, buf, sizeof(buf)));
    expect_to_be_false(net_pred_write_input_snapshot(&ws, &bad_nan, NP_TEST_ACTIONS));

    // Server validation & rate limiting.
    NET_PRED_SERVER* srv = net_pred_server_create(&(NET_PRED_SERVER_CONFIG){
        .max_clients = 4U,
        .action_count = NP_TEST_ACTIONS,
        .max_future_tick_jump = 16U,
        .max_action_value = 2.0f,
        .max_packets_per_sec = 5.0f,
        .packet_burst = 6U,
    });
    expect_to_be_true(srv != 0);
    YNET_PEER_HANDLE peer = {0U, 1U};
    expect_to_be_true(net_pred_server_on_peer_connected(srv, peer, 0.0));

    // 1. Truncated bundle.
    u8 trunc[4] = {NET_PRED_MSG_INPUT_BUNDLE, 4U, 1U, 0U};
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, trunc, sizeof(trunc), 0.0));

    // 2. Frame count == 0.
    u8 zero_frames[11] = {NET_PRED_MSG_INPUT_BUNDLE, 4U, 0U, 1U, 0, 0, 0, 0, 0, 0, 0};
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, zero_frames, sizeof(zero_frames), 0.0));

    // 3. Value exceeding max_action_value (5.0 > 2.0).
    u8 big_val[64];
    expect_to_be_true(ybitstream_writer_init(&ws, big_val, sizeof(big_val)));
    ybitstream_write_u8(&ws, NET_PRED_MSG_INPUT_BUNDLE);
    ybitstream_write_u8(&ws, NP_TEST_ACTIONS);
    ybitstream_write_u8(&ws, 1U);
    ybitstream_write_u64(&ws, 1ULL);
    INPUT_ACTION_SNAPSHOT too_big = src;
    too_big.values[NP_ACT_MOVE].x = 5.0f;
    net_pred_write_input_snapshot(&ws, &too_big, NP_TEST_ACTIONS);
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, big_val, ybitstream_bytes_used(&ws), 0.0));

    // 4. Out-of-window future tick jump (tick 100 > jump 16).
    u8 future[64];
    expect_to_be_true(ybitstream_writer_init(&ws, future, sizeof(future)));
    ybitstream_write_u8(&ws, NET_PRED_MSG_INPUT_BUNDLE);
    ybitstream_write_u8(&ws, NP_TEST_ACTIONS);
    ybitstream_write_u8(&ws, 1U);
    ybitstream_write_u64(&ws, 100ULL);
    net_pred_write_input_snapshot(&ws, &src, NP_TEST_ACTIONS);
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, future, ybitstream_bytes_used(&ws), 0.0));

    NET_PRED_SERVER_STATS sstats = {0};
    net_pred_server_stats(srv, &sstats);
    expect_should_be(3U, sstats.bundles_rejected_malformed);
    expect_should_be(1U, sstats.bundles_rejected_out_of_window);
    expect_should_be(0U, net_pred_server_buffered_count(srv, peer));

    // 5. Valid bundle accepted, duplicate skipped, flood rejected by token bucket.
    u8 valid_pkt[64];
    expect_to_be_true(ybitstream_writer_init(&ws, valid_pkt, sizeof(valid_pkt)));
    ybitstream_write_u8(&ws, NET_PRED_MSG_INPUT_BUNDLE);
    ybitstream_write_u8(&ws, NP_TEST_ACTIONS);
    ybitstream_write_u8(&ws, 1U);
    ybitstream_write_u64(&ws, 1ULL);
    net_pred_write_input_snapshot(&ws, &src, NP_TEST_ACTIONS);
    u32 vlen = ybitstream_bytes_used(&ws);

    // 2 tokens left after 4 prior packets -> accept 2, then rate-limit the rest.
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, valid_pkt, vlen, 0.0));
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, valid_pkt, vlen, 0.0));
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, valid_pkt, vlen, 0.0));
    expect_to_be_true(net_pred_server_handle_message(srv, peer, 0U, valid_pkt, vlen, 0.0));

    net_pred_server_stats(srv, &sstats);
    expect_should_be(1U, sstats.inputs_accepted);
    expect_should_be(1U, sstats.inputs_duplicate_skipped);
    expect_should_be(2U, sstats.bundles_rejected_rate_limit);

    // Pop input succeeds in monotonic order.
    INPUT_ACTION_SNAPSHOT popped = {0};
    expect_to_be_true(net_pred_server_pop_input(srv, peer, &popped));
    expect_should_be(1ULL, popped.tick);
    expect_should_be(1ULL, net_pred_server_last_processed_tick(srv, peer));
    expect_to_be_false(net_pred_server_pop_input(srv, peer, &popped));

    net_pred_server_destroy(srv);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_pred codec and validation"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 2: End-to-end 120ms RTT + 5% loss prediction, reconciliation, smoothing & teleport
// ---------------------------------------------------------------------------

static u8 should_reconcile_smoothly_under_120ms_rtt_and_5pct_loss(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 610ULL, .max_endpoints = 2U});
    u32 srv_idx = 0U, cli_idx = 0U;
    NET_TRANSPORT srv_t = {0}, cli_t = {0};
    expect_to_be_true(net_sim_network_add_endpoint(sim, &srv_idx, &srv_t));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &cli_idx, &cli_t));

    NET_PEER_ID s_on_c = NET_PEER_ID_INVALID, c_on_s = NET_PEER_ID_INVALID;
    expect_to_be_true(net_sim_network_connect_peers(sim, cli_idx, srv_idx, &s_on_c, &c_on_s));

    // 120 ms RTT (60 ms one-way) + 5% packet loss.
    NET_SIM_LINK_CONFIG link = {
        .latency_s = 0.060,
        .jitter_s = 0.005,
        .packet_loss_chance = 0.05f,
    };
    net_sim_network_set_link_both(sim, srv_idx, cli_idx, &link);

    YNET_ENDPOINT* srv_ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &srv_t, .max_peers = 4U, .accept_incoming = true});
    YNET_ENDPOINT* cli_ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &cli_t, .max_peers = 2U});
    expect_to_be_true(srv_ep && cli_ep);

    YNET_PEER_HANDLE cli_to_srv = YNET_PEER_HANDLE_INVALID, srv_to_cli = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli_ep, s_on_c, 0.0, &cli_to_srv));

    NET_PRED_SERVER* p_srv = net_pred_server_create(&(NET_PRED_SERVER_CONFIG){
        .endpoint = srv_ep,
        .max_clients = 4U,
        .action_count = NP_TEST_ACTIONS,
        .max_future_tick_jump = 64U,
        .state_channel = 1U,
    });
    NP_TEST_STATE init_state = {.rotation = {0.0f, 0.0f, 0.0f, 1.0f}};
    NP_TEST_STATE srv_state = init_state;

    NET_PRED_CLIENT* p_cli = net_pred_client_create(&(NET_PRED_CLIENT_CONFIG){
        .state_size = sizeof(NP_TEST_STATE),
        .sim_step = np_test_sim_step,
        .has_position = true,
        .position_offset = (u32)offsetof(NP_TEST_STATE, position),
        .has_rotation = true,
        .rotation_offset = (u32)offsetof(NP_TEST_STATE, rotation),
        .fixed_dt_s = 1.0f / 60.0f,
        .reconcile_pos_deadzone = 0.005f,
        .teleport_snap_threshold = 5.0f,
        .smooth_half_life_s = 0.08f,
        .history_capacity = 128U,
        .redundant_input_count = 4U,
        .action_count = NP_TEST_ACTIONS,
        .endpoint = cli_ep,
        .server_peer = cli_to_srv,
        .input_channel = 0U,
    }, &init_state);
    expect_to_be_true(p_srv && p_cli);

    // Connect handshake.
    b8 connected = false;
    for (u32 s = 0U; s < 120U && !connected; ++s) {
        net_sim_network_advance(sim, 0.016);
        f64 now = net_sim_network_time(sim);
        ynet_update(srv_ep, now);
        ynet_update(cli_ep, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                srv_to_cli = ev.peer;
                net_pred_server_on_peer_connected(p_srv, ev.peer, now);
            }
        }
        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                cli_to_srv = ev.peer;
                net_pred_client_set_server_peer(p_cli, ev.peer);
                connected = true;
            }
        }
    }
    expect_to_be_true(connected && ynet_peer_handle_is_valid(srv_to_cli));

    // Steady-state zero heap allocations!
    memory_system_lock(true);

    f32 dt = 1.0f / 60.0f;
    Vector3 prev_vis = {0};
    f32 max_frame_vis_jump = 0.0f;
    b8 knockback_applied = false;
    b8 teleport_applied = false;
    f32 max_vis_jump_before_tp = 0.0f;

    // Run 240 ticks (4 seconds of gameplay at 60 Hz).
    for (u32 tick = 0U; tick < 240U; ++tick) {
        net_sim_network_advance(sim, (f64)dt);
        f64 now = net_sim_network_time(sim);

        // Client steps with constant forward/right input for first 180 ticks, then stops so states drain.
        INPUT_ACTION_SNAPSHOT in = {0};
        if (tick < 180U) {
            in.down = (1ULL << NP_ACT_MOVE);
            in.values[NP_ACT_MOVE] = (Vector2){1.0f, 0.0f};
        }
        net_pred_client_step(p_cli, &in);
        net_pred_client_send_inputs(p_cli, now);

        ynet_update(srv_ep, now);
        ynet_update(cli_ep, now);

        YNET_EVENT ev;
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                net_pred_server_handle_message(p_srv, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }

        // Server processes all buffered client inputs deterministically.
        INPUT_ACTION_SNAPSHOT srv_in = {0};
        while (net_pred_server_pop_input(p_srv, srv_to_cli, &srv_in)) {
            np_test_sim_step(&srv_state, &srv_in, dt, 0);
            // Force a 1.5m server-side knockback misprediction at tick 60!
            if (!knockback_applied && srv_in.tick == 60ULL) {
                srv_state.position.x -= 1.5f;
                knockback_applied = true;
            }
            // Force a 12m teleport (> 5m threshold) at tick 140!
            if (!teleport_applied && srv_in.tick == 140ULL) {
                srv_state.position.z += 12.0f;
                teleport_applied = true;
            }
        }

        if (net_pred_server_last_processed_tick(p_srv, srv_to_cli) > 0ULL && (tick % 2U == 0U)) {
            net_pred_server_send_auth_state(
                p_srv, srv_to_cli,
                net_pred_server_last_processed_tick(p_srv, srv_to_cli),
                now, &srv_state, sizeof(srv_state), now);
        }

        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                net_pred_client_handle_message(p_cli, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }

        net_pred_client_update_smoothing(p_cli, dt);
        Vector3 vis = {0};
        net_pred_client_visual_pose(p_cli, &vis, 0);
        if (tick > 0U) {
            f32 jump = np_vec3_dist(vis, prev_vis);
            if (jump > max_frame_vis_jump) max_frame_vis_jump = jump;
            if (tick < 140U && jump > max_vis_jump_before_tp) max_vis_jump_before_tp = jump;
        }
        prev_vis = vis;
    }

    // Drain remaining packets after input stops so client converges completely.
    for (u32 s = 0U; s < 60U; ++s) {
        net_sim_network_advance(sim, (f64)dt);
        f64 now = net_sim_network_time(sim);
        ynet_update(srv_ep, now);
        ynet_update(cli_ep, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                net_pred_server_handle_message(p_srv, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }
        INPUT_ACTION_SNAPSHOT srv_in = {0};
        while (net_pred_server_pop_input(p_srv, srv_to_cli, &srv_in)) {
            np_test_sim_step(&srv_state, &srv_in, dt, 0);
        }
        if (s % 2U == 0U && net_pred_server_last_processed_tick(p_srv, srv_to_cli) > 0ULL) {
            net_pred_server_send_auth_state(
                p_srv, srv_to_cli,
                net_pred_server_last_processed_tick(p_srv, srv_to_cli),
                now, &srv_state, sizeof(srv_state), now);
        }
        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                net_pred_client_handle_message(p_cli, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }
        net_pred_client_update_smoothing(p_cli, dt);
    }

    memory_system_lock(false);

    const NP_TEST_STATE* final_cli = (const NP_TEST_STATE*)net_pred_client_logical_state(p_cli);
    NET_PRED_CLIENT_STATS cstats = {0};
    net_pred_client_stats(p_cli, &cstats);

    expect_to_be_true(knockback_applied && teleport_applied);
    expect_to_be_true(cstats.reconciliations_replayed >= 2U);
    expect_to_be_true(cstats.hard_snaps >= 1U);
    // Before teleport, exponential smoothing keeps every single-frame visual delta bounded (no 1.5m snap!).
    expect_to_be_true(max_vis_jump_before_tp < 0.35f);
    // After draining, client logical state converges tightly to server authoritative state.
    expect_to_be_true(np_vec3_dist(final_cli->position, srv_state.position) < 0.05f);
    expect_to_be_true(max_frame_vis_jump > 5.0f);  // Confirm the 12m teleport did hard-snap.

    // Also verify visual offset decays completely after sufficient smoothing time.
    for (u32 i = 0U; i < 60U; ++i) net_pred_client_update_smoothing(p_cli, dt);
    Vector3 rem_off = {0};
    net_pred_client_visual_offset(p_cli, &rem_off, 0);
    expect_to_be_true(np_vec3_dist(rem_off, (Vector3){0, 0, 0}) < 0.01f);

    net_pred_client_destroy(p_cli);
    net_pred_server_destroy(p_srv);
    ynet_endpoint_destroy(cli_ep);
    ynet_endpoint_destroy(srv_ep);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_pred 120ms RTT + 5% loss"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 3: Remote entity interpolation across 5% loss, blackout clamping & multi-world
// ---------------------------------------------------------------------------

static u8 should_interpolate_remote_entities_smoothly_and_bound_extrapolation(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_INTERP_CONTEXT* ctxA = net_interp_create(&(NET_INTERP_CONFIG){
        .max_entities = 16U,
        .samples_per_entity = 16U,
        .snapshot_interval_s = 0.050,
        .interp_delay_s = 0.100,
        .adaptive_delay = false,
        .max_extrapolation_s = 0.150,
        .teleport_snap_distance = 10.0f,
    });
    NET_INTERP_CONTEXT* ctxB = net_interp_create(&(NET_INTERP_CONFIG){
        .max_entities = 8U,
        .adaptive_delay = true,
        .snapshot_interval_s = 0.050,
        .min_interp_delay_s = 0.075,
        .max_interp_delay_s = 0.250,
    });
    expect_to_be_true(ctxA && ctxB);

    NET_ID actor = {1U, 1U};
    // Ground-truth trajectory: x = 4 * t, rotating around Y at 1 rad/s.
    // Simulate dropping every 7th snapshot (and reject stale + NaN samples).
    memory_system_lock(true);

    for (u32 i = 0U; i < 20U; ++i) {
        if (i == 7U || i == 13U) continue;  // Dropped packets!
        f64 ts = (f64)i * 0.050;
        NET_INTERP_SAMPLE s = {
            .timestamp_s = ts,
            .position = {(f32)(4.0 * ts), 0.0f, 0.0f},
            .rotation = Quaternion_from_axis_angle((Vector3){0.0f, 1.0f, 0.0f}, (f32)ts, true),
            .velocity = {4.0f, 0.0f, 0.0f},
            .custom = {(f32)ts * 10.0f},
            .custom_count = 1U,
            .has_velocity = true,
        };
        expect_to_be_true(net_interp_push_sample(ctxA, actor, &s, ts + 0.060));
    }

    // Reject stale & NaN samples.
    NET_INTERP_SAMPLE stale = {.timestamp_s = 0.500, .rotation = {0, 0, 0, 1}};
    NET_INTERP_SAMPLE bad = {.timestamp_s = 2.000, .position = {NAN, 0, 0}, .rotation = {0, 0, 0, 1}};
    expect_to_be_false(net_interp_push_sample(ctxA, actor, &stale, 1.0));
    expect_to_be_false(net_interp_push_sample(ctxA, actor, &bad, 2.0));

    // Sample across the dropped gap at t = 0.35s (render_time = 0.45s with 0.10s delay).
    NET_INTERP_POSE pose = {0};
    expect_to_be_true(net_interp_sample_at(ctxA, actor, 0.450, &pose));
    expect_to_be_false(pose.extrapolated);
    expect_to_be_true(fabsf(pose.position.x - (4.0f * 0.35f)) < 0.02f);
    expect_to_be_true(fabsf(pose.custom[0] - 3.5f) < 0.05f);
    Quaternion expected_q = Quaternion_from_axis_angle((Vector3){0.0f, 1.0f, 0.0f}, 0.35f, true);
    expect_to_be_true(fabsf(Quaternion_dot(pose.rotation, expected_q)) > 0.999f);

    // 500ms packet blackout past latest sample (ts = 0.95s): extrapolation must cap at 0.15s!
    expect_to_be_true(net_interp_sample_at(ctxA, actor, 0.950 + 0.100 + 0.500, &pose));
    expect_to_be_true(pose.extrapolated);
    expect_to_be_true(fabs(pose.extrapolation_s - 0.150) < 1e-6);
    expect_to_be_true(fabsf(pose.position.x - (4.0f * (0.95f + 0.15f))) < 0.02f);

    // Teleport snap (> 10m jump).
    NET_INTERP_SAMPLE tp = {
        .timestamp_s = 1.000,
        .position = {100.0f, 0.0f, 0.0f},
        .rotation = {0, 0, 0, 1},
    };
    expect_to_be_true(net_interp_push_sample(ctxA, actor, &tp, 1.060));
    expect_to_be_true(net_interp_sample_at(ctxA, actor, 1.080, &pose));
    expect_to_be_true(pose.position.x > 99.0f);  // Snapped cleanly rather than interpolating through 50m!

    // Adaptive delay increases on higher RTT variance and stays isolated from ctxA.
    f64 base_delay_b = net_interp_current_delay(ctxB);
    net_interp_update_network_jitter(ctxB, 0.050);
    expect_to_be_true(net_interp_current_delay(ctxB) > base_delay_b);
    expect_to_be_true(net_interp_current_delay(ctxB) <= 0.250);
    expect_to_be_true(fabs(net_interp_current_delay(ctxA) - 0.100) < 1e-9);

    memory_system_lock(false);

    NET_INTERP_STATS stats = {0};
    net_interp_stats(ctxA, &stats);
    expect_should_be(1U, stats.stale_samples_dropped);
    expect_should_be(1U, stats.invalid_samples_dropped);
    expect_should_be(1U, stats.teleport_snaps);

    net_interp_destroy(ctxB);
    net_interp_destroy(ctxA);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_interp smooth and bounded"));
    return true;
}

void net_prediction_register_tests(void) {
    test_manager_register_test(should_validate_input_codec_and_reject_malformed_or_flooded, "Net Prediction: input bitstream round-trip & malformed/flood rejection");
    test_manager_register_test(should_reconcile_smoothly_under_120ms_rtt_and_5pct_loss, "Net Prediction: 120ms RTT + 5% loss prediction, reconciliation, smoothing & teleport");
    test_manager_register_test(should_interpolate_remote_entities_smoothly_and_bound_extrapolation, "Net Prediction: remote interpolation, slerp, blackout clamp & multi-world");
}

#endif  // !YNET_DISABLED
