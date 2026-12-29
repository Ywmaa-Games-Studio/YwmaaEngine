#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yreflect.h>
#include <net/net_replication.h>
#include <net/net_rpc.h>
#include <net/net_transport_sim.h>
#include <net/ybitstream.h>
#include <net/ynet.h>
#include <scene/yworld.h>

#include <string.h>

#ifndef YNET_DISABLED

enum {
    TEST_RPC_MOVE = 1,
    TEST_RPC_CHAT = 2,
    TEST_RPC_FX_BROADCAST = 3,
    TEST_RPC_RAW_PING = 4,
};

typedef struct TEST_MOVE_PARAMS {
    Vector3 dir;
    u32 seq;
} TEST_MOVE_PARAMS;

#define TEST_MOVE_DEFAULT ((TEST_MOVE_PARAMS){0})

YPROPERTY_STRUCT(TEST_MOVE_PARAMS, TEST_MOVE_DEFAULT,
    YPROPERTY_VEC3(TEST_MOVE_PARAMS, dir, YPROP_ALL),
    YPROPERTY_U32(TEST_MOVE_PARAMS, seq, YPROP_ALL));

typedef struct TEST_FX_PARAMS {
    u32 effect_id;
    char label[24];
} TEST_FX_PARAMS;

#define TEST_FX_DEFAULT ((TEST_FX_PARAMS){0})

YPROPERTY_STRUCT(TEST_FX_PARAMS, TEST_FX_DEFAULT,
    YPROPERTY_U32(TEST_FX_PARAMS, effect_id, YPROP_ALL),
    YPROPERTY_STRING(TEST_FX_PARAMS, label, YPROP_ALL));

typedef struct RPC_ACTOR_COMP {
    i32 hp;
} RPC_ACTOR_COMP;

#define RPC_ACTOR_DEFAULT ((RPC_ACTOR_COMP){.hp = 100})

YPROPERTY_STRUCT(RPC_ACTOR_COMP, RPC_ACTOR_DEFAULT,
    YPROPERTY_I32(RPC_ACTOR_COMP, hp, YPROP_ALL));

#define RPC_RECIPE ((ASSET_ID){.hi = 0xCAFE0001ULL, .lo = 0xBEEF0001ULL})

typedef struct RPC_COUNTER {
    u32 calls;
    u32 last_seq;
    u32 last_effect;
    char last_label[24];
    u32 raw_sum;
    ENTITY_HANDLE last_entity;
} RPC_COUNTER;

static void on_move_rpc(
    NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE sender, NET_ID target, ENTITY_HANDLE ent,
    const void* params, u32 size, void* user_data) {
    (void)rpc;
    (void)sender;
    (void)target;
    (void)size;
    RPC_COUNTER* c = (RPC_COUNTER*)user_data;
    const TEST_MOVE_PARAMS* m = (const TEST_MOVE_PARAMS*)params;
    c->calls++;
    c->last_seq = m->seq;
    c->last_entity = ent;
}

static void on_fx_rpc(
    NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE sender, NET_ID target, ENTITY_HANDLE ent,
    const void* params, u32 size, void* user_data) {
    (void)rpc;
    (void)sender;
    (void)target;
    (void)size;
    RPC_COUNTER* c = (RPC_COUNTER*)user_data;
    const TEST_FX_PARAMS* fx = (const TEST_FX_PARAMS*)params;
    c->calls++;
    c->last_effect = fx->effect_id;
    c->last_entity = ent;
    strcpy(c->last_label, fx->label);
}

static void on_raw_ping(
    NET_RPC_CONTEXT* rpc, YNET_PEER_HANDLE sender, NET_ID target, ENTITY_HANDLE ent,
    const void* params, u32 size, void* user_data) {
    (void)rpc;
    (void)sender;
    (void)target;
    (void)ent;
    RPC_COUNTER* c = (RPC_COUNTER*)user_data;
    const u8* bytes = (const u8*)params;
    u32 sum = 0;
    for (u32 i = 0; i < size; ++i) sum += bytes[i];
    c->calls++;
    c->raw_sum = sum;
}

typedef struct RPC_NODE {
    u32 sim_ep;
    NET_TRANSPORT trans;
    YNET_ENDPOINT* ep;
    YWORLD* world;
    COMPONENT_ID actor_comp;
    NET_REPL_CONTEXT* repl;
    NET_RPC_CONTEXT* rpc;
    RPC_COUNTER move_cnt;
    RPC_COUNTER chat_cnt;
    RPC_COUNTER fx_cnt;
    RPC_COUNTER ping_cnt;
} RPC_NODE;

static b8 init_rpc_node(NET_SIM_NETWORK* sim, RPC_NODE* n, b8 is_server) {
    memset(n, 0, sizeof(*n));
    if (!net_sim_network_add_endpoint(sim, &n->sim_ep, &n->trans)) return false;
    n->world = yworld_create(0);
    n->actor_comp = yworld_component_register(n->world, &COMPONENT_DESC_OF(RPC_ACTOR_COMP, .properties = YSTRUCT_OF(RPC_ACTOR_COMP)));
    n->ep = ynet_endpoint_create(&(YNET_CONFIG){
        .transport = &n->trans,
        .max_peers = 8U,
        .accept_incoming = is_server,
        .channels = {.congestion = {.disable_congestion_control = true}},
    });
    n->repl = net_repl_create(&(NET_REPL_CONFIG){
        .world = n->world,
        .endpoint = n->ep,
        .is_server = is_server,
        .max_entities = 16U,
        .max_clients = 8U,
    });
    net_repl_register_all_components(n->repl);
    n->rpc = net_rpc_create(&(NET_RPC_CONFIG){
        .repl = n->repl,
        .max_rpcs = 16U,
        .max_payload_size = 256U,
        .default_max_calls_per_sec = 10.0f,
        .default_burst = 3U,
    });
    if (!n->world || !n->ep || !n->repl || !n->rpc) return false;

    b8 ok = net_rpc_register(n->rpc, &(NET_RPC_DESC){
                .rpc_id = TEST_RPC_MOVE,
                .name = "move",
                .direction = NET_RPC_DIR_CLIENT_TO_SERVER,
                .reliability = NET_RPC_RELIABLE_ORDERED,
                .auth = NET_RPC_AUTH_OWNER_ONLY,
                .params_desc = YSTRUCT_OF(TEST_MOVE_PARAMS),
                .max_calls_per_sec = 10.0f,
                .burst_capacity = 3U,
                .handler = on_move_rpc,
                .user_data = &n->move_cnt,
            }) &&
            net_rpc_register(n->rpc, &(NET_RPC_DESC){
                .rpc_id = TEST_RPC_CHAT,
                .name = "chat",
                .direction = NET_RPC_DIR_CLIENT_TO_SERVER,
                .reliability = NET_RPC_RELIABLE_UNORDERED,
                .auth = NET_RPC_AUTH_ANY_CONNECTED,
                .params_desc = YSTRUCT_OF(TEST_FX_PARAMS),
                .max_calls_per_sec = 10.0f,
                .burst_capacity = 4U,
                .handler = on_fx_rpc,
                .user_data = &n->chat_cnt,
            }) &&
            net_rpc_register(n->rpc, &(NET_RPC_DESC){
                .rpc_id = TEST_RPC_FX_BROADCAST,
                .name = "fx",
                .direction = NET_RPC_DIR_SERVER_TO_CLIENT,
                .reliability = NET_RPC_RELIABLE_ORDERED,
                .params_desc = YSTRUCT_OF(TEST_FX_PARAMS),
                .handler = on_fx_rpc,
                .user_data = &n->fx_cnt,
            }) &&
            net_rpc_register(n->rpc, &(NET_RPC_DESC){
                .rpc_id = TEST_RPC_RAW_PING,
                .name = "raw_ping",
                .direction = NET_RPC_DIR_BOTH,
                .reliability = NET_RPC_UNRELIABLE,
                .auth = NET_RPC_AUTH_ANY_CONNECTED,
                .allow_invalid_net_id = true,
                .max_calls_per_sec = 100.0f,
                .burst_capacity = 16U,
                .handler = on_raw_ping,
                .user_data = &n->ping_cnt,
            });
    return ok;
}

static void destroy_rpc_node(RPC_NODE* n) {
    net_rpc_destroy(n->rpc);
    net_repl_destroy(n->repl);
    ynet_endpoint_destroy(n->ep);
    if (n->world) yworld_destroy(n->world);
    memset(n, 0, sizeof(*n));
}

static void pump_rpc_node(RPC_NODE* n, f64 now_s, YNET_PEER_HANDLE* out_conns, u32* io_count, u32 max_conns) {
    ynet_update(n->ep, now_s);
    YNET_EVENT ev;
    while (ynet_poll_event(n->ep, &ev)) {
        if (ev.type == YNET_EVENT_CONNECTED) {
            net_repl_on_peer_connected(n->repl, ev.peer, now_s);
            if (out_conns && io_count && *io_count < max_conns) out_conns[(*io_count)++] = ev.peer;
        } else if (ev.type == YNET_EVENT_DISCONNECTED) {
            net_rpc_on_peer_disconnected(n->rpc, ev.peer);
            net_repl_on_peer_disconnected(n->repl, ev.peer);
        } else if (ev.type == YNET_EVENT_MESSAGE) {
            if (!net_repl_handle_message(n->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now_s)) {
                net_rpc_handle_message(n->rpc, ev.peer, ev.channel_id, ev.data, ev.data_size, now_s);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Test 1: Typed C2S, S2C broadcast (with exclude), and raw unreliable RPCs
// ---------------------------------------------------------------------------

static u8 should_dispatch_typed_rpcs_across_all_modes(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 601ULL, .max_endpoints = 4U});
    RPC_NODE srv, c1, c2;
    expect_to_be_true(init_rpc_node(sim, &srv, true));
    expect_to_be_true(init_rpc_node(sim, &c1, false));
    expect_to_be_true(init_rpc_node(sim, &c2, false));

    NET_PEER_ID s_on_c1, c1_on_s, s_on_c2, c2_on_s;
    expect_to_be_true(net_sim_network_connect_peers(sim, c1.sim_ep, srv.sim_ep, &s_on_c1, &c1_on_s));
    expect_to_be_true(net_sim_network_connect_peers(sim, c2.sim_ep, srv.sim_ep, &s_on_c2, &c2_on_s));
    NET_SIM_LINK_CONFIG lossy = {.latency_s = 0.020, .packet_loss_chance = 0.10f};
    net_sim_network_set_link_both(sim, c1.sim_ep, srv.sim_ep, &lossy);
    net_sim_network_set_link_both(sim, c2.sim_ep, srv.sim_ep, &lossy);

    f64 now_s = 0.0;
    YNET_PEER_HANDLE h_s_c1, h_s_c2;
    expect_should_be(YNET_OK, ynet_connect(c1.ep, s_on_c1, now_s, &h_s_c1));
    expect_should_be(YNET_OK, ynet_connect(c2.ep, s_on_c2, now_s, &h_s_c2));

    YNET_PEER_HANDLE conns[2] = {YNET_PEER_HANDLE_INVALID, YNET_PEER_HANDLE_INVALID};
    u32 conn_cnt = 0U;
    for (u32 i = 0; i < 80U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&srv, now_s, conns, &conn_cnt, 2U);
        pump_rpc_node(&c1, now_s, 0, 0, 0);
        pump_rpc_node(&c2, now_s, 0, 0, 0);
        if (conn_cnt >= 2U) break;
    }
    YNET_PEER_HANDLE p_c1 = conns[0], p_c2 = conns[1];
    expect_to_be_true(ynet_peer_handle_is_valid(p_c1) && ynet_peer_handle_is_valid(p_c2));

    // Spawn entity owned by client 1.
    RPC_ACTOR_COMP a = {.hp = 100};
    ENTITY_HANDLE se = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
    NET_ID nid = net_repl_spawn(srv.repl, se, RPC_RECIPE, p_c1);

    for (u32 i = 0; i < 60U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&srv, now_s, 0, 0, 0);
        pump_rpc_node(&c1, now_s, 0, 0, 0);
        pump_rpc_node(&c2, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
    }
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(c1.repl, nid)));
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(c2.repl, nid)));

    // Owner sends C2S reliable-ordered move RPC.
    TEST_MOVE_PARAMS mv = {.dir = {1.0f, 0.0f, -1.0f}, .seq = 55U};
    expect_should_be(NET_RPC_OK, net_rpc_call(c1.rpc, h_s_c1, nid, TEST_RPC_MOVE, &mv, sizeof(mv), now_s));
    // Client 2 sends C2S reliable-unordered ANY_CONNECTED chat RPC.
    TEST_FX_PARAMS ch = {.effect_id = 9U, .label = "hello"};
    expect_should_be(NET_RPC_OK, net_rpc_call(c2.rpc, h_s_c2, nid, TEST_RPC_CHAT, &ch, sizeof(ch), now_s));
    // Server broadcasts FX excluding p_c1 (only c2 must receive).
    TEST_FX_PARAMS fx = {.effect_id = 777U, .label = "boom"};
    expect_should_be(1U, net_rpc_broadcast(srv.rpc, nid, TEST_RPC_FX_BROADCAST, &fx, sizeof(fx), p_c1, now_s));

    // Switch to clean link for unreliable ping check.
    NET_SIM_LINK_CONFIG clean = {.latency_s = 0.010, .packet_loss_chance = 0.0f};
    net_sim_network_set_link_both(sim, c1.sim_ep, srv.sim_ep, &clean);
    net_sim_network_set_link_both(sim, c2.sim_ep, srv.sim_ep, &clean);
    u8 raw[4] = {1, 2, 3, 4};
    expect_should_be(NET_RPC_OK, net_rpc_call(c1.rpc, h_s_c1, NET_ID_INVALID, TEST_RPC_RAW_PING, raw, sizeof(raw), now_s));

    for (u32 i = 0; i < 60U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&srv, now_s, 0, 0, 0);
        pump_rpc_node(&c1, now_s, 0, 0, 0);
        pump_rpc_node(&c2, now_s, 0, 0, 0);
    }

    expect_should_be(1U, srv.move_cnt.calls);
    expect_should_be(55U, srv.move_cnt.last_seq);
    expect_to_be_true(entity_handle_equals(se, srv.move_cnt.last_entity));
    expect_should_be(1U, srv.chat_cnt.calls);
    expect_should_be(0, strcmp("hello", srv.chat_cnt.last_label));
    expect_should_be(0U, c1.fx_cnt.calls);  // Excluded!
    expect_should_be(1U, c2.fx_cnt.calls);
    expect_should_be(777U, c2.fx_cnt.last_effect);
    expect_should_be(0, strcmp("boom", c2.fx_cnt.last_label));
    expect_should_be(1U, srv.ping_cnt.calls);
    expect_should_be(10U, srv.ping_cnt.raw_sum);

    destroy_rpc_node(&c2);
    destroy_rpc_node(&c1);
    destroy_rpc_node(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_rpc modes"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 2: Security — stale NET_ID, ownership, rate limits & malformed payloads
// ---------------------------------------------------------------------------

static u8 build_raw_rpc_pkt(u8* out, u32 cap, u32 rpc_id, NET_ID target, const void* payload, u32 payload_len) {
    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, out, cap)) return 0;
    if (!ybitstream_write_u8(&bs, NET_RPC_MSG_CALL) ||
        !ybitstream_write_varuint32(&bs, rpc_id) ||
        !ybitstream_write_varuint32(&bs, target.index) ||
        !ybitstream_write_varuint32(&bs, target.generation) ||
        !ybitstream_write_varuint32(&bs, payload_len) ||
        !ybitstream_align_byte(&bs)) return 0;
    if (payload_len > 0 && !ybitstream_write_bytes(&bs, payload, payload_len)) return 0;
    return (u8)ybitstream_bytes_used(&bs);
}

static u8 should_enforce_rpc_security_invariants(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 602ULL, .max_endpoints = 4U});
    RPC_NODE srv, c1, c2;
    expect_to_be_true(init_rpc_node(sim, &srv, true));
    expect_to_be_true(init_rpc_node(sim, &c1, false));
    expect_to_be_true(init_rpc_node(sim, &c2, false));

    NET_PEER_ID s_on_c1, c1_on_s, s_on_c2, c2_on_s;
    expect_to_be_true(net_sim_network_connect_peers(sim, c1.sim_ep, srv.sim_ep, &s_on_c1, &c1_on_s));
    expect_to_be_true(net_sim_network_connect_peers(sim, c2.sim_ep, srv.sim_ep, &s_on_c2, &c2_on_s));

    f64 now_s = 1.0;
    YNET_PEER_HANDLE h_s_c1, h_s_c2;
    expect_should_be(YNET_OK, ynet_connect(c1.ep, s_on_c1, now_s, &h_s_c1));
    expect_should_be(YNET_OK, ynet_connect(c2.ep, s_on_c2, now_s, &h_s_c2));

    YNET_PEER_HANDLE conns[2] = {YNET_PEER_HANDLE_INVALID, YNET_PEER_HANDLE_INVALID};
    u32 conn_cnt = 0U;
    for (u32 i = 0; i < 40U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&srv, now_s, conns, &conn_cnt, 2U);
        pump_rpc_node(&c1, now_s, 0, 0, 0);
        pump_rpc_node(&c2, now_s, 0, 0, 0);
        if (conn_cnt >= 2U) break;
    }
    YNET_PEER_HANDLE p_c1 = conns[0], p_c2 = conns[1];

    RPC_ACTOR_COMP a = {.hp = 100};
    ENTITY_HANDLE se = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
    NET_ID nid_owned_by_c1 = net_repl_spawn(srv.repl, se, RPC_RECIPE, p_c1);

    // Encode one valid TEST_MOVE_PARAMS payload.
    u8 pbuf[64], pkt[128];
    YBITSTREAM pbs;
    TEST_MOVE_PARAMS mv = {.dir = {1.0f, 2.0f, 3.0f}, .seq = 1U};
    expect_to_be_true(ybitstream_writer_init(&pbs, pbuf, sizeof(pbuf)));
    expect_to_be_true(net_reflect_write_struct(&pbs, YSTRUCT_OF(TEST_MOVE_PARAMS), &mv, false, srv.repl));
    u32 plen = ybitstream_bytes_used(&pbs);

    // 1. Unauthorized ownership check: c2 tries to call OWNER_ONLY RPC on c1's entity.
    u32 pkt_len = build_raw_rpc_pkt(pkt, sizeof(pkt), TEST_RPC_MOVE, nid_owned_by_c1, pbuf, plen);
    expect_to_be_true(pkt_len > 0U);
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c2, 2, pkt, pkt_len, now_s));
    expect_should_be(0U, srv.move_cnt.calls);

    // 2. Owner calls 5 times immediately (burst_capacity=3): first 3 succeed, 2 rate-limited.
    for (u32 i = 0; i < 5U; ++i) {
        expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, pkt_len, now_s));
    }
    expect_should_be(3U, srv.move_cnt.calls);

    // After 0.2s at 10 calls/sec, 2 tokens refill -> 2 succeed.
    now_s += 0.21;
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, pkt_len, now_s));
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, pkt_len, now_s));
    expect_should_be(5U, srv.move_cnt.calls);

    // 3. Stale NET_ID rejection after despawn + slot reuse with bumped generation.
    now_s += 1.0;
    expect_to_be_true(net_repl_despawn(srv.repl, nid_owned_by_c1));
    ENTITY_HANDLE se2 = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
    NET_ID nid_reused = net_repl_spawn(srv.repl, se2, RPC_RECIPE, p_c1);
    expect_should_be(nid_owned_by_c1.index, nid_reused.index);
    expect_to_be_true(nid_reused.generation > nid_owned_by_c1.generation);
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, pkt_len, now_s));
    expect_should_be(5U, srv.move_cnt.calls);  // Rejected!

    // 4. Unknown RPC, wrong direction, and malformed/truncated payloads.
    u32 unk_len = build_raw_rpc_pkt(pkt, sizeof(pkt), 999U, nid_reused, 0, 0);
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, unk_len, now_s));
    u32 dir_len = build_raw_rpc_pkt(pkt, sizeof(pkt), TEST_RPC_FX_BROADCAST, nid_reused, 0, 0);
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, pkt, dir_len, now_s));
    u8 trunc[3] = {NET_RPC_MSG_CALL, 1, 0};
    expect_to_be_true(net_rpc_handle_message(srv.rpc, p_c1, 2, trunc, sizeof(trunc), now_s));
    u8 bad_tag[2] = {0x77, 0};
    expect_to_be_false(net_rpc_handle_message(srv.rpc, p_c1, 2, bad_tag, sizeof(bad_tag), now_s));

    NET_RPC_STATS st = {0};
    net_rpc_stats(srv.rpc, &st);
    expect_should_be(5U, st.rpcs_dispatched);
    expect_should_be(1U, st.rejected_unauthorized);
    expect_should_be(2U, st.rejected_rate_limited);
    expect_should_be(1U, st.rejected_stale_net_id);
    expect_should_be(1U, st.rejected_unknown_rpc);
    expect_should_be(1U, st.rejected_wrong_direction);
    expect_should_be(1U, st.rejected_malformed);

    destroy_rpc_node(&c2);
    destroy_rpc_node(&c1);
    destroy_rpc_node(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_rpc security"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 3: Zero steady-state allocations under memory_system_lock & multi-world
// ---------------------------------------------------------------------------

static u8 should_run_rpcs_zero_alloc_across_multiple_worlds(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 603ULL, .max_endpoints = 4U});
    RPC_NODE sa, ca, sb, cb;
    expect_to_be_true(init_rpc_node(sim, &sa, true));
    expect_to_be_true(init_rpc_node(sim, &ca, false));
    expect_to_be_true(init_rpc_node(sim, &sb, true));
    expect_to_be_true(init_rpc_node(sim, &cb, false));

    NET_PEER_ID sa_on_ca, ca_on_sa, sb_on_cb, cb_on_sb;
    expect_to_be_true(net_sim_network_connect_peers(sim, ca.sim_ep, sa.sim_ep, &sa_on_ca, &ca_on_sa));
    expect_to_be_true(net_sim_network_connect_peers(sim, cb.sim_ep, sb.sim_ep, &sb_on_cb, &cb_on_sb));

    f64 now_s = 0.0;
    YNET_PEER_HANDLE ha, hb;
    expect_should_be(YNET_OK, ynet_connect(ca.ep, sa_on_ca, now_s, &ha));
    expect_should_be(YNET_OK, ynet_connect(cb.ep, sb_on_cb, now_s, &hb));
    for (u32 i = 0; i < 30U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&sa, now_s, 0, 0, 0);
        pump_rpc_node(&ca, now_s, 0, 0, 0);
        pump_rpc_node(&sb, now_s, 0, 0, 0);
        pump_rpc_node(&cb, now_s, 0, 0, 0);
    }

    memory_system_lock(true);
    for (u32 i = 0; i < 40U; ++i) {
        now_s += 0.05;
        net_sim_network_set_time(sim, now_s);
        u8 pa[2] = {1, 2}, pb[2] = {5, 6};
        net_rpc_call(ca.rpc, ha, NET_ID_INVALID, TEST_RPC_RAW_PING, pa, sizeof(pa), now_s);
        net_rpc_call(cb.rpc, hb, NET_ID_INVALID, TEST_RPC_RAW_PING, pb, sizeof(pb), now_s);
        pump_rpc_node(&sa, now_s, 0, 0, 0);
        pump_rpc_node(&ca, now_s, 0, 0, 0);
        pump_rpc_node(&sb, now_s, 0, 0, 0);
        pump_rpc_node(&cb, now_s, 0, 0, 0);
    }
    // Drain final packets while heap remains locked.
    for (u32 i = 0; i < 5U; ++i) {
        now_s += 0.05;
        net_sim_network_set_time(sim, now_s);
        pump_rpc_node(&sa, now_s, 0, 0, 0);
        pump_rpc_node(&ca, now_s, 0, 0, 0);
        pump_rpc_node(&sb, now_s, 0, 0, 0);
        pump_rpc_node(&cb, now_s, 0, 0, 0);
    }
    memory_system_lock(false);

    expect_should_be(40U, sa.ping_cnt.calls);
    expect_should_be(3U, sa.ping_cnt.raw_sum);
    expect_should_be(40U, sb.ping_cnt.calls);
    expect_should_be(11U, sb.ping_cnt.raw_sum);

    destroy_rpc_node(&cb);
    destroy_rpc_node(&sb);
    destroy_rpc_node(&ca);
    destroy_rpc_node(&sa);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_rpc zero alloc multi-world"));
    return true;
}

void net_rpc_register_tests(void) {
    test_manager_register_test(should_dispatch_typed_rpcs_across_all_modes, "Net RPC: typed C2S/S2C/broadcast/raw RPCs across reliability modes");
    test_manager_register_test(should_enforce_rpc_security_invariants, "Net RPC: stale NET_ID, ownership, rate-limit, and malformed rejection");
    test_manager_register_test(should_run_rpcs_zero_alloc_across_multiple_worlds, "Net RPC: zero steady-state allocations and multi-world isolation");
}

#endif  // !YNET_DISABLED
