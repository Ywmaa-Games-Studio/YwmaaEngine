#include "script_wasm_wamr.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/yheap.h"
#include "platform_ywmaa/wamr_platform_ywmaa.h"
#include "scripting/yhost_api.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpedantic"
#include "wasm.h"
#include "wasm_export.h"
#pragma clang diagnostic pop

#ifndef YMEMORY_NO_THREADS
#include <stdatomic.h>
#endif
#include <string.h>

#define YWASM_MAX_STR_BYTES     4096U
#define YWASM_MAX_PROP_BYTES    65536U
#define YWASM_MAX_SCHEMA_FIELDS 128U
#define YWASM_HEAP_HEADROOM     (2ULL * 1024ULL * 1024ULL)

// ---- Refcounted global WAMR lifecycle ----

static u32 g_wamr_refcount = 0;

#ifndef YMEMORY_NO_THREADS
static atomic_flag g_wamr_lock = ATOMIC_FLAG_INIT;
static inline void wamr_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_wamr_lock, memory_order_acquire)) {
    }
}
static inline void wamr_unlock(void) {
    atomic_flag_clear_explicit(&g_wamr_lock, memory_order_release);
}
#else
static inline void wamr_lock(void) {}
static inline void wamr_unlock(void) {}
#endif

// ---- Internal structs ----

typedef struct SCRIPT_WASM_BACKEND {
    YSCRIPT_RUNTIME* runtime;
    SCRIPT_WASM_CONFIG config;
} SCRIPT_WASM_BACKEND;

typedef struct SCRIPT_WASM_MODULE {
    SCRIPT_WASM_BACKEND* backend;
    YHEAP heap;
    b8 heap_initialized;
    u8* wasm_bytes;
    u64 wasm_byte_size;
    wasm_module_t wasm_module;
    u64 linear_cap_bytes;
    u64 tick_fuel_budget;
    u32 instance_count;

    // Owned host copy of reflected YSTRUCT_DESC schema (allocated via runtime->allocator).
    b8 has_schema;
    YSTRUCT_DESC schema;
    YPROPERTY_DESC* props;
    char** owned_strings;
    u32 owned_string_count;
    u8* default_bytes;
    u32 default_size;
} SCRIPT_WASM_MODULE;

typedef struct SCRIPT_WASM_INSTANCE {
    SCRIPT_WASM_MODULE* module;
    ENTITY_HANDLE entity;
    wasm_module_inst_t module_inst;
    wasm_exec_env_t exec_env;

    wasm_function_inst_t fn_on_create;
    wasm_function_inst_t fn_on_fixed_update;
    wasm_function_inst_t fn_on_update;
    wasm_function_inst_t fn_on_event;
    wasm_function_inst_t fn_on_destroy;
    wasm_function_inst_t fn_props_data_ptr;
    wasm_function_inst_t fn_snapshot_ptr;
    wasm_function_inst_t fn_snapshot_size;

    u64 active_world_packed;
    u64 last_fuel_used;
    u32 props_data_ptr;
    b8 has_props_ptr;
} SCRIPT_WASM_INSTANCE;

// ---- Guest memory & validation helpers ----

static SCRIPT_WASM_INSTANCE* host_get_instance(wasm_exec_env_t exec_env, u64 world_packed, YSCRIPT_WORLD_HANDLE* out_world) {
    SCRIPT_WASM_INSTANCE* inst = wasm_runtime_get_user_data(exec_env);
    if (!inst || !inst->module_inst) return 0;
    // Reject calls referencing any world other than the active invocation's world.
    if (inst->active_world_packed == 0 || world_packed != inst->active_world_packed) {
        return 0;
    }
    if (out_world) *out_world = yscript_world_handle_unpack(world_packed);
    return inst;
}

static b8 guest_read_string(wasm_module_inst_t module_inst, u32 ptr, u32 len, char* dst, u32 dst_cap) {
    if (!dst || dst_cap == 0) return false;
    dst[0] = '\0';
    if (ptr == 0 || len == 0 || len >= dst_cap || len > YWASM_MAX_STR_BYTES) return false;
    if (!wasm_runtime_validate_app_addr(module_inst, (uint64_t)ptr, (uint64_t)len)) {
        wasm_runtime_clear_exception(module_inst);
        return false;
    }
    const char* src = wasm_runtime_addr_app_to_native(module_inst, (uint64_t)ptr);
    if (!src) return false;
    memcpy(dst, src, len);
    dst[len] = '\0';
    return true;
}

static b8 guest_read_cstr_bounded(wasm_module_inst_t module_inst, u32 ptr, char* dst, u32 dst_cap) {
    if (!dst || dst_cap == 0) return false;
    dst[0] = '\0';
    if (ptr == 0) return false;
    uint64_t start = 0;
    uint64_t end = 0;
    if (!wasm_runtime_get_app_addr_range(module_inst, (uint64_t)ptr, &start, &end)) return false;
    if ((u64)ptr >= end) return false;
    u64 max_scan = end - (u64)ptr;
    if (max_scan > dst_cap) max_scan = dst_cap;
    const char* src = wasm_runtime_addr_app_to_native(module_inst, (uint64_t)ptr);
    if (!src) return false;
    for (u64 i = 0; i < max_scan; ++i) {
        dst[i] = src[i];
        if (src[i] == '\0') return true;
    }
    dst[dst_cap - 1U] = '\0';
    return false;
}

static void* guest_ptr_mut(wasm_module_inst_t module_inst, u32 ptr, u32 size) {
    if (ptr == 0 || size == 0) return 0;
    if (!wasm_runtime_validate_app_addr(module_inst, (uint64_t)ptr, (uint64_t)size)) {
        wasm_runtime_clear_exception(module_inst);
        return 0;
    }
    return wasm_runtime_addr_app_to_native(module_inst, (uint64_t)ptr);
}

static const void* guest_ptr_const(wasm_module_inst_t module_inst, u32 ptr, u32 size) {
    return guest_ptr_mut(module_inst, ptr, size);
}

static u64 guest_linear_memory_bytes(wasm_module_inst_t module_inst) {
    uint64_t start = 0;
    uint64_t end = 0;
    if (!wasm_runtime_get_app_addr_range(module_inst, 0, &start, &end)) return 0;
    return (end > start) ? (end - start) : 0;
}

// ---- Raw "yhost" native imports ----

static void host_yname_hash(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint64_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    wasm_module_inst_t mi = wasm_runtime_get_module_inst(exec_env);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!guest_read_string(mi, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0ULL);
        return;
    }
    native_raw_set_return((uint64_t)yname_hash(buf));
}

static void host_last_error(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return((uint32_t)YSCRIPT_ERR_STALE_HANDLE);
        return;
    }
    native_raw_set_return((uint32_t)yhost_last_error(world));
}

static void host_entity_is_alive(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_entity_is_alive(world, yscript_entity_handle_unpack(entity_packed)) ? 1U : 0U);
}

static void host_entity_spawn(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint64_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, name, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0ULL);
        return;
    }
    native_raw_set_return(yscript_entity_handle_pack(yhost_entity_spawn(world, (yname)name)));
}

static void host_entity_despawn(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_entity_despawn(world, yscript_entity_handle_unpack(entity_packed)) ? 1U : 0U);
}

static void host_entity_name_get(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint64_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0ULL);
        return;
    }
    native_raw_set_return((uint64_t)yhost_entity_name_get(world, yscript_entity_handle_unpack(entity_packed)));
}

static void host_entity_name_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, name, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_entity_name_set(world, yscript_entity_handle_unpack(entity_packed), (yname)name) ? 1U : 0U);
}

static void host_entity_find_by_name(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint64_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, name, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0ULL);
        return;
    }
    native_raw_set_return(yscript_entity_handle_pack(yhost_entity_find_by_name(world, (yname)name)));
}

static void host_entity_parent_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, parent_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_entity_parent_set(world, yscript_entity_handle_unpack(entity_packed), yscript_entity_handle_unpack(parent_packed)) ? 1U : 0U);
}

static void host_position_get(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32) * 3U);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    Vector3 pos = {0};
    if (!yhost_position_get(world, yscript_entity_handle_unpack(entity_packed), &pos)) {
        native_raw_set_return(0);
        return;
    }
    out[0] = pos.x;
    out[1] = pos.y;
    out[2] = pos.z;
    native_raw_set_return(1U);
}

static void host_position_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, x, args);
    native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, z, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 pos = {{{x, y, z}}};
    native_raw_set_return(yhost_position_set(world, yscript_entity_handle_unpack(entity_packed), pos) ? 1U : 0U);
}

static void host_translate(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, dx, args);
    native_raw_get_arg(float, dy, args);
    native_raw_get_arg(float, dz, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 delta = {{{dx, dy, dz}}};
    native_raw_set_return(yhost_translate(world, yscript_entity_handle_unpack(entity_packed), delta) ? 1U : 0U);
}

static void host_rotation_get(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32) * 4U);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    Quaternion q = {0};
    if (!yhost_rotation_get(world, yscript_entity_handle_unpack(entity_packed), &q)) {
        native_raw_set_return(0);
        return;
    }
    out[0] = q.x;
    out[1] = q.y;
    out[2] = q.z;
    out[3] = q.w;
    native_raw_set_return(1U);
}

static void host_rotation_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, x, args);
    native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, z, args);
    native_raw_get_arg(float, w, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Quaternion q = {{{x, y, z, w}}};
    native_raw_set_return(yhost_rotation_set(world, yscript_entity_handle_unpack(entity_packed), q) ? 1U : 0U);
}

static void host_rotate_axis_angle(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, ax, args);
    native_raw_get_arg(float, ay, args);
    native_raw_get_arg(float, az, args);
    native_raw_get_arg(float, angle_rad, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 axis = {{{ax, ay, az}}};
    native_raw_set_return(yhost_rotate_axis_angle(world, yscript_entity_handle_unpack(entity_packed), axis, angle_rad) ? 1U : 0U);
}

static void host_scale_get(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32) * 3U);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    Vector3 s = {0};
    if (!yhost_scale_get(world, yscript_entity_handle_unpack(entity_packed), &s)) {
        native_raw_set_return(0);
        return;
    }
    out[0] = s.x;
    out[1] = s.y;
    out[2] = s.z;
    native_raw_set_return(1U);
}

static void host_scale_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, x, args);
    native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, z, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 s = {{{x, y, z}}};
    native_raw_set_return(yhost_scale_set(world, yscript_entity_handle_unpack(entity_packed), s) ? 1U : 0U);
}

static void host_component_has(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_component_has(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name) ? 1U : 0U);
}

static void host_property_get_bytes(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    native_raw_get_arg(uint32_t, size, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst || size == 0 || size > YWASM_MAX_PROP_BYTES) {
        native_raw_set_return(0);
        return;
    }
    void* out = guest_ptr_mut(inst->module_inst, out_ptr, size);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_get(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, out, size) ? 1U : 0U);
}

static void host_property_set_bytes(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, size, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst || size == 0 || size > YWASM_MAX_PROP_BYTES) {
        native_raw_set_return(0);
        return;
    }
    const void* src = guest_ptr_const(inst->module_inst, ptr, size);
    if (!src) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_set(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, src, size) ? 1U : 0U);
}

static void host_property_get_f32(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32));
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_get_f32(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, out) ? 1U : 0U);
}

static void host_property_set_f32(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(float, value, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_set_f32(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, value) ? 1U : 0U);
}

static void host_property_get_i32(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    i32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(i32));
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_get_i32(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, out) ? 1U : 0U);
}

static void host_property_set_i32(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(int32_t, value, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_set_i32(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, value) ? 1U : 0U);
}

static void host_property_get_bool(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    u8* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(u8));
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    b8 v = false;
    if (!yhost_property_get_bool(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, &v)) {
        native_raw_set_return(0);
        return;
    }
    *out = v ? 1U : 0U;
    native_raw_set_return(1U);
}

static void host_property_set_bool(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, value, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_property_set_bool(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, value != 0) ? 1U : 0U);
}

static void host_property_get_vec3(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32) * 3U);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    Vector3 v = {0};
    if (!yhost_property_get_vec3(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, &v)) {
        native_raw_set_return(0);
        return;
    }
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    native_raw_set_return(1U);
}

static void host_property_set_vec3(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint64_t, comp_name, args);
    native_raw_get_arg(uint64_t, prop_name, args);
    native_raw_get_arg(float, x, args);
    native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, z, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 v = {{{x, y, z}}};
    native_raw_set_return(yhost_property_set_vec3(world, yscript_entity_handle_unpack(entity_packed), (yname)comp_name, (yname)prop_name, v) ? 1U : 0U);
}

static void host_input_action_down(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_input_action_down(world, buf) ? 1U : 0U);
}

static void host_input_action_just_pressed(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_input_action_just_pressed(world, buf) ? 1U : 0U);
}

static void host_input_action_just_released(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_input_action_just_released(world, buf) ? 1U : 0U);
}

static void host_input_action_value(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(float, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0.0f);
        return;
    }
    native_raw_set_return(yhost_input_action_value(world, buf));
}

static void host_input_action_vector2(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    native_raw_get_arg(uint32_t, out_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0);
        return;
    }
    f32* out = guest_ptr_mut(inst->module_inst, out_ptr, sizeof(f32) * 2U);
    if (!out) {
        native_raw_set_return(0);
        return;
    }
    Vector2 v = yhost_input_action_vector2(world, buf);
    out[0] = v.x;
    out[1] = v.y;
    native_raw_set_return(1U);
}

static void host_physics_raycast(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(float, ox, args);
    native_raw_get_arg(float, oy, args);
    native_raw_get_arg(float, oz, args);
    native_raw_get_arg(float, dx, args);
    native_raw_get_arg(float, dy, args);
    native_raw_get_arg(float, dz, args);
    native_raw_get_arg(float, max_dist, args);
    native_raw_get_arg(uint32_t, out_hit_ptr, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    if (!inst) {
        native_raw_set_return(0);
        return;
    }
    YWASM_RAY_HIT* out_hit = guest_ptr_mut(inst->module_inst, out_hit_ptr, sizeof(YWASM_RAY_HIT));
    if (!out_hit) {
        native_raw_set_return(0);
        return;
    }
    YHOST_RAY_HIT hit = {0};
    Vector3 origin = {{{ox, oy, oz}}};
    Vector3 dir = {{{dx, dy, dz}}};
    if (!yhost_physics_raycast(world, origin, dir, max_dist, &hit)) {
        native_raw_set_return(0);
        return;
    }
    out_hit->entity = yscript_entity_handle_pack(hit.entity);
    out_hit->pos[0] = hit.position.x;
    out_hit->pos[1] = hit.position.y;
    out_hit->pos[2] = hit.position.z;
    out_hit->normal[0] = hit.normal.x;
    out_hit->normal[1] = hit.normal.y;
    out_hit->normal[2] = hit.normal.z;
    out_hit->distance = hit.distance;
    out_hit->reserved = 0.0f;
    native_raw_set_return(1U);
}

static void host_physics_force_add(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, fx, args);
    native_raw_get_arg(float, fy, args);
    native_raw_get_arg(float, fz, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 f = {{{fx, fy, fz}}};
    native_raw_set_return(yhost_physics_force_add(world, yscript_entity_handle_unpack(entity_packed), f) ? 1U : 0U);
}

static void host_physics_impulse_add(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, ix, args);
    native_raw_get_arg(float, iy, args);
    native_raw_get_arg(float, iz, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 im = {{{ix, iy, iz}}};
    native_raw_set_return(yhost_physics_impulse_add(world, yscript_entity_handle_unpack(entity_packed), im) ? 1U : 0U);
}

static void host_physics_torque_add(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, tx, args);
    native_raw_get_arg(float, ty, args);
    native_raw_get_arg(float, tz, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 tq = {{{tx, ty, tz}}};
    native_raw_set_return(yhost_physics_torque_add(world, yscript_entity_handle_unpack(entity_packed), tq) ? 1U : 0U);
}

static void host_physics_velocity_set(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(float, lx, args);
    native_raw_get_arg(float, ly, args);
    native_raw_get_arg(float, lz, args);
    native_raw_get_arg(float, ax, args);
    native_raw_get_arg(float, ay, args);
    native_raw_get_arg(float, az, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    Vector3 lin = {{{lx, ly, lz}}};
    Vector3 ang = {{{ax, ay, az}}};
    native_raw_set_return(yhost_physics_velocity_set(world, yscript_entity_handle_unpack(entity_packed), lin, ang) ? 1U : 0U);
}

static void host_audio_play(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_audio_play(world, yscript_entity_handle_unpack(entity_packed)) ? 1U : 0U);
}

static void host_audio_stop(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_audio_stop(world, yscript_entity_handle_unpack(entity_packed)) ? 1U : 0U);
}

static void host_audio_pause(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    native_raw_get_arg(uint32_t, is_paused, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_audio_pause(world, yscript_entity_handle_unpack(entity_packed), is_paused != 0) ? 1U : 0U);
}

static void host_audio_is_playing(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, entity_packed, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_audio_is_playing(world, yscript_entity_handle_unpack(entity_packed)) ? 1U : 0U);
}

static void host_event_emit(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint64_t, name, args);
    native_raw_get_arg(uint64_t, sender_packed, args);
    native_raw_get_arg(uint64_t, p0, args);
    native_raw_get_arg(uint64_t, p1, args);
    YSCRIPT_WORLD_HANDLE world;
    if (!host_get_instance(exec_env, world_packed, &world)) {
        native_raw_set_return(0);
        return;
    }
    YSCRIPT_EVENT ev = {
        .name = (yname)name,
        .sender = yscript_entity_handle_unpack(sender_packed),
        .payload = {.u64_val = {p0, p1}},
    };
    native_raw_set_return(yhost_event_emit(world, &ev) ? 1U : 0U);
}

static void host_log(wasm_exec_env_t exec_env, uint64_t* args) {
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint64_t, world_packed, args);
    native_raw_get_arg(uint32_t, level, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WASM_INSTANCE* inst = host_get_instance(exec_env, world_packed, &world);
    char buf[YWASM_MAX_STR_BYTES + 1];
    if (!inst || !guest_read_string(inst->module_inst, ptr, len, buf, sizeof(buf))) {
        native_raw_set_return(0);
        return;
    }
    native_raw_set_return(yhost_log(world, (E_YSCRIPT_LOG_LEVEL)level, buf) ? 1U : 0U);
}

static NativeSymbol g_yhost_natives[] = {
    {"yname_hash", (void*)host_yname_hash, "(ii)I", 0},
    {"last_error", (void*)host_last_error, "(I)i", 0},

    {"entity_is_alive", (void*)host_entity_is_alive, "(II)i", 0},
    {"entity_spawn", (void*)host_entity_spawn, "(II)I", 0},
    {"entity_despawn", (void*)host_entity_despawn, "(II)i", 0},
    {"entity_name_get", (void*)host_entity_name_get, "(II)I", 0},
    {"entity_name_set", (void*)host_entity_name_set, "(III)i", 0},
    {"entity_find_by_name", (void*)host_entity_find_by_name, "(II)I", 0},
    {"entity_parent_set", (void*)host_entity_parent_set, "(III)i", 0},

    {"position_get", (void*)host_position_get, "(IIi)i", 0},
    {"position_set", (void*)host_position_set, "(IIfff)i", 0},
    {"translate", (void*)host_translate, "(IIfff)i", 0},
    {"rotation_get", (void*)host_rotation_get, "(IIi)i", 0},
    {"rotation_set", (void*)host_rotation_set, "(IIffff)i", 0},
    {"rotate_axis_angle", (void*)host_rotate_axis_angle, "(IIffff)i", 0},
    {"scale_get", (void*)host_scale_get, "(IIi)i", 0},
    {"scale_set", (void*)host_scale_set, "(IIfff)i", 0},

    {"component_has", (void*)host_component_has, "(III)i", 0},
    {"property_get_bytes", (void*)host_property_get_bytes, "(IIIIii)i", 0},
    {"property_set_bytes", (void*)host_property_set_bytes, "(IIIIii)i", 0},
    {"property_get_f32", (void*)host_property_get_f32, "(IIIIi)i", 0},
    {"property_set_f32", (void*)host_property_set_f32, "(IIIIf)i", 0},
    {"property_get_i32", (void*)host_property_get_i32, "(IIIIi)i", 0},
    {"property_set_i32", (void*)host_property_set_i32, "(IIIIi)i", 0},
    {"property_get_bool", (void*)host_property_get_bool, "(IIIIi)i", 0},
    {"property_set_bool", (void*)host_property_set_bool, "(IIIIi)i", 0},
    {"property_get_vec3", (void*)host_property_get_vec3, "(IIIIi)i", 0},
    {"property_set_vec3", (void*)host_property_set_vec3, "(IIIIfff)i", 0},

    {"input_action_down", (void*)host_input_action_down, "(Iii)i", 0},
    {"input_action_just_pressed", (void*)host_input_action_just_pressed, "(Iii)i", 0},
    {"input_action_just_released", (void*)host_input_action_just_released, "(Iii)i", 0},
    {"input_action_value", (void*)host_input_action_value, "(Iii)f", 0},
    {"input_action_vector2", (void*)host_input_action_vector2, "(Iiii)i", 0},

    {"physics_raycast", (void*)host_physics_raycast, "(Ifffffffi)i", 0},
    {"physics_force_add", (void*)host_physics_force_add, "(IIfff)i", 0},
    {"physics_impulse_add", (void*)host_physics_impulse_add, "(IIfff)i", 0},
    {"physics_torque_add", (void*)host_physics_torque_add, "(IIfff)i", 0},
    {"physics_velocity_set", (void*)host_physics_velocity_set, "(IIffffff)i", 0},

    {"audio_play", (void*)host_audio_play, "(II)i", 0},
    {"audio_stop", (void*)host_audio_stop, "(II)i", 0},
    {"audio_pause", (void*)host_audio_pause, "(IIi)i", 0},
    {"audio_is_playing", (void*)host_audio_is_playing, "(II)i", 0},

    {"event_emit", (void*)host_event_emit, "(IIIII)i", 0},
    {"log", (void*)host_log, "(Iiii)i", 0},
};

// ---- Schema copy helpers ----

static void module_schema_free(SCRIPT_WASM_MODULE* mod) {
    if (!mod || !mod->backend) return;
    const ALLOCATOR* alloc = yscript_runtime_allocator(mod->backend->runtime);
    if (mod->owned_strings) {
        for (u32 i = 0; i < mod->owned_string_count; ++i) {
            if (mod->owned_strings[i]) {
                allocator_free(alloc, mod->owned_strings[i], strlen(mod->owned_strings[i]) + 1U);
            }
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

static char* dup_guest_string(SCRIPT_WASM_MODULE* mod, wasm_module_inst_t mi, u32 guest_ptr, u32* str_idx) {
    if (guest_ptr == 0) return 0;
    char tmp[512];
    if (!guest_read_cstr_bounded(mi, guest_ptr, tmp, sizeof(tmp))) return 0;
    const ALLOCATOR* alloc = yscript_runtime_allocator(mod->backend->runtime);
    u64 len = strlen(tmp);
    char* copy = allocator_allocate(alloc, len + 1U, 1, MEMORY_TAG_GAME);
    if (!copy) return 0;
    memcpy(copy, tmp, (size_t)len + 1U);
    mod->owned_strings[(*str_idx)++] = copy;
    return copy;
}

static b8 supported_schema_prop_type(E_YPROPERTY_TYPE type, u32 size) {
    switch (type) {
        case YPROPERTY_TYPE_BOOL: return size == sizeof(b8);
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32:
        case YPROPERTY_TYPE_F32: return size == 4U;
        case YPROPERTY_TYPE_I64:
        case YPROPERTY_TYPE_U64:
        case YPROPERTY_TYPE_F64:
        case YPROPERTY_TYPE_YNAME:
        case YPROPERTY_TYPE_ENTITY_HANDLE: return size == 8U;
        case YPROPERTY_TYPE_VEC2: return size == 8U;
        case YPROPERTY_TYPE_VEC3: return size == 12U;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: return size == 16U;
        case YPROPERTY_TYPE_ASSET_ID: return size == sizeof(ASSET_ID);
        case YPROPERTY_TYPE_STRING: return size >= 2U && size <= 1024U;
        default: return false;
    }
}

static E_YSCRIPT_STATUS probe_module_abi_and_schema(SCRIPT_WASM_MODULE* mod) {
    b8 oom = false;
    YWAMR_ALLOC_SCOPE scope;
    ywamr_alloc_scope_push(&scope, &mod->heap, &oom);

    char err[128] = {0};
    u32 stack_size = mod->backend->config.stack_size_bytes;
    wasm_module_inst_t probe_inst = wasm_runtime_instantiate(mod->wasm_module, stack_size, 0, err, sizeof(err));
    if (!probe_inst) {
        ywamr_alloc_scope_pop(&scope);
        PRINT_ERROR("script_wasm: failed to instantiate module for probe: %s", err);
        return oom ? YSCRIPT_ERR_NO_MEMORY : YSCRIPT_ERR_LOAD_FAILED;
    }

    wasm_exec_env_t exec_env = wasm_runtime_create_exec_env(probe_inst, stack_size);
    if (!exec_env) {
        wasm_runtime_deinstantiate(probe_inst);
        ywamr_alloc_scope_pop(&scope);
        return YSCRIPT_ERR_NO_MEMORY;
    }

    E_YSCRIPT_STATUS status = YSCRIPT_OK;
    uint32_t argv[2] = {0};

    // 1. Optional ABI version check.
    wasm_function_inst_t fn_abi = wasm_runtime_lookup_function(probe_inst, "yscript_abi_version");
    if (fn_abi) {
        wasm_runtime_set_fuel(exec_env, 10000ULL);
        if (!wasm_runtime_call_wasm(exec_env, fn_abi, 0, argv)) {
            status = wasm_runtime_is_fuel_exhausted(exec_env) ? YSCRIPT_ERR_FUEL_EXHAUSTED : YSCRIPT_ERR_LOAD_FAILED;
            wasm_runtime_clear_exception(probe_inst);
            goto cleanup;
        }
        if (argv[0] < YSCRIPT_API_VERSION_MIN || argv[0] > YSCRIPT_API_VERSION) {
            PRINT_ERROR("script_wasm: module ABI version %u unsupported (expected %u..%u).",
                        argv[0], YSCRIPT_API_VERSION_MIN, YSCRIPT_API_VERSION);
            status = YSCRIPT_ERR_API_VERSION_MISMATCH;
            goto cleanup;
        }
    }

    // 2. Optional reflected property schema extraction.
    wasm_function_inst_t fn_schema = wasm_runtime_lookup_function(probe_inst, "yscript_props_schema_ptr");
    wasm_function_inst_t fn_data = wasm_runtime_lookup_function(probe_inst, "yscript_props_data_ptr");
    if (fn_schema && fn_data) {
        wasm_runtime_set_fuel(exec_env, 10000ULL);
        if (!wasm_runtime_call_wasm(exec_env, fn_schema, 0, argv)) {
            status = wasm_runtime_is_fuel_exhausted(exec_env) ? YSCRIPT_ERR_FUEL_EXHAUSTED : YSCRIPT_ERR_LOAD_FAILED;
            wasm_runtime_clear_exception(probe_inst);
            goto cleanup;
        }
        u32 schema_ptr = argv[0];
        if (schema_ptr != 0) {
            const YWASM_SCHEMA_HEADER* hdr = guest_ptr_const(probe_inst, schema_ptr, sizeof(YWASM_SCHEMA_HEADER));
            if (!hdr || hdr->magic != YWASM_SCHEMA_MAGIC || hdr->version != YWASM_SCHEMA_VERSION ||
                hdr->field_count > YWASM_MAX_SCHEMA_FIELDS || hdr->struct_size == 0 || hdr->struct_size > YWASM_MAX_PROP_BYTES) {
                PRINT_ERROR("script_wasm: invalid property schema header.");
                status = YSCRIPT_ERR_LOAD_FAILED;
                goto cleanup;
            }
            const YWASM_PROP_FIELD* fields = 0;
            if (hdr->field_count > 0) {
                fields = guest_ptr_const(probe_inst, hdr->fields_ptr, hdr->field_count * (u32)sizeof(YWASM_PROP_FIELD));
                if (!fields) {
                    PRINT_ERROR("script_wasm: invalid property schema fields pointer.");
                    status = YSCRIPT_ERR_LOAD_FAILED;
                    goto cleanup;
                }
            }

            const ALLOCATOR* alloc = yscript_runtime_allocator(mod->backend->runtime);
            u32 max_strings = 1U + hdr->field_count * 4U;
            mod->owned_strings = allocator_allocate(alloc, (u64)max_strings * sizeof(char*), _Alignof(char*), MEMORY_TAG_GAME);
            if (!mod->owned_strings) {
                status = YSCRIPT_ERR_NO_MEMORY;
                goto cleanup;
            }
            mod->owned_string_count = max_strings;
            u32 str_idx = 0;

            if (hdr->field_count > 0) {
                mod->props = allocator_allocate(alloc, (u64)hdr->field_count * sizeof(YPROPERTY_DESC), _Alignof(YPROPERTY_DESC), MEMORY_TAG_GAME);
                if (!mod->props) {
                    status = YSCRIPT_ERR_NO_MEMORY;
                    goto cleanup;
                }
            }

            const char* struct_name = dup_guest_string(mod, probe_inst, hdr->name_ptr, &str_idx);
            mod->schema = (YSTRUCT_DESC){
                .name = struct_name ? struct_name : "WasmScriptProps",
                .size = hdr->struct_size,
                .alignment = hdr->alignment ? hdr->alignment : 1U,
                .property_count = hdr->field_count,
                .properties = mod->props,
                .default_value = 0,
            };

            for (u32 i = 0; i < hdr->field_count; ++i) {
                const YWASM_PROP_FIELD* f = &fields[i];
                if (!supported_schema_prop_type((E_YPROPERTY_TYPE)f->type, f->size) ||
                    (u64)f->offset + (u64)f->size > (u64)hdr->struct_size) {
                    PRINT_ERROR("script_wasm: unsupported or out-of-bounds property field %u.", i);
                    status = YSCRIPT_ERR_LOAD_FAILED;
                    goto cleanup;
                }
                char* name = dup_guest_string(mod, probe_inst, f->name_ptr, &str_idx);
                if (!name || !name[0]) {
                    PRINT_ERROR("script_wasm: missing property name at field %u.", i);
                    status = YSCRIPT_ERR_LOAD_FAILED;
                    goto cleanup;
                }
                mod->props[i] = (YPROPERTY_DESC){
                    .name = name,
                    .old_name = dup_guest_string(mod, probe_inst, f->old_name_ptr, &str_idx),
                    .label = dup_guest_string(mod, probe_inst, f->label_ptr, &str_idx),
                    .tooltip = dup_guest_string(mod, probe_inst, f->tooltip_ptr, &str_idx),
                    .type = (E_YPROPERTY_TYPE)f->type,
                    .flags = f->flags,
                    .offset = f->offset,
                    .size = f->size,
                    .min = f->min,
                    .max = f->max,
                    .step = f->step,
                };
            }

            // Capture default struct bytes (optional yscript_props_default_ptr, else initial yscript_props_data_ptr).
            u32 def_ptr = 0;
            wasm_function_inst_t fn_def = wasm_runtime_lookup_function(probe_inst, "yscript_props_default_ptr");
            if (fn_def) {
                wasm_runtime_set_fuel(exec_env, 10000ULL);
                if (wasm_runtime_call_wasm(exec_env, fn_def, 0, argv)) def_ptr = argv[0];
                else wasm_runtime_clear_exception(probe_inst);
            }
            if (def_ptr == 0) {
                wasm_runtime_set_fuel(exec_env, 10000ULL);
                if (!wasm_runtime_call_wasm(exec_env, fn_data, 0, argv)) {
                    status = YSCRIPT_ERR_LOAD_FAILED;
                    wasm_runtime_clear_exception(probe_inst);
                    goto cleanup;
                }
                def_ptr = argv[0];
            }
            const void* def_src = guest_ptr_const(probe_inst, def_ptr, hdr->struct_size);
            if (!def_src) {
                status = YSCRIPT_ERR_LOAD_FAILED;
                goto cleanup;
            }
            mod->default_bytes = allocator_allocate(alloc, hdr->struct_size, mod->schema.alignment, MEMORY_TAG_GAME);
            if (!mod->default_bytes) {
                status = YSCRIPT_ERR_NO_MEMORY;
                goto cleanup;
            }
            mod->default_size = hdr->struct_size;
            memcpy(mod->default_bytes, def_src, hdr->struct_size);
            mod->schema.default_value = mod->default_bytes;

            if (!ystruct_check(&mod->schema)) {
                PRINT_ERROR("script_wasm: reflected property schema failed ystruct_check.");
                status = YSCRIPT_ERR_LOAD_FAILED;
                goto cleanup;
            }
            mod->has_schema = true;
        }
    }

cleanup:
    if (status != YSCRIPT_OK) module_schema_free(mod);
    wasm_runtime_destroy_exec_env(exec_env);
    wasm_runtime_deinstantiate(probe_inst);
    ywamr_alloc_scope_pop(&scope);
    return status;
}

// ---- SCRIPT_BACKEND vtable ----

static E_YSCRIPT_STATUS wamr_load_module(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    SCRIPT_WASM_BACKEND* backend = backend_ctx;
    if (!backend || !desc || !out_module || !desc->bytes || desc->byte_size == 0) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    if (desc->byte_size > (u64)UINT32_MAX) return YSCRIPT_ERR_INVALID_ARG;

    u64 linear_cap = desc->memory_cap_bytes ? desc->memory_cap_bytes : backend->config.default_memory_cap_bytes;
    u64 max_pages = linear_cap / YSCRIPT_WASM_PAGE_SIZE;

    // Give the module YHEAP headroom for WAMR metadata & bytecode copy, while strictly capping
    // guest linear memory growth at `linear_cap` (in 64 KiB pages).
    u64 heap_cap = linear_cap + desc->byte_size + YWASM_HEAP_HEADROOM;
    u64 heap_init = 256ULL * 1024ULL;
    if (heap_init > heap_cap) heap_init = heap_cap;

    const ALLOCATOR* alloc = yscript_runtime_allocator(backend->runtime);
    SCRIPT_WASM_MODULE* mod = allocator_allocate(alloc, sizeof(SCRIPT_WASM_MODULE), _Alignof(SCRIPT_WASM_MODULE), MEMORY_TAG_GAME);
    if (!mod) return YSCRIPT_ERR_NO_MEMORY;
    mod->backend = backend;
    mod->linear_cap_bytes = linear_cap;
    mod->tick_fuel_budget = desc->tick_fuel_budget ? desc->tick_fuel_budget : backend->config.default_tick_fuel;

    YHEAP_CONFIG hcfg = {
        .name = desc->name ? desc->name : "wasm_mod",
        .initial_size = heap_init,
        .growth_size = 256ULL * 1024ULL,
        .max_size = heap_cap,
        .thread_safe = false,
    };
    if (!yheap_create(&hcfg, &mod->heap)) {
        allocator_free(alloc, mod, sizeof(SCRIPT_WASM_MODULE));
        return YSCRIPT_ERR_NO_MEMORY;
    }
    mod->heap_initialized = true;

    b8 oom = false;
    YWAMR_ALLOC_SCOPE scope;
    ywamr_alloc_scope_push(&scope, &mod->heap, &oom);

    // Copy WASM binary into the module's YHEAP so caller can safely free desc->bytes immediately.
    mod->wasm_bytes = yheap_allocate(&mod->heap, desc->byte_size, 16, MEMORY_TAG_GAME);
    if (!mod->wasm_bytes) {
        ywamr_alloc_scope_pop(&scope);
        yheap_destroy(&mod->heap);
        allocator_free(alloc, mod, sizeof(SCRIPT_WASM_MODULE));
        return YSCRIPT_ERR_NO_MEMORY;
    }
    memcpy(mod->wasm_bytes, desc->bytes, (size_t)desc->byte_size);
    mod->wasm_byte_size = desc->byte_size;

    char err[128] = {0};
    mod->wasm_module = wasm_runtime_load(mod->wasm_bytes, (uint32_t)mod->wasm_byte_size, err, sizeof(err));
    if (!mod->wasm_module) {
        ywamr_alloc_scope_pop(&scope);
        PRINT_ERROR("script_wasm: failed to load module '%s': %s", desc->name ? desc->name : "", err);
        yheap_free(&mod->heap, mod->wasm_bytes);
        yheap_destroy(&mod->heap);
        allocator_free(alloc, mod, sizeof(SCRIPT_WASM_MODULE));
        return oom ? YSCRIPT_ERR_NO_MEMORY : YSCRIPT_ERR_LOAD_FAILED;
    }

    // Enforce per-module linear memory cap strictly at load time.
    WASMModule* wm = (WASMModule*)mod->wasm_module;
    if (wm->memory_count > 0 && wm->memories) {
        for (uint32 i = 0; i < wm->memory_count; ++i) {
            if ((u64)wm->memories[i].init_page_count > max_pages) {
                PRINT_WARNING("script_wasm: module '%s' requires %u memory pages (%llu bytes), exceeding cap %llu bytes.",
                              desc->name ? desc->name : "",
                              wm->memories[i].init_page_count,
                              (unsigned long long)((u64)wm->memories[i].init_page_count * YSCRIPT_WASM_PAGE_SIZE),
                              (unsigned long long)linear_cap);
                wasm_runtime_unload(mod->wasm_module);
                yheap_free(&mod->heap, mod->wasm_bytes);
                ywamr_alloc_scope_pop(&scope);
                yheap_destroy(&mod->heap);
                allocator_free(alloc, mod, sizeof(SCRIPT_WASM_MODULE));
                return YSCRIPT_ERR_NO_MEMORY;
            }
            if ((u64)wm->memories[i].max_page_count > max_pages) {
                wm->memories[i].max_page_count = (uint32)max_pages;
            }
        }
    }
    ywamr_alloc_scope_pop(&scope);

    E_YSCRIPT_STATUS probe_st = probe_module_abi_and_schema(mod);
    if (probe_st != YSCRIPT_OK) {
        ywamr_alloc_scope_push(&scope, &mod->heap, 0);
        wasm_runtime_unload(mod->wasm_module);
        yheap_free(&mod->heap, mod->wasm_bytes);
        ywamr_alloc_scope_pop(&scope);
        yheap_destroy(&mod->heap);
        allocator_free(alloc, mod, sizeof(SCRIPT_WASM_MODULE));
        return probe_st;
    }

    *out_module = mod;
    return YSCRIPT_OK;
}

static void wamr_unload_module(void* backend_ctx, void* module) {
    SCRIPT_WASM_BACKEND* backend = backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    if (!mod) return;

    module_schema_free(mod);
    if (mod->heap_initialized) {
        YWAMR_ALLOC_SCOPE scope;
        ywamr_alloc_scope_push(&scope, &mod->heap, 0);
        if (mod->wasm_module) {
            wasm_runtime_unload(mod->wasm_module);
            mod->wasm_module = 0;
        }
        if (mod->wasm_bytes) {
            yheap_free(&mod->heap, mod->wasm_bytes);
            mod->wasm_bytes = 0;
        }
        ywamr_alloc_scope_pop(&scope);
        yheap_destroy(&mod->heap);
        mod->heap_initialized = false;
    }
    if (backend) {
        allocator_free(yscript_runtime_allocator(backend->runtime), mod, sizeof(SCRIPT_WASM_MODULE));
    }
}

static E_YSCRIPT_STATUS wamr_create_instance(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    SCRIPT_WASM_BACKEND* backend = backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    if (!backend || !mod || !out_instance) return YSCRIPT_ERR_INVALID_ARG;

    const ALLOCATOR* alloc = yscript_runtime_allocator(backend->runtime);
    SCRIPT_WASM_INSTANCE* inst = allocator_allocate(alloc, sizeof(SCRIPT_WASM_INSTANCE), _Alignof(SCRIPT_WASM_INSTANCE), MEMORY_TAG_GAME);
    if (!inst) return YSCRIPT_ERR_NO_MEMORY;
    inst->module = mod;
    inst->entity = entity;

    b8 oom = false;
    YWAMR_ALLOC_SCOPE scope;
    ywamr_alloc_scope_push(&scope, &mod->heap, &oom);

    char err[128] = {0};
    u32 stack_size = backend->config.stack_size_bytes;
    inst->module_inst = wasm_runtime_instantiate(mod->wasm_module, stack_size, 0, err, sizeof(err));
    if (!inst->module_inst) {
        ywamr_alloc_scope_pop(&scope);
        PRINT_ERROR("script_wasm: failed to instantiate module: %s", err);
        allocator_free(alloc, inst, sizeof(SCRIPT_WASM_INSTANCE));
        return oom ? YSCRIPT_ERR_NO_MEMORY : YSCRIPT_ERR_LOAD_FAILED;
    }

    inst->exec_env = wasm_runtime_create_exec_env(inst->module_inst, stack_size);
    if (!inst->exec_env) {
        wasm_runtime_deinstantiate(inst->module_inst);
        ywamr_alloc_scope_pop(&scope);
        allocator_free(alloc, inst, sizeof(SCRIPT_WASM_INSTANCE));
        return YSCRIPT_ERR_NO_MEMORY;
    }

    inst->fn_on_create = wasm_runtime_lookup_function(inst->module_inst, "on_create");
    inst->fn_on_fixed_update = wasm_runtime_lookup_function(inst->module_inst, "on_fixed_update");
    inst->fn_on_update = wasm_runtime_lookup_function(inst->module_inst, "on_update");
    inst->fn_on_event = wasm_runtime_lookup_function(inst->module_inst, "on_event");
    inst->fn_on_destroy = wasm_runtime_lookup_function(inst->module_inst, "on_destroy");
    inst->fn_props_data_ptr = wasm_runtime_lookup_function(inst->module_inst, "yscript_props_data_ptr");
    inst->fn_snapshot_ptr = wasm_runtime_lookup_function(inst->module_inst, "yscript_snapshot_ptr");
    inst->fn_snapshot_size = wasm_runtime_lookup_function(inst->module_inst, "yscript_snapshot_size");

    if (inst->fn_props_data_ptr) {
        uint32_t argv[1] = {0};
        wasm_runtime_set_fuel(inst->exec_env, 10000ULL);
        if (wasm_runtime_call_wasm(inst->exec_env, inst->fn_props_data_ptr, 0, argv)) {
            inst->props_data_ptr = argv[0];
            inst->has_props_ptr = (inst->props_data_ptr != 0);
        } else {
            wasm_runtime_clear_exception(inst->module_inst);
        }
    }

    ywamr_alloc_scope_pop(&scope);
    ++mod->instance_count;
    *out_instance = inst;
    return YSCRIPT_OK;
}

static void wamr_destroy_instance(void* backend_ctx, void* module, void* instance) {
    SCRIPT_WASM_BACKEND* backend = backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!inst) return;

    if (mod && mod->heap_initialized) {
        YWAMR_ALLOC_SCOPE scope;
        ywamr_alloc_scope_push(&scope, &mod->heap, 0);
        if (inst->exec_env) {
            wasm_runtime_destroy_exec_env(inst->exec_env);
            inst->exec_env = 0;
        }
        if (inst->module_inst) {
            wasm_runtime_deinstantiate(inst->module_inst);
            inst->module_inst = 0;
        }
        ywamr_alloc_scope_pop(&scope);
        if (mod->instance_count > 0) --mod->instance_count;
    }
    if (backend) {
        allocator_free(yscript_runtime_allocator(backend->runtime), inst, sizeof(SCRIPT_WASM_INSTANCE));
    }
}

static void pack_u64_argv(uint32_t* dst, u64 val) {
    dst[0] = (uint32_t)(val & 0xFFFFFFFFULL);
    dst[1] = (uint32_t)(val >> 32);
}

static void pack_f32_argv(uint32_t* dst, f32 val) {
    memcpy(dst, &val, sizeof(f32));
}

static E_YSCRIPT_STATUS wamr_call_lifecycle(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    (void)backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !args) return YSCRIPT_ERR_INVALID_ARG;

    wasm_function_inst_t fn = 0;
    uint32_t argv[12] = {0};
    uint32_t argc = 0;

    u64 world_packed = yscript_world_handle_pack(args->world);
    u64 entity_packed = yscript_entity_handle_pack(entity_handle_is_valid(args->entity) ? args->entity : inst->entity);

    switch (hook) {
        case YSCRIPT_LIFECYCLE_ON_CREATE:
            fn = inst->fn_on_create;
            pack_u64_argv(&argv[0], world_packed);
            pack_u64_argv(&argv[2], entity_packed);
            argc = 4;
            break;
        case YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE:
            fn = inst->fn_on_fixed_update;
            pack_u64_argv(&argv[0], world_packed);
            pack_u64_argv(&argv[2], entity_packed);
            pack_f32_argv(&argv[4], args->delta_time);
            argc = 5;
            break;
        case YSCRIPT_LIFECYCLE_ON_UPDATE:
            fn = inst->fn_on_update;
            pack_u64_argv(&argv[0], world_packed);
            pack_u64_argv(&argv[2], entity_packed);
            pack_f32_argv(&argv[4], args->delta_time);
            argc = 5;
            break;
        case YSCRIPT_LIFECYCLE_ON_EVENT:
            fn = inst->fn_on_event;
            if (!args->event) return YSCRIPT_ERR_INVALID_ARG;
            pack_u64_argv(&argv[0], world_packed);
            pack_u64_argv(&argv[2], entity_packed);
            pack_u64_argv(&argv[4], (u64)args->event->name);
            pack_u64_argv(&argv[6], yscript_entity_handle_pack(args->event->sender));
            pack_u64_argv(&argv[8], args->event->payload.u64_val[0]);
            pack_u64_argv(&argv[10], args->event->payload.u64_val[1]);
            argc = 12;
            break;
        case YSCRIPT_LIFECYCLE_ON_DESTROY:
            fn = inst->fn_on_destroy;
            pack_u64_argv(&argv[0], world_packed);
            pack_u64_argv(&argv[2], entity_packed);
            argc = 4;
            break;
        default:
            return YSCRIPT_ERR_INVALID_ARG;
    }

    if (!fn) return YSCRIPT_OK;

    u64 fuel = args->fuel_budget ? args->fuel_budget : mod->tick_fuel_budget;
    b8 oom = false;
    YWAMR_ALLOC_SCOPE scope;
    ywamr_alloc_scope_push(&scope, &mod->heap, &oom);

    inst->active_world_packed = world_packed;
    wasm_runtime_set_user_data(inst->exec_env, inst);
    wasm_runtime_set_fuel(inst->exec_env, fuel);

    bool ok = wasm_runtime_call_wasm(inst->exec_env, fn, argc, argv);

    u64 rem = wasm_runtime_get_fuel(inst->exec_env);
    inst->last_fuel_used = (fuel != UINT64_MAX && fuel >= rem) ? (fuel - rem) : 0;
    bool fuel_hit = wasm_runtime_is_fuel_exhausted(inst->exec_env);
    inst->active_world_packed = 0;

    ywamr_alloc_scope_pop(&scope);

    if (!ok) {
        const char* exc = wasm_runtime_get_exception(inst->module_inst);
        if (fuel_hit) {
            PRINT_WARNING("script_wasm: instruction fuel exhausted (%llu).", (unsigned long long)fuel);
            wasm_runtime_clear_exception(inst->module_inst);
            return YSCRIPT_ERR_FUEL_EXHAUSTED;
        }
        if (oom || (exc && (strstr(exc, "out of memory") || strstr(exc, "allocate")))) {
            PRINT_WARNING("script_wasm: out of memory trap: %s", exc ? exc : "(oom)");
            wasm_runtime_clear_exception(inst->module_inst);
            return YSCRIPT_ERR_NO_MEMORY;
        }
        PRINT_WARNING("script_wasm: runtime trap: %s", exc ? exc : "(unknown)");
        wasm_runtime_clear_exception(inst->module_inst);
        return YSCRIPT_ERR_RUNTIME_TRAP;
    }
    return YSCRIPT_OK;
}

static const YSTRUCT_DESC* wamr_reflect_properties(void* backend_ctx, void* module) {
    (void)backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    return (mod && mod->has_schema) ? &mod->schema : 0;
}

static E_YSCRIPT_STATUS wamr_property_buffer_get(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !out_buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (!inst->has_props_ptr || buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;
    const void* src = guest_ptr_const(inst->module_inst, inst->props_data_ptr, buf_size);
    if (!src) return YSCRIPT_ERR_RUNTIME_TRAP;
    memcpy(out_buf, src, buf_size);
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS wamr_property_buffer_set(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    (void)backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (!inst->has_props_ptr || buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;
    void* dst = guest_ptr_mut(inst->module_inst, inst->props_data_ptr, buf_size);
    if (!dst) return YSCRIPT_ERR_RUNTIME_TRAP;
    memcpy(dst, buf, buf_size);
    return YSCRIPT_OK;
}

static b8 instance_snapshot_slice(SCRIPT_WASM_INSTANCE* inst, u32* out_mode, u32* out_ptr, u32* out_size) {
    if (inst->fn_snapshot_ptr && inst->fn_snapshot_size) {
        uint32_t argv[1] = {0};
        wasm_runtime_set_fuel(inst->exec_env, 10000ULL);
        if (!wasm_runtime_call_wasm(inst->exec_env, inst->fn_snapshot_ptr, 0, argv)) {
            wasm_runtime_clear_exception(inst->module_inst);
            return false;
        }
        u32 ptr = argv[0];
        wasm_runtime_set_fuel(inst->exec_env, 10000ULL);
        if (!wasm_runtime_call_wasm(inst->exec_env, inst->fn_snapshot_size, 0, argv)) {
            wasm_runtime_clear_exception(inst->module_inst);
            return false;
        }
        u32 sz = argv[0];
        if (!wasm_runtime_validate_app_addr(inst->module_inst, ptr, sz)) return false;
        *out_mode = 1U;
        *out_ptr = ptr;
        *out_size = sz;
        return true;
    }
    u64 mem_bytes = guest_linear_memory_bytes(inst->module_inst);
    if (mem_bytes > UINT32_MAX) return false;
    *out_mode = 0U;
    *out_ptr = 0U;
    *out_size = (u32)mem_bytes;
    return true;
}

static E_YSCRIPT_STATUS wamr_snapshot_save(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)backend_ctx;
    (void)module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!inst || !out_size) return YSCRIPT_ERR_INVALID_ARG;

    u32 mode = 0;
    u32 ptr = 0;
    u32 data_size = 0;
    if (!instance_snapshot_slice(inst, &mode, &ptr, &data_size)) return YSCRIPT_ERR_RUNTIME_TRAP;

    u64 total = sizeof(YWASM_SNAPSHOT_HEADER) + (u64)data_size;
    *out_size = total;
    if (!out_buf || cap < total) return YSCRIPT_ERR_NO_MEMORY;

    YWASM_SNAPSHOT_HEADER hdr = {
        .magic = YWASM_SNAPSHOT_MAGIC,
        .version = YWASM_SNAPSHOT_VERSION,
        .mode = mode,
        .data_size = data_size,
    };
    u8* dst = out_buf;
    memcpy(dst, &hdr, sizeof(hdr));
    if (data_size > 0) {
        if (!wasm_runtime_validate_app_addr(inst->module_inst, ptr, data_size)) return YSCRIPT_ERR_RUNTIME_TRAP;
        const void* src = wasm_runtime_addr_app_to_native(inst->module_inst, ptr);
        if (!src) return YSCRIPT_ERR_RUNTIME_TRAP;
        memcpy(dst + sizeof(hdr), src, data_size);
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS wamr_snapshot_restore(void* backend_ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)backend_ctx;
    SCRIPT_WASM_MODULE* mod = module;
    SCRIPT_WASM_INSTANCE* inst = instance;
    if (!mod || !inst || !buf || size < sizeof(YWASM_SNAPSHOT_HEADER)) return YSCRIPT_ERR_INVALID_ARG;

    YWASM_SNAPSHOT_HEADER hdr = {0};
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != YWASM_SNAPSHOT_MAGIC || hdr.version != YWASM_SNAPSHOT_VERSION) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    if (sizeof(hdr) + (u64)hdr.data_size != size) return YSCRIPT_ERR_INVALID_ARG;

    u32 cur_mode = 0;
    u32 ptr = 0;
    u32 cur_size = 0;
    if (!instance_snapshot_slice(inst, &cur_mode, &ptr, &cur_size)) return YSCRIPT_ERR_RUNTIME_TRAP;
    if (cur_mode != hdr.mode) return YSCRIPT_ERR_INVALID_ARG;

    if (hdr.mode == 0U && hdr.data_size > cur_size) {
        if ((u64)hdr.data_size > mod->linear_cap_bytes) return YSCRIPT_ERR_NO_MEMORY;
        u64 need_pages = ((u64)(hdr.data_size - cur_size) + YSCRIPT_WASM_PAGE_SIZE - 1ULL) / YSCRIPT_WASM_PAGE_SIZE;
        b8 oom = false;
        YWAMR_ALLOC_SCOPE scope;
        ywamr_alloc_scope_push(&scope, &mod->heap, &oom);
        bool grown = wasm_runtime_enlarge_memory(inst->module_inst, need_pages);
        ywamr_alloc_scope_pop(&scope);
        if (!grown) return YSCRIPT_ERR_NO_MEMORY;
    } else if (hdr.mode == 1U && hdr.data_size != cur_size) {
        return YSCRIPT_ERR_INVALID_ARG;
    }

    if (hdr.data_size > 0) {
        if (!wasm_runtime_validate_app_addr(inst->module_inst, ptr, hdr.data_size)) return YSCRIPT_ERR_RUNTIME_TRAP;
        void* dst = wasm_runtime_addr_app_to_native(inst->module_inst, ptr);
        if (!dst) return YSCRIPT_ERR_RUNTIME_TRAP;
        memcpy(dst, (const u8*)buf + sizeof(hdr), hdr.data_size);
    }
    return YSCRIPT_OK;
}

static void wamr_shutdown(void* backend_ctx) {
    SCRIPT_WASM_BACKEND* backend = backend_ctx;
    if (!backend) return;

    wamr_lock();
    if (g_wamr_refcount > 0) {
        --g_wamr_refcount;
        if (g_wamr_refcount == 0) {
            wasm_runtime_unregister_natives("yhost", g_yhost_natives);
            wasm_runtime_destroy();
        }
    }
    wamr_unlock();

    allocator_free(yscript_runtime_allocator(backend->runtime), backend, sizeof(SCRIPT_WASM_BACKEND));
}

// ---- Public factory & introspection ----

E_YSCRIPT_STATUS script_wasm_wamr_create_backend(
    YSCRIPT_RUNTIME* runtime,
    const SCRIPT_WASM_CONFIG* config,
    SCRIPT_BACKEND* out_vtable) {
    if (!runtime || !out_vtable) return YSCRIPT_ERR_INVALID_ARG;

    wamr_lock();
    if (g_wamr_refcount == 0) {
        RuntimeInitArgs init_args;
        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_Allocator;
        init_args.mem_alloc_option.allocator.malloc_func = (void*)ywamr_malloc;
        init_args.mem_alloc_option.allocator.realloc_func = (void*)ywamr_realloc;
        init_args.mem_alloc_option.allocator.free_func = (void*)ywamr_free;
        if (!wasm_runtime_full_init(&init_args)) {
            wamr_unlock();
            PRINT_ERROR("script_wasm: wasm_runtime_full_init failed.");
            return YSCRIPT_ERR_LOAD_FAILED;
        }
        if (!wasm_runtime_register_natives_raw("yhost", g_yhost_natives, (uint32_t)(sizeof(g_yhost_natives) / sizeof(g_yhost_natives[0])))) {
            wasm_runtime_destroy();
            wamr_unlock();
            PRINT_ERROR("script_wasm: failed to register yhost natives.");
            return YSCRIPT_ERR_LOAD_FAILED;
        }
    }
    ++g_wamr_refcount;
    wamr_unlock();

    const ALLOCATOR* alloc = yscript_runtime_allocator(runtime);
    SCRIPT_WASM_BACKEND* backend = allocator_allocate(alloc, sizeof(SCRIPT_WASM_BACKEND), _Alignof(SCRIPT_WASM_BACKEND), MEMORY_TAG_GAME);
    if (!backend) {
        wamr_lock();
        if (g_wamr_refcount > 0 && --g_wamr_refcount == 0) {
            wasm_runtime_unregister_natives("yhost", g_yhost_natives);
            wasm_runtime_destroy();
        }
        wamr_unlock();
        return YSCRIPT_ERR_NO_MEMORY;
    }

    backend->runtime = runtime;
    backend->config = (SCRIPT_WASM_CONFIG){
        .default_memory_cap_bytes = (config && config->default_memory_cap_bytes) ? config->default_memory_cap_bytes : YSCRIPT_WASM_DEFAULT_MEMORY_CAP,
        .default_tick_fuel = (config && config->default_tick_fuel) ? config->default_tick_fuel : YSCRIPT_WASM_DEFAULT_TICK_FUEL,
        .stack_size_bytes = (config && config->stack_size_bytes) ? config->stack_size_bytes : YSCRIPT_WASM_DEFAULT_STACK_SIZE,
    };

    *out_vtable = (SCRIPT_BACKEND){
        .api_version = YSCRIPT_API_VERSION,
        .name = YSCRIPT_BACKEND_WASM_NAME,
        .user_data = backend,
        .load_module = wamr_load_module,
        .unload_module = wamr_unload_module,
        .reload_module = 0,  // Use YSCRIPT_RUNTIME's snapshot + ystruct_convert swap reload.
        .create_instance = wamr_create_instance,
        .destroy_instance = wamr_destroy_instance,
        .call_lifecycle = wamr_call_lifecycle,
        .reflect_properties = wamr_reflect_properties,
        .property_buffer_get = wamr_property_buffer_get,
        .property_buffer_set = wamr_property_buffer_set,
        .snapshot_save = wamr_snapshot_save,
        .snapshot_restore = wamr_snapshot_restore,
        .shutdown = wamr_shutdown,
    };
    return YSCRIPT_OK;
}

b8 script_wasm_wamr_module_memory_stats(void* module_impl, SCRIPT_WASM_MEMORY_STATS* out_stats) {
    SCRIPT_WASM_MODULE* mod = module_impl;
    if (!mod || !out_stats || !mod->heap_initialized) return false;
    YHEAP_STATS hs = {0};
    yheap_stats(&mod->heap, &hs);
    u64 linear_bytes = 0;
    WASMModule* wm = (WASMModule*)mod->wasm_module;
    if (wm && wm->memory_count > 0 && wm->memories) {
        linear_bytes = (u64)wm->memories[0].init_page_count * YSCRIPT_WASM_PAGE_SIZE;
    }
    *out_stats = (SCRIPT_WASM_MEMORY_STATS){
        .heap_used = hs.used,
        .heap_peak = hs.used_peak,
        .heap_cap = mod->heap.config.max_size,
        .linear_memory_bytes = linear_bytes,
        .linear_memory_cap_bytes = mod->linear_cap_bytes,
        .instance_count = mod->instance_count,
    };
    return true;
}

u64 script_wasm_wamr_instance_last_fuel_used(void* instance_impl) {
    SCRIPT_WASM_INSTANCE* inst = instance_impl;
    return inst ? inst->last_fuel_used : 0;
}
