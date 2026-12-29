#pragma once
/* Guest C SDK header for YwmaaEngine WebAssembly scripts (wasm32-freestanding).
 *
 * Declares all "yhost" engine imports, 64-bit generational handle helpers, and
 * binary reflected-property schema descriptors consumed by script_wasm.
 */

#include <stddef.h>
#include <stdint.h>

typedef uint8_t  yw_u8;
typedef int32_t  yw_i32;
typedef uint32_t yw_u32;
typedef int64_t  yw_i64;
typedef uint64_t yw_u64;
typedef float    yw_f32;
typedef double   yw_f64;

typedef yw_u64 yw_world;
typedef yw_u64 yw_entity;
typedef yw_u64 yw_name;

#define YW_API_VERSION 1U
#define YW_SCHEMA_MAGIC   0x5957534DU
#define YW_SCHEMA_VERSION 1U

#define YW_EXPORT __attribute__((visibility("default")))
#define YW_IMPORT(name) __attribute__((import_module("yhost"), import_name(name)))

/* E_YPROPERTY_TYPE values matching engine/src/core/yreflect.h */
enum {
    YW_PROP_BOOL          = 1,
    YW_PROP_I32           = 2,
    YW_PROP_U32           = 3,
    YW_PROP_I64           = 4,
    YW_PROP_U64           = 5,
    YW_PROP_F32           = 6,
    YW_PROP_F64           = 7,
    YW_PROP_VEC2          = 8,
    YW_PROP_VEC3          = 9,
    YW_PROP_VEC4          = 10,
    YW_PROP_QUAT          = 11,
    YW_PROP_COLOR         = 12,
    YW_PROP_STRING        = 13,
    YW_PROP_YNAME         = 14,
    YW_PROP_ASSET_ID      = 15,
    YW_PROP_ENTITY_HANDLE = 16,
};

/* YPROPERTY_FLAGS values matching engine/src/core/yreflect.h */
enum {
    YW_FLAG_SERIALIZE = 0x1,
    YW_FLAG_INSPECT   = 0x2,
    YW_FLAG_NETWORK   = 0x4,
    YW_FLAG_READONLY  = 0x8,
    YW_FLAG_ALL       = 0x7,
};

/* E_YSCRIPT_LOG_LEVEL values matching engine/src/scripting/yhost_api.h */
enum {
    YW_LOG_DEBUG = 0,
    YW_LOG_INFO  = 1,
    YW_LOG_WARN  = 2,
    YW_LOG_ERROR = 3,
};

typedef struct YW_VEC3 {
    yw_f32 x, y, z;
} YW_VEC3;

typedef struct YW_QUAT {
    yw_f32 x, y, z, w;
} YW_QUAT;

typedef struct YW_RAY_HIT {
    yw_entity entity;
    yw_f32 pos[3];
    yw_f32 normal[3];
    yw_f32 distance;
    yw_f32 reserved;
} YW_RAY_HIT;

/* Binary reflected property schema structs (mirrors YWASM_SCHEMA_HEADER / YWASM_PROP_FIELD). */
typedef struct YW_PROP_FIELD {
    yw_u32 name_ptr;
    yw_u32 old_name_ptr;
    yw_u32 label_ptr;
    yw_u32 tooltip_ptr;
    yw_u32 type;
    yw_u32 flags;
    yw_u32 offset;
    yw_u32 size;
    yw_f64 min;
    yw_f64 max;
    yw_f64 step;
} YW_PROP_FIELD;

typedef struct YW_SCHEMA_HEADER {
    yw_u32 magic;
    yw_u32 version;
    yw_u32 name_ptr;
    yw_u32 struct_size;
    yw_u32 alignment;
    yw_u32 field_count;
    yw_u32 fields_ptr;
    yw_u32 reserved;
} YW_SCHEMA_HEADER;

static inline yw_u32 yw_strlen(const char* s) {
    yw_u32 n = 0;
    if (!s) return 0;
    while (s[n]) ++n;
    return n;
}

/* ---- "yhost" imports ---- */

YW_IMPORT("yname_hash") yw_name yhost_yname_hash(const char* str, yw_u32 len);
YW_IMPORT("last_error") yw_u32 yhost_last_error(yw_world world);

YW_IMPORT("entity_is_alive") yw_i32 yhost_entity_is_alive(yw_world world, yw_entity entity);
YW_IMPORT("entity_spawn") yw_entity yhost_entity_spawn(yw_world world, yw_name name);
YW_IMPORT("entity_despawn") yw_i32 yhost_entity_despawn(yw_world world, yw_entity entity);
YW_IMPORT("entity_name_get") yw_name yhost_entity_name_get(yw_world world, yw_entity entity);
YW_IMPORT("entity_name_set") yw_i32 yhost_entity_name_set(yw_world world, yw_entity entity, yw_name name);
YW_IMPORT("entity_find_by_name") yw_entity yhost_entity_find_by_name(yw_world world, yw_name name);
YW_IMPORT("entity_parent_set") yw_i32 yhost_entity_parent_set(yw_world world, yw_entity entity, yw_entity parent);

YW_IMPORT("position_get") yw_i32 yhost_position_get(yw_world world, yw_entity entity, yw_f32* out_xyz);
YW_IMPORT("position_set") yw_i32 yhost_position_set(yw_world world, yw_entity entity, yw_f32 x, yw_f32 y, yw_f32 z);
YW_IMPORT("translate") yw_i32 yhost_translate(yw_world world, yw_entity entity, yw_f32 dx, yw_f32 dy, yw_f32 dz);
YW_IMPORT("rotation_get") yw_i32 yhost_rotation_get(yw_world world, yw_entity entity, yw_f32* out_xyzw);
YW_IMPORT("rotation_set") yw_i32 yhost_rotation_set(yw_world world, yw_entity entity, yw_f32 x, yw_f32 y, yw_f32 z, yw_f32 w);
YW_IMPORT("rotate_axis_angle") yw_i32 yhost_rotate_axis_angle(yw_world world, yw_entity entity, yw_f32 ax, yw_f32 ay, yw_f32 az, yw_f32 angle_rad);
YW_IMPORT("scale_get") yw_i32 yhost_scale_get(yw_world world, yw_entity entity, yw_f32* out_xyz);
YW_IMPORT("scale_set") yw_i32 yhost_scale_set(yw_world world, yw_entity entity, yw_f32 x, yw_f32 y, yw_f32 z);

YW_IMPORT("component_has") yw_i32 yhost_component_has(yw_world world, yw_entity entity, yw_name comp_name);
YW_IMPORT("property_get_bytes") yw_i32 yhost_property_get_bytes(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, void* out_buf, yw_u32 size);
YW_IMPORT("property_set_bytes") yw_i32 yhost_property_set_bytes(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, const void* buf, yw_u32 size);
YW_IMPORT("property_get_f32") yw_i32 yhost_property_get_f32(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_f32* out_val);
YW_IMPORT("property_set_f32") yw_i32 yhost_property_set_f32(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_f32 val);
YW_IMPORT("property_get_i32") yw_i32 yhost_property_get_i32(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_i32* out_val);
YW_IMPORT("property_set_i32") yw_i32 yhost_property_set_i32(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_i32 val);
YW_IMPORT("property_get_bool") yw_i32 yhost_property_get_bool(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_u8* out_val);
YW_IMPORT("property_set_bool") yw_i32 yhost_property_set_bool(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_u32 val);
YW_IMPORT("property_get_vec3") yw_i32 yhost_property_get_vec3(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_f32* out_xyz);
YW_IMPORT("property_set_vec3") yw_i32 yhost_property_set_vec3(yw_world world, yw_entity entity, yw_name comp_name, yw_name prop_name, yw_f32 x, yw_f32 y, yw_f32 z);

YW_IMPORT("input_action_down") yw_i32 yhost_input_action_down(yw_world world, const char* name, yw_u32 len);
YW_IMPORT("input_action_just_pressed") yw_i32 yhost_input_action_just_pressed(yw_world world, const char* name, yw_u32 len);
YW_IMPORT("input_action_just_released") yw_i32 yhost_input_action_just_released(yw_world world, const char* name, yw_u32 len);
YW_IMPORT("input_action_value") yw_f32 yhost_input_action_value(yw_world world, const char* name, yw_u32 len);
YW_IMPORT("input_action_vector2") yw_i32 yhost_input_action_vector2(yw_world world, const char* name, yw_u32 len, yw_f32* out_xy);

YW_IMPORT("physics_raycast") yw_i32 yhost_physics_raycast(yw_world world, yw_f32 ox, yw_f32 oy, yw_f32 oz, yw_f32 dx, yw_f32 dy, yw_f32 dz, yw_f32 max_dist, YW_RAY_HIT* out_hit);
YW_IMPORT("physics_force_add") yw_i32 yhost_physics_force_add(yw_world world, yw_entity entity, yw_f32 fx, yw_f32 fy, yw_f32 fz);
YW_IMPORT("physics_impulse_add") yw_i32 yhost_physics_impulse_add(yw_world world, yw_entity entity, yw_f32 ix, yw_f32 iy, yw_f32 iz);
YW_IMPORT("physics_torque_add") yw_i32 yhost_physics_torque_add(yw_world world, yw_entity entity, yw_f32 tx, yw_f32 ty, yw_f32 tz);
YW_IMPORT("physics_velocity_set") yw_i32 yhost_physics_velocity_set(yw_world world, yw_entity entity, yw_f32 lx, yw_f32 ly, yw_f32 lz, yw_f32 ax, yw_f32 ay, yw_f32 az);

YW_IMPORT("audio_play") yw_i32 yhost_audio_play(yw_world world, yw_entity entity);
YW_IMPORT("audio_stop") yw_i32 yhost_audio_stop(yw_world world, yw_entity entity);
YW_IMPORT("audio_pause") yw_i32 yhost_audio_pause(yw_world world, yw_entity entity, yw_u32 paused);
YW_IMPORT("audio_is_playing") yw_i32 yhost_audio_is_playing(yw_world world, yw_entity entity);

YW_IMPORT("event_emit") yw_i32 yhost_event_emit(yw_world world, yw_name name, yw_entity sender, yw_u64 p0, yw_u64 p1);
YW_IMPORT("log") yw_i32 yhost_log(yw_world world, yw_u32 level, const char* msg, yw_u32 len);

static inline yw_name yw_name_of(const char* s) {
    return yhost_yname_hash(s, yw_strlen(s));
}
static inline yw_i32 yw_log_info(yw_world w, const char* msg) {
    return yhost_log(w, YW_LOG_INFO, msg, yw_strlen(msg));
}
static inline yw_i32 yw_log_warn(yw_world w, const char* msg) {
    return yhost_log(w, YW_LOG_WARN, msg, yw_strlen(msg));
}
static inline yw_i32 yw_log_error(yw_world w, const char* msg) {
    return yhost_log(w, YW_LOG_ERROR, msg, yw_strlen(msg));
}
