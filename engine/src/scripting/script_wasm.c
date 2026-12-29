#include "scripting/script_wasm.h"

#if !defined(YSCRIPT_WASM_ENABLED) || !YSCRIPT_WASM_ENABLED

b8 script_wasm_is_available(void) {
    return false;
}

E_YSCRIPT_STATUS script_wasm_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_WASM_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    (void)runtime;
    (void)config;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    return YSCRIPT_ERR_NOT_SUPPORTED;
}

b8 script_wasm_module_memory_stats(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, SCRIPT_WASM_MEMORY_STATS* out_stats) {
    (void)runtime;
    (void)module;
    if (out_stats) *out_stats = (SCRIPT_WASM_MEMORY_STATS){0};
    return false;
}

u64 script_wasm_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    (void)runtime;
    (void)instance;
    return 0;
}

#elif defined(YPLATFORM_WEB)

// Browser WebAssembly bridge: zero WAMR runtime bytes on Web.
// Delegates directly to native WebAssembly.Module / WebAssembly.Instance via web/script_wasm.js.
// All 64-bit values cross the JS/C boundary split into (u32 lo, u32 hi) inside YWASM_WEB_PACKET
// so WASM_BIGINT is not required.

#include "core/logger.h"
#include "scripting/yhost_api.h"

#include <emscripten.h>
#include <stdint.h>
#include <string.h>

#define YWASM_WEB_BUF_CAP 4096U
#define YWASM_WEB_MAX_SCHEMA_FIELDS 128U

typedef enum E_YWASM_WEB_OP {
    YWASM_OP_YNAME_HASH = 1,
    YWASM_OP_LAST_ERROR = 2,
    YWASM_OP_ENTITY_IS_ALIVE = 10,
    YWASM_OP_ENTITY_SPAWN = 11,
    YWASM_OP_ENTITY_DESPAWN = 12,
    YWASM_OP_ENTITY_NAME_GET = 13,
    YWASM_OP_ENTITY_NAME_SET = 14,
    YWASM_OP_ENTITY_FIND_BY_NAME = 15,
    YWASM_OP_ENTITY_PARENT_SET = 16,
    YWASM_OP_POSITION_GET = 20,
    YWASM_OP_POSITION_SET = 21,
    YWASM_OP_TRANSLATE = 22,
    YWASM_OP_ROTATION_GET = 23,
    YWASM_OP_ROTATION_SET = 24,
    YWASM_OP_ROTATE_AXIS_ANGLE = 25,
    YWASM_OP_SCALE_GET = 26,
    YWASM_OP_SCALE_SET = 27,
    YWASM_OP_COMPONENT_HAS = 30,
    YWASM_OP_PROPERTY_GET_BYTES = 31,
    YWASM_OP_PROPERTY_SET_BYTES = 32,
    YWASM_OP_PROPERTY_GET_F32 = 33,
    YWASM_OP_PROPERTY_SET_F32 = 34,
    YWASM_OP_PROPERTY_GET_I32 = 35,
    YWASM_OP_PROPERTY_SET_I32 = 36,
    YWASM_OP_PROPERTY_GET_BOOL = 37,
    YWASM_OP_PROPERTY_SET_BOOL = 38,
    YWASM_OP_PROPERTY_GET_VEC3 = 39,
    YWASM_OP_PROPERTY_SET_VEC3 = 40,
    YWASM_OP_INPUT_DOWN = 50,
    YWASM_OP_INPUT_JUST_PRESSED = 51,
    YWASM_OP_INPUT_JUST_RELEASED = 52,
    YWASM_OP_INPUT_VALUE = 53,
    YWASM_OP_INPUT_VECTOR2 = 54,
    YWASM_OP_PHYSICS_RAYCAST = 60,
    YWASM_OP_PHYSICS_FORCE_ADD = 61,
    YWASM_OP_PHYSICS_IMPULSE_ADD = 62,
    YWASM_OP_PHYSICS_TORQUE_ADD = 63,
    YWASM_OP_PHYSICS_VELOCITY_SET = 64,
    YWASM_OP_AUDIO_PLAY = 70,
    YWASM_OP_AUDIO_STOP = 71,
    YWASM_OP_AUDIO_PAUSE = 72,
    YWASM_OP_AUDIO_IS_PLAYING = 73,
    YWASM_OP_EVENT_EMIT = 80,
    YWASM_OP_LOG = 90,
} E_YWASM_WEB_OP;

// Shared flat packet (little-endian offsets mirrored in web/script_wasm.js).
typedef struct YWASM_WEB_PACKET {
    u32 u[16];     // byte offset 0..63
    f32 f[8];      // byte offset 64..95
    u32 ret_u[4];  // byte offset 96..111
    f32 ret_f[8];  // byte offset 112..143
    u8 buf[YWASM_WEB_BUF_CAP];  // byte offset 144..4239
} YWASM_WEB_PACKET;

static inline u64 pack_u64(u32 lo, u32 hi) {
    return ((u64)hi << 32) | (u64)lo;
}
static inline void unpack_u64(u64 v, u32* lo, u32* hi) {
    *lo = (u32)(v & 0xFFFFFFFFULL);
    *hi = (u32)(v >> 32);
}

static u64 g_web_active_world_packed = 0;

EMSCRIPTEN_KEEPALIVE
int ywasm_web_host_dispatch(int op, void* packet_ptr) {
    if (!packet_ptr) return 0;
    YWASM_WEB_PACKET* p = (YWASM_WEB_PACKET*)packet_ptr;
    p->ret_u[0] = p->ret_u[1] = p->ret_u[2] = p->ret_u[3] = 0;

    if (op == YWASM_OP_YNAME_HASH) {
        u32 len = p->u[0];
        if (len >= YWASM_WEB_BUF_CAP) return 0;
        p->buf[len] = '\0';
        unpack_u64((u64)yname_hash((const char*)p->buf), &p->ret_u[0], &p->ret_u[1]);
        return 1;
    }

    u64 world_packed = pack_u64(p->u[0], p->u[1]);
    if (g_web_active_world_packed == 0 || world_packed != g_web_active_world_packed) {
        p->ret_u[0] = (u32)YSCRIPT_ERR_STALE_HANDLE;
        return 0;
    }
    YSCRIPT_WORLD_HANDLE world = yscript_world_handle_unpack(world_packed);
    ENTITY_HANDLE entity = yscript_entity_handle_unpack(pack_u64(p->u[2], p->u[3]));
    yname n0 = (yname)pack_u64(p->u[4], p->u[5]);
    yname n1 = (yname)pack_u64(p->u[6], p->u[7]);

    switch ((E_YWASM_WEB_OP)op) {
        case YWASM_OP_LAST_ERROR:
            p->ret_u[0] = (u32)yhost_last_error(world);
            return 1;
        case YWASM_OP_ENTITY_IS_ALIVE:
            p->ret_u[0] = yhost_entity_is_alive(world, entity) ? 1U : 0U;
            return 1;
        case YWASM_OP_ENTITY_SPAWN:
            unpack_u64(yscript_entity_handle_pack(yhost_entity_spawn(world, (yname)pack_u64(p->u[2], p->u[3]))), &p->ret_u[0], &p->ret_u[1]);
            return 1;
        case YWASM_OP_ENTITY_DESPAWN:
            p->ret_u[0] = yhost_entity_despawn(world, entity) ? 1U : 0U;
            return 1;
        case YWASM_OP_ENTITY_NAME_GET:
            unpack_u64((u64)yhost_entity_name_get(world, entity), &p->ret_u[0], &p->ret_u[1]);
            return 1;
        case YWASM_OP_ENTITY_NAME_SET:
            p->ret_u[0] = yhost_entity_name_set(world, entity, n0) ? 1U : 0U;
            return 1;
        case YWASM_OP_ENTITY_FIND_BY_NAME:
            unpack_u64(yscript_entity_handle_pack(yhost_entity_find_by_name(world, (yname)pack_u64(p->u[2], p->u[3]))), &p->ret_u[0], &p->ret_u[1]);
            return 1;
        case YWASM_OP_ENTITY_PARENT_SET:
            p->ret_u[0] = yhost_entity_parent_set(world, entity, yscript_entity_handle_unpack(pack_u64(p->u[4], p->u[5]))) ? 1U : 0U;
            return 1;
        case YWASM_OP_POSITION_GET: {
            Vector3 v = {0};
            if (!yhost_position_get(world, entity, &v)) return 0;
            p->ret_f[0] = v.x; p->ret_f[1] = v.y; p->ret_f[2] = v.z;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_POSITION_SET:
            p->ret_u[0] = yhost_position_set(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_TRANSLATE:
            p->ret_u[0] = yhost_translate(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_ROTATION_GET: {
            Quaternion q = {0};
            if (!yhost_rotation_get(world, entity, &q)) return 0;
            p->ret_f[0] = q.x; p->ret_f[1] = q.y; p->ret_f[2] = q.z; p->ret_f[3] = q.w;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_ROTATION_SET:
            p->ret_u[0] = yhost_rotation_set(world, entity, (Quaternion){{{p->f[0], p->f[1], p->f[2], p->f[3]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_ROTATE_AXIS_ANGLE:
            p->ret_u[0] = yhost_rotate_axis_angle(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}, p->f[3]) ? 1U : 0U;
            return 1;
        case YWASM_OP_SCALE_GET: {
            Vector3 v = {0};
            if (!yhost_scale_get(world, entity, &v)) return 0;
            p->ret_f[0] = v.x; p->ret_f[1] = v.y; p->ret_f[2] = v.z;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_SCALE_SET:
            p->ret_u[0] = yhost_scale_set(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_COMPONENT_HAS:
            p->ret_u[0] = yhost_component_has(world, entity, n0) ? 1U : 0U;
            return 1;
        case YWASM_OP_PROPERTY_GET_BYTES: {
            u32 sz = p->u[8];
            if (sz == 0 || sz > YWASM_WEB_BUF_CAP) return 0;
            p->ret_u[0] = yhost_property_get(world, entity, n0, n1, p->buf, sz) ? 1U : 0U;
            return (int)p->ret_u[0];
        }
        case YWASM_OP_PROPERTY_SET_BYTES: {
            u32 sz = p->u[8];
            if (sz == 0 || sz > YWASM_WEB_BUF_CAP) return 0;
            p->ret_u[0] = yhost_property_set(world, entity, n0, n1, p->buf, sz) ? 1U : 0U;
            return (int)p->ret_u[0];
        }
        case YWASM_OP_PROPERTY_GET_F32: {
            f32 v = 0.0f;
            if (!yhost_property_get_f32(world, entity, n0, n1, &v)) return 0;
            p->ret_f[0] = v;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_PROPERTY_SET_F32:
            p->ret_u[0] = yhost_property_set_f32(world, entity, n0, n1, p->f[0]) ? 1U : 0U;
            return 1;
        case YWASM_OP_PROPERTY_GET_I32: {
            i32 v = 0;
            if (!yhost_property_get_i32(world, entity, n0, n1, &v)) return 0;
            p->ret_u[0] = (u32)v;
            return 1;
        }
        case YWASM_OP_PROPERTY_SET_I32:
            p->ret_u[0] = yhost_property_set_i32(world, entity, n0, n1, (i32)p->u[8]) ? 1U : 0U;
            return 1;
        case YWASM_OP_PROPERTY_GET_BOOL: {
            b8 v = false;
            if (!yhost_property_get_bool(world, entity, n0, n1, &v)) return 0;
            p->ret_u[0] = v ? 1U : 0U;
            return 1;
        }
        case YWASM_OP_PROPERTY_SET_BOOL:
            p->ret_u[0] = yhost_property_set_bool(world, entity, n0, n1, p->u[8] != 0) ? 1U : 0U;
            return 1;
        case YWASM_OP_PROPERTY_GET_VEC3: {
            Vector3 v = {0};
            if (!yhost_property_get_vec3(world, entity, n0, n1, &v)) return 0;
            p->ret_f[0] = v.x; p->ret_f[1] = v.y; p->ret_f[2] = v.z;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_PROPERTY_SET_VEC3:
            p->ret_u[0] = yhost_property_set_vec3(world, entity, n0, n1, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_INPUT_DOWN:
            if (p->u[2] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[2]] = '\0';
            p->ret_u[0] = yhost_input_action_down(world, (const char*)p->buf) ? 1U : 0U;
            return 1;
        case YWASM_OP_INPUT_JUST_PRESSED:
            if (p->u[2] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[2]] = '\0';
            p->ret_u[0] = yhost_input_action_just_pressed(world, (const char*)p->buf) ? 1U : 0U;
            return 1;
        case YWASM_OP_INPUT_JUST_RELEASED:
            if (p->u[2] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[2]] = '\0';
            p->ret_u[0] = yhost_input_action_just_released(world, (const char*)p->buf) ? 1U : 0U;
            return 1;
        case YWASM_OP_INPUT_VALUE:
            if (p->u[2] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[2]] = '\0';
            p->ret_f[0] = yhost_input_action_value(world, (const char*)p->buf);
            return 1;
        case YWASM_OP_INPUT_VECTOR2: {
            if (p->u[2] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[2]] = '\0';
            Vector2 v = yhost_input_action_vector2(world, (const char*)p->buf);
            p->ret_f[0] = v.x; p->ret_f[1] = v.y;
            p->ret_u[0] = 1U;
            return 1;
        }
        case YWASM_OP_PHYSICS_RAYCAST: {
            YHOST_RAY_HIT hit = {0};
            if (!yhost_physics_raycast(world, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}, (Vector3){{{p->f[3], p->f[4], p->f[5]}}}, p->f[6], &hit)) return 0;
            unpack_u64(yscript_entity_handle_pack(hit.entity), &p->ret_u[0], &p->ret_u[1]);
            p->ret_f[0] = hit.position.x; p->ret_f[1] = hit.position.y; p->ret_f[2] = hit.position.z;
            p->ret_f[3] = hit.normal.x;   p->ret_f[4] = hit.normal.y;   p->ret_f[5] = hit.normal.z;
            p->ret_f[6] = hit.distance;
            return 1;
        }
        case YWASM_OP_PHYSICS_FORCE_ADD:
            p->ret_u[0] = yhost_physics_force_add(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_PHYSICS_IMPULSE_ADD:
            p->ret_u[0] = yhost_physics_impulse_add(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_PHYSICS_TORQUE_ADD:
            p->ret_u[0] = yhost_physics_torque_add(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_PHYSICS_VELOCITY_SET:
            p->ret_u[0] = yhost_physics_velocity_set(world, entity, (Vector3){{{p->f[0], p->f[1], p->f[2]}}}, (Vector3){{{p->f[3], p->f[4], p->f[5]}}}) ? 1U : 0U;
            return 1;
        case YWASM_OP_AUDIO_PLAY:
            p->ret_u[0] = yhost_audio_play(world, entity) ? 1U : 0U;
            return 1;
        case YWASM_OP_AUDIO_STOP:
            p->ret_u[0] = yhost_audio_stop(world, entity) ? 1U : 0U;
            return 1;
        case YWASM_OP_AUDIO_PAUSE:
            p->ret_u[0] = yhost_audio_pause(world, entity, p->u[4] != 0) ? 1U : 0U;
            return 1;
        case YWASM_OP_AUDIO_IS_PLAYING:
            p->ret_u[0] = yhost_audio_is_playing(world, entity) ? 1U : 0U;
            return 1;
        case YWASM_OP_EVENT_EMIT: {
            YSCRIPT_EVENT ev = {
                .name = (yname)pack_u64(p->u[2], p->u[3]),
                .sender = yscript_entity_handle_unpack(pack_u64(p->u[4], p->u[5])),
                .payload = {.u64_val = {pack_u64(p->u[6], p->u[7]), pack_u64(p->u[8], p->u[9])}},
            };
            p->ret_u[0] = yhost_event_emit(world, &ev) ? 1U : 0U;
            return 1;
        }
        case YWASM_OP_LOG:
            if (p->u[3] >= YWASM_WEB_BUF_CAP) return 0;
            p->buf[p->u[3]] = '\0';
            p->ret_u[0] = yhost_log(world, (E_YSCRIPT_LOG_LEVEL)p->u[2], (const char*)p->buf) ? 1U : 0U;
            return 1;
        default:
            return 0;
    }
}

EM_JS(int, js_script_wasm_available, (void), {
    return (Module.scriptWasm && Module.scriptWasm.isAvailable()) ? 1 : 0;
})
EM_JS(int, js_script_wasm_load_module, (const u8* bytes, u32 size, u32 mem_cap_bytes), {
    return Module.scriptWasm ? Module.scriptWasm.loadModule(bytes, size, mem_cap_bytes) : 0;
})
EM_JS(void, js_script_wasm_unload_module, (int mod_id), {
    if (Module.scriptWasm) Module.scriptWasm.unloadModule(mod_id);
})
EM_JS(int, js_script_wasm_create_instance, (int mod_id, void* packet_ptr), {
    return Module.scriptWasm ? Module.scriptWasm.createInstance(mod_id, packet_ptr) : 0;
})
EM_JS(void, js_script_wasm_destroy_instance, (int inst_id), {
    if (Module.scriptWasm) Module.scriptWasm.destroyInstance(inst_id);
})
EM_JS(int, js_script_wasm_call_lifecycle, (int inst_id, int hook, u32 w_lo, u32 w_hi, u32 e_lo, u32 e_hi, f32 dt, u32 ev_lo, u32 ev_hi, u32 s_lo, u32 s_hi, u32 p0_lo, u32 p0_hi, u32 p1_lo, u32 p1_hi), {
    return Module.scriptWasm ? Module.scriptWasm.callLifecycle(inst_id, hook, w_lo, w_hi, e_lo, e_hi, dt, ev_lo, ev_hi, s_lo, s_hi, p0_lo, p0_hi, p1_lo, p1_hi) : 9;
})
EM_JS(int, js_script_wasm_get_export_u32, (int inst_id, const char* name, u32* out_val), {
    return Module.scriptWasm ? Module.scriptWasm.getExportU32(inst_id, name, out_val) : 0;
})
EM_JS(int, js_script_wasm_read_mem, (int inst_id, u32 guest_ptr, void* dst, u32 size), {
    return Module.scriptWasm ? Module.scriptWasm.readMemory(inst_id, guest_ptr, dst, size) : 0;
})
EM_JS(int, js_script_wasm_write_mem, (int inst_id, u32 guest_ptr, const void* src, u32 size), {
    return Module.scriptWasm ? Module.scriptWasm.writeMemory(inst_id, guest_ptr, src, size) : 0;
})
EM_JS(u32, js_script_wasm_mem_size, (int inst_id), {
    return Module.scriptWasm ? Module.scriptWasm.getMemorySize(inst_id) : 0;
})
EM_JS(int, js_script_wasm_grow_mem, (int inst_id, u32 delta_pages), {
    return Module.scriptWasm ? Module.scriptWasm.growMemory(inst_id, delta_pages) : 0;
})

typedef struct WEB_WASM_BACKEND {
    YSCRIPT_RUNTIME* runtime;
    SCRIPT_WASM_CONFIG config;
    YWASM_WEB_PACKET packet;
} WEB_WASM_BACKEND;

typedef struct WEB_WASM_MODULE {
    WEB_WASM_BACKEND* backend;
    int js_mod_id;
    u64 linear_cap_bytes;
    u32 instance_count;
    b8 has_schema;
    YSTRUCT_DESC schema;
    YPROPERTY_DESC* props;
    char** owned_strings;
    u32 owned_string_count;
    u8* default_bytes;
    u32 default_size;
} WEB_WASM_MODULE;

typedef struct WEB_WASM_INSTANCE {
    WEB_WASM_MODULE* module;
    ENTITY_HANDLE entity;
    int js_inst_id;
    u32 props_data_ptr;
    b8 has_props_ptr;
} WEB_WASM_INSTANCE;

static void web_schema_free(WEB_WASM_MODULE* mod) {
    if (!mod || !mod->backend) return;
    const ALLOCATOR* alloc = yscript_runtime_allocator(mod->backend->runtime);
    if (mod->owned_strings) {
        for (u32 i = 0; i < mod->owned_string_count; ++i) {
            if (mod->owned_strings[i]) allocator_free(alloc, mod->owned_strings[i], strlen(mod->owned_strings[i]) + 1U);
        }
        allocator_free(alloc, mod->owned_strings, (u64)mod->owned_string_count * sizeof(char*));
        mod->owned_strings = 0;
        mod->owned_string_count = 0;
    }
    if (mod->props) {
        allocator_free(alloc, mod->props, (u64)mod->schema.property_count * sizeof(YPROPERTY_DESC));
        mod->props = 0;
    }
    if (mod->default_bytes) {
        allocator_free(alloc, mod->default_bytes, mod->default_size);
        mod->default_bytes = 0;
        mod->default_size = 0;
    }
    mod->schema = (YSTRUCT_DESC){0};
    mod->has_schema = false;
}

static char* web_dup_guest_cstr(WEB_WASM_MODULE* mod, int inst_id, u32 guest_ptr, u32* str_idx) {
    if (guest_ptr == 0) return 0;
    u32 mem_sz = js_script_wasm_mem_size(inst_id);
    if (guest_ptr >= mem_sz) return 0;
    char tmp[512];
    u32 avail = mem_sz - guest_ptr;
    if (avail > sizeof(tmp)) avail = (u32)sizeof(tmp);
    if (!js_script_wasm_read_mem(inst_id, guest_ptr, tmp, avail)) return 0;
    tmp[avail - 1U] = '\0';
    u64 len = strlen(tmp);
    char* copy = allocator_allocate(yscript_runtime_allocator(mod->backend->runtime), len + 1U, 1, MEMORY_TAG_GAME);
    if (!copy) return 0;
    memcpy(copy, tmp, (size_t)len + 1U);
    mod->owned_strings[(*str_idx)++] = copy;
    return copy;
}

static E_YSCRIPT_STATUS web_load_module(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    WEB_WASM_BACKEND* backend = backend_ctx;
    if (!backend || !desc || !out_module || !desc->bytes || desc->byte_size == 0 || desc->byte_size > (u64)UINT32_MAX) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    u64 linear_cap = desc->memory_cap_bytes ? desc->memory_cap_bytes : backend->config.default_memory_cap_bytes;
    int mod_id = js_script_wasm_load_module(desc->bytes, (u32)desc->byte_size, (u32)(linear_cap > UINT32_MAX ? UINT32_MAX : linear_cap));
    if (mod_id < 0) return (mod_id == -2) ? YSCRIPT_ERR_NO_MEMORY : YSCRIPT_ERR_LOAD_FAILED;
    if (mod_id == 0) return YSCRIPT_ERR_LOAD_FAILED;

    const ALLOCATOR* alloc = yscript_runtime_allocator(backend->runtime);
    WEB_WASM_MODULE* mod = allocator_allocate(alloc, sizeof(WEB_WASM_MODULE), _Alignof(WEB_WASM_MODULE), MEMORY_TAG_GAME);
    if (!mod) {
        js_script_wasm_unload_module(mod_id);
        return YSCRIPT_ERR_NO_MEMORY;
    }
    mod->backend = backend;
    mod->js_mod_id = mod_id;
    mod->linear_cap_bytes = linear_cap;

    int probe = js_script_wasm_create_instance(mod_id, &backend->packet);
    if (probe > 0) {
        u32 abi_ver = 0;
        if (js_script_wasm_get_export_u32(probe, "yscript_abi_version", &abi_ver)) {
            if (abi_ver < YSCRIPT_API_VERSION_MIN || abi_ver > YSCRIPT_API_VERSION) {
                js_script_wasm_destroy_instance(probe);
                js_script_wasm_unload_module(mod_id);
                allocator_free(alloc, mod, sizeof(WEB_WASM_MODULE));
                return YSCRIPT_ERR_API_VERSION_MISMATCH;
            }
        }
        u32 schema_ptr = 0;
        u32 data_ptr = 0;
        if (js_script_wasm_get_export_u32(probe, "yscript_props_schema_ptr", &schema_ptr) && schema_ptr != 0 &&
            js_script_wasm_get_export_u32(probe, "yscript_props_data_ptr", &data_ptr) && data_ptr != 0) {
            YWASM_SCHEMA_HEADER hdr = {0};
            if (js_script_wasm_read_mem(probe, schema_ptr, &hdr, sizeof(hdr)) &&
                hdr.magic == YWASM_SCHEMA_MAGIC && hdr.version == YWASM_SCHEMA_VERSION &&
                hdr.field_count <= YWASM_WEB_MAX_SCHEMA_FIELDS && hdr.struct_size > 0 && hdr.struct_size <= YWASM_WEB_BUF_CAP) {
                u32 max_strings = 1U + hdr.field_count * 4U;
                mod->owned_strings = allocator_allocate(alloc, (u64)max_strings * sizeof(char*), _Alignof(char*), MEMORY_TAG_GAME);
                mod->owned_string_count = max_strings;
                if (hdr.field_count > 0) {
                    mod->props = allocator_allocate(alloc, (u64)hdr.field_count * sizeof(YPROPERTY_DESC), _Alignof(YPROPERTY_DESC), MEMORY_TAG_GAME);
                }
                YWASM_PROP_FIELD fields[YWASM_WEB_MAX_SCHEMA_FIELDS];
                b8 ok = (mod->owned_strings != 0) && (hdr.field_count == 0 || (mod->props != 0 && js_script_wasm_read_mem(probe, hdr.fields_ptr, fields, hdr.field_count * (u32)sizeof(YWASM_PROP_FIELD))));
                if (ok) {
                    u32 str_idx = 0;
                    const char* sname = web_dup_guest_cstr(mod, probe, hdr.name_ptr, &str_idx);
                    mod->schema = (YSTRUCT_DESC){
                        .name = sname ? sname : "WasmScriptProps",
                        .size = hdr.struct_size,
                        .alignment = hdr.alignment ? hdr.alignment : 1U,
                        .property_count = hdr.field_count,
                        .properties = mod->props,
                    };
                    for (u32 i = 0; i < hdr.field_count; ++i) {
                        mod->props[i] = (YPROPERTY_DESC){
                            .name = web_dup_guest_cstr(mod, probe, fields[i].name_ptr, &str_idx),
                            .old_name = web_dup_guest_cstr(mod, probe, fields[i].old_name_ptr, &str_idx),
                            .label = web_dup_guest_cstr(mod, probe, fields[i].label_ptr, &str_idx),
                            .tooltip = web_dup_guest_cstr(mod, probe, fields[i].tooltip_ptr, &str_idx),
                            .type = (E_YPROPERTY_TYPE)fields[i].type,
                            .flags = fields[i].flags,
                            .offset = fields[i].offset,
                            .size = fields[i].size,
                            .min = fields[i].min,
                            .max = fields[i].max,
                            .step = fields[i].step,
                        };
                    }
                    u32 def_ptr = 0;
                    if (!js_script_wasm_get_export_u32(probe, "yscript_props_default_ptr", &def_ptr) || def_ptr == 0) def_ptr = data_ptr;
                    mod->default_bytes = allocator_allocate(alloc, hdr.struct_size, mod->schema.alignment, MEMORY_TAG_GAME);
                    if (mod->default_bytes && js_script_wasm_read_mem(probe, def_ptr, mod->default_bytes, hdr.struct_size)) {
                        mod->default_size = hdr.struct_size;
                        mod->schema.default_value = mod->default_bytes;
                        if (ystruct_check(&mod->schema)) mod->has_schema = true;
                    }
                }
                if (!mod->has_schema) web_schema_free(mod);
            }
        }
        js_script_wasm_destroy_instance(probe);
    }

    *out_module = mod;
    return YSCRIPT_OK;
}

static void web_unload_module(void* backend_ctx, void* module) {
    WEB_WASM_BACKEND* backend = backend_ctx;
    WEB_WASM_MODULE* mod = module;
    if (!mod) return;
    web_schema_free(mod);
    if (mod->js_mod_id > 0) js_script_wasm_unload_module(mod->js_mod_id);
    if (backend) allocator_free(yscript_runtime_allocator(backend->runtime), mod, sizeof(WEB_WASM_MODULE));
}

static E_YSCRIPT_STATUS web_create_instance(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    WEB_WASM_BACKEND* backend = backend_ctx;
    WEB_WASM_MODULE* mod = module;
    if (!backend || !mod || !out_instance) return YSCRIPT_ERR_INVALID_ARG;
    int inst_id = js_script_wasm_create_instance(mod->js_mod_id, &backend->packet);
    if (inst_id <= 0) return (inst_id == -2) ? YSCRIPT_ERR_NO_MEMORY : YSCRIPT_ERR_LOAD_FAILED;
    WEB_WASM_INSTANCE* inst = allocator_allocate(yscript_runtime_allocator(backend->runtime), sizeof(WEB_WASM_INSTANCE), _Alignof(WEB_WASM_INSTANCE), MEMORY_TAG_GAME);
    if (!inst) {
        js_script_wasm_destroy_instance(inst_id);
        return YSCRIPT_ERR_NO_MEMORY;
    }
    inst->module = mod;
    inst->entity = entity;
    inst->js_inst_id = inst_id;
    u32 data_ptr = 0;
    if (js_script_wasm_get_export_u32(inst_id, "yscript_props_data_ptr", &data_ptr) && data_ptr != 0) {
        inst->props_data_ptr = data_ptr;
        inst->has_props_ptr = true;
    }
    ++mod->instance_count;
    *out_instance = inst;
    return YSCRIPT_OK;
}

static void web_destroy_instance(void* backend_ctx, void* module, void* instance) {
    WEB_WASM_BACKEND* backend = backend_ctx;
    WEB_WASM_MODULE* mod = module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!inst) return;
    if (inst->js_inst_id > 0) js_script_wasm_destroy_instance(inst->js_inst_id);
    if (mod && mod->instance_count > 0) --mod->instance_count;
    if (backend) allocator_free(yscript_runtime_allocator(backend->runtime), inst, sizeof(WEB_WASM_INSTANCE));
}

static E_YSCRIPT_STATUS web_call_lifecycle(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    (void)backend_ctx;
    (void)module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!inst || !args) return YSCRIPT_ERR_INVALID_ARG;
    u32 w_lo, w_hi, e_lo, e_hi, ev_lo = 0, ev_hi = 0, s_lo = 0, s_hi = 0, p0_lo = 0, p0_hi = 0, p1_lo = 0, p1_hi = 0;
    u64 wp = yscript_world_handle_pack(args->world);
    unpack_u64(wp, &w_lo, &w_hi);
    unpack_u64(yscript_entity_handle_pack(entity_handle_is_valid(args->entity) ? args->entity : inst->entity), &e_lo, &e_hi);
    if (hook == YSCRIPT_LIFECYCLE_ON_EVENT && args->event) {
        unpack_u64((u64)args->event->name, &ev_lo, &ev_hi);
        unpack_u64(yscript_entity_handle_pack(args->event->sender), &s_lo, &s_hi);
        unpack_u64(args->event->payload.u64_val[0], &p0_lo, &p0_hi);
        unpack_u64(args->event->payload.u64_val[1], &p1_lo, &p1_hi);
    }
    g_web_active_world_packed = wp;
    int rc = js_script_wasm_call_lifecycle(inst->js_inst_id, (int)hook, w_lo, w_hi, e_lo, e_hi, args->delta_time, ev_lo, ev_hi, s_lo, s_hi, p0_lo, p0_hi, p1_lo, p1_hi);
    g_web_active_world_packed = 0;
    return (E_YSCRIPT_STATUS)rc;
}

static const YSTRUCT_DESC* web_reflect_properties(void* backend_ctx, void* module) {
    (void)backend_ctx;
    WEB_WASM_MODULE* mod = module;
    return (mod && mod->has_schema) ? &mod->schema : 0;
}

static E_YSCRIPT_STATUS web_property_buffer_get(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)backend_ctx;
    WEB_WASM_MODULE* mod = module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !out_buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (!inst->has_props_ptr || buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;
    return js_script_wasm_read_mem(inst->js_inst_id, inst->props_data_ptr, out_buf, buf_size) ? YSCRIPT_OK : YSCRIPT_ERR_RUNTIME_TRAP;
}

static E_YSCRIPT_STATUS web_property_buffer_set(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    (void)backend_ctx;
    WEB_WASM_MODULE* mod = module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (!inst->has_props_ptr || buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;
    return js_script_wasm_write_mem(inst->js_inst_id, inst->props_data_ptr, buf, buf_size) ? YSCRIPT_OK : YSCRIPT_ERR_RUNTIME_TRAP;
}

static E_YSCRIPT_STATUS web_snapshot_save(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)backend_ctx;
    (void)module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!inst || !out_size) return YSCRIPT_ERR_INVALID_ARG;
    u32 mem_sz = js_script_wasm_mem_size(inst->js_inst_id);
    u64 total = sizeof(YWASM_SNAPSHOT_HEADER) + (u64)mem_sz;
    *out_size = total;
    if (!out_buf || cap < total) return YSCRIPT_ERR_NO_MEMORY;
    YWASM_SNAPSHOT_HEADER hdr = {.magic = YWASM_SNAPSHOT_MAGIC, .version = YWASM_SNAPSHOT_VERSION, .mode = 0, .data_size = mem_sz};
    memcpy(out_buf, &hdr, sizeof(hdr));
    if (mem_sz > 0 && !js_script_wasm_read_mem(inst->js_inst_id, 0, (u8*)out_buf + sizeof(hdr), mem_sz)) return YSCRIPT_ERR_RUNTIME_TRAP;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS web_snapshot_restore(void* backend_ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)backend_ctx;
    WEB_WASM_MODULE* mod = module;
    WEB_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !buf || size < sizeof(YWASM_SNAPSHOT_HEADER)) return YSCRIPT_ERR_INVALID_ARG;
    YWASM_SNAPSHOT_HEADER hdr = {0};
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != YWASM_SNAPSHOT_MAGIC || hdr.version != YWASM_SNAPSHOT_VERSION || hdr.mode != 0 || sizeof(hdr) + (u64)hdr.data_size != size) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    u32 cur_sz = js_script_wasm_mem_size(inst->js_inst_id);
    if (hdr.data_size > cur_sz) {
        if ((u64)hdr.data_size > mod->linear_cap_bytes) return YSCRIPT_ERR_NO_MEMORY;
        u32 pages = (u32)(((u64)(hdr.data_size - cur_sz) + YSCRIPT_WASM_PAGE_SIZE - 1ULL) / YSCRIPT_WASM_PAGE_SIZE);
        if (!js_script_wasm_grow_mem(inst->js_inst_id, pages)) return YSCRIPT_ERR_NO_MEMORY;
    }
    if (hdr.data_size > 0 && !js_script_wasm_write_mem(inst->js_inst_id, 0, (const u8*)buf + sizeof(hdr), hdr.data_size)) return YSCRIPT_ERR_RUNTIME_TRAP;
    return YSCRIPT_OK;
}

static void web_shutdown(void* backend_ctx) {
    WEB_WASM_BACKEND* backend = backend_ctx;
    if (backend) allocator_free(yscript_runtime_allocator(backend->runtime), backend, sizeof(WEB_WASM_BACKEND));
}

b8 script_wasm_is_available(void) {
    return js_script_wasm_available() != 0;
}

E_YSCRIPT_STATUS script_wasm_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_WASM_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime) return YSCRIPT_ERR_INVALID_ARG;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    if (!script_wasm_is_available()) return YSCRIPT_ERR_NOT_SUPPORTED;
    WEB_WASM_BACKEND* backend = allocator_allocate(yscript_runtime_allocator(runtime), sizeof(WEB_WASM_BACKEND), _Alignof(WEB_WASM_BACKEND), MEMORY_TAG_GAME);
    if (!backend) return YSCRIPT_ERR_NO_MEMORY;
    backend->runtime = runtime;
    backend->config = (SCRIPT_WASM_CONFIG){
        .default_memory_cap_bytes = (config && config->default_memory_cap_bytes) ? config->default_memory_cap_bytes : YSCRIPT_WASM_DEFAULT_MEMORY_CAP,
        .default_tick_fuel = (config && config->default_tick_fuel) ? config->default_tick_fuel : YSCRIPT_WASM_DEFAULT_TICK_FUEL,
        .stack_size_bytes = (config && config->stack_size_bytes) ? config->stack_size_bytes : YSCRIPT_WASM_DEFAULT_STACK_SIZE,
    };
    SCRIPT_BACKEND vtable = {
        .api_version = YSCRIPT_API_VERSION,
        .name = YSCRIPT_BACKEND_WASM_NAME,
        .user_data = backend,
        .load_module = web_load_module,
        .unload_module = web_unload_module,
        .create_instance = web_create_instance,
        .destroy_instance = web_destroy_instance,
        .call_lifecycle = web_call_lifecycle,
        .reflect_properties = web_reflect_properties,
        .property_buffer_get = web_property_buffer_get,
        .property_buffer_set = web_property_buffer_set,
        .snapshot_save = web_snapshot_save,
        .snapshot_restore = web_snapshot_restore,
        .shutdown = web_shutdown,
    };
    E_YSCRIPT_STATUS st = yscript_backend_register(runtime, &vtable, out_id);
    if (st != YSCRIPT_OK) web_shutdown(backend);
    return st;
}

b8 script_wasm_module_memory_stats(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, SCRIPT_WASM_MEMORY_STATS* out_stats) {
    WEB_WASM_MODULE* mod = yscript_module_impl_get(runtime, module);
    if (!mod || !out_stats) return false;
    *out_stats = (SCRIPT_WASM_MEMORY_STATS){
        .linear_memory_cap_bytes = mod->linear_cap_bytes,
        .instance_count = mod->instance_count,
    };
    return true;
}

u64 script_wasm_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    (void)runtime;
    (void)instance;
    return 0;  // Browser native WebAssembly runs at full speed without interpreter fuel counters.
}

#else  // Native / Android / Quest with vendored WAMR

#include "script_wasm_wamr.h"

b8 script_wasm_is_available(void) {
    return true;
}

E_YSCRIPT_STATUS script_wasm_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_WASM_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime) return YSCRIPT_ERR_INVALID_ARG;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    SCRIPT_BACKEND vtable = {0};
    E_YSCRIPT_STATUS st = script_wasm_wamr_create_backend(runtime, config, &vtable);
    if (st != YSCRIPT_OK) return st;
    st = yscript_backend_register(runtime, &vtable, out_id);
    if (st != YSCRIPT_OK && vtable.shutdown) {
        vtable.shutdown(vtable.user_data);
    }
    return st;
}

b8 script_wasm_module_memory_stats(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, SCRIPT_WASM_MEMORY_STATS* out_stats) {
    void* impl = yscript_module_impl_get(runtime, module);
    if (!impl) return false;
    return script_wasm_wamr_module_memory_stats(impl, out_stats);
}

u64 script_wasm_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    if (!impl) return 0;
    return script_wasm_wamr_instance_last_fuel_used(impl);
}

#endif
