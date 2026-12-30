#pragma once

#include "scripting/yscript_backend.h"
#include "scripting/yscript_ir.h"

typedef enum E_YSCRIPT_BC_OP {
    YBC_NOP = 0,
    YBC_CONST_BOOL,
    YBC_CONST_I32,
    YBC_CONST_I64,
    YBC_CONST_F32,
    YBC_CONST_F64,
    YBC_CONST_STRING,
    YBC_MOV,
    YBC_CAST,
    YBC_GLOBAL_GET,
    YBC_GLOBAL_SET,
    YBC_SELF_ENTITY,
    YBC_ADD,
    YBC_SUB,
    YBC_MUL,
    YBC_DIV,
    YBC_MOD,
    YBC_NEG,
    YBC_NOT,
    YBC_EQ,
    YBC_NE,
    YBC_LT,
    YBC_LE,
    YBC_GT,
    YBC_GE,
    YBC_AND,
    YBC_OR,
    YBC_MAKE_VEC2,
    YBC_MAKE_VEC3,
    YBC_MAKE_VEC4,
    YBC_MAKE_QUAT,
    YBC_MAKE_COLOR,
    YBC_FIELD_GET,
    YBC_FIELD_SET,
    YBC_ARRAY_NEW,
    YBC_ARRAY_GET,
    YBC_ARRAY_SET,
    YBC_ARRAY_LEN,
    YBC_ARRAY_PUSH,
    YBC_CALL_FUNC,
    YBC_CALL_HOST,
    // Terminators emitted directly as flat bytecode instructions:
    YBC_JUMP,
    YBC_BRANCH,
    YBC_RETURN,
    YBC_RETURN_VOID,
} E_YSCRIPT_BC_OP;

typedef struct YSCRIPT_BC_INST {
    u16 op;
    u16 type;
    u32 dst;
    u32 src_a;
    u32 src_b;
    u32 imm_u32;
    union {
        i64 i;
        f64 f;
    } imm;
    u32 line;
} YSCRIPT_BC_INST;

typedef struct YSCRIPT_BC_FUNC {
    u32 entry_pc;
    u32 reg_count;
    u32 param_start;
    u32 param_count;
    E_YSCRIPT_IR_TYPE return_type;
    i32 lifecycle_hook;
    b8 is_init;
} YSCRIPT_BC_FUNC;

typedef struct YSCRIPT_BC_MODULE {
    ALLOCATOR allocator;
    const YSCRIPT_IR* ir;

    YSCRIPT_BC_INST* code;
    u32 code_count;
    u32 code_cap;

    YSCRIPT_BC_FUNC* funcs;
    u32 func_count;

    i32 lifecycle_funcs[5];  // Index in funcs[] or -1.
    i32 init_func;           // Index in funcs[] or -1.
} YSCRIPT_BC_MODULE;

typedef struct YSCRIPT_VAL {
    u8 type;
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
} YSCRIPT_VAL;

typedef struct YSCRIPT_VM_STR {
    char* data;
    u32 len;
    u32 cap;
} YSCRIPT_VM_STR;

typedef struct YSCRIPT_VM_ARR {
    YSCRIPT_VAL* items;
    u32 count;
    u32 cap;
} YSCRIPT_VM_ARR;

#define YSCRIPT_EXEC_TRACE_MAX 64U

typedef struct YSCRIPT_VM_INSTANCE {
    ALLOCATOR base_alloc;
    const YSCRIPT_BC_MODULE* bc;
    ENTITY_HANDLE entity;

    u64 memory_cap_bytes;
    u64 memory_used_bytes;
    u64 memory_peak_bytes;
    u64 default_tick_fuel;
    u32 max_call_depth;
    u64 last_fuel_used;
    b8 initialized;

    u32 exec_trace_lines[YSCRIPT_EXEC_TRACE_MAX];
    u32 exec_trace_count;
    u32 exec_last_line;
    u64 exec_call_seq;

    YSCRIPT_VAL* globals;
    u32 global_count;

    // Persistent strings owned by globals (one slot per global).
    YSCRIPT_VM_STR* global_strings;
    // Transient strings/arrays allocated during a call (cleared when top-level exec ends).
    YSCRIPT_VM_STR* temp_strings;
    u32 temp_str_count;
    u32 temp_str_cap;

    YSCRIPT_VM_ARR* temp_arrays;
    u32 temp_arr_count;
    u32 temp_arr_cap;

    // Persistent arrays owned by globals (indexed by global index when type == ARRAY).
    YSCRIPT_VM_ARR* global_arrays;
} YSCRIPT_VM_INSTANCE;

YSCRIPT_BC_MODULE* yscript_vm_compile(const YSCRIPT_IR* ir, const ALLOCATOR* alloc);
void yscript_vm_module_destroy(YSCRIPT_BC_MODULE* bc);

YSCRIPT_VM_INSTANCE* yscript_vm_instance_create(
    const YSCRIPT_BC_MODULE* bc,
    const ALLOCATOR* alloc,
    ENTITY_HANDLE entity,
    u64 memory_cap_bytes,
    u64 default_tick_fuel,
    u32 max_call_depth);
void yscript_vm_instance_destroy(YSCRIPT_VM_INSTANCE* inst);

const char* yscript_vm_val_cstr(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_VAL v, u32* out_len);
b8 yscript_vm_global_set_string(YSCRIPT_VM_INSTANCE* inst, u32 global_idx, const char* text, u32 len);

E_YSCRIPT_STATUS yscript_vm_exec(
    YSCRIPT_VM_INSTANCE* inst,
    u32 func_idx,
    const YSCRIPT_VAL* args,
    u32 arg_count,
    const YSCRIPT_CALL_ARGS* call_args,
    YSCRIPT_VAL* out_ret);
