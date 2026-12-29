#include "ywmaa_wasm.h"

/* Test fixture v1: exercises full yhost_* import surface, reflected properties, and snapshots. */

typedef struct PROPS_V1 {
    yw_f32 speed;
    yw_i32 count;
    yw_u8 active;
    yw_u8 pad[3];
    yw_f32 offset[3];
    char label[32];
} PROPS_V1;

static PROPS_V1 g_props = {
    .speed = 10.0f,
    .count = 3,
    .active = 1,
    .pad = {0, 0, 0},
    .offset = {1.0f, 2.0f, 3.0f},
    .label = "v1",
};

static const PROPS_V1 g_defaults = {
    .speed = 10.0f,
    .count = 3,
    .active = 1,
    .pad = {0, 0, 0},
    .offset = {1.0f, 2.0f, 3.0f},
    .label = "v1",
};

typedef struct STATE_V1 {
    yw_i32 ticks;
    yw_f32 accum;
    yw_u32 saw_input_down;
    yw_u32 saw_raycast_hit;
    yw_u32 saw_audio_playing;
    yw_u32 saw_prop_roundtrip;
    yw_u32 saw_spawn_ok;
    yw_u32 saw_event;
    yw_entity spawned;
} STATE_V1;

static STATE_V1 g_state = {0};

static YW_PROP_FIELD g_fields[5];
static YW_SCHEMA_HEADER g_schema;

static void init_schema(void) {
    if (g_schema.magic == YW_SCHEMA_MAGIC) return;
    g_fields[0] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"speed",
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V1, speed),
        .size = 4U,
    };
    g_fields[1] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"count",
        .type = YW_PROP_I32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V1, count),
        .size = 4U,
    };
    g_fields[2] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"active",
        .type = YW_PROP_BOOL,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V1, active),
        .size = 1U,
    };
    g_fields[3] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"offset",
        .type = YW_PROP_VEC3,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V1, offset),
        .size = 12U,
    };
    g_fields[4] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"label",
        .type = YW_PROP_STRING,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V1, label),
        .size = 32U,
    };
    g_schema = (YW_SCHEMA_HEADER){
        .magic = YW_SCHEMA_MAGIC,
        .version = YW_SCHEMA_VERSION,
        .name_ptr = (yw_u32)(uintptr_t)"PropsV1",
        .struct_size = (yw_u32)sizeof(PROPS_V1),
        .alignment = (yw_u32)_Alignof(PROPS_V1),
        .field_count = 5U,
        .fields_ptr = (yw_u32)(uintptr_t)g_fields,
    };
}

YW_EXPORT yw_u32 yscript_abi_version(void) { return YW_API_VERSION; }
YW_EXPORT yw_u32 yscript_props_schema_ptr(void) { init_schema(); return (yw_u32)(uintptr_t)&g_schema; }
YW_EXPORT yw_u32 yscript_props_data_ptr(void) { return (yw_u32)(uintptr_t)&g_props; }
YW_EXPORT yw_u32 yscript_props_default_ptr(void) { return (yw_u32)(uintptr_t)&g_defaults; }
YW_EXPORT yw_u32 yscript_snapshot_ptr(void) { return (yw_u32)(uintptr_t)&g_state; }
YW_EXPORT yw_u32 yscript_snapshot_size(void) { return (yw_u32)sizeof(STATE_V1); }

YW_EXPORT void on_create(yw_world world, yw_entity entity) {
    yw_log_info(world, "v1 created");
    yw_name child_name = yw_name_of("wasm_child");
    yw_entity child = yhost_entity_spawn(world, child_name);
    if (child != 0 && yhost_entity_is_alive(world, child)) {
        (void)yhost_entity_parent_set(world, child, entity);
        if (yhost_entity_find_by_name(world, child_name) == child) {
            g_state.saw_spawn_ok = 1U;
            g_state.spawned = child;
        }
    }

    yw_name comp = yw_name_of("Transform");
    yw_name prop = yw_name_of("position");
    if (yhost_component_has(world, entity, comp)) {
        (void)yhost_property_set_vec3(world, entity, comp, prop, 4.0f, 5.0f, 6.0f);
        yw_f32 got[3] = {0};
        if (yhost_property_get_vec3(world, entity, comp, prop, got) &&
            got[0] == 4.0f && got[1] == 5.0f && got[2] == 6.0f) {
            g_state.saw_prop_roundtrip = 1U;
        }
    }

    if (yhost_input_action_down(world, "jump", 4U)) {
        g_state.saw_input_down = 1U;
    }

    YW_RAY_HIT hit = {0};
    if (yhost_physics_raycast(world, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 100.0f, &hit) && hit.distance > 0.0f) {
        g_state.saw_raycast_hit = 1U;
    }
    (void)yhost_physics_force_add(world, entity, 1.0f, 0.0f, 0.0f);
    (void)yhost_physics_impulse_add(world, entity, 0.0f, 2.0f, 0.0f);
    (void)yhost_physics_torque_add(world, entity, 0.0f, 0.0f, 3.0f);
    (void)yhost_physics_velocity_set(world, entity, 1.0f, 2.0f, 3.0f, 0.1f, 0.2f, 0.3f);

    if (yhost_audio_play(world, entity) && yhost_audio_is_playing(world, entity)) {
        g_state.saw_audio_playing = 1U;
    }
    (void)yhost_audio_pause(world, entity, 1U);
    (void)yhost_audio_stop(world, entity);

    (void)yhost_event_emit(world, yw_name_of("wasm_ping"), entity, 77ULL, 0ULL);
}

YW_EXPORT void on_update(yw_world world, yw_entity entity, yw_f32 dt) {
    if (!g_props.active) return;
    g_state.ticks += 1;
    g_state.accum += g_props.speed * dt;
    (void)yhost_translate(world, entity, g_props.speed * dt, 0.0f, 0.0f);
}

YW_EXPORT void on_event(yw_world world, yw_entity entity, yw_name name, yw_entity sender, yw_u64 p0, yw_u64 p1) {
    (void)world;
    (void)entity;
    (void)sender;
    (void)p1;
    if (name == yw_name_of("wasm_ping") && p0 == 77ULL) {
        g_state.saw_event = 1U;
    }
}

YW_EXPORT void on_destroy(yw_world world, yw_entity entity) {
    (void)entity;
    if (g_state.spawned != 0 && yhost_entity_is_alive(world, g_state.spawned)) {
        (void)yhost_entity_despawn(world, g_state.spawned);
        g_state.spawned = 0;
    }
}
