#pragma once
// YSCRIPT_IR -> C99 and Zig AOT transpiler (Scripting Step 7).
//
// Lowers `.yscript` (text-authored or visually authored via ui_graph.c) through the shared
// flat structured CFG YSCRIPT_IR into deterministic, warning-free C99 or Zig source files
// targeting the zero-interpreter runtime (`engine/src/scripting/yscript_aot.h` /
// `sdk/zig/yscript_aot_rt.zig`).
//
// Compiled out cleanly when `-Dscript-yscript=false` (stubs live in script_yscript.c).

#include "core/uuid.h"
#include "defines.h"
#include "memory/allocator.h"
#include "scripting/yscript_ir.h"

typedef enum E_YSCRIPT_TRANSPILE_LANG {
    YSCRIPT_TRANSPILE_C99 = 0,
    YSCRIPT_TRANSPILE_ZIG = 1,
} E_YSCRIPT_TRANSPILE_LANG;

typedef struct YSCRIPT_TRANSPILE_OPTIONS {
    E_YSCRIPT_TRANSPILE_LANG lang;
    /** @brief Original source path (e.g. "res://scripts/spinner.yscript") for #line/source comments and module metadata. */
    const char* source_path;
    /** @brief Valid C/Zig identifier prefix for emitted symbols (e.g. "ys_spinner"). Must be unique within a bundle. */
    const char* symbol_prefix;
    /** @brief Optional ASSET_ID embedded in the module descriptor. */
    ASSET_ID asset_id;
    /** @brief Emit `#line` directives (C99) or `// @yscript <path>:<line>` source comments (Zig). Default true if options is NULL. */
    b8 emit_line_directives;
    /** @brief Run yscript_ir_const_fold + yscript_ir_dce before emitting. */
    b8 optimize_ir;
} YSCRIPT_TRANSPILE_OPTIONS;

typedef struct YSCRIPT_AOT_BUNDLE_ENTRY {
    ASSET_ID asset_id;
    const char* source_path;
    const char* symbol_prefix;
} YSCRIPT_AOT_BUNDLE_ENTRY;

/** @brief Returns true when the YScript AOT transpiler is compiled into this binary. */
YAPI b8 yscript_transpiler_is_available(void);

/** @brief Sanitizes a path or module name into a deterministic valid C/Zig identifier prefix. */
YAPI void yscript_transpile_make_symbol(const char* name_or_path, char out_symbol[64]);

/** @brief Emits deterministic C99 source for a validated YSCRIPT_IR module. Free with allocator_free. */
YAPI char* yscript_ir_emit_c99(
    const YSCRIPT_IR* ir,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc,
    u64* out_length,
    char* err_buf,
    u32 err_cap);

/** @brief Emits deterministic Zig 0.17 source for a validated YSCRIPT_IR module. Free with allocator_free. */
YAPI char* yscript_ir_emit_zig(
    const YSCRIPT_IR* ir,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc,
    u64* out_length,
    char* err_buf,
    u32 err_cap);

/** @brief Parses, lowers, optionally folds/DCEs, validates, and emits C99 or Zig source for `.yscript` text. */
YAPI char* yscript_transpile_source(
    const char* source,
    u64 length,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc,
    u64* out_length,
    char* err_buf,
    u32 err_cap);

/**
 * @brief Emits a deterministic bundle registration unit (`ywmaa_aot_scripts_register` / `unregister`).
 *        Entries are sorted deterministically by (asset_id, symbol_prefix).
 *        For Zig, `module_file_names` (parallel to `entries`, may be NULL to use `<symbol_prefix>.zig`) names imported modules.
 */
YAPI char* yscript_aot_emit_bundle(
    E_YSCRIPT_TRANSPILE_LANG lang,
    const YSCRIPT_AOT_BUNDLE_ENTRY* entries,
    const char* const* zig_import_names,
    u32 entry_count,
    const ALLOCATOR* alloc,
    u64* out_length,
    char* err_buf,
    u32 err_cap);
