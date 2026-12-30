#pragma once

#include "scripting/script_yscript.h"
#include "scripting/yscript_ir.h"

E_YSCRIPT_STATUS script_yscript_vm_create_backend(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, SCRIPT_BACKEND* out_vtable);
u64 script_yscript_vm_instance_last_fuel_used(const void* instance_impl);
u32 script_yscript_vm_instance_exec_trace(const void* instance_impl, u32* out_lines, u32 max_lines, u64* out_seq);
const YSCRIPT_IR* script_yscript_vm_module_ir(const void* module_impl);
