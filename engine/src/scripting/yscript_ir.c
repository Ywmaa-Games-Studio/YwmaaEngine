#if !defined(YSCRIPT_YSCRIPT_ENABLED) || !YSCRIPT_YSCRIPT_ENABLED
typedef int yscript_ir_disabled_tu_;
#else

#include "scripting/yscript_ir.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static b8 grow_buf(const ALLOCATOR* alloc, void** ptr, u32* cap, u64 elem_size, u64 elem_align, u32 needed) {
    if (needed <= *cap) return true;
    u32 new_cap = *cap ? (*cap * 2U) : 16U;
    while (new_cap < needed) {
        if (new_cap > 0x7FFFFFFFU) return false;
        new_cap *= 2U;
    }
    u64 old_bytes = (u64)(*cap) * elem_size;
    u64 new_bytes = (u64)new_cap * elem_size;
    void* next = allocator_reallocate(alloc, *ptr, old_bytes, new_bytes, elem_align, MEMORY_TAG_GAME);
    if (!next) return false;
    *ptr = next;
    *cap = new_cap;
    return true;
}

YSCRIPT_IR* yscript_ir_create(const ALLOCATOR* allocator) {
    ALLOCATOR alloc = allocator ? *allocator : allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_IR* ir = allocator_allocate(&alloc, sizeof(YSCRIPT_IR), _Alignof(YSCRIPT_IR), MEMORY_TAG_GAME);
    if (!ir) return 0;
    ir->allocator = alloc;
    return ir;
}

void yscript_ir_destroy(YSCRIPT_IR* ir) {
    if (!ir) return;
    ALLOCATOR alloc = ir->allocator;
    allocator_free(&alloc, ir->globals, (u64)ir->global_capacity * sizeof(YSCRIPT_IR_GLOBAL));
    allocator_free(&alloc, ir->funcs, (u64)ir->func_capacity * sizeof(YSCRIPT_IR_FUNC));
    allocator_free(&alloc, ir->params, (u64)ir->param_capacity * sizeof(YSCRIPT_IR_PARAM));
    allocator_free(&alloc, ir->locals, (u64)ir->local_capacity * sizeof(YSCRIPT_IR_LOCAL));
    allocator_free(&alloc, ir->blocks, (u64)ir->block_capacity * sizeof(YSCRIPT_IR_BLOCK));
    allocator_free(&alloc, ir->insts, (u64)ir->inst_capacity * sizeof(YSCRIPT_IR_INST));
    allocator_free(&alloc, ir->arg_regs, (u64)ir->arg_capacity * sizeof(u32));
    allocator_free(&alloc, ir->strings, (u64)ir->string_capacity * sizeof(YSCRIPT_IR_STRING));
    allocator_free(&alloc, ir->string_data, (u64)ir->string_data_cap);
    allocator_free(&alloc, ir, sizeof(YSCRIPT_IR));
}

u32 yscript_ir_add_string(YSCRIPT_IR* ir, const char* text, u32 length) {
    if (!ir) return YSCRIPT_IR_NONE;
    if (!text) length = 0;
    // Deduplicate identical strings for deterministic output.
    for (u32 i = 0; i < ir->string_count; ++i) {
        if (ir->strings[i].length == length) {
            if (length == 0 || memcmp(ir->string_data + ir->strings[i].offset, text, length) == 0) {
                return i;
            }
        }
    }
    if (!grow_buf(&ir->allocator, (void**)&ir->string_data, &ir->string_data_cap, 1, 1, ir->string_data_len + length + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    if (!grow_buf(&ir->allocator, (void**)&ir->strings, &ir->string_capacity, sizeof(YSCRIPT_IR_STRING), _Alignof(YSCRIPT_IR_STRING), ir->string_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 offset = ir->string_data_len;
    if (length > 0) memcpy(ir->string_data + offset, text, length);
    ir->string_data[offset + length] = '\0';
    ir->string_data_len += length + 1U;
    u32 id = ir->string_count++;
    ir->strings[id] = (YSCRIPT_IR_STRING){.offset = offset, .length = length};
    return id;
}

const char* yscript_ir_string_get(const YSCRIPT_IR* ir, u32 string_id, u32* out_length) {
    if (!ir || string_id >= ir->string_count) {
        if (out_length) *out_length = 0;
        return 0;
    }
    if (out_length) *out_length = ir->strings[string_id].length;
    return ir->string_data + ir->strings[string_id].offset;
}

u32 yscript_ir_add_global(YSCRIPT_IR* ir, const YSCRIPT_IR_GLOBAL* global) {
    if (!ir || !global) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->globals, &ir->global_capacity, sizeof(YSCRIPT_IR_GLOBAL), _Alignof(YSCRIPT_IR_GLOBAL), ir->global_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->global_count++;
    ir->globals[id] = *global;
    return id;
}

u32 yscript_ir_add_func(YSCRIPT_IR* ir, const YSCRIPT_IR_FUNC* func) {
    if (!ir || !func) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->funcs, &ir->func_capacity, sizeof(YSCRIPT_IR_FUNC), _Alignof(YSCRIPT_IR_FUNC), ir->func_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->func_count++;
    ir->funcs[id] = *func;
    return id;
}

u32 yscript_ir_add_param(YSCRIPT_IR* ir, const YSCRIPT_IR_PARAM* param) {
    if (!ir || !param) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->params, &ir->param_capacity, sizeof(YSCRIPT_IR_PARAM), _Alignof(YSCRIPT_IR_PARAM), ir->param_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->param_count++;
    ir->params[id] = *param;
    return id;
}

u32 yscript_ir_add_local(YSCRIPT_IR* ir, const YSCRIPT_IR_LOCAL* local) {
    if (!ir || !local) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->locals, &ir->local_capacity, sizeof(YSCRIPT_IR_LOCAL), _Alignof(YSCRIPT_IR_LOCAL), ir->local_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->local_count++;
    ir->locals[id] = *local;
    return id;
}

u32 yscript_ir_add_block(YSCRIPT_IR* ir, const YSCRIPT_IR_BLOCK* block) {
    if (!ir || !block) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->blocks, &ir->block_capacity, sizeof(YSCRIPT_IR_BLOCK), _Alignof(YSCRIPT_IR_BLOCK), ir->block_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->block_count++;
    ir->blocks[id] = *block;
    return id;
}

u32 yscript_ir_add_inst(YSCRIPT_IR* ir, const YSCRIPT_IR_INST* inst) {
    if (!ir || !inst) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->insts, &ir->inst_capacity, sizeof(YSCRIPT_IR_INST), _Alignof(YSCRIPT_IR_INST), ir->inst_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->inst_count++;
    ir->insts[id] = *inst;
    return id;
}

u32 yscript_ir_add_arg_reg(YSCRIPT_IR* ir, u32 reg) {
    if (!ir) return YSCRIPT_IR_NONE;
    if (!grow_buf(&ir->allocator, (void**)&ir->arg_regs, &ir->arg_capacity, sizeof(u32), _Alignof(u32), ir->arg_count + 1U)) {
        return YSCRIPT_IR_NONE;
    }
    u32 id = ir->arg_count++;
    ir->arg_regs[id] = reg;
    return id;
}

const char* yscript_ir_type_name(E_YSCRIPT_IR_TYPE type) {
    switch (type) {
        case YSCRIPT_TYPE_VOID: return "void";
        case YSCRIPT_TYPE_BOOL: return "bool";
        case YSCRIPT_TYPE_I32: return "int";
        case YSCRIPT_TYPE_I64: return "int64";
        case YSCRIPT_TYPE_F32: return "float";
        case YSCRIPT_TYPE_F64: return "float64";
        case YSCRIPT_TYPE_VEC2: return "Vector2";
        case YSCRIPT_TYPE_VEC3: return "Vector3";
        case YSCRIPT_TYPE_VEC4: return "Vector4";
        case YSCRIPT_TYPE_QUAT: return "Quat";
        case YSCRIPT_TYPE_COLOR: return "Color";
        case YSCRIPT_TYPE_STRING: return "string";
        case YSCRIPT_TYPE_ENTITY: return "Entity";
        case YSCRIPT_TYPE_NAME: return "Name";
        case YSCRIPT_TYPE_ARRAY: return "Array";
        default: return "unknown";
    }
}

const char* yscript_ir_op_name(E_YSCRIPT_IR_OP op) {
    switch (op) {
        case YSCRIPT_OP_NOP: return "nop";
        case YSCRIPT_OP_CONST_BOOL: return "const_bool";
        case YSCRIPT_OP_CONST_I32: return "const_i32";
        case YSCRIPT_OP_CONST_I64: return "const_i64";
        case YSCRIPT_OP_CONST_F32: return "const_f32";
        case YSCRIPT_OP_CONST_F64: return "const_f64";
        case YSCRIPT_OP_CONST_STRING: return "const_str";
        case YSCRIPT_OP_MOV: return "mov";
        case YSCRIPT_OP_CAST: return "cast";
        case YSCRIPT_OP_GLOBAL_GET: return "global_get";
        case YSCRIPT_OP_GLOBAL_SET: return "global_set";
        case YSCRIPT_OP_SELF_ENTITY: return "self_entity";
        case YSCRIPT_OP_ADD: return "add";
        case YSCRIPT_OP_SUB: return "sub";
        case YSCRIPT_OP_MUL: return "mul";
        case YSCRIPT_OP_DIV: return "div";
        case YSCRIPT_OP_MOD: return "mod";
        case YSCRIPT_OP_NEG: return "neg";
        case YSCRIPT_OP_NOT: return "not";
        case YSCRIPT_OP_EQ: return "eq";
        case YSCRIPT_OP_NE: return "ne";
        case YSCRIPT_OP_LT: return "lt";
        case YSCRIPT_OP_LE: return "le";
        case YSCRIPT_OP_GT: return "gt";
        case YSCRIPT_OP_GE: return "ge";
        case YSCRIPT_OP_AND: return "and";
        case YSCRIPT_OP_OR: return "or";
        case YSCRIPT_OP_MAKE_VEC2: return "make_vec2";
        case YSCRIPT_OP_MAKE_VEC3: return "make_vec3";
        case YSCRIPT_OP_MAKE_VEC4: return "make_vec4";
        case YSCRIPT_OP_MAKE_QUAT: return "make_quat";
        case YSCRIPT_OP_MAKE_COLOR: return "make_color";
        case YSCRIPT_OP_FIELD_GET: return "field_get";
        case YSCRIPT_OP_FIELD_SET: return "field_set";
        case YSCRIPT_OP_ARRAY_NEW: return "array_new";
        case YSCRIPT_OP_ARRAY_GET: return "array_get";
        case YSCRIPT_OP_ARRAY_SET: return "array_set";
        case YSCRIPT_OP_ARRAY_LEN: return "array_len";
        case YSCRIPT_OP_ARRAY_PUSH: return "array_push";
        case YSCRIPT_OP_CALL_FUNC: return "call_func";
        case YSCRIPT_OP_CALL_HOST: return "call_host";
        default: return "invalid";
    }
}

const char* yscript_host_builtin_name(E_YSCRIPT_HOST_BUILTIN builtin) {
    switch (builtin) {
        case YSCRIPT_HOST_PRINT: return "print";
        case YSCRIPT_HOST_PRINT_INFO: return "print_info";
        case YSCRIPT_HOST_PRINT_WARNING: return "print_warning";
        case YSCRIPT_HOST_PRINT_ERROR: return "print_error";
        case YSCRIPT_HOST_PRINT_DEBUG: return "print_debug";
        case YSCRIPT_HOST_PRINT_TRACE: return "print_trace";
        case YSCRIPT_HOST_ENTITY_IS_ALIVE: return "Entity.is_alive";
        case YSCRIPT_HOST_ENTITY_SPAWN: return "Entity.spawn";
        case YSCRIPT_HOST_ENTITY_DESPAWN: return "Entity.despawn";
        case YSCRIPT_HOST_ENTITY_FIND_BY_NAME: return "Entity.find";
        case YSCRIPT_HOST_ENTITY_PARENT_SET: return "Entity.set_parent";
        case YSCRIPT_HOST_POSITION_GET: return "get_position";
        case YSCRIPT_HOST_POSITION_SET: return "set_position";
        case YSCRIPT_HOST_TRANSLATE: return "translate";
        case YSCRIPT_HOST_ROTATION_GET: return "get_rotation";
        case YSCRIPT_HOST_ROTATION_SET: return "set_rotation";
        case YSCRIPT_HOST_ROTATE_AXIS_ANGLE: return "rotate_axis_angle";
        case YSCRIPT_HOST_SCALE_GET: return "get_scale";
        case YSCRIPT_HOST_SCALE_SET: return "set_scale";
        case YSCRIPT_HOST_COMPONENT_HAS: return "has_component";
        case YSCRIPT_HOST_PROPERTY_GET_F32: return "get_property_float";
        case YSCRIPT_HOST_PROPERTY_SET_F32: return "set_property_float";
        case YSCRIPT_HOST_PROPERTY_GET_I32: return "get_property_int";
        case YSCRIPT_HOST_PROPERTY_SET_I32: return "set_property_int";
        case YSCRIPT_HOST_PROPERTY_GET_BOOL: return "get_property_bool";
        case YSCRIPT_HOST_PROPERTY_SET_BOOL: return "set_property_bool";
        case YSCRIPT_HOST_PROPERTY_GET_VEC3: return "get_property_vec3";
        case YSCRIPT_HOST_PROPERTY_SET_VEC3: return "set_property_vec3";
        case YSCRIPT_HOST_INPUT_ACTION_DOWN: return "Input.action_down";
        case YSCRIPT_HOST_INPUT_ACTION_JUST_PRESSED: return "Input.action_just_pressed";
        case YSCRIPT_HOST_INPUT_ACTION_JUST_RELEASED: return "Input.action_just_released";
        case YSCRIPT_HOST_INPUT_ACTION_VALUE: return "Input.action_value";
        case YSCRIPT_HOST_INPUT_ACTION_VECTOR2: return "Input.action_vector2";
        case YSCRIPT_HOST_PHYSICS_FORCE_ADD: return "Physics.add_force";
        case YSCRIPT_HOST_PHYSICS_IMPULSE_ADD: return "Physics.add_impulse";
        case YSCRIPT_HOST_PHYSICS_TORQUE_ADD: return "Physics.add_torque";
        case YSCRIPT_HOST_PHYSICS_VELOCITY_SET: return "Physics.set_velocity";
        case YSCRIPT_HOST_AUDIO_PLAY: return "Audio.play";
        case YSCRIPT_HOST_AUDIO_STOP: return "Audio.stop";
        case YSCRIPT_HOST_AUDIO_PAUSE: return "Audio.pause";
        case YSCRIPT_HOST_AUDIO_IS_PLAYING: return "Audio.is_playing";
        case YSCRIPT_HOST_EVENT_EMIT: return "Events.emit";
        case YSCRIPT_HOST_LOG: return "log";
        case YSCRIPT_HOST_LAST_ERROR: return "last_error";
        case YSCRIPT_HOST_SIN: return "sin";
        case YSCRIPT_HOST_COS: return "cos";
        case YSCRIPT_HOST_TAN: return "tan";
        case YSCRIPT_HOST_SQRT: return "sqrt";
        case YSCRIPT_HOST_ABS: return "abs";
        case YSCRIPT_HOST_FLOOR: return "floor";
        case YSCRIPT_HOST_CEIL: return "ceil";
        case YSCRIPT_HOST_MIN: return "min";
        case YSCRIPT_HOST_MAX: return "max";
        case YSCRIPT_HOST_CLAMP: return "clamp";
        case YSCRIPT_HOST_LERP: return "lerp";
        case YSCRIPT_HOST_DEG_TO_RAD: return "deg_to_rad";
        case YSCRIPT_HOST_RAD_TO_DEG: return "rad_to_deg";
        case YSCRIPT_HOST_VEC3_LENGTH: return "vec3_length";
        case YSCRIPT_HOST_VEC3_NORMALIZE: return "vec3_normalize";
        case YSCRIPT_HOST_VEC3_DOT: return "vec3_dot";
        case YSCRIPT_HOST_VEC3_CROSS: return "vec3_cross";
        case YSCRIPT_HOST_YNAME_HASH: return "Name";
        case YSCRIPT_HOST_LEN: return "len";
        case YSCRIPT_HOST_PUSH: return "push";
        default: return "none";
    }
}

// ---- Lightweight intra-block constant folding ----

typedef struct FOLD_SLOT {
    u8 kind;  // 0=unknown, 1=bool, 2=i32, 3=i64, 4=f32, 5=f64
    i64 i;
    f64 f;
} FOLD_SLOT;

static b8 is_float_kind(u8 kind) { return kind == 4 || kind == 5; }
static b8 is_int_kind(u8 kind) { return kind == 2 || kind == 3; }

static b8 is_pure_inst(E_YSCRIPT_IR_OP op) {
    switch (op) {
        case YSCRIPT_OP_GLOBAL_SET:
        case YSCRIPT_OP_FIELD_SET:
        case YSCRIPT_OP_ARRAY_SET:
        case YSCRIPT_OP_ARRAY_PUSH:
        case YSCRIPT_OP_ARRAY_GET:  // Can trap on out-of-bounds index.
        case YSCRIPT_OP_DIV:        // Can trap on division by zero.
        case YSCRIPT_OP_MOD:        // Can trap on modulo by zero.
        case YSCRIPT_OP_CALL_FUNC:
        case YSCRIPT_OP_CALL_HOST:
            return false;
        default:
            return true;
    }
}

u32 yscript_ir_const_fold(YSCRIPT_IR* ir) {
    if (!ir) return 0;
    u32 folded = 0;
    u32 max_regs = 0;
    for (u32 f = 0; f < ir->func_count; ++f) {
        if (ir->funcs[f].reg_count > max_regs) max_regs = ir->funcs[f].reg_count;
    }
    if (max_regs == 0) return 0;

    FOLD_SLOT* slots = allocator_allocate(&ir->allocator, (u64)max_regs * sizeof(FOLD_SLOT), _Alignof(FOLD_SLOT), MEMORY_TAG_GAME);
    if (!slots) return 0;

    // Count writes per register within each function so multi-assigned loop/branch vars aren't wrongly folded across stores.
    u32* write_counts = allocator_allocate(&ir->allocator, (u64)max_regs * sizeof(u32), _Alignof(u32), MEMORY_TAG_GAME);
    if (!write_counts) {
        allocator_free(&ir->allocator, slots, (u64)max_regs * sizeof(FOLD_SLOT));
        return 0;
    }

    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        if (fn->reg_count == 0) continue;
        memset(write_counts, 0, (size_t)fn->reg_count * sizeof(u32));
        for (u32 p = 0; p < fn->param_count; ++p) {
            u32 r = ir->params[fn->param_start + p].reg;
            if (r < fn->reg_count) ++write_counts[r];
        }
        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->dst != YSCRIPT_IR_NONE && ins->dst < fn->reg_count &&
                    ins->op != YSCRIPT_OP_GLOBAL_SET && ins->op != YSCRIPT_OP_ARRAY_SET && ins->op != YSCRIPT_OP_ARRAY_PUSH) {
                    ++write_counts[ins->dst];
                }
            }
        }

        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
            memset(slots, 0, (size_t)fn->reg_count * sizeof(FOLD_SLOT));
            for (u32 k = 0; k < blk->inst_count; ++k) {
                YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_GLOBAL_SET || ins->op == YSCRIPT_OP_FIELD_SET || ins->op == YSCRIPT_OP_ARRAY_SET || ins->op == YSCRIPT_OP_ARRAY_PUSH) {
                    if (ins->op == YSCRIPT_OP_FIELD_SET && ins->dst < fn->reg_count) slots[ins->dst].kind = 0;
                    continue;
                }
                b8 single_write = (ins->dst != YSCRIPT_IR_NONE && ins->dst < fn->reg_count && write_counts[ins->dst] == 1U);
                if (ins->dst != YSCRIPT_IR_NONE && ins->dst < fn->reg_count) {
                    slots[ins->dst].kind = 0;
                }

                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CONST_BOOL:
                        if (single_write) { slots[ins->dst] = (FOLD_SLOT){.kind = 1, .i = ins->imm.i ? 1 : 0}; }
                        break;
                    case YSCRIPT_OP_CONST_I32:
                        if (single_write) { slots[ins->dst] = (FOLD_SLOT){.kind = 2, .i = (i32)ins->imm.i}; }
                        break;
                    case YSCRIPT_OP_CONST_I64:
                        if (single_write) { slots[ins->dst] = (FOLD_SLOT){.kind = 3, .i = ins->imm.i}; }
                        break;
                    case YSCRIPT_OP_CONST_F32:
                        if (single_write) { slots[ins->dst] = (FOLD_SLOT){.kind = 4, .f = (f32)ins->imm.f}; }
                        break;
                    case YSCRIPT_OP_CONST_F64:
                        if (single_write) { slots[ins->dst] = (FOLD_SLOT){.kind = 5, .f = ins->imm.f}; }
                        break;
                    case YSCRIPT_OP_NEG:
                        if (single_write && ins->src_a < fn->reg_count) {
                            FOLD_SLOT a = slots[ins->src_a];
                            if (is_int_kind(a.kind) && a.i != INT64_MIN) {
                                i64 res = -a.i;
                                ins->op = (u16)(a.kind == 2 ? YSCRIPT_OP_CONST_I32 : YSCRIPT_OP_CONST_I64);
                                ins->type = (u16)(a.kind == 2 ? YSCRIPT_TYPE_I32 : YSCRIPT_TYPE_I64);
                                ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                                ins->imm.i = res;
                                slots[ins->dst] = (FOLD_SLOT){.kind = a.kind, .i = res};
                                ++folded;
                            } else if (is_float_kind(a.kind)) {
                                f64 res = (a.kind == 4) ? (f64)(-(f32)a.f) : -a.f;
                                ins->op = (u16)(a.kind == 4 ? YSCRIPT_OP_CONST_F32 : YSCRIPT_OP_CONST_F64);
                                ins->type = (u16)(a.kind == 4 ? YSCRIPT_TYPE_F32 : YSCRIPT_TYPE_F64);
                                ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                                ins->imm.f = res;
                                slots[ins->dst] = (FOLD_SLOT){.kind = a.kind, .f = res};
                                ++folded;
                            }
                        }
                        break;
                    case YSCRIPT_OP_NOT:
                        if (single_write && ins->src_a < fn->reg_count && slots[ins->src_a].kind == 1) {
                            i64 res = slots[ins->src_a].i ? 0 : 1;
                            ins->op = YSCRIPT_OP_CONST_BOOL;
                            ins->type = YSCRIPT_TYPE_BOOL;
                            ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                            ins->imm.i = res;
                            slots[ins->dst] = (FOLD_SLOT){.kind = 1, .i = res};
                            ++folded;
                        }
                        break;
                    case YSCRIPT_OP_ADD:
                    case YSCRIPT_OP_SUB:
                    case YSCRIPT_OP_MUL:
                    case YSCRIPT_OP_DIV:
                        if (single_write && ins->src_a < fn->reg_count && ins->src_b < fn->reg_count) {
                            FOLD_SLOT a = slots[ins->src_a];
                            FOLD_SLOT bslot = slots[ins->src_b];
                            if (is_int_kind(a.kind) && is_int_kind(bslot.kind)) {
                                if (ins->op == YSCRIPT_OP_DIV && bslot.i == 0) break;
                                if (ins->op == YSCRIPT_OP_DIV && a.i == INT64_MIN && bslot.i == -1) break;
                                i64 res = 0;
                                if (ins->op == YSCRIPT_OP_ADD) res = (i64)((u64)a.i + (u64)bslot.i);
                                else if (ins->op == YSCRIPT_OP_SUB) res = (i64)((u64)a.i - (u64)bslot.i);
                                else if (ins->op == YSCRIPT_OP_MUL) res = (i64)((u64)a.i * (u64)bslot.i);
                                else res = a.i / bslot.i;
                                b8 wide = (a.kind == 3 || bslot.kind == 3 || ins->type == YSCRIPT_TYPE_I64);
                                if (!wide) res = (i32)res;
                                ins->op = (u16)(wide ? YSCRIPT_OP_CONST_I64 : YSCRIPT_OP_CONST_I32);
                                ins->type = (u16)(wide ? YSCRIPT_TYPE_I64 : YSCRIPT_TYPE_I32);
                                ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                                ins->imm.i = res;
                                slots[ins->dst] = (FOLD_SLOT){.kind = wide ? 3 : 2, .i = res};
                                ++folded;
                            } else if ((is_float_kind(a.kind) || is_int_kind(a.kind)) &&
                                       (is_float_kind(bslot.kind) || is_int_kind(bslot.kind)) &&
                                       (is_float_kind(a.kind) || is_float_kind(bslot.kind))) {
                                f64 va = is_float_kind(a.kind) ? a.f : (f64)a.i;
                                f64 vb = is_float_kind(bslot.kind) ? bslot.f : (f64)bslot.i;
                                if (ins->op == YSCRIPT_OP_DIV && vb == 0.0) break;
                                f64 res = 0.0;
                                if (ins->op == YSCRIPT_OP_ADD) res = va + vb;
                                else if (ins->op == YSCRIPT_OP_SUB) res = va - vb;
                                else if (ins->op == YSCRIPT_OP_MUL) res = va * vb;
                                else res = va / vb;
                                b8 wide = (a.kind == 5 || bslot.kind == 5 || ins->type == YSCRIPT_TYPE_F64);
                                if (!wide) res = (f64)(f32)res;
                                ins->op = (u16)(wide ? YSCRIPT_OP_CONST_F64 : YSCRIPT_OP_CONST_F32);
                                ins->type = (u16)(wide ? YSCRIPT_TYPE_F64 : YSCRIPT_TYPE_F32);
                                ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                                ins->imm.f = res;
                                slots[ins->dst] = (FOLD_SLOT){.kind = wide ? 5 : 4, .f = res};
                                ++folded;
                            }
                        }
                        break;
                    default:
                        break;
                }
            }
        }
    }

    allocator_free(&ir->allocator, write_counts, (u64)max_regs * sizeof(u32));
    allocator_free(&ir->allocator, slots, (u64)max_regs * sizeof(FOLD_SLOT));
    return folded;
}

// ---- Dead code elimination (unreachable blocks + unused pure instructions) ----

static void mark_reg_used(u8* used, u32 reg_count, u32 reg) {
    if (reg != YSCRIPT_IR_NONE && reg < reg_count) used[reg] = 1;
}

u32 yscript_ir_dce(YSCRIPT_IR* ir) {
    if (!ir) return 0;
    u32 removed = 0;

    for (u32 f = 0; f < ir->func_count; ++f) {
        YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        if (fn->block_count == 0) continue;

        u32 bstart = fn->block_start;
        u32 bcount = fn->block_count;
        u8* reachable = allocator_allocate(&ir->allocator, bcount, 1, MEMORY_TAG_GAME);
        u32* stack = allocator_allocate(&ir->allocator, (u64)bcount * sizeof(u32), _Alignof(u32), MEMORY_TAG_GAME);
        if (!reachable || !stack) {
            allocator_free(&ir->allocator, reachable, bcount);
            allocator_free(&ir->allocator, stack, (u64)bcount * sizeof(u32));
            return removed;
        }
        u32 sp = 0;
        reachable[0] = 1;
        stack[sp++] = 0;
        while (sp > 0) {
            u32 rel = stack[--sp];
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bstart + rel];
            if (blk->term == YSCRIPT_TERM_JUMP) {
                if (blk->succ_true >= bstart && blk->succ_true < bstart + bcount) {
                    u32 t = blk->succ_true - bstart;
                    if (!reachable[t]) { reachable[t] = 1; stack[sp++] = t; }
                }
            } else if (blk->term == YSCRIPT_TERM_BRANCH) {
                if (blk->succ_true >= bstart && blk->succ_true < bstart + bcount) {
                    u32 t = blk->succ_true - bstart;
                    if (!reachable[t]) { reachable[t] = 1; stack[sp++] = t; }
                }
                if (blk->succ_false >= bstart && blk->succ_false < bstart + bcount) {
                    u32 fl = blk->succ_false - bstart;
                    if (!reachable[fl]) { reachable[fl] = 1; stack[sp++] = fl; }
                }
            }
        }
        for (u32 rel = 0; rel < bcount; ++rel) {
            if (!reachable[rel]) {
                YSCRIPT_IR_BLOCK* blk = &ir->blocks[bstart + rel];
                if (blk->inst_count > 0) {
                    removed += blk->inst_count;
                    blk->inst_count = 0;
                }
                if (blk->term != YSCRIPT_TERM_RETURN_VOID) {
                    blk->term = YSCRIPT_TERM_RETURN_VOID;
                    ++removed;
                }
            }
        }
        allocator_free(&ir->allocator, reachable, bcount);
        allocator_free(&ir->allocator, stack, (u64)bcount * sizeof(u32));

        // Remove dead pure instructions iteratively.
        if (fn->reg_count == 0) continue;
        u8* used = allocator_allocate(&ir->allocator, fn->reg_count, 1, MEMORY_TAG_GAME);
        if (!used) return removed;

        b8 changed = true;
        while (changed) {
            changed = false;
            memset(used, 0, fn->reg_count);
            for (u32 b = 0; b < bcount; ++b) {
                const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bstart + b];
                if (blk->term == YSCRIPT_TERM_BRANCH) mark_reg_used(used, fn->reg_count, blk->cond_reg);
                else if (blk->term == YSCRIPT_TERM_RETURN) mark_reg_used(used, fn->reg_count, blk->ret_reg);
                for (u32 k = 0; k < blk->inst_count; ++k) {
                    const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                    if (ins->op == YSCRIPT_OP_NOP) continue;
                    switch ((E_YSCRIPT_IR_OP)ins->op) {
                        case YSCRIPT_OP_MAKE_VEC2:
                        case YSCRIPT_OP_MAKE_VEC3:
                        case YSCRIPT_OP_MAKE_VEC4:
                        case YSCRIPT_OP_MAKE_QUAT:
                        case YSCRIPT_OP_MAKE_COLOR:
                        case YSCRIPT_OP_ARRAY_NEW:
                        case YSCRIPT_OP_CALL_FUNC:
                        case YSCRIPT_OP_CALL_HOST:
                            for (u32 a = 0; a < ins->src_b && ins->src_a + a < ir->arg_count; ++a) {
                                mark_reg_used(used, fn->reg_count, ir->arg_regs[ins->src_a + a]);
                            }
                            break;
                        case YSCRIPT_OP_ARRAY_SET:
                            mark_reg_used(used, fn->reg_count, ins->src_a);
                            mark_reg_used(used, fn->reg_count, ins->src_b);
                            mark_reg_used(used, fn->reg_count, ins->imm_u32);
                            break;
                        case YSCRIPT_OP_FIELD_SET:
                            mark_reg_used(used, fn->reg_count, ins->dst);
                            mark_reg_used(used, fn->reg_count, ins->src_a);
                            break;
                        default:
                            mark_reg_used(used, fn->reg_count, ins->src_a);
                            mark_reg_used(used, fn->reg_count, ins->src_b);
                            break;
                    }
                }
            }
            for (u32 b = 0; b < bcount; ++b) {
                const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bstart + b];
                for (u32 k = 0; k < blk->inst_count; ++k) {
                    YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                    if (ins->op == YSCRIPT_OP_NOP) continue;
                    if (is_pure_inst((E_YSCRIPT_IR_OP)ins->op) &&
                        ins->dst != YSCRIPT_IR_NONE && ins->dst < fn->reg_count && !used[ins->dst]) {
                        ins->op = YSCRIPT_OP_NOP;
                        ins->src_a = ins->src_b = YSCRIPT_IR_NONE;
                        ins->dst = YSCRIPT_IR_NONE;
                        ++removed;
                        changed = true;
                    }
                }
            }
        }
        allocator_free(&ir->allocator, used, fn->reg_count);
    }

    return removed;
}

// ---- Validation ----

static b8 ir_fail(char* err_buf, u32 err_cap, const char* msg, u32 func_idx, u32 block_idx) {
    if (err_buf && err_cap > 0) {
        snprintf(err_buf, err_cap, "IR invalid (func %u, block %u): %s", func_idx, block_idx, msg);
    }
    return false;
}

b8 yscript_ir_validate(const YSCRIPT_IR* ir, char* err_buf, u32 err_cap) {
    if (!ir) return ir_fail(err_buf, err_cap, "NULL IR", 0, 0);
    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        if (fn->param_start + fn->param_count > ir->param_count) {
            return ir_fail(err_buf, err_cap, "param range out of bounds", f, 0);
        }
        if (fn->block_count == 0 || fn->block_start + fn->block_count > ir->block_count) {
            return ir_fail(err_buf, err_cap, "block range out of bounds", f, 0);
        }
        for (u32 p = 0; p < fn->param_count; ++p) {
            if (ir->params[fn->param_start + p].reg >= fn->reg_count) {
                return ir_fail(err_buf, err_cap, "param register out of bounds", f, 0);
            }
        }
        if (fn->local_start + fn->local_count > ir->local_count) {
            return ir_fail(err_buf, err_cap, "local range out of bounds", f, 0);
        }
        for (u32 l = 0; l < fn->local_count; ++l) {
            if (ir->locals[fn->local_start + l].reg >= fn->reg_count) {
                return ir_fail(err_buf, err_cap, "local register out of bounds", f, 0);
            }
        }
        u32 bstart = fn->block_start;
        u32 bend = bstart + fn->block_count;
        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bstart + b];
            if (blk->inst_start + blk->inst_count > ir->inst_count) {
                return ir_fail(err_buf, err_cap, "inst range out of bounds", f, b);
            }
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op >= YSCRIPT_OP_COUNT) {
                    return ir_fail(err_buf, err_cap, "unknown opcode", f, b);
                }
                if (ins->op == YSCRIPT_OP_NOP) continue;
                if (ins->dst != YSCRIPT_IR_NONE && ins->dst >= fn->reg_count) {
                    return ir_fail(err_buf, err_cap, "dst register out of bounds", f, b);
                }
                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CONST_STRING:
                        if (ins->imm_u32 >= ir->string_count) return ir_fail(err_buf, err_cap, "string id out of bounds", f, b);
                        break;
                    case YSCRIPT_OP_GLOBAL_GET:
                    case YSCRIPT_OP_GLOBAL_SET:
                        if (ins->imm_u32 >= ir->global_count) return ir_fail(err_buf, err_cap, "global index out of bounds", f, b);
                        if (ins->op == YSCRIPT_OP_GLOBAL_SET && (ins->src_a == YSCRIPT_IR_NONE || ins->src_a >= fn->reg_count)) {
                            return ir_fail(err_buf, err_cap, "global_set src_a out of bounds", f, b);
                        }
                        break;
                    case YSCRIPT_OP_CALL_FUNC:
                        if (ins->imm_u32 >= ir->func_count) return ir_fail(err_buf, err_cap, "call_func target out of bounds", f, b);
                        if (ins->src_b > 0 && ins->src_a + ins->src_b > ir->arg_count) return ir_fail(err_buf, err_cap, "call_func args out of bounds", f, b);
                        break;
                    case YSCRIPT_OP_CALL_HOST:
                        if (ins->imm_u32 == YSCRIPT_HOST_NONE || ins->imm_u32 >= YSCRIPT_HOST_COUNT) return ir_fail(err_buf, err_cap, "call_host builtin invalid", f, b);
                        if (ins->src_b > 0 && ins->src_a + ins->src_b > ir->arg_count) return ir_fail(err_buf, err_cap, "call_host args out of bounds", f, b);
                        break;
                    case YSCRIPT_OP_MAKE_VEC2:
                    case YSCRIPT_OP_MAKE_VEC3:
                    case YSCRIPT_OP_MAKE_VEC4:
                    case YSCRIPT_OP_MAKE_QUAT:
                    case YSCRIPT_OP_MAKE_COLOR:
                    case YSCRIPT_OP_ARRAY_NEW:
                        if (ins->src_b > 0 && ins->src_a + ins->src_b > ir->arg_count) return ir_fail(err_buf, err_cap, "constructor args out of bounds", f, b);
                        break;
                    case YSCRIPT_OP_ARRAY_SET:
                        if (ins->src_a >= fn->reg_count || ins->src_b >= fn->reg_count || ins->imm_u32 >= fn->reg_count) {
                            return ir_fail(err_buf, err_cap, "array_set register out of bounds", f, b);
                        }
                        break;
                    case YSCRIPT_OP_FIELD_SET:
                        if (ins->dst >= fn->reg_count || ins->src_a >= fn->reg_count) {
                            return ir_fail(err_buf, err_cap, "field_set register out of bounds", f, b);
                        }
                        break;
                    default:
                        if (ins->src_a != YSCRIPT_IR_NONE && ins->src_a >= fn->reg_count) {
                            return ir_fail(err_buf, err_cap, "src_a register out of bounds", f, b);
                        }
                        if (ins->src_b != YSCRIPT_IR_NONE && ins->src_b >= fn->reg_count) {
                            return ir_fail(err_buf, err_cap, "src_b register out of bounds", f, b);
                        }
                        break;
                }
            }
            switch ((E_YSCRIPT_IR_TERM)blk->term) {
                case YSCRIPT_TERM_JUMP:
                    if (blk->succ_true < bstart || blk->succ_true >= bend) return ir_fail(err_buf, err_cap, "jump target out of bounds", f, b);
                    break;
                case YSCRIPT_TERM_BRANCH:
                    if (blk->cond_reg >= fn->reg_count) return ir_fail(err_buf, err_cap, "branch cond out of bounds", f, b);
                    if (blk->succ_true < bstart || blk->succ_true >= bend) return ir_fail(err_buf, err_cap, "branch true target out of bounds", f, b);
                    if (blk->succ_false < bstart || blk->succ_false >= bend) return ir_fail(err_buf, err_cap, "branch false target out of bounds", f, b);
                    break;
                case YSCRIPT_TERM_RETURN:
                    if (blk->ret_reg >= fn->reg_count) return ir_fail(err_buf, err_cap, "return reg out of bounds", f, b);
                    break;
                case YSCRIPT_TERM_RETURN_VOID:
                    break;
                default:
                    return ir_fail(err_buf, err_cap, "missing block terminator", f, b);
            }
        }
    }
    return true;
}

// ---- Deterministic dump ----

typedef struct IR_STRBUF {
    ALLOCATOR alloc;
    char* data;
    u32 len;
    u32 cap;
} IR_STRBUF;

static void sb_append(IR_STRBUF* sb, const char* text, u32 len) {
    if (len == 0) return;
    if (!grow_buf(&sb->alloc, (void**)&sb->data, &sb->cap, 1, 1, sb->len + len + 1U)) return;
    memcpy(sb->data + sb->len, text, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

static void sb_printf(IR_STRBUF* sb, const char* fmt, ...) {
    char tmp[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    if (n > 0) {
        u32 len = (u32)n;
        if (len >= sizeof(tmp)) len = (u32)sizeof(tmp) - 1U;
        sb_append(sb, tmp, len);
    }
}

char* yscript_ir_dump(const YSCRIPT_IR* ir, const ALLOCATOR* allocator, u64* out_length) {
    if (!ir) {
        if (out_length) *out_length = 0;
        return 0;
    }
    IR_STRBUF sb = {.alloc = allocator ? *allocator : ir->allocator};
    sb_printf(&sb, "; YSCRIPT_IR globals=%u funcs=%u\n", ir->global_count, ir->func_count);
    for (u32 g = 0; g < ir->global_count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
        sb_printf(&sb, "%s g%u %s: %s\n", gl->is_const ? "const" : "var", g, gl->name, yscript_ir_type_name(gl->type));
    }
    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        sb_printf(&sb, "\nfunc %s(", fn->name);
        for (u32 p = 0; p < fn->param_count; ++p) {
            const YSCRIPT_IR_PARAM* pr = &ir->params[fn->param_start + p];
            sb_printf(&sb, "%s%s: %s = r%u", p ? ", " : "", pr->name, yscript_ir_type_name(pr->type), pr->reg);
        }
        sb_printf(&sb, ") -> %s ; regs=%u\n", yscript_ir_type_name(fn->return_type), fn->reg_count);
        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
            sb_printf(&sb, "  b%u:\n", b);
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_NOP) continue;
                sb_printf(&sb, "    ");
                if (ins->dst != YSCRIPT_IR_NONE) sb_printf(&sb, "r%u = ", ins->dst);
                sb_printf(&sb, "%s", yscript_ir_op_name((E_YSCRIPT_IR_OP)ins->op));
                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CONST_BOOL: sb_printf(&sb, " %s", ins->imm.i ? "true" : "false"); break;
                    case YSCRIPT_OP_CONST_I32:
                    case YSCRIPT_OP_CONST_I64: sb_printf(&sb, " %lld", (long long)ins->imm.i); break;
                    case YSCRIPT_OP_CONST_F32:
                    case YSCRIPT_OP_CONST_F64: sb_printf(&sb, " %.6g", ins->imm.f); break;
                    case YSCRIPT_OP_CONST_STRING: sb_printf(&sb, " s%u", ins->imm_u32); break;
                    case YSCRIPT_OP_GLOBAL_GET: sb_printf(&sb, " g%u", ins->imm_u32); break;
                    case YSCRIPT_OP_GLOBAL_SET: sb_printf(&sb, " g%u, r%u", ins->imm_u32, ins->src_a); break;
                    case YSCRIPT_OP_CALL_FUNC: sb_printf(&sb, " %s", ir->funcs[ins->imm_u32].name); break;
                    case YSCRIPT_OP_CALL_HOST: sb_printf(&sb, " %s", yscript_host_builtin_name((E_YSCRIPT_HOST_BUILTIN)ins->imm_u32)); break;
                    case YSCRIPT_OP_FIELD_GET: sb_printf(&sb, " r%u.%u", ins->src_a, ins->imm_u32); break;
                    case YSCRIPT_OP_FIELD_SET: sb_printf(&sb, " .%u = r%u", ins->imm_u32, ins->src_a); break;
                    case YSCRIPT_OP_ARRAY_SET: sb_printf(&sb, " r%u[r%u] = r%u", ins->src_a, ins->src_b, ins->imm_u32); break;
                    default:
                        if (ins->src_a != YSCRIPT_IR_NONE) sb_printf(&sb, " r%u", ins->src_a);
                        if (ins->src_b != YSCRIPT_IR_NONE) sb_printf(&sb, ", r%u", ins->src_b);
                        break;
                }
                sb_printf(&sb, "\n");
            }
            switch ((E_YSCRIPT_IR_TERM)blk->term) {
                case YSCRIPT_TERM_JUMP: sb_printf(&sb, "    jump b%u\n", blk->succ_true - fn->block_start); break;
                case YSCRIPT_TERM_BRANCH: sb_printf(&sb, "    branch r%u, b%u, b%u\n", blk->cond_reg, blk->succ_true - fn->block_start, blk->succ_false - fn->block_start); break;
                case YSCRIPT_TERM_RETURN: sb_printf(&sb, "    ret r%u\n", blk->ret_reg); break;
                case YSCRIPT_TERM_RETURN_VOID: sb_printf(&sb, "    ret\n"); break;
                default: break;
            }
        }
    }
    if (!sb.data) {
        sb.data = allocator_allocate(&sb.alloc, 1, 1, MEMORY_TAG_GAME);
        if (sb.data) sb.data[0] = '\0';
        sb.len = 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}

#endif
