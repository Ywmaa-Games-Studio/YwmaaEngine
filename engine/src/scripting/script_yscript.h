#pragma once
// Optional YScript scripting language SCRIPT_BACKEND (-Dscript-yscript=true|false).
//
// - Enabled (default on desktop/Web/Android/Quest): arena-allocated Recursive Descent + Pratt
//   parser with forgiving error recovery, lossless structured AST + canonical formatter,
//   flat structured CFG YSCRIPT_IR, and a flat register bytecode VM behind SCRIPT_BACKEND.
// - Disabled (-Dscript-yscript=false, default on freestanding): compiles to minimal no-op stubs
//   with zero YScript parser, formatter, IR, or VM symbols.

#include "defines.h"
#include "scripting/yscript_backend.h"

#define YSCRIPT_BACKEND_YSCRIPT_NAME "yscript"

// Default sandbox limits when module/config leaves a limit at 0.
#define YSCRIPT_YSCRIPT_DEFAULT_MEMORY_CAP (2ULL * 1024ULL * 1024ULL)
#define YSCRIPT_YSCRIPT_DEFAULT_TICK_FUEL  1000000ULL
#define YSCRIPT_YSCRIPT_MAX_CALL_DEPTH     64U

struct YSCRIPT_IR;

// Configuration for registering the YScript backend.
typedef struct SCRIPT_YSCRIPT_CONFIG {
    u64 default_memory_cap_bytes;  // 0: YSCRIPT_YSCRIPT_DEFAULT_MEMORY_CAP (2 MiB).
    u64 default_tick_fuel;         // 0: YSCRIPT_YSCRIPT_DEFAULT_TICK_FUEL (1,000,000).
    u32 max_call_depth;            // 0: YSCRIPT_YSCRIPT_MAX_CALL_DEPTH (64).
} SCRIPT_YSCRIPT_CONFIG;

/** @brief Returns true if the YScript backend is compiled in and available. */
YAPI b8 script_yscript_is_available(void);

/** @brief Registers the "yscript" SCRIPT_BACKEND with `runtime`. Returns YSCRIPT_ERR_NOT_SUPPORTED when disabled. */
YAPI E_YSCRIPT_STATUS script_yscript_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, YSCRIPT_BACKEND_ID* out_id);

/** @brief Returns the bytecode instruction fuel consumed by the most recent lifecycle call on `instance`. */
YAPI u64 script_yscript_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance);

/** @brief Copies deduplicated source line numbers executed during the most recent call on `instance`. */
YAPI u32 script_yscript_instance_exec_trace(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32* out_lines, u32 max_lines, u64* out_seq);

/** @brief Returns the lowered flat CFG YSCRIPT_IR for a loaded YScript module, or NULL if unavailable. */
YAPI const struct YSCRIPT_IR* script_yscript_module_ir(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module);

/** @brief Parses and canonically formats YScript source (preserving comments/trivia and recovered errors). Returns NULL when disabled. */
YAPI char* script_yscript_format_source(const char* source, u64 length, const ALLOCATOR* alloc, u64* out_length);
