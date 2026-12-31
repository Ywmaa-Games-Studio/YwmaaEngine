#pragma once
// Flat structured CFG intermediate representation (YSCRIPT_IR) for YScript.
//
// Stored in contiguous allocator-backed index arrays (no Sea of Nodes) so it:
//   - maps 1-to-1 to AST nodes and source lines for breakpoints and live graph highlighting,
//   - compiles directly to the flat register bytecode VM for instant hot-reload in dev,
//   - lowers cleanly to C99 or Zig source in export builds (Step 7).

#include "defines.h"
#include "memory/allocator.h"

#define YSCRIPT_IR_NONE            0xFFFFFFFFU
#define YSCRIPT_IR_NAME_MAX        64U
#define YSCRIPT_IR_TOOLTIP_MAX     128U
#define YSCRIPT_IR_STRING_PROP_MAX 64U

typedef enum E_YSCRIPT_IR_TYPE {
    YSCRIPT_TYPE_VOID = 0,
    YSCRIPT_TYPE_BOOL,
    YSCRIPT_TYPE_I32,
    YSCRIPT_TYPE_I64,
    YSCRIPT_TYPE_F32,
    YSCRIPT_TYPE_F64,
    YSCRIPT_TYPE_VEC2,
    YSCRIPT_TYPE_VEC3,
    YSCRIPT_TYPE_VEC4,
    YSCRIPT_TYPE_QUAT,
    YSCRIPT_TYPE_COLOR,
    YSCRIPT_TYPE_STRING,
    YSCRIPT_TYPE_ENTITY,
    YSCRIPT_TYPE_NAME,
    YSCRIPT_TYPE_ARRAY,
    YSCRIPT_TYPE_COUNT
} E_YSCRIPT_IR_TYPE;

typedef enum E_YSCRIPT_IR_OP {
    YSCRIPT_OP_NOP = 0,
    // Constants & moves
    YSCRIPT_OP_CONST_BOOL,
    YSCRIPT_OP_CONST_I32,
    YSCRIPT_OP_CONST_I64,
    YSCRIPT_OP_CONST_F32,
    YSCRIPT_OP_CONST_F64,
    YSCRIPT_OP_CONST_STRING,
    YSCRIPT_OP_MOV,
    YSCRIPT_OP_CAST,
    // Globals & entity
    YSCRIPT_OP_GLOBAL_GET,
    YSCRIPT_OP_GLOBAL_SET,
    YSCRIPT_OP_SELF_ENTITY,
    // Arithmetic, logic & comparisons
    YSCRIPT_OP_ADD,
    YSCRIPT_OP_SUB,
    YSCRIPT_OP_MUL,
    YSCRIPT_OP_DIV,
    YSCRIPT_OP_MOD,
    YSCRIPT_OP_NEG,
    YSCRIPT_OP_NOT,
    YSCRIPT_OP_EQ,
    YSCRIPT_OP_NE,
    YSCRIPT_OP_LT,
    YSCRIPT_OP_LE,
    YSCRIPT_OP_GT,
    YSCRIPT_OP_GE,
    YSCRIPT_OP_AND,
    YSCRIPT_OP_OR,
    // Constructors & fields (src_a = arg_start, src_b = arg_count for MAKE_*)
    YSCRIPT_OP_MAKE_VEC2,
    YSCRIPT_OP_MAKE_VEC3,
    YSCRIPT_OP_MAKE_VEC4,
    YSCRIPT_OP_MAKE_QUAT,
    YSCRIPT_OP_MAKE_COLOR,
    YSCRIPT_OP_FIELD_GET,
    YSCRIPT_OP_FIELD_SET,
    // Arrays (src_a = arg_start, src_b = arg_count for ARRAY_NEW)
    YSCRIPT_OP_ARRAY_NEW,
    YSCRIPT_OP_ARRAY_GET,
    YSCRIPT_OP_ARRAY_SET,
    YSCRIPT_OP_ARRAY_LEN,
    YSCRIPT_OP_ARRAY_PUSH,
    // Calls (imm_u32 = func_idx / E_YSCRIPT_HOST_BUILTIN, src_a = arg_start, src_b = arg_count)
    YSCRIPT_OP_CALL_FUNC,
    YSCRIPT_OP_CALL_HOST,
    YSCRIPT_OP_COUNT
} E_YSCRIPT_IR_OP;

typedef enum E_YSCRIPT_IR_TERM {
    YSCRIPT_TERM_NONE = 0,
    YSCRIPT_TERM_JUMP,
    YSCRIPT_TERM_BRANCH,
    YSCRIPT_TERM_RETURN,
    YSCRIPT_TERM_RETURN_VOID,
} E_YSCRIPT_IR_TERM;

typedef enum E_YSCRIPT_HOST_BUILTIN {
    YSCRIPT_HOST_NONE = 0,
    // Logging
    YSCRIPT_HOST_PRINT,
    YSCRIPT_HOST_PRINT_INFO,
    YSCRIPT_HOST_PRINT_WARNING,
    YSCRIPT_HOST_PRINT_ERROR,
    YSCRIPT_HOST_PRINT_DEBUG,
    YSCRIPT_HOST_PRINT_TRACE,
    // Entity / tree
    YSCRIPT_HOST_ENTITY_IS_ALIVE,
    YSCRIPT_HOST_ENTITY_SPAWN,
    YSCRIPT_HOST_ENTITY_DESPAWN,
    YSCRIPT_HOST_ENTITY_FIND_BY_NAME,
    YSCRIPT_HOST_ENTITY_PARENT_SET,
    // Transforms
    YSCRIPT_HOST_POSITION_GET,
    YSCRIPT_HOST_POSITION_SET,
    YSCRIPT_HOST_TRANSLATE,
    YSCRIPT_HOST_ROTATION_GET,
    YSCRIPT_HOST_ROTATION_SET,
    YSCRIPT_HOST_ROTATE_AXIS_ANGLE,
    YSCRIPT_HOST_SCALE_GET,
    YSCRIPT_HOST_SCALE_SET,
    // Reflected component properties
    YSCRIPT_HOST_COMPONENT_HAS,
    YSCRIPT_HOST_PROPERTY_GET_F32,
    YSCRIPT_HOST_PROPERTY_SET_F32,
    YSCRIPT_HOST_PROPERTY_GET_I32,
    YSCRIPT_HOST_PROPERTY_SET_I32,
    YSCRIPT_HOST_PROPERTY_GET_BOOL,
    YSCRIPT_HOST_PROPERTY_SET_BOOL,
    YSCRIPT_HOST_PROPERTY_GET_VEC3,
    YSCRIPT_HOST_PROPERTY_SET_VEC3,
    // Input actions
    YSCRIPT_HOST_INPUT_ACTION_DOWN,
    YSCRIPT_HOST_INPUT_ACTION_JUST_PRESSED,
    YSCRIPT_HOST_INPUT_ACTION_JUST_RELEASED,
    YSCRIPT_HOST_INPUT_ACTION_VALUE,
    YSCRIPT_HOST_INPUT_ACTION_VECTOR2,
    // Physics
    YSCRIPT_HOST_PHYSICS_FORCE_ADD,
    YSCRIPT_HOST_PHYSICS_IMPULSE_ADD,
    YSCRIPT_HOST_PHYSICS_TORQUE_ADD,
    YSCRIPT_HOST_PHYSICS_VELOCITY_SET,
    // Audio
    YSCRIPT_HOST_AUDIO_PLAY,
    YSCRIPT_HOST_AUDIO_STOP,
    YSCRIPT_HOST_AUDIO_PAUSE,
    YSCRIPT_HOST_AUDIO_IS_PLAYING,
    // Events, log & error
    YSCRIPT_HOST_EVENT_EMIT,
    YSCRIPT_HOST_LOG,
    YSCRIPT_HOST_LAST_ERROR,
    // Math & utilities
    YSCRIPT_HOST_SIN,
    YSCRIPT_HOST_COS,
    YSCRIPT_HOST_TAN,
    YSCRIPT_HOST_SQRT,
    YSCRIPT_HOST_ABS,
    YSCRIPT_HOST_FLOOR,
    YSCRIPT_HOST_CEIL,
    YSCRIPT_HOST_MIN,
    YSCRIPT_HOST_MAX,
    YSCRIPT_HOST_CLAMP,
    YSCRIPT_HOST_LERP,
    YSCRIPT_HOST_DEG_TO_RAD,
    YSCRIPT_HOST_RAD_TO_DEG,
    YSCRIPT_HOST_VEC3_LENGTH,
    YSCRIPT_HOST_VEC3_NORMALIZE,
    YSCRIPT_HOST_VEC3_DOT,
    YSCRIPT_HOST_VEC3_CROSS,
    YSCRIPT_HOST_YNAME_HASH,
    YSCRIPT_HOST_LEN,
    YSCRIPT_HOST_PUSH,
    YSCRIPT_HOST_COUNT
} E_YSCRIPT_HOST_BUILTIN;

typedef struct YSCRIPT_IR_VALUE {
    b8 b;
    i64 i;
    f64 f;
    u64 u;
    f32 vec[4];
    char str[YSCRIPT_IR_STRING_PROP_MAX];
} YSCRIPT_IR_VALUE;

typedef struct YSCRIPT_IR_GLOBAL {
    char name[YSCRIPT_IR_NAME_MAX];
    char old_name[YSCRIPT_IR_NAME_MAX];
    char label[YSCRIPT_IR_NAME_MAX];
    char tooltip[YSCRIPT_IR_TOOLTIP_MAX];
    E_YSCRIPT_IR_TYPE type;
    b8 is_const;
    b8 hidden;
    b8 is_readonly;
    b8 has_default;
    u32 prop_flags;
    f64 min;
    f64 max;
    f64 step;
    YSCRIPT_IR_VALUE default_val;
    u32 ast_node;
    u32 line;
} YSCRIPT_IR_GLOBAL;

typedef struct YSCRIPT_IR_PARAM {
    char name[YSCRIPT_IR_NAME_MAX];
    E_YSCRIPT_IR_TYPE type;
    u32 reg;
} YSCRIPT_IR_PARAM;

typedef struct YSCRIPT_IR_LOCAL {
    char name[YSCRIPT_IR_NAME_MAX];
    E_YSCRIPT_IR_TYPE type;
    u32 reg;
    u32 decl_line;
    b8 is_const;
} YSCRIPT_IR_LOCAL;

typedef struct YSCRIPT_IR_INST {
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
    u32 ast_node;
} YSCRIPT_IR_INST;

typedef struct YSCRIPT_IR_BLOCK {
    u32 inst_start;
    u32 inst_count;
    u32 term;
    u32 cond_reg;
    u32 ret_reg;
    u32 succ_true;
    u32 succ_false;
    u32 line;
    u32 ast_node;
} YSCRIPT_IR_BLOCK;

typedef struct YSCRIPT_IR_FUNC {
    char name[YSCRIPT_IR_NAME_MAX];
    E_YSCRIPT_IR_TYPE return_type;
    u32 param_start;
    u32 param_count;
    u32 local_start;
    u32 local_count;
    u32 reg_count;
    u32 block_start;
    u32 block_count;
    i32 lifecycle_hook;  // -1 if not a lifecycle hook, else E_YSCRIPT_LIFECYCLE.
    b8 is_init;
    u32 ast_node;
    u32 line;
} YSCRIPT_IR_FUNC;

typedef struct YSCRIPT_IR_STRING {
    u32 offset;
    u32 length;
} YSCRIPT_IR_STRING;

typedef struct YSCRIPT_IR {
    ALLOCATOR allocator;

    YSCRIPT_IR_GLOBAL* globals;
    u32 global_count;
    u32 global_capacity;

    YSCRIPT_IR_FUNC* funcs;
    u32 func_count;
    u32 func_capacity;

    YSCRIPT_IR_PARAM* params;
    u32 param_count;
    u32 param_capacity;

    YSCRIPT_IR_LOCAL* locals;
    u32 local_count;
    u32 local_capacity;

    YSCRIPT_IR_BLOCK* blocks;
    u32 block_count;
    u32 block_capacity;

    YSCRIPT_IR_INST* insts;
    u32 inst_count;
    u32 inst_capacity;

    u32* arg_regs;
    u32 arg_count;
    u32 arg_capacity;

    YSCRIPT_IR_STRING* strings;
    u32 string_count;
    u32 string_capacity;

    char* string_data;
    u32 string_data_len;
    u32 string_data_cap;
} YSCRIPT_IR;

YAPI YSCRIPT_IR* yscript_ir_create(const ALLOCATOR* allocator);
YAPI void yscript_ir_destroy(YSCRIPT_IR* ir);

YAPI u32 yscript_ir_add_string(YSCRIPT_IR* ir, const char* text, u32 length);
YAPI const char* yscript_ir_string_get(const YSCRIPT_IR* ir, u32 string_id, u32* out_length);

YAPI u32 yscript_ir_add_global(YSCRIPT_IR* ir, const YSCRIPT_IR_GLOBAL* global);
YAPI u32 yscript_ir_add_func(YSCRIPT_IR* ir, const YSCRIPT_IR_FUNC* func);
YAPI u32 yscript_ir_add_param(YSCRIPT_IR* ir, const YSCRIPT_IR_PARAM* param);
YAPI u32 yscript_ir_add_local(YSCRIPT_IR* ir, const YSCRIPT_IR_LOCAL* local);
YAPI u32 yscript_ir_add_block(YSCRIPT_IR* ir, const YSCRIPT_IR_BLOCK* block);
YAPI u32 yscript_ir_add_inst(YSCRIPT_IR* ir, const YSCRIPT_IR_INST* inst);
YAPI u32 yscript_ir_add_arg_reg(YSCRIPT_IR* ir, u32 reg);

YAPI const char* yscript_ir_type_name(E_YSCRIPT_IR_TYPE type);
YAPI const char* yscript_ir_op_name(E_YSCRIPT_IR_OP op);
YAPI const char* yscript_host_builtin_name(E_YSCRIPT_HOST_BUILTIN builtin);

/** @brief Lightweight intra-block constant folding pass. */
YAPI u32 yscript_ir_const_fold(YSCRIPT_IR* ir);

/** @brief Removes unreachable blocks (per function) and dead pure instructions. */
YAPI u32 yscript_ir_dce(YSCRIPT_IR* ir);

/** @brief Validates CFG, register bounds, call targets, and instruction invariants. */
YAPI b8 yscript_ir_validate(const YSCRIPT_IR* ir, char* err_buf, u32 err_cap);

/** @brief Writes a deterministic human-readable IR listing (free with allocator_free or yfree if default heap). */
YAPI char* yscript_ir_dump(const YSCRIPT_IR* ir, const ALLOCATOR* allocator, u64* out_length);
