#pragma once
// Script component (YWORLD ECS) and per-world script lifecycle runner.
//
// SCRIPT_COMP stores reflected serialized fields (backend name, script ASSET_ID, enabled flag,
// and property overrides) alongside transient runtime handles (backend_id, module_handle,
// instance_handle). It has no `drop` callback so it remains pure POD and hot-convertible;
// SCRIPT_WORLD_RUNNER tracks active instances and cleanly runs on_create / on_fixed_update /
// on_update / on_event / on_destroy outside any open YQUERY so scripts can freely mutate the world.

#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "math/math_types.h"
#include "scene/yworld.h"
#include "scripting/yhost_api.h"
#include "scripting/yscript_backend.h"

#define SCRIPT_MAX_PROPERTY_OVERRIDES 16U
#define SCRIPT_PROPERTY_STR_MAX 64U

typedef struct SCRIPT_PROPERTY_OVERRIDE {
    yname name;
    i32 type;  // E_YPROPERTY_TYPE
    i64 i64_val;
    f64 f64_val;
    Vector4 vec4_val;
    ASSET_ID asset_val;
    ENTITY_HANDLE entity_val;
    yname name_val;
    char str_val[SCRIPT_PROPERTY_STR_MAX];
} SCRIPT_PROPERTY_OVERRIDE;

typedef struct SCRIPT_COMP {
    // Reflected fields (saved in .y_scene, editable in Inspector, undoable).
    yname backend_name;
    ASSET_ID script_asset;
    b8 enabled;
    YLIST(SCRIPT_PROPERTY_OVERRIDE, SCRIPT_MAX_PROPERTY_OVERRIDES) overrides;

    // Runtime-only fields (not listed in YPROPERTY_STRUCT).
    YSCRIPT_BACKEND_ID backend_id;
    YSCRIPT_MODULE_HANDLE module_handle;
    YSCRIPT_INSTANCE_HANDLE instance_handle;
    b8 created_called;
} SCRIPT_COMP;

#define SCRIPT_COMP_DEFAULT ((SCRIPT_COMP){.enabled = true})

YAPI const YSTRUCT_DESC* script_component_struct_desc(void);
YAPI COMPONENT_ID script_components_register(YWORLD* world);

// ---- Reflected property overrides ----

YAPI b8 script_override_set(SCRIPT_COMP* comp, yname prop_name, E_YPROPERTY_TYPE type, const void* value, u32 value_size);
YAPI b8 script_override_remove(SCRIPT_COMP* comp, yname prop_name);
YAPI const SCRIPT_PROPERTY_OVERRIDE* script_override_find(const SCRIPT_COMP* comp, yname prop_name);
YAPI E_YSCRIPT_STATUS script_override_apply_all(YSCRIPT_RUNTIME* runtime, const SCRIPT_COMP* comp);
YAPI E_YSCRIPT_STATUS script_override_capture_all(YSCRIPT_RUNTIME* runtime, SCRIPT_COMP* comp);

// ---- Per-world script lifecycle runner ----

typedef struct SCRIPT_WORLD_RUNNER SCRIPT_WORLD_RUNNER;

YAPI SCRIPT_WORLD_RUNNER* script_world_runner_create(YSCRIPT_RUNTIME* runtime, YSCRIPT_WORLD_HANDLE host_world, YWORLD* world, COMPONENT_ID script_comp_id);
YAPI void script_world_runner_destroy(SCRIPT_WORLD_RUNNER* runner);
/** @brief Destroys instances for despawned/removed scripts and creates/initializes instances for newly attached scripts. */
YAPI void script_world_runner_sync(SCRIPT_WORLD_RUNNER* runner);
/** @brief Syncs, invokes on_update on active enabled scripts, and drains queued events to on_event. */
YAPI void script_world_runner_update(SCRIPT_WORLD_RUNNER* runner, f32 delta_time, f64 time, u64 frame);
/** @brief Syncs, invokes on_fixed_update on active enabled scripts, and drains queued events to on_event. */
YAPI void script_world_runner_fixed_update(SCRIPT_WORLD_RUNNER* runner, f32 fixed_dt, f64 time, u64 step);
YAPI u32 script_world_runner_active_count(const SCRIPT_WORLD_RUNNER* runner);

