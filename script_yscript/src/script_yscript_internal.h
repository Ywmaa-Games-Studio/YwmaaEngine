#pragma once

#include "scripting/script_yscript.h"
#include "scripting/yscript_ir.h"

E_YSCRIPT_STATUS script_yscript_vm_create_backend(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, SCRIPT_BACKEND* out_vtable);
u64 script_yscript_vm_instance_last_fuel_used(const void* instance_impl);
u32 script_yscript_vm_instance_exec_trace(const void* instance_impl, u32* out_lines, u32 max_lines, u64* out_seq);
const YSCRIPT_IR* script_yscript_vm_module_ir(const void* module_impl);

b8 script_yscript_vm_debug_set_enabled(void* instance_impl, b8 enabled);
b8 script_yscript_vm_debug_set_breakpoints(void* instance_impl, const u32* lines, u32 count);
b8 script_yscript_vm_debug_request_pause(void* instance_impl);
E_YSCRIPT_STATUS script_yscript_vm_debug_resume(void* instance_impl, E_YSCRIPT_DEBUG_STEP mode);
b8 script_yscript_vm_debug_abort(void* instance_impl);
b8 script_yscript_vm_debug_state_get(const void* instance_impl, YSCRIPT_DEBUG_STATE* out_state);
u32 script_yscript_vm_debug_callstack_get(const void* instance_impl, YSCRIPT_DEBUG_FRAME* out_frames, u32 max_frames);
u32 script_yscript_vm_debug_locals_get(const void* instance_impl, u32 frame_depth, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars);
u32 script_yscript_vm_debug_globals_get(const void* instance_impl, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars);
b8 script_yscript_vm_debug_eval_watch(const void* instance_impl, u32 frame_depth, const char* expr, char* out_value, u32 out_cap, char* out_type, u32 out_type_cap);
