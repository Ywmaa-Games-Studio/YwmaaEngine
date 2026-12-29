#pragma once
// Internal factory interface between engine/src/scripting/script_wasm.c and the
// vendored WAMR implementation in script_wasm/src/script_wasm_wamr.c.

#include "defines.h"
#include "scripting/script_wasm.h"

E_YSCRIPT_STATUS script_wasm_wamr_create_backend(
    YSCRIPT_RUNTIME* runtime,
    const SCRIPT_WASM_CONFIG* config,
    SCRIPT_BACKEND* out_vtable);

b8 script_wasm_wamr_module_memory_stats(
    void* module_impl,
    SCRIPT_WASM_MEMORY_STATS* out_stats);

u64 script_wasm_wamr_instance_last_fuel_used(void* instance_impl);
