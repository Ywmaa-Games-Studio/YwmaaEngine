#include "ywmaa_wasm.h"

#define SPINNER_PI 3.14159265358979323846f

typedef struct SPINNER_PROPS {
    yw_f32 speed;
    yw_f32 bob_height;
    yw_u8 enabled;
    yw_u8 pad[3];
    char label[32];
} SPINNER_PROPS;

static SPINNER_PROPS g_props = {
    .speed = 90.0f,
    .bob_height = 0.5f,
    .enabled = 1,
    .pad = {0, 0, 0},
    .label = "spinner",
};

static const SPINNER_PROPS g_defaults = {
    .speed = 90.0f,
    .bob_height = 0.5f,
    .enabled = 1,
    .pad = {0, 0, 0},
    .label = "spinner",
};

typedef struct SPINNER_STATE {
    yw_f32 accum_time;
    yw_u32 fixed_ticks;
    yw_u32 destroyed;
} SPINNER_STATE;

static SPINNER_STATE g_state = {0};

static const YW_PROP_FIELD g_fields[4] = {
    {
        .name_ptr = 0,
        .label_ptr = 0,
        .tooltip_ptr = 0,
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, speed),
        .size = sizeof(yw_f32),
        .min = -720.0,
        .max = 720.0,
        .step = 1.0,
    },
    {
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, bob_height),
        .size = sizeof(yw_f32),
        .min = 0.0,
        .max = 10.0,
        .step = 0.1,
    },
    {
        .type = YW_PROP_BOOL,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, enabled),
        .size = sizeof(yw_u8),
    },
    {
        .type = YW_PROP_STRING,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, label),
        .size = 32U,
    },
};

static YW_PROP_FIELD g_fields_rt[4];
static YW_SCHEMA_HEADER g_schema;

static void init_schema(void) {
    if (g_schema.magic == YW_SCHEMA_MAGIC) return;
    for (yw_u32 i = 0; i < 4U; ++i) g_fields_rt[i] = g_fields[i];
    g_fields_rt[0].name_ptr = (yw_u32)(uintptr_t)"speed";
    g_fields_rt[0].tooltip_ptr = (yw_u32)(uintptr_t)"Degrees per second";
    g_fields_rt[1].name_ptr = (yw_u32)(uintptr_t)"bob_height";
    g_fields_rt[1].tooltip_ptr = (yw_u32)(uintptr_t)"Vertical units per second";
    g_fields_rt[2].name_ptr = (yw_u32)(uintptr_t)"enabled";
    g_fields_rt[3].name_ptr = (yw_u32)(uintptr_t)"label";

    g_schema.magic = YW_SCHEMA_MAGIC;
    g_schema.version = YW_SCHEMA_VERSION;
    g_schema.name_ptr = (yw_u32)(uintptr_t)"SpinnerProps";
    g_schema.struct_size = (yw_u32)sizeof(SPINNER_PROPS);
    g_schema.alignment = (yw_u32)_Alignof(SPINNER_PROPS);
    g_schema.field_count = 4U;
    g_schema.fields_ptr = (yw_u32)(uintptr_t)g_fields_rt;
}

YW_EXPORT yw_u32 yscript_abi_version(void) {
    return YW_API_VERSION;
}

YW_EXPORT yw_u32 yscript_props_schema_ptr(void) {
    init_schema();
    return (yw_u32)(uintptr_t)&g_schema;
}

YW_EXPORT yw_u32 yscript_props_data_ptr(void) {
    return (yw_u32)(uintptr_t)&g_props;
}

YW_EXPORT yw_u32 yscript_props_default_ptr(void) {
    return (yw_u32)(uintptr_t)&g_defaults;
}

YW_EXPORT yw_u32 yscript_snapshot_ptr(void) {
    return (yw_u32)(uintptr_t)&g_state;
}

YW_EXPORT yw_u32 yscript_snapshot_size(void) {
    return (yw_u32)sizeof(SPINNER_STATE);
}

YW_EXPORT void on_create(yw_world world, yw_entity entity) {
    (void)entity;
    yw_log_info(world, "spinner_c ready");
}

YW_EXPORT void on_fixed_update(yw_world world, yw_entity entity, yw_f32 fixed_dt) {
    (void)world;
    (void)entity;
    (void)fixed_dt;
    if (g_props.enabled) {
        g_state.fixed_ticks += 1U;
    }
}

YW_EXPORT void on_update(yw_world world, yw_entity entity, yw_f32 dt) {
    if (!g_props.enabled) return;
    g_state.accum_time += dt;
    yw_f32 radians = g_props.speed * dt * (SPINNER_PI / 180.0f);
    (void)yhost_rotate_axis_angle(world, entity, 0.0f, 1.0f, 0.0f, radians);
    (void)yhost_translate(world, entity, 0.0f, g_props.bob_height * dt, 0.0f);
}

YW_EXPORT void on_event(yw_world world, yw_entity entity, yw_name name, yw_entity sender, yw_u64 p0, yw_u64 p1) {
    (void)world;
    (void)entity;
    (void)sender;
    (void)p1;
    if (name == yw_name_of("boost")) {
        g_props.speed += (yw_f32)(yw_i32)p0;
    }
}

YW_EXPORT void on_destroy(yw_world world, yw_entity entity) {
    (void)entity;
    g_state.destroyed = 1U;
    yw_log_info(world, "spinner_c destroyed");
}
