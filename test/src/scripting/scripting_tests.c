#include "scripting_tests.h"
#include "aot_tests.h"
#include "mod_tests.h"
#include "script_graph_tests.h"
#include "wasm_tests.h"
#include "yscript_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <input/input_action.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scripting/script_components.h>
#include <scripting/script_native.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_backend.h>
#include <ywmaa.h>

#include <string.h>

// ---- Mock reflected script schemas (v1, v2 migrated, and same-schema reload) ----

typedef struct MOCK_PROPS_V1 {
    f32 speed;
    i32 count;
    b8 active;
    Vector3 offset;
    char label[32];
    yname tag;
    ASSET_ID asset;
} MOCK_PROPS_V1;

#define MOCK_PROPS_V1_DEFAULT ((MOCK_PROPS_V1){ \
    .speed = 10.0f,                             \
    .count = 3,                                 \
    .active = true,                             \
    .offset = {{{0.0f, 1.0f, 0.0f}}},           \
    .label = "default",                         \
    .tag = YNAME_NONE,                          \
    .asset = ASSET_ID_NONE,                     \
})

YPROPERTY_STRUCT(MOCK_PROPS_V1, MOCK_PROPS_V1_DEFAULT,
    YPROPERTY_F32(MOCK_PROPS_V1, speed, YPROP_ALL),
    YPROPERTY_I32(MOCK_PROPS_V1, count, YPROP_ALL),
    YPROPERTY_BOOL(MOCK_PROPS_V1, active, YPROP_ALL),
    YPROPERTY_VEC3(MOCK_PROPS_V1, offset, YPROP_ALL),
    YPROPERTY_STRING(MOCK_PROPS_V1, label, YPROP_ALL),
    YPROPERTY_YNAME(MOCK_PROPS_V1, tag, YPROP_ALL),
    YPROPERTY_ASSET_ID(MOCK_PROPS_V1, asset, YPROP_ALL));

typedef struct MOCK_PROPS_V2 {
    f32 velocity;   // renamed from "speed" via .old_name
    f32 count;      // widened from i32 -> f32
    b8 active;
    f32 bonus;      // newly added field (must receive default 42.5f)
    char label[32];
} MOCK_PROPS_V2;

#define MOCK_PROPS_V2_DEFAULT ((MOCK_PROPS_V2){ \
    .velocity = 1.0f,                           \
    .count = 0.0f,                              \
    .active = false,                            \
    .bonus = 42.5f,                             \
    .label = "v2",                              \
})

YPROPERTY_STRUCT(MOCK_PROPS_V2, MOCK_PROPS_V2_DEFAULT,
    YPROPERTY_F32(MOCK_PROPS_V2, velocity, YPROP_ALL, .old_name = "speed"),
    YPROPERTY_F32(MOCK_PROPS_V2, count, YPROP_ALL),
    YPROPERTY_BOOL(MOCK_PROPS_V2, active, YPROP_ALL),
    YPROPERTY_F32(MOCK_PROPS_V2, bonus, YPROP_ALL),
    YPROPERTY_STRING(MOCK_PROPS_V2, label, YPROP_ALL));

// ---- Mock backend implementation ----

typedef enum E_MOCK_MODE {
    MOCK_MODE_V1 = 0,
    MOCK_MODE_V2 = 1,
    MOCK_MODE_FAIL_LOAD = 2,
    MOCK_MODE_MOVE_AND_SPAWN = 3,
    MOCK_MODE_TRY_FORBIDDEN = 4,
    MOCK_MODE_EMIT_EVENT = 5,
} E_MOCK_MODE;

typedef struct MOCK_BACKEND_STATE {
    u32 load_count;
    u32 unload_count;
    u32 create_inst_count;
    u32 destroy_inst_count;
    u32 on_create_count;
    u32 on_update_count;
    u32 on_fixed_update_count;
    u32 on_event_count;
    u32 on_destroy_count;
    u32 shutdown_count;

    yname last_event_name;
    i32 last_event_i32;

    b8 saw_write_denied;
    b8 saw_physics_denied;
    b8 saw_audio_denied;
    b8 saw_input_denied;
    b8 saw_read_allowed;
    b8 saw_spawn_ok;
    ENTITY_HANDLE spawned_entity;
} MOCK_BACKEND_STATE;

typedef struct MOCK_MODULE {
    E_MOCK_MODE mode;
    u32 version;
} MOCK_MODULE;

typedef struct MOCK_INSTANCE {
    E_MOCK_MODE mode;
    ENTITY_HANDLE entity;
    union {
        MOCK_PROPS_V1 v1;
        MOCK_PROPS_V2 v2;
    } props;
    i32 ticks;
    f32 accum;
    b8 emitted;
    b8 received_event;
} MOCK_INSTANCE;

static E_YSCRIPT_STATUS mock_load_module(void* ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    MOCK_BACKEND_STATE* state = ctx;
    E_MOCK_MODE mode = MOCK_MODE_V1;
    if (desc->bytes && desc->byte_size >= sizeof(u32)) {
        u32 raw = 0;
        memcpy(&raw, desc->bytes, sizeof(u32));
        mode = (E_MOCK_MODE)raw;
    }
    if (mode == MOCK_MODE_FAIL_LOAD) return YSCRIPT_ERR_LOAD_FAILED;

    MOCK_MODULE* mod = yallocate(sizeof(MOCK_MODULE), MEMORY_TAG_GAME);
    if (!mod) return YSCRIPT_ERR_NO_MEMORY;
    mod->mode = mode;
    mod->version = (mode == MOCK_MODE_V2) ? 2U : 1U;
    *out_module = mod;
    ++state->load_count;
    return YSCRIPT_OK;
}

static void mock_unload_module(void* ctx, void* module) {
    MOCK_BACKEND_STATE* state = ctx;
    if (module) {
        yfree(module);
        ++state->unload_count;
    }
}

static E_YSCRIPT_STATUS mock_create_instance(void* ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    MOCK_BACKEND_STATE* state = ctx;
    MOCK_MODULE* mod = module;
    MOCK_INSTANCE* inst = yallocate(sizeof(MOCK_INSTANCE), MEMORY_TAG_GAME);
    if (!inst) return YSCRIPT_ERR_NO_MEMORY;
    inst->mode = mod->mode;
    inst->entity = entity;
    if (mod->mode == MOCK_MODE_V2) {
        inst->props.v2 = MOCK_PROPS_V2_DEFAULT;
    } else {
        inst->props.v1 = MOCK_PROPS_V1_DEFAULT;
    }
    *out_instance = inst;
    ++state->create_inst_count;
    return YSCRIPT_OK;
}

static void mock_destroy_instance(void* ctx, void* module, void* instance) {
    MOCK_BACKEND_STATE* state = ctx;
    (void)module;
    if (instance) {
        yfree(instance);
        ++state->destroy_inst_count;
    }
}

static E_YSCRIPT_STATUS mock_call_lifecycle(void* ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    MOCK_BACKEND_STATE* state = ctx;
    (void)module;
    MOCK_INSTANCE* inst = instance;

    switch (hook) {
        case YSCRIPT_LIFECYCLE_ON_CREATE:
            ++state->on_create_count;
            break;
        case YSCRIPT_LIFECYCLE_ON_UPDATE:
            ++state->on_update_count;
            ++inst->ticks;
            inst->accum += args->delta_time;
            if (inst->mode == MOCK_MODE_MOVE_AND_SPAWN) {
                f32 speed = inst->props.v1.speed;
                (void)yhost_translate(args->world, args->entity, (Vector3){{{speed * args->delta_time, 0.0f, 0.0f}}});
                (void)yhost_rotate_axis_angle(args->world, args->entity, (Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(90.0f * args->delta_time));
                if (inst->ticks == 1) {
                    ENTITY_HANDLE spawned = yhost_entity_spawn(args->world, yname_create("SpawnedByScript"));
                    state->spawned_entity = spawned;
                    state->saw_spawn_ok = entity_handle_is_valid(spawned);
                }
            } else if (inst->mode == MOCK_MODE_TRY_FORBIDDEN) {
                Vector3 pos = {0};
                state->saw_read_allowed = yhost_position_get(args->world, args->entity, &pos);
                state->saw_write_denied = !yhost_position_set(args->world, args->entity, (Vector3){{{9.0f, 9.0f, 9.0f}}})
                    && (yhost_last_error(args->world) == YSCRIPT_ERR_CAPABILITY_DENIED);
                state->saw_physics_denied = !yhost_physics_impulse_add(args->world, args->entity, (Vector3){{{0.0f, 1.0f, 0.0f}}})
                    && (yhost_last_error(args->world) == YSCRIPT_ERR_CAPABILITY_DENIED);
                state->saw_audio_denied = !yhost_audio_play(args->world, args->entity)
                    && (yhost_last_error(args->world) == YSCRIPT_ERR_CAPABILITY_DENIED);
                state->saw_input_denied = !yhost_input_action_down(args->world, "jump")
                    && (yhost_last_error(args->world) == YSCRIPT_ERR_CAPABILITY_DENIED);
            } else if (inst->mode == MOCK_MODE_EMIT_EVENT && !inst->emitted) {
                inst->emitted = true;
                YSCRIPT_EVENT ev = {.name = yname_create("ping"), .sender = args->entity};
                ev.payload.i32_val[0] = 77;
                (void)yhost_event_emit(args->world, &ev);
            }
            break;
        case YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE:
            ++state->on_fixed_update_count;
            break;
        case YSCRIPT_LIFECYCLE_ON_EVENT:
            ++state->on_event_count;
            if (args->event) {
                state->last_event_name = args->event->name;
                state->last_event_i32 = args->event->payload.i32_val[0];
                inst->received_event = true;
            }
            break;
        case YSCRIPT_LIFECYCLE_ON_DESTROY:
            ++state->on_destroy_count;
            break;
        default:
            break;
    }
    return YSCRIPT_OK;
}

static const YSTRUCT_DESC* mock_reflect_properties(void* ctx, void* module) {
    (void)ctx;
    MOCK_MODULE* mod = module;
    return (mod->mode == MOCK_MODE_V2) ? YSTRUCT_OF(MOCK_PROPS_V2) : YSTRUCT_OF(MOCK_PROPS_V1);
}

static E_YSCRIPT_STATUS mock_property_buffer_get(void* ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)ctx;
    MOCK_MODULE* mod = module;
    MOCK_INSTANCE* inst = instance;
    if (mod->mode == MOCK_MODE_V2) {
        if (buf_size != sizeof(MOCK_PROPS_V2)) return YSCRIPT_ERR_INVALID_ARG;
        memcpy(out_buf, &inst->props.v2, sizeof(MOCK_PROPS_V2));
        return YSCRIPT_OK;
    }
    if (buf_size != sizeof(MOCK_PROPS_V1)) return YSCRIPT_ERR_INVALID_ARG;
    memcpy(out_buf, &inst->props.v1, sizeof(MOCK_PROPS_V1));
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS mock_property_buffer_set(void* ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    (void)ctx;
    MOCK_MODULE* mod = module;
    MOCK_INSTANCE* inst = instance;
    if (mod->mode == MOCK_MODE_V2) {
        if (buf_size != sizeof(MOCK_PROPS_V2)) return YSCRIPT_ERR_INVALID_ARG;
        memcpy(&inst->props.v2, buf, sizeof(MOCK_PROPS_V2));
        return YSCRIPT_OK;
    }
    if (buf_size != sizeof(MOCK_PROPS_V1)) return YSCRIPT_ERR_INVALID_ARG;
    memcpy(&inst->props.v1, buf, sizeof(MOCK_PROPS_V1));
    return YSCRIPT_OK;
}

typedef struct MOCK_SNAPSHOT {
    i32 ticks;
    f32 accum;
    f32 speed;
} MOCK_SNAPSHOT;

static E_YSCRIPT_STATUS mock_snapshot_save(void* ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)ctx;
    (void)module;
    MOCK_INSTANCE* inst = instance;
    *out_size = sizeof(MOCK_SNAPSHOT);
    if (!out_buf || cap < sizeof(MOCK_SNAPSHOT)) return YSCRIPT_ERR_NO_MEMORY;
    MOCK_SNAPSHOT snap = {.ticks = inst->ticks, .accum = inst->accum, .speed = inst->props.v1.speed};
    memcpy(out_buf, &snap, sizeof(snap));
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS mock_snapshot_restore(void* ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)ctx;
    (void)module;
    MOCK_INSTANCE* inst = instance;
    if (size != sizeof(MOCK_SNAPSHOT)) return YSCRIPT_ERR_INVALID_ARG;
    MOCK_SNAPSHOT snap;
    memcpy(&snap, buf, sizeof(snap));
    inst->ticks = snap.ticks;
    inst->accum = snap.accum;
    inst->props.v1.speed = snap.speed;
    return YSCRIPT_OK;
}

static void mock_shutdown(void* ctx) {
    MOCK_BACKEND_STATE* state = ctx;
    ++state->shutdown_count;
}

static SCRIPT_BACKEND make_mock_backend(MOCK_BACKEND_STATE* state) {
    return (SCRIPT_BACKEND){
        .api_version = YSCRIPT_API_VERSION,
        .name = "mock",
        .user_data = state,
        .load_module = mock_load_module,
        .unload_module = mock_unload_module,
        .reload_module = 0,  // Exercise runtime snapshot + ystruct_convert path.
        .create_instance = mock_create_instance,
        .destroy_instance = mock_destroy_instance,
        .call_lifecycle = mock_call_lifecycle,
        .reflect_properties = mock_reflect_properties,
        .property_buffer_get = mock_property_buffer_get,
        .property_buffer_set = mock_property_buffer_set,
        .snapshot_save = mock_snapshot_save,
        .snapshot_restore = mock_snapshot_restore,
        .shutdown = mock_shutdown,
    };
}

// ---- Mock physics & audio ops for standalone testing ----

typedef struct MOCK_SERVICES {
    u32 raycast_calls;
    u32 force_calls;
    u32 impulse_calls;
    u32 torque_calls;
    u32 velocity_calls;
    Vector3 last_impulse;
    ENTITY_HANDLE ray_hit_entity;

    u32 play_calls;
    u32 stop_calls;
    u32 pause_calls;
    b8 playing;
} MOCK_SERVICES;

static b8 svc_raycast(void* ctx, Vector3 origin, Vector3 direction, f32 max_distance, YHOST_RAY_HIT* out_hit) {
    MOCK_SERVICES* s = ctx;
    (void)origin;
    (void)direction;
    (void)max_distance;
    ++s->raycast_calls;
    *out_hit = (YHOST_RAY_HIT){
        .entity = s->ray_hit_entity,
        .position = {{{1.0f, 2.0f, 3.0f}}},
        .normal = {{{0.0f, 1.0f, 0.0f}}},
        .distance = 4.5f,
    };
    return true;
}

static b8 svc_force_add(void* ctx, ENTITY_HANDLE entity, Vector3 force) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    (void)force;
    ++s->force_calls;
    return true;
}

static b8 svc_impulse_add(void* ctx, ENTITY_HANDLE entity, Vector3 impulse) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    ++s->impulse_calls;
    s->last_impulse = impulse;
    return true;
}

static b8 svc_torque_add(void* ctx, ENTITY_HANDLE entity, Vector3 torque) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    (void)torque;
    ++s->torque_calls;
    return true;
}

static b8 svc_velocity_set(void* ctx, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    (void)linear;
    (void)angular;
    ++s->velocity_calls;
    return true;
}

static b8 svc_audio_play(void* ctx, ENTITY_HANDLE entity) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    ++s->play_calls;
    s->playing = true;
    return true;
}

static b8 svc_audio_stop(void* ctx, ENTITY_HANDLE entity) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    ++s->stop_calls;
    s->playing = false;
    return true;
}

static void svc_audio_pause(void* ctx, ENTITY_HANDLE entity, b8 is_paused) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    (void)is_paused;
    ++s->pause_calls;
}

static b8 svc_audio_is_playing(void* ctx, ENTITY_HANDLE entity) {
    MOCK_SERVICES* s = ctx;
    (void)entity;
    return s->playing;
}

// ---- Test cases ----

static u8 test_backend_registration_and_versions(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    expect_to_be_true(rt != 0);

    MOCK_BACKEND_STATE state = {0};
    SCRIPT_BACKEND bad_ver = make_mock_backend(&state);
    bad_ver.api_version = YSCRIPT_API_VERSION + 1U;
    YSCRIPT_BACKEND_ID id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_ERR_API_VERSION_MISMATCH, (long long)yscript_backend_register(rt, &bad_ver, &id));
    expect_should_be(0LL, (long long)yscript_backend_count(rt));

    SCRIPT_BACKEND good = make_mock_backend(&state);
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_register(rt, &good, &id));
    expect_should_not_be(0, (i32)id);
    expect_should_be(1LL, (long long)yscript_backend_count(rt));
    expect_should_be((long long)id, (long long)yscript_backend_find(rt, "mock"));
    expect_to_be_true(strcmp(yscript_backend_name(rt, id), "mock") == 0);

    // Duplicate name rejected.
    expect_should_be((long long)YSCRIPT_ERR_INVALID_ARG, (long long)yscript_backend_register(rt, &good, 0));

    // Unregister invokes shutdown and invalidates lookup.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_unregister(rt, id));
    expect_should_be(1LL, (long long)state.shutdown_count);
    expect_should_be(0LL, (long long)yscript_backend_count(rt));
    expect_should_be((long long)YSCRIPT_BACKEND_ID_INVALID, (long long)yscript_backend_find(rt, "mock"));
    expect_should_be((long long)YSCRIPT_ERR_BACKEND_NOT_FOUND, (long long)yscript_backend_unregister(rt, id));

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_backend_registration_and_versions"));
    return true;
}

static u8 test_script_component_reflection_and_overrides(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    expect_to_be_true(ystruct_check(script_component_struct_desc()));

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    MOCK_BACKEND_STATE state = {0};
    SCRIPT_BACKEND backend = make_mock_backend(&state);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_register(rt, &backend, &bid));

    u32 mode = MOCK_MODE_V1;
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    YSCRIPT_MODULE_DESC desc = {.name = "props_mod", .bytes = (const u8*)&mode, .byte_size = sizeof(mode), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &desc, &mod));

    YWORLD* world = yworld_create(0);
    COMPONENT_ID script_id = script_components_register(world);
    expect_should_not_be((i32)COMPONENT_ID_INVALID, (i32)script_id);

    ASSET_ID test_asset = asset_id_from_text(ASSET_ID_NONE, "res://scripts/hero.yscript");
    yname tag_val = yname_create("hero_tag");

    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.backend_name = yname_create("mock");
    sc.script_asset = test_asset;
    sc.module_handle = mod;

    f32 speed = 77.5f;
    i32 count = 12;
    b8 active = false;
    Vector3 offset = {{{3.0f, 4.0f, 5.0f}}};
    char label[32] = "override_lbl";
    expect_to_be_true(script_override_set(&sc, yname_hash("speed"), YPROPERTY_TYPE_F32, &speed, sizeof(speed)));
    expect_to_be_true(script_override_set(&sc, yname_hash("count"), YPROPERTY_TYPE_I32, &count, sizeof(count)));
    expect_to_be_true(script_override_set(&sc, yname_hash("active"), YPROPERTY_TYPE_BOOL, &active, sizeof(active)));
    expect_to_be_true(script_override_set(&sc, yname_hash("offset"), YPROPERTY_TYPE_VEC3, &offset, sizeof(offset)));
    expect_to_be_true(script_override_set(&sc, yname_hash("label"), YPROPERTY_TYPE_STRING, label, (u32)strlen(label)));
    expect_to_be_true(script_override_set(&sc, yname_hash("tag"), YPROPERTY_TYPE_YNAME, &tag_val, sizeof(tag_val)));
    expect_to_be_true(script_override_set(&sc, yname_hash("asset"), YPROPERTY_TYPE_ASSET_ID, &test_asset, sizeof(test_asset)));

    ENTITY_HANDLE ent = yworld_spawn(world, (COMPONENT_VALUE[]){{script_id, &sc}}, 1);
    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, YSCRIPT_WORLD_HANDLE_INVALID, world, script_id);
    script_world_runner_sync(runner);
    expect_should_be(1LL, (long long)script_world_runner_active_count(runner));
    expect_should_be(1LL, (long long)state.on_create_count);

    SCRIPT_COMP* live_sc = yworld_get(world, ent, script_id);
    expect_to_be_true(live_sc && yscript_instance_is_valid(rt, live_sc->instance_handle));

    f32 got_speed = 0.0f;
    i32 got_count = 0;
    b8 got_active = true;
    Vector3 got_offset = {0};
    char got_label[32] = {0};
    yname got_tag = YNAME_NONE;
    ASSET_ID got_asset = ASSET_ID_NONE;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("count"), &got_count, sizeof(got_count)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("active"), &got_active, sizeof(got_active)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("offset"), &got_offset, sizeof(got_offset)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("label"), got_label, sizeof(got_label)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("tag"), &got_tag, sizeof(got_tag)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("asset"), &got_asset, sizeof(got_asset)));

    expect_float_to_be(77.5f, got_speed);
    expect_should_be(12LL, (long long)got_count);
    expect_to_be_false(got_active);
    expect_float_to_be(3.0f, got_offset.x);
    expect_float_to_be(4.0f, got_offset.y);
    expect_float_to_be(5.0f, got_offset.z);
    expect_to_be_true(strcmp(got_label, "override_lbl") == 0);
    expect_to_be_true(got_tag == tag_val);
    expect_to_be_true(asset_id_equal(got_asset, test_asset));

    // Resetting speed restores default 10.0f.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_reset(rt, live_sc->instance_handle, yname_hash("speed")));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_float_to_be(10.0f, got_speed);

    // Capture back into overrides list.
    expect_should_be((long long)YSCRIPT_OK, (long long)script_override_capture_all(rt, live_sc));
    const SCRIPT_PROPERTY_OVERRIDE* cap_ov = script_override_find(live_sc, yname_hash("speed"));
    expect_to_be_true(cap_ov != 0);
    expect_float_to_be(10.0f, (f32)cap_ov->f64_val);

    // Despawning entity cleans up instance on sync.
    expect_to_be_true(yworld_despawn(world, ent));
    script_world_runner_sync(runner);
    expect_should_be(0LL, (long long)script_world_runner_active_count(runner));
    expect_should_be(1LL, (long long)state.on_destroy_count);
    expect_should_be(1LL, (long long)state.destroy_inst_count);

    script_world_runner_destroy(runner);
    yworld_destroy(world);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_component_reflection_and_overrides"));
    return true;
}

static u8 test_hot_reload_preserves_and_migrates_properties(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    MOCK_BACKEND_STATE state = {0};
    SCRIPT_BACKEND backend = make_mock_backend(&state);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_register(rt, &backend, &bid));

    u32 mode_v1 = MOCK_MODE_V1;
    YSCRIPT_MODULE_DESC desc_v1 = {.name = "reload_mod", .bytes = (const u8*)&mode_v1, .byte_size = sizeof(mode_v1), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT};
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &desc_v1, &mod));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, (ENTITY_HANDLE){1, 1}, &inst));

    f32 speed = 99.25f;
    i32 count = 21;
    b8 active = false;
    char label[32] = "keep_me";
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("speed"), &speed, sizeof(speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("count"), &count, sizeof(count)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("active"), &active, sizeof(active)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("label"), label, sizeof(label)));

    // 1. Same-schema reload preserves all field values and keeps instance handle valid.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_reload(rt, mod, &desc_v1));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));
    f32 got_speed = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_float_to_be(99.25f, got_speed);

    // 2. Failed reload leaves old module and live instance untouched.
    u32 mode_fail = MOCK_MODE_FAIL_LOAD;
    YSCRIPT_MODULE_DESC desc_fail = {.name = "reload_mod", .bytes = (const u8*)&mode_fail, .byte_size = sizeof(mode_fail), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT};
    expect_should_be((long long)YSCRIPT_ERR_LOAD_FAILED, (long long)yscript_module_reload(rt, mod, &desc_fail));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));
    got_speed = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_float_to_be(99.25f, got_speed);

    // 3. Schema migration reload (v1 -> v2): "speed" -> "velocity", i32 count -> f32 count, new "bonus" gets default 42.5f.
    u32 mode_v2 = MOCK_MODE_V2;
    YSCRIPT_MODULE_DESC desc_v2 = {.name = "reload_mod", .bytes = (const u8*)&mode_v2, .byte_size = sizeof(mode_v2), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_reload(rt, mod, &desc_v2));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));

    f32 got_vel = 0.0f;
    f32 got_count_f = 0.0f;
    f32 got_bonus = 0.0f;
    b8 got_active = true;
    char got_label[32] = {0};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("velocity"), &got_vel, sizeof(got_vel)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("count"), &got_count_f, sizeof(got_count_f)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("bonus"), &got_bonus, sizeof(got_bonus)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("active"), &got_active, sizeof(got_active)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("label"), got_label, sizeof(got_label)));

    expect_float_to_be(99.25f, got_vel);
    expect_float_to_be(21.0f, got_count_f);
    expect_float_to_be(42.5f, got_bonus);
    expect_to_be_false(got_active);
    expect_to_be_true(strcmp(got_label, "keep_me") == 0);

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_hot_reload_preserves_and_migrates_properties"));
    return true;
}

static u8 test_yhost_api_and_dirty_and_services(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SCENE_TREE* tree = scene_tree_create(0);
    expect_to_be_true(tree != 0);

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    COMPONENT_ID script_id = tree->script;

    MOCK_SERVICES svcs = {0};
    const YHOST_PHYSICS_OPS phys_ops = {
        .raycast = svc_raycast,
        .force_add = svc_force_add,
        .impulse_add = svc_impulse_add,
        .torque_add = svc_torque_add,
        .velocity_set = svc_velocity_set,
    };
    const YHOST_AUDIO_OPS audio_ops = {
        .play = svc_audio_play,
        .stop = svc_audio_stop,
        .pause = svc_audio_pause,
        .is_playing = svc_audio_is_playing,
    };

    INPUT_ACTION_MAP map;
    input_action_map_init(&map);
    INPUT_ACTION jump_act = input_action_add(&map, "jump", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION move_act = input_action_add(&map, "move", INPUT_ACTION_VECTOR2, 0);
    INPUT_ACTION_SNAPSHOT snap = {0};
    input_action_snapshot_begin(&snap, 1);
    input_action_set(&snap, jump_act, true, (Vector2){{{1.0f, 0.0f}}});
    input_action_set(&snap, move_act, true, (Vector2){{{0.5f, -1.0f}}});

    YSCRIPT_WORLD_HANDLE host = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .tree = tree,
        .input_map = &map,
        .input_snapshot = &snap,
        .physics_ops = &phys_ops,
        .physics_ops_ctx = &svcs,
        .audio_ops = &audio_ops,
        .audio_ops_ctx = &svcs,
    });
    expect_to_be_true(yhost_world_is_valid(host));

    // Spawn + name + find + parent.
    ENTITY_HANDLE parent = yhost_entity_spawn(host, yname_create("Parent"));
    ENTITY_HANDLE child = yhost_entity_spawn(host, yname_create("Child"));
    expect_to_be_true(yhost_entity_is_alive(host, parent));
    expect_to_be_true(yhost_entity_is_alive(host, child));
    expect_to_be_true(entity_handle_equals(parent, yhost_entity_find_by_name(host, yname_hash("Parent"))));
    expect_to_be_true(yhost_entity_parent_set(host, child, parent));

    // Transform mutation auto-marks dirty and propagates to WorldTransform.
    expect_to_be_true(yhost_position_set(host, parent, (Vector3){{{2.0f, 0.0f, 0.0f}}}));
    expect_to_be_true(yhost_translate(host, parent, (Vector3){{{3.0f, 1.0f, 0.0f}}}));
    expect_to_be_true(yworld_has(tree->world, parent, tree->dirty));
    scene_tree_update(tree);
    WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, parent, tree->world_transform);
    expect_to_be_true(wt != 0);
    expect_float_to_be(5.0f, wt->matrix.data[12]);
    expect_float_to_be(1.0f, wt->matrix.data[13]);

    // Reflected property get/set via yhost_*.
    expect_to_be_true(yhost_property_set_vec3(host, child, yname_hash("Transform"), yname_hash("position"), (Vector3){{{0.0f, 2.0f, 0.0f}}}));
    Vector3 child_pos = {0};
    expect_to_be_true(yhost_property_get_vec3(host, child, yname_hash("Transform"), yname_hash("position"), &child_pos));
    expect_float_to_be(2.0f, child_pos.y);

    // Input actions.
    expect_to_be_true(yhost_input_action_down(host, "jump"));
    expect_to_be_true(yhost_input_action_just_pressed(host, "jump"));
    expect_to_be_false(yhost_input_action_just_released(host, "jump"));
    expect_float_to_be(1.0f, yhost_input_action_value(host, "jump"));
    Vector2 mv = yhost_input_action_vector2(host, "move");
    expect_float_to_be(0.5f, mv.x);
    expect_float_to_be(-1.0f, mv.y);

    // Physics & audio service calls.
    svcs.ray_hit_entity = parent;
    YHOST_RAY_HIT hit = {0};
    expect_to_be_true(yhost_physics_raycast(host, (Vector3){0}, (Vector3){{{0.0f, -1.0f, 0.0f}}}, 10.0f, &hit));
    expect_to_be_true(entity_handle_equals(hit.entity, parent));
    expect_float_to_be(4.5f, hit.distance);
    expect_to_be_true(yhost_physics_impulse_add(host, parent, (Vector3){{{0.0f, 10.0f, 0.0f}}}));
    expect_should_be(1LL, (long long)svcs.impulse_calls);
    expect_to_be_true(yhost_audio_play(host, parent));
    expect_to_be_true(yhost_audio_is_playing(host, parent));
    expect_to_be_true(yhost_audio_pause(host, parent, true));
    expect_to_be_true(yhost_audio_stop(host, parent));
    expect_to_be_false(yhost_audio_is_playing(host, parent));

    // Script on_update spawns an entity & moves itself cleanly outside any open query.
    MOCK_BACKEND_STATE state = {0};
    SCRIPT_BACKEND backend = make_mock_backend(&state);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_register(rt, &backend, &bid));

    u32 mode_move = MOCK_MODE_MOVE_AND_SPAWN;
    YSCRIPT_MODULE_HANDLE mod_move = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "move_mod", .bytes = (const u8*)&mode_move, .byte_size = sizeof(mode_move), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}, &mod_move));
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.module_handle = mod_move;
    f32 spd = 10.0f;
    expect_to_be_true(script_override_set(&sc, yname_hash("speed"), YPROPERTY_TYPE_F32, &spd, sizeof(spd)));
    expect_to_be_true(yworld_add(tree->world, parent, script_id, &sc));

    // Event emitter/listener script.
    u32 mode_ev = MOCK_MODE_EMIT_EVENT;
    YSCRIPT_MODULE_HANDLE mod_ev = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "ev_mod", .bytes = (const u8*)&mode_ev, .byte_size = sizeof(mode_ev), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}, &mod_ev));
    SCRIPT_COMP ev_sc = SCRIPT_COMP_DEFAULT;
    ev_sc.module_handle = mod_ev;
    expect_to_be_true(yworld_add(tree->world, child, script_id, &ev_sc));

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, host, tree->world, script_id);
    script_world_runner_update(runner, 0.5f, 0.5, 1);
    script_world_runner_fixed_update(runner, 1.0f / 60.0f, 0.5, 1);

    expect_to_be_true(state.saw_spawn_ok);
    expect_to_be_true(yhost_entity_is_alive(host, state.spawned_entity));
    Vector3 parent_pos = {0};
    expect_to_be_true(yhost_position_get(host, parent, &parent_pos));
    expect_float_to_be(10.0f, parent_pos.x);  // 5.0 + 10.0 * 0.5
    expect_should_be(2LL, (long long)state.on_event_count);  // delivered to both active scripts
    expect_should_be(77LL, (long long)state.last_event_i32);

    // Snapshot save & restore.
    SCRIPT_COMP* live_sc = yworld_get(tree->world, parent, script_id);
    u8 snap_buf[64] = {0};
    u64 snap_size = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live_sc->instance_handle, snap_buf, sizeof(snap_buf), &snap_size));
    f32 new_spd = 999.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, live_sc->instance_handle, yname_hash("speed"), &new_spd, sizeof(new_spd)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_restore(rt, live_sc->instance_handle, snap_buf, snap_size));
    f32 restored_spd = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live_sc->instance_handle, yname_hash("speed"), &restored_spd, sizeof(restored_spd)));
    expect_float_to_be(10.0f, restored_spd);

    script_world_runner_destroy(runner);
    yhost_world_unregister(host);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yhost_api_and_dirty_and_services"));
    return true;
}

static u8 test_capabilities_and_stale_handles(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    COMPONENT_ID script_id = tree->script;

    MOCK_BACKEND_STATE state = {0};
    SCRIPT_BACKEND backend = make_mock_backend(&state);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_backend_register(rt, &backend, &bid));

    YSCRIPT_WORLD_HANDLE host = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});

    // Read-only sandboxed module.
    u32 mode_forbid = MOCK_MODE_TRY_FORBIDDEN;
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "readonly_mod",
        .bytes = (const u8*)&mode_forbid,
        .byte_size = sizeof(mode_forbid),
        .capabilities = YSCRIPT_CAP_WORLD_READ,
    }, &mod));

    ENTITY_HANDLE ent = yhost_entity_spawn(host, yname_create("Target"));
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.module_handle = mod;
    expect_to_be_true(yworld_add(tree->world, ent, script_id, &sc));

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, host, tree->world, script_id);
    script_world_runner_update(runner, 0.016f, 0.016, 1);

    expect_to_be_true(state.saw_read_allowed);
    expect_to_be_true(state.saw_write_denied);
    expect_to_be_true(state.saw_physics_denied);
    expect_to_be_true(state.saw_audio_denied);
    expect_to_be_true(state.saw_input_denied);

    // Confirm entity position stayed unchanged.
    Vector3 pos = {0};
    expect_to_be_true(yhost_position_get(host, ent, &pos));
    expect_float_to_be(0.0f, pos.x);

    // Stale entity handle.
    ENTITY_HANDLE dead = yhost_entity_spawn(host, YNAME_NONE);
    expect_to_be_true(yhost_entity_despawn(host, dead));
    expect_to_be_false(yhost_entity_is_alive(host, dead));
    expect_to_be_false(yhost_position_set(host, dead, (Vector3){{{1.0f, 1.0f, 1.0f}}}));
    expect_should_be((long long)YSCRIPT_ERR_STALE_HANDLE, (long long)yhost_last_error(host));

    // Stale module & instance handles after unload.
    SCRIPT_COMP* live_sc = yworld_get(tree->world, ent, script_id);
    YSCRIPT_INSTANCE_HANDLE stale_inst = live_sc->instance_handle;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_unload(rt, mod));
    expect_to_be_false(yscript_module_is_valid(rt, mod));
    expect_to_be_false(yscript_instance_is_valid(rt, stale_inst));
    expect_should_be((long long)YSCRIPT_ERR_STALE_HANDLE, (long long)yscript_instance_destroy(rt, stale_inst));
    expect_should_be((long long)YSCRIPT_ERR_STALE_HANDLE, (long long)yscript_module_reload(rt, mod, &(YSCRIPT_MODULE_DESC){.name = "x"}));

    // Stale world handle after unregister.
    expect_should_be((long long)YSCRIPT_OK, (long long)yhost_world_unregister(host));
    expect_to_be_false(yhost_world_is_valid(host));
    expect_to_be_false(yhost_entity_is_alive(host, ent));
    expect_should_be((long long)YSCRIPT_ERR_STALE_HANDLE, (long long)yhost_last_error(host));

    script_world_runner_destroy(runner);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_capabilities_and_stale_handles"));
    return true;
}

// ---- Step 2: script_native backend & ywmaa.h umbrella helper tests ----

typedef struct NATIVE_TEST_COMP {
    f32 power;
} NATIVE_TEST_COMP;

YPROPERTY_STRUCT(NATIVE_TEST_COMP, ((NATIVE_TEST_COMP){.power = 5.0f}),
    YPROPERTY_F32(NATIVE_TEST_COMP, power, YPROP_ALL, .tooltip = YHELP("Test power")));

typedef struct NATIVE_EXTRA_COMP {
    i32 level;
} NATIVE_EXTRA_COMP;

YPROPERTY_STRUCT(NATIVE_EXTRA_COMP, ((NATIVE_EXTRA_COMP){.level = 1}),
    YPROPERTY_I32(NATIVE_EXTRA_COMP, level, YPROP_ALL));

static struct {
    u32 seq;
    u32 exchange_count;
    u32 last_exchange_seq;
    b8 last_exchange_had_new;
    u32 v1_unload_seq;
    u32 v2_unload_seq;
    u32 start_calls;
    u32 update_calls;
    u32 fixed_calls;
    u32 stop_calls;
} g_native_trace;

static b8 native_v1_types_register(YWORLD* world) {
    return yworld_component_register(world, &COMPONENT_DESC_OF(NATIVE_TEST_COMP,
        .description = YHELP("V1 test component"),
        .properties = YSTRUCT_OF(NATIVE_TEST_COMP))) != COMPONENT_ID_INVALID;
}

static b8 native_v2_types_register(YWORLD* world) {
    return yworld_component_register(world, &COMPONENT_DESC_OF(NATIVE_TEST_COMP,
               .description = YHELP("V2 test component"),
               .properties = YSTRUCT_OF(NATIVE_TEST_COMP))) != COMPONENT_ID_INVALID &&
           yworld_component_register(world, &COMPONENT_DESC_OF(NATIVE_EXTRA_COMP,
               .description = YHELP("V2 extra component"),
               .properties = YSTRUCT_OF(NATIVE_EXTRA_COMP))) != COMPONENT_ID_INVALID;
}

static void native_v1_unload(void) { g_native_trace.v1_unload_seq = ++g_native_trace.seq; }
static void native_v2_unload(void) { g_native_trace.v2_unload_seq = ++g_native_trace.seq; }
static b8 native_game_start(GAME* game) { (void)game; ++g_native_trace.start_calls; return true; }
static void native_game_update(GAME* game) { (void)game; ++g_native_trace.update_calls; }
static void native_game_fixed(GAME* game) { (void)game; ++g_native_trace.fixed_calls; }
static void native_game_stop(GAME* game) { (void)game; ++g_native_trace.stop_calls; }

static void native_on_exchange(void* user_data, const GAME_LIB* new_lib, const GAME_LIB* old_lib) {
    (void)user_data;
    (void)old_lib;
    ++g_native_trace.exchange_count;
    g_native_trace.last_exchange_seq = ++g_native_trace.seq;
    g_native_trace.last_exchange_had_new = (new_lib != 0);
}

static u8 test_native_game_lib_backend(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    memset(&g_native_trace, 0, sizeof(g_native_trace));

    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;

    const SCRIPT_NATIVE_CONFIG cfg = {.on_exchange = native_on_exchange};
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_backend_register(rt, &cfg, &bid));
    expect_to_be_true(bid != YSCRIPT_BACKEND_ID_INVALID);
    expect_should_be((long long)bid, (long long)yscript_backend_find(rt, YSCRIPT_BACKEND_NATIVE_NAME));
    expect_should_be((long long)YSCRIPT_ERR_INVALID_ARG, (long long)script_native_backend_register(rt, &cfg, 0));

    // API version mismatch rejected.
    GAME_LIB bad_lib = {.api_version = GAME_LIB_API_VERSION + 99U, .types_register = native_v1_types_register};
    char problem[256] = {0};
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_ERR_API_VERSION_MISMATCH, (long long)script_native_module_load_static(rt, bid, "bad_game", &bad_lib, &mod, problem, sizeof(problem)));
    expect_to_be_false(yscript_module_is_valid(rt, mod));
    expect_to_be_true(problem[0] != '\0');

    // Load valid v1 GAME_LIB.
    GAME_LIB v1_lib = {
        .api_version = GAME_LIB_API_VERSION,
        .types_register = native_v1_types_register,
        .unload = native_v1_unload,
        .start = native_game_start,
        .update = native_game_update,
        .fixed_update = native_game_fixed,
        .stop = native_game_stop,
    };
    problem[0] = '\0';
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_module_load_static(rt, bid, "sample_game", &v1_lib, &mod, problem, sizeof(problem)));
    expect_to_be_true(yscript_module_is_valid(rt, mod));
    expect_should_be(1LL, (long long)script_native_module_component_count(rt, mod));
    const SCRIPT_NATIVE_COMPONENT_INFO* info0 = script_native_module_component_get(rt, mod, 0);
    expect_to_be_true(info0 != 0);
    expect_to_be_true(strcmp(info0->name, "NATIVE_TEST_COMP") == 0);
    expect_to_be_true(strcmp(info0->description, "V1 test component") == 0);
    expect_to_be_true(info0->properties != 0 && info0->properties->property_count == 1U);
    expect_to_be_true(script_native_module_game_lib(rt, mod) != 0);

    // Register types in world and verify detach helper.
    expect_to_be_true(script_native_module_types_register(rt, mod, tree->world));
    const COMPONENT_ID cid = yworld_component_find(tree->world, yname_hash("NATIVE_TEST_COMP"));
    expect_to_be_true(cid != COMPONENT_ID_INVALID && !yworld_component_is_detached(tree->world, cid));

    // Direct tick dispatch via bound GAME*.
    GAME fake_game = {.tree = tree};
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, ENTITY_HANDLE_INVALID, &inst));
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_game_instance_bind(rt, inst, &fake_game));
    YSCRIPT_CALL_ARGS args = {.delta_time = 0.016f, .time = 1.0, .tick = 5};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE, &args));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_DESTROY, &args));
    expect_should_be(1LL, (long long)g_native_trace.start_calls);
    expect_should_be(1LL, (long long)g_native_trace.update_calls);
    expect_should_be(1LL, (long long)g_native_trace.fixed_calls);
    expect_should_be(1LL, (long long)g_native_trace.stop_calls);
    expect_float_to_be(0.016f, fake_game.delta_time);
    expect_should_be(5LL, (long long)fake_game.step);

    // Failed reload leaves v1 untouched.
    expect_should_be((long long)YSCRIPT_ERR_API_VERSION_MISMATCH, (long long)script_native_module_reload_static(rt, mod, "sample_game", &bad_lib, problem, sizeof(problem)));
    expect_should_be(0LL, (long long)g_native_trace.exchange_count);
    expect_should_be(0LL, (long long)g_native_trace.v1_unload_seq);
    expect_should_be(1LL, (long long)script_native_module_component_count(rt, mod));

    // Reload to v2: on_exchange MUST fire strictly before v1.unload().
    GAME_LIB v2_lib = {
        .api_version = GAME_LIB_API_VERSION,
        .types_register = native_v2_types_register,
        .unload = native_v2_unload,
    };
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_module_reload_static(rt, mod, "sample_game", &v2_lib, problem, sizeof(problem)));
    expect_should_be(1LL, (long long)g_native_trace.exchange_count);
    expect_to_be_true(g_native_trace.last_exchange_had_new);
    expect_to_be_true(g_native_trace.last_exchange_seq > 0 && g_native_trace.v1_unload_seq > g_native_trace.last_exchange_seq);
    expect_should_be(2LL, (long long)script_native_module_component_count(rt, mod));

    expect_to_be_true(script_native_world_detach_components(tree->world, tree->engine_component_count));
    expect_to_be_true(yworld_component_is_detached(tree->world, cid));

    // Unload module: on_exchange(NULL) MUST fire strictly before v2.unload().
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_unload(rt, mod));
    expect_should_be(2LL, (long long)g_native_trace.exchange_count);
    expect_to_be_false(g_native_trace.last_exchange_had_new);
    expect_to_be_true(g_native_trace.v2_unload_seq > g_native_trace.last_exchange_seq);
    expect_to_be_false(yscript_instance_is_valid(rt, inst));

    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_native_game_lib_backend"));
    return true;
}

static u32 g_beh_created;
static u32 g_beh_events;
static u32 g_beh_destroyed;
static f32 g_beh_last_vel;

static void beh_v1_create(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state) {
    (void)world;
    (void)entity;
    (void)state;
    ++g_beh_created;
}

static void beh_v1_update(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, f32 dt) {
    MOCK_PROPS_V1* p = state;
    (void)yhost_translate(world, entity, (Vector3){{{p->speed * dt, 0.0f, 0.0f}}});
}

static void beh_v1_event(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, const YSCRIPT_EVENT* ev) {
    (void)world;
    (void)entity;
    (void)state;
    if (ev && ev->name == yname_hash("ping")) ++g_beh_events;
}

static void beh_v1_destroy(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state) {
    (void)world;
    (void)entity;
    (void)state;
    ++g_beh_destroyed;
}

static void beh_v2_update(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, f32 dt) {
    MOCK_PROPS_V2* p = state;
    g_beh_last_vel = p->velocity;
    (void)yhost_translate(world, entity, (Vector3){{{p->velocity * dt, 0.0f, 0.0f}}});
}

static u8 test_native_behavior_and_reload(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    g_beh_created = g_beh_events = g_beh_destroyed = 0;
    g_beh_last_vel = 0.0f;

    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    COMPONENT_ID script_id = tree->script;
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_backend_register(rt, 0, &bid));
    YSCRIPT_WORLD_HANDLE host = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});

    const YNATIVE_SCRIPT_DESC v1_desc = {
        .name = "mover_beh",
        .properties = YSTRUCT_OF(MOCK_PROPS_V1),
        .on_create = beh_v1_create,
        .on_update = beh_v1_update,
        .on_event = beh_v1_event,
        .on_destroy = beh_v1_destroy,
    };
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_behavior_load(rt, bid, &v1_desc, &mod));

    ENTITY_HANDLE ent = yhost_entity_spawn(host, yname_create("Runner"));
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.module_handle = mod;
    const f32 custom_speed = 20.0f;
    const i32 custom_count = 7;
    expect_to_be_true(script_override_set(&sc, yname_hash("speed"), YPROPERTY_TYPE_F32, &custom_speed, sizeof(custom_speed)));
    expect_to_be_true(script_override_set(&sc, yname_hash("count"), YPROPERTY_TYPE_I32, &custom_count, sizeof(custom_count)));
    expect_to_be_true(yworld_add(tree->world, ent, script_id, &sc));

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, host, tree->world, script_id);
    YSCRIPT_EVENT ev = {.name = yname_create("ping")};
    expect_to_be_true(yhost_event_emit(host, &ev));
    script_world_runner_update(runner, 0.5f, 0.5, 1);

    expect_should_be(1LL, (long long)g_beh_created);
    expect_should_be(1LL, (long long)g_beh_events);
    Vector3 pos = {0};
    expect_to_be_true(yhost_position_get(host, ent, &pos));
    expect_float_to_be(10.0f, pos.x);
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));

    SCRIPT_COMP* live_sc = yworld_get(tree->world, ent, script_id);
    const YSCRIPT_INSTANCE_HANDLE inst = live_sc->instance_handle;

    // Snapshot save / restore.
    u8 snap[sizeof(MOCK_PROPS_V1)] = {0};
    u64 snap_size = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, inst, snap, sizeof(snap), &snap_size));
    expect_should_be((long long)sizeof(MOCK_PROPS_V1), (long long)snap_size);
    const f32 changed_speed = 99.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("speed"), &changed_speed, sizeof(changed_speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_restore(rt, inst, snap, snap_size));
    f32 restored_speed = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("speed"), &restored_speed, sizeof(restored_speed)));
    expect_float_to_be(20.0f, restored_speed);

    // Hot-reload v1 -> v2 (different struct size + .old_name rename + i32->f32 + added default).
    const YNATIVE_SCRIPT_DESC v2_desc = {
        .name = "mover_beh",
        .properties = YSTRUCT_OF(MOCK_PROPS_V2),
        .on_update = beh_v2_update,
        .on_destroy = beh_v1_destroy,
    };
    expect_should_be((long long)YSCRIPT_OK, (long long)script_native_behavior_reload(rt, mod, &v2_desc));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));

    f32 vel = 0.0f, count_f = 0.0f, bonus = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("velocity"), &vel, sizeof(vel)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("count"), &count_f, sizeof(count_f)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("bonus"), &bonus, sizeof(bonus)));
    expect_float_to_be(20.0f, vel);
    expect_float_to_be(7.0f, count_f);
    expect_float_to_be(42.5f, bonus);

    script_world_runner_update(runner, 0.25f, 0.75, 2);
    expect_float_to_be(20.0f, g_beh_last_vel);
    expect_to_be_true(yhost_position_get(host, ent, &pos));
    expect_float_to_be(15.0f, pos.x);

    script_world_runner_destroy(runner);
    expect_should_be(1LL, (long long)g_beh_destroyed);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_native_behavior_and_reload"));
    return true;
}

static u8 test_c_umbrella_auto_dirty_helpers(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SCENE_TREE* tree = scene_tree_create(0);
    COMPONENT_ID comp_id = yworld_component_register(tree->world, &COMPONENT_DESC_OF(NATIVE_TEST_COMP, .properties = YSTRUCT_OF(NATIVE_TEST_COMP)));

    TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
    NAME_COMP nm = {.name = yname_create("Box")};
    NATIVE_TEST_COMP extra = {.power = 3.0f};
    ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
        {tree->transform, &tr},
        {tree->name, &nm},
        {comp_id, &extra},
    }, 3);

    expect_to_be_true(entity_handle_equals(ent, yentity_find(tree, ENTITY_HANDLE_INVALID, "Box")));
    expect_to_be_true(entity_handle_equals(ent, yentity_find(tree, ent, "Box")));

    scene_tree_update(tree);
    expect_to_be_false(yworld_has(tree->world, ent, tree->dirty));

    expect_to_be_true(yentity_position_set(tree, ent, (Vector3){{{2.0f, 0.0f, 0.0f}}}));
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    scene_tree_update(tree);
    expect_float_to_be(2.0f, yentity_position_get(tree, ent).x);

    expect_to_be_true(yentity_move(tree, ent, (Vector3){{{3.0f, 1.0f, 0.0f}}}));
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    scene_tree_update(tree);
    expect_float_to_be(5.0f, yentity_position_get(tree, ent).x);
    expect_float_to_be(1.0f, yentity_position_get(tree, ent).y);

    expect_to_be_true(yentity_scale_set(tree, ent, (Vector3){{{2.0f, 2.0f, 2.0f}}}));
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    expect_float_to_be(2.0f, yentity_scale_get(tree, ent).x);

    scene_tree_update(tree);
    expect_to_be_false(yworld_has(tree->world, ent, tree->dirty));

    YQUERY q = yquery_begin(tree->world, &(YQUERY_DESC){.with = {comp_id, tree->transform}});
    while (yquery_next(&q)) {
        TRANSFORM_COMP* places = yquery_transforms_mut(&q, tree);
        for (u32 i = 0; i < q.count; ++i) ytransform_rotate_y(&places[i], 90.0f);
    }
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    const Quaternion rot = yentity_rotation_get(tree, ent);
    expect_float_to_be(0.0f, rot.x);
    expect_float_to_be(0.70710678f, rot.y);
    expect_float_to_be(0.0f, rot.z);
    expect_float_to_be(0.70710678f, rot.w);

    scene_tree_update(tree);
    const WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, ent, tree->world_transform);
    expect_to_be_true(wt != 0);
    expect_float_to_be(5.0f, wt->matrix.data[12]);

    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_c_umbrella_auto_dirty_helpers"));
    return true;
}

void scripting_register_tests(void) {
    test_manager_register_test(test_backend_registration_and_versions, "scripting: backend registration and API version checks");
    test_manager_register_test(test_script_component_reflection_and_overrides, "scripting: Script component reflection and overrides");
    test_manager_register_test(test_hot_reload_preserves_and_migrates_properties, "scripting: hot-reload preserves and migrates properties");
    test_manager_register_test(test_yhost_api_and_dirty_and_services, "scripting: yhost API, auto-dirty, input/physics/audio/events, snapshots");
    test_manager_register_test(test_capabilities_and_stale_handles, "scripting: capability denial and stale handle safety");
    test_manager_register_test(test_native_game_lib_backend, "scripting: native game_lib backend, version check, discovery, exchange order");
    test_manager_register_test(test_native_behavior_and_reload, "scripting: native per-entity behavior, snapshots, and schema migration reload");
    test_manager_register_test(test_c_umbrella_auto_dirty_helpers, "scripting: ywmaa.h umbrella header and auto-dirty helpers");
    wasm_register_tests();
    yscript_register_tests();
    script_graph_register_tests();
    mod_register_tests();
    aot_register_tests();
}
