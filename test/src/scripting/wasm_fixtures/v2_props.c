#include "ywmaa_wasm.h"

/* Test fixture v2: renamed speed->velocity (.old_name), widened count i32->f32, added bonus=42.5f. */

typedef struct PROPS_V2 {
    yw_f32 velocity;
    yw_f32 count;
    yw_u8 active;
    yw_u8 pad[3];
    yw_f32 bonus;
    char label[32];
} PROPS_V2;

static PROPS_V2 g_props = {
    .velocity = 1.0f,
    .count = 0.0f,
    .active = 0,
    .pad = {0, 0, 0},
    .bonus = 42.5f,
    .label = "v2",
};

static const PROPS_V2 g_defaults = {
    .velocity = 1.0f,
    .count = 0.0f,
    .active = 0,
    .pad = {0, 0, 0},
    .bonus = 42.5f,
    .label = "v2",
};

static YW_PROP_FIELD g_fields[5];
static YW_SCHEMA_HEADER g_schema;

static void init_schema(void) {
    if (g_schema.magic == YW_SCHEMA_MAGIC) return;
    g_fields[0] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"velocity",
        .old_name_ptr = (yw_u32)(uintptr_t)"speed",
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V2, velocity),
        .size = 4U,
    };
    g_fields[1] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"count",
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V2, count),
        .size = 4U,
    };
    g_fields[2] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"active",
        .type = YW_PROP_BOOL,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V2, active),
        .size = 1U,
    };
    g_fields[3] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"bonus",
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V2, bonus),
        .size = 4U,
    };
    g_fields[4] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"label",
        .type = YW_PROP_STRING,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(PROPS_V2, label),
        .size = 32U,
    };
    g_schema = (YW_SCHEMA_HEADER){
        .magic = YW_SCHEMA_MAGIC,
        .version = YW_SCHEMA_VERSION,
        .name_ptr = (yw_u32)(uintptr_t)"PropsV2",
        .struct_size = (yw_u32)sizeof(PROPS_V2),
        .alignment = (yw_u32)_Alignof(PROPS_V2),
        .field_count = 5U,
        .fields_ptr = (yw_u32)(uintptr_t)g_fields,
    };
}

YW_EXPORT yw_u32 yscript_abi_version(void) { return YW_API_VERSION; }
YW_EXPORT yw_u32 yscript_props_schema_ptr(void) { init_schema(); return (yw_u32)(uintptr_t)&g_schema; }
YW_EXPORT yw_u32 yscript_props_data_ptr(void) { return (yw_u32)(uintptr_t)&g_props; }
YW_EXPORT yw_u32 yscript_props_default_ptr(void) { return (yw_u32)(uintptr_t)&g_defaults; }

YW_EXPORT void on_update(yw_world world, yw_entity entity, yw_f32 dt) {
    if (!g_props.active) return;
    (void)yhost_translate(world, entity, g_props.velocity * dt, g_props.bonus * dt, 0.0f);
}
