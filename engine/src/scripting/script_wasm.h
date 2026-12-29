#pragma once
// WebAssembly SCRIPT_BACKEND adapter (-Dscript-wasm=true|false).
//
// - Native / Android / Quest: powered by vendored WAMR (Apache-2.0) classic interpreter in
//   script_wasm/ with per-module YHEAP linear-memory caps and 64-bit instruction fuel budgets.
// - Web (wasm32-emscripten): delegates straight to the browser's native WebAssembly API through
//   web/script_wasm.js (zero extra WASM runtime bytes).
// - Opt-out (-Dscript-wasm=false): compiles to tiny no-op stubs with zero WAMR symbols.

#include "core/yreflect.h"
#include "defines.h"
#include "scene/yworld.h"
#include "scripting/yscript_backend.h"

#define YSCRIPT_BACKEND_WASM_NAME "wasm"

// Default sandbox limits when module/config leaves a limit at 0.
#define YSCRIPT_WASM_DEFAULT_MEMORY_CAP (4ULL * 1024ULL * 1024ULL)
#define YSCRIPT_WASM_DEFAULT_TICK_FUEL  1000000ULL
#define YSCRIPT_WASM_DEFAULT_STACK_SIZE (32U * 1024U)
#define YSCRIPT_WASM_PAGE_SIZE          65536ULL

// Shared 64-bit packed entity handle helpers matching the WASM "yhost" import ABI.
static inline u64 yscript_entity_handle_pack(ENTITY_HANDLE h) {
    return ((u64)h.generation << 32) | (u64)h.index;
}
static inline ENTITY_HANDLE yscript_entity_handle_unpack(u64 v) {
    return (ENTITY_HANDLE){(u32)(v & 0xFFFFFFFFULL), (u32)(v >> 32)};
}

// Binary reflected-property schema ABI exported by WASM scripts via:
//   u32 yscript_abi_version(void);       // optional; must equal YSCRIPT_API_VERSION
//   u32 yscript_props_schema_ptr(void);  // pointer to YWASM_SCHEMA_HEADER in linear memory
//   u32 yscript_props_data_ptr(void);    // pointer to live instance property struct bytes
//   u32 yscript_props_default_ptr(void); // optional pointer to default struct bytes
//   u32 yscript_snapshot_ptr(void);      // optional deterministic state slice ptr
//   u32 yscript_snapshot_size(void);     // optional deterministic state slice byte size
#define YWASM_SCHEMA_MAGIC   0x5957534DU  // "YWSM"
#define YWASM_SCHEMA_VERSION 1U
#define YWASM_SNAPSHOT_MAGIC 0x59575350U  // "YWSP"
#define YWASM_SNAPSHOT_VERSION 1U

typedef struct YWASM_PROP_FIELD {
    u32 name_ptr;      // Guest offset to NUL-terminated UTF-8 name.
    u32 old_name_ptr;  // Guest offset or 0.
    u32 label_ptr;     // Guest offset or 0.
    u32 tooltip_ptr;   // Guest offset or 0.
    u32 type;          // E_YPROPERTY_TYPE (scalar/vec/quat/color/string/yname/asset_id/entity_handle).
    u32 flags;         // YPROPERTY_FLAGS.
    u32 offset;        // Byte offset inside the guest property struct.
    u32 size;          // Byte size inside the guest property struct.
    f64 min;
    f64 max;
    f64 step;
} YWASM_PROP_FIELD;

typedef struct YWASM_SCHEMA_HEADER {
    u32 magic;         // YWASM_SCHEMA_MAGIC
    u32 version;       // YWASM_SCHEMA_VERSION
    u32 name_ptr;      // Guest offset to NUL-terminated struct name (or 0).
    u32 struct_size;
    u32 alignment;
    u32 field_count;
    u32 fields_ptr;    // Guest offset to YWASM_PROP_FIELD[field_count].
    u32 reserved;
} YWASM_SCHEMA_HEADER;

typedef struct YWASM_SNAPSHOT_HEADER {
    u32 magic;      // YWASM_SNAPSHOT_MAGIC
    u32 version;    // YWASM_SNAPSHOT_VERSION
    u32 mode;       // 0 = full linear memory, 1 = guest snapshot slice
    u32 data_size;
} YWASM_SNAPSHOT_HEADER;

// Fixed-layout physics raycast result written to guest linear memory by yhost.physics_raycast.
typedef struct YWASM_RAY_HIT {
    u64 entity;
    f32 pos[3];
    f32 normal[3];
    f32 distance;
    f32 reserved;
} YWASM_RAY_HIT;

// Configuration for registering the WebAssembly backend.
typedef struct SCRIPT_WASM_CONFIG {
    u64 default_memory_cap_bytes;  // 0: YSCRIPT_WASM_DEFAULT_MEMORY_CAP (4 MiB).
    u64 default_tick_fuel;         // 0: YSCRIPT_WASM_DEFAULT_TICK_FUEL (1,000,000).
    u32 stack_size_bytes;          // 0: YSCRIPT_WASM_DEFAULT_STACK_SIZE (32 KiB).
} SCRIPT_WASM_CONFIG;

typedef struct SCRIPT_WASM_MEMORY_STATS {
    u64 heap_used;
    u64 heap_peak;
    u64 heap_cap;
    u64 linear_memory_bytes;
    u64 linear_memory_cap_bytes;
    u32 instance_count;
} SCRIPT_WASM_MEMORY_STATS;

/** @brief Returns true if a WebAssembly runtime (WAMR or browser WebAssembly) is compiled in and available. */
YAPI b8 script_wasm_is_available(void);

/** @brief Registers the "wasm" SCRIPT_BACKEND with `runtime`. Returns YSCRIPT_ERR_NOT_SUPPORTED when disabled. */
YAPI E_YSCRIPT_STATUS script_wasm_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_WASM_CONFIG* config, YSCRIPT_BACKEND_ID* out_id);

/** @brief Queries per-module YHEAP and linear-memory usage stats. Returns false if disabled or invalid handle. */
YAPI b8 script_wasm_module_memory_stats(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, SCRIPT_WASM_MEMORY_STATS* out_stats);

/** @brief Returns the instruction fuel consumed by the most recent lifecycle call on `instance`. */
YAPI u64 script_wasm_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);
