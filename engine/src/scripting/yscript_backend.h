#pragma once
// Pluggable SCRIPT_BACKEND plugin ABI and zero-global YSCRIPT_RUNTIME.
//
// All scripting backends (native C/Zig game_lib, WebAssembly via WAMR / browser WebAssembly,
// YScript bytecode/AOT, and visual graphs) implement one compact pure-C vtable registered
// with a YSCRIPT_RUNTIME. Instances and modules are addressed exclusively by generational
// handles so hot-reloads, unloads, and stale references fail safely without dangling pointers.

#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "memory/allocator.h"
#include "scene/yworld.h"

#define YSCRIPT_API_VERSION 1U
#define YSCRIPT_API_VERSION_MIN 1U

// ---- Capability bitmask ----

typedef u64 YSCRIPT_CAPABILITIES;

#define YSCRIPT_CAP_NONE            0ULL
#define YSCRIPT_CAP_WORLD_READ      (1ULL << 0)
#define YSCRIPT_CAP_WORLD_WRITE     (1ULL << 1)
#define YSCRIPT_CAP_INPUT_READ      (1ULL << 2)
#define YSCRIPT_CAP_PHYSICS_READ    (1ULL << 3)
#define YSCRIPT_CAP_PHYSICS_WRITE   (1ULL << 4)
#define YSCRIPT_CAP_AUDIO_PLAY      (1ULL << 5)
#define YSCRIPT_CAP_EVENTS          (1ULL << 6)
#define YSCRIPT_CAP_LOG             (1ULL << 7)
#define YSCRIPT_CAP_ASSETS_OVERRIDE (1ULL << 8)
#define YSCRIPT_CAP_FS_USER_READ    (1ULL << 9)
#define YSCRIPT_CAP_FS_USER_WRITE   (1ULL << 10)
#define YSCRIPT_CAP_NET_HTTP        (1ULL << 11)
#define YSCRIPT_CAP_SAFE_DEFAULT    ( \
    YSCRIPT_CAP_WORLD_READ |          \
    YSCRIPT_CAP_WORLD_WRITE |         \
    YSCRIPT_CAP_INPUT_READ |          \
    YSCRIPT_CAP_PHYSICS_READ |        \
    YSCRIPT_CAP_PHYSICS_WRITE |       \
    YSCRIPT_CAP_AUDIO_PLAY |          \
    YSCRIPT_CAP_EVENTS |              \
    YSCRIPT_CAP_LOG)
#define YSCRIPT_CAP_ALL             0xFFFFFFFFFFFFFFFFULL

// ---- Generational handles ----

typedef u32 YSCRIPT_BACKEND_ID;
#define YSCRIPT_BACKEND_ID_INVALID 0U

typedef struct YSCRIPT_MODULE_HANDLE {
    u32 index;
    u32 generation;  // 0: invalid
} YSCRIPT_MODULE_HANDLE;

typedef struct YSCRIPT_INSTANCE_HANDLE {
    u32 index;
    u32 generation;  // 0: invalid
} YSCRIPT_INSTANCE_HANDLE;

typedef struct YSCRIPT_WORLD_HANDLE {
    u32 index;
    u32 generation;  // 0: invalid
} YSCRIPT_WORLD_HANDLE;

#define YSCRIPT_MODULE_HANDLE_INVALID ((YSCRIPT_MODULE_HANDLE){0, 0})
#define YSCRIPT_INSTANCE_HANDLE_INVALID ((YSCRIPT_INSTANCE_HANDLE){0, 0})
#define YSCRIPT_WORLD_HANDLE_INVALID ((YSCRIPT_WORLD_HANDLE){0, 0})

static inline b8 yscript_module_handle_is_valid(YSCRIPT_MODULE_HANDLE h) { return h.generation != 0; }
static inline b8 yscript_module_handle_equals(YSCRIPT_MODULE_HANDLE a, YSCRIPT_MODULE_HANDLE b) { return a.index == b.index && a.generation == b.generation; }
static inline u64 yscript_module_handle_pack(YSCRIPT_MODULE_HANDLE h) { return ((u64)h.generation << 32) | (u64)h.index; }
static inline YSCRIPT_MODULE_HANDLE yscript_module_handle_unpack(u64 v) { return (YSCRIPT_MODULE_HANDLE){(u32)(v & 0xFFFFFFFFULL), (u32)(v >> 32)}; }

static inline b8 yscript_instance_handle_is_valid(YSCRIPT_INSTANCE_HANDLE h) { return h.generation != 0; }
static inline b8 yscript_instance_handle_equals(YSCRIPT_INSTANCE_HANDLE a, YSCRIPT_INSTANCE_HANDLE b) { return a.index == b.index && a.generation == b.generation; }
static inline u64 yscript_instance_handle_pack(YSCRIPT_INSTANCE_HANDLE h) { return ((u64)h.generation << 32) | (u64)h.index; }
static inline YSCRIPT_INSTANCE_HANDLE yscript_instance_handle_unpack(u64 v) { return (YSCRIPT_INSTANCE_HANDLE){(u32)(v & 0xFFFFFFFFULL), (u32)(v >> 32)}; }

static inline b8 yscript_world_handle_is_valid(YSCRIPT_WORLD_HANDLE h) { return h.generation != 0; }
static inline b8 yscript_world_handle_equals(YSCRIPT_WORLD_HANDLE a, YSCRIPT_WORLD_HANDLE b) { return a.index == b.index && a.generation == b.generation; }
static inline u64 yscript_world_handle_pack(YSCRIPT_WORLD_HANDLE h) { return ((u64)h.generation << 32) | (u64)h.index; }
static inline YSCRIPT_WORLD_HANDLE yscript_world_handle_unpack(u64 v) { return (YSCRIPT_WORLD_HANDLE){(u32)(v & 0xFFFFFFFFULL), (u32)(v >> 32)}; }

// ---- Status codes & lifecycle hooks ----

typedef enum E_YSCRIPT_STATUS {
    YSCRIPT_OK = 0,
    YSCRIPT_ERR_INVALID_ARG,
    YSCRIPT_ERR_API_VERSION_MISMATCH,
    YSCRIPT_ERR_BACKEND_NOT_FOUND,
    YSCRIPT_ERR_STALE_HANDLE,
    YSCRIPT_ERR_CAPABILITY_DENIED,
    YSCRIPT_ERR_LOAD_FAILED,
    YSCRIPT_ERR_NO_MEMORY,
    YSCRIPT_ERR_FUEL_EXHAUSTED,
    YSCRIPT_ERR_RUNTIME_TRAP,
    YSCRIPT_ERR_PROPERTY_NOT_FOUND,
    YSCRIPT_ERR_NOT_SUPPORTED,
    YSCRIPT_ERR_BUSY,
    YSCRIPT_STATUS_PAUSED,
} E_YSCRIPT_STATUS;

YAPI const char* yscript_status_name(E_YSCRIPT_STATUS status);

typedef enum E_YSCRIPT_LIFECYCLE {
    YSCRIPT_LIFECYCLE_ON_CREATE = 0,
    YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE,
    YSCRIPT_LIFECYCLE_ON_UPDATE,
    YSCRIPT_LIFECYCLE_ON_EVENT,
    YSCRIPT_LIFECYCLE_ON_DESTROY,
} E_YSCRIPT_LIFECYCLE;

typedef struct YSCRIPT_EVENT {
    yname name;
    ENTITY_HANDLE sender;
    union {
        i64 i64_val[2];
        u64 u64_val[2];
        f64 f64_val[2];
        f32 f32_val[4];
        i32 i32_val[4];
        u8 bytes[16];
    } payload;
} YSCRIPT_EVENT;

typedef struct YSCRIPT_CALL_ARGS {
    YSCRIPT_WORLD_HANDLE world;
    ENTITY_HANDLE entity;
    f32 delta_time;
    f64 time;
    u64 tick;
    const YSCRIPT_EVENT* event;  // Non-null only for YSCRIPT_LIFECYCLE_ON_EVENT.
    u64 fuel_budget;             // 0: use module default.
} YSCRIPT_CALL_ARGS;

typedef struct YSCRIPT_MODULE_DESC {
    ASSET_ID asset_id;
    const char* name;
    const u8* bytes;
    u64 byte_size;
    const char* path;
    u64 capabilities;      // YSCRIPT_CAPABILITIES bitmask.
    u64 memory_cap_bytes;  // 0: backend default.
    u64 tick_fuel_budget;  // 0: backend default (unlimited for trusted native).
} YSCRIPT_MODULE_DESC;

// ---- Backend plugin vtable ----

typedef struct SCRIPT_BACKEND {
    u32 api_version;
    const char* name;
    void* user_data;

    E_YSCRIPT_STATUS (*load_module)(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module);
    void (*unload_module)(void* backend_ctx, void* module);
    // Optional in-place reload. If NULL, the runtime loads a fresh module, snapshots & migrates
    // instance properties via YPROPERTY_DESC, swaps instances, and unloads the old module.
    E_YSCRIPT_STATUS (*reload_module)(void* backend_ctx, void* module, const YSCRIPT_MODULE_DESC* new_desc);

    E_YSCRIPT_STATUS (*create_instance)(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance);
    void (*destroy_instance)(void* backend_ctx, void* module, void* instance);
    E_YSCRIPT_STATUS (*call_lifecycle)(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args);

    // Reflection & property buffer transfer for Inspector editing, overrides, and hot-reload.
    const YSTRUCT_DESC* (*reflect_properties)(void* backend_ctx, void* module);
    E_YSCRIPT_STATUS (*property_buffer_get)(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size);
    E_YSCRIPT_STATUS (*property_buffer_set)(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size);

    // Optional deterministic state snapshot hooks for savegames, undo, and rollback netcode.
    E_YSCRIPT_STATUS (*snapshot_save)(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size);
    E_YSCRIPT_STATUS (*snapshot_restore)(void* backend_ctx, void* module, void* instance, const void* buf, u64 size);

    void (*shutdown)(void* backend_ctx);
} SCRIPT_BACKEND;

// ---- Zero-global runtime ----

typedef struct YSCRIPT_RUNTIME YSCRIPT_RUNTIME;

typedef struct YSCRIPT_RUNTIME_CONFIG {
    ALLOCATOR allocator;  // Zero: engine heap with MEMORY_TAG_GAME.
} YSCRIPT_RUNTIME_CONFIG;

YAPI YSCRIPT_RUNTIME* yscript_runtime_create(const YSCRIPT_RUNTIME_CONFIG* config);
YAPI void yscript_runtime_destroy(YSCRIPT_RUNTIME* runtime);
YAPI const ALLOCATOR* yscript_runtime_allocator(const YSCRIPT_RUNTIME* runtime);

// Backend registration.
YAPI E_YSCRIPT_STATUS yscript_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_BACKEND* backend, YSCRIPT_BACKEND_ID* out_id);
YAPI E_YSCRIPT_STATUS yscript_backend_unregister(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id);
YAPI YSCRIPT_BACKEND_ID yscript_backend_find(const YSCRIPT_RUNTIME* runtime, const char* name);
YAPI const char* yscript_backend_name(const YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id);
YAPI u32 yscript_backend_count(const YSCRIPT_RUNTIME* runtime);

// Modules.
YAPI E_YSCRIPT_STATUS yscript_module_load(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID backend_id, const YSCRIPT_MODULE_DESC* desc, YSCRIPT_MODULE_HANDLE* out_module);
YAPI E_YSCRIPT_STATUS yscript_module_unload(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
/**
 * @brief Hot-reloads a module while keeping all live YSCRIPT_INSTANCE_HANDLEs valid.
 *
 * Snapshots each live instance's reflected properties before loading the replacement. If loading
 * fails, the old module and all instances remain untouched. If both old and new schemas expose
 * a YSTRUCT_DESC, values are migrated via ystruct_convert (preserving renamed .old_name fields
 * and numeric conversions).
 */
YAPI E_YSCRIPT_STATUS yscript_module_reload(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, const YSCRIPT_MODULE_DESC* new_desc);
YAPI b8 yscript_module_is_valid(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
YAPI const YSTRUCT_DESC* yscript_module_reflect(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
YAPI u64 yscript_module_capabilities(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
YAPI YSCRIPT_BACKEND_ID yscript_module_backend(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);

// Instances.
YAPI E_YSCRIPT_STATUS yscript_instance_create(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, ENTITY_HANDLE entity, YSCRIPT_INSTANCE_HANDLE* out_instance);
YAPI E_YSCRIPT_STATUS yscript_instance_destroy(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);
YAPI b8 yscript_instance_is_valid(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);
YAPI E_YSCRIPT_STATUS yscript_instance_call(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args);
YAPI ENTITY_HANDLE yscript_instance_entity(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);
YAPI YSCRIPT_MODULE_HANDLE yscript_instance_module(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);

// Reflected property access on live instances.
YAPI E_YSCRIPT_STATUS yscript_instance_property_get(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name, void* out_value, u32 value_size);
YAPI E_YSCRIPT_STATUS yscript_instance_property_set(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name, const void* value, u32 value_size);
YAPI E_YSCRIPT_STATUS yscript_instance_property_reset(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name);

// Optional snapshot/restore for deterministic rollback, undo, and savegames.
YAPI E_YSCRIPT_STATUS yscript_instance_snapshot_save(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, void* out_buf, u64 cap, u64* out_size);
YAPI E_YSCRIPT_STATUS yscript_instance_snapshot_restore(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, const void* buf, u64 size);

// Internal backend-impl accessors (used by first-party backends such as script_native).
YAPI void* yscript_module_impl_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
YAPI void* yscript_instance_impl_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);
