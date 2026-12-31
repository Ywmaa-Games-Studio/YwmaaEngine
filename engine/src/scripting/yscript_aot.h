#pragma once
// Zero-interpreter Ahead-Of-Time (AOT) runtime and SCRIPT_BACKEND for YScript.
//
// Always compiled into libengine (zero dependency on yscript_ir.c, script_yscript/, parser,
// or bytecode VM) so exported games compiled with `-Dscript-yscript=false` execute AOT-transpiled
// C99 and Zig scripts natively with identical semantics and byte-for-byte identical snapshots.
//
// Dynamically compiled AOT bundles (`libywmaa_aot_scripts.so` / `ywmaa_aot_scripts.dll`) receive
// a `const YSCRIPT_AOT_HOST_API*` table at runtime and require zero link-time engine symbols.

#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "platform/platform.h"
#include "scripting/yscript_backend.h"
#include "scripting/yscript_ir.h"

#define YSCRIPT_BACKEND_YSCRIPT_AOT_NAME "yscript_aot"
#define YSCRIPT_AOT_API_VERSION          1U
#define YSCRIPT_AOT_SNAPSHOT_MAGIC       0x59535350U  // "YSSP" (matches bytecode VM format)
#define YSCRIPT_AOT_SNAPSHOT_VERSION     1U
#define YSCRIPT_AOT_MAX_CALL_DEPTH       64U
#define YSCRIPT_AOT_DEFAULT_MEMORY_CAP   (2ULL * 1024ULL * 1024ULL)

// String/Array ID encoding (identical to yscript_vm.c).
#define YSAOT_STR_FLAG_GLOBAL 0x80000000U
#define YSAOT_STR_FLAG_CONST  0x40000000U
#define YSAOT_ARR_FLAG_GLOBAL 0x80000000U

// ---- Value representation (exact ABI match with YSCRIPT_VAL) ----

typedef struct YSAOT_VAL {
    u8 type;
    u8 pad[7];
    union {
        b8 b;
        i64 i;
        f64 f;
        u64 u;
        f32 vec[4];
        ENTITY_HANDLE entity;
        yname name;
        u32 str_id;
        u32 arr_id;
    } as;
} YSAOT_VAL;

_Static_assert(sizeof(YSAOT_VAL) == 24, "YSAOT_VAL must be 24 bytes");
_Static_assert(_Alignof(YSAOT_VAL) == 8, "YSAOT_VAL must be 8-byte aligned");
_Static_assert(sizeof(ENTITY_HANDLE) == 8, "ENTITY_HANDLE must be 8 bytes");
_Static_assert(sizeof(ASSET_ID) == 16, "ASSET_ID must be 16 bytes");
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 8
_Static_assert(sizeof(ALLOCATOR) == 24, "ALLOCATOR must be 24 bytes on 64-bit");
_Static_assert(sizeof(YSCRIPT_CALL_ARGS) == 56, "YSCRIPT_CALL_ARGS must be 56 bytes on 64-bit");
#endif

// ---- Per-instance execution context (zero globals) ----

typedef struct YSAOT_STR {
    char* data;
    u32 len;
    u32 cap;
} YSAOT_STR;

typedef struct YSAOT_ARR {
    YSAOT_VAL* items;
    u32 count;
    u32 cap;
} YSAOT_ARR;

struct YSCRIPT_AOT_MODULE;

typedef struct YSAOT_CTX {
    ALLOCATOR base_alloc;
    const struct YSCRIPT_AOT_MODULE* mod;
    ENTITY_HANDLE entity;

    u64 memory_cap_bytes;
    u64 memory_used_bytes;
    u64 memory_peak_bytes;
    u32 max_call_depth;
    u32 call_depth;
    b8 initialized;

    YSAOT_VAL* globals;
    u32 global_count;
    YSAOT_STR* global_strings;
    YSAOT_ARR* global_arrays;

    YSAOT_STR* temp_strings;
    u32 temp_str_count;
    u32 temp_str_cap;

    YSAOT_ARR* temp_arrays;
    u32 temp_arr_count;
    u32 temp_arr_cap;
} YSAOT_CTX;

#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 8
_Static_assert(offsetof(YSAOT_CTX, call_depth) == 68, "YSAOT_CTX.call_depth offset mismatch on 64-bit");
_Static_assert(offsetof(YSAOT_CTX, globals) == 80, "YSAOT_CTX.globals offset mismatch on 64-bit");
#endif

// ---- Module metadata ----

typedef struct YSCRIPT_AOT_GLOBAL_DESC {
    const char* name;
    u32 type;          // E_YSCRIPT_IR_TYPE
    u8 is_const;
    u8 hidden;
    u8 is_readonly;
    u8 has_default;
    b8 default_b;
    u8 pad0[7];
    i64 default_i;
    f64 default_f;
    u64 default_u;
    f32 default_vec[4];
    const char* default_str;
} YSCRIPT_AOT_GLOBAL_DESC;

typedef struct YSCRIPT_AOT_PROP_MAP {
    u32 global_idx;
    u32 offset;
    u32 size;
    u32 type;  // E_YSCRIPT_IR_TYPE
} YSCRIPT_AOT_PROP_MAP;

typedef struct YSCRIPT_AOT_HOST_API YSCRIPT_AOT_HOST_API;

typedef E_YSCRIPT_STATUS (*PFN_YSCRIPT_AOT_EXEC)(
    const YSCRIPT_AOT_HOST_API* host,
    YSAOT_CTX* ctx,
    const YSCRIPT_CALL_ARGS* call_args,
    u32 func_idx,
    const YSAOT_VAL* args,
    u32 arg_count,
    YSAOT_VAL* out_ret);

typedef struct YSCRIPT_AOT_MODULE {
    u32 api_version;
    ASSET_ID asset_id;
    const char* path;
    const char* name;

    const char* const* const_strings;
    const u32* const_string_lens;
    u32 const_string_count;

    u32 global_count;
    const YSCRIPT_AOT_GLOBAL_DESC* globals;

    const YSTRUCT_DESC* schema;
    const YSCRIPT_AOT_PROP_MAP* prop_maps;
    u32 prop_count;

    i32 init_func;
    i32 lifecycle_funcs[5];

    PFN_YSCRIPT_AOT_EXEC exec_func;
} YSCRIPT_AOT_MODULE;

// ---- Host API table passed to AOT-compiled C99/Zig modules ----

struct YSCRIPT_AOT_HOST_API {
    u32 api_version;
    u32 reserved;

    E_YSCRIPT_STATUS (*binary)(YSAOT_CTX* ctx, u32 op, YSAOT_VAL a, YSAOT_VAL b, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*unary_neg)(YSAOT_CTX* ctx, YSAOT_VAL v, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*unary_not)(YSAOT_CTX* ctx, YSAOT_VAL v, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*cast)(YSAOT_CTX* ctx, u32 target_type, YSAOT_VAL v, YSAOT_VAL* out);

    E_YSCRIPT_STATUS (*global_set)(YSAOT_CTX* ctx, u32 global_idx, YSAOT_VAL val);
    E_YSCRIPT_STATUS (*array_new)(YSAOT_CTX* ctx, const YSAOT_VAL* items, u32 count, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*array_get)(YSAOT_CTX* ctx, YSAOT_VAL arr, YSAOT_VAL idx, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*array_set)(YSAOT_CTX* ctx, YSAOT_VAL arr, YSAOT_VAL idx, YSAOT_VAL val);
    E_YSCRIPT_STATUS (*array_len)(YSAOT_CTX* ctx, YSAOT_VAL arr, YSAOT_VAL* out);
    E_YSCRIPT_STATUS (*array_push)(YSAOT_CTX* ctx, YSAOT_VAL arr, YSAOT_VAL val);

    E_YSCRIPT_STATUS (*call_host)(
        YSAOT_CTX* ctx,
        const YSCRIPT_CALL_ARGS* call_args,
        u32 builtin_id,
        const YSAOT_VAL* args,
        u32 arg_count,
        YSAOT_VAL* out);

    b8 (*as_bool)(YSAOT_VAL v);
    f64 (*as_f64)(YSAOT_VAL v);
    i64 (*as_i64)(YSAOT_VAL v);

    b8 (*registry_add)(const YSCRIPT_AOT_MODULE* module);
    void (*registry_remove)(const YSCRIPT_AOT_MODULE* module);
};

// ---- Inline value constructors/accessors for generated C99 code ----

static inline YSAOT_VAL ysaot_void(void) {
    YSAOT_VAL v = {0};
    return v;
}

static inline YSAOT_VAL ysaot_bool(b8 b) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_BOOL;
    v.as.b = b ? 1 : 0;
    return v;
}

static inline YSAOT_VAL ysaot_i32(i32 i) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_I32;
    v.as.i = (i64)i;
    return v;
}

static inline YSAOT_VAL ysaot_i64(i64 i) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_I64;
    v.as.i = i;
    return v;
}

static inline YSAOT_VAL ysaot_f32(f64 f) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_F32;
    v.as.f = f;
    return v;
}

static inline YSAOT_VAL ysaot_f64(f64 f) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_F64;
    v.as.f = f;
    return v;
}

static inline YSAOT_VAL ysaot_str_const(u32 string_id) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_STRING;
    v.as.str_id = YSAOT_STR_FLAG_CONST | string_id;
    return v;
}

static inline YSAOT_VAL ysaot_entity(ENTITY_HANDLE h) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_ENTITY;
    v.as.entity = h;
    return v;
}

static inline b8 ysaot_as_bool_inline(YSAOT_VAL v) {
    if (v.type == (u8)YSCRIPT_TYPE_BOOL) return v.as.b != 0;
    if (v.type == (u8)YSCRIPT_TYPE_I32 || v.type == (u8)YSCRIPT_TYPE_I64) return v.as.i != 0;
    if (v.type == (u8)YSCRIPT_TYPE_F32 || v.type == (u8)YSCRIPT_TYPE_F64) return v.as.f != 0.0;
    if (v.type == (u8)YSCRIPT_TYPE_ENTITY) return v.as.entity.generation != 0;
    return 0;
}

static inline f64 ysaot_as_f64_inline(YSAOT_VAL v) {
    if (v.type == (u8)YSCRIPT_TYPE_F32 || v.type == (u8)YSCRIPT_TYPE_F64) return v.as.f;
    if (v.type == (u8)YSCRIPT_TYPE_I32 || v.type == (u8)YSCRIPT_TYPE_I64) return (f64)v.as.i;
    if (v.type == (u8)YSCRIPT_TYPE_BOOL) return v.as.b ? 1.0 : 0.0;
    return 0.0;
}

static inline YSAOT_VAL ysaot_make_vec(u32 type, const YSAOT_VAL* args, u32 argc) {
    YSAOT_VAL v = {0};
    u32 a;
    v.type = (u8)type;
    if (type == (u32)YSCRIPT_TYPE_QUAT || type == (u32)YSCRIPT_TYPE_COLOR) v.as.vec[3] = 1.0f;
    for (a = 0; a < argc && a < 4U; ++a) {
        v.as.vec[a] = (f32)ysaot_as_f64_inline(args[a]);
    }
    return v;
}

static inline YSAOT_VAL ysaot_field_get(YSAOT_VAL obj, u32 idx) {
    YSAOT_VAL v = {0};
    v.type = (u8)YSCRIPT_TYPE_F32;
    v.as.f = (f64)obj.as.vec[idx < 4U ? idx : 0U];
    return v;
}

static inline void ysaot_field_set(YSAOT_VAL* obj, u32 idx, YSAOT_VAL val) {
    obj->as.vec[idx < 4U ? idx : 0U] = (f32)ysaot_as_f64_inline(val);
}

// ---- Public AOT runtime & backend API ----

typedef struct YSCRIPT_AOT_CONFIG {
    u64 default_memory_cap_bytes;  // 0: YSCRIPT_AOT_DEFAULT_MEMORY_CAP.
    u32 max_call_depth;            // 0: YSCRIPT_AOT_MAX_CALL_DEPTH.
} YSCRIPT_AOT_CONFIG;

/** @brief Returns the default host API table passed to AOT modules. */
YAPI const YSCRIPT_AOT_HOST_API* yscript_aot_host_api_default(void);

/** @brief Registers the "yscript_aot" SCRIPT_BACKEND with `runtime`. */
YAPI E_YSCRIPT_STATUS yscript_aot_backend_register(YSCRIPT_RUNTIME* runtime, const YSCRIPT_AOT_CONFIG* config, YSCRIPT_BACKEND_ID* out_id);

/** @brief Loads a compiled YSCRIPT_AOT_MODULE descriptor into `runtime` on `backend_id`. */
YAPI E_YSCRIPT_STATUS yscript_aot_module_load(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID backend_id, const YSCRIPT_AOT_MODULE* aot_mod, YSCRIPT_MODULE_HANDLE* out_module);

// ---- Process-local AOT module registry (populated by static or dynamic AOT bundles) ----

YAPI b8 yscript_aot_registry_add(const YSCRIPT_AOT_MODULE* module);
YAPI void yscript_aot_registry_remove(const YSCRIPT_AOT_MODULE* module);
YAPI const YSCRIPT_AOT_MODULE* yscript_aot_registry_find_by_id(ASSET_ID id);
YAPI const YSCRIPT_AOT_MODULE* yscript_aot_registry_find_by_path(const char* path);
YAPI u32 yscript_aot_registry_count(void);
YAPI void yscript_aot_registry_clear(void);

// ---- Dynamic AOT bundle library loader (libywmaa_aot_scripts.so / ywmaa_aot_scripts.dll) ----

typedef void (*PFN_ysaot_bundle_register)(const YSCRIPT_AOT_HOST_API* host);
typedef void (*PFN_ysaot_bundle_unregister)(const YSCRIPT_AOT_HOST_API* host);

typedef struct YSCRIPT_AOT_LIBRARY {
    b8 loaded;
    DYNAMIC_LIBRARY dyn_lib;
    PFN_ysaot_bundle_unregister unregister_fn;
} YSCRIPT_AOT_LIBRARY;

/** @brief Probes `bundle_dir` for `libywmaa_aot_scripts.so` / `ywmaa_aot_scripts.dll` and registers its scripts. */
YAPI b8 yscript_aot_library_load(const char* bundle_dir, YSCRIPT_AOT_LIBRARY* out_lib);
/** @brief Unregisters and unloads a previously loaded AOT script library. Safe on zeroed structs. */
YAPI void yscript_aot_library_unload(YSCRIPT_AOT_LIBRARY* lib);
