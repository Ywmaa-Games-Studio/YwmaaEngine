#include "yscript_ast.h"
#include "scripting/yscript_backend.h"
#include "scripting/yscript_ir.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct LOCAL_VAR {
    char name[YSCRIPT_IR_NAME_MAX];
    E_YSCRIPT_IR_TYPE type;
    u32 reg;
    u32 depth;
    b8 is_const;
} LOCAL_VAR;

typedef struct LOOP_FRAME {
    u32 break_blk;
    u32 continue_blk;
} LOOP_FRAME;

typedef struct LOWER_CTX {
    ALLOCATOR alloc;
    const YSCRIPT_AST* ast;
    YSCRIPT_IR* ir;
    char* err_buf;
    u32 err_cap;
    b8 failed;

    u32 cur_func;
    u32 cur_blk;
    u32 cur_depth;

    LOCAL_VAR* locals;
    u32 local_count;
    u32 local_cap;

    LOOP_FRAME* loops;
    u32 loop_count;
    u32 loop_cap;
} LOWER_CTX;

static void lower_err(LOWER_CTX* c, u32 line, const char* fmt, ...) {
    if (c->failed) return;
    c->failed = true;
    if (!c->err_buf || c->err_cap == 0) return;
    char msg[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    if (line > 0) snprintf(c->err_buf, c->err_cap, "line %u: %s", line, msg);
    else snprintf(c->err_buf, c->err_cap, "%s", msg);
}

static void span_copy_z(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, char* out, u32 cap) {
    if (!out || cap == 0) return;
    u32 n = sp.length;
    if (n >= cap) n = cap - 1U;
    if (n > 0) memcpy(out, ast->source + sp.offset, n);
    out[n] = '\0';
}

static b8 span_eq_cstr(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, const char* s) {
    size_t len = strlen(s);
    return (u64)sp.length == (u64)len && memcmp(ast->source + sp.offset, s, len) == 0;
}

static u32 unescape_string(const YSCRIPT_AST* ast, YSCRIPT_SPAN raw, char* out, u32 cap) {
    if (!out || cap == 0) return 0;
    u32 len = 0;
    const char* s = ast->source + raw.offset;
    u32 n = raw.length;
    u32 i = (n >= 2U && s[0] == '"') ? 1U : 0U;
    u32 end = (n >= 2U && s[n - 1U] == '"') ? (n - 1U) : n;
    while (i < end && len + 1U < cap) {
        char ch = s[i++];
        if (ch == '\\' && i < end) {
            char esc = s[i++];
            switch (esc) {
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case '\\': ch = '\\'; break;
                case '"': ch = '"'; break;
                case '0': ch = '\0'; break;
                default: ch = esc; break;
            }
        }
        out[len++] = ch;
    }
    out[len] = '\0';
    return len;
}

static E_YSCRIPT_IR_TYPE parse_type_name(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp) {
    if (sp.length == 0) return YSCRIPT_TYPE_VOID;
    if (span_eq_cstr(ast, sp, "void")) return YSCRIPT_TYPE_VOID;
    if (span_eq_cstr(ast, sp, "bool")) return YSCRIPT_TYPE_BOOL;
    if (span_eq_cstr(ast, sp, "int") || span_eq_cstr(ast, sp, "i32")) return YSCRIPT_TYPE_I32;
    if (span_eq_cstr(ast, sp, "int64") || span_eq_cstr(ast, sp, "i64")) return YSCRIPT_TYPE_I64;
    if (span_eq_cstr(ast, sp, "float") || span_eq_cstr(ast, sp, "f32")) return YSCRIPT_TYPE_F32;
    if (span_eq_cstr(ast, sp, "float64") || span_eq_cstr(ast, sp, "f64")) return YSCRIPT_TYPE_F64;
    if (span_eq_cstr(ast, sp, "Vector2") || span_eq_cstr(ast, sp, "Vec2")) return YSCRIPT_TYPE_VEC2;
    if (span_eq_cstr(ast, sp, "Vector3") || span_eq_cstr(ast, sp, "Vec3")) return YSCRIPT_TYPE_VEC3;
    if (span_eq_cstr(ast, sp, "Vector4") || span_eq_cstr(ast, sp, "Vec4")) return YSCRIPT_TYPE_VEC4;
    if (span_eq_cstr(ast, sp, "Quat") || span_eq_cstr(ast, sp, "Quaternion")) return YSCRIPT_TYPE_QUAT;
    if (span_eq_cstr(ast, sp, "Color")) return YSCRIPT_TYPE_COLOR;
    if (span_eq_cstr(ast, sp, "string")) return YSCRIPT_TYPE_STRING;
    if (span_eq_cstr(ast, sp, "Entity")) return YSCRIPT_TYPE_ENTITY;
    if (span_eq_cstr(ast, sp, "Name") || span_eq_cstr(ast, sp, "yname")) return YSCRIPT_TYPE_NAME;
    if (span_eq_cstr(ast, sp, "Array")) return YSCRIPT_TYPE_ARRAY;
    return YSCRIPT_TYPE_COUNT;
}

static i32 lifecycle_from_name(const char* name) {
    if (strcmp(name, "on_create") == 0) return (i32)YSCRIPT_LIFECYCLE_ON_CREATE;
    if (strcmp(name, "on_fixed_update") == 0) return (i32)YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE;
    if (strcmp(name, "on_update") == 0) return (i32)YSCRIPT_LIFECYCLE_ON_UPDATE;
    if (strcmp(name, "on_event") == 0) return (i32)YSCRIPT_LIFECYCLE_ON_EVENT;
    if (strcmp(name, "on_destroy") == 0) return (i32)YSCRIPT_LIFECYCLE_ON_DESTROY;
    return -1;
}

static E_YSCRIPT_HOST_BUILTIN lookup_host_builtin(const char* name) {
    for (u32 i = 1U; i < (u32)YSCRIPT_HOST_COUNT; ++i) {
        if (strcmp(name, yscript_host_builtin_name((E_YSCRIPT_HOST_BUILTIN)i)) == 0) {
            return (E_YSCRIPT_HOST_BUILTIN)i;
        }
    }
    return YSCRIPT_HOST_NONE;
}

static i32 lookup_ctor_type(const char* name) {
    if (strcmp(name, "Vector2") == 0 || strcmp(name, "Vec2") == 0) return (i32)YSCRIPT_TYPE_VEC2;
    if (strcmp(name, "Vector3") == 0 || strcmp(name, "Vec3") == 0) return (i32)YSCRIPT_TYPE_VEC3;
    if (strcmp(name, "Vector4") == 0 || strcmp(name, "Vec4") == 0) return (i32)YSCRIPT_TYPE_VEC4;
    if (strcmp(name, "Quat") == 0 || strcmp(name, "Quaternion") == 0) return (i32)YSCRIPT_TYPE_QUAT;
    if (strcmp(name, "Color") == 0) return (i32)YSCRIPT_TYPE_COLOR;
    return -1;
}

static i32 field_index_of(const char* name) {
    if (strcmp(name, "x") == 0 || strcmp(name, "r") == 0) return 0;
    if (strcmp(name, "y") == 0 || strcmp(name, "g") == 0) return 1;
    if (strcmp(name, "z") == 0 || strcmp(name, "b") == 0) return 2;
    if (strcmp(name, "w") == 0 || strcmp(name, "a") == 0) return 3;
    return -1;
}

static u32 find_global(const LOWER_CTX* c, const char* name) {
    for (u32 i = 0; i < c->ir->global_count; ++i) {
        if (strcmp(c->ir->globals[i].name, name) == 0) return i;
    }
    return YSCRIPT_IR_NONE;
}

static u32 find_func(const LOWER_CTX* c, const char* name) {
    for (u32 i = 0; i < c->ir->func_count; ++i) {
        if (strcmp(c->ir->funcs[i].name, name) == 0) return i;
    }
    return YSCRIPT_IR_NONE;
}

static u32 find_local(const LOWER_CTX* c, const char* name) {
    for (u32 i = c->local_count; i > 0; --i) {
        if (strcmp(c->locals[i - 1U].name, name) == 0) return i - 1U;
    }
    return YSCRIPT_IR_NONE;
}

static b8 grow_locals(LOWER_CTX* c) {
    if (c->local_count < c->local_cap) return true;
    u32 new_cap = c->local_cap ? (c->local_cap * 2U) : 32U;
    LOCAL_VAR* next = allocator_reallocate(&c->alloc, c->locals, (u64)c->local_cap * sizeof(LOCAL_VAR), (u64)new_cap * sizeof(LOCAL_VAR), _Alignof(LOCAL_VAR), MEMORY_TAG_GAME);
    if (!next) { lower_err(c, 0, "Out of memory."); return false; }
    c->locals = next;
    c->local_cap = new_cap;
    return true;
}

static b8 push_loop(LOWER_CTX* c, u32 break_blk, u32 continue_blk) {
    if (c->loop_count >= c->loop_cap) {
        u32 new_cap = c->loop_cap ? (c->loop_cap * 2U) : 8U;
        LOOP_FRAME* next = allocator_reallocate(&c->alloc, c->loops, (u64)c->loop_cap * sizeof(LOOP_FRAME), (u64)new_cap * sizeof(LOOP_FRAME), _Alignof(LOOP_FRAME), MEMORY_TAG_GAME);
        if (!next) { lower_err(c, 0, "Out of memory."); return false; }
        c->loops = next;
        c->loop_cap = new_cap;
    }
    c->loops[c->loop_count++] = (LOOP_FRAME){.break_blk = break_blk, .continue_blk = continue_blk};
    return true;
}

static u32 new_reg(LOWER_CTX* c) {
    return c->ir->funcs[c->cur_func].reg_count++;
}

static u32 new_block(LOWER_CTX* c, u32 line, u32 ast_node) {
    u32 blk = yscript_ir_add_block(c->ir, &(YSCRIPT_IR_BLOCK){
        .inst_start = c->ir->inst_count,
        .inst_count = 0,
        .term = YSCRIPT_TERM_NONE,
        .cond_reg = YSCRIPT_IR_NONE,
        .ret_reg = YSCRIPT_IR_NONE,
        .succ_true = YSCRIPT_IR_NONE,
        .succ_false = YSCRIPT_IR_NONE,
        .line = line,
        .ast_node = ast_node,
    });
    if (blk != YSCRIPT_IR_NONE) {
        c->ir->funcs[c->cur_func].block_count++;
    }
    return blk;
}

static void switch_block(LOWER_CTX* c, u32 blk) {
    c->cur_blk = blk;
    c->ir->blocks[blk].inst_start = c->ir->inst_count;
    c->ir->blocks[blk].inst_count = 0;
}

static void emit_inst(LOWER_CTX* c, const YSCRIPT_IR_INST* inst) {
    if (c->failed || c->cur_blk == YSCRIPT_IR_NONE) return;
    if (c->ir->blocks[c->cur_blk].term != YSCRIPT_TERM_NONE) return;
    (void)yscript_ir_add_inst(c->ir, inst);
    c->ir->blocks[c->cur_blk].inst_count++;
}

static b8 blk_is_terminated(const LOWER_CTX* c, u32 blk) {
    return blk == YSCRIPT_IR_NONE || c->ir->blocks[blk].term != YSCRIPT_TERM_NONE;
}

static void emit_jump(LOWER_CTX* c, u32 target) {
    if (blk_is_terminated(c, c->cur_blk)) return;
    YSCRIPT_IR_BLOCK* b = &c->ir->blocks[c->cur_blk];
    b->term = YSCRIPT_TERM_JUMP;
    b->succ_true = target;
}

static void emit_branch(LOWER_CTX* c, u32 cond_reg, u32 t_blk, u32 f_blk) {
    if (blk_is_terminated(c, c->cur_blk)) return;
    YSCRIPT_IR_BLOCK* b = &c->ir->blocks[c->cur_blk];
    b->term = YSCRIPT_TERM_BRANCH;
    b->cond_reg = cond_reg;
    b->succ_true = t_blk;
    b->succ_false = f_blk;
}

static void emit_ret(LOWER_CTX* c, u32 reg) {
    if (blk_is_terminated(c, c->cur_blk)) return;
    YSCRIPT_IR_BLOCK* b = &c->ir->blocks[c->cur_blk];
    b->term = YSCRIPT_TERM_RETURN;
    b->ret_reg = reg;
}

static void emit_ret_void(LOWER_CTX* c) {
    if (blk_is_terminated(c, c->cur_blk)) return;
    c->ir->blocks[c->cur_blk].term = YSCRIPT_TERM_RETURN_VOID;
}

static b8 is_float_type(E_YSCRIPT_IR_TYPE t) { return t == YSCRIPT_TYPE_F32 || t == YSCRIPT_TYPE_F64; }
static b8 is_int_type(E_YSCRIPT_IR_TYPE t) { return t == YSCRIPT_TYPE_I32 || t == YSCRIPT_TYPE_I64; }
static b8 is_vec_type(E_YSCRIPT_IR_TYPE t) { return t == YSCRIPT_TYPE_VEC2 || t == YSCRIPT_TYPE_VEC3 || t == YSCRIPT_TYPE_VEC4 || t == YSCRIPT_TYPE_QUAT || t == YSCRIPT_TYPE_COLOR; }

static E_YSCRIPT_IR_TYPE promote_num(E_YSCRIPT_IR_TYPE a, E_YSCRIPT_IR_TYPE b) {
    if (a == YSCRIPT_TYPE_STRING || b == YSCRIPT_TYPE_STRING) return YSCRIPT_TYPE_STRING;
    if (is_vec_type(a)) return a;
    if (is_vec_type(b)) return b;
    if (a == YSCRIPT_TYPE_F64 || b == YSCRIPT_TYPE_F64) return YSCRIPT_TYPE_F64;
    if (a == YSCRIPT_TYPE_F32 || b == YSCRIPT_TYPE_F32) return YSCRIPT_TYPE_F32;
    if (a == YSCRIPT_TYPE_I64 || b == YSCRIPT_TYPE_I64) return YSCRIPT_TYPE_I64;
    if (is_int_type(a) || is_int_type(b)) return YSCRIPT_TYPE_I32;
    return YSCRIPT_TYPE_I32;
}

// Evaluates constant literal initializers for YSTRUCT_DESC default values.
static b8 eval_const_expr(const YSCRIPT_AST* ast, u32 node_idx, E_YSCRIPT_IR_TYPE* out_type, YSCRIPT_IR_VALUE* out_val) {
    if (node_idx == YSCRIPT_AST_NONE) return false;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    *out_val = (YSCRIPT_IR_VALUE){0};
    switch (n->kind) {
        case YNODE_LIT_BOOL:
            *out_type = YSCRIPT_TYPE_BOOL;
            out_val->b = n->bool_val;
            out_val->i = n->bool_val ? 1 : 0;
            return true;
        case YNODE_LIT_INT:
            if (n->int_val > INT32_MAX || n->int_val < INT32_MIN) *out_type = YSCRIPT_TYPE_I64;
            else *out_type = YSCRIPT_TYPE_I32;
            out_val->i = n->int_val;
            out_val->f = (f64)n->int_val;
            return true;
        case YNODE_LIT_FLOAT:
            *out_type = YSCRIPT_TYPE_F32;
            out_val->f = n->float_val;
            return true;
        case YNODE_LIT_STRING:
            *out_type = YSCRIPT_TYPE_STRING;
            unescape_string(ast, n->raw, out_val->str, sizeof(out_val->str));
            return true;
        case YNODE_GROUP:
            return (n->child_count >= 1U) ? eval_const_expr(ast, ast->children[n->child_start], out_type, out_val) : false;
        case YNODE_UNARY: {
            if (n->child_count < 1U) return false;
            E_YSCRIPT_IR_TYPE it = YSCRIPT_TYPE_VOID;
            YSCRIPT_IR_VALUE iv = {0};
            if (!eval_const_expr(ast, ast->children[n->child_start], &it, &iv)) return false;
            if (n->op == YOP_NEG) {
                if (is_int_type(it)) { *out_type = it; out_val->i = -iv.i; out_val->f = (f64)(-iv.i); return true; }
                if (is_float_type(it)) { *out_type = it; out_val->f = -iv.f; return true; }
            } else if (n->op == YOP_NOT && it == YSCRIPT_TYPE_BOOL) {
                *out_type = YSCRIPT_TYPE_BOOL;
                out_val->b = !iv.b;
                out_val->i = out_val->b ? 1 : 0;
                return true;
            }
            return false;
        }
        case YNODE_CALL: {
            if (n->child_count < 1U) return false;
            u32 callee = ast->children[n->child_start];
            if (ast->nodes[callee].kind != YNODE_IDENT) return false;
            char cname[YSCRIPT_IR_NAME_MAX];
            span_copy_z(ast, ast->nodes[callee].name, cname, sizeof(cname));
            i32 ctor = lookup_ctor_type(cname);
            if (ctor < 0) return false;
            u32 nargs = n->child_count - 1U;
            if (nargs > 4U) return false;
            f32 comps[4] = {0.0f, 0.0f, 0.0f, (ctor == YSCRIPT_TYPE_QUAT || ctor == YSCRIPT_TYPE_COLOR) ? 1.0f : 0.0f};
            for (u32 i = 0; i < nargs; ++i) {
                E_YSCRIPT_IR_TYPE at = YSCRIPT_TYPE_VOID;
                YSCRIPT_IR_VALUE av = {0};
                if (!eval_const_expr(ast, ast->children[n->child_start + 1U + i], &at, &av)) return false;
                if (is_float_type(at)) comps[i] = (f32)av.f;
                else if (is_int_type(at)) comps[i] = (f32)av.i;
                else return false;
            }
            *out_type = (E_YSCRIPT_IR_TYPE)ctor;
            memcpy(out_val->vec, comps, sizeof(comps));
            return true;
        }
        default:
            return false;
    }
}

static void apply_global_attrs(LOWER_CTX* c, u32 node_idx, YSCRIPT_IR_GLOBAL* g) {
    const YSCRIPT_NODE* n = &c->ast->nodes[node_idx];
    for (u32 a = 0; a < n->attr_count; ++a) {
        const YSCRIPT_ATTR* attr = &c->ast->attrs[n->attr_start + a];
        char aname[64];
        span_copy_z(c->ast, attr->name, aname, sizeof(aname));
        if (strcmp(aname, "old_name") == 0 && attr->arg_count >= 1U) {
            const YSCRIPT_NODE* arg = &c->ast->nodes[c->ast->children[attr->arg_start]];
            if (arg->kind == YNODE_LIT_STRING) unescape_string(c->ast, arg->raw, g->old_name, sizeof(g->old_name));
        } else if (strcmp(aname, "label") == 0 && attr->arg_count >= 1U) {
            const YSCRIPT_NODE* arg = &c->ast->nodes[c->ast->children[attr->arg_start]];
            if (arg->kind == YNODE_LIT_STRING) unescape_string(c->ast, arg->raw, g->label, sizeof(g->label));
        } else if (strcmp(aname, "tooltip") == 0 && attr->arg_count >= 1U) {
            const YSCRIPT_NODE* arg = &c->ast->nodes[c->ast->children[attr->arg_start]];
            if (arg->kind == YNODE_LIT_STRING) unescape_string(c->ast, arg->raw, g->tooltip, sizeof(g->tooltip));
        } else if (strcmp(aname, "range") == 0 && attr->arg_count >= 2U) {
            E_YSCRIPT_IR_TYPE t0 = YSCRIPT_TYPE_VOID, t1 = YSCRIPT_TYPE_VOID, t2 = YSCRIPT_TYPE_VOID;
            YSCRIPT_IR_VALUE v0 = {0}, v1 = {0}, v2 = {0};
            if (eval_const_expr(c->ast, c->ast->children[attr->arg_start], &t0, &v0)) {
                g->min = is_float_type(t0) ? v0.f : (f64)v0.i;
            }
            if (eval_const_expr(c->ast, c->ast->children[attr->arg_start + 1U], &t1, &v1)) {
                g->max = is_float_type(t1) ? v1.f : (f64)v1.i;
            }
            if (attr->arg_count >= 3U && eval_const_expr(c->ast, c->ast->children[attr->arg_start + 2U], &t2, &v2)) {
                g->step = is_float_type(t2) ? v2.f : (f64)v2.i;
            }
        } else if (strcmp(aname, "readonly") == 0) {
            g->is_readonly = true;
            g->prop_flags |= YPROP_READONLY;
        } else if (strcmp(aname, "hidden") == 0) {
            g->hidden = true;
        }
    }
}

static u32 lower_expr(LOWER_CTX* c, u32 node_idx, E_YSCRIPT_IR_TYPE* out_type);
static void lower_stmt(LOWER_CTX* c, u32 node_idx);

static u32 emit_zero_of_type(LOWER_CTX* c, E_YSCRIPT_IR_TYPE t, u32 line, u32 ast_node) {
    u32 r = new_reg(c);
    switch (t) {
        case YSCRIPT_TYPE_BOOL:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_BOOL, .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_F32:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_F32, .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_F64:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_F64, .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_STRING: {
            u32 sid = yscript_ir_add_string(c->ir, "", 0);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_STRING, .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm_u32 = sid, .line = line, .ast_node = ast_node});
            break;
        }
        case YSCRIPT_TYPE_VEC2:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MAKE_VEC2, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_VEC3:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MAKE_VEC3, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_VEC4:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MAKE_VEC4, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_QUAT:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MAKE_QUAT, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_COLOR:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MAKE_COLOR, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_ARRAY:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_ARRAY_NEW, .type = (u16)t, .dst = r, .src_a = 0, .src_b = 0, .line = line, .ast_node = ast_node});
            break;
        case YSCRIPT_TYPE_I64:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_I64, .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = line, .ast_node = ast_node});
            break;
        default:
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_I32, .type = YSCRIPT_TYPE_I32, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = line, .ast_node = ast_node});
            break;
    }
    return r;
}

static E_YSCRIPT_IR_OP map_bin_op(E_YSCRIPT_AST_OP op) {
    switch (op) {
        case YOP_ADD: return YSCRIPT_OP_ADD;
        case YOP_SUB: return YSCRIPT_OP_SUB;
        case YOP_MUL: return YSCRIPT_OP_MUL;
        case YOP_DIV: return YSCRIPT_OP_DIV;
        case YOP_MOD: return YSCRIPT_OP_MOD;
        case YOP_EQ: return YSCRIPT_OP_EQ;
        case YOP_NE: return YSCRIPT_OP_NE;
        case YOP_LT: return YSCRIPT_OP_LT;
        case YOP_LE: return YSCRIPT_OP_LE;
        case YOP_GT: return YSCRIPT_OP_GT;
        case YOP_GE: return YSCRIPT_OP_GE;
        case YOP_AND: return YSCRIPT_OP_AND;
        case YOP_OR: return YSCRIPT_OP_OR;
        default: return YSCRIPT_OP_NOP;
    }
}

static E_YSCRIPT_IR_OP map_assign_bin_op(E_YSCRIPT_AST_OP op) {
    switch (op) {
        case YOP_ADD_ASSIGN: return YSCRIPT_OP_ADD;
        case YOP_SUB_ASSIGN: return YSCRIPT_OP_SUB;
        case YOP_MUL_ASSIGN: return YSCRIPT_OP_MUL;
        case YOP_DIV_ASSIGN: return YSCRIPT_OP_DIV;
        default: return YSCRIPT_OP_NOP;
    }
}

static E_YSCRIPT_IR_TYPE host_return_type(E_YSCRIPT_HOST_BUILTIN b) {
    switch (b) {
        case YSCRIPT_HOST_ENTITY_IS_ALIVE:
        case YSCRIPT_HOST_ENTITY_DESPAWN:
        case YSCRIPT_HOST_ENTITY_PARENT_SET:
        case YSCRIPT_HOST_POSITION_SET:
        case YSCRIPT_HOST_TRANSLATE:
        case YSCRIPT_HOST_ROTATION_SET:
        case YSCRIPT_HOST_ROTATE_AXIS_ANGLE:
        case YSCRIPT_HOST_SCALE_SET:
        case YSCRIPT_HOST_COMPONENT_HAS:
        case YSCRIPT_HOST_PROPERTY_GET_BOOL:
        case YSCRIPT_HOST_PROPERTY_SET_F32:
        case YSCRIPT_HOST_PROPERTY_SET_I32:
        case YSCRIPT_HOST_PROPERTY_SET_BOOL:
        case YSCRIPT_HOST_PROPERTY_SET_VEC3:
        case YSCRIPT_HOST_INPUT_ACTION_DOWN:
        case YSCRIPT_HOST_INPUT_ACTION_JUST_PRESSED:
        case YSCRIPT_HOST_INPUT_ACTION_JUST_RELEASED:
        case YSCRIPT_HOST_PHYSICS_FORCE_ADD:
        case YSCRIPT_HOST_PHYSICS_IMPULSE_ADD:
        case YSCRIPT_HOST_PHYSICS_TORQUE_ADD:
        case YSCRIPT_HOST_PHYSICS_VELOCITY_SET:
        case YSCRIPT_HOST_AUDIO_PLAY:
        case YSCRIPT_HOST_AUDIO_STOP:
        case YSCRIPT_HOST_AUDIO_PAUSE:
        case YSCRIPT_HOST_AUDIO_IS_PLAYING:
        case YSCRIPT_HOST_EVENT_EMIT:
        case YSCRIPT_HOST_LOG:
            return YSCRIPT_TYPE_BOOL;
        case YSCRIPT_HOST_ENTITY_SPAWN:
        case YSCRIPT_HOST_ENTITY_FIND_BY_NAME:
            return YSCRIPT_TYPE_ENTITY;
        case YSCRIPT_HOST_POSITION_GET:
        case YSCRIPT_HOST_SCALE_GET:
        case YSCRIPT_HOST_PROPERTY_GET_VEC3:
        case YSCRIPT_HOST_VEC3_NORMALIZE:
        case YSCRIPT_HOST_VEC3_CROSS:
            return YSCRIPT_TYPE_VEC3;
        case YSCRIPT_HOST_ROTATION_GET:
            return YSCRIPT_TYPE_QUAT;
        case YSCRIPT_HOST_INPUT_ACTION_VECTOR2:
            return YSCRIPT_TYPE_VEC2;
        case YSCRIPT_HOST_PROPERTY_GET_F32:
        case YSCRIPT_HOST_INPUT_ACTION_VALUE:
        case YSCRIPT_HOST_SIN:
        case YSCRIPT_HOST_COS:
        case YSCRIPT_HOST_TAN:
        case YSCRIPT_HOST_SQRT:
        case YSCRIPT_HOST_ABS:
        case YSCRIPT_HOST_FLOOR:
        case YSCRIPT_HOST_CEIL:
        case YSCRIPT_HOST_MIN:
        case YSCRIPT_HOST_MAX:
        case YSCRIPT_HOST_CLAMP:
        case YSCRIPT_HOST_LERP:
        case YSCRIPT_HOST_DEG_TO_RAD:
        case YSCRIPT_HOST_RAD_TO_DEG:
        case YSCRIPT_HOST_VEC3_LENGTH:
        case YSCRIPT_HOST_VEC3_DOT:
            return YSCRIPT_TYPE_F32;
        case YSCRIPT_HOST_PROPERTY_GET_I32:
        case YSCRIPT_HOST_LAST_ERROR:
        case YSCRIPT_HOST_LEN:
            return YSCRIPT_TYPE_I32;
        case YSCRIPT_HOST_YNAME_HASH:
            return YSCRIPT_TYPE_NAME;
        default:
            return YSCRIPT_TYPE_VOID;
    }
}

static u32 lower_expr(LOWER_CTX* c, u32 node_idx, E_YSCRIPT_IR_TYPE* out_type) {
    if (c->failed || node_idx == YSCRIPT_AST_NONE) {
        if (out_type) *out_type = YSCRIPT_TYPE_VOID;
        return YSCRIPT_IR_NONE;
    }
    const YSCRIPT_NODE* n = &c->ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_LIT_BOOL: {
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_BOOL, .type = YSCRIPT_TYPE_BOOL, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm.i = n->bool_val ? 1 : 0, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_BOOL;
            return r;
        }
        case YNODE_LIT_INT: {
            u32 r = new_reg(c);
            b8 wide = (n->int_val > INT32_MAX || n->int_val < INT32_MIN);
            E_YSCRIPT_IR_TYPE t = wide ? YSCRIPT_TYPE_I64 : YSCRIPT_TYPE_I32;
            emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)(wide ? YSCRIPT_OP_CONST_I64 : YSCRIPT_OP_CONST_I32), .type = (u16)t, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm.i = n->int_val, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = t;
            return r;
        }
        case YNODE_LIT_FLOAT: {
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_F32, .type = YSCRIPT_TYPE_F32, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm.f = n->float_val, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_F32;
            return r;
        }
        case YNODE_LIT_STRING: {
            char buf[512];
            u32 len = unescape_string(c->ast, n->raw, buf, sizeof(buf));
            u32 sid = yscript_ir_add_string(c->ir, buf, len);
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CONST_STRING, .type = YSCRIPT_TYPE_STRING, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm_u32 = sid, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_STRING;
            return r;
        }
        case YNODE_GROUP:
            return (n->child_count >= 1U) ? lower_expr(c, c->ast->children[n->child_start], out_type) : YSCRIPT_IR_NONE;
        case YNODE_IDENT: {
            char name[YSCRIPT_IR_NAME_MAX];
            span_copy_z(c->ast, n->name, name, sizeof(name));
            if (strcmp(name, "self") == 0) {
                u32 r = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_SELF_ENTITY, .type = YSCRIPT_TYPE_ENTITY, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
                if (out_type) *out_type = YSCRIPT_TYPE_ENTITY;
                return r;
            }
            u32 loc = find_local(c, name);
            if (loc != YSCRIPT_IR_NONE) {
                if (out_type) *out_type = c->locals[loc].type;
                return c->locals[loc].reg;
            }
            u32 glob = find_global(c, name);
            if (glob != YSCRIPT_IR_NONE) {
                E_YSCRIPT_IR_TYPE gt = c->ir->globals[glob].type;
                u32 r = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_GET, .type = (u16)gt, .dst = r, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
                if (out_type) *out_type = gt;
                return r;
            }
            lower_err(c, n->span.line, "Unknown identifier '%s'.", name);
            return YSCRIPT_IR_NONE;
        }
        case YNODE_ARRAY_LIT: {
            u32 elem_regs[64];
            u32 count = n->child_count;
            if (count > 64U) {
                lower_err(c, n->span.line, "Array literal exceeds 64 elements.");
                return YSCRIPT_IR_NONE;
            }
            for (u32 i = 0; i < count; ++i) {
                E_YSCRIPT_IR_TYPE et = YSCRIPT_TYPE_VOID;
                elem_regs[i] = lower_expr(c, c->ast->children[n->child_start + i], &et);
            }
            u32 arg_start = c->ir->arg_count;
            for (u32 i = 0; i < count; ++i) (void)yscript_ir_add_arg_reg(c->ir, elem_regs[i]);
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_ARRAY_NEW, .type = YSCRIPT_TYPE_ARRAY, .dst = r, .src_a = arg_start, .src_b = count, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_ARRAY;
            return r;
        }
        case YNODE_UNARY: {
            E_YSCRIPT_IR_TYPE it = YSCRIPT_TYPE_VOID;
            u32 irg = lower_expr(c, c->ast->children[n->child_start], &it);
            u32 r = new_reg(c);
            E_YSCRIPT_IR_OP op = (n->op == YOP_NEG) ? YSCRIPT_OP_NEG : YSCRIPT_OP_NOT;
            E_YSCRIPT_IR_TYPE rt = (op == YSCRIPT_OP_NOT) ? YSCRIPT_TYPE_BOOL : it;
            emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)op, .type = (u16)rt, .dst = r, .src_a = irg, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = rt;
            return r;
        }
        case YNODE_BINARY: {
            E_YSCRIPT_AST_OP aop = (E_YSCRIPT_AST_OP)n->op;
            if (aop == YOP_AND || aop == YOP_OR) {
                u32 res = new_reg(c);
                E_YSCRIPT_IR_TYPE lt = YSCRIPT_TYPE_VOID;
                u32 lr = lower_expr(c, c->ast->children[n->child_start], &lt);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MOV, .type = YSCRIPT_TYPE_BOOL, .dst = res, .src_a = lr, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
                u32 rhs_blk = new_block(c, n->span.line, node_idx);
                u32 merge_blk = new_block(c, n->span.line, node_idx);
                if (aop == YOP_AND) emit_branch(c, lr, rhs_blk, merge_blk);
                else emit_branch(c, lr, merge_blk, rhs_blk);
                switch_block(c, rhs_blk);
                E_YSCRIPT_IR_TYPE rt = YSCRIPT_TYPE_VOID;
                u32 rr = lower_expr(c, c->ast->children[n->child_start + 1U], &rt);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MOV, .type = YSCRIPT_TYPE_BOOL, .dst = res, .src_a = rr, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
                emit_jump(c, merge_blk);
                switch_block(c, merge_blk);
                if (out_type) *out_type = YSCRIPT_TYPE_BOOL;
                return res;
            }
            E_YSCRIPT_IR_TYPE lt = YSCRIPT_TYPE_VOID, rt = YSCRIPT_TYPE_VOID;
            u32 lr = lower_expr(c, c->ast->children[n->child_start], &lt);
            u32 rr = lower_expr(c, c->ast->children[n->child_start + 1U], &rt);
            E_YSCRIPT_IR_OP iop = map_bin_op(aop);
            E_YSCRIPT_IR_TYPE res_t = YSCRIPT_TYPE_BOOL;
            if (iop == YSCRIPT_OP_ADD || iop == YSCRIPT_OP_SUB || iop == YSCRIPT_OP_MUL || iop == YSCRIPT_OP_DIV || iop == YSCRIPT_OP_MOD) {
                res_t = promote_num(lt, rt);
            }
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)iop, .type = (u16)res_t, .dst = r, .src_a = lr, .src_b = rr, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = res_t;
            return r;
        }
        case YNODE_FIELD: {
            E_YSCRIPT_IR_TYPE ot = YSCRIPT_TYPE_VOID;
            u32 obj = lower_expr(c, c->ast->children[n->child_start], &ot);
            char fname[32];
            span_copy_z(c->ast, n->name, fname, sizeof(fname));
            i32 idx = field_index_of(fname);
            if (idx < 0) {
                lower_err(c, n->span.line, "Unknown field '.%s'.", fname);
                return YSCRIPT_IR_NONE;
            }
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_FIELD_GET, .type = YSCRIPT_TYPE_F32, .dst = r, .src_a = obj, .src_b = YSCRIPT_IR_NONE, .imm_u32 = (u32)idx, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_F32;
            return r;
        }
        case YNODE_INDEX: {
            E_YSCRIPT_IR_TYPE ot = YSCRIPT_TYPE_VOID, it = YSCRIPT_TYPE_VOID;
            u32 obj = lower_expr(c, c->ast->children[n->child_start], &ot);
            u32 idx = lower_expr(c, c->ast->children[n->child_start + 1U], &it);
            u32 r = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_ARRAY_GET, .type = YSCRIPT_TYPE_ARRAY, .dst = r, .src_a = obj, .src_b = idx, .line = n->span.line, .ast_node = node_idx});
            if (out_type) *out_type = YSCRIPT_TYPE_F32;  // Dynamic array element type at runtime.
            return r;
        }
        case YNODE_CALL: {
            u32 callee_node = c->ast->children[n->child_start];
            const YSCRIPT_NODE* cn = &c->ast->nodes[callee_node];
            char cname[YSCRIPT_IR_NAME_MAX];
            b8 is_namespaced = false;
            if (cn->kind == YNODE_IDENT) {
                span_copy_z(c->ast, cn->name, cname, sizeof(cname));
            } else if (cn->kind == YNODE_FIELD && cn->child_count >= 1U &&
                       c->ast->nodes[c->ast->children[cn->child_start]].kind == YNODE_IDENT) {
                char ns[YSCRIPT_IR_NAME_MAX];
                char meth[YSCRIPT_IR_NAME_MAX];
                span_copy_z(c->ast, c->ast->nodes[c->ast->children[cn->child_start]].name, ns, sizeof(ns));
                span_copy_z(c->ast, cn->name, meth, sizeof(meth));
                snprintf(cname, sizeof(cname), "%s.%s", ns, meth);
                is_namespaced = true;
            } else {
                lower_err(c, n->span.line, "Call target must be an identifier or Namespace.method.");
                return YSCRIPT_IR_NONE;
            }

            u32 arg_regs[32];
            u32 arg_count = n->child_count - 1U;
            if (arg_count > 32U) {
                lower_err(c, n->span.line, "Too many arguments in call to '%s'.", cname);
                return YSCRIPT_IR_NONE;
            }
            for (u32 i = 0; i < arg_count; ++i) {
                E_YSCRIPT_IR_TYPE at = YSCRIPT_TYPE_VOID;
                arg_regs[i] = lower_expr(c, c->ast->children[n->child_start + 1U + i], &at);
            }
            u32 arg_start = c->ir->arg_count;
            for (u32 i = 0; i < arg_count; ++i) (void)yscript_ir_add_arg_reg(c->ir, arg_regs[i]);

            if (!is_namespaced) {
                i32 ctor = lookup_ctor_type(cname);
                if (ctor >= 0) {
                    E_YSCRIPT_IR_OP op = YSCRIPT_OP_MAKE_VEC3;
                    if (ctor == YSCRIPT_TYPE_VEC2) op = YSCRIPT_OP_MAKE_VEC2;
                    else if (ctor == YSCRIPT_TYPE_VEC3) op = YSCRIPT_OP_MAKE_VEC3;
                    else if (ctor == YSCRIPT_TYPE_VEC4) op = YSCRIPT_OP_MAKE_VEC4;
                    else if (ctor == YSCRIPT_TYPE_QUAT) op = YSCRIPT_OP_MAKE_QUAT;
                    else if (ctor == YSCRIPT_TYPE_COLOR) op = YSCRIPT_OP_MAKE_COLOR;
                    u32 r = new_reg(c);
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)op, .type = (u16)ctor, .dst = r, .src_a = arg_start, .src_b = arg_count, .line = n->span.line, .ast_node = node_idx});
                    if (out_type) *out_type = (E_YSCRIPT_IR_TYPE)ctor;
                    return r;
                }

                u32 fn_idx = find_func(c, cname);
                if (fn_idx != YSCRIPT_IR_NONE) {
                    E_YSCRIPT_IR_TYPE rt = c->ir->funcs[fn_idx].return_type;
                    u32 r = new_reg(c);
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CALL_FUNC, .type = (u16)rt, .dst = r, .src_a = arg_start, .src_b = arg_count, .imm_u32 = fn_idx, .line = n->span.line, .ast_node = node_idx});
                    if (out_type) *out_type = rt;
                    return r;
                }
            }

            E_YSCRIPT_HOST_BUILTIN hb = lookup_host_builtin(cname);
            if (hb != YSCRIPT_HOST_NONE) {
                E_YSCRIPT_IR_TYPE rt = host_return_type(hb);
                u32 r = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_CALL_HOST, .type = (u16)rt, .dst = r, .src_a = arg_start, .src_b = arg_count, .imm_u32 = (u32)hb, .line = n->span.line, .ast_node = node_idx});
                if (out_type) *out_type = rt;
                return r;
            }

            lower_err(c, n->span.line, "Unknown function '%s'.", cname);
            return YSCRIPT_IR_NONE;
        }
        default:
            lower_err(c, n->span.line, "Invalid expression.");
            return YSCRIPT_IR_NONE;
    }
}

static void lower_assign(LOWER_CTX* c, u32 node_idx) {
    const YSCRIPT_NODE* n = &c->ast->nodes[node_idx];
    if (n->child_count < 2U) return;
    u32 target = c->ast->children[n->child_start];
    u32 rhs_node = c->ast->children[n->child_start + 1U];
    const YSCRIPT_NODE* tn = &c->ast->nodes[target];
    E_YSCRIPT_AST_OP aop = (E_YSCRIPT_AST_OP)n->op;

    E_YSCRIPT_IR_TYPE rt = YSCRIPT_TYPE_VOID;
    u32 rhs_reg = lower_expr(c, rhs_node, &rt);

    if (tn->kind == YNODE_IDENT) {
        char name[YSCRIPT_IR_NAME_MAX];
        span_copy_z(c->ast, tn->name, name, sizeof(name));
        u32 loc = find_local(c, name);
        if (loc != YSCRIPT_IR_NONE) {
            if (c->locals[loc].is_const) { lower_err(c, n->span.line, "Cannot assign to const '%s'.", name); return; }
            u32 dst = c->locals[loc].reg;
            if (aop == YOP_ASSIGN) {
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MOV, .type = (u16)c->locals[loc].type, .dst = dst, .src_a = rhs_reg, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
            } else {
                u32 tmp = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)map_assign_bin_op(aop), .type = (u16)c->locals[loc].type, .dst = tmp, .src_a = dst, .src_b = rhs_reg, .line = n->span.line, .ast_node = node_idx});
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MOV, .type = (u16)c->locals[loc].type, .dst = dst, .src_a = tmp, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
            }
            return;
        }
        u32 glob = find_global(c, name);
        if (glob != YSCRIPT_IR_NONE) {
            if (c->ir->globals[glob].is_const) { lower_err(c, n->span.line, "Cannot assign to const '%s'.", name); return; }
            E_YSCRIPT_IR_TYPE gt = c->ir->globals[glob].type;
            if (aop == YOP_ASSIGN) {
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_SET, .type = (u16)gt, .dst = YSCRIPT_IR_NONE, .src_a = rhs_reg, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
            } else {
                u32 cur = new_reg(c);
                u32 tmp = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_GET, .type = (u16)gt, .dst = cur, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
                emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)map_assign_bin_op(aop), .type = (u16)gt, .dst = tmp, .src_a = cur, .src_b = rhs_reg, .line = n->span.line, .ast_node = node_idx});
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_SET, .type = (u16)gt, .dst = YSCRIPT_IR_NONE, .src_a = tmp, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
            }
            return;
        }
        lower_err(c, n->span.line, "Unknown assignment target '%s'.", name);
        return;
    }

    if (tn->kind == YNODE_FIELD) {
        char fname[32];
        span_copy_z(c->ast, tn->name, fname, sizeof(fname));
        i32 fidx = field_index_of(fname);
        if (fidx < 0) { lower_err(c, n->span.line, "Unknown field '.%s'.", fname); return; }
        const YSCRIPT_NODE* obj_n = &c->ast->nodes[c->ast->children[tn->child_start]];
        if (obj_n->kind == YNODE_IDENT) {
            char oname[YSCRIPT_IR_NAME_MAX];
            span_copy_z(c->ast, obj_n->name, oname, sizeof(oname));
            u32 loc = find_local(c, oname);
            if (loc != YSCRIPT_IR_NONE) {
                u32 vr = c->locals[loc].reg;
                u32 val = rhs_reg;
                if (aop != YOP_ASSIGN) {
                    u32 cur = new_reg(c);
                    val = new_reg(c);
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_FIELD_GET, .type = YSCRIPT_TYPE_F32, .dst = cur, .src_a = vr, .src_b = YSCRIPT_IR_NONE, .imm_u32 = (u32)fidx, .line = n->span.line, .ast_node = node_idx});
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)map_assign_bin_op(aop), .type = YSCRIPT_TYPE_F32, .dst = val, .src_a = cur, .src_b = rhs_reg, .line = n->span.line, .ast_node = node_idx});
                }
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_FIELD_SET, .type = YSCRIPT_TYPE_F32, .dst = vr, .src_a = val, .src_b = YSCRIPT_IR_NONE, .imm_u32 = (u32)fidx, .line = n->span.line, .ast_node = node_idx});
                return;
            }
            u32 glob = find_global(c, oname);
            if (glob != YSCRIPT_IR_NONE) {
                E_YSCRIPT_IR_TYPE gt = c->ir->globals[glob].type;
                u32 vr = new_reg(c);
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_GET, .type = (u16)gt, .dst = vr, .src_a = YSCRIPT_IR_NONE, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
                u32 val = rhs_reg;
                if (aop != YOP_ASSIGN) {
                    u32 cur = new_reg(c);
                    val = new_reg(c);
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_FIELD_GET, .type = YSCRIPT_TYPE_F32, .dst = cur, .src_a = vr, .src_b = YSCRIPT_IR_NONE, .imm_u32 = (u32)fidx, .line = n->span.line, .ast_node = node_idx});
                    emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)map_assign_bin_op(aop), .type = YSCRIPT_TYPE_F32, .dst = val, .src_a = cur, .src_b = rhs_reg, .line = n->span.line, .ast_node = node_idx});
                }
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_FIELD_SET, .type = YSCRIPT_TYPE_F32, .dst = vr, .src_a = val, .src_b = YSCRIPT_IR_NONE, .imm_u32 = (u32)fidx, .line = n->span.line, .ast_node = node_idx});
                emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_SET, .type = (u16)gt, .dst = YSCRIPT_IR_NONE, .src_a = vr, .src_b = YSCRIPT_IR_NONE, .imm_u32 = glob, .line = n->span.line, .ast_node = node_idx});
                return;
            }
        }
        lower_err(c, n->span.line, "Field assignment requires a variable target.");
        return;
    }

    if (tn->kind == YNODE_INDEX) {
        E_YSCRIPT_IR_TYPE ot = YSCRIPT_TYPE_VOID, it = YSCRIPT_TYPE_VOID;
        u32 obj = lower_expr(c, c->ast->children[tn->child_start], &ot);
        u32 idx = lower_expr(c, c->ast->children[tn->child_start + 1U], &it);
        u32 val = rhs_reg;
        if (aop != YOP_ASSIGN) {
            u32 cur = new_reg(c);
            val = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_ARRAY_GET, .type = YSCRIPT_TYPE_ARRAY, .dst = cur, .src_a = obj, .src_b = idx, .line = n->span.line, .ast_node = node_idx});
            emit_inst(c, &(YSCRIPT_IR_INST){.op = (u16)map_assign_bin_op(aop), .type = YSCRIPT_TYPE_F32, .dst = val, .src_a = cur, .src_b = rhs_reg, .line = n->span.line, .ast_node = node_idx});
        }
        emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_ARRAY_SET, .type = YSCRIPT_TYPE_ARRAY, .dst = YSCRIPT_IR_NONE, .src_a = obj, .src_b = idx, .imm_u32 = val, .line = n->span.line, .ast_node = node_idx});
        return;
    }

    lower_err(c, n->span.line, "Invalid assignment target.");
}

static void pop_locals_to_depth(LOWER_CTX* c, u32 depth) {
    while (c->local_count > 0 && c->locals[c->local_count - 1U].depth >= depth) {
        --c->local_count;
    }
}

static void lower_block(LOWER_CTX* c, u32 blk_node) {
    const YSCRIPT_NODE* n = &c->ast->nodes[blk_node];
    ++c->cur_depth;
    for (u32 i = 0; i < n->child_count && !c->failed; ++i) {
        if (blk_is_terminated(c, c->cur_blk)) break;
        lower_stmt(c, c->ast->children[n->child_start + i]);
    }
    pop_locals_to_depth(c, c->cur_depth);
    --c->cur_depth;
}

static void lower_stmt(LOWER_CTX* c, u32 node_idx) {
    if (c->failed || node_idx == YSCRIPT_AST_NONE) return;
    const YSCRIPT_NODE* n = &c->ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_VAR_DECL:
        case YNODE_CONST_DECL: {
            char name[YSCRIPT_IR_NAME_MAX];
            span_copy_z(c->ast, n->name, name, sizeof(name));
            E_YSCRIPT_IR_TYPE ty = parse_type_name(c->ast, n->type_name);
            if (ty == YSCRIPT_TYPE_COUNT) { lower_err(c, n->span.line, "Unknown type for '%s'.", name); return; }
            u32 init_reg = YSCRIPT_IR_NONE;
            E_YSCRIPT_IR_TYPE init_ty = YSCRIPT_TYPE_VOID;
            if (n->child_count >= 1U) {
                init_reg = lower_expr(c, c->ast->children[n->child_start], &init_ty);
                if (ty == YSCRIPT_TYPE_VOID) ty = init_ty;
            } else {
                if (ty == YSCRIPT_TYPE_VOID) ty = YSCRIPT_TYPE_I32;
                init_reg = emit_zero_of_type(c, ty, n->span.line, node_idx);
            }
            if (!grow_locals(c)) return;
            u32 reg = new_reg(c);
            emit_inst(c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_MOV, .type = (u16)ty, .dst = reg, .src_a = init_reg, .src_b = YSCRIPT_IR_NONE, .line = n->span.line, .ast_node = node_idx});
            LOCAL_VAR* lv = &c->locals[c->local_count++];
            memcpy(lv->name, name, sizeof(lv->name));
            lv->type = ty;
            lv->reg = reg;
            lv->depth = c->cur_depth;
            lv->is_const = (n->kind == YNODE_CONST_DECL);
            {
                YSCRIPT_IR_LOCAL ir_loc = {.type = ty, .reg = reg, .decl_line = n->span.line, .is_const = lv->is_const};
                memcpy(ir_loc.name, name, sizeof(ir_loc.name));
                if (yscript_ir_add_local(c->ir, &ir_loc) != YSCRIPT_IR_NONE) {
                    c->ir->funcs[c->cur_func].local_count++;
                }
            }
            break;
        }
        case YNODE_ASSIGN:
            lower_assign(c, node_idx);
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) {
                E_YSCRIPT_IR_TYPE t = YSCRIPT_TYPE_VOID;
                (void)lower_expr(c, c->ast->children[n->child_start], &t);
            }
            break;
        case YNODE_BLOCK:
            lower_block(c, node_idx);
            break;
        case YNODE_RETURN:
            if (n->child_count >= 1U) {
                E_YSCRIPT_IR_TYPE rt = YSCRIPT_TYPE_VOID;
                u32 vr = lower_expr(c, c->ast->children[n->child_start], &rt);
                emit_ret(c, vr);
            } else {
                emit_ret_void(c);
            }
            break;
        case YNODE_BREAK:
            if (c->loop_count == 0) { lower_err(c, n->span.line, "'break' outside loop."); return; }
            emit_jump(c, c->loops[c->loop_count - 1U].break_blk);
            break;
        case YNODE_CONTINUE:
            if (c->loop_count == 0) { lower_err(c, n->span.line, "'continue' outside loop."); return; }
            emit_jump(c, c->loops[c->loop_count - 1U].continue_blk);
            break;
        case YNODE_IF: {
            E_YSCRIPT_IR_TYPE ct = YSCRIPT_TYPE_VOID;
            u32 cond = lower_expr(c, c->ast->children[n->child_start], &ct);
            u32 then_blk = new_block(c, n->span.line, c->ast->children[n->child_start + 1U]);
            u32 has_else = (n->child_count >= 3U);
            u32 else_blk = has_else ? new_block(c, n->span.line, c->ast->children[n->child_start + 2U]) : YSCRIPT_IR_NONE;
            u32 merge_blk = new_block(c, n->span.line, node_idx);
            emit_branch(c, cond, then_blk, has_else ? else_blk : merge_blk);

            switch_block(c, then_blk);
            lower_block(c, c->ast->children[n->child_start + 1U]);
            emit_jump(c, merge_blk);

            if (has_else) {
                switch_block(c, else_blk);
                u32 el = c->ast->children[n->child_start + 2U];
                if (c->ast->nodes[el].kind == YNODE_IF) lower_stmt(c, el);
                else lower_block(c, el);
                emit_jump(c, merge_blk);
            }
            switch_block(c, merge_blk);
            break;
        }
        case YNODE_WHILE: {
            u32 cond_blk = new_block(c, n->span.line, node_idx);
            u32 body_blk = new_block(c, n->span.line, c->ast->children[n->child_start + 1U]);
            u32 exit_blk = new_block(c, n->span.line, node_idx);
            emit_jump(c, cond_blk);

            switch_block(c, cond_blk);
            E_YSCRIPT_IR_TYPE ct = YSCRIPT_TYPE_VOID;
            u32 cond = lower_expr(c, c->ast->children[n->child_start], &ct);
            emit_branch(c, cond, body_blk, exit_blk);

            if (!push_loop(c, exit_blk, cond_blk)) return;
            switch_block(c, body_blk);
            lower_block(c, c->ast->children[n->child_start + 1U]);
            emit_jump(c, cond_blk);
            --c->loop_count;

            switch_block(c, exit_blk);
            break;
        }
        case YNODE_FOR: {
            ++c->cur_depth;
            u32 init_node = c->ast->children[n->child_start];
            u32 cond_node = c->ast->children[n->child_start + 1U];
            u32 step_node = c->ast->children[n->child_start + 2U];
            u32 body_node = c->ast->children[n->child_start + 3U];
            if (init_node != YSCRIPT_AST_NONE) lower_stmt(c, init_node);

            u32 cond_blk = new_block(c, n->span.line, node_idx);
            u32 body_blk = new_block(c, n->span.line, body_node);
            u32 step_blk = new_block(c, n->span.line, node_idx);
            u32 exit_blk = new_block(c, n->span.line, node_idx);
            emit_jump(c, cond_blk);

            switch_block(c, cond_blk);
            if (cond_node != YSCRIPT_AST_NONE) {
                E_YSCRIPT_IR_TYPE ct = YSCRIPT_TYPE_VOID;
                u32 cond = lower_expr(c, cond_node, &ct);
                emit_branch(c, cond, body_blk, exit_blk);
            } else {
                emit_jump(c, body_blk);
            }

            if (!push_loop(c, exit_blk, step_blk)) return;
            switch_block(c, body_blk);
            lower_block(c, body_node);
            emit_jump(c, step_blk);
            --c->loop_count;

            switch_block(c, step_blk);
            if (step_node != YSCRIPT_AST_NONE) lower_stmt(c, step_node);
            emit_jump(c, cond_blk);

            switch_block(c, exit_blk);
            pop_locals_to_depth(c, c->cur_depth);
            --c->cur_depth;
            break;
        }
        case YNODE_STMT_ERROR:
            lower_err(c, n->span.line, "Cannot compile script with syntax errors.");
            break;
        default:
            lower_err(c, n->span.line, "Unsupported statement.");
            break;
    }
}

static void default_lifecycle_param_type(i32 hook, u32 idx, E_YSCRIPT_IR_TYPE* out_type) {
    if (*out_type != YSCRIPT_TYPE_VOID) return;
    if ((hook == (i32)YSCRIPT_LIFECYCLE_ON_UPDATE || hook == (i32)YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE) && idx == 0) {
        *out_type = YSCRIPT_TYPE_F32;
    } else if (hook == (i32)YSCRIPT_LIFECYCLE_ON_EVENT) {
        if (idx == 0) *out_type = YSCRIPT_TYPE_NAME;
        else if (idx == 1) *out_type = YSCRIPT_TYPE_ENTITY;
        else if (idx == 2) *out_type = YSCRIPT_TYPE_I64;
    } else {
        *out_type = YSCRIPT_TYPE_F32;
    }
}

b8 yscript_ir_lower_ast(const YSCRIPT_AST* ast, const ALLOCATOR* alloc_opt, YSCRIPT_IR** out_ir, char* err_buf, u32 err_cap) {
    if (out_ir) *out_ir = 0;
    if (!ast || ast->root == YSCRIPT_AST_NONE || !out_ir) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "Invalid AST.");
        return false;
    }
    if (ast->diagnostic_count > 0) {
        if (err_buf && err_cap > 0) {
            snprintf(err_buf, err_cap, "line %u: %s", ast->diagnostics[0].span.line, ast->diagnostics[0].message);
        }
        return false;
    }

    ALLOCATOR alloc = alloc_opt ? *alloc_opt : ast->allocator;
    YSCRIPT_IR* ir = yscript_ir_create(&alloc);
    if (!ir) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "Out of memory.");
        return false;
    }

    LOWER_CTX c = {
        .alloc = alloc,
        .ast = ast,
        .ir = ir,
        .err_buf = err_buf,
        .err_cap = err_cap,
        .cur_func = YSCRIPT_IR_NONE,
        .cur_blk = YSCRIPT_IR_NONE,
    };

    const YSCRIPT_NODE* root = &ast->nodes[ast->root];
    b8 needs_init = false;

    // Pass 1: Collect globals.
    for (u32 i = 0; i < root->child_count && !c.failed; ++i) {
        u32 ni = ast->children[root->child_start + i];
        const YSCRIPT_NODE* n = &ast->nodes[ni];
        if (n->kind == YNODE_VAR_DECL || n->kind == YNODE_CONST_DECL) {
            YSCRIPT_IR_GLOBAL g = {
                .is_const = (n->kind == YNODE_CONST_DECL),
                .prop_flags = YPROP_ALL,
                .ast_node = ni,
                .line = n->span.line,
            };
            span_copy_z(ast, n->name, g.name, sizeof(g.name));
            if (find_global(&c, g.name) != YSCRIPT_IR_NONE) {
                lower_err(&c, n->span.line, "Duplicate global '%s'.", g.name);
                break;
            }
            E_YSCRIPT_IR_TYPE ann_t = parse_type_name(ast, n->type_name);
            if (ann_t == YSCRIPT_TYPE_COUNT) {
                lower_err(&c, n->span.line, "Unknown type for '%s'.", g.name);
                break;
            }
            apply_global_attrs(&c, ni, &g);

            E_YSCRIPT_IR_TYPE init_t = YSCRIPT_TYPE_VOID;
            if (n->child_count >= 1U) {
                if (eval_const_expr(ast, ast->children[n->child_start], &init_t, &g.default_val)) {
                    g.has_default = true;
                } else {
                    needs_init = true;
                }
            }
            g.type = (ann_t != YSCRIPT_TYPE_VOID) ? ann_t : ((init_t != YSCRIPT_TYPE_VOID) ? init_t : YSCRIPT_TYPE_F32);
            if (g.has_default && ann_t != YSCRIPT_TYPE_VOID) {
                if (is_float_type(g.type) && is_int_type(init_t)) g.default_val.f = (f64)g.default_val.i;
                else if (is_int_type(g.type) && is_float_type(init_t)) g.default_val.i = (i64)g.default_val.f;
            }
            (void)yscript_ir_add_global(ir, &g);
        } else if (n->kind != YNODE_FUNC_DECL) {
            needs_init = true;
        }
    }

    // Pass 2: Register function signatures (reserve block/param slots in Pass 3).
    u32* func_nodes = 0;
    u32 func_node_count = 0;
    if (!c.failed) {
        for (u32 i = 0; i < root->child_count; ++i) {
            u32 ni = ast->children[root->child_start + i];
            if (ast->nodes[ni].kind == YNODE_FUNC_DECL) ++func_node_count;
        }
        if (func_node_count > 0) {
            func_nodes = allocator_allocate(&alloc, (u64)func_node_count * sizeof(u32), _Alignof(u32), MEMORY_TAG_GAME);
            u32 idx = 0;
            for (u32 i = 0; i < root->child_count && !c.failed; ++i) {
                u32 ni = ast->children[root->child_start + i];
                const YSCRIPT_NODE* n = &ast->nodes[ni];
                if (n->kind != YNODE_FUNC_DECL) continue;
                char fname[YSCRIPT_IR_NAME_MAX];
                span_copy_z(ast, n->name, fname, sizeof(fname));
                if (find_func(&c, fname) != YSCRIPT_IR_NONE) {
                    lower_err(&c, n->span.line, "Duplicate function '%s'.", fname);
                    break;
                }
                E_YSCRIPT_IR_TYPE ret_t = parse_type_name(ast, n->type_name);
                if (ret_t == YSCRIPT_TYPE_COUNT) { lower_err(&c, n->span.line, "Unknown return type for '%s'.", fname); break; }
                YSCRIPT_IR_FUNC fn = {
                    .return_type = ret_t,
                    .lifecycle_hook = lifecycle_from_name(fname),
                    .ast_node = ni,
                    .line = n->span.line,
                };
                memcpy(fn.name, fname, sizeof(fn.name));
                (void)yscript_ir_add_func(ir, &fn);
                if (func_nodes) func_nodes[idx++] = ni;
            }
        }
    }

    // Reserve __init index before lowering bodies if needed.
    u32 init_func_idx = YSCRIPT_IR_NONE;
    if (!c.failed && needs_init) {
        YSCRIPT_IR_FUNC init_fn = {.return_type = YSCRIPT_TYPE_VOID, .lifecycle_hook = -1, .is_init = true};
        memcpy(init_fn.name, "__init", 7);
        init_func_idx = yscript_ir_add_func(ir, &init_fn);
    }

    // Pass 3: Lower user function bodies.
    for (u32 f = 0; f < func_node_count && !c.failed; ++f) {
        u32 ni = func_nodes[f];
        const YSCRIPT_NODE* n = &ast->nodes[ni];
        c.cur_func = f;
        c.local_count = 0;
        c.loop_count = 0;
        c.cur_depth = 1U;

        ir->funcs[f].param_start = ir->param_count;
        ir->funcs[f].param_count = 0;
        ir->funcs[f].local_start = ir->local_count;
        ir->funcs[f].local_count = 0;
        ir->funcs[f].reg_count = 0;
        ir->funcs[f].block_start = ir->block_count;
        ir->funcs[f].block_count = 0;

        u32 pcount = (n->child_count >= 1U) ? (n->child_count - 1U) : 0U;
        for (u32 p = 0; p < pcount; ++p) {
            const YSCRIPT_NODE* pn = &ast->nodes[ast->children[n->child_start + p]];
            E_YSCRIPT_IR_TYPE pt = parse_type_name(ast, pn->type_name);
            if (pt == YSCRIPT_TYPE_COUNT) { lower_err(&c, pn->span.line, "Unknown parameter type."); break; }
            default_lifecycle_param_type(ir->funcs[f].lifecycle_hook, p, &pt);
            u32 pr = new_reg(&c);
            YSCRIPT_IR_PARAM param = {.type = pt, .reg = pr};
            span_copy_z(ast, pn->name, param.name, sizeof(param.name));
            (void)yscript_ir_add_param(ir, &param);
            ir->funcs[f].param_count++;
            if (!grow_locals(&c)) break;
            LOCAL_VAR* lv = &c.locals[c.local_count++];
            memcpy(lv->name, param.name, sizeof(lv->name));
            lv->type = pt;
            lv->reg = pr;
            lv->depth = 1U;
            lv->is_const = false;
        }

        u32 entry = new_block(&c, n->span.line, ni);
        switch_block(&c, entry);
        if (n->child_count >= 1U) {
            lower_block(&c, ast->children[n->child_start + n->child_count - 1U]);
        }
        if (!blk_is_terminated(&c, c.cur_blk)) {
            if (ir->funcs[f].return_type == YSCRIPT_TYPE_VOID) {
                emit_ret_void(&c);
            } else {
                u32 z = emit_zero_of_type(&c, ir->funcs[f].return_type, n->span.line, ni);
                emit_ret(&c, z);
            }
        }
    }

    // Pass 4: Lower __init for non-constant top-level initializers & top-level statements.
    if (!c.failed && init_func_idx != YSCRIPT_IR_NONE) {
        c.cur_func = init_func_idx;
        c.local_count = 0;
        c.loop_count = 0;
        c.cur_depth = 0;
        ir->funcs[init_func_idx].param_start = ir->param_count;
        ir->funcs[init_func_idx].param_count = 0;
        ir->funcs[init_func_idx].local_start = ir->local_count;
        ir->funcs[init_func_idx].local_count = 0;
        ir->funcs[init_func_idx].reg_count = 0;
        ir->funcs[init_func_idx].block_start = ir->block_count;
        ir->funcs[init_func_idx].block_count = 0;

        u32 entry = new_block(&c, 1U, ast->root);
        switch_block(&c, entry);

        u32 gidx = 0;
        for (u32 i = 0; i < root->child_count && !c.failed; ++i) {
            if (blk_is_terminated(&c, c.cur_blk)) break;
            u32 ni = ast->children[root->child_start + i];
            const YSCRIPT_NODE* n = &ast->nodes[ni];
            if (n->kind == YNODE_VAR_DECL || n->kind == YNODE_CONST_DECL) {
                if (n->child_count >= 1U && !ir->globals[gidx].has_default) {
                    E_YSCRIPT_IR_TYPE it = YSCRIPT_TYPE_VOID;
                    u32 vr = lower_expr(&c, ast->children[n->child_start], &it);
                    emit_inst(&c, &(YSCRIPT_IR_INST){.op = YSCRIPT_OP_GLOBAL_SET, .type = (u16)ir->globals[gidx].type, .dst = YSCRIPT_IR_NONE, .src_a = vr, .src_b = YSCRIPT_IR_NONE, .imm_u32 = gidx, .line = n->span.line, .ast_node = ni});
                }
                ++gidx;
            } else if (n->kind != YNODE_FUNC_DECL) {
                lower_stmt(&c, ni);
            }
        }
        if (!blk_is_terminated(&c, c.cur_blk)) emit_ret_void(&c);
    }

    allocator_free(&alloc, func_nodes, (u64)func_node_count * sizeof(u32));
    allocator_free(&alloc, c.locals, (u64)c.local_cap * sizeof(LOCAL_VAR));
    allocator_free(&alloc, c.loops, (u64)c.loop_cap * sizeof(LOOP_FRAME));

    if (c.failed) {
        yscript_ir_destroy(ir);
        return false;
    }

    (void)yscript_ir_const_fold(ir);
    (void)yscript_ir_dce(ir);
    if (!yscript_ir_validate(ir, err_buf, err_cap)) {
        yscript_ir_destroy(ir);
        return false;
    }

    *out_ir = ir;
    return true;
}
