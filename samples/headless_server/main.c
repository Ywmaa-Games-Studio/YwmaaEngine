// Headless Dedicated Server sample for YwmaaEngine (Networking Step 5).
// Runs one or more independent YWORLD rooms over ynet + net_transport_udp with zero GPU/windowing
// (`render_scene_create(false)`, `-Dui=none`), recipe spawning, YPROP_NETWORK delta replication,
// and owner-authorized, rate-limited typed RPCs.
//
// Usage:
//   headless_server [--port=7777] [--worlds=2] [--tick-rate=60] [--max-ticks=0] [--self-test]

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <net/net_replication.h>
#include <net/net_rpc.h>
#include <net/net_socket.h>
#include <net/net_transport_udp.h>
#include <net/ynet.h>
#include <platform/platform.h>
#include <renderer/render_scene.h>
#include <scene/yworld.h>
#include <scene/yworld_jobs.h>

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SERVER_MAX_ROOMS 16U
#define SERVER_DEFAULT_PORT 7777U
#define SERVER_DEFAULT_WORLDS 2U
#define SERVER_DEFAULT_TICK_RATE 60U

#define RECIPE_ACTOR ((ASSET_ID){.hi = 0x5E5E000100000001ULL, .lo = 0xABCDEF0100000001ULL})

enum {
    RPC_MOVE_INPUT = 1,
    RPC_ROOM_EVENT = 2,
};

typedef struct ROOM_ACTOR_COMP {
    Vector3 position;
    Quaternion rotation;
    i32 health;
    u32 score;
    u32 server_secret;  // Not marked YPROP_NETWORK: stays server-only.
} ROOM_ACTOR_COMP;

#define ROOM_ACTOR_DEFAULT ((ROOM_ACTOR_COMP){ \
    .position = {0.0f, 0.0f, 0.0f},            \
    .rotation = {0.0f, 0.0f, 0.0f, 1.0f},      \
    .health = 100,                             \
    .score = 0,                                \
    .server_secret = 0,                        \
})

YPROPERTY_STRUCT(ROOM_ACTOR_COMP, ROOM_ACTOR_DEFAULT,
    YPROPERTY_VEC3(ROOM_ACTOR_COMP, position, YPROP_ALL),
    YPROPERTY_QUAT(ROOM_ACTOR_COMP, rotation, YPROP_ALL),
    YPROPERTY_I32(ROOM_ACTOR_COMP, health, YPROP_ALL),
    YPROPERTY_U32(ROOM_ACTOR_COMP, score, YPROP_ALL),
    YPROPERTY_U32(ROOM_ACTOR_COMP, server_secret, YPROP_INSPECT));

typedef struct MOVE_INPUT_RPC {
    Vector3 velocity;
    u32 input_seq;
} MOVE_INPUT_RPC;

#define MOVE_INPUT_RPC_DEFAULT ((MOVE_INPUT_RPC){0})

YPROPERTY_STRUCT(MOVE_INPUT_RPC, MOVE_INPUT_RPC_DEFAULT,
    YPROPERTY_VEC3(MOVE_INPUT_RPC, velocity, YPROP_ALL),
    YPROPERTY_U32(MOVE_INPUT_RPC, input_seq, YPROP_ALL));

typedef struct ROOM_EVENT_RPC {
    u32 event_code;
    u32 value;
} ROOM_EVENT_RPC;

#define ROOM_EVENT_RPC_DEFAULT ((ROOM_EVENT_RPC){0})

YPROPERTY_STRUCT(ROOM_EVENT_RPC, ROOM_EVENT_RPC_DEFAULT,
    YPROPERTY_U32(ROOM_EVENT_RPC, event_code, YPROP_ALL),
    YPROPERTY_U32(ROOM_EVENT_RPC, value, YPROP_ALL));

typedef struct SERVER_ROOM {
    u32 room_id;
    u16 port;
    YWORLD* world;
    COMPONENT_ID actor_comp;
    NET_TRANSPORT transport;
    YNET_ENDPOINT* endpoint;
    NET_REPL_CONTEXT* repl;
    NET_RPC_CONTEXT* rpc;
    YFIXED_STEPPER stepper;
    ENTITY_HANDLE anchor_entity;
    NET_ID anchor_net_id;
    u32 move_rpcs_applied;
} SERVER_ROOM;

static volatile sig_atomic_t g_stop_requested = 0;

static void on_sigint(int sig) {
    (void)sig;
    g_stop_requested = 1;
}

static void server_on_move_input(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    NET_ID target_net_id,
    ENTITY_HANDLE target_entity,
    const void* params,
    u32 params_size,
    void* user_data) {
    (void)rpc;
    (void)sender_peer;
    (void)target_net_id;
    (void)params_size;
    SERVER_ROOM* room = (SERVER_ROOM*)user_data;
    const MOVE_INPUT_RPC* in = (const MOVE_INPUT_RPC*)params;
    ROOM_ACTOR_COMP* actor = (ROOM_ACTOR_COMP*)yworld_get(room->world, target_entity, room->actor_comp);
    if (!actor) return;
    f32 dt = (f32)room->stepper.fixed_dt;
    actor->position.x += in->velocity.x * dt;
    actor->position.y += in->velocity.y * dt;
    actor->position.z += in->velocity.z * dt;
    actor->score = in->input_seq;
    room->move_rpcs_applied++;
}

static void room_tick_fn(YWORLD* world, f64 dt, u64 tick, void* user_data) {
    (void)dt;
    SERVER_ROOM* room = (SERVER_ROOM*)user_data;
    ROOM_ACTOR_COMP* actor = (ROOM_ACTOR_COMP*)yworld_get(world, room->anchor_entity, room->actor_comp);
    if (actor) {
        f32 t = (f32)tick * (f32)dt;
        actor->position.x = cosf(t + (f32)room->room_id) * 4.0f;
        actor->position.z = sinf(t + (f32)room->room_id) * 4.0f;
        actor->health = 100 - (i32)(tick % 10U);
        actor->server_secret = (u32)(room->room_id * 1000U + tick);
    }
}

static b8 room_init(SERVER_ROOM* room, u32 room_id, u16 requested_port, u32 tick_rate, f64 now_s) {
    memset(room, 0, sizeof(*room));
    room->room_id = room_id;

    room->world = yworld_create(0);
    if (!room->world) return false;
    room->actor_comp = yworld_component_register(room->world, &COMPONENT_DESC_OF(ROOM_ACTOR_COMP, .properties = YSTRUCT_OF(ROOM_ACTOR_COMP)));
    if (room->actor_comp == COMPONENT_ID_INVALID) return false;

    NET_TRANSPORT_UDP_CONFIG udp_cfg = {
        .socket = {
            .bind_address = net_address_loopback_v4(requested_port),
        },
        .max_peers = 32U,
        .rx_queue_capacity = 256U,
        .accept_unknown_peers = true,
    };
    if (!net_transport_udp_create(&udp_cfg, &room->transport)) return false;
    room->port = net_transport_udp_local_address(&room->transport).port;

    YNET_CONFIG ep_cfg = {
        .transport = &room->transport,
        .max_peers = 32U,
        .accept_incoming = true,
    };
    room->endpoint = ynet_endpoint_create(&ep_cfg);
    if (!room->endpoint) return false;

    NET_REPL_CONFIG repl_cfg = {
        .world = room->world,
        .endpoint = room->endpoint,
        .is_server = true,
        .max_entities = 128U,
        .max_clients = 32U,
    };
    room->repl = net_repl_create(&repl_cfg);
    if (!room->repl) return false;
    if (!net_repl_register_component(room->repl, room->actor_comp)) return false;

    NET_RPC_CONFIG rpc_cfg = {
        .repl = room->repl,
    };
    room->rpc = net_rpc_create(&rpc_cfg);
    if (!room->rpc) return false;

    NET_RPC_DESC move_desc = {
        .rpc_id = RPC_MOVE_INPUT,
        .name = "move_input",
        .direction = NET_RPC_DIR_CLIENT_TO_SERVER,
        .reliability = NET_RPC_RELIABLE_ORDERED,
        .auth = NET_RPC_AUTH_OWNER_ONLY,
        .params_desc = YSTRUCT_OF(MOVE_INPUT_RPC),
        .max_calls_per_sec = 120.0f,
        .burst_capacity = 32U,
        .handler = server_on_move_input,
        .user_data = room,
    };
    if (!net_rpc_register(room->rpc, &move_desc)) return false;

    ROOM_ACTOR_COMP initial = ROOM_ACTOR_DEFAULT;
    initial.position.x = 4.0f;
    initial.server_secret = 0xCAFE0000U + room_id;
    room->anchor_entity = yworld_spawn(room->world, (COMPONENT_VALUE[]){{room->actor_comp, &initial}}, 1U);
    if (!entity_handle_is_valid(room->anchor_entity)) return false;
    room->anchor_net_id = net_repl_spawn(room->repl, room->anchor_entity, RECIPE_ACTOR, YNET_PEER_HANDLE_INVALID);
    if (!net_id_is_valid(room->anchor_net_id)) return false;

    yfixed_stepper_init(&room->stepper, 1.0 / (f64)tick_rate, 4U);
    (void)now_s;
    return true;
}

static void room_pump(SERVER_ROOM* room, f64 now_s, b8 advance_tick) {
    ynet_update(room->endpoint, now_s);
    YNET_EVENT ev;
    while (ynet_poll_event(room->endpoint, &ev)) {
        if (ev.type == YNET_EVENT_CONNECTED) {
            net_repl_on_peer_connected(room->repl, ev.peer, now_s);
            net_repl_set_owner(room->repl, room->anchor_net_id, ev.peer);
        } else if (ev.type == YNET_EVENT_DISCONNECTED) {
            net_rpc_on_peer_disconnected(room->rpc, ev.peer);
            net_repl_on_peer_disconnected(room->repl, ev.peer);
        } else if (ev.type == YNET_EVENT_MESSAGE) {
            if (!net_repl_handle_message(room->repl, ev.peer, ev.channel_id, ev.data, ev.data_size, now_s)) {
                net_rpc_handle_message(room->rpc, ev.peer, ev.channel_id, ev.data, ev.data_size, now_s);
            }
        }
    }
    if (advance_tick) {
        room->stepper.tick++;
        room_tick_fn(room->world, room->stepper.fixed_dt, room->stepper.tick, room);
        yworld_flush(room->world);
        net_repl_server_tick(room->repl, now_s);
    }
}

static void room_shutdown(SERVER_ROOM* room) {
    net_rpc_destroy(room->rpc);
    net_repl_destroy(room->repl);
    ynet_endpoint_destroy(room->endpoint);
    net_transport_shutdown(&room->transport);
    if (room->world) yworld_destroy(room->world);
    memset(room, 0, sizeof(*room));
}

typedef struct SELF_TEST_CLIENT {
    u32 room_events;
    u32 last_event_code;
} SELF_TEST_CLIENT;

static void client_on_room_event(
    NET_RPC_CONTEXT* rpc,
    YNET_PEER_HANDLE sender_peer,
    NET_ID target_net_id,
    ENTITY_HANDLE target_entity,
    const void* params,
    u32 params_size,
    void* user_data) {
    (void)rpc;
    (void)sender_peer;
    (void)target_net_id;
    (void)target_entity;
    (void)params_size;
    SELF_TEST_CLIENT* cli = (SELF_TEST_CLIENT*)user_data;
    const ROOM_EVENT_RPC* ev = (const ROOM_EVENT_RPC*)params;
    cli->room_events++;
    cli->last_event_code = ev->event_code;
}

static b8 run_self_test(SERVER_ROOM* room, f64* io_now_s) {
    b8 ok = false;
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    NET_RPC_DESC ev_desc = {
        .rpc_id = RPC_ROOM_EVENT,
        .name = "room_event",
        .direction = NET_RPC_DIR_SERVER_TO_CLIENT,
        .reliability = NET_RPC_RELIABLE_ORDERED,
        .params_desc = YSTRUCT_OF(ROOM_EVENT_RPC),
        .handler = client_on_room_event,
    };
    if (!net_rpc_register(room->rpc, &ev_desc)) return false;

    YWORLD* cw = yworld_create(0);
    COMPONENT_ID c_actor = yworld_component_register(cw, &COMPONENT_DESC_OF(ROOM_ACTOR_COMP, .properties = YSTRUCT_OF(ROOM_ACTOR_COMP)));

    NET_TRANSPORT c_trans = {0};
    NET_TRANSPORT_UDP_CONFIG c_udp = {
        .socket = {.bind_address = net_address_loopback_v4(0)},
        .max_peers = 4U,
        .rx_queue_capacity = 128U,
    };
    YNET_ENDPOINT* c_ep = 0;
    NET_REPL_CONTEXT* c_repl = 0;
    NET_RPC_CONTEXT* c_rpc = 0;
    SELF_TEST_CLIENT cli_state = {0};

    if (!net_transport_udp_create(&c_udp, &c_trans)) goto cleanup;
    NET_ADDRESS srv_addr = net_address_loopback_v4(room->port);
    NET_PEER_ID srv_peer_id = net_transport_udp_add_peer(&c_trans, &srv_addr);
    if (!net_peer_id_is_valid(srv_peer_id)) goto cleanup;

    c_ep = ynet_endpoint_create(&(YNET_CONFIG){.transport = &c_trans, .max_peers = 4U, .accept_incoming = false});
    c_repl = net_repl_create(&(NET_REPL_CONFIG){.world = cw, .endpoint = c_ep, .is_server = false, .max_entities = 128U});
    c_rpc = net_rpc_create(&(NET_RPC_CONFIG){.repl = c_repl});
    if (!c_ep || !c_repl || !c_rpc) goto cleanup;

    ev_desc.user_data = &cli_state;
    if (!net_rpc_register(c_rpc, &ev_desc)) goto cleanup;
    NET_RPC_DESC move_desc = {
        .rpc_id = RPC_MOVE_INPUT,
        .name = "move_input",
        .direction = NET_RPC_DIR_CLIENT_TO_SERVER,
        .reliability = NET_RPC_RELIABLE_ORDERED,
        .params_desc = YSTRUCT_OF(MOVE_INPUT_RPC),
        .handler = server_on_move_input,
    };
    if (!net_rpc_register(c_rpc, &move_desc)) goto cleanup;

    YNET_PEER_HANDLE srv_handle = YNET_PEER_HANDLE_INVALID;
    if (ynet_connect(c_ep, srv_peer_id, *io_now_s, &srv_handle) != YNET_OK) goto cleanup;

    b8 connected = false;
    b8 sent_move = false;
    b8 sent_event = false;
    for (u32 step = 0; step < 80U; ++step) {
        *io_now_s += 1.0 / 60.0;
        room_pump(room, *io_now_s, (step % 2U) == 0U);
        ynet_update(c_ep, *io_now_s);
        YNET_EVENT ev;
        while (ynet_poll_event(c_ep, &ev)) {
            if (ev.type == YNET_EVENT_CONNECTED) {
                connected = true;
                net_repl_on_peer_connected(c_repl, ev.peer, *io_now_s);
            } else if (ev.type == YNET_EVENT_MESSAGE) {
                if (!net_repl_handle_message(c_repl, ev.peer, ev.channel_id, ev.data, ev.data_size, *io_now_s)) {
                    net_rpc_handle_message(c_rpc, ev.peer, ev.channel_id, ev.data, ev.data_size, *io_now_s);
                }
            }
        }
        net_repl_client_tick(c_repl, *io_now_s);

        ENTITY_HANDLE c_ent = net_repl_resolve(c_repl, room->anchor_net_id);
        if (connected && !sent_move && entity_handle_is_valid(c_ent)) {
            MOVE_INPUT_RPC mv = {.velocity = {1.0f, 0.0f, 2.0f}, .input_seq = 42U};
            if (net_rpc_call(c_rpc, srv_handle, room->anchor_net_id, RPC_MOVE_INPUT, &mv, sizeof(mv), *io_now_s) == NET_RPC_OK) {
                sent_move = true;
            }
        }
        if (connected && !sent_event && ynet_peer_count(room->endpoint) > 0U && step > 10U) {
            ROOM_EVENT_RPC re = {.event_code = 777U, .value = 1U};
            if (net_rpc_broadcast(room->rpc, room->anchor_net_id, RPC_ROOM_EVENT, &re, sizeof(re), YNET_PEER_HANDLE_INVALID, *io_now_s) == 1U) {
                sent_event = true;
            }
        }
        platform_sleep(1);
    }

    // Converge final snapshot without advancing room tick.
    for (u32 step = 0; step < 15U; ++step) {
        *io_now_s += 1.0 / 60.0;
        room_pump(room, *io_now_s, false);
        ynet_update(c_ep, *io_now_s);
        YNET_EVENT ev;
        while (ynet_poll_event(c_ep, &ev)) {
            if (ev.type == YNET_EVENT_MESSAGE) {
                if (!net_repl_handle_message(c_repl, ev.peer, ev.channel_id, ev.data, ev.data_size, *io_now_s)) {
                    net_rpc_handle_message(c_rpc, ev.peer, ev.channel_id, ev.data, ev.data_size, *io_now_s);
                }
            }
        }
        net_repl_client_tick(c_repl, *io_now_s);
        platform_sleep(1);
    }

    ENTITY_HANDLE c_ent = net_repl_resolve(c_repl, room->anchor_net_id);
    const ROOM_ACTOR_COMP* s_actor = (const ROOM_ACTOR_COMP*)yworld_get(room->world, room->anchor_entity, room->actor_comp);
    const ROOM_ACTOR_COMP* c_actor_ptr = entity_handle_is_valid(c_ent) ? (const ROOM_ACTOR_COMP*)yworld_get(cw, c_ent, c_actor) : 0;

    NET_REPL_STATS rs = {0}, cs = {0};
    net_repl_stats(room->repl, &rs);
    net_repl_stats(c_repl, &cs);

    if (connected && s_actor && c_actor_ptr &&
        room->move_rpcs_applied == 1U &&
        cli_state.room_events == 1U && cli_state.last_event_code == 777U &&
        c_actor_ptr->health == s_actor->health &&
        c_actor_ptr->score == 42U &&
        c_actor_ptr->server_secret == 0U &&  // Non-YPROP_NETWORK stayed server-only.
        fabsf(c_actor_ptr->position.x - s_actor->position.x) < 1e-4f &&
        fabsf(c_actor_ptr->position.z - s_actor->position.z) < 1e-4f &&
        cs.spawns_received == 1U && rs.snapshots_sent > 0U) {
        ok = true;
    } else {
        PRINT_ERROR("headless_server self-test failed: conn=%d move=%u ev=%u code=%u spawns=%llu snaps=%llu",
                    connected, room->move_rpcs_applied, cli_state.room_events, cli_state.last_event_code,
                    (unsigned long long)cs.spawns_received, (unsigned long long)rs.snapshots_sent);
    }

cleanup:
    net_rpc_destroy(c_rpc);
    net_repl_destroy(c_repl);
    ynet_endpoint_destroy(c_ep);
    net_transport_shutdown(&c_trans);
    if (cw) yworld_destroy(cw);

    if (!ymemory_checkpoint_end(&cp, "headless_server self-test")) {
        ok = false;
    }
    return ok;
}

int main(int argc, char** argv) {
    u16 base_port = SERVER_DEFAULT_PORT;
    u32 world_count = SERVER_DEFAULT_WORLDS;
    u32 tick_rate = SERVER_DEFAULT_TICK_RATE;
    u64 max_ticks = 0ULL;
    b8 self_test = false;

    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "--port=", 7) == 0) {
            base_port = (u16)strtoul(argv[i] + 7, 0, 10);
        } else if (strncmp(argv[i], "--worlds=", 9) == 0) {
            world_count = (u32)strtoul(argv[i] + 9, 0, 10);
        } else if (strncmp(argv[i], "--tick-rate=", 12) == 0) {
            tick_rate = (u32)strtoul(argv[i] + 12, 0, 10);
        } else if (strncmp(argv[i], "--max-ticks=", 12) == 0) {
            max_ticks = (u64)strtoull(argv[i] + 12, 0, 10);
        } else if (strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        }
    }

    if (world_count == 0U || world_count > SERVER_MAX_ROOMS) world_count = SERVER_DEFAULT_WORLDS;
    if (tick_rate == 0U || tick_rate > 240U) tick_rate = SERVER_DEFAULT_TICK_RATE;

    signal(SIGINT, on_sigint);

    MEMORY_SYSTEM_CONFIG mem_cfg = {0};
    if (!memory_system_init(mem_cfg)) {
        fprintf(stderr, "headless_server: memory_system_init failed\n");
        return 1;
    }
    if (!yname_system_init() || !net_socket_system_init()) {
        fprintf(stderr, "headless_server: subsystem init failed\n");
        return 1;
    }

    struct RENDER_SCENE* headless_scene = render_scene_create(false);
    if (!headless_scene || render_scene_has_gpu(headless_scene)) {
        fprintf(stderr, "headless_server: expected headless render_scene without GPU\n");
        return 1;
    }

    f64 now_s = platform_get_absolute_time();
    SERVER_ROOM rooms[SERVER_MAX_ROOMS];
    for (u32 i = 0; i < world_count; ++i) {
        u16 port = base_port == 0U ? 0U : (u16)(base_port + i);
        if (!room_init(&rooms[i], i, port, tick_rate, now_s)) {
            fprintf(stderr, "headless_server: failed to initialize room %u\n", i);
            for (u32 j = 0; j < i; ++j) room_shutdown(&rooms[j]);
            render_scene_destroy(headless_scene);
            net_socket_system_shutdown();
            yname_system_shutdown();
            memory_system_shutdown(0);
            return 1;
        }
        printf("headless_server: room %u listening on UDP 127.0.0.1:%u (%u Hz, attach_gpu=false)\n",
               i, (unsigned)rooms[i].port, (unsigned)tick_rate);
    }
    fflush(stdout);

    int exit_code = 0;
    if (self_test) {
        if (!run_self_test(&rooms[0], &now_s)) {
            exit_code = 1;
        } else {
            printf("headless_server: self-test PASSED across %u rooms\n", (unsigned)world_count);
        }
    } else {
        u64 ticks_done = 0ULL;
        u64 sleep_ms = (u64)(1000.0 / (f64)tick_rate);
        if (sleep_ms == 0ULL) sleep_ms = 1ULL;
        while (!g_stop_requested && (max_ticks == 0ULL || ticks_done < max_ticks)) {
            now_s = platform_get_absolute_time();
            for (u32 i = 0; i < world_count; ++i) {
                room_pump(&rooms[i], now_s, true);
            }
            ticks_done++;
            if (max_ticks == 0ULL || ticks_done < max_ticks) {
                platform_sleep(sleep_ms);
            }
        }
        for (u32 i = 0; i < world_count; ++i) {
            NET_REPL_STATS rs = {0};
            net_repl_stats(rooms[i].repl, &rs);
            printf("headless_server: room %u stopped at tick %u (snaps=%llu, bytes=%llu, entities=%u)\n",
                   i, rs.current_tick,
                   (unsigned long long)rs.snapshots_sent,
                   (unsigned long long)rs.snapshot_bytes_sent,
                   rs.active_entities);
        }
    }

    for (u32 i = 0; i < world_count; ++i) {
        room_shutdown(&rooms[i]);
    }
    render_scene_destroy(headless_scene);
    net_socket_system_shutdown();
    yname_system_shutdown();
    memory_system_shutdown(0);
    return exit_code;
}
