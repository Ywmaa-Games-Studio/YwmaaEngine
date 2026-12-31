#include "scripting/script_yscript.h"
#include "scripting/yscript_transpile.h"

#if !defined(YSCRIPT_YSCRIPT_ENABLED) || !YSCRIPT_YSCRIPT_ENABLED

b8 script_yscript_is_available(void) {
    return false;
}

E_YSCRIPT_STATUS script_yscript_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    (void)runtime;
    (void)config;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    return YSCRIPT_ERR_NOT_SUPPORTED;
}

u64 script_yscript_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    (void)runtime;
    (void)instance;
    return 0;
}

u32 script_yscript_instance_exec_trace(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32* out_lines, u32 max_lines, u64* out_seq) {
    (void)runtime;
    (void)instance;
    (void)out_lines;
    (void)max_lines;
    if (out_seq) *out_seq = 0;
    return 0;
}

const struct YSCRIPT_IR* script_yscript_module_ir(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    (void)runtime;
    (void)module;
    return 0;
}

char* script_yscript_format_source(const char* source, u64 length, const ALLOCATOR* alloc, u64* out_length) {
    (void)source;
    (void)length;
    (void)alloc;
    if (out_length) *out_length = 0;
    return 0;
}

b8 script_yscript_debug_set_enabled(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, b8 enabled) {
    (void)runtime; (void)instance; (void)enabled; return false;
}
b8 script_yscript_debug_set_breakpoints(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, const u32* lines, u32 count) {
    (void)runtime; (void)instance; (void)lines; (void)count; return false;
}
b8 script_yscript_debug_request_pause(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    (void)runtime; (void)instance; return false;
}
E_YSCRIPT_STATUS script_yscript_debug_resume(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, E_YSCRIPT_DEBUG_STEP mode) {
    (void)runtime; (void)instance; (void)mode; return YSCRIPT_ERR_NOT_SUPPORTED;
}
b8 script_yscript_debug_abort(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    (void)runtime; (void)instance; return false;
}
b8 script_yscript_debug_state_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_STATE* out_state) {
    (void)runtime; (void)instance; if (out_state) *out_state = (YSCRIPT_DEBUG_STATE){0}; return false;
}
u32 script_yscript_debug_callstack_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_FRAME* out_frames, u32 max_frames) {
    (void)runtime; (void)instance; (void)out_frames; (void)max_frames; return 0;
}
u32 script_yscript_debug_locals_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32 frame_depth, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    (void)runtime; (void)instance; (void)frame_depth; (void)out_vars; (void)max_vars; return 0;
}
u32 script_yscript_debug_globals_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    (void)runtime; (void)instance; (void)out_vars; (void)max_vars; return 0;
}
b8 script_yscript_debug_eval_watch(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32 frame_depth, const char* expr, char* out_value, u32 out_cap, char* out_type, u32 out_type_cap) {
    (void)runtime; (void)instance; (void)frame_depth; (void)expr; (void)out_value; (void)out_cap; (void)out_type; (void)out_type_cap; return false;
}

b8 yscript_transpiler_is_available(void) { return false; }
void yscript_transpile_make_symbol(const char* name_or_path, char out_symbol[64]) {
    (void)name_or_path;
    if (out_symbol) out_symbol[0] = '\0';
}
char* yscript_ir_emit_c99(const struct YSCRIPT_IR* ir, const YSCRIPT_TRANSPILE_OPTIONS* opts, const ALLOCATOR* alloc, u64* out_length, char* err_buf, u32 err_cap) {
    (void)ir; (void)opts; (void)alloc; (void)err_buf; (void)err_cap;
    if (out_length) *out_length = 0;
    return 0;
}
char* yscript_ir_emit_zig(const struct YSCRIPT_IR* ir, const YSCRIPT_TRANSPILE_OPTIONS* opts, const ALLOCATOR* alloc, u64* out_length, char* err_buf, u32 err_cap) {
    (void)ir; (void)opts; (void)alloc; (void)err_buf; (void)err_cap;
    if (out_length) *out_length = 0;
    return 0;
}
char* yscript_transpile_source(const char* source, u64 length, const YSCRIPT_TRANSPILE_OPTIONS* opts, const ALLOCATOR* alloc, u64* out_length, char* err_buf, u32 err_cap) {
    (void)source; (void)length; (void)opts; (void)alloc; (void)err_buf; (void)err_cap;
    if (out_length) *out_length = 0;
    return 0;
}
char* yscript_aot_emit_bundle(E_YSCRIPT_TRANSPILE_LANG lang, const YSCRIPT_AOT_BUNDLE_ENTRY* entries, const char* const* zig_import_names, u32 entry_count, const ALLOCATOR* alloc, u64* out_length, char* err_buf, u32 err_cap) {
    (void)lang; (void)entries; (void)zig_import_names; (void)entry_count; (void)alloc; (void)err_buf; (void)err_cap;
    if (out_length) *out_length = 0;
    return 0;
}

#else

#include "script_yscript_internal.h"
#include "scripting/yscript_analysis.h"
#include "yscript_ast.h"

// Ensures libscript_yscript.a pulls yscript_analysis.o and yscript_transpile.o into libengine.so so editor_lib/tests link cleanly.
YSCRIPT_DOC_ANALYSIS* (*const yscript_analysis_archive_anchor)(const char*, u64, const ALLOCATOR*) = yscript_analysis_create;
b8 (*const yscript_transpile_archive_anchor)(void) = yscript_transpiler_is_available;

b8 script_yscript_is_available(void) {
    return true;
}

E_YSCRIPT_STATUS script_yscript_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime) return YSCRIPT_ERR_INVALID_ARG;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    SCRIPT_BACKEND vtable = {0};
    E_YSCRIPT_STATUS st = script_yscript_vm_create_backend(runtime, config, &vtable);
    if (st != YSCRIPT_OK) return st;
    st = yscript_backend_register(runtime, &vtable, out_id);
    if (st != YSCRIPT_OK && vtable.shutdown) {
        vtable.shutdown(vtable.user_data);
    }
    return st;
}

u64 script_yscript_instance_last_fuel_used(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    if (!impl) return 0;
    return script_yscript_vm_instance_last_fuel_used(impl);
}

u32 script_yscript_instance_exec_trace(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32* out_lines, u32 max_lines, u64* out_seq) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    if (!impl) {
        if (out_seq) *out_seq = 0;
        return 0;
    }
    return script_yscript_vm_instance_exec_trace(impl, out_lines, max_lines, out_seq);
}

const struct YSCRIPT_IR* script_yscript_module_ir(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    void* impl = yscript_module_impl_get(runtime, module);
    if (!impl) return 0;
    return script_yscript_vm_module_ir(impl);
}

char* script_yscript_format_source(const char* source, u64 length, const ALLOCATOR* alloc, u64* out_length) {
    if (out_length) *out_length = 0;
    YSCRIPT_AST* ast = yscript_parse(source, length, alloc);
    if (!ast) return 0;
    char* formatted = yscript_ast_format(ast, alloc, out_length);
    yscript_ast_destroy(ast);
    return formatted;
}

b8 script_yscript_debug_set_enabled(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, b8 enabled) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_set_enabled(impl, enabled) : false;
}
b8 script_yscript_debug_set_breakpoints(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, const u32* lines, u32 count) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_set_breakpoints(impl, lines, count) : false;
}
b8 script_yscript_debug_request_pause(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_request_pause(impl) : false;
}
E_YSCRIPT_STATUS script_yscript_debug_resume(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, E_YSCRIPT_DEBUG_STEP mode) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_resume(impl, mode) : YSCRIPT_ERR_STALE_HANDLE;
}
b8 script_yscript_debug_abort(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_abort(impl) : false;
}
b8 script_yscript_debug_state_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_STATE* out_state) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    if (!impl) { if (out_state) *out_state = (YSCRIPT_DEBUG_STATE){0}; return false; }
    return script_yscript_vm_debug_state_get(impl, out_state);
}
u32 script_yscript_debug_callstack_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_FRAME* out_frames, u32 max_frames) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_callstack_get(impl, out_frames, max_frames) : 0;
}
u32 script_yscript_debug_locals_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32 frame_depth, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_locals_get(impl, frame_depth, out_vars, max_vars) : 0;
}
u32 script_yscript_debug_globals_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_globals_get(impl, out_vars, max_vars) : 0;
}
b8 script_yscript_debug_eval_watch(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, u32 frame_depth, const char* expr, char* out_value, u32 out_cap, char* out_type, u32 out_type_cap) {
    void* impl = yscript_instance_impl_get(runtime, instance);
    return impl ? script_yscript_vm_debug_eval_watch(impl, frame_depth, expr, out_value, out_cap, out_type, out_type_cap) : false;
}

#endif
