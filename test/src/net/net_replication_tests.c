#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <net/net_replication.h>
#include <net/net_transport_sim.h>
#include <net/ybitstream.h>
#include <net/ynet.h>
#include <scene/yworld.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef YNET_DISABLED

// ---------------------------------------------------------------------------
// Test reflected components
// ---------------------------------------------------------------------------

typedef enum TEST_TEAM {
    TEST_TEAM_NONE = 0,
    TEST_TEAM_RED = 1,
    TEST_TEAM_BLUE = 2,
} TEST_TEAM;

static const YENUM_VALUE team_enum_values[] = {
    YENUM("none", TEST_TEAM_NONE),
    YENUM("red", TEST_TEAM_RED),
    YENUM("blue", TEST_TEAM_BLUE),
};

static const YENUM_VALUE state_flag_values[] = {
    YENUM("alive", 1),
    YENUM("shield", 2),
    YENUM("sprint", 4),
};

typedef struct TEST_NESTED_STATS {
    i32 armor;
    u32 internal_cache;  // Not YPROP_NETWORK
} TEST_NESTED_STATS;

#define TEST_NESTED_STATS_DEFAULT ((TEST_NESTED_STATS){.armor = 10, .internal_cache = 0})

YPROPERTY_STRUCT(TEST_NESTED_STATS, TEST_NESTED_STATS_DEFAULT,
    YPROPERTY_I32(TEST_NESTED_STATS, armor, YPROP_ALL),
    YPROPERTY_U32(TEST_NESTED_STATS, internal_cache, YPROP_INSPECT));

typedef struct REPL_ACTOR_COMP {
    Vector3 position;
    Quaternion rotation;
    i32 health;
    u32 score;
    b8 active;
    TEST_TEAM team;
    u32 flags;
    char label[24];
    ASSET_ID item_asset;
    ENTITY_HANDLE target;
    TEST_NESTED_STATS stats;
    YLIST(i32, 4) history;
    u32 server_secret;  // YPROP_INSPECT only: must NEVER cross the wire
} REPL_ACTOR_COMP;

#define REPL_ACTOR_DEFAULT ((REPL_ACTOR_COMP){ \
    .position = {0.0f, 0.0f, 0.0f},            \
    .rotation = {0.0f, 0.0f, 0.0f, 1.0f},      \
    .health = 100,                             \
    .score = 0,                                \
    .active = true,                            \
    .team = TEST_TEAM_NONE,                    \
    .flags = 0,                                \
    .label = "actor",                          \
    .item_asset = {0, 0},                      \
    .target = {0, 0},                          \
    .stats = TEST_NESTED_STATS_DEFAULT,        \
    .history = {0},                            \
    .server_secret = 0,                        \
})

YPROPERTY_STRUCT(REPL_ACTOR_COMP, REPL_ACTOR_DEFAULT,
    YPROPERTY_VEC3(REPL_ACTOR_COMP, position, YPROP_ALL),
    YPROPERTY_QUAT(REPL_ACTOR_COMP, rotation, YPROP_ALL),
    YPROPERTY_I32(REPL_ACTOR_COMP, health, YPROP_ALL),
    YPROPERTY_U32(REPL_ACTOR_COMP, score, YPROP_ALL),
    YPROPERTY_BOOL(REPL_ACTOR_COMP, active, YPROP_ALL),
    YPROPERTY_ENUM(REPL_ACTOR_COMP, team, team_enum_values, YPROP_ALL),
    YPROPERTY_FLAGS(REPL_ACTOR_COMP, flags, state_flag_values, YPROP_ALL),
    YPROPERTY_STRING(REPL_ACTOR_COMP, label, YPROP_ALL),
    YPROPERTY_ASSET_ID(REPL_ACTOR_COMP, item_asset, YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(REPL_ACTOR_COMP, target, YPROP_ALL),
    YPROPERTY_NESTED(REPL_ACTOR_COMP, stats, TEST_NESTED_STATS, YPROP_ALL),
    YPROPERTY_LIST(REPL_ACTOR_COMP, history, YPROPERTY_I32(REPL_ACTOR_COMP, history.items[0], 0), YPROP_ALL),
    YPROPERTY_U32(REPL_ACTOR_COMP, server_secret, YPROP_INSPECT));

typedef struct REPL_TAG_COMP {
    f32 energy;
    f64 precise_time;
    Vector2 uv;
    Vector4 weights;
    Color tint;
    yname tag_name;
    u64 big_id;
    i64 signed_delta;
    u32 fixed_arr[3];
} REPL_TAG_COMP;

#define REPL_TAG_DEFAULT ((REPL_TAG_COMP){0})

YPROPERTY_STRUCT(REPL_TAG_COMP, REPL_TAG_DEFAULT,
    YPROPERTY_F32(REPL_TAG_COMP, energy, YPROP_ALL),
    YPROPERTY_F64(REPL_TAG_COMP, precise_time, YPROP_ALL),
    YPROPERTY_VEC2(REPL_TAG_COMP, uv, YPROP_ALL),
    YPROPERTY_VEC4(REPL_TAG_COMP, weights, YPROP_ALL),
    YPROPERTY_COLOR(REPL_TAG_COMP, tint, YPROP_ALL),
    YPROPERTY_YNAME(REPL_TAG_COMP, tag_name, YPROP_ALL),
    YPROPERTY_U64(REPL_TAG_COMP, big_id, YPROP_ALL),
    YPROPERTY_I64(REPL_TAG_COMP, signed_delta, YPROP_ALL),
    YPROPERTY_ARRAY(REPL_TAG_COMP, fixed_arr, YPROPERTY_U32(REPL_TAG_COMP, fixed_arr[0], 0), YPROP_ALL));

typedef struct SERVER_ONLY_COMP {
    u32 internal_id;
} SERVER_ONLY_COMP;

#define SERVER_ONLY_DEFAULT ((SERVER_ONLY_COMP){0})

YPROPERTY_STRUCT(SERVER_ONLY_COMP, SERVER_ONLY_DEFAULT,
    YPROPERTY_U32(SERVER_ONLY_COMP, internal_id, YPROP_INSPECT));

#define RECIPE_HERO ((ASSET_ID){.hi = 0x1111222233334444ULL, .lo = 0x5555666677778888ULL})
#define RECIPE_CRATE ((ASSET_ID){.hi = 0xAAAABBBBCCCCDDDDULL, .lo = 0x0102030405060708ULL})

typedef struct RECIPE_TRACKER {
    u32 spawns;
    u32 despawns;
    u32 owned_spawns;
    ASSET_ID last_recipe;
} RECIPE_TRACKER;

static ENTITY_HANDLE test_on_recipe_spawn(YWORLD* world, NET_ID net_id, ASSET_ID recipe_id, b8 is_locally_owned, void* user_data) {
    (void)net_id;
    RECIPE_TRACKER* tr = (RECIPE_TRACKER*)user_data;
    tr->spawns++;
    if (is_locally_owned) tr->owned_spawns++;
    tr->last_recipe = recipe_id;
    return yworld_spawn(world, 0, 0);
}

static void test_on_recipe_despawn(YWORLD* world, NET_ID net_id, ENTITY_HANDLE entity, ASSET_ID recipe_id, void* user_data) {
    (void)net_id;
    (void)recipe_id;
    RECIPE_TRACKER* tr = (RECIPE_TRACKER*)user_data;
    tr->despawns++;
    yworld_despawn(world, entity);
}

static b8 vec3_near(Vector3 a, Vector3 b, f32 eps) {
    return fabsf(a.x - b.x) <= eps && fabsf(a.y - b.y) <= eps && fabsf(a.z - b.z) <= eps;
}

static b8 quat_angle_near(Quaternion a, Quaternion b, f32 max_cos_err) {
    f32 dot = fabsf(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    return dot >= 1.0f - max_cos_err;
}

static void pump_endpoint_to_repl(YNET_ENDPOINT* ep, NET_REPL_CONTEXT* repl, f64 now_s, YNET_PEER_HANDLE* out_connected_peers, u32* io_conn_count, u32 max_conn) {
    ynet_update(ep, now_s);
    YNET_EVENT ev;
    while (ynet_poll_event(ep, &ev)) {
        if (ev.type == YNET_EVENT_CONNECTED) {
            net_repl_on_peer_connected(repl, ev.peer, now_s);
            if (out_connected_peers && io_conn_count && *io_conn_count < max_conn) {
                out_connected_peers[(*io_conn_count)++] = ev.peer;
            }
        } else if (ev.type == YNET_EVENT_DISCONNECTED) {
            net_repl_on_peer_disconnected(repl, ev.peer);
        } else if (ev.type == YNET_EVENT_MESSAGE) {
            net_repl_handle_message(repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now_s);
        }
    }
}

typedef struct SIM_PEER {
    u32 sim_ep;
    NET_TRANSPORT trans;
    YNET_ENDPOINT* ep;
    YWORLD* world;
    COMPONENT_ID actor_comp;
    COMPONENT_ID tag_comp;
    NET_REPL_CONTEXT* repl;
    YNET_PEER_HANDLE remote_peer;
    RECIPE_TRACKER recipes;
} SIM_PEER;

static b8 init_sim_peer(
    NET_SIM_NETWORK* sim,
    SIM_PEER* p,
    b8 is_server,
    b8 register_reversed,
    u32 max_entities,
    u32 max_snapshot_bytes) {
    memset(p, 0, sizeof(*p));
    if (!net_sim_network_add_endpoint(sim, &p->sim_ep, &p->trans)) return false;
    p->world = yworld_create(0);
    if (!p->world) return false;

    if (register_reversed) {
        p->tag_comp = yworld_component_register(p->world, &COMPONENT_DESC_OF(REPL_TAG_COMP, .properties = YSTRUCT_OF(REPL_TAG_COMP)));
        p->actor_comp = yworld_component_register(p->world, &COMPONENT_DESC_OF(REPL_ACTOR_COMP, .properties = YSTRUCT_OF(REPL_ACTOR_COMP)));
    } else {
        p->actor_comp = yworld_component_register(p->world, &COMPONENT_DESC_OF(REPL_ACTOR_COMP, .properties = YSTRUCT_OF(REPL_ACTOR_COMP)));
        p->tag_comp = yworld_component_register(p->world, &COMPONENT_DESC_OF(REPL_TAG_COMP, .properties = YSTRUCT_OF(REPL_TAG_COMP)));
    }
    yworld_component_register(p->world, &COMPONENT_DESC_OF(SERVER_ONLY_COMP, .properties = YSTRUCT_OF(SERVER_ONLY_COMP)));

    p->ep = ynet_endpoint_create(&(YNET_CONFIG){
        .transport = &p->trans,
        .max_peers = 8U,
        .accept_incoming = is_server,
        .channels = {.congestion = {.disable_congestion_control = true}},
    });
    if (!p->ep) return false;

    p->repl = net_repl_create(&(NET_REPL_CONFIG){
        .world = p->world,
        .endpoint = p->ep,
        .is_server = is_server,
        .max_entities = max_entities,
        .max_clients = 8U,
        .max_snapshot_bytes = max_snapshot_bytes,
        .on_recipe_spawn = is_server ? 0 : test_on_recipe_spawn,
        .on_recipe_despawn = is_server ? 0 : test_on_recipe_despawn,
        .user_data = &p->recipes,
    });
    if (!p->repl) return false;
    if (is_server) {
        u32 registered = net_repl_register_all_components(p->repl);
        if (registered != 2U) return false;  // SERVER_ONLY_COMP must be skipped.
    }
    return true;
}

static void destroy_sim_peer(SIM_PEER* p) {
    net_repl_destroy(p->repl);
    ynet_endpoint_destroy(p->ep);
    if (p->world) yworld_destroy(p->world);
    memset(p, 0, sizeof(*p));
}

// ---------------------------------------------------------------------------
// Test 1: Generational NET_ID mapping & full yreflect codec round-trip
// ---------------------------------------------------------------------------

static u8 should_map_generational_net_ids_and_reflect_all_types(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 101ULL, .max_endpoints = 2U});
    expect_to_be_true(sim != 0);

    SIM_PEER srv = {0};
    expect_to_be_true(init_sim_peer(sim, &srv, true, false, 8U, 0U));

    ENTITY_HANDLE e0 = yworld_spawn(srv.world, 0, 0);
    ENTITY_HANDLE e1 = yworld_spawn(srv.world, 0, 0);
    NET_ID n0 = net_repl_spawn(srv.world ? srv.repl : 0, e0, RECIPE_HERO, YNET_PEER_HANDLE_INVALID);
    NET_ID n1 = net_repl_spawn(srv.repl, e1, RECIPE_CRATE, YNET_PEER_HANDLE_INVALID);
    expect_to_be_true(net_id_is_valid(n0) && net_id_is_valid(n1));
    expect_to_be_true(!net_id_equals(n0, n1));
    expect_to_be_true(entity_handle_equals(e0, net_repl_resolve(srv.repl, n0)));
    expect_to_be_true(net_id_equals(n0, net_repl_find_net_id(srv.repl, e0)));
    expect_to_be_true(asset_id_equal(RECIPE_HERO, net_repl_get_recipe(srv.repl, n0)));

    // Despawn n0 and reuse slot -> generation must bump and old n0 must be rejected.
    expect_to_be_true(net_repl_despawn(srv.repl, n0));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(srv.repl, n0)));
    expect_to_be_false(net_repl_despawn(srv.repl, n0));

    ENTITY_HANDLE e2 = yworld_spawn(srv.world, 0, 0);
    NET_ID n2 = net_repl_spawn(srv.repl, e2, RECIPE_CRATE, YNET_PEER_HANDLE_INVALID);
    expect_should_be(n0.index, n2.index);
    expect_to_be_true(n2.generation > n0.generation);
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(srv.repl, n0)));
    expect_to_be_true(entity_handle_equals(e2, net_repl_resolve(srv.repl, n2)));

    // Verify full yreflect bitstream round-trip (including YPROP_NETWORK filtering & ENTITY_HANDLE -> NET_ID).
    REPL_ACTOR_COMP src = REPL_ACTOR_DEFAULT;
    src.position = (Vector3){12.5f, -3.25f, 99.0f};
    src.rotation = (Quaternion){0.0f, 0.70710678f, 0.0f, 0.70710678f};
    src.health = 77;
    src.score = 12345U;
    src.active = false;
    src.team = TEST_TEAM_BLUE;
    src.flags = 5U;
    strcpy(src.label, "knight-1");
    src.item_asset = RECIPE_HERO;
    src.target = e1;
    src.stats.armor = 55;
    src.stats.internal_cache = 0xDEADBEEFU;
    src.history.count = 3U;
    src.history.items[0] = -10;
    src.history.items[1] = 0;
    src.history.items[2] = 42;
    src.server_secret = 0xBADCAFEU;

    u8 buf[256];
    YBITSTREAM ws, rs;
    expect_to_be_true(ybitstream_writer_init(&ws, buf, sizeof(buf)));
    expect_to_be_true(net_reflect_write_struct(&ws, YSTRUCT_OF(REPL_ACTOR_COMP), &src, true, srv.repl));

    REPL_ACTOR_COMP dst = REPL_ACTOR_DEFAULT;
    dst.server_secret = 0x11111111U;
    dst.stats.internal_cache = 0x22222222U;
    expect_to_be_true(ybitstream_reader_init_bits(&rs, buf, ybitstream_bits_used(&ws)));
    expect_to_be_true(net_reflect_read_struct(&rs, YSTRUCT_OF(REPL_ACTOR_COMP), &dst, true, srv.repl));

    expect_to_be_true(vec3_near(src.position, dst.position, 0.0f));
    expect_should_be(src.health, dst.health);
    expect_should_be(src.score, dst.score);
    expect_should_be(src.active, dst.active);
    expect_should_be(src.team, dst.team);
    expect_should_be(src.flags, dst.flags);
    expect_should_be(0, strcmp(src.label, dst.label));
    expect_to_be_true(asset_id_equal(src.item_asset, dst.item_asset));
    expect_to_be_true(entity_handle_equals(src.target, dst.target));
    expect_should_be(src.stats.armor, dst.stats.armor);
    expect_should_be(0x22222222U, dst.stats.internal_cache);
    expect_should_be(0x11111111U, dst.server_secret);
    expect_should_be(3U, dst.history.count);
    expect_should_be(-10, dst.history.items[0]);
    expect_should_be(42, dst.history.items[2]);

    // Also test REPL_TAG_COMP (f32, f64, vec2, vec4, color, yname, u64, i64, fixed array).
    REPL_TAG_COMP tsrc = {
        .energy = 3.5f,
        .precise_time = 123456.789,
        .uv = {0.25f, 0.75f},
        .weights = {0.1f, 0.2f, 0.3f, 0.4f},
        .tint = {1.0f, 0.5f, 0.25f, 1.0f},
        .tag_name = yname_create("net.repl.test"),
        .big_id = 0x0123456789ABCDEFULL,
        .signed_delta = -9876543210LL,
        .fixed_arr = {7U, 88U, 999U},
    };
    REPL_TAG_COMP td = REPL_TAG_DEFAULT;
    expect_to_be_true(ybitstream_writer_init(&ws, buf, sizeof(buf)));
    expect_to_be_true(net_reflect_write_struct(&ws, YSTRUCT_OF(REPL_TAG_COMP), &tsrc, true, srv.repl));
    expect_to_be_true(ybitstream_reader_init_bits(&rs, buf, ybitstream_bits_used(&ws)));
    expect_to_be_true(net_reflect_read_struct(&rs, YSTRUCT_OF(REPL_TAG_COMP), &td, true, srv.repl));
    expect_to_be_true(ystruct_equals(YSTRUCT_OF(REPL_TAG_COMP), &tsrc, &td));

    destroy_sim_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_repl mapping"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 2: Two clients + headless server under 10% simulated packet loss
// ---------------------------------------------------------------------------

static u8 should_converge_two_clients_under_10pct_loss(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){
        .seed = 2026122905ULL,
        .max_endpoints = 4U,
        .max_inflight_packets = 1024U,
        .rx_queue_capacity = 256U,
        .max_packet_size = 1200U,
    });
    expect_to_be_true(sim != 0);

    SIM_PEER srv, c1, c2;
    expect_to_be_true(init_sim_peer(sim, &srv, true, false, 32U, 0U));
    expect_to_be_true(init_sim_peer(sim, &c1, false, false, 32U, 0U));
    expect_to_be_true(init_sim_peer(sim, &c2, false, true, 32U, 0U));  // Reversed component registration order!

    NET_PEER_ID srv_on_c1, c1_on_srv, srv_on_c2, c2_on_srv;
    expect_to_be_true(net_sim_network_connect_peers(sim, c1.sim_ep, srv.sim_ep, &srv_on_c1, &c1_on_srv));
    expect_to_be_true(net_sim_network_connect_peers(sim, c2.sim_ep, srv.sim_ep, &srv_on_c2, &c2_on_srv));

    // Apply 30ms latency + 10% simulated packet loss on both client links.
    NET_SIM_LINK_CONFIG lossy = {.latency_s = 0.030, .packet_loss_chance = 0.10f};
    net_sim_network_set_link_both(sim, c1.sim_ep, srv.sim_ep, &lossy);
    net_sim_network_set_link_both(sim, c2.sim_ep, srv.sim_ep, &lossy);

    f64 now_s = 0.0;
    YNET_PEER_HANDLE h_srv_c1 = YNET_PEER_HANDLE_INVALID;
    YNET_PEER_HANDLE h_srv_c2 = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(c1.ep, srv_on_c1, now_s, &h_srv_c1));
    expect_should_be(YNET_OK, ynet_connect(c2.ep, srv_on_c2, now_s, &h_srv_c2));

    YNET_PEER_HANDLE connected_srv_peers[2] = {YNET_PEER_HANDLE_INVALID, YNET_PEER_HANDLE_INVALID};
    u32 connected_count = 0U;

    // Wait for both handshakes under 10% loss.
    for (u32 i = 0; i < 120U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, connected_srv_peers, &connected_count, 2U);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c2.ep, c2.repl, now_s, 0, 0, 0);
        if (connected_count >= 2U) break;
    }
    YNET_PEER_HANDLE c1_handle_on_srv = connected_srv_peers[0];
    YNET_PEER_HANDLE c2_handle_on_srv = connected_srv_peers[1];
    expect_to_be_true(ynet_peer_handle_is_valid(c1_handle_on_srv) && ynet_peer_handle_is_valid(c2_handle_on_srv));

    // Quantize positions cleanly on all contexts to verify delta + quantization bandwidth savings.
    NET_PROP_QUANT pos_q = {
        .mode = NET_QUANT_VEC3,
        .min_v = {-100.0f, -50.0f, -100.0f},
        .max_v = {100.0f, 50.0f, 100.0f},
        .bits = 16U,
    };
    expect_to_be_true(net_repl_set_field_quantization(srv.repl, srv.actor_comp, "position", &pos_q));
    expect_to_be_true(net_repl_register_component(c1.repl, c1.actor_comp));
    expect_to_be_true(net_repl_register_component(c2.repl, c2.actor_comp));
    expect_to_be_true(net_repl_set_field_quantization(c1.repl, c1.actor_comp, "position", &pos_q));
    expect_to_be_true(net_repl_set_field_quantization(c2.repl, c2.actor_comp, "position", &pos_q));

    // Spawn 6 entities with distinct recipes and owners.
    ENTITY_HANDLE s_ents[6];
    NET_ID nids[6];
    for (u32 i = 0; i < 6U; ++i) {
        REPL_ACTOR_COMP a = REPL_ACTOR_DEFAULT;
        a.position = (Vector3){(f32)i * 2.0f, 1.0f, -(f32)i};
        a.health = 100;
        a.team = (i % 2U == 0U) ? TEST_TEAM_RED : TEST_TEAM_BLUE;
        a.server_secret = 9000U + i;
        snprintf(a.label, sizeof(a.label), "unit-%u", i);
        s_ents[i] = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
        YNET_PEER_HANDLE owner = (i == 0U) ? c1_handle_on_srv : (i == 1U ? c2_handle_on_srv : YNET_PEER_HANDLE_INVALID);
        nids[i] = net_repl_spawn(srv.repl, s_ents[i], (i % 2U == 0U) ? RECIPE_HERO : RECIPE_CRATE, owner);
        expect_to_be_true(net_id_is_valid(nids[i]));
    }

    // Mutate entities over 120 ticks under 10% packet loss; despawn 2 entities and spawn replacements mid-run.
    NET_ID replacement_nids[2] = {NET_ID_INVALID, NET_ID_INVALID};
    ENTITY_HANDLE replacement_ents[2] = {ENTITY_HANDLE_INVALID, ENTITY_HANDLE_INVALID};
    for (u32 t = 0; t < 120U; ++t) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c2.ep, c2.repl, now_s, 0, 0, 0);

        if (t == 50U) {
            expect_to_be_true(net_repl_despawn(srv.repl, nids[2]));
            yworld_despawn(srv.world, s_ents[2]);
            expect_to_be_true(net_repl_despawn(srv.repl, nids[3]));
            yworld_despawn(srv.world, s_ents[3]);
            for (u32 r = 0; r < 2U; ++r) {
                REPL_ACTOR_COMP a = REPL_ACTOR_DEFAULT;
                a.position = (Vector3){20.0f + (f32)r * 3.0f, 2.0f, 5.0f};
                a.health = 50 + (i32)r * 10;
                snprintf(a.label, sizeof(a.label), "respawn-%u", r);
                replacement_ents[r] = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
                replacement_nids[r] = net_repl_spawn(srv.repl, replacement_ents[r], RECIPE_HERO, YNET_PEER_HANDLE_INVALID);
                expect_to_be_true(net_id_is_valid(replacement_nids[r]));
            }
        }

        // Only mutate entity 0 & 1 every tick (leaving others unchanged most ticks to measure delta savings).
        for (u32 i = 0; i < 2U; ++i) {
            REPL_ACTOR_COMP* a = (REPL_ACTOR_COMP*)yworld_get(srv.world, s_ents[i], srv.actor_comp);
            if (!a) continue;
            f32 angle = (f32)t * 0.05f + (f32)i;
            a->position.x = sinf(angle) * 10.0f;
            a->position.z = cosf(angle) * 10.0f;
            a->rotation = (Quaternion){0.0f, sinf(angle * 0.5f), 0.0f, cosf(angle * 0.5f)};
            a->score = t;
            a->server_secret = 50000U + t;
        }
        if (t == 80U) {
            REPL_ACTOR_COMP* a = (REPL_ACTOR_COMP*)yworld_get(srv.world, s_ents[4], srv.actor_comp);
            if (a) {
                a->health = 33;
                a->team = TEST_TEAM_RED;
                a->history.count = 2U;
                a->history.items[0] = 7;
                a->history.items[1] = 14;
                strcpy(a->label, "damaged");
            }
        }

        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
        net_repl_client_tick(c2.repl, now_s);
    }

    // Stop packet loss and converge.
    NET_SIM_LINK_CONFIG clean = {.latency_s = 0.030, .packet_loss_chance = 0.0f};
    net_sim_network_set_link_both(sim, c1.sim_ep, srv.sim_ep, &clean);
    net_sim_network_set_link_both(sim, c2.sim_ep, srv.sim_ep, &clean);

    for (u32 i = 0; i < 90U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c2.ep, c2.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
        net_repl_client_tick(c2.repl, now_s);
    }

    // Measure idle steady-state traffic: 0 snapshot bytes must be sent over the next 20 idle ticks.
    NET_REPL_STATS before_idle = {0}, after_idle = {0};
    net_repl_stats(srv.repl, &before_idle);
    for (u32 i = 0; i < 20U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c2.ep, c2.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
        net_repl_client_tick(c2.repl, now_s);
    }
    net_repl_stats(srv.repl, &after_idle);
    expect_should_be(before_idle.snapshot_bytes_sent, after_idle.snapshot_bytes_sent);

    // Measure delta bandwidth savings vs sending full raw struct per entity per tick.
    u64 full_equivalent_bytes = (u64)120U * 6U * 2U * sizeof(REPL_ACTOR_COMP);
    expect_to_be_true(after_idle.snapshot_bytes_sent < full_equivalent_bytes / 4U);
    expect_to_be_true(after_idle.snapshot_bytes_sent > 0U);

    // Despawned old IDs must be invalid on both clients.
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(c1.repl, nids[2])));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(c2.repl, nids[2])));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(c1.repl, nids[3])));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(c2.repl, nids[3])));

    // Verify all 6 surviving entities match identically across server, client 1, and client 2.
    NET_ID live_ids[6] = {nids[0], nids[1], nids[4], nids[5], replacement_nids[0], replacement_nids[1]};
    for (u32 i = 0; i < 6U; ++i) {
        ENTITY_HANDLE se = net_repl_resolve(srv.repl, live_ids[i]);
        ENTITY_HANDLE e1 = net_repl_resolve(c1.repl, live_ids[i]);
        ENTITY_HANDLE e2 = net_repl_resolve(c2.repl, live_ids[i]);
        expect_to_be_true(entity_handle_is_valid(se));
        expect_to_be_true(entity_handle_is_valid(e1));
        expect_to_be_true(entity_handle_is_valid(e2));

        const REPL_ACTOR_COMP* sa = (const REPL_ACTOR_COMP*)yworld_get(srv.world, se, srv.actor_comp);
        const REPL_ACTOR_COMP* a1 = (const REPL_ACTOR_COMP*)yworld_get(c1.world, e1, c1.actor_comp);
        const REPL_ACTOR_COMP* a2 = (const REPL_ACTOR_COMP*)yworld_get(c2.world, e2, c2.actor_comp);
        expect_to_be_true(sa && a1 && a2);

        // Client 1 == Client 2 bit-for-bit on every replicated field (including quantized pos & quat!).
        expect_should_be(0, memcmp(&a1->position, &a2->position, sizeof(Vector3)));
        expect_should_be(0, memcmp(&a1->rotation, &a2->rotation, sizeof(Quaternion)));
        expect_should_be(a1->health, a2->health);
        expect_should_be(a1->score, a2->score);
        expect_should_be(a1->team, a2->team);
        expect_should_be(0, strcmp(a1->label, a2->label));
        expect_should_be(a1->history.count, a2->history.count);

        // Clients match server (exact non-quantized, tight quantized tolerance on pos/quat).
        expect_to_be_true(vec3_near(sa->position, a1->position, 0.01f));
        expect_to_be_true(quat_angle_near(sa->rotation, a1->rotation, 0.002f));
        expect_should_be(sa->health, a1->health);
        expect_should_be(sa->score, a1->score);
        expect_should_be(sa->team, a1->team);
        expect_should_be(0, strcmp(sa->label, a1->label));
        expect_should_be(sa->history.count, a1->history.count);
        // Server secret never leaked to either client.
        expect_should_be(0U, a1->server_secret);
        expect_should_be(0U, a2->server_secret);
    }

    expect_should_be(8U, c1.recipes.spawns);
    expect_should_be(2U, c1.recipes.despawns);
    expect_should_be(8U, c2.recipes.spawns);
    expect_should_be(2U, c2.recipes.despawns);
    expect_should_be(1U, c1.recipes.owned_spawns);
    expect_should_be(1U, c2.recipes.owned_spawns);

    destroy_sim_peer(&c2);
    destroy_sim_peer(&c1);
    destroy_sim_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_repl 10pct loss"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 3: Zero steady-state allocations under memory_system_lock(true)
// ---------------------------------------------------------------------------

static u8 should_allocate_zero_bytes_in_steady_state(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 303ULL, .max_endpoints = 3U});
    SIM_PEER srv, c1;
    expect_to_be_true(init_sim_peer(sim, &srv, true, false, 16U, 0U));
    expect_to_be_true(init_sim_peer(sim, &c1, false, false, 16U, 0U));

    NET_PEER_ID srv_on_c1, c1_on_srv;
    expect_to_be_true(net_sim_network_connect_peers(sim, c1.sim_ep, srv.sim_ep, &srv_on_c1, &c1_on_srv));

    f64 now_s = 0.0;
    YNET_PEER_HANDLE h_srv = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(c1.ep, srv_on_c1, now_s, &h_srv));

    // Warm up connection, archetypes, and initial spawn before locking heap.
    for (u32 i = 0; i < 20U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
    }

    REPL_ACTOR_COMP init_a = REPL_ACTOR_DEFAULT;
    ENTITY_HANDLE se = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &init_a}}, 1U);
    NET_ID nid = net_repl_spawn(srv.repl, se, RECIPE_HERO, YNET_PEER_HANDLE_INVALID);
    expect_to_be_true(net_id_is_valid(nid));
    for (u32 i = 0; i < 10U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
    }

    memory_system_lock(true);
    for (u32 t = 0; t < 100U; ++t) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        REPL_ACTOR_COMP* a = (REPL_ACTOR_COMP*)yworld_get(srv.world, se, srv.actor_comp);
        a->position.x = (f32)t * 0.5f;
        a->score = t + 1U;
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
    }
    // Drain final snapshot while heap remains locked.
    for (u32 i = 0; i < 10U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
    }
    memory_system_lock(false);

    ENTITY_HANDLE ce = net_repl_resolve(c1.repl, nid);
    expect_to_be_true(entity_handle_is_valid(ce));
    const REPL_ACTOR_COMP* ca = (const REPL_ACTOR_COMP*)yworld_get(c1.world, ce, c1.actor_comp);
    expect_to_be_true(ca && ca->score == 100U);

    destroy_sim_peer(&c1);
    destroy_sim_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_repl zero alloc"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 4: MTU budget fairness, stale updates, and malformed packet rejection
// ---------------------------------------------------------------------------

static u8 should_enforce_mtu_budget_and_reject_malformed_or_stale(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 404ULL, .max_endpoints = 3U});
    SIM_PEER srv, c1;
    // Tight 160-byte snapshot budget with 24 entities forces round-robin deferral.
    expect_to_be_true(init_sim_peer(sim, &srv, true, false, 32U, 160U));
    expect_to_be_true(init_sim_peer(sim, &c1, false, false, 32U, 160U));

    NET_PEER_ID srv_on_c1, c1_on_srv;
    expect_to_be_true(net_sim_network_connect_peers(sim, c1.sim_ep, srv.sim_ep, &srv_on_c1, &c1_on_srv));
    f64 now_s = 0.0;
    YNET_PEER_HANDLE h_srv = YNET_PEER_HANDLE_INVALID;
    expect_should_be(YNET_OK, ynet_connect(c1.ep, srv_on_c1, now_s, &h_srv));

    for (u32 i = 0; i < 20U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
    }

    ENTITY_HANDLE ents[24];
    NET_ID nids[24];
    for (u32 i = 0; i < 24U; ++i) {
        REPL_ACTOR_COMP a = REPL_ACTOR_DEFAULT;
        a.score = i;
        ents[i] = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &a}}, 1U);
        nids[i] = net_repl_spawn(srv.repl, ents[i], RECIPE_CRATE, YNET_PEER_HANDLE_INVALID);
    }
    for (u32 i = 0; i < 25U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
    }
    // Mutate all 24 entities at once so snapshot budget must split across multiple ticks.
    for (u32 i = 0; i < 24U; ++i) {
        REPL_ACTOR_COMP* a = (REPL_ACTOR_COMP*)yworld_get(srv.world, ents[i], srv.actor_comp);
        a->position = (Vector3){(f32)i, (f32)i * 2.0f, (f32)i * 3.0f};
        a->score = 1000U + i;
    }
    for (u32 i = 0; i < 40U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv.ep, srv.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(c1.ep, c1.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv.repl, now_s);
        net_repl_client_tick(c1.repl, now_s);
    }

    NET_REPL_STATS rs = {0}, cs = {0};
    net_repl_stats(srv.repl, &rs);
    expect_to_be_true(rs.budget_deferred_entities > 0U);
    for (u32 i = 0; i < 24U; ++i) {
        ENTITY_HANDLE ce = net_repl_resolve(c1.repl, nids[i]);
        expect_to_be_true(entity_handle_is_valid(ce));
        const REPL_ACTOR_COMP* ca = (const REPL_ACTOR_COMP*)yworld_get(c1.world, ce, c1.actor_comp);
        expect_should_be(1000U + i, ca->score);
    }

    // Inject malformed / truncated / stale packets into client.
    u8 trunc_snap[4] = {NET_REPL_MSG_SNAPSHOT, 1, 2, 3};
    expect_to_be_true(net_repl_handle_message(c1.repl, h_srv, 1, trunc_snap, sizeof(trunc_snap), now_s));
    u8 trunc_spawn[3] = {NET_REPL_MSG_SPAWN, 0x01, 0x02};
    expect_to_be_true(net_repl_handle_message(c1.repl, h_srv, 2, trunc_spawn, sizeof(trunc_spawn), now_s));
    u8 stale_despawn[3] = {NET_REPL_MSG_DESPAWN, 0, 99};  // Wrong generation
    expect_to_be_true(net_repl_handle_message(c1.repl, h_srv, 2, stale_despawn, sizeof(stale_despawn), now_s));
    u8 bad_schema[4] = {NET_REPL_MSG_SCHEMA, 200, 0, 0};  // comp_count > NET_REPL_MAX_COMPONENTS
    expect_to_be_true(net_repl_handle_message(c1.repl, h_srv, 2, bad_schema, sizeof(bad_schema), now_s));
    u8 unrelated[2] = {0x99, 0x00};
    expect_to_be_false(net_repl_handle_message(c1.repl, h_srv, 2, unrelated, sizeof(unrelated), now_s));

    // Malformed STRING length (> prop->size) inside yreflect codec.
    u8 bad_str[8] = {100, 0, 0, 0, 0, 0, 0, 0};
    YBITSTREAM rbs;
    expect_to_be_true(ybitstream_reader_init(&rbs, bad_str, sizeof(bad_str)));
    const YPROPERTY_DESC* label_prop = ystruct_property_find(YSTRUCT_OF(REPL_ACTOR_COMP), yname_hash("label"));
    REPL_ACTOR_COMP tmp_actor = REPL_ACTOR_DEFAULT;
    expect_to_be_false(net_reflect_read_property(&rbs, label_prop, &tmp_actor.label, 0, c1.repl));

    // Malformed YLIST count (> capacity 4).
    u8 bad_list[4] = {9, 0, 0, 0};
    expect_to_be_true(ybitstream_reader_init(&rbs, bad_list, sizeof(bad_list)));
    const YPROPERTY_DESC* hist_prop = ystruct_property_find(YSTRUCT_OF(REPL_ACTOR_COMP), yname_hash("history"));
    expect_to_be_false(net_reflect_read_property(&rbs, hist_prop, &tmp_actor.history, 0, c1.repl));

    net_repl_stats(c1.repl, &cs);
    expect_should_be(3U, cs.malformed_packets_rejected);
    expect_should_be(1U, cs.stale_updates_rejected);

    destroy_sim_peer(&c1);
    destroy_sim_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_repl budget & malformed"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 5: Multi-world isolation in one process (zero shared globals)
// ---------------------------------------------------------------------------

static u8 should_isolate_multiple_worlds_in_one_process(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 505ULL, .max_endpoints = 4U});
    SIM_PEER srv_a, cli_a, srv_b, cli_b;
    expect_to_be_true(init_sim_peer(sim, &srv_a, true, false, 8U, 0U));
    expect_to_be_true(init_sim_peer(sim, &cli_a, false, true, 8U, 0U));
    expect_to_be_true(init_sim_peer(sim, &srv_b, true, true, 8U, 0U));
    expect_to_be_true(init_sim_peer(sim, &cli_b, false, false, 8U, 0U));

    NET_PEER_ID sa_on_ca, ca_on_sa, sb_on_cb, cb_on_sb;
    expect_to_be_true(net_sim_network_connect_peers(sim, cli_a.sim_ep, srv_a.sim_ep, &sa_on_ca, &ca_on_sa));
    expect_to_be_true(net_sim_network_connect_peers(sim, cli_b.sim_ep, srv_b.sim_ep, &sb_on_cb, &cb_on_sb));

    f64 now_s = 0.0;
    YNET_PEER_HANDLE ha, hb;
    expect_should_be(YNET_OK, ynet_connect(cli_a.ep, sa_on_ca, now_s, &ha));
    expect_should_be(YNET_OK, ynet_connect(cli_b.ep, sb_on_cb, now_s, &hb));

    REPL_ACTOR_COMP aa = REPL_ACTOR_DEFAULT;
    aa.score = 111U;
    strcpy(aa.label, "world-A");
    ENTITY_HANDLE ea = yworld_spawn(srv_a.world, (COMPONENT_VALUE[]){{srv_a.actor_comp, &aa}}, 1U);
    NET_ID na = net_repl_spawn(srv_a.repl, ea, RECIPE_HERO, YNET_PEER_HANDLE_INVALID);

    REPL_ACTOR_COMP ab = REPL_ACTOR_DEFAULT;
    ab.score = 222U;
    strcpy(ab.label, "world-B");
    ENTITY_HANDLE eb = yworld_spawn(srv_b.world, (COMPONENT_VALUE[]){{srv_b.actor_comp, &ab}}, 1U);
    NET_ID nb = net_repl_spawn(srv_b.repl, eb, RECIPE_CRATE, YNET_PEER_HANDLE_INVALID);

    for (u32 i = 0; i < 30U; ++i) {
        now_s += 1.0 / 60.0;
        net_sim_network_set_time(sim, now_s);
        pump_endpoint_to_repl(srv_a.ep, srv_a.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(cli_a.ep, cli_a.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(srv_b.ep, srv_b.repl, now_s, 0, 0, 0);
        pump_endpoint_to_repl(cli_b.ep, cli_b.repl, now_s, 0, 0, 0);
        net_repl_server_tick(srv_a.repl, now_s);
        net_repl_server_tick(srv_b.repl, now_s);
    }

    const REPL_ACTOR_COMP* got_a = (const REPL_ACTOR_COMP*)yworld_get(cli_a.world, net_repl_resolve(cli_a.repl, na), cli_a.actor_comp);
    const REPL_ACTOR_COMP* got_b = (const REPL_ACTOR_COMP*)yworld_get(cli_b.world, net_repl_resolve(cli_b.repl, nb), cli_b.actor_comp);
    expect_to_be_true(got_a && got_b);
    expect_should_be(111U, got_a->score);
    expect_should_be(0, strcmp("world-A", got_a->label));
    expect_should_be(222U, got_b->score);
    expect_should_be(0, strcmp("world-B", got_b->label));

    destroy_sim_peer(&cli_b);
    destroy_sim_peer(&srv_b);
    destroy_sim_peer(&cli_a);
    destroy_sim_peer(&srv_a);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_repl multi-world"));
    return true;
}

void net_replication_register_tests(void) {
    test_manager_register_test(should_map_generational_net_ids_and_reflect_all_types, "Net Repl: generational NET_ID mapping and yreflect bitstream codec");
    test_manager_register_test(should_converge_two_clients_under_10pct_loss, "Net Repl: two clients converge identically over 10% simulated loss");
    test_manager_register_test(should_allocate_zero_bytes_in_steady_state, "Net Repl: zero steady-state allocations under memory_system_lock");
    test_manager_register_test(should_enforce_mtu_budget_and_reject_malformed_or_stale, "Net Repl: MTU budget deferral, stale NET_ID, and malformed packet rejection");
    test_manager_register_test(should_isolate_multiple_worlds_in_one_process, "Net Repl: multi-world isolation with different component orders");
}

#endif  // !YNET_DISABLED
