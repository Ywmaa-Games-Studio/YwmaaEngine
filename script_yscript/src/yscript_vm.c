#include "yscript_vm.h"
#include "yscript_ast.h"

#include "core/logger.h"
#include "math/ymath.h"
#include "scripting/yhost_api.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---- Tracked bounded instance allocations ----

static void* vm_alloc(YSCRIPT_VM_INSTANCE* inst, u64 size, u64 align) {
    if (size == 0) return 0;
    if (inst->memory_cap_bytes > 0 && inst->memory_used_bytes + size > inst->memory_cap_bytes) {
        return 0;
    }
    void* p = allocator_allocate(&inst->base_alloc, size, align, MEMORY_TAG_GAME);
    if (p) {
        inst->memory_used_bytes += size;
        if (inst->memory_used_bytes > inst->memory_peak_bytes) inst->memory_peak_bytes = inst->memory_used_bytes;
    }
    return p;
}

static void* vm_realloc(YSCRIPT_VM_INSTANCE* inst, void* ptr, u64 old_size, u64 new_size, u64 align) {
    if (!ptr) return vm_alloc(inst, new_size, align);
    if (new_size > old_size && inst->memory_cap_bytes > 0 &&
        inst->memory_used_bytes + (new_size - old_size) > inst->memory_cap_bytes) {
        return 0;
    }
    void* p = allocator_reallocate(&inst->base_alloc, ptr, old_size, new_size, align, MEMORY_TAG_GAME);
    if (p) {
        if (new_size >= old_size) inst->memory_used_bytes += (new_size - old_size);
        else inst->memory_used_bytes -= (old_size - new_size);
        if (inst->memory_used_bytes > inst->memory_peak_bytes) inst->memory_peak_bytes = inst->memory_used_bytes;
    }
    return p;
}

static void vm_free(YSCRIPT_VM_INSTANCE* inst, void* ptr, u64 old_size) {
    if (!ptr) return;
    allocator_free(&inst->base_alloc, ptr, old_size);
    if (inst->memory_used_bytes >= old_size) inst->memory_used_bytes -= old_size;
    else inst->memory_used_bytes = 0;
}

// String ID encoding:
//   0x80000000 | g  -> global persistent string g
//   0x40000000 | s  -> IR constant string s
//   t               -> transient call string t
#define STR_FLAG_GLOBAL 0x80000000U
#define STR_FLAG_CONST  0x40000000U
#define ARR_FLAG_GLOBAL 0x80000000U

static u32 vm_new_temp_str(YSCRIPT_VM_INSTANCE* inst, const char* text, u32 len) {
    if (inst->temp_str_count >= inst->temp_str_cap) {
        u32 ncap = inst->temp_str_cap ? (inst->temp_str_cap * 2U) : 16U;
        YSCRIPT_VM_STR* next = vm_realloc(inst, inst->temp_strings, (u64)inst->temp_str_cap * sizeof(YSCRIPT_VM_STR), (u64)ncap * sizeof(YSCRIPT_VM_STR), _Alignof(YSCRIPT_VM_STR));
        if (!next) return YSCRIPT_IR_NONE;
        inst->temp_strings = next;
        inst->temp_str_cap = ncap;
    }
    char* buf = vm_alloc(inst, (u64)len + 1U, 1);
    if (!buf) return YSCRIPT_IR_NONE;
    if (len > 0 && text) memcpy(buf, text, len);
    buf[len] = '\0';
    u32 id = inst->temp_str_count++;
    inst->temp_strings[id] = (YSCRIPT_VM_STR){.data = buf, .len = len, .cap = len + 1U};
    return id;
}

static u32 vm_new_temp_arr(YSCRIPT_VM_INSTANCE* inst, u32 init_cap) {
    if (inst->temp_arr_count >= inst->temp_arr_cap) {
        u32 ncap = inst->temp_arr_cap ? (inst->temp_arr_cap * 2U) : 8U;
        YSCRIPT_VM_ARR* next = vm_realloc(inst, inst->temp_arrays, (u64)inst->temp_arr_cap * sizeof(YSCRIPT_VM_ARR), (u64)ncap * sizeof(YSCRIPT_VM_ARR), _Alignof(YSCRIPT_VM_ARR));
        if (!next) return YSCRIPT_IR_NONE;
        inst->temp_arrays = next;
        inst->temp_arr_cap = ncap;
    }
    u32 id = inst->temp_arr_count++;
    YSCRIPT_VM_ARR* a = &inst->temp_arrays[id];
    *a = (YSCRIPT_VM_ARR){0};
    if (init_cap > 0) {
        a->items = vm_alloc(inst, (u64)init_cap * sizeof(YSCRIPT_VAL), _Alignof(YSCRIPT_VAL));
        if (!a->items) { --inst->temp_arr_count; return YSCRIPT_IR_NONE; }
        a->cap = init_cap;
    }
    return id;
}

static YSCRIPT_VM_ARR* vm_get_arr(YSCRIPT_VM_INSTANCE* inst, u32 arr_id) {
    if (arr_id & ARR_FLAG_GLOBAL) {
        u32 g = arr_id & ~ARR_FLAG_GLOBAL;
        return (g < inst->global_count) ? &inst->global_arrays[g] : 0;
    }
    return (arr_id < inst->temp_arr_count) ? &inst->temp_arrays[arr_id] : 0;
}

static b8 vm_arr_push(YSCRIPT_VM_INSTANCE* inst, YSCRIPT_VM_ARR* arr, YSCRIPT_VAL val) {
    if (arr->count >= arr->cap) {
        u32 ncap = arr->cap ? (arr->cap * 2U) : 8U;
        YSCRIPT_VAL* next = vm_realloc(inst, arr->items, (u64)arr->cap * sizeof(YSCRIPT_VAL), (u64)ncap * sizeof(YSCRIPT_VAL), _Alignof(YSCRIPT_VAL));
        if (!next) return false;
        arr->items = next;
        arr->cap = ncap;
    }
    arr->items[arr->count++] = val;
    return true;
}

static void vm_clear_temps(YSCRIPT_VM_INSTANCE* inst) {
    for (u32 i = 0; i < inst->temp_str_count; ++i) {
        vm_free(inst, inst->temp_strings[i].data, inst->temp_strings[i].cap);
    }
    inst->temp_str_count = 0;
    for (u32 i = 0; i < inst->temp_arr_count; ++i) {
        vm_free(inst, inst->temp_arrays[i].items, (u64)inst->temp_arrays[i].cap * sizeof(YSCRIPT_VAL));
    }
    inst->temp_arr_count = 0;
}

const char* yscript_vm_val_cstr(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_VAL v, u32* out_len) {
    if (v.type != YSCRIPT_TYPE_STRING) {
        if (out_len) *out_len = 0;
        return "";
    }
    if (v.as.str_id & STR_FLAG_GLOBAL) {
        u32 g = v.as.str_id & ~STR_FLAG_GLOBAL;
        if (g < inst->global_count && inst->global_strings[g].data) {
            if (out_len) *out_len = inst->global_strings[g].len;
            return inst->global_strings[g].data;
        }
        if (out_len) *out_len = 0;
        return "";
    }
    if (v.as.str_id & STR_FLAG_CONST) {
        u32 sid = v.as.str_id & ~STR_FLAG_CONST;
        const char* s = yscript_ir_string_get(inst->bc->ir, sid, out_len);
        return s ? s : "";
    }
    if (v.as.str_id < inst->temp_str_count && inst->temp_strings[v.as.str_id].data) {
        if (out_len) *out_len = inst->temp_strings[v.as.str_id].len;
        return inst->temp_strings[v.as.str_id].data;
    }
    if (out_len) *out_len = 0;
    return "";
}

b8 yscript_vm_global_set_string(YSCRIPT_VM_INSTANCE* inst, u32 global_idx, const char* text, u32 len) {
    if (!inst || global_idx >= inst->global_count) return false;
    YSCRIPT_VM_STR* gs = &inst->global_strings[global_idx];
    if (!text) len = 0;
    if (len + 1U > gs->cap) {
        char* next = vm_realloc(inst, gs->data, gs->cap, (u64)len + 1U, 1);
        if (!next) return false;
        gs->data = next;
        gs->cap = len + 1U;
    }
    if (len > 0) memcpy(gs->data, text, len);
    gs->data[len] = '\0';
    gs->len = len;
    inst->globals[global_idx] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_STRING, .as.str_id = STR_FLAG_GLOBAL | global_idx};
    return true;
}

// ---- Bytecode compiler (YSCRIPT_IR -> flat YSCRIPT_BC_MODULE) ----

static b8 bc_emit(YSCRIPT_BC_MODULE* bc, const YSCRIPT_BC_INST* ins) {
    if (bc->code_count >= bc->code_cap) {
        u32 ncap = bc->code_cap ? (bc->code_cap * 2U) : 64U;
        YSCRIPT_BC_INST* next = allocator_reallocate(&bc->allocator, bc->code, (u64)bc->code_cap * sizeof(YSCRIPT_BC_INST), (u64)ncap * sizeof(YSCRIPT_BC_INST), _Alignof(YSCRIPT_BC_INST), MEMORY_TAG_GAME);
        if (!next) return false;
        bc->code = next;
        bc->code_cap = ncap;
    }
    bc->code[bc->code_count++] = *ins;
    return true;
}

YSCRIPT_BC_MODULE* yscript_vm_compile(const YSCRIPT_IR* ir, const ALLOCATOR* alloc_opt) {
    if (!ir) return 0;
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : ir->allocator;
    YSCRIPT_BC_MODULE* bc = allocator_allocate(&alloc, sizeof(YSCRIPT_BC_MODULE), _Alignof(YSCRIPT_BC_MODULE), MEMORY_TAG_GAME);
    if (!bc) return 0;
    bc->allocator = alloc;
    bc->ir = ir;
    bc->init_func = -1;
    for (u32 i = 0; i < 5U; ++i) bc->lifecycle_funcs[i] = -1;

    if (ir->func_count > 0) {
        bc->funcs = allocator_allocate(&alloc, (u64)ir->func_count * sizeof(YSCRIPT_BC_FUNC), _Alignof(YSCRIPT_BC_FUNC), MEMORY_TAG_GAME);
        if (!bc->funcs) { yscript_vm_module_destroy(bc); return 0; }
        bc->func_count = ir->func_count;
    }

    u32* block_pcs = ir->block_count ? allocator_allocate(&alloc, (u64)ir->block_count * sizeof(u32), _Alignof(u32), MEMORY_TAG_GAME) : 0;

    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        bc->funcs[f] = (YSCRIPT_BC_FUNC){
            .entry_pc = bc->code_count,
            .reg_count = fn->reg_count,
            .param_start = fn->param_start,
            .param_count = fn->param_count,
            .return_type = fn->return_type,
            .lifecycle_hook = fn->lifecycle_hook,
            .is_init = fn->is_init,
        };
        if (fn->lifecycle_hook >= 0 && fn->lifecycle_hook < 5) bc->lifecycle_funcs[fn->lifecycle_hook] = (i32)f;
        if (fn->is_init) bc->init_func = (i32)f;

        for (u32 b = 0; b < fn->block_count; ++b) {
            u32 bidx = fn->block_start + b;
            if (block_pcs) block_pcs[bidx] = bc->code_count;
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bidx];
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_NOP) continue;
                (void)bc_emit(bc, &(YSCRIPT_BC_INST){
                    .op = ins->op,
                    .type = ins->type,
                    .dst = ins->dst,
                    .src_a = ins->src_a,
                    .src_b = ins->src_b,
                    .imm_u32 = ins->imm_u32,
                    .imm.i = ins->imm.i,
                    .line = ins->line,
                });
            }
            switch ((E_YSCRIPT_IR_TERM)blk->term) {
                case YSCRIPT_TERM_JUMP:
                    (void)bc_emit(bc, &(YSCRIPT_BC_INST){.op = YBC_JUMP, .imm_u32 = blk->succ_true, .line = blk->line});
                    break;
                case YSCRIPT_TERM_BRANCH:
                    (void)bc_emit(bc, &(YSCRIPT_BC_INST){.op = YBC_BRANCH, .src_a = blk->cond_reg, .src_b = blk->succ_true, .imm_u32 = blk->succ_false, .line = blk->line});
                    break;
                case YSCRIPT_TERM_RETURN:
                    (void)bc_emit(bc, &(YSCRIPT_BC_INST){.op = YBC_RETURN, .src_a = blk->ret_reg, .line = blk->line});
                    break;
                default:
                    (void)bc_emit(bc, &(YSCRIPT_BC_INST){.op = YBC_RETURN_VOID, .line = blk->line});
                    break;
            }
        }
    }

    // Patch block indices -> flat bytecode PCs.
    if (block_pcs) {
        for (u32 i = 0; i < bc->code_count; ++i) {
            if (bc->code[i].op == YBC_JUMP) {
                bc->code[i].imm_u32 = block_pcs[bc->code[i].imm_u32];
            } else if (bc->code[i].op == YBC_BRANCH) {
                bc->code[i].src_b = block_pcs[bc->code[i].src_b];
                bc->code[i].imm_u32 = block_pcs[bc->code[i].imm_u32];
            }
        }
        allocator_free(&alloc, block_pcs, (u64)ir->block_count * sizeof(u32));
    }

    return bc;
}

void yscript_vm_module_destroy(YSCRIPT_BC_MODULE* bc) {
    if (!bc) return;
    ALLOCATOR alloc = bc->allocator;
    allocator_free(&alloc, bc->code, (u64)bc->code_cap * sizeof(YSCRIPT_BC_INST));
    allocator_free(&alloc, bc->funcs, (u64)bc->func_count * sizeof(YSCRIPT_BC_FUNC));
    allocator_free(&alloc, bc, sizeof(YSCRIPT_BC_MODULE));
}

// ---- Instance lifecycle ----

YSCRIPT_VM_INSTANCE* yscript_vm_instance_create(
    const YSCRIPT_BC_MODULE* bc,
    const ALLOCATOR* alloc_opt,
    ENTITY_HANDLE entity,
    u64 memory_cap_bytes,
    u64 default_tick_fuel,
    u32 max_call_depth) {
    if (!bc) return 0;
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : bc->allocator;
    YSCRIPT_VM_INSTANCE* inst = allocator_allocate(&alloc, sizeof(YSCRIPT_VM_INSTANCE), _Alignof(YSCRIPT_VM_INSTANCE), MEMORY_TAG_GAME);
    if (!inst) return 0;
    inst->base_alloc = alloc;
    inst->bc = bc;
    inst->entity = entity;
    inst->memory_cap_bytes = memory_cap_bytes;
    inst->default_tick_fuel = default_tick_fuel;
    inst->max_call_depth = max_call_depth ? max_call_depth : 64U;

    u32 gc = bc->ir->global_count;
    if (gc > 0) {
        inst->globals = allocator_allocate(&alloc, (u64)gc * sizeof(YSCRIPT_VAL), _Alignof(YSCRIPT_VAL), MEMORY_TAG_GAME);
        inst->global_strings = allocator_allocate(&alloc, (u64)gc * sizeof(YSCRIPT_VM_STR), _Alignof(YSCRIPT_VM_STR), MEMORY_TAG_GAME);
        inst->global_arrays = allocator_allocate(&alloc, (u64)gc * sizeof(YSCRIPT_VM_ARR), _Alignof(YSCRIPT_VM_ARR), MEMORY_TAG_GAME);
        if (!inst->globals || !inst->global_strings || !inst->global_arrays) {
            yscript_vm_instance_destroy(inst);
            return 0;
        }
        inst->global_count = gc;
        for (u32 g = 0; g < gc; ++g) {
            const YSCRIPT_IR_GLOBAL* gl = &bc->ir->globals[g];
            YSCRIPT_VAL v = {.type = (u8)gl->type};
            switch (gl->type) {
                case YSCRIPT_TYPE_BOOL: v.as.b = gl->default_val.b; break;
                case YSCRIPT_TYPE_I32:
                case YSCRIPT_TYPE_I64: v.as.i = gl->default_val.i; break;
                case YSCRIPT_TYPE_F32:
                case YSCRIPT_TYPE_F64: v.as.f = gl->default_val.f; break;
                case YSCRIPT_TYPE_VEC2:
                case YSCRIPT_TYPE_VEC3:
                case YSCRIPT_TYPE_VEC4:
                case YSCRIPT_TYPE_QUAT:
                case YSCRIPT_TYPE_COLOR:
                    memcpy(v.as.vec, gl->default_val.vec, sizeof(v.as.vec));
                    if (gl->type == YSCRIPT_TYPE_QUAT && !gl->has_default) v.as.vec[3] = 1.0f;
                    break;
                case YSCRIPT_TYPE_STRING:
                    (void)yscript_vm_global_set_string(inst, g, gl->default_val.str, (u32)strlen(gl->default_val.str));
                    continue;
                case YSCRIPT_TYPE_ARRAY:
                    v.as.arr_id = ARR_FLAG_GLOBAL | g;
                    break;
                case YSCRIPT_TYPE_NAME: v.as.name = (yname)gl->default_val.u; break;
                case YSCRIPT_TYPE_ENTITY: v.as.entity = ENTITY_HANDLE_INVALID; break;
                default: break;
            }
            inst->globals[g] = v;
        }
    }

    return inst;
}

void yscript_vm_instance_destroy(YSCRIPT_VM_INSTANCE* inst) {
    if (!inst) return;
    (void)yscript_vm_debug_abort(inst);
    vm_clear_temps(inst);
    vm_free(inst, inst->temp_strings, (u64)inst->temp_str_cap * sizeof(YSCRIPT_VM_STR));
    vm_free(inst, inst->temp_arrays, (u64)inst->temp_arr_cap * sizeof(YSCRIPT_VM_ARR));
    if (inst->global_strings) {
        for (u32 g = 0; g < inst->global_count; ++g) {
            vm_free(inst, inst->global_strings[g].data, inst->global_strings[g].cap);
        }
        allocator_free(&inst->base_alloc, inst->global_strings, (u64)inst->global_count * sizeof(YSCRIPT_VM_STR));
    }
    if (inst->global_arrays) {
        for (u32 g = 0; g < inst->global_count; ++g) {
            vm_free(inst, inst->global_arrays[g].items, (u64)inst->global_arrays[g].cap * sizeof(YSCRIPT_VAL));
        }
        allocator_free(&inst->base_alloc, inst->global_arrays, (u64)inst->global_count * sizeof(YSCRIPT_VM_ARR));
    }
    allocator_free(&inst->base_alloc, inst->globals, (u64)inst->global_count * sizeof(YSCRIPT_VAL));
    ALLOCATOR alloc = inst->base_alloc;
    allocator_free(&alloc, inst, sizeof(YSCRIPT_VM_INSTANCE));
}

// ---- Value conversion helpers ----

static b8 val_is_float(YSCRIPT_VAL v) { return v.type == YSCRIPT_TYPE_F32 || v.type == YSCRIPT_TYPE_F64; }
static b8 val_is_int(YSCRIPT_VAL v) { return v.type == YSCRIPT_TYPE_I32 || v.type == YSCRIPT_TYPE_I64; }
static b8 val_is_vec(YSCRIPT_VAL v) {
    return v.type == YSCRIPT_TYPE_VEC2 || v.type == YSCRIPT_TYPE_VEC3 ||
           v.type == YSCRIPT_TYPE_VEC4 || v.type == YSCRIPT_TYPE_QUAT || v.type == YSCRIPT_TYPE_COLOR;
}

static f64 val_as_f64(YSCRIPT_VAL v) {
    if (val_is_float(v)) return v.as.f;
    if (val_is_int(v)) return (f64)v.as.i;
    if (v.type == YSCRIPT_TYPE_BOOL) return v.as.b ? 1.0 : 0.0;
    return 0.0;
}

static i64 val_as_i64(YSCRIPT_VAL v) {
    if (val_is_int(v)) return v.as.i;
    if (val_is_float(v)) return (i64)v.as.f;
    if (v.type == YSCRIPT_TYPE_BOOL) return v.as.b ? 1 : 0;
    return 0;
}

static b8 val_as_bool(YSCRIPT_VAL v) {
    if (v.type == YSCRIPT_TYPE_BOOL) return v.as.b;
    if (val_is_int(v)) return v.as.i != 0;
    if (val_is_float(v)) return v.as.f != 0.0;
    if (v.type == YSCRIPT_TYPE_ENTITY) return entity_handle_is_valid(v.as.entity);
    return false;
}

static Vector3 val_as_vec3(YSCRIPT_VAL v) {
    return (Vector3){{{v.as.vec[0], v.as.vec[1], v.as.vec[2]}}};
}

static Quaternion val_as_quat(YSCRIPT_VAL v) {
    return (Quaternion){{{v.as.vec[0], v.as.vec[1], v.as.vec[2], v.as.vec[3]}}};
}

static yname val_as_yname(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_VAL v) {
    if (v.type == YSCRIPT_TYPE_NAME) return v.as.name;
    if (v.type == YSCRIPT_TYPE_STRING) return yname_hash(yscript_vm_val_cstr(inst, v, 0));
    return YNAME_NONE;
}

static void format_val(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_VAL v, char* out, u32 cap) {
    if (!out || cap == 0) return;
    switch ((E_YSCRIPT_IR_TYPE)v.type) {
        case YSCRIPT_TYPE_BOOL: snprintf(out, cap, "%s", v.as.b ? "true" : "false"); break;
        case YSCRIPT_TYPE_I32:
        case YSCRIPT_TYPE_I64: snprintf(out, cap, "%lld", (long long)v.as.i); break;
        case YSCRIPT_TYPE_F32:
        case YSCRIPT_TYPE_F64: snprintf(out, cap, "%.6g", v.as.f); break;
        case YSCRIPT_TYPE_VEC2: snprintf(out, cap, "(%.3g, %.3g)", v.as.vec[0], v.as.vec[1]); break;
        case YSCRIPT_TYPE_VEC3: snprintf(out, cap, "(%.3g, %.3g, %.3g)", v.as.vec[0], v.as.vec[1], v.as.vec[2]); break;
        case YSCRIPT_TYPE_VEC4:
        case YSCRIPT_TYPE_QUAT:
        case YSCRIPT_TYPE_COLOR: snprintf(out, cap, "(%.3g, %.3g, %.3g, %.3g)", v.as.vec[0], v.as.vec[1], v.as.vec[2], v.as.vec[3]); break;
        case YSCRIPT_TYPE_STRING: snprintf(out, cap, "%s", yscript_vm_val_cstr(inst, v, 0)); break;
        case YSCRIPT_TYPE_ENTITY: snprintf(out, cap, "Entity(%u:%u)", v.as.entity.index, v.as.entity.generation); break;
        case YSCRIPT_TYPE_NAME: snprintf(out, cap, "Name(%llu)", (unsigned long long)v.as.name); break;
        case YSCRIPT_TYPE_ARRAY: snprintf(out, cap, "[Array]"); break;
        default: snprintf(out, cap, "void"); break;
    }
}

static E_YSCRIPT_STATUS exec_host(
    YSCRIPT_VM_INSTANCE* inst,
    E_YSCRIPT_HOST_BUILTIN hb,
    const YSCRIPT_VAL* args,
    u32 argc,
    const YSCRIPT_CALL_ARGS* call_args,
    YSCRIPT_VAL* out) {
    YSCRIPT_WORLD_HANDLE world = call_args ? call_args->world : YSCRIPT_WORLD_HANDLE_INVALID;
    ENTITY_HANDLE self = (call_args && entity_handle_is_valid(call_args->entity)) ? call_args->entity : inst->entity;
    *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VOID};

    switch (hb) {
        case YSCRIPT_HOST_PRINT:
        case YSCRIPT_HOST_PRINT_INFO:
        case YSCRIPT_HOST_PRINT_WARNING:
        case YSCRIPT_HOST_PRINT_ERROR:
        case YSCRIPT_HOST_PRINT_DEBUG:
        case YSCRIPT_HOST_PRINT_TRACE: {
            char buf[512];
            u32 pos = 0;
            buf[0] = '\0';
            for (u32 i = 0; i < argc && pos + 1U < sizeof(buf); ++i) {
                char part[160];
                format_val(inst, args[i], part, sizeof(part));
                int n = snprintf(buf + pos, sizeof(buf) - pos, "%s%s", i ? " " : "", part);
                if (n > 0) pos += ((u32)n < sizeof(buf) - pos) ? (u32)n : (sizeof(buf) - pos - 1U);
            }
            if (hb == YSCRIPT_HOST_PRINT_ERROR) { PRINT_ERROR("%s", buf); }
            else if (hb == YSCRIPT_HOST_PRINT_WARNING) { PRINT_WARNING("%s", buf); }
            else if (hb == YSCRIPT_HOST_PRINT_DEBUG) { PRINT_DEBUG("%s", buf); }
            else if (hb == YSCRIPT_HOST_PRINT_TRACE) { PRINT_TRACE("%s", buf); }
            else { PRINT_INFO("%s", buf); }
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ENTITY_IS_ALIVE:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_entity_is_alive(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_SPAWN:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ENTITY, .as.entity = yhost_entity_spawn(world, argc >= 1 ? val_as_yname(inst, args[0]) : YNAME_NONE)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_DESPAWN:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_entity_despawn(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_FIND_BY_NAME:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ENTITY, .as.entity = (argc >= 1) ? yhost_entity_find_by_name(world, val_as_yname(inst, args[0])) : ENTITY_HANDLE_INVALID};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_PARENT_SET: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            ENTITY_HANDLE parent = (argc >= 2) ? args[1].as.entity : (argc == 1 ? args[0].as.entity : ENTITY_HANDLE_INVALID);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_entity_parent_set(world, e, parent) : false};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_POSITION_GET: {
            Vector3 p = {0};
            (void)yhost_position_get(world, argc >= 1 ? args[0].as.entity : self, &p);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC3, .as.vec = {p.x, p.y, p.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_POSITION_SET: {
            ENTITY_HANDLE e = self;
            Vector3 v = {0};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)val_as_f64(args[0]), (f32)val_as_f64(args[1]), (f32)val_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)val_as_f64(args[1]), (f32)val_as_f64(args[2]), (f32)val_as_f64(args[3])}}}; }
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_position_set(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_TRANSLATE: {
            ENTITY_HANDLE e = self;
            Vector3 v = {0};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)val_as_f64(args[0]), (f32)val_as_f64(args[1]), (f32)val_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)val_as_f64(args[1]), (f32)val_as_f64(args[2]), (f32)val_as_f64(args[3])}}}; }
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_translate(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATION_GET: {
            Quaternion q = Quaternion_identity();
            (void)yhost_rotation_get(world, argc >= 1 ? args[0].as.entity : self, &q);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_QUAT, .as.vec = {q.x, q.y, q.z, q.w}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATION_SET: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            Quaternion q = (argc >= 2) ? val_as_quat(args[1]) : (argc == 1 ? val_as_quat(args[0]) : Quaternion_identity());
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_rotation_set(world, e, q)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATE_AXIS_ANGLE: {
            ENTITY_HANDLE e = self;
            Vector3 axis = {{{0.0f, 1.0f, 0.0f}}};
            f32 angle = 0.0f;
            if (argc == 2) { axis = val_as_vec3(args[0]); angle = (f32)val_as_f64(args[1]); }
            else if (argc == 3) { e = args[0].as.entity; axis = val_as_vec3(args[1]); angle = (f32)val_as_f64(args[2]); }
            else if (argc == 4) { axis = (Vector3){{{(f32)val_as_f64(args[0]), (f32)val_as_f64(args[1]), (f32)val_as_f64(args[2])}}}; angle = (f32)val_as_f64(args[3]); }
            else if (argc >= 5) { e = args[0].as.entity; axis = (Vector3){{{(f32)val_as_f64(args[1]), (f32)val_as_f64(args[2]), (f32)val_as_f64(args[3])}}}; angle = (f32)val_as_f64(args[4]); }
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_rotate_axis_angle(world, e, axis, angle)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_SCALE_GET: {
            Vector3 s = {{{1.0f, 1.0f, 1.0f}}};
            (void)yhost_scale_get(world, argc >= 1 ? args[0].as.entity : self, &s);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC3, .as.vec = {s.x, s.y, s.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_SCALE_SET: {
            ENTITY_HANDLE e = self;
            Vector3 v = {{{1.0f, 1.0f, 1.0f}}};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)val_as_f64(args[0]), (f32)val_as_f64(args[1]), (f32)val_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)val_as_f64(args[1]), (f32)val_as_f64(args[2]), (f32)val_as_f64(args[3])}}}; }
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_scale_set(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_COMPONENT_HAS: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            yname cn = (argc >= 2) ? val_as_yname(inst, args[1]) : (argc == 1 ? val_as_yname(inst, args[0]) : YNAME_NONE);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_component_has(world, e, cn)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_F32: {
            f32 v = 0.0f;
            if (argc >= 3) (void)yhost_property_get_f32(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_f32(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), &v);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_F32: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_f32(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), (f32)val_as_f64(args[3]));
            else if (argc == 3) ok = yhost_property_set_f32(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), (f32)val_as_f64(args[2]));
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_I32: {
            i32 v = 0;
            if (argc >= 3) (void)yhost_property_get_i32(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_i32(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), &v);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i64)v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_I32: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_i32(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), (i32)val_as_i64(args[3]));
            else if (argc == 3) ok = yhost_property_set_i32(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), (i32)val_as_i64(args[2]));
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_BOOL: {
            b8 v = false;
            if (argc >= 3) (void)yhost_property_get_bool(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_bool(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), &v);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_BOOL: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_bool(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), val_as_bool(args[3]));
            else if (argc == 3) ok = yhost_property_set_bool(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), val_as_bool(args[2]));
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_VEC3: {
            Vector3 v = {0};
            if (argc >= 3) (void)yhost_property_get_vec3(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_vec3(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), &v);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC3, .as.vec = {v.x, v.y, v.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_VEC3: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_vec3(world, args[0].as.entity, val_as_yname(inst, args[1]), val_as_yname(inst, args[2]), val_as_vec3(args[3]));
            else if (argc == 3) ok = yhost_property_set_vec3(world, self, val_as_yname(inst, args[0]), val_as_yname(inst, args[1]), val_as_vec3(args[2]));
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_INPUT_ACTION_DOWN:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_down(world, yscript_vm_val_cstr(inst, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_JUST_PRESSED:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_just_pressed(world, yscript_vm_val_cstr(inst, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_JUST_RELEASED:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_just_released(world, yscript_vm_val_cstr(inst, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_VALUE:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (argc >= 1) ? (f64)yhost_input_action_value(world, yscript_vm_val_cstr(inst, args[0], 0)) : 0.0};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_VECTOR2: {
            Vector2 v = (argc >= 1) ? yhost_input_action_vector2(world, yscript_vm_val_cstr(inst, args[0], 0)) : (Vector2){0};
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC2, .as.vec = {v.x, v.y, 0.0f, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_FORCE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 f = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_force_add(world, e, f)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_IMPULSE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 im = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_impulse_add(world, e, im)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_TORQUE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 tq = (argc >= 2 && args[0].type == YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_torque_add(world, e, tq)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_VELOCITY_SET: {
            ENTITY_HANDLE e = (argc >= 3) ? args[0].as.entity : self;
            Vector3 lin = (argc >= 3) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            Vector3 ang = (argc >= 3) ? val_as_vec3(args[2]) : (argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0});
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_velocity_set(world, e, lin, ang)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_AUDIO_PLAY:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_play(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_AUDIO_STOP:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_stop(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_AUDIO_PAUSE: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            b8 paused = (argc >= 2) ? val_as_bool(args[1]) : (argc == 1 ? val_as_bool(args[0]) : true);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_pause(world, e, paused)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_AUDIO_IS_PLAYING:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_is_playing(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_EVENT_EMIT: {
            YSCRIPT_EVENT ev = {.sender = self};
            if (argc >= 1) ev.name = val_as_yname(inst, args[0]);
            if (argc >= 2) ev.payload.i64_val[0] = val_as_i64(args[1]);
            if (argc >= 3 && args[2].type == YSCRIPT_TYPE_ENTITY) ev.sender = args[2].as.entity;
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_event_emit(world, &ev)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LOG: {
            E_YSCRIPT_LOG_LEVEL lvl = (argc >= 2) ? (E_YSCRIPT_LOG_LEVEL)val_as_i64(args[0]) : YSCRIPT_LOG_INFO;
            const char* msg = (argc >= 2) ? yscript_vm_val_cstr(inst, args[1], 0) : (argc == 1 ? yscript_vm_val_cstr(inst, args[0], 0) : "");
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = yhost_log(world, lvl, msg)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LAST_ERROR:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i64)yhost_last_error(world)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_SIN: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = sin(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_COS: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = cos(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_TAN: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = tan(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_SQRT: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = sqrt(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_ABS: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = fabs(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_FLOOR: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = floor(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_CEIL: *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = ceil(argc >= 1 ? val_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_MIN: {
            f64 a = argc >= 1 ? val_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? val_as_f64(args[1]) : 0.0;
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a < b ? a : b};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_MAX: {
            f64 a = argc >= 1 ? val_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? val_as_f64(args[1]) : 0.0;
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a > b ? a : b};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_CLAMP: {
            f64 x = argc >= 1 ? val_as_f64(args[0]) : 0.0;
            f64 lo = argc >= 2 ? val_as_f64(args[1]) : 0.0;
            f64 hi = argc >= 3 ? val_as_f64(args[2]) : 1.0;
            if (x < lo) x = lo;
            if (x > hi) x = hi;
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = x};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LERP: {
            f64 a = argc >= 1 ? val_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? val_as_f64(args[1]) : 0.0;
            f64 t = argc >= 3 ? val_as_f64(args[2]) : 0.0;
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a + (b - a) * t};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_DEG_TO_RAD:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)deg_to_rad((f32)(argc >= 1 ? val_as_f64(args[0]) : 0.0))};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_RAD_TO_DEG:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)rad_to_deg((f32)(argc >= 1 ? val_as_f64(args[0]) : 0.0))};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_VEC3_LENGTH: {
            Vector3 v = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)Vector3_length(v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_NORMALIZE: {
            Vector3 v = argc >= 1 ? Vector3_normalized(val_as_vec3(args[0])) : (Vector3){0};
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC3, .as.vec = {v.x, v.y, v.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_DOT: {
            Vector3 a = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            Vector3 b = argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0};
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)Vector3_dot(a, b)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_CROSS: {
            Vector3 a = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            Vector3 b = argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0};
            Vector3 c = Vector3_cross(a, b);
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VEC3, .as.vec = {c.x, c.y, c.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_YNAME_HASH:
            *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_NAME, .as.name = (argc >= 1) ? val_as_yname(inst, args[0]) : YNAME_NONE};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_LEN:
            if (argc >= 1 && args[0].type == YSCRIPT_TYPE_ARRAY) {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, args[0].as.arr_id);
                *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = arr ? (i64)arr->count : 0};
            } else if (argc >= 1 && args[0].type == YSCRIPT_TYPE_STRING) {
                u32 len = 0;
                (void)yscript_vm_val_cstr(inst, args[0], &len);
                *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i64)len};
            } else {
                *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = 0};
            }
            return YSCRIPT_OK;
        case YSCRIPT_HOST_PUSH:
            if (argc >= 2 && args[0].type == YSCRIPT_TYPE_ARRAY) {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, args[0].as.arr_id);
                if (!arr || !vm_arr_push(inst, arr, args[1])) return YSCRIPT_ERR_NO_MEMORY;
            }
            return YSCRIPT_OK;
        default:
            return YSCRIPT_ERR_RUNTIME_TRAP;
    }
}

// ---- Bytecode execution ----

static b8 vm_has_breakpoint(const YSCRIPT_VM_INSTANCE* inst, u32 line) {
    for (u32 i = 0; i < inst->dbg.breakpoint_count; ++i) {
        if (inst->dbg.breakpoints[i] == line) return true;
    }
    return false;
}

static E_YSCRIPT_STATUS exec_binary(
    YSCRIPT_VM_INSTANCE* inst,
    E_YSCRIPT_BC_OP op,
    YSCRIPT_VAL a,
    YSCRIPT_VAL b,
    YSCRIPT_VAL* out) {
    // String concatenation.
    if (op == YBC_ADD && (a.type == YSCRIPT_TYPE_STRING || b.type == YSCRIPT_TYPE_STRING)) {
        char buf_a[256], buf_b[256];
        const char* sa = a.type == YSCRIPT_TYPE_STRING ? yscript_vm_val_cstr(inst, a, 0) : (format_val(inst, a, buf_a, sizeof(buf_a)), buf_a);
        const char* sb = b.type == YSCRIPT_TYPE_STRING ? yscript_vm_val_cstr(inst, b, 0) : (format_val(inst, b, buf_b, sizeof(buf_b)), buf_b);
        u32 la = (u32)strlen(sa);
        u32 lb = (u32)strlen(sb);
        u32 tid = vm_new_temp_str(inst, 0, la + lb);
        if (tid == YSCRIPT_IR_NONE) return YSCRIPT_ERR_NO_MEMORY;
        if (la > 0) memcpy(inst->temp_strings[tid].data, sa, la);
        if (lb > 0) memcpy(inst->temp_strings[tid].data + la, sb, lb);
        inst->temp_strings[tid].data[la + lb] = '\0';
        *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_STRING, .as.str_id = tid};
        return YSCRIPT_OK;
    }

    // Vector math.
    if (val_is_vec(a) || val_is_vec(b)) {
        u8 vt = val_is_vec(a) ? a.type : b.type;
        f32 va[4] = {0}, vb[4] = {0}, vr[4] = {0};
        if (val_is_vec(a)) memcpy(va, a.as.vec, sizeof(va));
        else { f32 s = (f32)val_as_f64(a); va[0] = va[1] = va[2] = va[3] = s; }
        if (val_is_vec(b)) memcpy(vb, b.as.vec, sizeof(vb));
        else { f32 s = (f32)val_as_f64(b); vb[0] = vb[1] = vb[2] = vb[3] = s; }
        for (u32 i = 0; i < 4U; ++i) {
            if (op == YBC_ADD) vr[i] = va[i] + vb[i];
            else if (op == YBC_SUB) vr[i] = va[i] - vb[i];
            else if (op == YBC_MUL) vr[i] = va[i] * vb[i];
            else if (op == YBC_DIV) { if (vb[i] == 0.0f && (vt != YSCRIPT_TYPE_VEC2 || i < 2) && (vt != YSCRIPT_TYPE_VEC3 || i < 3)) return YSCRIPT_ERR_RUNTIME_TRAP; vr[i] = vb[i] != 0.0f ? (va[i] / vb[i]) : 0.0f; }
            else if (op == YBC_EQ) { *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = memcmp(va, vb, sizeof(va)) == 0}; return YSCRIPT_OK; }
            else if (op == YBC_NE) { *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = memcmp(va, vb, sizeof(va)) != 0}; return YSCRIPT_OK; }
            else return YSCRIPT_ERR_RUNTIME_TRAP;
        }
        *out = (YSCRIPT_VAL){.type = vt};
        memcpy(out->as.vec, vr, sizeof(vr));
        return YSCRIPT_OK;
    }

    // Comparisons.
    if (op >= YBC_EQ && op <= YBC_GE) {
        b8 res = false;
        if (a.type == YSCRIPT_TYPE_STRING && b.type == YSCRIPT_TYPE_STRING) {
            int cmp = strcmp(yscript_vm_val_cstr(inst, a, 0), yscript_vm_val_cstr(inst, b, 0));
            res = (op == YBC_EQ) ? (cmp == 0) : (op == YBC_NE) ? (cmp != 0) : (op == YBC_LT) ? (cmp < 0) : (op == YBC_LE) ? (cmp <= 0) : (op == YBC_GT) ? (cmp > 0) : (cmp >= 0);
        } else if (a.type == YSCRIPT_TYPE_BOOL && b.type == YSCRIPT_TYPE_BOOL && (op == YBC_EQ || op == YBC_NE)) {
            res = (op == YBC_EQ) ? (a.as.b == b.as.b) : (a.as.b != b.as.b);
        } else if (a.type == YSCRIPT_TYPE_NAME && b.type == YSCRIPT_TYPE_NAME && (op == YBC_EQ || op == YBC_NE)) {
            res = (op == YBC_EQ) ? (a.as.name == b.as.name) : (a.as.name != b.as.name);
        } else if (a.type == YSCRIPT_TYPE_ENTITY && b.type == YSCRIPT_TYPE_ENTITY && (op == YBC_EQ || op == YBC_NE)) {
            b8 eq = entity_handle_equals(a.as.entity, b.as.entity);
            res = (op == YBC_EQ) ? eq : !eq;
        } else if (val_is_float(a) || val_is_float(b)) {
            f64 fa = val_as_f64(a), fb = val_as_f64(b);
            res = (op == YBC_EQ) ? (fa == fb) : (op == YBC_NE) ? (fa != fb) : (op == YBC_LT) ? (fa < fb) : (op == YBC_LE) ? (fa <= fb) : (op == YBC_GT) ? (fa > fb) : (fa >= fb);
        } else {
            i64 ia = val_as_i64(a), ib = val_as_i64(b);
            res = (op == YBC_EQ) ? (ia == ib) : (op == YBC_NE) ? (ia != ib) : (op == YBC_LT) ? (ia < ib) : (op == YBC_LE) ? (ia <= ib) : (op == YBC_GT) ? (ia > ib) : (ia >= ib);
        }
        *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = res};
        return YSCRIPT_OK;
    }

    if (op == YBC_AND) { *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = val_as_bool(a) && val_as_bool(b)}; return YSCRIPT_OK; }
    if (op == YBC_OR)  { *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = val_as_bool(a) || val_as_bool(b)}; return YSCRIPT_OK; }

    // Numeric arithmetic.
    if (val_is_float(a) || val_is_float(b)) {
        f64 fa = val_as_f64(a), fb = val_as_f64(b), res = 0.0;
        u8 rt = (a.type == YSCRIPT_TYPE_F64 || b.type == YSCRIPT_TYPE_F64) ? YSCRIPT_TYPE_F64 : YSCRIPT_TYPE_F32;
        if (op == YBC_ADD) res = fa + fb;
        else if (op == YBC_SUB) res = fa - fb;
        else if (op == YBC_MUL) res = fa * fb;
        else if (op == YBC_DIV) { if (fb == 0.0) return YSCRIPT_ERR_RUNTIME_TRAP; res = fa / fb; }
        else if (op == YBC_MOD) { if (fb == 0.0) return YSCRIPT_ERR_RUNTIME_TRAP; res = fmod(fa, fb); }
        else return YSCRIPT_ERR_RUNTIME_TRAP;
        *out = (YSCRIPT_VAL){.type = rt, .as.f = res};
        return YSCRIPT_OK;
    }

    i64 ia = val_as_i64(a), ib = val_as_i64(b), res = 0;
    u8 rt = (a.type == YSCRIPT_TYPE_I64 || b.type == YSCRIPT_TYPE_I64) ? YSCRIPT_TYPE_I64 : YSCRIPT_TYPE_I32;
    if (op == YBC_ADD) res = (i64)((u64)ia + (u64)ib);
    else if (op == YBC_SUB) res = (i64)((u64)ia - (u64)ib);
    else if (op == YBC_MUL) res = (i64)((u64)ia * (u64)ib);
    else if (op == YBC_DIV) { if (ib == 0 || (ia == INT64_MIN && ib == -1)) return YSCRIPT_ERR_RUNTIME_TRAP; res = ia / ib; }
    else if (op == YBC_MOD) { if (ib == 0 || (ia == INT64_MIN && ib == -1)) return YSCRIPT_ERR_RUNTIME_TRAP; res = ia % ib; }
    else return YSCRIPT_ERR_RUNTIME_TRAP;
    *out = (YSCRIPT_VAL){.type = rt, .as.i = (rt == YSCRIPT_TYPE_I32) ? (i32)res : res};
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS vm_run_loop(
    YSCRIPT_VM_INSTANCE* inst,
    YSCRIPT_VM_FRAME* frames,
    u32 sp,
    u32 max_depth,
    YSCRIPT_VAL* regs,
    u32 reg_stack_cap,
    const YSCRIPT_CALL_ARGS* call_args,
    u64 budget,
    u64 fuel_left,
    u64 fuel_used,
    b8 is_entry,
    YSCRIPT_VAL* out_ret) {
    const YSCRIPT_BC_MODULE* bc = inst->bc;
    const YSCRIPT_IR* ir = bc->ir;

    E_YSCRIPT_STATUS status = YSCRIPT_OK;
    YSCRIPT_VAL final_ret = {.type = YSCRIPT_TYPE_VOID};
    b8 line_force_check = is_entry;

    while (sp > 0) {
        YSCRIPT_VM_FRAME* fr = &frames[sp - 1U];
        if (fr->pc >= bc->code_count) {
            status = YSCRIPT_ERR_RUNTIME_TRAP;
            break;
        }
        const YSCRIPT_BC_INST* ins = &bc->code[fr->pc];

        // Debugger check runs ONLY when enabled; never increments fr->pc on pause so resume runs this exact instruction.
        if (inst->dbg.enabled && ins->line != 0) {
            YSCRIPT_VM_DEBUG* dbg = &inst->dbg;
            if (dbg->skip_bp_active && ins->line != dbg->skip_bp_line) {
                dbg->skip_bp_active = false;
            }
            b8 should_pause = false;
            if (dbg->pause_requested) {
                should_pause = true;
            } else if (dbg->has_step) {
                if (dbg->step_mode == YSCRIPT_DEBUG_STEP_INTO) {
                    should_pause = (ins->line != dbg->step_start_line) || (fr->func_idx != dbg->step_start_func);
                } else if (dbg->step_mode == YSCRIPT_DEBUG_STEP_OVER) {
                    should_pause = (sp < dbg->step_start_depth) || (sp == dbg->step_start_depth && ins->line != dbg->step_start_line);
                } else if (dbg->step_mode == YSCRIPT_DEBUG_STEP_OUT) {
                    should_pause = (sp < dbg->step_start_depth);
                }
            }
            if (!should_pause && vm_has_breakpoint(inst, ins->line) &&
                !(dbg->skip_bp_active && ins->line == dbg->skip_bp_line) &&
                (ins->line != dbg->last_checked_line || line_force_check)) {
                should_pause = true;
            }
            if (should_pause) {
                dbg->paused = true;
                dbg->pause_requested = false;
                dbg->has_step = false;
                dbg->paused_line = ins->line;
                dbg->paused_func_idx = fr->func_idx;
                dbg->last_checked_line = ins->line;
                dbg->saved_frames = frames;
                dbg->saved_sp = sp;
                dbg->saved_max_depth = max_depth;
                dbg->saved_regs = regs;
                dbg->saved_reg_cap = reg_stack_cap;
                if (call_args) {
                    dbg->saved_call_args = *call_args;
                    if (call_args->event) {
                        dbg->saved_event = *call_args->event;
                        dbg->has_saved_event = true;
                        dbg->saved_call_args.event = &dbg->saved_event;
                    } else {
                        dbg->has_saved_event = false;
                        dbg->saved_call_args.event = 0;
                    }
                } else {
                    dbg->saved_call_args = (YSCRIPT_CALL_ARGS){0};
                    dbg->has_saved_event = false;
                }
                dbg->saved_budget = budget;
                dbg->saved_fuel_left = fuel_left;
                dbg->saved_fuel_used = fuel_used;
                inst->last_fuel_used = fuel_used;
                return YSCRIPT_STATUS_PAUSED;
            }
            dbg->last_checked_line = ins->line;
            line_force_check = false;
        }

        if (budget > 0) {
            if (fuel_left == 0) {
                status = YSCRIPT_ERR_FUEL_EXHAUSTED;
                break;
            }
            --fuel_left;
        }
        ++fuel_used;

        const u32 prev_pc = fr->pc;
        fr->pc++;
        if (ins->line != 0 && ins->line != inst->exec_last_line) {
            inst->exec_last_line = ins->line;
            b8 seen = false;
            for (u32 ti = 0; ti < inst->exec_trace_count; ++ti) {
                if (inst->exec_trace_lines[ti] == ins->line) {
                    seen = true;
                    break;
                }
            }
            if (!seen && inst->exec_trace_count < YSCRIPT_EXEC_TRACE_MAX) {
                inst->exec_trace_lines[inst->exec_trace_count++] = ins->line;
            }
        }
        YSCRIPT_VAL* fregs = regs + fr->reg_base;

        switch ((E_YSCRIPT_BC_OP)ins->op) {
            case YBC_NOP:
                break;
            case YBC_CONST_BOOL:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = (ins->imm.i != 0)};
                break;
            case YBC_CONST_I32:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i32)ins->imm.i};
                break;
            case YBC_CONST_I64:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I64, .as.i = ins->imm.i};
                break;
            case YBC_CONST_F32:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = ins->imm.f};
                break;
            case YBC_CONST_F64:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F64, .as.f = ins->imm.f};
                break;
            case YBC_CONST_STRING:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_STRING, .as.str_id = STR_FLAG_CONST | ins->imm_u32};
                break;
            case YBC_MOV:
                fregs[ins->dst] = fregs[ins->src_a];
                break;
            case YBC_CAST: {
                YSCRIPT_VAL v = fregs[ins->src_a];
                u8 dt = (u8)ins->type;
                if (dt == YSCRIPT_TYPE_F32 || dt == YSCRIPT_TYPE_F64) fregs[ins->dst] = (YSCRIPT_VAL){.type = dt, .as.f = val_as_f64(v)};
                else if (dt == YSCRIPT_TYPE_I32 || dt == YSCRIPT_TYPE_I64) fregs[ins->dst] = (YSCRIPT_VAL){.type = dt, .as.i = val_as_i64(v)};
                else if (dt == YSCRIPT_TYPE_BOOL) fregs[ins->dst] = (YSCRIPT_VAL){.type = dt, .as.b = val_as_bool(v)};
                else fregs[ins->dst] = v;
                break;
            }
            case YBC_GLOBAL_GET:
                fregs[ins->dst] = inst->globals[ins->imm_u32];
                break;
            case YBC_GLOBAL_SET: {
                u32 g = ins->imm_u32;
                YSCRIPT_VAL v = fregs[ins->src_a];
                if (ir->globals[g].type == YSCRIPT_TYPE_STRING && v.type == YSCRIPT_TYPE_STRING) {
                    u32 slen = 0;
                    const char* s = yscript_vm_val_cstr(inst, v, &slen);
                    if (!yscript_vm_global_set_string(inst, g, s, slen)) { status = YSCRIPT_ERR_NO_MEMORY; goto done; }
                } else if (ir->globals[g].type == YSCRIPT_TYPE_ARRAY && v.type == YSCRIPT_TYPE_ARRAY) {
                    YSCRIPT_VM_ARR* src = vm_get_arr(inst, v.as.arr_id);
                    YSCRIPT_VM_ARR* dst = &inst->global_arrays[g];
                    if (src && src != dst) {
                        dst->count = 0;
                        for (u32 i = 0; i < src->count; ++i) {
                            if (!vm_arr_push(inst, dst, src->items[i])) { status = YSCRIPT_ERR_NO_MEMORY; goto done; }
                        }
                    }
                    inst->globals[g] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ARRAY, .as.arr_id = ARR_FLAG_GLOBAL | g};
                } else {
                    inst->globals[g] = v;
                }
                break;
            }
            case YBC_SELF_ENTITY:
                fregs[ins->dst] = (YSCRIPT_VAL){
                    .type = YSCRIPT_TYPE_ENTITY,
                    .as.entity = (call_args && entity_handle_is_valid(call_args->entity)) ? call_args->entity : inst->entity,
                };
                break;
            case YBC_NEG: {
                YSCRIPT_VAL v = fregs[ins->src_a];
                if (val_is_vec(v)) {
                    for (u32 i = 0; i < 4U; ++i) v.as.vec[i] = -v.as.vec[i];
                } else if (val_is_float(v)) {
                    v.as.f = -v.as.f;
                } else {
                    v.as.i = -v.as.i;
                }
                fregs[ins->dst] = v;
                break;
            }
            case YBC_NOT:
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = !val_as_bool(fregs[ins->src_a])};
                break;
            case YBC_ADD:
            case YBC_SUB:
            case YBC_MUL:
            case YBC_DIV:
            case YBC_MOD:
            case YBC_EQ:
            case YBC_NE:
            case YBC_LT:
            case YBC_LE:
            case YBC_GT:
            case YBC_GE:
            case YBC_AND:
            case YBC_OR:
                status = exec_binary(inst, (E_YSCRIPT_BC_OP)ins->op, fregs[ins->src_a], fregs[ins->src_b], &fregs[ins->dst]);
                if (status != YSCRIPT_OK) goto done;
                break;
            case YBC_MAKE_VEC2:
            case YBC_MAKE_VEC3:
            case YBC_MAKE_VEC4:
            case YBC_MAKE_QUAT:
            case YBC_MAKE_COLOR: {
                YSCRIPT_VAL v = {.type = (u8)ins->type};
                if (ins->type == YSCRIPT_TYPE_QUAT || ins->type == YSCRIPT_TYPE_COLOR) v.as.vec[3] = 1.0f;
                for (u32 a = 0; a < ins->src_b && a < 4U; ++a) {
                    v.as.vec[a] = (f32)val_as_f64(fregs[ir->arg_regs[ins->src_a + a]]);
                }
                fregs[ins->dst] = v;
                break;
            }
            case YBC_FIELD_GET: {
                u32 idx = ins->imm_u32 < 4U ? ins->imm_u32 : 0U;
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)fregs[ins->src_a].as.vec[idx]};
                break;
            }
            case YBC_FIELD_SET: {
                u32 idx = ins->imm_u32 < 4U ? ins->imm_u32 : 0U;
                fregs[ins->dst].as.vec[idx] = (f32)val_as_f64(fregs[ins->src_a]);
                break;
            }
            case YBC_ARRAY_NEW: {
                u32 aid = vm_new_temp_arr(inst, ins->src_b);
                if (aid == YSCRIPT_IR_NONE) { status = YSCRIPT_ERR_NO_MEMORY; goto done; }
                for (u32 a = 0; a < ins->src_b; ++a) {
                    if (!vm_arr_push(inst, &inst->temp_arrays[aid], fregs[ir->arg_regs[ins->src_a + a]])) {
                        status = YSCRIPT_ERR_NO_MEMORY;
                        goto done;
                    }
                }
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ARRAY, .as.arr_id = aid};
                break;
            }
            case YBC_ARRAY_GET: {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, fregs[ins->src_a].as.arr_id);
                i64 idx = val_as_i64(fregs[ins->src_b]);
                if (!arr || idx < 0 || (u64)idx >= (u64)arr->count) { status = YSCRIPT_ERR_RUNTIME_TRAP; goto done; }
                fregs[ins->dst] = arr->items[(u32)idx];
                break;
            }
            case YBC_ARRAY_SET: {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, fregs[ins->src_a].as.arr_id);
                i64 idx = val_as_i64(fregs[ins->src_b]);
                if (!arr || idx < 0 || (u64)idx >= (u64)arr->count) { status = YSCRIPT_ERR_RUNTIME_TRAP; goto done; }
                arr->items[(u32)idx] = fregs[ins->imm_u32];
                break;
            }
            case YBC_ARRAY_LEN: {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, fregs[ins->src_a].as.arr_id);
                fregs[ins->dst] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = arr ? (i64)arr->count : 0};
                break;
            }
            case YBC_ARRAY_PUSH: {
                YSCRIPT_VM_ARR* arr = vm_get_arr(inst, fregs[ins->src_a].as.arr_id);
                if (!arr || !vm_arr_push(inst, arr, fregs[ins->src_b])) { status = YSCRIPT_ERR_NO_MEMORY; goto done; }
                break;
            }
            case YBC_CALL_HOST: {
                YSCRIPT_VAL hargs[32];
                u32 argc = ins->src_b <= 32U ? ins->src_b : 32U;
                for (u32 a = 0; a < argc; ++a) hargs[a] = fregs[ir->arg_regs[ins->src_a + a]];
                YSCRIPT_VAL res = {0};
                status = exec_host(inst, (E_YSCRIPT_HOST_BUILTIN)ins->imm_u32, hargs, argc, call_args, &res);
                if (status != YSCRIPT_OK) goto done;
                if (ins->dst != YSCRIPT_IR_NONE) fregs[ins->dst] = res;
                break;
            }
            case YBC_CALL_FUNC: {
                if (sp >= max_depth) { status = YSCRIPT_ERR_RUNTIME_TRAP; goto done; }
                const YSCRIPT_BC_FUNC* callee = &bc->funcs[ins->imm_u32];
                u32 new_base = fr->reg_base + fr->reg_count;
                if (new_base + callee->reg_count > reg_stack_cap) {
                    u32 ncap = reg_stack_cap * 2U;
                    while (ncap < new_base + callee->reg_count) ncap *= 2U;
                    YSCRIPT_VAL* next = allocator_reallocate(&inst->base_alloc, regs, (u64)reg_stack_cap * sizeof(YSCRIPT_VAL), (u64)ncap * sizeof(YSCRIPT_VAL), _Alignof(YSCRIPT_VAL), MEMORY_TAG_GAME);
                    if (!next) { status = YSCRIPT_ERR_NO_MEMORY; goto done; }
                    regs = next;
                    reg_stack_cap = ncap;
                    fregs = regs + fr->reg_base;
                }
                memset(regs + new_base, 0, (size_t)callee->reg_count * sizeof(YSCRIPT_VAL));
                for (u32 a = 0; a < ins->src_b && a < callee->param_count; ++a) {
                    u32 pr = ir->params[callee->param_start + a].reg;
                    if (pr < callee->reg_count) regs[new_base + pr] = fregs[ir->arg_regs[ins->src_a + a]];
                }
                frames[sp++] = (YSCRIPT_VM_FRAME){
                    .func_idx = ins->imm_u32,
                    .pc = callee->entry_pc,
                    .dst_reg = ins->dst,
                    .reg_base = new_base,
                    .reg_count = callee->reg_count,
                };
                if (inst->dbg.enabled) line_force_check = true;
                break;
            }
            case YBC_JUMP:
                fr->pc = ins->imm_u32;
                if (inst->dbg.enabled && fr->pc <= prev_pc) {
                    inst->dbg.skip_bp_active = false;
                    line_force_check = true;
                }
                break;
            case YBC_BRANCH:
                fr->pc = val_as_bool(fregs[ins->src_a]) ? ins->src_b : ins->imm_u32;
                if (inst->dbg.enabled && fr->pc <= prev_pc) {
                    inst->dbg.skip_bp_active = false;
                    line_force_check = true;
                }
                break;
            case YBC_RETURN: {
                YSCRIPT_VAL ret = fregs[ins->src_a];
                u32 dst = fr->dst_reg;
                --sp;
                if (sp == 0) final_ret = ret;
                else if (dst != YSCRIPT_IR_NONE) regs[frames[sp - 1U].reg_base + dst] = ret;
                break;
            }
            case YBC_RETURN_VOID:
                --sp;
                if (sp == 0) final_ret = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_VOID};
                break;
            default:
                status = YSCRIPT_ERR_RUNTIME_TRAP;
                goto done;
        }
    }

done:
    inst->dbg.paused = false;
    inst->dbg.has_step = false;
    inst->dbg.skip_bp_active = false;
    inst->dbg.saved_frames = 0;
    inst->dbg.saved_sp = 0;
    inst->dbg.saved_max_depth = 0;
    inst->dbg.saved_regs = 0;
    inst->dbg.saved_reg_cap = 0;
    inst->dbg.has_saved_event = false;
    inst->last_fuel_used = fuel_used;
    allocator_free(&inst->base_alloc, frames, (u64)max_depth * sizeof(YSCRIPT_VM_FRAME));
    allocator_free(&inst->base_alloc, regs, (u64)reg_stack_cap * sizeof(YSCRIPT_VAL));
    vm_clear_temps(inst);
    if (out_ret) *out_ret = final_ret;
    return status;
}

E_YSCRIPT_STATUS yscript_vm_exec(
    YSCRIPT_VM_INSTANCE* inst,
    u32 func_idx,
    const YSCRIPT_VAL* args,
    u32 arg_count,
    const YSCRIPT_CALL_ARGS* call_args,
    YSCRIPT_VAL* out_ret) {
    if (!inst || !inst->bc || func_idx >= inst->bc->func_count) return YSCRIPT_ERR_INVALID_ARG;
    if (inst->dbg.paused) return YSCRIPT_STATUS_PAUSED;
    const YSCRIPT_BC_MODULE* bc = inst->bc;
    const YSCRIPT_IR* ir = bc->ir;

    u64 budget = (call_args && call_args->fuel_budget) ? call_args->fuel_budget : inst->default_tick_fuel;
    u32 max_depth = inst->max_call_depth ? inst->max_call_depth : 64U;
    YSCRIPT_VM_FRAME* frames = allocator_allocate(&inst->base_alloc, (u64)max_depth * sizeof(YSCRIPT_VM_FRAME), _Alignof(YSCRIPT_VM_FRAME), MEMORY_TAG_GAME);
    u32 reg_stack_cap = 256U;
    if (bc->funcs[func_idx].reg_count > reg_stack_cap) reg_stack_cap = bc->funcs[func_idx].reg_count;
    YSCRIPT_VAL* regs = allocator_allocate(&inst->base_alloc, (u64)reg_stack_cap * sizeof(YSCRIPT_VAL), _Alignof(YSCRIPT_VAL), MEMORY_TAG_GAME);
    if (!frames || !regs) {
        allocator_free(&inst->base_alloc, frames, (u64)max_depth * sizeof(YSCRIPT_VM_FRAME));
        allocator_free(&inst->base_alloc, regs, (u64)reg_stack_cap * sizeof(YSCRIPT_VAL));
        return YSCRIPT_ERR_NO_MEMORY;
    }

    const YSCRIPT_BC_FUNC* entry = &bc->funcs[func_idx];
    frames[0] = (YSCRIPT_VM_FRAME){
        .func_idx = func_idx,
        .pc = entry->entry_pc,
        .dst_reg = YSCRIPT_IR_NONE,
        .reg_base = 0,
        .reg_count = entry->reg_count,
    };
    for (u32 p = 0; p < entry->param_count && p < arg_count; ++p) {
        u32 pr = ir->params[entry->param_start + p].reg;
        if (pr < entry->reg_count) regs[pr] = args[p];
    }

    inst->exec_trace_count = 0;
    inst->exec_last_line = 0;
    inst->dbg.last_checked_line = 0;
    inst->dbg.skip_bp_active = false;
    ++inst->exec_call_seq;

    return vm_run_loop(inst, frames, 1U, max_depth, regs, reg_stack_cap, call_args, budget, budget, 0, true, out_ret);
}

// ---- Debugger API & pure watch evaluator ----

b8 yscript_vm_debug_set_enabled(YSCRIPT_VM_INSTANCE* inst, b8 enabled) {
    if (!inst) return false;
    inst->dbg.enabled = enabled;
    if (!enabled) {
        inst->dbg.pause_requested = false;
        inst->dbg.has_step = false;
        if (inst->dbg.paused) (void)yscript_vm_debug_abort(inst);
    }
    return true;
}

b8 yscript_vm_debug_set_breakpoints(YSCRIPT_VM_INSTANCE* inst, const u32* lines, u32 count) {
    if (!inst) return false;
    u32 out = 0;
    for (u32 i = 0; lines && i < count && out < YSCRIPT_DEBUG_MAX_BREAKPOINTS; ++i) {
        if (lines[i] == 0) continue;
        b8 dup = false;
        for (u32 j = 0; j < out; ++j) {
            if (inst->dbg.breakpoints[j] == lines[i]) { dup = true; break; }
        }
        if (!dup) inst->dbg.breakpoints[out++] = lines[i];
    }
    inst->dbg.breakpoint_count = out;
    return true;
}

b8 yscript_vm_debug_request_pause(YSCRIPT_VM_INSTANCE* inst) {
    if (!inst) return false;
    inst->dbg.enabled = true;
    inst->dbg.pause_requested = true;
    return true;
}

E_YSCRIPT_STATUS yscript_vm_debug_resume(YSCRIPT_VM_INSTANCE* inst, E_YSCRIPT_DEBUG_STEP mode) {
    if (!inst || !inst->dbg.paused) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_VM_DEBUG* dbg = &inst->dbg;
    YSCRIPT_VM_FRAME* frames = dbg->saved_frames;
    u32 sp = dbg->saved_sp;
    u32 max_depth = dbg->saved_max_depth;
    YSCRIPT_VAL* regs = dbg->saved_regs;
    u32 reg_cap = dbg->saved_reg_cap;
    YSCRIPT_CALL_ARGS cargs = dbg->saved_call_args;
    if (dbg->has_saved_event) cargs.event = &dbg->saved_event;
    u64 budget = dbg->saved_budget;
    u64 fuel_left = dbg->saved_fuel_left;
    u64 fuel_used = dbg->saved_fuel_used;

    dbg->paused = false;
    dbg->pause_requested = false;
    dbg->saved_frames = 0;
    dbg->saved_regs = 0;
    dbg->saved_sp = 0;
    dbg->skip_bp_active = true;
    dbg->skip_bp_line = dbg->paused_line;

    if (mode == YSCRIPT_DEBUG_CONTINUE) {
        dbg->has_step = false;
    } else {
        dbg->has_step = true;
        dbg->step_mode = mode;
        dbg->step_start_line = dbg->paused_line;
        dbg->step_start_depth = sp;
        dbg->step_start_func = dbg->paused_func_idx;
    }
    return vm_run_loop(inst, frames, sp, max_depth, regs, reg_cap, &cargs, budget, fuel_left, fuel_used, false, 0);
}

b8 yscript_vm_debug_abort(YSCRIPT_VM_INSTANCE* inst) {
    if (!inst) return false;
    YSCRIPT_VM_DEBUG* dbg = &inst->dbg;
    if (!dbg->paused && !dbg->saved_frames && !dbg->saved_regs) {
        dbg->pause_requested = false;
        dbg->has_step = false;
        return false;
    }
    if (dbg->saved_frames) allocator_free(&inst->base_alloc, dbg->saved_frames, (u64)dbg->saved_max_depth * sizeof(YSCRIPT_VM_FRAME));
    if (dbg->saved_regs) allocator_free(&inst->base_alloc, dbg->saved_regs, (u64)dbg->saved_reg_cap * sizeof(YSCRIPT_VAL));
    dbg->saved_frames = 0;
    dbg->saved_regs = 0;
    dbg->saved_sp = 0;
    dbg->saved_max_depth = 0;
    dbg->saved_reg_cap = 0;
    dbg->has_saved_event = false;
    dbg->paused = false;
    dbg->pause_requested = false;
    dbg->has_step = false;
    dbg->skip_bp_active = false;
    dbg->paused_line = 0;
    dbg->paused_func_idx = 0;
    vm_clear_temps(inst);
    return true;
}

b8 yscript_vm_debug_state_get(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_DEBUG_STATE* out_state) {
    if (!inst || !out_state) return false;
    *out_state = (YSCRIPT_DEBUG_STATE){
        .enabled = inst->dbg.enabled,
        .paused = inst->dbg.paused,
        .paused_line = inst->dbg.paused ? inst->dbg.paused_line : 0,
        .paused_func_idx = inst->dbg.paused ? inst->dbg.paused_func_idx : 0,
        .stack_depth = inst->dbg.paused ? inst->dbg.saved_sp : 0,
        .fuel_used = inst->last_fuel_used,
    };
    if (inst->dbg.paused && inst->bc && inst->bc->ir && inst->dbg.paused_func_idx < inst->bc->ir->func_count) {
        snprintf(out_state->paused_func, sizeof(out_state->paused_func), "%s", inst->bc->ir->funcs[inst->dbg.paused_func_idx].name);
    }
    return true;
}

u32 yscript_vm_debug_callstack_get(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_DEBUG_FRAME* out_frames, u32 max_frames) {
    if (!inst || !inst->dbg.paused || !inst->bc || !inst->bc->ir) return 0;
    const u32 depth = inst->dbg.saved_sp;
    const u32 count = (out_frames && max_frames < depth) ? max_frames : depth;
    if (!out_frames) return depth;
    const YSCRIPT_IR* ir = inst->bc->ir;
    for (u32 i = 0; i < count; ++i) {
        const YSCRIPT_VM_FRAME* fr = &inst->dbg.saved_frames[depth - 1U - i];
        u32 line = 0;
        if (i == 0) line = inst->dbg.paused_line;
        else if (fr->pc > 0 && fr->pc - 1U < inst->bc->code_count) line = inst->bc->code[fr->pc - 1U].line;
        else if (fr->pc < inst->bc->code_count) line = inst->bc->code[fr->pc].line;
        out_frames[i] = (YSCRIPT_DEBUG_FRAME){.func_idx = fr->func_idx, .line = line, .pc = fr->pc};
        if (fr->func_idx < ir->func_count) {
            snprintf(out_frames[i].func_name, sizeof(out_frames[i].func_name), "%s", ir->funcs[fr->func_idx].name);
        }
    }
    return count;
}

u32 yscript_vm_debug_locals_get(const YSCRIPT_VM_INSTANCE* inst, u32 frame_depth, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    if (!inst || !inst->dbg.paused || !inst->bc || !inst->bc->ir) return 0;
    if (frame_depth >= inst->dbg.saved_sp) return 0;
    const YSCRIPT_IR* ir = inst->bc->ir;
    const YSCRIPT_VM_FRAME* fr = &inst->dbg.saved_frames[inst->dbg.saved_sp - 1U - frame_depth];
    if (fr->func_idx >= ir->func_count) return 0;
    const YSCRIPT_IR_FUNC* fn = &ir->funcs[fr->func_idx];
    const YSCRIPT_VAL* fregs = inst->dbg.saved_regs + fr->reg_base;
    u32 frame_line = (frame_depth == 0) ? inst->dbg.paused_line : (fr->pc > 0 && fr->pc - 1U < inst->bc->code_count ? inst->bc->code[fr->pc - 1U].line : 0);

    u32 out = 0;
    for (u32 p = 0; p < fn->param_count; ++p) {
        if (out_vars && out >= max_vars) break;
        const YSCRIPT_IR_PARAM* pr = &ir->params[fn->param_start + p];
        if (out_vars) {
            YSCRIPT_DEBUG_VAR* dv = &out_vars[out];
            *dv = (YSCRIPT_DEBUG_VAR){.is_param = true};
            snprintf(dv->name, sizeof(dv->name), "%s", pr->name);
            snprintf(dv->type_name, sizeof(dv->type_name), "%s", yscript_ir_type_name(pr->type));
            if (pr->reg < fr->reg_count) format_val(inst, fregs[pr->reg], dv->value, sizeof(dv->value));
            else snprintf(dv->value, sizeof(dv->value), "<optimized out>");
        }
        ++out;
    }
    for (u32 l = 0; l < fn->local_count; ++l) {
        const YSCRIPT_IR_LOCAL* loc = &ir->locals[fn->local_start + l];
        if (frame_line > 0 && loc->decl_line > frame_line) continue;
        if (out_vars && out >= max_vars) break;
        if (out_vars) {
            YSCRIPT_DEBUG_VAR* dv = &out_vars[out];
            *dv = (YSCRIPT_DEBUG_VAR){.is_const = loc->is_const};
            snprintf(dv->name, sizeof(dv->name), "%s", loc->name);
            snprintf(dv->type_name, sizeof(dv->type_name), "%s", yscript_ir_type_name(loc->type));
            if (loc->reg < fr->reg_count && fregs[loc->reg].type != YSCRIPT_TYPE_VOID) {
                format_val(inst, fregs[loc->reg], dv->value, sizeof(dv->value));
            } else {
                snprintf(dv->value, sizeof(dv->value), "<optimized out>");
            }
        }
        ++out;
    }
    return out;
}

u32 yscript_vm_debug_globals_get(const YSCRIPT_VM_INSTANCE* inst, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    if (!inst || !inst->bc || !inst->bc->ir) return 0;
    const YSCRIPT_IR* ir = inst->bc->ir;
    const u32 count = (out_vars && max_vars < ir->global_count) ? max_vars : ir->global_count;
    if (!out_vars) return ir->global_count;
    for (u32 g = 0; g < count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
        YSCRIPT_DEBUG_VAR* dv = &out_vars[g];
        *dv = (YSCRIPT_DEBUG_VAR){.is_global = true, .is_const = gl->is_const};
        snprintf(dv->name, sizeof(dv->name), "%s", gl->name);
        snprintf(dv->type_name, sizeof(dv->type_name), "%s", yscript_ir_type_name(gl->type));
        if (g < inst->global_count) format_val(inst, inst->globals[g], dv->value, sizeof(dv->value));
        else snprintf(dv->value, sizeof(dv->value), "<none>");
    }
    return count;
}

// Pure read-only AST watch expression evaluator (never mutates VM globals/locals/world state).
typedef struct WATCH_CTX {
    const YSCRIPT_VM_INSTANCE* inst;
    const YSCRIPT_AST* ast;
    const YSCRIPT_VM_FRAME* frame;
    b8 has_frame;
    b8 failed;
    char err[96];
    char str_pool[8][128];
    u32 str_pool_used;
} WATCH_CTX;

static void watch_span_copy(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, char* out, u32 cap) {
    u32 n = sp.length < cap - 1U ? sp.length : cap - 1U;
    if (n > 0) memcpy(out, ast->source + sp.offset, n);
    out[n] = '\0';
}

static b8 watch_resolve_ident(const WATCH_CTX* w, const char* name, YSCRIPT_VAL* out) {
    const YSCRIPT_IR* ir = w->inst->bc->ir;
    if (strcmp(name, "self") == 0) {
        *out = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ENTITY, .as.entity = w->inst->entity};
        return true;
    }
    if (w->has_frame && w->frame->func_idx < ir->func_count) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[w->frame->func_idx];
        const YSCRIPT_VAL* fregs = w->inst->dbg.saved_regs + w->frame->reg_base;
        for (u32 l = fn->local_count; l > 0; --l) {
            const YSCRIPT_IR_LOCAL* loc = &ir->locals[fn->local_start + l - 1U];
            if (strcmp(loc->name, name) == 0 && loc->reg < w->frame->reg_count && fregs[loc->reg].type != YSCRIPT_TYPE_VOID) {
                *out = fregs[loc->reg];
                return true;
            }
        }
        for (u32 p = 0; p < fn->param_count; ++p) {
            const YSCRIPT_IR_PARAM* pr = &ir->params[fn->param_start + p];
            if (strcmp(pr->name, name) == 0 && pr->reg < w->frame->reg_count) {
                *out = fregs[pr->reg];
                return true;
            }
        }
    }
    for (u32 g = 0; g < ir->global_count && g < w->inst->global_count; ++g) {
        if (strcmp(ir->globals[g].name, name) == 0) {
            *out = w->inst->globals[g];
            return true;
        }
    }
    return false;
}

static YSCRIPT_VAL watch_eval_node(WATCH_CTX* w, u32 node_idx) {
    YSCRIPT_VAL res = {.type = YSCRIPT_TYPE_VOID};
    if (w->failed || node_idx == YSCRIPT_AST_NONE || node_idx >= w->ast->node_count) { w->failed = true; return res; }
    const YSCRIPT_NODE* n = &w->ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_GROUP:
            return n->child_count >= 1U ? watch_eval_node(w, w->ast->children[n->child_start]) : res;
        case YNODE_LIT_INT:
            return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = n->int_val};
        case YNODE_LIT_FLOAT:
            return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = n->float_val};
        case YNODE_LIT_BOOL:
            return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = n->bool_val};
        case YNODE_LIT_STRING: {
            if (w->str_pool_used >= 8U) { w->failed = true; snprintf(w->err, sizeof(w->err), "Too many strings"); return res; }
            char* dst = w->str_pool[w->str_pool_used++];
            const char* s = w->ast->source + n->raw.offset;
            u32 len = n->raw.length;
            u32 i = (len >= 2U && s[0] == '"') ? 1U : 0U;
            u32 end = (len >= 2U && s[len - 1U] == '"') ? len - 1U : len;
            u32 out = 0;
            while (i < end && out + 1U < 128U) dst[out++] = s[i++];
            dst[out] = '\0';
            // Encode pool slot using negative-ish sentinel in str_id range not colliding with VM flags.
            return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_STRING, .as.str_id = 0x20000000U | (w->str_pool_used - 1U)};
        }
        case YNODE_IDENT: {
            char name[64];
            watch_span_copy(w->ast, n->name, name, sizeof(name));
            if (!watch_resolve_ident(w, name, &res)) {
                w->failed = true;
                snprintf(w->err, sizeof(w->err), "Unknown '%s'", name);
            }
            return res;
        }
        case YNODE_FIELD: {
            YSCRIPT_VAL obj = watch_eval_node(w, w->ast->children[n->child_start]);
            if (w->failed) return res;
            char fn[16];
            watch_span_copy(w->ast, n->name, fn, sizeof(fn));
            i32 idx = -1;
            if (strcmp(fn, "x") == 0 || strcmp(fn, "r") == 0) idx = 0;
            else if (strcmp(fn, "y") == 0 || strcmp(fn, "g") == 0) idx = 1;
            else if (strcmp(fn, "z") == 0 || strcmp(fn, "b") == 0) idx = 2;
            else if (strcmp(fn, "w") == 0 || strcmp(fn, "a") == 0) idx = 3;
            if (idx < 0 || !val_is_vec(obj)) { w->failed = true; snprintf(w->err, sizeof(w->err), "No field '.%s'", fn); return res; }
            return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)obj.as.vec[idx]};
        }
        case YNODE_INDEX: {
            YSCRIPT_VAL obj = watch_eval_node(w, w->ast->children[n->child_start]);
            YSCRIPT_VAL idxv = watch_eval_node(w, w->ast->children[n->child_start + 1U]);
            if (w->failed) return res;
            YSCRIPT_VM_ARR* arr = (obj.type == YSCRIPT_TYPE_ARRAY) ? vm_get_arr((YSCRIPT_VM_INSTANCE*)w->inst, obj.as.arr_id) : 0;
            i64 idx = val_as_i64(idxv);
            if (!arr || idx < 0 || (u64)idx >= (u64)arr->count) { w->failed = true; snprintf(w->err, sizeof(w->err), "Index out of bounds"); return res; }
            return arr->items[(u32)idx];
        }
        case YNODE_UNARY: {
            YSCRIPT_VAL v = watch_eval_node(w, w->ast->children[n->child_start]);
            if (w->failed) return res;
            if (n->op == YOP_NOT) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = !val_as_bool(v)};
            if (val_is_vec(v)) { for (u32 i = 0; i < 4U; ++i) v.as.vec[i] = -v.as.vec[i]; return v; }
            if (val_is_float(v)) return (YSCRIPT_VAL){.type = v.type, .as.f = -v.as.f};
            return (YSCRIPT_VAL){.type = v.type, .as.i = -v.as.i};
        }
        case YNODE_BINARY: {
            E_YSCRIPT_AST_OP aop = (E_YSCRIPT_AST_OP)n->op;
            YSCRIPT_VAL lhs = watch_eval_node(w, w->ast->children[n->child_start]);
            if (w->failed) return res;
            if (aop == YOP_AND) {
                if (!val_as_bool(lhs)) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = false};
                return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = val_as_bool(watch_eval_node(w, w->ast->children[n->child_start + 1U]))};
            }
            if (aop == YOP_OR) {
                if (val_as_bool(lhs)) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = true};
                return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = val_as_bool(watch_eval_node(w, w->ast->children[n->child_start + 1U]))};
            }
            YSCRIPT_VAL rhs = watch_eval_node(w, w->ast->children[n->child_start + 1U]);
            if (w->failed) return res;
            E_YSCRIPT_BC_OP bop = YBC_NOP;
            switch (aop) {
                case YOP_ADD: bop = YBC_ADD; break;
                case YOP_SUB: bop = YBC_SUB; break;
                case YOP_MUL: bop = YBC_MUL; break;
                case YOP_DIV: bop = YBC_DIV; break;
                case YOP_MOD: bop = YBC_MOD; break;
                case YOP_EQ:  bop = YBC_EQ;  break;
                case YOP_NE:  bop = YBC_NE;  break;
                case YOP_LT:  bop = YBC_LT;  break;
                case YOP_LE:  bop = YBC_LE;  break;
                case YOP_GT:  bop = YBC_GT;  break;
                case YOP_GE:  bop = YBC_GE;  break;
                default: w->failed = true; return res;
            }
            if ((bop == YBC_EQ || bop == YBC_NE || bop == YBC_LT || bop == YBC_LE || bop == YBC_GT || bop == YBC_GE) &&
                lhs.type == YSCRIPT_TYPE_STRING && rhs.type == YSCRIPT_TYPE_STRING) {
                const char* sa = (lhs.as.str_id & 0x20000000U) ? w->str_pool[lhs.as.str_id & 7U] : yscript_vm_val_cstr(w->inst, lhs, 0);
                const char* sb = (rhs.as.str_id & 0x20000000U) ? w->str_pool[rhs.as.str_id & 7U] : yscript_vm_val_cstr(w->inst, rhs, 0);
                int cmp = strcmp(sa, sb);
                b8 b = (bop == YBC_EQ) ? (cmp == 0) : (bop == YBC_NE) ? (cmp != 0) : (bop == YBC_LT) ? (cmp < 0) : (bop == YBC_LE) ? (cmp <= 0) : (bop == YBC_GT) ? (cmp > 0) : (cmp >= 0);
                return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_BOOL, .as.b = b};
            }
            if (bop == YBC_ADD && (lhs.type == YSCRIPT_TYPE_STRING || rhs.type == YSCRIPT_TYPE_STRING)) {
                w->failed = true;
                snprintf(w->err, sizeof(w->err), "String concat unsupported");
                return res;
            }
            E_YSCRIPT_STATUS st = exec_binary((YSCRIPT_VM_INSTANCE*)w->inst, bop, lhs, rhs, &res);
            if (st != YSCRIPT_OK) { w->failed = true; snprintf(w->err, sizeof(w->err), "%s", yscript_status_name(st)); }
            return res;
        }
        case YNODE_CALL: {
            const YSCRIPT_NODE* cn = &w->ast->nodes[w->ast->children[n->child_start]];
            if (cn->kind != YNODE_IDENT) { w->failed = true; snprintf(w->err, sizeof(w->err), "Pure calls only"); return res; }
            char fn[64];
            watch_span_copy(w->ast, cn->name, fn, sizeof(fn));
            u32 argc = n->child_count - 1U;
            if (argc > 4U) { w->failed = true; snprintf(w->err, sizeof(w->err), "Too many args"); return res; }
            YSCRIPT_VAL args[4] = {0};
            for (u32 i = 0; i < argc; ++i) {
                args[i] = watch_eval_node(w, w->ast->children[n->child_start + 1U + i]);
                if (w->failed) return res;
            }
            if (strcmp(fn, "len") == 0 && argc >= 1) {
                if (args[0].type == YSCRIPT_TYPE_ARRAY) {
                    YSCRIPT_VM_ARR* arr = vm_get_arr((YSCRIPT_VM_INSTANCE*)w->inst, args[0].as.arr_id);
                    return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = arr ? (i64)arr->count : 0};
                }
                if (args[0].type == YSCRIPT_TYPE_STRING) {
                    if (args[0].as.str_id & 0x20000000U) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i64)strlen(w->str_pool[args[0].as.str_id & 7U])};
                    u32 sl = 0;
                    (void)yscript_vm_val_cstr(w->inst, args[0], &sl);
                    return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I32, .as.i = (i64)sl};
                }
            }
            if (strcmp(fn, "abs") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = fabs(val_as_f64(args[0]))};
            if (strcmp(fn, "sin") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = sin(val_as_f64(args[0]))};
            if (strcmp(fn, "cos") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = cos(val_as_f64(args[0]))};
            if (strcmp(fn, "tan") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = tan(val_as_f64(args[0]))};
            if (strcmp(fn, "sqrt") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = sqrt(val_as_f64(args[0]))};
            if (strcmp(fn, "floor") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = floor(val_as_f64(args[0]))};
            if (strcmp(fn, "ceil") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = ceil(val_as_f64(args[0]))};
            if (strcmp(fn, "min") == 0 && argc >= 2) { f64 a = val_as_f64(args[0]), b = val_as_f64(args[1]); return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a < b ? a : b}; }
            if (strcmp(fn, "max") == 0 && argc >= 2) { f64 a = val_as_f64(args[0]), b = val_as_f64(args[1]); return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a > b ? a : b}; }
            if (strcmp(fn, "clamp") == 0 && argc >= 3) { f64 x = val_as_f64(args[0]), lo = val_as_f64(args[1]), hi = val_as_f64(args[2]); return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = x < lo ? lo : (x > hi ? hi : x)}; }
            if (strcmp(fn, "lerp") == 0 && argc >= 3) { f64 a = val_as_f64(args[0]), b = val_as_f64(args[1]), t = val_as_f64(args[2]); return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = a + (b - a) * t}; }
            if (strcmp(fn, "vec3_length") == 0 && argc >= 1) return (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)Vector3_length(val_as_vec3(args[0]))};
            if (strcmp(fn, "Vector2") == 0 || strcmp(fn, "Vec2") == 0) {
                YSCRIPT_VAL v = {.type = YSCRIPT_TYPE_VEC2};
                for (u32 i = 0; i < argc && i < 2U; ++i) v.as.vec[i] = (f32)val_as_f64(args[i]);
                return v;
            }
            if (strcmp(fn, "Vector3") == 0 || strcmp(fn, "Vec3") == 0) {
                YSCRIPT_VAL v = {.type = YSCRIPT_TYPE_VEC3};
                for (u32 i = 0; i < argc && i < 3U; ++i) v.as.vec[i] = (f32)val_as_f64(args[i]);
                return v;
            }
            if (strcmp(fn, "Vector4") == 0 || strcmp(fn, "Vec4") == 0 || strcmp(fn, "Quat") == 0 || strcmp(fn, "Color") == 0) {
                u8 vt = strcmp(fn, "Quat") == 0 ? YSCRIPT_TYPE_QUAT : (strcmp(fn, "Color") == 0 ? YSCRIPT_TYPE_COLOR : YSCRIPT_TYPE_VEC4);
                YSCRIPT_VAL v = {.type = vt};
                if (vt == YSCRIPT_TYPE_QUAT || vt == YSCRIPT_TYPE_COLOR) v.as.vec[3] = 1.0f;
                for (u32 i = 0; i < argc && i < 4U; ++i) v.as.vec[i] = (f32)val_as_f64(args[i]);
                return v;
            }
            w->failed = true;
            snprintf(w->err, sizeof(w->err), "Unsupported call '%s'", fn);
            return res;
        }
        default:
            w->failed = true;
            snprintf(w->err, sizeof(w->err), "Invalid expression");
            return res;
    }
}

b8 yscript_vm_debug_eval_watch(const YSCRIPT_VM_INSTANCE* inst, u32 frame_depth, const char* expr, char* out_value, u32 out_cap, char* out_type, u32 out_type_cap) {
    if (out_value && out_cap > 0) out_value[0] = '\0';
    if (out_type && out_type_cap > 0) out_type[0] = '\0';
    if (!inst || !expr || !expr[0] || !inst->bc || !inst->bc->ir) return false;

    char wrapped[560];
    int n = snprintf(wrapped, sizeof(wrapped), "func _w() { return (%s); }", expr);
    if (n <= 0 || (u64)n >= sizeof(wrapped)) {
        if (out_value && out_cap > 0) snprintf(out_value, out_cap, "<expr too long>");
        return false;
    }

    YSCRIPT_AST* ast = yscript_parse(wrapped, (u64)n, &inst->base_alloc);
    if (!ast || ast->diagnostic_count > 0 || ast->root == YSCRIPT_AST_NONE) {
        if (out_value && out_cap > 0) snprintf(out_value, out_cap, "<syntax error>");
        yscript_ast_destroy(ast);
        return false;
    }
    const YSCRIPT_NODE* root = &ast->nodes[ast->root];
    if (root->child_count < 1U) { yscript_ast_destroy(ast); return false; }
    const YSCRIPT_NODE* fn = &ast->nodes[ast->children[root->child_start]];
    if (fn->child_count < 1U) { yscript_ast_destroy(ast); return false; }
    const YSCRIPT_NODE* blk = &ast->nodes[ast->children[fn->child_start + fn->child_count - 1U]];
    if (blk->child_count < 1U) { yscript_ast_destroy(ast); return false; }
    const YSCRIPT_NODE* ret = &ast->nodes[ast->children[blk->child_start]];
    if (ret->kind != YNODE_RETURN || ret->child_count < 1U) { yscript_ast_destroy(ast); return false; }

    WATCH_CTX w = {.inst = inst, .ast = ast};
    if (inst->dbg.paused && frame_depth < inst->dbg.saved_sp) {
        w.frame = &inst->dbg.saved_frames[inst->dbg.saved_sp - 1U - frame_depth];
        w.has_frame = true;
    }
    YSCRIPT_VAL val = watch_eval_node(&w, ast->children[ret->child_start]);
    yscript_ast_destroy(ast);

    if (w.failed) {
        if (out_value && out_cap > 0) snprintf(out_value, out_cap, "<%s>", w.err[0] ? w.err : "error");
        return false;
    }
    if (out_value && out_cap > 0) {
        if (val.type == YSCRIPT_TYPE_STRING && (val.as.str_id & 0x20000000U)) {
            snprintf(out_value, out_cap, "%s", w.str_pool[val.as.str_id & 7U]);
        } else {
            format_val(inst, val, out_value, out_cap);
        }
    }
    if (out_type && out_type_cap > 0) {
        snprintf(out_type, out_type_cap, "%s", yscript_ir_type_name((E_YSCRIPT_IR_TYPE)val.type));
    }
    return true;
}
