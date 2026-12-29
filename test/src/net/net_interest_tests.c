#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yreflect.h>
#include <net/net_interest.h>
#include <net/net_replication.h>
#include <net/net_transport_sim.h>
#include <net/ynet.h>
#include <scene/yworld.h>

#include <math.h>
#include <string.h>

#ifndef YNET_DISABLED

typedef struct NI_ACTOR_COMP {
    Vector3 position;
    u32 seq;
} NI_ACTOR_COMP;

#define NI_ACTOR_DEFAULT ((NI_ACTOR_COMP){.position = {0.0f, 0.0f, 0.0f}, .seq = 0U})

YPROPERTY_STRUCT(NI_ACTOR_COMP, NI_ACTOR_DEFAULT,
    YPROPERTY_VEC3(NI_ACTOR_COMP, position, YPROP_ALL),
    YPROPERTY_U32(NI_ACTOR_COMP, seq, YPROP_ALL));

typedef struct NI_PEER {
    u32 sim_ep_idx;
    NET_TRANSPORT transport;
    YNET_ENDPOINT* ep;
    YWORLD* world;
    COMPONENT_ID actor_comp;
    NET_REPL_CONTEXT* repl;
    NET_INTEREST_CONTEXT* interest;
    YNET_PEER_HANDLE peer_handle;
    b8 connected;
    u32 spawn_count;
    u32 despawn_count;
    u32 update_counts[64];
} NI_PEER;

static const ASSET_ID NI_RECIPE_ACTOR = {0x6001ULL, 0xA001ULL};

static ENTITY_HANDLE ni_test_on_spawn(
    YWORLD* world,
    NET_ID net_id,
    ASSET_ID recipe_id,
    b8 is_locally_owned,
    void* user_data) {
    (void)net_id;
    (void)recipe_id;
    (void)is_locally_owned;
    NI_PEER* p = (NI_PEER*)user_data;
    p->spawn_count++;
    return yworld_spawn(world, 0, 0);
}

static void ni_test_on_despawn(
    YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    ASSET_ID recipe_id,
    void* user_data) {
    (void)net_id;
    (void)recipe_id;
    NI_PEER* p = (NI_PEER*)user_data;
    p->despawn_count++;
    if (yworld_is_alive(world, entity)) {
        yworld_despawn(world, entity);
    }
}

static b8 ni_get_actor_pos(
    const YWORLD* world,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    Vector3* out_pos,
    void* user_data) {
    (void)net_id;
    COMPONENT_ID comp_id = *(const COMPONENT_ID*)user_data;
    const NI_ACTOR_COMP* a = (const NI_ACTOR_COMP*)yworld_get(world, entity, comp_id);
    if (!a) return false;
    *out_pos = a->position;
    return true;
}

static b8 ni_init_peer(
    NET_SIM_NETWORK* sim,
    NI_PEER* p,
    b8 is_server,
    u32 max_entities,
    u32 max_clients,
    u32 max_snapshot_bytes) {
    memset(p, 0, sizeof(*p));
    if (!net_sim_network_add_endpoint(sim, &p->sim_ep_idx, &p->transport)) return false;

    YNET_CONFIG ep_cfg = {
        .transport = &p->transport,
        .max_peers = is_server ? max_clients : 2U,
        .accept_incoming = is_server,
    };
    p->ep = ynet_endpoint_create(&ep_cfg);
    if (!p->ep) return false;

    p->world = yworld_create(0);
    if (!p->world) return false;

    COMPONENT_DESC desc = COMPONENT_DESC_OF(NI_ACTOR_COMP, .properties = YSTRUCT_OF(NI_ACTOR_COMP));
    p->actor_comp = yworld_component_register(p->world, &desc);
    if (p->actor_comp == COMPONENT_ID_INVALID) return false;

    NET_REPL_CONFIG rcfg = {
        .world = p->world,
        .endpoint = p->ep,
        .is_server = is_server,
        .max_entities = max_entities,
        .max_clients = max_clients,
        .max_snapshot_bytes = max_snapshot_bytes,
        .on_recipe_spawn = is_server ? 0 : ni_test_on_spawn,
        .on_recipe_despawn = is_server ? 0 : ni_test_on_despawn,
        .user_data = p,
    };
    p->repl = net_repl_create(&rcfg);
    if (!p->repl) return false;
    return net_repl_register_component(p->repl, p->actor_comp);
}

static void ni_destroy_peer(NI_PEER* p) {
    if (p->interest) net_interest_destroy(p->interest);
    if (p->repl) net_repl_destroy(p->repl);
    if (p->world) yworld_destroy(p->world);
    if (p->ep) ynet_endpoint_destroy(p->ep);
    memset(p, 0, sizeof(*p));
}

static void ni_pump_pair(NET_SIM_NETWORK* sim, NI_PEER* srv, NI_PEER* cli, f64 dt_s, u32 steps, YNET_PEER_HANDLE* out_srv_side_cli) {
    for (u32 s = 0U; s < steps; ++s) {
        net_sim_network_advance(sim, dt_s);
        f64 now = net_sim_network_time(sim);
        ynet_update(srv->ep, now);
        ynet_update(cli->ep, now);

        YNET_EVENT ev;
        while (ynet_poll_event(srv->ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                net_repl_on_peer_connected(srv->repl, ev.peer, now);
                if (out_srv_side_cli) *out_srv_side_cli = ev.peer;
            } else if (ev.type == YNET_EVENT_DISCONNECTED) {
                net_repl_on_peer_disconnected(srv->repl, ev.peer);
            } else if (ev.type == YNET_EVENT_MESSAGE) {
                net_repl_handle_message(srv->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }
        while (ynet_poll_event(cli->ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                cli->connected = true;
                cli->peer_handle = ev.peer;
                net_repl_on_peer_connected(cli->repl, ev.peer, now);
            } else if (ev.type == YNET_EVENT_DISCONNECTED) {
                cli->connected = false;
                net_repl_on_peer_disconnected(cli->repl, ev.peer);
            } else if (ev.type == YNET_EVENT_MESSAGE) {
                net_repl_handle_message(cli->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }
        net_repl_client_tick(cli->repl, now);
    }
}

static void ni_pump_all(NET_SIM_NETWORK* sim, NI_PEER* srv, NI_PEER** clis, u32 cli_count, YNET_PEER_HANDLE* srv_peers, f64 dt_s) {
    net_sim_network_advance(sim, dt_s);
    f64 now = net_sim_network_time(sim);
    ynet_update(srv->ep, now);
    for (u32 i = 0U; i < cli_count; ++i) ynet_update(clis[i]->ep, now);

    YNET_EVENT ev;
    while (ynet_poll_event(srv->ep, &ev)) {
        if (ev.type == YNET_EVENT_CONNECTED) {
            net_repl_on_peer_connected(srv->repl, ev.peer, now);
            for (u32 i = 0U; i < cli_count; ++i) {
                if (!ynet_peer_handle_is_valid(srv_peers[i])) {
                    srv_peers[i] = ev.peer;
                    break;
                }
            }
        } else if (ev.type == YNET_EVENT_DISCONNECTED) {
            net_repl_on_peer_disconnected(srv->repl, ev.peer);
        } else if (ev.type == YNET_EVENT_MESSAGE) {
            net_repl_handle_message(srv->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
        }
    }
    for (u32 i = 0U; i < cli_count; ++i) {
        while (ynet_poll_event(clis[i]->ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                clis[i]->connected = true;
                clis[i]->peer_handle = ev.peer;
                net_repl_on_peer_connected(clis[i]->repl, ev.peer, now);
            } else if (ev.type == YNET_EVENT_DISCONNECTED) {
                clis[i]->connected = false;
                net_repl_on_peer_disconnected(clis[i]->repl, ev.peer);
            } else if (ev.type == YNET_EVENT_MESSAGE) {
                net_repl_handle_message(clis[i]->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now);
            }
        }
        net_repl_client_tick(clis[i]->repl, now);
    }
}

// ---------------------------------------------------------------------------
// Test 1: Spatial hysteresis, SPAWN/DESPAWN/re-entry & zero thrashing
// ---------------------------------------------------------------------------

static u8 should_handle_spatial_hysteresis_and_reentry_cleanly(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 601ULL, .max_endpoints = 2U});
    expect_to_be_true(sim != 0);

    NI_PEER srv = {0}, cli = {0};
    expect_to_be_true(ni_init_peer(sim, &srv, true, 32U, 4U, 0U));
    expect_to_be_true(ni_init_peer(sim, &cli, false, 32U, 0U, 0U));

    NET_INTEREST_CONFIG icfg = {
        .repl = srv.repl,
        .default_enter_radius = 20.0f,
        .default_exit_radius = 25.0f,
        .cell_size = 10.0f,
        .get_position = ni_get_actor_pos,
        .user_data = &srv.actor_comp,
    };
    srv.interest = net_interest_create(&icfg);
    expect_to_be_true(srv.interest != 0);
    net_repl_set_interest(srv.repl, srv.interest);

    NET_PEER_ID srv_on_cli = NET_PEER_ID_INVALID, cli_on_srv = NET_PEER_ID_INVALID;
    expect_to_be_true(net_sim_network_connect_peers(sim, cli.sim_ep_idx, srv.sim_ep_idx, &srv_on_cli, &cli_on_srv));
    expect_should_be(YNET_OK, ynet_connect(cli.ep, srv_on_cli, 0.0, &cli.peer_handle));

    YNET_PEER_HANDLE srv_side_cli = YNET_PEER_HANDLE_INVALID;
    ni_pump_pair(sim, &srv, &cli, 0.016, 40U, &srv_side_cli);
    expect_to_be_true(cli.connected && ynet_peer_handle_is_valid(srv_side_cli));
    expect_to_be_true(net_interest_set_client_observer(srv.interest, srv_side_cli, (Vector3){0.0f, 0.0f, 0.0f}, 1.0f));

    // Spawn entity at 22m (outside enter=20m, inside exit=25m) -> must NOT spawn yet.
    NI_ACTOR_COMP init_a = {.position = {22.0f, 0.0f, 0.0f}, .seq = 1U};
    ENTITY_HANDLE e = yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &init_a}}, 1U);
    NET_ID nid = net_repl_spawn(srv.repl, e, NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    expect_to_be_true(net_id_is_valid(nid));

    // Pre-warm client empty archetype, NI_ACTOR_COMP archetype, and transition edge so
    // steady-state SPAWN/DESPAWN/re-entry allocates 0 bytes.
    ENTITY_HANDLE warm_e = yworld_spawn(cli.world, 0, 0);
    yworld_add(cli.world, warm_e, cli.actor_comp, &init_a);
    yworld_despawn(cli.world, warm_e);

    // Steady-state zero allocations check starts now.
    memory_system_lock(true);

    for (u32 i = 0U; i < 6U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    b8 ok_not_spawned = (cli.spawn_count == 0U) && !entity_handle_is_valid(net_repl_resolve(cli.repl, nid));

    // Move inside enter radius (18m) -> must SPAWN.
    NI_ACTOR_COMP* a = (NI_ACTOR_COMP*)yworld_get(srv.world, e, srv.actor_comp);
    a->position = (Vector3){18.0f, 0.0f, 0.0f};
    a->seq = 2U;
    for (u32 i = 0U; i < 6U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    b8 ok_spawned = (cli.spawn_count == 1U) && (cli.despawn_count == 0U) && entity_handle_is_valid(net_repl_resolve(cli.repl, nid));

    // Oscillate inside hysteresis band (21m <-> 24m) -> zero despawns / respawns!
    const f32 osc[] = {21.0f, 24.0f, 20.5f, 24.9f, 22.0f, 23.5f};
    for (u32 i = 0U; i < 6U; ++i) {
        a->position = (Vector3){osc[i], 0.0f, 0.0f};
        a->seq = 3U + i;
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    b8 ok_hysteresis = (cli.spawn_count == 1U) && (cli.despawn_count == 0U);

    // Move beyond exit radius (27m) -> must DESPAWN cleanly.
    a->position = (Vector3){27.0f, 0.0f, 0.0f};
    a->seq = 20U;
    for (u32 i = 0U; i < 6U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    b8 ok_despawned = (cli.despawn_count == 1U) && !entity_handle_is_valid(net_repl_resolve(cli.repl, nid));

    // Re-enter at 12m with updated seq=42 -> fresh SPAWN + clean baseline + delta updates converge.
    a->position = (Vector3){12.0f, 0.0f, 0.0f};
    a->seq = 42U;
    for (u32 i = 0U; i < 6U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    ENTITY_HANDLE ce = net_repl_resolve(cli.repl, nid);
    const NI_ACTOR_COMP* ca = entity_handle_is_valid(ce) ? (const NI_ACTOR_COMP*)yworld_get(cli.world, ce, cli.actor_comp) : 0;
    b8 ok_reentry = (cli.spawn_count == 2U) && (ca != 0) && (ca->seq == 42U);

    // Subsequent delta update must apply cleanly after re-entry baseline reset.
    a->seq = 99U;
    for (u32 i = 0U; i < 6U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srv, &cli, 0.02, 2U, 0);
    }
    b8 ok_delta = (ca != 0) && (ca->seq == 99U);

    // Query radius sanity check.
    NET_ID qbuf[4];
    u32 q_hit = net_interest_query_radius(srv.interest, (Vector3){12.0f, 0.0f, 0.0f}, 2.0f, qbuf, 4U);
    u32 q_miss = net_interest_query_radius(srv.interest, (Vector3){100.0f, 0.0f, 0.0f}, 5.0f, qbuf, 4U);

    memory_system_lock(false);

    expect_to_be_true(ok_not_spawned);
    expect_to_be_true(ok_spawned);
    expect_to_be_true(ok_hysteresis);
    expect_to_be_true(ok_despawned);
    expect_to_be_true(ok_reentry);
    expect_to_be_true(ok_delta);
    expect_should_be(1U, q_hit);
    expect_to_be_true(net_id_equals(qbuf[0], nid));
    expect_should_be(0U, q_miss);

    ni_destroy_peer(&cli);
    ni_destroy_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_interest hysteresis"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 2: ALWAYS, OWNER_ONLY, NEVER policies & custom filter
// ---------------------------------------------------------------------------

typedef struct NI_FILTER_STATE {
    NET_ID force_in_id;
    NET_ID force_out_id;
    u32 calls;
} NI_FILTER_STATE;

static NET_INTEREST_DECISION ni_test_filter(
    const NET_INTEREST_CONTEXT* ctx,
    YNET_PEER_HANDLE client_peer,
    NET_ID net_id,
    ENTITY_HANDLE entity,
    f32* io_priority_mult,
    void* user_data) {
    (void)ctx;
    (void)client_peer;
    (void)entity;
    NI_FILTER_STATE* fs = (NI_FILTER_STATE*)user_data;
    fs->calls++;
    if (net_id_equals(net_id, fs->force_in_id)) {
        *io_priority_mult = 2.0f;
        return NET_INTEREST_FORCE_RELEVANT;
    }
    if (net_id_equals(net_id, fs->force_out_id)) {
        return NET_INTEREST_FORCE_IRRELEVANT;
    }
    return NET_INTEREST_DEFER;
}

static u8 should_respect_policies_and_custom_filters(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 602ULL, .max_endpoints = 3U});
    NI_PEER srv = {0}, cli1 = {0}, cli2 = {0};
    expect_to_be_true(ni_init_peer(sim, &srv, true, 32U, 4U, 0U));
    expect_to_be_true(ni_init_peer(sim, &cli1, false, 32U, 0U, 0U));
    expect_to_be_true(ni_init_peer(sim, &cli2, false, 32U, 0U, 0U));

    NI_FILTER_STATE fstate = {0};
    // We use net_interest_set_entity_position directly + custom filter.
    NET_INTEREST_CONFIG icfg = {
        .repl = srv.repl,
        .default_enter_radius = 20.0f,
        .default_exit_radius = 25.0f,
        .custom_filter = ni_test_filter,
        .user_data = &fstate,
    };
    srv.interest = net_interest_create(&icfg);
    net_repl_set_interest(srv.repl, srv.interest);

    NET_PEER_ID s_on_c1 = NET_PEER_ID_INVALID, c1_on_s = NET_PEER_ID_INVALID;
    NET_PEER_ID s_on_c2 = NET_PEER_ID_INVALID, c2_on_s = NET_PEER_ID_INVALID;
    expect_to_be_true(net_sim_network_connect_peers(sim, cli1.sim_ep_idx, srv.sim_ep_idx, &s_on_c1, &c1_on_s));
    expect_to_be_true(net_sim_network_connect_peers(sim, cli2.sim_ep_idx, srv.sim_ep_idx, &s_on_c2, &c2_on_s));
    expect_should_be(YNET_OK, ynet_connect(cli1.ep, s_on_c1, 0.0, &cli1.peer_handle));
    expect_should_be(YNET_OK, ynet_connect(cli2.ep, s_on_c2, 0.0, &cli2.peer_handle));

    NI_PEER* clis[2] = {&cli1, &cli2};
    YNET_PEER_HANDLE srv_peers[2] = {YNET_PEER_HANDLE_INVALID, YNET_PEER_HANDLE_INVALID};
    for (u32 i = 0U; i < 40U; ++i) ni_pump_all(sim, &srv, clis, 2U, srv_peers, 0.016);
    expect_to_be_true(cli1.connected && cli2.connected);
    expect_to_be_true(ynet_peer_handle_is_valid(srv_peers[0]) && ynet_peer_handle_is_valid(srv_peers[1]));

    net_interest_set_client_observer(srv.interest, srv_peers[0], (Vector3){0, 0, 0}, 1.0f);
    net_interest_set_client_observer(srv.interest, srv_peers[1], (Vector3){0, 0, 0}, 1.0f);

    NI_ACTOR_COMP def = NI_ACTOR_DEFAULT;
    NET_ID id_always = net_repl_spawn(srv.repl, yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &def}}, 1U), NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    NET_ID id_owner = net_repl_spawn(srv.repl, yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &def}}, 1U), NI_RECIPE_ACTOR, srv_peers[0]);
    NET_ID id_never = net_repl_spawn(srv.repl, yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &def}}, 1U), NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    NET_ID id_fin = net_repl_spawn(srv.repl, yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &def}}, 1U), NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    NET_ID id_fout = net_repl_spawn(srv.repl, yworld_spawn(srv.world, (COMPONENT_VALUE[]){{srv.actor_comp, &def}}, 1U), NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);

    fstate.force_in_id = id_fin;
    fstate.force_out_id = id_fout;

    net_interest_set_entity_position(srv.interest, id_always, (Vector3){1000.0f, 0.0f, 0.0f});
    net_interest_set_entity_override(srv.interest, id_always, &(NET_INTEREST_ENTITY_OVERRIDE){.policy = NET_INTEREST_POLICY_ALWAYS});

    net_interest_set_entity_position(srv.interest, id_owner, (Vector3){500.0f, 0.0f, 0.0f});
    net_interest_set_entity_override(srv.interest, id_owner, &(NET_INTEREST_ENTITY_OVERRIDE){.policy = NET_INTEREST_POLICY_OWNER_ONLY});

    net_interest_set_entity_position(srv.interest, id_never, (Vector3){0.0f, 0.0f, 0.0f});
    net_interest_set_entity_override(srv.interest, id_never, &(NET_INTEREST_ENTITY_OVERRIDE){.policy = NET_INTEREST_POLICY_NEVER});

    net_interest_set_entity_position(srv.interest, id_fin, (Vector3){5000.0f, 0.0f, 0.0f});
    net_interest_set_entity_position(srv.interest, id_fout, (Vector3){1.0f, 0.0f, 0.0f});

    for (u32 i = 0U; i < 8U; ++i) {
        net_repl_server_tick(srv.repl, net_sim_network_time(sim));
        ni_pump_all(sim, &srv, clis, 2U, srv_peers, 0.02);
    }

    // Check which client owns srv_peers[0].
    NI_PEER* owner_cli = (net_repl_resolve(cli1.repl, id_owner).generation != 0) ? &cli1 : &cli2;
    NI_PEER* other_cli = (owner_cli == &cli1) ? &cli2 : &cli1;

    // ALWAYS + FORCE_IN visible to both.
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(owner_cli->repl, id_always)));
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(other_cli->repl, id_always)));
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(owner_cli->repl, id_fin)));
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(other_cli->repl, id_fin)));

    // OWNER_ONLY visible only to owner.
    expect_to_be_true(entity_handle_is_valid(net_repl_resolve(owner_cli->repl, id_owner)));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(other_cli->repl, id_owner)));

    // NEVER + FORCE_OUT visible to neither.
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(owner_cli->repl, id_never)));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(other_cli->repl, id_never)));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(owner_cli->repl, id_fout)));
    expect_to_be_false(entity_handle_is_valid(net_repl_resolve(other_cli->repl, id_fout)));
    expect_to_be_true(fstate.calls > 0U);

    ni_destroy_peer(&cli2);
    ni_destroy_peer(&cli1);
    ni_destroy_peer(&srv);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_interest policies"));
    return true;
}

// ---------------------------------------------------------------------------
// Test 3: Priority & frequency throttling under tight MTU budget + multi-world
// ---------------------------------------------------------------------------

static u8 should_prioritize_near_moving_entities_and_isolate_worlds(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_SIM_NETWORK* sim = net_sim_network_create(&(NET_SIM_CONFIG){.seed = 603ULL, .max_endpoints = 4U});
    NI_PEER srvA = {0}, cliA = {0}, srvB = {0}, cliB = {0};
    // Tight 64-byte snapshot budget forces strict prioritization across dirty entities.
    expect_to_be_true(ni_init_peer(sim, &srvA, true, 32U, 4U, 64U));
    expect_to_be_true(ni_init_peer(sim, &cliA, false, 32U, 0U, 0U));
    expect_to_be_true(ni_init_peer(sim, &srvB, true, 16U, 2U, 0U));
    expect_to_be_true(ni_init_peer(sim, &cliB, false, 16U, 0U, 0U));

    srvA.interest = net_interest_create(&(NET_INTEREST_CONFIG){
        .repl = srvA.repl,
        .default_enter_radius = 100.0f,
        .default_exit_radius = 120.0f,
        .near_radius = 10.0f,
        .min_distance_priority = 0.2f,
        .moving_priority_boost = 3.0f,
        .priority_send_threshold = 1.0f,
        .get_position = ni_get_actor_pos,
        .user_data = &srvA.actor_comp,
    });
    net_repl_set_interest(srvA.repl, srvA.interest);

    srvB.interest = net_interest_create(&(NET_INTEREST_CONFIG){
        .repl = srvB.repl,
        .default_enter_radius = 25.0f,
        .default_exit_radius = 30.0f,
        .get_position = ni_get_actor_pos,
        .user_data = &srvB.actor_comp,
    });
    net_repl_set_interest(srvB.repl, srvB.interest);

    NET_PEER_ID sA_c, cA_s, sB_c, cB_s;
    expect_to_be_true(net_sim_network_connect_peers(sim, cliA.sim_ep_idx, srvA.sim_ep_idx, &sA_c, &cA_s));
    expect_to_be_true(net_sim_network_connect_peers(sim, cliB.sim_ep_idx, srvB.sim_ep_idx, &sB_c, &cB_s));
    expect_should_be(YNET_OK, ynet_connect(cliA.ep, sA_c, 0.0, &cliA.peer_handle));
    expect_should_be(YNET_OK, ynet_connect(cliB.ep, sB_c, 0.0, &cliB.peer_handle));

    YNET_PEER_HANDLE srvA_cli = YNET_PEER_HANDLE_INVALID, srvB_cli = YNET_PEER_HANDLE_INVALID;
    ni_pump_pair(sim, &srvA, &cliA, 0.016, 40U, &srvA_cli);
    ni_pump_pair(sim, &srvB, &cliB, 0.016, 40U, &srvB_cli);
    expect_to_be_true(cliA.connected && cliB.connected);

    net_interest_set_client_observer(srvA.interest, srvA_cli, (Vector3){0, 0, 0}, 1.0f);
    net_interest_set_client_observer(srvB.interest, srvB_cli, (Vector3){0, 0, 0}, 1.0f);

    // World A: 1 near moving entity + 4 far slowly-updating entities.
    NI_ACTOR_COMP near_init = {.position = {2.0f, 0.0f, 0.0f}, .seq = 1U};
    ENTITY_HANDLE near_e = yworld_spawn(srvA.world, (COMPONENT_VALUE[]){{srvA.actor_comp, &near_init}}, 1U);
    NET_ID near_id = net_repl_spawn(srvA.repl, near_e, NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);

    ENTITY_HANDLE far_e[4];
    NET_ID far_id[4];
    for (u32 i = 0U; i < 4U; ++i) {
        NI_ACTOR_COMP fi = {.position = {90.0f, 0.0f, (f32)i * 2.0f}, .seq = 1U};
        far_e[i] = yworld_spawn(srvA.world, (COMPONENT_VALUE[]){{srvA.actor_comp, &fi}}, 1U);
        far_id[i] = net_repl_spawn(srvA.repl, far_e[i], NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    }

    // World B: isolated entity at 10m.
    NI_ACTOR_COMP b_init = {.position = {10.0f, 0.0f, 0.0f}, .seq = 77U};
    ENTITY_HANDLE be = yworld_spawn(srvB.world, (COMPONENT_VALUE[]){{srvB.actor_comp, &b_init}}, 1U);
    NET_ID b_id = net_repl_spawn(srvB.repl, be, NI_RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);

    // Let spawns ACK first.
    for (u32 i = 0U; i < 8U; ++i) {
        net_repl_server_tick(srvA.repl, net_sim_network_time(sim));
        net_repl_server_tick(srvB.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srvA, &cliA, 0.02, 1U, 0);
        ni_pump_pair(sim, &srvB, &cliB, 0.02, 1U, 0);
    }

    u32 near_changes = 0U, far_changes = 0U;
    u32 last_near_seq = 0U, last_far_seq[4] = {0};

    // Dirty all entities every tick for 40 ticks under tight 64B MTU budget.
    for (u32 t = 0U; t < 40U; ++t) {
        NI_ACTOR_COMP* na = (NI_ACTOR_COMP*)yworld_get(srvA.world, near_e, srvA.actor_comp);
        na->position.x = 2.0f + (f32)(t & 1U ? 0.5f : 0.0f);  // moving!
        na->seq = 10U + t;
        for (u32 i = 0U; i < 4U; ++i) {
            NI_ACTOR_COMP* fa = (NI_ACTOR_COMP*)yworld_get(srvA.world, far_e[i], srvA.actor_comp);
            fa->seq = 10U + t;
        }
        net_repl_server_tick(srvA.repl, net_sim_network_time(sim));
        net_repl_server_tick(srvB.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srvA, &cliA, 0.02, 1U, 0);
        ni_pump_pair(sim, &srvB, &cliB, 0.02, 1U, 0);

        ENTITY_HANDLE cne = net_repl_resolve(cliA.repl, near_id);
        if (entity_handle_is_valid(cne)) {
            const NI_ACTOR_COMP* cna = (const NI_ACTOR_COMP*)yworld_get(cliA.world, cne, cliA.actor_comp);
            if (cna && cna->seq != last_near_seq) {
                last_near_seq = cna->seq;
                near_changes++;
            }
        }
        for (u32 i = 0U; i < 4U; ++i) {
            ENTITY_HANDLE cfe = net_repl_resolve(cliA.repl, far_id[i]);
            if (entity_handle_is_valid(cfe)) {
                const NI_ACTOR_COMP* cfa = (const NI_ACTOR_COMP*)yworld_get(cliA.world, cfe, cliA.actor_comp);
                if (cfa && cfa->seq != last_far_seq[i]) {
                    last_far_seq[i] = cfa->seq;
                    far_changes++;
                }
            }
        }
    }

    // Near moving entity should receive substantially more updates than any single far entity,
    // and far entities must still eventually receive updates (no starvation).
    expect_to_be_true(near_changes > (far_changes / 4U));
    expect_to_be_true(far_changes > 0U);

    NET_INTEREST_STATS istats_a = {0};
    net_interest_stats(srvA.interest, &istats_a);
    expect_to_be_true(istats_a.frequency_throttled_skips > 0U);

    // World B remained completely isolated and synced.
    ENTITY_HANDLE cbe = net_repl_resolve(cliB.repl, b_id);
    expect_to_be_true(entity_handle_is_valid(cbe));
    const NI_ACTOR_COMP* cba = (const NI_ACTOR_COMP*)yworld_get(cliB.world, cbe, cliB.actor_comp);
    expect_to_be_true(cba != 0);
    expect_should_be(77U, cba->seq);

    // Verify idle entities emit 0 snapshot bytes/tick once converged.
    for (u32 t = 0U; t < 10U; ++t) {
        net_repl_server_tick(srvA.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srvA, &cliA, 0.02, 2U, 0);
    }
    NET_REPL_STATS before_idle = {0}, after_idle = {0};
    net_repl_stats(srvA.repl, &before_idle);
    for (u32 t = 0U; t < 10U; ++t) {
        net_repl_server_tick(srvA.repl, net_sim_network_time(sim));
        ni_pump_pair(sim, &srvA, &cliA, 0.02, 2U, 0);
    }
    net_repl_stats(srvA.repl, &after_idle);
    expect_should_be(before_idle.snapshot_bytes_sent, after_idle.snapshot_bytes_sent);

    ni_destroy_peer(&cliB);
    ni_destroy_peer(&srvB);
    ni_destroy_peer(&cliA);
    ni_destroy_peer(&srvA);
    net_sim_network_destroy(sim);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "net_interest priority and multi-world"));
    return true;
}

void net_interest_register_tests(void) {
    test_manager_register_test(should_handle_spatial_hysteresis_and_reentry_cleanly, "Net Interest: spatial hysteresis, SPAWN/DESPAWN/re-entry, zero-alloc");
    test_manager_register_test(should_respect_policies_and_custom_filters, "Net Interest: ALWAYS, OWNER_ONLY, NEVER policies & custom filter");
    test_manager_register_test(should_prioritize_near_moving_entities_and_isolate_worlds, "Net Interest: priority throttling under tight MTU & multi-world isolation");
}

#endif  // !YNET_DISABLED
