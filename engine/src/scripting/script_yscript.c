#include "scripting/script_yscript.h"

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

#else

#include "script_yscript_internal.h"
#include "yscript_ast.h"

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

#endif
