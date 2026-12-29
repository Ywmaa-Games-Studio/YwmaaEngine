#pragma once
// Formalized native C / Zig SCRIPT_BACKEND adapter.
//
// Wraps both:
//   1. Hot-reloadable GAME_LIB modules (dynamic .so/.dll files or static/in-memory GAME_LIB tables)
//      with API version verification, reflected custom component discovery for the Editor,
//      unregister-before-unload exchange hooks (shared with live-reload during Play), and
//      zero-overhead direct tick scheduling.
//   2. Per-entity native script behaviors (YNATIVE_SCRIPT_DESC) runnable via SCRIPT_COMP and
//      SCRIPT_WORLD_RUNNER with optional YSTRUCT_DESC reflection, property overrides,
//      hot-reload migration, and deterministic POD snapshots.

#include "core/game_lib.h"
#include "core/yreflect.h"
#include "defines.h"
#include "scene/yworld.h"
#include "scripting/yscript_backend.h"

struct PROJECT;

#define YSCRIPT_BACKEND_NATIVE_NAME "native"
#define SCRIPT_NATIVE_DESC_MAGIC 0x594E4154U  // "YNAT"

typedef enum E_SCRIPT_NATIVE_KIND {
    SCRIPT_NATIVE_KIND_GAME_LIB_FILE = 0,
    SCRIPT_NATIVE_KIND_GAME_LIB_STATIC = 1,
    SCRIPT_NATIVE_KIND_BEHAVIOR = 2,
} E_SCRIPT_NATIVE_KIND;

typedef struct SCRIPT_NATIVE_COMPONENT_INFO {
    char name[64];
    char old_name[64];
    char description[256];
    u32 size;
    u32 alignment;
    b8 has_drop;
    const YSTRUCT_DESC* properties;  // Owned copy (valid until module reload/unload).
} SCRIPT_NATIVE_COMPONENT_INFO;

/** @brief Lightweight per-entity native behavior runnable through SCRIPT_BACKEND + SCRIPT_COMP. */
typedef struct YNATIVE_SCRIPT_DESC {
    const char* name;
    const char* description;
    const YSTRUCT_DESC* properties;  // Optional reflected state struct.
    u32 state_size;                  // Used when properties == NULL.
    u32 state_alignment;             // Used when properties == NULL (0: 16).
    void (*on_create)(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state);
    void (*on_update)(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, f32 delta_time);
    void (*on_fixed_update)(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, f32 fixed_dt);
    void (*on_event)(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state, const YSCRIPT_EVENT* event);
    void (*on_destroy)(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, void* state);
} YNATIVE_SCRIPT_DESC;

/**
 * @brief Called during module reload and unload AFTER the replacement GAME_LIB is installed
 * (or NULL on final unload) and BEFORE old_lib->unload() / game_lib_unload() runs.
 *
 * Callers (such as editor_game_lib.c and live-reload during Play) detach old components and
 * systems here while the old library is still mapped, then re-register types from new_lib.
 */
typedef void (*PFN_SCRIPT_NATIVE_EXCHANGE)(void* user_data, const GAME_LIB* new_lib, const GAME_LIB* old_lib);

typedef struct SCRIPT_NATIVE_CONFIG {
    PFN_SCRIPT_NATIVE_EXCHANGE on_exchange;
    void* exchange_user_data;
} SCRIPT_NATIVE_CONFIG;

/** @brief Payload passed via YSCRIPT_MODULE_DESC.bytes / byte_size for generic yscript_module_load/reload. */
typedef struct SCRIPT_NATIVE_LOAD_PARAMS {
    u32 magic;  // SCRIPT_NATIVE_DESC_MAGIC
    E_SCRIPT_NATIVE_KIND kind;
    const struct PROJECT* project;  // SCRIPT_NATIVE_KIND_GAME_LIB_FILE
    const GAME_LIB* static_lib;     // SCRIPT_NATIVE_KIND_GAME_LIB_STATIC
    const YNATIVE_SCRIPT_DESC* behavior;  // SCRIPT_NATIVE_KIND_BEHAVIOR
    char* out_problem;
    u64 problem_size;
} SCRIPT_NATIVE_LOAD_PARAMS;

// ---- Backend registration ----

YAPI E_YSCRIPT_STATUS script_native_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_NATIVE_CONFIG* config, YSCRIPT_BACKEND_ID* out_id);

// ---- GAME_LIB modules (dynamic library file or static/in-memory table) ----

YAPI E_YSCRIPT_STATUS script_native_module_load_library(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const struct PROJECT* project,
    const char* name,
    const char* path,
    YSCRIPT_MODULE_HANDLE* out_module,
    char* out_problem,
    u64 problem_size);

YAPI E_YSCRIPT_STATUS script_native_module_reload_library(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const struct PROJECT* project,
    const char* name,
    const char* path,
    char* out_problem,
    u64 problem_size);

YAPI E_YSCRIPT_STATUS script_native_module_load_static(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const char* name,
    const GAME_LIB* game_lib,
    YSCRIPT_MODULE_HANDLE* out_module,
    char* out_problem,
    u64 problem_size);

YAPI E_YSCRIPT_STATUS script_native_module_reload_static(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const char* name,
    const GAME_LIB* game_lib,
    char* out_problem,
    u64 problem_size);

// ---- Per-entity native behaviors ----

YAPI E_YSCRIPT_STATUS script_native_behavior_load(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const YNATIVE_SCRIPT_DESC* desc,
    YSCRIPT_MODULE_HANDLE* out_module);

YAPI E_YSCRIPT_STATUS script_native_behavior_reload(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const YNATIVE_SCRIPT_DESC* desc);

// ---- Zero-overhead direct access & component discovery ----

/** @brief Direct GAME_LIB pointer for zero-overhead tick scheduling (NULL for behaviors or invalid handles). */
YAPI const GAME_LIB* script_native_module_game_lib(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
/** @brief Registers the module's custom components in `world`. Returns true if the module has no types_register. */
YAPI b8 script_native_module_types_register(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, YWORLD* world);
/** @brief Detaches all custom components (> engine_component_count) before reloading or unloading a GAME_LIB. */
YAPI b8 script_native_world_detach_components(YWORLD* world, u32 engine_component_count);
/** @brief Number of reflected custom components discovered from the loaded GAME_LIB. */
YAPI u32 script_native_module_component_count(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);
/** @brief Metadata for discovered custom component `index` (valid until module reload/unload). */
YAPI const SCRIPT_NATIVE_COMPONENT_INFO* script_native_module_component_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, u32 index);
/** @brief Binds a GAME* to a GAME_LIB instance so yscript_instance_call dispatches directly to start/update/fixed_update/stop. */
YAPI E_YSCRIPT_STATUS script_native_game_instance_bind(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, GAME* game);
