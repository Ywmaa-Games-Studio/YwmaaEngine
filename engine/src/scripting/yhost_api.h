#pragma once
// Pure-C, handle-based engine host API for scripts and mods.
//
// Every yhost_* call takes generational handles (YSCRIPT_WORLD_HANDLE, ENTITY_HANDLE) and never
// exposes raw YWORLD, SCENE_TREE, or component pointers across the scripting/sandbox boundary.
// Calls validate handles and check the active module's YSCRIPT_CAPABILITIES bitmask first,
// logging a warning and recording yhost_last_error() on failure or denial.
//
// Transform helpers automatically mark tree->dirty when a SCENE_TREE is bound, making yhost_*
// ergonomic from native C/Zig scripts as well as WASM and YScript.

#include "core/yname.h"
#include "defines.h"
#include "input/input_action.h"
#include "math/math_types.h"
#include "scene/scene_tree.h"
#include "scene/yworld.h"
#include "scripting/yscript_backend.h"

struct SCENE_AUDIO;
struct SCENE_PHYSICS;

typedef enum E_YSCRIPT_LOG_LEVEL {
    YSCRIPT_LOG_DEBUG = 0,
    YSCRIPT_LOG_INFO = 1,
    YSCRIPT_LOG_WARN = 2,
    YSCRIPT_LOG_ERROR = 3,
} E_YSCRIPT_LOG_LEVEL;

typedef struct YHOST_RAY_HIT {
    ENTITY_HANDLE entity;
    Vector3 position;
    Vector3 normal;
    f32 distance;
} YHOST_RAY_HIT;

// Optional injectable physics/audio operations (used by standalone tests and headless mocks).
// In full engine builds, leaving these NULL delegates automatically to scene_physics_* / scene_audio_*.
typedef struct YHOST_PHYSICS_OPS {
    b8 (*raycast)(void* ctx, Vector3 origin, Vector3 direction, f32 max_distance, YHOST_RAY_HIT* out_hit);
    b8 (*force_add)(void* ctx, ENTITY_HANDLE entity, Vector3 force);
    b8 (*impulse_add)(void* ctx, ENTITY_HANDLE entity, Vector3 impulse);
    b8 (*torque_add)(void* ctx, ENTITY_HANDLE entity, Vector3 torque);
    b8 (*velocity_set)(void* ctx, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular);
} YHOST_PHYSICS_OPS;

typedef struct YHOST_AUDIO_OPS {
    b8 (*play)(void* ctx, ENTITY_HANDLE entity);
    b8 (*stop)(void* ctx, ENTITY_HANDLE entity);
    void (*pause)(void* ctx, ENTITY_HANDLE entity, b8 is_paused);
    b8 (*is_playing)(void* ctx, ENTITY_HANDLE entity);
} YHOST_AUDIO_OPS;

typedef struct YHOST_FS_OPS {
    b8 (*user_read)(void* ctx, const char* rel_path, void* out_buf, u64 buf_cap, u64* out_size);
    b8 (*user_write)(void* ctx, const char* rel_path, const void* data, u64 size);
} YHOST_FS_OPS;

typedef struct YHOST_NET_OPS {
    b8 (*http_get)(void* ctx, const char* url, void* out_buf, u64 buf_cap, u64* out_size);
} YHOST_NET_OPS;

typedef struct YHOST_WORLD_BINDING {
    YWORLD* world;                         // Required (or inferred from tree->world).
    SCENE_TREE* tree;                      // Optional: enables hierarchy, naming, and auto-dirty transforms.
    struct SCENE_PHYSICS* physics;         // Optional: used when physics_ops is NULL in engine builds.
    struct SCENE_AUDIO* audio;             // Optional: used when audio_ops is NULL in engine builds.
    const INPUT_ACTION_MAP* input_map;     // Optional: action map for name lookups.
    const INPUT_ACTION_SNAPSHOT* input_snapshot;
    const YHOST_PHYSICS_OPS* physics_ops;  // Optional override.
    void* physics_ops_ctx;
    const YHOST_AUDIO_OPS* audio_ops;      // Optional override.
    void* audio_ops_ctx;
    const YHOST_FS_OPS* fs_ops;            // Optional override for user:// reads/writes.
    void* fs_ops_ctx;
    const YHOST_NET_OPS* net_ops;          // Optional override for http GET requests.
    void* net_ops_ctx;
} YHOST_WORLD_BINDING;

// ---- Host world registration & capability stack (for engine / runtime) ----

YAPI YSCRIPT_WORLD_HANDLE yhost_world_register(YSCRIPT_RUNTIME* runtime, const YHOST_WORLD_BINDING* binding);
YAPI E_YSCRIPT_STATUS yhost_world_unregister(YSCRIPT_WORLD_HANDLE world);
YAPI b8 yhost_world_is_valid(YSCRIPT_WORLD_HANDLE world);
YAPI E_YSCRIPT_STATUS yhost_world_input_set(YSCRIPT_WORLD_HANDLE world, const INPUT_ACTION_MAP* map, const INPUT_ACTION_SNAPSHOT* snapshot);
/** @brief Unregisters all worlds owned by `runtime` (called by yscript_runtime_destroy). */
void yhost_worlds_unregister_runtime(YSCRIPT_RUNTIME* runtime);

/** @brief Pushes/pops the active capability mask for calls made inside a script invocation. */
YAPI E_YSCRIPT_STATUS yhost_capability_push(YSCRIPT_WORLD_HANDLE world, u64 capabilities);
YAPI E_YSCRIPT_STATUS yhost_capability_pop(YSCRIPT_WORLD_HANDLE world);
YAPI u64 yhost_capabilities_get(YSCRIPT_WORLD_HANDLE world);
YAPI E_YSCRIPT_STATUS yhost_last_error(YSCRIPT_WORLD_HANDLE world);

// ---- Entity lifecycle & tree ----

YAPI b8 yhost_entity_is_alive(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);
YAPI ENTITY_HANDLE yhost_entity_spawn(YSCRIPT_WORLD_HANDLE world, yname name);
YAPI b8 yhost_entity_despawn(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);
YAPI yname yhost_entity_name_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);
YAPI b8 yhost_entity_name_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname name);
YAPI ENTITY_HANDLE yhost_entity_find_by_name(YSCRIPT_WORLD_HANDLE world, yname name);
YAPI b8 yhost_entity_parent_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, ENTITY_HANDLE parent);

// ---- Transform helpers (auto-mark tree->dirty when SCENE_TREE is bound) ----

YAPI b8 yhost_transform_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, TRANSFORM_COMP* out_transform);
YAPI b8 yhost_transform_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, const TRANSFORM_COMP* transform);
YAPI b8 yhost_position_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3* out_position);
YAPI b8 yhost_position_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 position);
YAPI b8 yhost_translate(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 delta);
YAPI b8 yhost_rotation_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Quaternion* out_rotation);
YAPI b8 yhost_rotation_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Quaternion rotation);
YAPI b8 yhost_rotate_axis_angle(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 axis, f32 angle_radians);
YAPI b8 yhost_scale_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3* out_scale);
YAPI b8 yhost_scale_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 scale);

// ---- Reflected components & properties ----

YAPI b8 yhost_component_has(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name);
YAPI b8 yhost_property_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, void* out_value, u32 value_size);
YAPI b8 yhost_property_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, const void* value, u32 value_size);

YAPI b8 yhost_property_get_f32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, f32* out_value);
YAPI b8 yhost_property_set_f32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, f32 value);
YAPI b8 yhost_property_get_i32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, i32* out_value);
YAPI b8 yhost_property_set_i32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, i32 value);
YAPI b8 yhost_property_get_bool(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, b8* out_value);
YAPI b8 yhost_property_set_bool(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, b8 value);
YAPI b8 yhost_property_get_vec3(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, Vector3* out_value);
YAPI b8 yhost_property_set_vec3(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, Vector3 value);

// ---- Input actions (requires YSCRIPT_CAP_INPUT_READ) ----

YAPI b8 yhost_input_action_down(YSCRIPT_WORLD_HANDLE world, const char* action_name);
YAPI b8 yhost_input_action_just_pressed(YSCRIPT_WORLD_HANDLE world, const char* action_name);
YAPI b8 yhost_input_action_just_released(YSCRIPT_WORLD_HANDLE world, const char* action_name);
YAPI f32 yhost_input_action_value(YSCRIPT_WORLD_HANDLE world, const char* action_name);
YAPI Vector2 yhost_input_action_vector2(YSCRIPT_WORLD_HANDLE world, const char* action_name);

// ---- Physics (requires YSCRIPT_CAP_PHYSICS_READ / YSCRIPT_CAP_PHYSICS_WRITE) ----

YAPI b8 yhost_physics_raycast(YSCRIPT_WORLD_HANDLE world, Vector3 origin, Vector3 direction, f32 max_distance, YHOST_RAY_HIT* out_hit);
YAPI b8 yhost_physics_force_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 force);
YAPI b8 yhost_physics_impulse_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 impulse);
YAPI b8 yhost_physics_torque_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 torque);
YAPI b8 yhost_physics_velocity_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular);

// ---- Audio (requires YSCRIPT_CAP_AUDIO_PLAY) ----

YAPI b8 yhost_audio_play(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);
YAPI b8 yhost_audio_stop(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);
YAPI b8 yhost_audio_pause(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, b8 is_paused);
YAPI b8 yhost_audio_is_playing(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity);

// ---- Events (requires YSCRIPT_CAP_EVENTS) ----

YAPI b8 yhost_event_emit(YSCRIPT_WORLD_HANDLE world, const YSCRIPT_EVENT* event);
YAPI b8 yhost_event_pop(YSCRIPT_WORLD_HANDLE world, YSCRIPT_EVENT* out_event);

// ---- Logging (requires YSCRIPT_CAP_LOG) ----

YAPI b8 yhost_log(YSCRIPT_WORLD_HANDLE world, E_YSCRIPT_LOG_LEVEL level, const char* message);

// ---- Sandboxed VFS, user storage & network gates ----

/**
 * @brief Validates that `vfs_path` is strictly sandboxed to `res://` (or `user://` when
 *        `allow_user_mount` is true), with no control characters, backslashes, or `..` segments.
 */
YAPI b8 yhost_vfs_path_is_safe(const char* vfs_path, b8 allow_user_mount);

/** @brief Resolves an ASSET_ID inside the active `res://` `.ypak` stack (requires YSCRIPT_CAP_WORLD_READ). */
YAPI b8 yhost_asset_resolve_id(YSCRIPT_WORLD_HANDLE world, ASSET_ID id, char* out_vfs_path, u32 path_cap);

/** @brief Reads a read-only asset strictly inside `res://` (requires YSCRIPT_CAP_WORLD_READ). */
YAPI b8 yhost_asset_read(YSCRIPT_WORLD_HANDLE world, const char* vfs_path, void* out_buf, u64 buf_cap, u64* out_size);

/** @brief Reads a relative path strictly inside `user://` (requires YSCRIPT_CAP_FS_USER_READ). */
YAPI b8 yhost_fs_user_read(YSCRIPT_WORLD_HANDLE world, const char* rel_path, void* out_buf, u64 buf_cap, u64* out_size);

/** @brief Writes a relative path strictly inside `user://` (requires YSCRIPT_CAP_FS_USER_WRITE). */
YAPI b8 yhost_fs_user_write(YSCRIPT_WORLD_HANDLE world, const char* rel_path, const void* data, u64 size);

/** @brief Performs an HTTP/HTTPS GET via bound net_ops (requires YSCRIPT_CAP_NET_HTTP). */
YAPI b8 yhost_net_http_get(YSCRIPT_WORLD_HANDLE world, const char* url, void* out_buf, u64 buf_cap, u64* out_size);

