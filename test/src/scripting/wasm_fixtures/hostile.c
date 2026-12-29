#include "ywmaa_wasm.h"

/* Hostile sandbox test fixture. Selected mode drives which attack/failure path runs in on_update.
 *   mode 1: infinite loop (must trip YSCRIPT_ERR_FUEL_EXHAUSTED)
 *   mode 2: memory.grow past cap (must fail cleanly without crashing or exceeding YHEAP cap)
 *   mode 3: unreachable trap (must return YSCRIPT_ERR_RUNTIME_TRAP)
 *   mode 4: capability denial probes (writes/physics/audio/input denied, reads allowed)
 *   mode 5: out-of-bounds guest pointers, stale entity handles, forged cross-world handles
 */

typedef struct HOSTILE_PROPS {
    yw_i32 mode;
    yw_i32 result;
} HOSTILE_PROPS;

static HOSTILE_PROPS g_props = {.mode = 0, .result = 0};
static const HOSTILE_PROPS g_defaults = {.mode = 0, .result = 0};
static YW_PROP_FIELD g_fields[2];
static YW_SCHEMA_HEADER g_schema;

static void init_schema(void) {
    if (g_schema.magic == YW_SCHEMA_MAGIC) return;
    g_fields[0] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"mode",
        .type = YW_PROP_I32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(HOSTILE_PROPS, mode),
        .size = 4U,
    };
    g_fields[1] = (YW_PROP_FIELD){
        .name_ptr = (yw_u32)(uintptr_t)"result",
        .type = YW_PROP_I32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(HOSTILE_PROPS, result),
        .size = 4U,
    };
    g_schema = (YW_SCHEMA_HEADER){
        .magic = YW_SCHEMA_MAGIC,
        .version = YW_SCHEMA_VERSION,
        .name_ptr = (yw_u32)(uintptr_t)"HostileProps",
        .struct_size = (yw_u32)sizeof(HOSTILE_PROPS),
        .alignment = (yw_u32)_Alignof(HOSTILE_PROPS),
        .field_count = 2U,
        .fields_ptr = (yw_u32)(uintptr_t)g_fields,
    };
}

YW_EXPORT yw_u32 yscript_abi_version(void) { return YW_API_VERSION; }
YW_EXPORT yw_u32 yscript_props_schema_ptr(void) { init_schema(); return (yw_u32)(uintptr_t)&g_schema; }
YW_EXPORT yw_u32 yscript_props_data_ptr(void) { return (yw_u32)(uintptr_t)&g_props; }
YW_EXPORT yw_u32 yscript_props_default_ptr(void) { return (yw_u32)(uintptr_t)&g_defaults; }

YW_EXPORT void on_update(yw_world world, yw_entity entity, yw_f32 dt) {
    (void)dt;
    g_props.result = 0;
    if (g_props.mode == 1) {
        volatile yw_u32 x = 0;
        while (1) {
            x += 1U;
        }
    } else if (g_props.mode == 2) {
        int prev = __builtin_wasm_memory_grow(0, 64);
        if (prev < 0) {
            g_props.result = 200;  // Cleanly refused by linear-memory cap!
        } else {
            g_props.result = -1;
        }
    } else if (g_props.mode == 3) {
        __builtin_trap();
    } else if (g_props.mode == 4) {
        yw_i32 bits = 0;
        if (yhost_entity_is_alive(world, entity)) bits |= 1;
        if (!yhost_translate(world, entity, 9.0f, 0.0f, 0.0f) && yhost_last_error(world) == 5U) bits |= 2;
        if (!yhost_physics_force_add(world, entity, 1.0f, 0.0f, 0.0f) && yhost_last_error(world) == 5U) bits |= 4;
        if (!yhost_audio_play(world, entity) && yhost_last_error(world) == 5U) bits |= 8;
        if (!yhost_input_action_down(world, "jump", 4U) && yhost_last_error(world) == 5U) bits |= 16;
        g_props.result = bits;  // Expect 31 (0x1F).
    } else if (g_props.mode == 5) {
        yw_i32 bits = 0;
        const char* bad_ptr = (const char*)(uintptr_t)0x7FFFFFF0U;
        yw_f32* bad_out = (yw_f32*)(uintptr_t)0x7FFFFFF0U;
        if (yhost_yname_hash(bad_ptr, 16U) == 0ULL) bits |= 1;
        if (!yhost_log(world, YW_LOG_INFO, bad_ptr, 64U)) bits |= 2;
        if (!yhost_position_get(world, entity, bad_out)) bits |= 4;
        if (!yhost_entity_is_alive(world, 0x0000DEAD00000042ULL)) bits |= 8;
        if (!yhost_entity_is_alive(world ^ 0x100000000ULL, entity)) bits |= 16;  // Forged world handle
        if (!yhost_property_get_bytes(world, entity, yw_name_of("Transform"), yw_name_of("position"), (void*)bad_out, 12U)) bits |= 32;
        g_props.result = bits;  // Expect 63 (0x3F).
    }
}
