#include "wasm_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <input/input_action.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scripting/script_components.h>
#include <scripting/script_wasm.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_backend.h>

#include <string.h>

#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)

extern const u8 g_wasm_fixture_v1[];
extern const u64 g_wasm_fixture_v1_size;
extern const u8 g_wasm_fixture_v2[];
extern const u64 g_wasm_fixture_v2_size;
extern const u8 g_wasm_fixture_hostile[];
extern const u64 g_wasm_fixture_hostile_size;
extern const u8 g_wasm_sample_c_spinner[];
extern const u64 g_wasm_sample_c_spinner_size;
extern const u8 g_wasm_sample_zig_spinner[];
extern const u64 g_wasm_sample_zig_spinner_size;
extern const u8 g_wasm_sample_rust_spinner[];
extern const u64 g_wasm_sample_rust_spinner_size;

// ---- Injectable physics/audio ops for standalone verification ----

typedef struct WASM_TEST_SERVICES {
    u32 raycast_calls;
    u32 force_calls;
    u32 impulse_calls;
    u32 torque_calls;
    u32 velocity_calls;
    u32 audio_play_calls;
    u32 audio_stop_calls;
    u32 audio_pause_calls;
    b8 audio_playing;
} WASM_TEST_SERVICES;

static b8 svc_raycast(void* ctx, Vector3 origin, Vector3 direction, f32 max_distance, YHOST_RAY_HIT* out_hit) {
    (void)origin;
    (void)direction;
    (void)max_distance;
    WASM_TEST_SERVICES* s = ctx;
    ++s->raycast_calls;
    *out_hit = (YHOST_RAY_HIT){
        .entity = (ENTITY_HANDLE){1, 1},
        .position = {{{0.0f, 0.0f, 5.0f}}},
        .normal = {{{0.0f, 0.0f, -1.0f}}},
        .distance = 5.0f,
    };
    return true;
}
static b8 svc_force(void* ctx, ENTITY_HANDLE e, Vector3 f) {
    (void)e;
    (void)f;
    ++((WASM_TEST_SERVICES*)ctx)->force_calls;
    return true;
}
static b8 svc_impulse(void* ctx, ENTITY_HANDLE e, Vector3 im) {
    (void)e;
    (void)im;
    ++((WASM_TEST_SERVICES*)ctx)->impulse_calls;
    return true;
}
static b8 svc_torque(void* ctx, ENTITY_HANDLE e, Vector3 tq) {
    (void)e;
    (void)tq;
    ++((WASM_TEST_SERVICES*)ctx)->torque_calls;
    return true;
}
static b8 svc_velocity(void* ctx, ENTITY_HANDLE e, Vector3 lin, Vector3 ang) {
    (void)e;
    (void)lin;
    (void)ang;
    ++((WASM_TEST_SERVICES*)ctx)->velocity_calls;
    return true;
}
static b8 svc_audio_play(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    WASM_TEST_SERVICES* s = ctx;
    ++s->audio_play_calls;
    s->audio_playing = true;
    return true;
}
static b8 svc_audio_stop(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    WASM_TEST_SERVICES* s = ctx;
    ++s->audio_stop_calls;
    s->audio_playing = false;
    return true;
}
static void svc_audio_pause(void* ctx, ENTITY_HANDLE e, b8 p) {
    (void)e;
    (void)p;
    ++((WASM_TEST_SERVICES*)ctx)->audio_pause_calls;
}
static b8 svc_audio_is_playing(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    return ((WASM_TEST_SERVICES*)ctx)->audio_playing;
}

static const YHOST_PHYSICS_OPS g_phys_ops = {
    .raycast = svc_raycast,
    .force_add = svc_force,
    .impulse_add = svc_impulse,
    .torque_add = svc_torque,
    .velocity_set = svc_velocity,
};
static const YHOST_AUDIO_OPS g_audio_ops = {
    .play = svc_audio_play,
    .stop = svc_audio_stop,
    .pause = svc_audio_pause,
    .is_playing = svc_audio_is_playing,
};

// Mirrors SpinnerState in C/Zig/Rust sample scripts.
typedef struct SAMPLE_SPINNER_STATE {
    f32 accum_time;
    u32 fixed_ticks;
    u32 destroyed;
} SAMPLE_SPINNER_STATE;

typedef struct FIXTURE_STATE_V1 {
    i32 ticks;
    f32 accum;
    u32 saw_input_down;
    u32 saw_raycast_hit;
    u32 saw_audio_playing;
    u32 saw_prop_roundtrip;
    u32 saw_spawn_ok;
    u32 saw_event;
    u64 spawned;
} FIXTURE_STATE_V1;

static u8 test_wasm_samples_parity(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    expect_to_be_true(script_wasm_is_available());
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    expect_to_be_true(rt != 0);
    YSCRIPT_BACKEND_ID wasm_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_wasm_backend_register(rt, 0, &wasm_id));

    const struct {
        const char* label;
        const u8* bytes;
        u64 size;
    } samples[3] = {
        {"spinner_c", g_wasm_sample_c_spinner, g_wasm_sample_c_spinner_size},
        {"spinner_zig", g_wasm_sample_zig_spinner, g_wasm_sample_zig_spinner_size},
        {"spinner_rust", g_wasm_sample_rust_spinner, g_wasm_sample_rust_spinner_size},
    };

    Vector3 final_pos[3] = {0};
    Quaternion final_rot[3] = {0};

    for (u32 s = 0; s < 3U; ++s) {
        SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
        expect_to_be_true(tree != 0);
        COMPONENT_ID script_id = script_components_register(tree->world);
        YSCRIPT_WORLD_HANDLE hw = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});
        expect_to_be_true(yscript_world_handle_is_valid(hw));

        YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
        YSCRIPT_MODULE_DESC mdesc = {
            .name = samples[s].label,
            .bytes = samples[s].bytes,
            .byte_size = samples[s].size,
            .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
            .memory_cap_bytes = 512ULL * 1024ULL,
            .tick_fuel_budget = 200000ULL,
        };
        expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, wasm_id, &mdesc, &mod));

        const YSTRUCT_DESC* schema = yscript_module_reflect(rt, mod);
        expect_to_be_true(schema != 0);
        expect_should_be(4LL, (long long)schema->property_count);
        expect_should_be(44LL, (long long)schema->size);
        expect_to_be_true(ystruct_property_find(schema, yname_hash("speed")) != 0);
        expect_to_be_true(ystruct_property_find(schema, yname_hash("bob_height")) != 0);
        expect_to_be_true(ystruct_property_find(schema, yname_hash("enabled")) != 0);
        expect_to_be_true(ystruct_property_find(schema, yname_hash("label")) != 0);

        SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
        sc.backend_name = yname_create(YSCRIPT_BACKEND_WASM_NAME);
        sc.backend_id = wasm_id;
        sc.module_handle = mod;
        f32 override_speed = 180.0f;
        expect_to_be_true(script_override_set(&sc, yname_create("speed"), YPROPERTY_TYPE_F32, &override_speed, sizeof(override_speed)));

        TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
        ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
            {tree->transform, &tr},
            {script_id, &sc},
        }, 2);
        expect_to_be_true(entity_handle_is_valid(ent));

        SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, hw, tree->world, script_id);
        expect_to_be_true(runner != 0);

        // Run fixed update + update ticks through SCRIPT_WORLD_RUNNER.
        script_world_runner_fixed_update(runner, 0.016f, 0.016, 1);
        script_world_runner_update(runner, 0.5f, 0.5, 1);
        expect_should_be(1LL, (long long)script_world_runner_active_count(runner));

        SCRIPT_COMP* live_sc = yworld_get(tree->world, ent, script_id);
        expect_to_be_true(live_sc != 0 && yscript_instance_handle_is_valid(live_sc->instance_handle));
        expect_to_be_true(script_wasm_instance_last_fuel_used(rt, live_sc->instance_handle) > 0);

        // Emit "boost" event (+90 speed -> 270 deg/s), then tick another 0.5s.
        YSCRIPT_EVENT ev = {.name = yname_create("boost"), .sender = ent, .payload = {.u64_val = {90ULL, 0ULL}}};
        expect_to_be_true(yhost_event_emit(hw, &ev));
        script_world_runner_update(runner, 0.5f, 1.0, 2);

        f32 cur_speed = 0.0f;
        expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &cur_speed, sizeof(cur_speed)));
        expect_float_to_be(270.0f, cur_speed);

        // Verify snapshot contains exact accum_time=1.0, fixed_ticks=1, destroyed=0.
        u8 snap[64] = {0};
        u64 snap_sz = 0;
        expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live_sc->instance_handle, snap, sizeof(snap), &snap_sz));
        expect_should_be((long long)(sizeof(YWASM_SNAPSHOT_HEADER) + sizeof(SAMPLE_SPINNER_STATE)), (long long)snap_sz);
        SAMPLE_SPINNER_STATE st = {0};
        memcpy(&st, snap + sizeof(YWASM_SNAPSHOT_HEADER), sizeof(st));
        expect_float_to_be(1.0f, st.accum_time);
        expect_should_be(1LL, (long long)st.fixed_ticks);
        expect_should_be(0LL, (long long)st.destroyed);

        const TRANSFORM_COMP* out_tr = yworld_get(tree->world, ent, tree->transform);
        expect_to_be_true(out_tr != 0);
        final_pos[s] = out_tr->position;
        final_rot[s] = out_tr->rotation;
        expect_float_to_be(0.5f, out_tr->position.y);
        expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));

        SCRIPT_WASM_MEMORY_STATS mstats = {0};
        expect_to_be_true(script_wasm_module_memory_stats(rt, mod, &mstats));
        expect_to_be_true(mstats.heap_used > 0 && mstats.heap_used <= mstats.heap_cap);
        expect_should_be(1LL, (long long)mstats.instance_count);

        script_world_runner_destroy(runner);
        expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_unload(rt, mod));
        expect_should_be((long long)YSCRIPT_OK, (long long)yhost_world_unregister(hw));
        scene_tree_destroy(tree);
    }

    // Assert exact C == Zig == Rust parity.
    for (u32 s = 1; s < 3U; ++s) {
        expect_float_to_be(final_pos[0].x, final_pos[s].x);
        expect_float_to_be(final_pos[0].y, final_pos[s].y);
        expect_float_to_be(final_pos[0].z, final_pos[s].z);
        expect_float_to_be(final_rot[0].x, final_rot[s].x);
        expect_float_to_be(final_rot[0].y, final_rot[s].y);
        expect_float_to_be(final_rot[0].z, final_rot[s].z);
        expect_float_to_be(final_rot[0].w, final_rot[s].w);
    }

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_wasm_samples_parity"));
    return true;
}

static u8 test_wasm_yhost_and_properties(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID wasm_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_wasm_backend_register(rt, 0, &wasm_id));

    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    COMPONENT_ID script_id = script_components_register(tree->world);

    INPUT_ACTION_MAP input_map = {0};
    input_action_map_init(&input_map);
    INPUT_ACTION jump = input_action_add(&input_map, "jump", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION_SNAPSHOT input_snap = {0};
    input_action_snapshot_begin(&input_snap, 1);
    input_action_set(&input_snap, jump, true, (Vector2){{{1.0f, 0.0f}}});

    WASM_TEST_SERVICES svcs = {0};
    YSCRIPT_WORLD_HANDLE hw = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .tree = tree,
        .input_map = &input_map,
        .input_snapshot = &input_snap,
        .physics_ops = &g_phys_ops,
        .physics_ops_ctx = &svcs,
        .audio_ops = &g_audio_ops,
        .audio_ops_ctx = &svcs,
    });

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, wasm_id, &(YSCRIPT_MODULE_DESC){
        .name = "fixture_v1",
        .bytes = g_wasm_fixture_v1,
        .byte_size = g_wasm_fixture_v1_size,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &mod));

    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.backend_id = wasm_id;
    sc.module_handle = mod;
    TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
    ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
        {tree->transform, &tr},
        {script_id, &sc},
    }, 2);

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, hw, tree->world, script_id);
    script_world_runner_update(runner, 0.25f, 0.25, 1);

    SCRIPT_COMP* live_sc = yworld_get(tree->world, ent, script_id);
    expect_to_be_true(live_sc != 0);

    // Property set/get/reset round-trip.
    f32 speed = 99.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, live_sc->instance_handle, yname_hash("speed"), &speed, sizeof(speed)));
    f32 got_speed = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_float_to_be(99.0f, got_speed);
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_reset(rt, live_sc->instance_handle, yname_hash("speed")));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_float_to_be(10.0f, got_speed);

    // Verify all yhost_* calls executed inside guest.
    u8 snap[128] = {0};
    u64 snap_sz = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live_sc->instance_handle, snap, sizeof(snap), &snap_sz));
    FIXTURE_STATE_V1 st = {0};
    memcpy(&st, snap + sizeof(YWASM_SNAPSHOT_HEADER), sizeof(st));
    expect_should_be(1LL, (long long)st.saw_spawn_ok);
    expect_should_be(1LL, (long long)st.saw_prop_roundtrip);
    expect_should_be(1LL, (long long)st.saw_input_down);
    expect_should_be(1LL, (long long)st.saw_raycast_hit);
    expect_should_be(1LL, (long long)st.saw_audio_playing);
    expect_should_be(1LL, (long long)st.saw_event);
    expect_should_be(1LL, (long long)st.ticks);
    expect_should_be(1LL, (long long)svcs.raycast_calls);
    expect_should_be(1LL, (long long)svcs.force_calls);
    expect_should_be(1LL, (long long)svcs.impulse_calls);
    expect_should_be(1LL, (long long)svcs.torque_calls);
    expect_should_be(1LL, (long long)svcs.velocity_calls);
    expect_should_be(1LL, (long long)svcs.audio_play_calls);
    expect_should_be(1LL, (long long)svcs.audio_pause_calls);
    expect_should_be(1LL, (long long)svcs.audio_stop_calls);

    // Test deterministic snapshot restore.
    script_world_runner_update(runner, 0.25f, 0.50, 2);
    script_world_runner_update(runner, 0.25f, 0.75, 3);
    u8 snap2[128] = {0};
    u64 snap2_sz = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live_sc->instance_handle, snap2, sizeof(snap2), &snap2_sz));
    FIXTURE_STATE_V1 st2 = {0};
    memcpy(&st2, snap2 + sizeof(YWASM_SNAPSHOT_HEADER), sizeof(st2));
    expect_should_be(3LL, (long long)st2.ticks);

    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_restore(rt, live_sc->instance_handle, snap, snap_sz));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live_sc->instance_handle, snap2, sizeof(snap2), &snap2_sz));
    memcpy(&st2, snap2 + sizeof(YWASM_SNAPSHOT_HEADER), sizeof(st2));
    expect_should_be(1LL, (long long)st2.ticks);
    expect_float_to_be(st.accum, st2.accum);

    script_world_runner_destroy(runner);
    scene_tree_destroy(tree);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_wasm_yhost_and_properties"));
    return true;
}

static u8 test_wasm_hot_reload_and_rollback(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID wasm_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_wasm_backend_register(rt, 0, &wasm_id));

    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    YSCRIPT_WORLD_HANDLE hw = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});
    TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
    ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &tr}}, 1);

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, wasm_id, &(YSCRIPT_MODULE_DESC){
        .name = "reload_mod",
        .bytes = g_wasm_fixture_v1,
        .byte_size = g_wasm_fixture_v1_size,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &mod));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, ent, &inst));

    f32 speed = 33.5f;
    i32 count = 7;
    char label[32] = "preserved";
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("speed"), &speed, sizeof(speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("count"), &count, sizeof(count)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("label"), label, sizeof(label)));

    // Failed reload with garbage bytes must leave v1 completely intact.
    const u8 bad_wasm[] = {0x00, 0x01, 0x02, 0x03};
    expect_should_be((long long)YSCRIPT_ERR_LOAD_FAILED, (long long)yscript_module_reload(rt, mod, &(YSCRIPT_MODULE_DESC){
        .name = "reload_mod",
        .bytes = bad_wasm,
        .byte_size = sizeof(bad_wasm),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }));
    f32 still_speed = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("speed"), &still_speed, sizeof(still_speed)));
    expect_float_to_be(33.5f, still_speed);

    // Hot-reload v1 -> v2: instance handle stays valid; speed -> velocity, count i32->f32, bonus default=42.5f.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_reload(rt, mod, &(YSCRIPT_MODULE_DESC){
        .name = "reload_mod",
        .bytes = g_wasm_fixture_v2,
        .byte_size = g_wasm_fixture_v2_size,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));

    f32 vel = 0.0f, fcount = 0.0f, bonus = 0.0f;
    b8 active = false;
    char got_label[32] = {0};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("velocity"), &vel, sizeof(vel)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("count"), &fcount, sizeof(fcount)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("active"), &active, sizeof(active)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("bonus"), &bonus, sizeof(bonus)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("label"), got_label, sizeof(got_label)));
    expect_float_to_be(33.5f, vel);
    expect_float_to_be(7.0f, fcount);
    expect_to_be_true(active);
    expect_float_to_be(42.5f, bonus);
    expect_to_be_true(strcmp(got_label, "preserved") == 0);

    // Run v2 on_update to confirm migrated values drive entity transform.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){
        .world = hw,
        .entity = ent,
        .delta_time = 1.0f,
    }));
    const TRANSFORM_COMP* out_tr = yworld_get(tree->world, ent, tree->transform);
    expect_float_to_be(33.5f, out_tr->position.x);
    expect_float_to_be(42.5f, out_tr->position.y);

    scene_tree_destroy(tree);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_wasm_hot_reload_and_rollback"));
    return true;
}

static u8 test_wasm_sandbox_safety(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID wasm_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_wasm_backend_register(rt, 0, &wasm_id));

    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    YSCRIPT_WORLD_HANDLE hw = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});
    TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
    ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &tr}}, 1);

    // 1. Oversized initial memory rejected cleanly at load time.
    YSCRIPT_MODULE_HANDLE too_big = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_ERR_NO_MEMORY, (long long)yscript_module_load(rt, wasm_id, &(YSCRIPT_MODULE_DESC){
        .name = "too_big",
        .bytes = g_wasm_fixture_hostile,
        .byte_size = g_wasm_fixture_hostile_size,
        .capabilities = YSCRIPT_CAP_WORLD_READ,
        .memory_cap_bytes = 65536ULL,  // hostile.wasm declares 2 pages (128 KiB)
    }, &too_big));

    // Load hostile module with strict 256 KiB linear cap and read-only capabilities.
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, wasm_id, &(YSCRIPT_MODULE_DESC){
        .name = "hostile",
        .bytes = g_wasm_fixture_hostile,
        .byte_size = g_wasm_fixture_hostile_size,
        .capabilities = YSCRIPT_CAP_WORLD_READ | YSCRIPT_CAP_LOG,
        .memory_cap_bytes = 256ULL * 1024ULL,
        .tick_fuel_budget = 5000ULL,
    }, &mod));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, ent, &inst));

    YSCRIPT_CALL_ARGS args = {.world = hw, .entity = ent, .delta_time = 0.016f};

    // 2. Infinite loop traps cleanly with YSCRIPT_ERR_FUEL_EXHAUSTED.
    i32 mode = 1, res = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be((long long)YSCRIPT_ERR_FUEL_EXHAUSTED, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));
    expect_should_be(5000LL, (long long)script_wasm_instance_last_fuel_used(rt, inst));

    // 3. memory.grow past cap refused cleanly (no crash, no OOM leak).
    mode = 2;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("result"), &res, sizeof(res)));
    expect_should_be(200LL, (long long)res);

    // 4. unreachable trap returns YSCRIPT_ERR_RUNTIME_TRAP and leaves instance usable.
    mode = 3;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be((long long)YSCRIPT_ERR_RUNTIME_TRAP, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));

    // 5. Capability denial (read allowed; write, physics, audio, input denied with YSCRIPT_ERR_CAPABILITY_DENIED).
    mode = 4;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("result"), &res, sizeof(res)));
    expect_should_be(31LL, (long long)res);

    // 6. Out-of-bounds guest pointers, stale entity handles, forged cross-world handles fail cleanly.
    mode = 5;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("result"), &res, sizeof(res)));
    expect_should_be(63LL, (long long)res);

    scene_tree_destroy(tree);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_wasm_sandbox_safety"));
    return true;
}

#elif !defined(YSCRIPT_WASM_ENABLED) || !YSCRIPT_WASM_ENABLED

static u8 test_wasm_opt_out_stub(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    expect_to_be_false(script_wasm_is_available());
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    expect_to_be_true(rt != 0);
    YSCRIPT_BACKEND_ID id = 99U;
    expect_should_be((long long)YSCRIPT_ERR_NOT_SUPPORTED, (long long)script_wasm_backend_register(rt, 0, &id));
    expect_should_be((long long)YSCRIPT_BACKEND_ID_INVALID, (long long)id);
    SCRIPT_WASM_MEMORY_STATS stats = {0};
    expect_to_be_false(script_wasm_module_memory_stats(rt, YSCRIPT_MODULE_HANDLE_INVALID, &stats));
    expect_should_be(0LL, (long long)script_wasm_instance_last_fuel_used(rt, YSCRIPT_INSTANCE_HANDLE_INVALID));
    yscript_runtime_destroy(rt);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_wasm_opt_out_stub"));
    return true;
}

#endif

void wasm_register_tests(void) {
#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)
    test_manager_register_test(test_wasm_samples_parity, "scripting wasm: C/Zig/Rust sample parity, runner, overrides, snapshots");
    test_manager_register_test(test_wasm_yhost_and_properties, "scripting wasm: full yhost API, reflected properties, snapshot restore");
    test_manager_register_test(test_wasm_hot_reload_and_rollback, "scripting wasm: live hot-reload v1->v2 migration and rollback");
    test_manager_register_test(test_wasm_sandbox_safety, "scripting wasm: fuel abort, OOM cap, traps, capabilities, OOB/stale handles");
#elif !defined(YSCRIPT_WASM_ENABLED) || !YSCRIPT_WASM_ENABLED
    test_manager_register_test(test_wasm_opt_out_stub, "scripting wasm: -Dscript-wasm=false opt-out stub");
#endif
}
