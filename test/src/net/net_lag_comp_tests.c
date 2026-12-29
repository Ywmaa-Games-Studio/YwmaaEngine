#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/ymath.h>
#include <net/net_lag_comp.h>
#include <net/net_replication.h>
#include <net/net_transport_sim.h>
#include <net/ynet.h>
#include <scene/yworld.h>

#include <math.h>
#include <string.h>

#ifndef YNET_DISABLED

typedef struct NLC_POS_COMP {
    Vector3 position;
    Quaternion rotation;
} NLC_POS_COMP;

static b8 nlc_test_capture(const YWORLD* world, NET_ID net_id, ENTITY_HANDLE entity, NET_LAG_POSE* out_pose, void* user_data) {
    (void)net_id;
    COMPONENT_ID cid = *(const COMPONENT_ID*)user_data;
    const NLC_POS_COMP* p = (const NLC_POS_COMP*)yworld_get(world, entity, cid);
    if (!p) return false;
    out_pose->position = p->position;
    out_pose->rotation = p->rotation;
    return true;
}

static void nlc_test_apply(YWORLD* world, NET_ID net_id, ENTITY_HANDLE entity, const NET_LAG_POSE* pose, void* user_data) {
    (void)net_id;
    COMPONENT_ID cid = *(const COMPONENT_ID*)user_data;
    NLC_POS_COMP* p = (NLC_POS_COMP*)yworld_get(world, entity, cid);
    if (!p) return;
    p->position = pose->position;
    p->rotation = pose->rotation;
}

// ---------------------------------------------------------------------------
// Test 1: 120ms RTT lag-compensated hit-check & anti-cheat max rewind clamping
// ---------------------------------------------------------------------------

static u8 should_hit_rewound_target_from_120ms_rtt_client_and_clamp_max_rewind(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 620ULL, .max_endpoints = 2U});
    u32 srv_idx = 0U, cli_idx = 0U;
    NET_TRANSPORT srv_t = {0}, cli_t = {0};
    expect_to_be_true(net_sim_network_add_endpoint(sim, &srv_idx, &srv_t));
    expect_to_be_true(net_sim_network_add_endpoint(sim, &cli_idx, &cli_t));

    NET_PEER_ID s_on_c, c_on_s;
    expect_to_be_true(net_sim_network_connect_peers(sim, cli_idx, srv_idx, &s_on_c, &c_on_s));
    net_sim_network_set_link_both(sim, srv_idx, cli_idx, &(NET_SIM_LINK_CONFIG){.latency_s = 0.060});

    YNET_ENDPOINT* srv_ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &srv_t, .max_peers = 2U, .accept_incoming = true});
    YNET_ENDPOINT* cli_ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &cli_t, .max_peers = 2U});
    YNET_PEER_HANDLE c2s = YNET_PEER_HANDLE_INVALID, s2c = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(cli_ep, s_on_c, 0.0, &c2s));

    // Exchange keepalives/messages at fine 5ms poll steps so server's SRTT converges accurately near 120ms.
    for (u32 s = 0U; s < 400U; ++s) {
        net_sim_network_advance(sim, 0.005);
        f64 now = net_sim_network_time(sim);
        ynet_update(srv_ep, now);
        ynet_update(cli_ep, now);
        YNET_EVENT ev;
        while (ynet_poll_event(srv_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) s2c = ev.peer;
        }
        while (ynet_poll_event(cli_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) c2s = ev.peer;
        }
        if (ynet_peer_handle_is_valid(s2c) && (s % 16U == 0U)) {
            u8 ping = 0x77U;
            ynet_send(srv_ep, s2c, 2U, &ping, 1U, now);
        }
    }
    expect_to_be_true(ynet_peer_handle_is_valid(s2c));

    // Config > 0.500s hard cap must be clamped to 0.500s.
    NET_LAG_COMP_CONTEXT* cap_check = net_lag_comp_create(&(NET_LAG_COMP_CONFIG){.max_rewind_s = 2.0});
    expect_to_be_true(fabs(net_lag_comp_max_rewind(cap_check) - NET_LAG_COMP_HARD_MAX_REWIND_S) < 1e-9);
    net_lag_comp_destroy(cap_check);

    NET_LAG_COMP_CONTEXT* lc = net_lag_comp_create(&(NET_LAG_COMP_CONFIG){
        .max_entities = 16U,
        .history_frames = 64U,
        .max_rewind_s = 0.250,
    });
    expect_to_be_true(lc != 0);

    NET_ID target = {0U, 1U};
    // Record target moving along +X at 10 m/s over 0.50s (50 frames @ 10ms).
    for (u32 f = 0U; f <= 50U; ++f) {
        f64 t = (f64)f * 0.010;
        NET_LAG_POSE pose = {
            .net_id = target,
            .position = {(f32)(10.0 * t), 0.0f, 0.0f},
            .rotation = {0.0f, 0.0f, 0.0f, 1.0f},
            .bounds = {.type = NET_LAG_SHAPE_SPHERE, .radius = 0.5f},
        };
        expect_to_be_true(net_lag_comp_record_frame(lc, f + 1U, t, &pose, 1U));
    }

    f64 now_s = 0.500;
    f64 interp_delay_s = 0.100;
    b8 was_clamped = false;
    f64 rw_time = net_lag_comp_compute_rewind_time(lc, now_s, srv_ep, s2c, interp_delay_s, &was_clamped);
    expect_to_be_false(was_clamped);
    expect_to_be_true(rw_time < now_s - 0.180 && rw_time > now_s - 0.250);

    f32 target_x_at_rw = (f32)(10.0 * rw_time);
    Vector3 origin = {target_x_at_rw, 0.0f, -10.0f};
    Vector3 dir = {0.0f, 0.0f, 1.0f};

    // Shot aimed at rewound position MUST MISS at live timestamp (target is at x=5.0m now).
    NET_LAG_HIT live_hit = {0};
    expect_to_be_false(net_lag_comp_raycast(lc, origin, dir, 30.0f, &(NET_LAG_QUERY_PARAMS){
        .target_time_s = now_s,
        .clamp_to_window = false,
    }, &live_hit));

    // Same shot MUST HIT at the client's lag-compensated timestamp!
    NET_LAG_HIT rw_hit = {0};
    expect_to_be_true(net_lag_comp_raycast(lc, origin, dir, 30.0f, &(NET_LAG_QUERY_PARAMS){
        .target_time_s = rw_time,
        .clamp_to_window = true,
    }, &rw_hit));
    expect_to_be_true(net_id_equals(rw_hit.net_id, target));
    expect_to_be_true(fabsf(rw_hit.hit_point.x - target_x_at_rw) < 0.05f);
    expect_to_be_false(rw_hit.was_clamped);

    // Anti-cheat clamp: requesting 800ms rewind clamps strictly to max_rewind_s (250ms).
    b8 clamped = false;
    f64 clamped_t = net_lag_comp_clamp_rewind_time(lc, now_s, now_s - 0.800, &clamped);
    expect_to_be_true(clamped);
    expect_to_be_true(fabs(clamped_t - 0.250) < 1e-6);

    NET_LAG_POSE sampled = {0};
    expect_to_be_true(net_lag_comp_sample_entity(lc, target, now_s - 0.800, true, &sampled, &clamped));
    expect_to_be_true(clamped);
    expect_to_be_true(fabsf(sampled.position.x - 2.5f) < 0.05f);

    // With clamp_to_window = false, out-of-range query is rejected cleanly.
    expect_to_be_false(net_lag_comp_sample_entity(lc, target, now_s - 0.800, false, &sampled, 0));

    NET_LAG_COMP_STATS stats = {0};
    net_lag_comp_stats(lc, &stats);
    expect_to_be_true(stats.queries_clamped >= 1U);
    expect_to_be_true(stats.queries_out_of_range >= 1U);

    net_lag_comp_destroy(lc);
    ynet_endpoint_destroy(cli_ep);
    ynet_endpoint_destroy(srv_ep);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_lag_comp 120ms RTT and clamp"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 2: All shapes, overlaps, layer/ignore masks & stale/destroyed NET_IDs
// ---------------------------------------------------------------------------

static u8 should_support_all_shapes_overlaps_and_exclude_stale_ids(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_LAG_COMP_CONTEXT* lc = net_lag_comp_create(&(NET_LAG_COMP_CONFIG){
        .max_entities = 16U,
        .history_frames = 16U,
        .max_rewind_s = 0.250,
    });
    expect_to_be_true(lc != 0);

    NET_ID id_sphere = {0U, 1U};
    NET_ID id_aabb = {1U, 1U};
    NET_ID id_cap = {2U, 1U};
    NET_ID id_stale = {3U, 1U};

    NET_LAG_POSE poses[4] = {
        {
            .net_id = id_sphere,
            .position = {0.0f, 0.0f, 0.0f},
            .rotation = {0, 0, 0, 1},
            .bounds = {.type = NET_LAG_SHAPE_SPHERE, .radius = 1.0f, .layer_mask = 0x1U},
        },
        {
            .net_id = id_aabb,
            .position = {5.0f, 0.0f, 0.0f},
            .rotation = {0, 0, 0, 1},
            .bounds = {.type = NET_LAG_SHAPE_AABB, .half_extents = {1.0f, 1.0f, 1.0f}, .layer_mask = 0x2U},
        },
        {
            .net_id = id_cap,
            .position = {10.0f, 0.0f, 0.0f},
            // Rotated 90 deg around Z so capsule lies along X axis from 9.0..11.0!
            .rotation = Quaternion_from_axis_angle((Vector3){0.0f, 0.0f, 1.0f}, Y_HALF_PI, true),
            .bounds = {.type = NET_LAG_SHAPE_CAPSULE, .radius = 0.5f, .half_height = 1.0f, .layer_mask = 0x1U},
        },
        {
            .net_id = id_stale,
            .position = {0.0f, 0.0f, -3.0f},
            .rotation = {0, 0, 0, 1},
            .bounds = {.type = NET_LAG_SHAPE_SPHERE, .radius = 1.0f, .layer_mask = 0x1U},
        },
    };
    expect_to_be_true(net_lag_comp_record_frame(lc, 1U, 0.100, poses, 4U));
    // Destroy id_stale immediately -> must never be hit!
    net_lag_comp_remove_entity(lc, id_stale);

    NET_LAG_HIT hits[4];
    NET_LAG_QUERY_PARAMS qp = {.target_time_s = 0.100, .clamp_to_window = true};

    // Ray down +Z at x=0 hits id_sphere (NOT destroyed id_stale in front of it!).
    NET_LAG_HIT h = {0};
    expect_to_be_true(net_lag_comp_raycast(lc, (Vector3){0, 0, -10}, (Vector3){0, 0, 1}, 20.0f, &qp, &h));
    expect_to_be_true(net_id_equals(h.net_id, id_sphere));

    // Ignore id_sphere -> misses completely.
    qp.ignore_net_id = id_sphere;
    expect_to_be_false(net_lag_comp_raycast(lc, (Vector3){0, 0, -10}, (Vector3){0, 0, 1}, 20.0f, &qp, &h));
    qp.ignore_net_id = NET_ID_INVALID;

    // Layer mask 0x2 hits AABB at x=5.
    qp.layer_mask = 0x2U;
    expect_to_be_true(net_lag_comp_raycast(lc, (Vector3){5, 0, -10}, (Vector3){0, 0, 1}, 20.0f, &qp, &h));
    expect_to_be_true(net_id_equals(h.net_id, id_aabb));
    qp.layer_mask = 0U;

    // Ray hits rotated capsule tip at x=11.0 (would miss if capsule weren't rotated!).
    expect_to_be_true(net_lag_comp_raycast(lc, (Vector3){11.0f, 0, -10}, (Vector3){0, 0, 1}, 20.0f, &qp, &h));
    expect_to_be_true(net_id_equals(h.net_id, id_cap));

    // Sphere overlap covers sphere + rotated capsule? Check individual overlaps cleanly.
    expect_should_be(1U, net_lag_comp_overlap_sphere(lc, (Vector3){5.5f, 0, 0}, 0.5f, &qp, hits, 4U));
    expect_to_be_true(net_id_equals(hits[0].net_id, id_aabb));

    expect_should_be(1U, net_lag_comp_overlap_capsule(lc, (Vector3){9.0f, 0.4f, 0}, (Vector3){9.0f, 0.8f, 0}, 0.2f, &qp, hits, 4U));
    expect_to_be_true(net_id_equals(hits[0].net_id, id_cap));

    expect_should_be(1U, net_lag_comp_overlap_aabb(lc, (Vector3){10.0f, 0.4f, 0}, (Vector3){0.2f, 0.2f, 0.2f}, &qp, hits, 4U));
    expect_to_be_true(net_id_equals(hits[0].net_id, id_cap));

    // Mismatched generation rejected.
    NET_LAG_POSE tmp;
    expect_to_be_false(net_lag_comp_sample_entity(lc, (NET_ID){0U, 99U}, 0.100, true, &tmp, 0));
    expect_to_be_false(net_lag_comp_sample_entity(lc, id_stale, 0.100, true, &tmp, 0));

    net_lag_comp_destroy(lc);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_lag_comp shapes and stale"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 3: Scoped YWORLD rewind (zero-alloc) & bit-exact restore
// ---------------------------------------------------------------------------

static u8 should_rewind_and_restore_yworld_entities_with_zero_allocs(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 621ULL, .max_endpoints = 1U});
    NET_TRANSPORT t = {0};
    u32 idx = 0U;
    expect_to_be_true(net_sim_network_add_endpoint(sim, &idx, &t));
    YNET_ENDPOINT* ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &t, .max_peers = 2U, .accept_incoming = true});
    YWORLD* world = yworld_create(0);
    COMPONENT_DESC desc = COMPONENT_DESC_OF(NLC_POS_COMP);
    COMPONENT_ID cid = yworld_component_register(world, &desc);
    NET_REPL_CONTEXT* repl = net_repl_create(&(NET_REPL_CONFIG){.world = world, .endpoint = ep, .is_server = true, .max_entities = 16U});
    NET_LAG_COMP_CONTEXT* lc = net_lag_comp_create(&(NET_LAG_COMP_CONFIG){.max_entities = 16U, .history_frames = 16U, .max_rewind_s = 0.250, .repl = repl});
    expect_to_be_true(ep && world && cid != COMPONENT_ID_INVALID && repl && lc);

    NLC_POS_COMP p0 = {.position = {0.0f, 0.0f, 0.0f}, .rotation = {0, 0, 0, 1}};
    ENTITY_HANDLE e = yworld_spawn(world, (COMPONENT_VALUE[]){{cid, &p0}}, 1U);
    NET_ID nid = net_repl_spawn(repl, e, ASSET_ID_NONE, YNET_PEER_HANDLE_INVALID);

    NET_LAG_POSE f0 = {.net_id = nid, .position = {0.0f, 0.0f, 0.0f}, .rotation = {0, 0, 0, 1}, .bounds = {.type = NET_LAG_SHAPE_SPHERE, .radius = 1.0f}};
    NET_LAG_POSE f1 = {.net_id = nid, .position = {10.0f, 0.0f, 0.0f}, .rotation = {0, 0, 0, 1}, .bounds = {.type = NET_LAG_SHAPE_SPHERE, .radius = 1.0f}};
    expect_to_be_true(net_lag_comp_record_frame(lc, 1U, 0.000, &f0, 1U));
    expect_to_be_true(net_lag_comp_record_frame(lc, 2U, 0.200, &f1, 1U));

    // Live position is (10, 0, 0).
    NLC_POS_COMP* live = (NLC_POS_COMP*)yworld_get(world, e, cid);
    live->position = (Vector3){10.0f, 2.5f, -3.75f};

    memory_system_lock(true);

    NET_LAG_REWIND_SCOPE scope = {0};
    b8 ok_begin = net_lag_comp_rewind_begin(lc, world, repl, 0.100, true, nlc_test_capture, nlc_test_apply, &cid, &scope);
    f32 rewound_x = live->position.x;
    f32 rewound_y = live->position.y;

    // Non-reentrant check: nested begin must fail safely.
    NET_LAG_REWIND_SCOPE nested = {0};
    b8 ok_nested_rejected = !net_lag_comp_rewind_begin(lc, world, repl, 0.0, true, nlc_test_capture, nlc_test_apply, &cid, &nested);

    net_lag_comp_rewind_end(&scope);
    memory_system_lock(false);

    expect_to_be_true(ok_begin);
    // Inside scope: entity must be interpolated to t=0.100 -> x=5.0!
    expect_to_be_true(fabsf(rewound_x - 5.0f) < 1e-4f);
    expect_to_be_true(fabsf(rewound_y) < 1e-4f);
    expect_to_be_true(ok_nested_rejected);
    // Bit-exact live restore!
    expect_should_be(10.0f, live->position.x);
    expect_should_be(2.5f, live->position.y);
    expect_should_be(-3.75f, live->position.z);

    net_lag_comp_destroy(lc);
    net_repl_destroy(repl);
    yworld_destroy(world);
    ynet_endpoint_destroy(ep);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_lag_comp scoped rewind"));
    return true;
}

void net_lag_comp_register_tests(void) {
    test_manager_register_test(should_hit_rewound_target_from_120ms_rtt_client_and_clamp_max_rewind, "Net Lag Comp: 120ms RTT hit-check & anti-cheat rewind clamp");
    test_manager_register_test(should_support_all_shapes_overlaps_and_exclude_stale_ids, "Net Lag Comp: sphere/AABB/rotated-capsule ray & overlaps, stale ID exclusion");
    test_manager_register_test(should_rewind_and_restore_yworld_entities_with_zero_allocs, "Net Lag Comp: scoped YWORLD rewind & bit-exact zero-alloc restore");
}

#endif  // !YNET_DISABLED
