#include "scripting/yscript_aot.h"

#include "core/logger.h"
#include "io/vfs.h"
#include "math/ymath.h"
#include "scripting/yhost_api.h"

#ifndef YMEMORY_NO_THREADS
#include "core/ymutex.h"
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---- Tracked bounded instance allocations (mirrors yscript_vm.c) ----

static void* aot_alloc(YSAOT_CTX* ctx, u64 size, u64 align) {
    if (size == 0) return 0;
    if (ctx->memory_cap_bytes > 0 && ctx->memory_used_bytes + size > ctx->memory_cap_bytes) {
        return 0;
    }
    void* p = allocator_allocate(&ctx->base_alloc, size, align, MEMORY_TAG_GAME);
    if (p) {
        ctx->memory_used_bytes += size;
        if (ctx->memory_used_bytes > ctx->memory_peak_bytes) ctx->memory_peak_bytes = ctx->memory_used_bytes;
    }
    return p;
}

static void* aot_realloc(YSAOT_CTX* ctx, void* ptr, u64 old_size, u64 new_size, u64 align) {
    if (!ptr) return aot_alloc(ctx, new_size, align);
    if (new_size > old_size && ctx->memory_cap_bytes > 0 &&
        ctx->memory_used_bytes + (new_size - old_size) > ctx->memory_cap_bytes) {
        return 0;
    }
    void* p = allocator_reallocate(&ctx->base_alloc, ptr, old_size, new_size, align, MEMORY_TAG_GAME);
    if (p) {
        if (new_size >= old_size) ctx->memory_used_bytes += (new_size - old_size);
        else ctx->memory_used_bytes -= (old_size - new_size);
        if (ctx->memory_used_bytes > ctx->memory_peak_bytes) ctx->memory_peak_bytes = ctx->memory_used_bytes;
    }
    return p;
}

static void aot_free(YSAOT_CTX* ctx, void* ptr, u64 old_size) {
    if (!ptr) return;
    allocator_free(&ctx->base_alloc, ptr, old_size);
    if (ctx->memory_used_bytes >= old_size) ctx->memory_used_bytes -= old_size;
    else ctx->memory_used_bytes = 0;
}

static u32 aot_new_temp_str(YSAOT_CTX* ctx, const char* text, u32 len) {
    if (ctx->temp_str_count >= ctx->temp_str_cap) {
        u32 ncap = ctx->temp_str_cap ? (ctx->temp_str_cap * 2U) : 16U;
        YSAOT_STR* next = aot_realloc(ctx, ctx->temp_strings, (u64)ctx->temp_str_cap * sizeof(YSAOT_STR), (u64)ncap * sizeof(YSAOT_STR), _Alignof(YSAOT_STR));
        if (!next) return YSCRIPT_IR_NONE;
        ctx->temp_strings = next;
        ctx->temp_str_cap = ncap;
    }
    char* buf = aot_alloc(ctx, (u64)len + 1U, 1);
    if (!buf) return YSCRIPT_IR_NONE;
    if (len > 0 && text) memcpy(buf, text, len);
    buf[len] = '\0';
    u32 id = ctx->temp_str_count++;
    ctx->temp_strings[id] = (YSAOT_STR){.data = buf, .len = len, .cap = len + 1U};
    return id;
}

static u32 aot_new_temp_arr(YSAOT_CTX* ctx, u32 init_cap) {
    if (ctx->temp_arr_count >= ctx->temp_arr_cap) {
        u32 ncap = ctx->temp_arr_cap ? (ctx->temp_arr_cap * 2U) : 8U;
        YSAOT_ARR* next = aot_realloc(ctx, ctx->temp_arrays, (u64)ctx->temp_arr_cap * sizeof(YSAOT_ARR), (u64)ncap * sizeof(YSAOT_ARR), _Alignof(YSAOT_ARR));
        if (!next) return YSCRIPT_IR_NONE;
        ctx->temp_arrays = next;
        ctx->temp_arr_cap = ncap;
    }
    u32 id = ctx->temp_arr_count++;
    YSAOT_ARR* a = &ctx->temp_arrays[id];
    *a = (YSAOT_ARR){0};
    if (init_cap > 0) {
        a->items = aot_alloc(ctx, (u64)init_cap * sizeof(YSAOT_VAL), _Alignof(YSAOT_VAL));
        if (!a->items) {
            --ctx->temp_arr_count;
            return YSCRIPT_IR_NONE;
        }
        a->cap = init_cap;
    }
    return id;
}

static YSAOT_ARR* aot_get_arr(YSAOT_CTX* ctx, u32 arr_id) {
    if (arr_id & YSAOT_ARR_FLAG_GLOBAL) {
        u32 g = arr_id & ~YSAOT_ARR_FLAG_GLOBAL;
        return (g < ctx->global_count) ? &ctx->global_arrays[g] : 0;
    }
    return (arr_id < ctx->temp_arr_count) ? &ctx->temp_arrays[arr_id] : 0;
}

static b8 aot_arr_push(YSAOT_CTX* ctx, YSAOT_ARR* arr, YSAOT_VAL val) {
    if (arr->count >= arr->cap) {
        u32 ncap = arr->cap ? (arr->cap * 2U) : 8U;
        YSAOT_VAL* next = aot_realloc(ctx, arr->items, (u64)arr->cap * sizeof(YSAOT_VAL), (u64)ncap * sizeof(YSAOT_VAL), _Alignof(YSAOT_VAL));
        if (!next) return false;
        arr->items = next;
        arr->cap = ncap;
    }
    arr->items[arr->count++] = val;
    return true;
}

static void aot_clear_temps(YSAOT_CTX* ctx) {
    for (u32 i = 0; i < ctx->temp_str_count; ++i) {
        aot_free(ctx, ctx->temp_strings[i].data, ctx->temp_strings[i].cap);
    }
    ctx->temp_str_count = 0;
    for (u32 i = 0; i < ctx->temp_arr_count; ++i) {
        aot_free(ctx, ctx->temp_arrays[i].items, (u64)ctx->temp_arrays[i].cap * sizeof(YSAOT_VAL));
    }
    ctx->temp_arr_count = 0;
}

static const char* aot_val_cstr(const YSAOT_CTX* ctx, YSAOT_VAL v, u32* out_len) {
    if (v.type != (u8)YSCRIPT_TYPE_STRING) {
        if (out_len) *out_len = 0;
        return "";
    }
    if (v.as.str_id & YSAOT_STR_FLAG_GLOBAL) {
        u32 g = v.as.str_id & ~YSAOT_STR_FLAG_GLOBAL;
        if (g < ctx->global_count && ctx->global_strings[g].data) {
            if (out_len) *out_len = ctx->global_strings[g].len;
            return ctx->global_strings[g].data;
        }
        if (out_len) *out_len = 0;
        return "";
    }
    if (v.as.str_id & YSAOT_STR_FLAG_CONST) {
        u32 sid = v.as.str_id & ~YSAOT_STR_FLAG_CONST;
        if (ctx->mod && sid < ctx->mod->const_string_count && ctx->mod->const_strings) {
            if (out_len) *out_len = ctx->mod->const_string_lens ? ctx->mod->const_string_lens[sid] : (u32)strlen(ctx->mod->const_strings[sid]);
            return ctx->mod->const_strings[sid];
        }
        if (out_len) *out_len = 0;
        return "";
    }
    if (v.as.str_id < ctx->temp_str_count && ctx->temp_strings[v.as.str_id].data) {
        if (out_len) *out_len = ctx->temp_strings[v.as.str_id].len;
        return ctx->temp_strings[v.as.str_id].data;
    }
    if (out_len) *out_len = 0;
    return "";
}

static b8 aot_global_set_string(YSAOT_CTX* ctx, u32 global_idx, const char* text, u32 len) {
    if (!ctx || global_idx >= ctx->global_count) return false;
    YSAOT_STR* gs = &ctx->global_strings[global_idx];
    if (!text) len = 0;
    if (len + 1U > gs->cap) {
        char* next = aot_realloc(ctx, gs->data, gs->cap, (u64)len + 1U, 1);
        if (!next) return false;
        gs->data = next;
        gs->cap = len + 1U;
    }
    if (len > 0) memcpy(gs->data, text, len);
    gs->data[len] = '\0';
    gs->len = len;
    ctx->globals[global_idx] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_STRING, .as.str_id = YSAOT_STR_FLAG_GLOBAL | global_idx};
    return true;
}

// ---- Value conversion helpers ----

static b8 val_is_float(YSAOT_VAL v) { return v.type == (u8)YSCRIPT_TYPE_F32 || v.type == (u8)YSCRIPT_TYPE_F64; }
static b8 val_is_int(YSAOT_VAL v) { return v.type == (u8)YSCRIPT_TYPE_I32 || v.type == (u8)YSCRIPT_TYPE_I64; }
static b8 val_is_vec(YSAOT_VAL v) {
    return v.type == (u8)YSCRIPT_TYPE_VEC2 || v.type == (u8)YSCRIPT_TYPE_VEC3 ||
           v.type == (u8)YSCRIPT_TYPE_VEC4 || v.type == (u8)YSCRIPT_TYPE_QUAT ||
           v.type == (u8)YSCRIPT_TYPE_COLOR;
}

static f64 aot_as_f64(YSAOT_VAL v) {
    if (val_is_float(v)) return v.as.f;
    if (val_is_int(v)) return (f64)v.as.i;
    if (v.type == (u8)YSCRIPT_TYPE_BOOL) return v.as.b ? 1.0 : 0.0;
    return 0.0;
}

static i64 aot_as_i64(YSAOT_VAL v) {
    if (val_is_int(v)) return v.as.i;
    if (val_is_float(v)) return (i64)v.as.f;
    if (v.type == (u8)YSCRIPT_TYPE_BOOL) return v.as.b ? 1 : 0;
    return 0;
}

static b8 aot_as_bool(YSAOT_VAL v) {
    if (v.type == (u8)YSCRIPT_TYPE_BOOL) return v.as.b != 0;
    if (val_is_int(v)) return v.as.i != 0;
    if (val_is_float(v)) return v.as.f != 0.0;
    if (v.type == (u8)YSCRIPT_TYPE_ENTITY) return entity_handle_is_valid(v.as.entity);
    return false;
}

static Vector3 val_as_vec3(YSAOT_VAL v) {
    return (Vector3){{{v.as.vec[0], v.as.vec[1], v.as.vec[2]}}};
}

static Quaternion val_as_quat(YSAOT_VAL v) {
    return (Quaternion){{{v.as.vec[0], v.as.vec[1], v.as.vec[2], v.as.vec[3]}}};
}

static yname val_as_yname(const YSAOT_CTX* ctx, YSAOT_VAL v) {
    if (v.type == (u8)YSCRIPT_TYPE_NAME) return v.as.name;
    if (v.type == (u8)YSCRIPT_TYPE_STRING) return yname_hash(aot_val_cstr(ctx, v, 0));
    return YNAME_NONE;
}

static void format_val(const YSAOT_CTX* ctx, YSAOT_VAL v, char* out, u32 cap) {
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
        case YSCRIPT_TYPE_STRING: snprintf(out, cap, "%s", aot_val_cstr(ctx, v, 0)); break;
        case YSCRIPT_TYPE_ENTITY: snprintf(out, cap, "Entity(%u:%u)", v.as.entity.index, v.as.entity.generation); break;
        case YSCRIPT_TYPE_NAME: snprintf(out, cap, "Name(%llu)", (unsigned long long)v.as.name); break;
        case YSCRIPT_TYPE_ARRAY: snprintf(out, cap, "[Array]"); break;
        default: snprintf(out, cap, "void"); break;
    }
}

// ---- Host API implementations ----

static E_YSCRIPT_STATUS aot_op_binary(YSAOT_CTX* ctx, u32 op_u32, YSAOT_VAL a, YSAOT_VAL b, YSAOT_VAL* out) {
    E_YSCRIPT_IR_OP op = (E_YSCRIPT_IR_OP)op_u32;
    if (op == YSCRIPT_OP_ADD && (a.type == (u8)YSCRIPT_TYPE_STRING || b.type == (u8)YSCRIPT_TYPE_STRING)) {
        char buf_a[256], buf_b[256];
        const char* sa = a.type == (u8)YSCRIPT_TYPE_STRING ? aot_val_cstr(ctx, a, 0) : (format_val(ctx, a, buf_a, sizeof(buf_a)), buf_a);
        const char* sb = b.type == (u8)YSCRIPT_TYPE_STRING ? aot_val_cstr(ctx, b, 0) : (format_val(ctx, b, buf_b, sizeof(buf_b)), buf_b);
        u32 la = (u32)strlen(sa);
        u32 lb = (u32)strlen(sb);
        u32 tid = aot_new_temp_str(ctx, 0, la + lb);
        if (tid == YSCRIPT_IR_NONE) return YSCRIPT_ERR_NO_MEMORY;
        if (la > 0) memcpy(ctx->temp_strings[tid].data, sa, la);
        if (lb > 0) memcpy(ctx->temp_strings[tid].data + la, sb, lb);
        ctx->temp_strings[tid].data[la + lb] = '\0';
        *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_STRING, .as.str_id = tid};
        return YSCRIPT_OK;
    }

    if (val_is_vec(a) || val_is_vec(b)) {
        u8 vt = val_is_vec(a) ? a.type : b.type;
        f32 va[4] = {0}, vb[4] = {0}, vr[4] = {0};
        if (val_is_vec(a)) memcpy(va, a.as.vec, sizeof(va));
        else {
            f32 s = (f32)aot_as_f64(a);
            va[0] = va[1] = va[2] = va[3] = s;
        }
        if (val_is_vec(b)) memcpy(vb, b.as.vec, sizeof(vb));
        else {
            f32 s = (f32)aot_as_f64(b);
            vb[0] = vb[1] = vb[2] = vb[3] = s;
        }
        for (u32 i = 0; i < 4U; ++i) {
            if (op == YSCRIPT_OP_ADD) vr[i] = va[i] + vb[i];
            else if (op == YSCRIPT_OP_SUB) vr[i] = va[i] - vb[i];
            else if (op == YSCRIPT_OP_MUL) vr[i] = va[i] * vb[i];
            else if (op == YSCRIPT_OP_DIV) {
                if (vb[i] == 0.0f && (vt != (u8)YSCRIPT_TYPE_VEC2 || i < 2) && (vt != (u8)YSCRIPT_TYPE_VEC3 || i < 3)) return YSCRIPT_ERR_RUNTIME_TRAP;
                vr[i] = vb[i] != 0.0f ? (va[i] / vb[i]) : 0.0f;
            } else if (op == YSCRIPT_OP_EQ) {
                *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = memcmp(va, vb, sizeof(va)) == 0};
                return YSCRIPT_OK;
            } else if (op == YSCRIPT_OP_NE) {
                *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = memcmp(va, vb, sizeof(va)) != 0};
                return YSCRIPT_OK;
            } else {
                return YSCRIPT_ERR_RUNTIME_TRAP;
            }
        }
        *out = (YSAOT_VAL){.type = vt};
        memcpy(out->as.vec, vr, sizeof(vr));
        return YSCRIPT_OK;
    }

    if (op >= YSCRIPT_OP_EQ && op <= YSCRIPT_OP_GE) {
        b8 res = false;
        if (a.type == (u8)YSCRIPT_TYPE_STRING && b.type == (u8)YSCRIPT_TYPE_STRING) {
            int cmp = strcmp(aot_val_cstr(ctx, a, 0), aot_val_cstr(ctx, b, 0));
            res = (op == YSCRIPT_OP_EQ) ? (cmp == 0) : (op == YSCRIPT_OP_NE) ? (cmp != 0) : (op == YSCRIPT_OP_LT) ? (cmp < 0) : (op == YSCRIPT_OP_LE) ? (cmp <= 0) : (op == YSCRIPT_OP_GT) ? (cmp > 0) : (cmp >= 0);
        } else if (a.type == (u8)YSCRIPT_TYPE_BOOL && b.type == (u8)YSCRIPT_TYPE_BOOL && (op == YSCRIPT_OP_EQ || op == YSCRIPT_OP_NE)) {
            res = (op == YSCRIPT_OP_EQ) ? (a.as.b == b.as.b) : (a.as.b != b.as.b);
        } else if (a.type == (u8)YSCRIPT_TYPE_NAME && b.type == (u8)YSCRIPT_TYPE_NAME && (op == YSCRIPT_OP_EQ || op == YSCRIPT_OP_NE)) {
            res = (op == YSCRIPT_OP_EQ) ? (a.as.name == b.as.name) : (a.as.name != b.as.name);
        } else if (a.type == (u8)YSCRIPT_TYPE_ENTITY && b.type == (u8)YSCRIPT_TYPE_ENTITY && (op == YSCRIPT_OP_EQ || op == YSCRIPT_OP_NE)) {
            b8 eq = entity_handle_equals(a.as.entity, b.as.entity);
            res = (op == YSCRIPT_OP_EQ) ? eq : !eq;
        } else if (val_is_float(a) || val_is_float(b)) {
            f64 fa = aot_as_f64(a), fb = aot_as_f64(b);
            res = (op == YSCRIPT_OP_EQ) ? (fa == fb) : (op == YSCRIPT_OP_NE) ? (fa != fb) : (op == YSCRIPT_OP_LT) ? (fa < fb) : (op == YSCRIPT_OP_LE) ? (fa <= fb) : (op == YSCRIPT_OP_GT) ? (fa > fb) : (fa >= fb);
        } else {
            i64 ia = aot_as_i64(a), ib = aot_as_i64(b);
            res = (op == YSCRIPT_OP_EQ) ? (ia == ib) : (op == YSCRIPT_OP_NE) ? (ia != ib) : (op == YSCRIPT_OP_LT) ? (ia < ib) : (op == YSCRIPT_OP_LE) ? (ia <= ib) : (op == YSCRIPT_OP_GT) ? (ia > ib) : (ia >= ib);
        }
        *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = res};
        return YSCRIPT_OK;
    }

    if (op == YSCRIPT_OP_AND) {
        *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = aot_as_bool(a) && aot_as_bool(b)};
        return YSCRIPT_OK;
    }
    if (op == YSCRIPT_OP_OR) {
        *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = aot_as_bool(a) || aot_as_bool(b)};
        return YSCRIPT_OK;
    }

    if (val_is_float(a) || val_is_float(b)) {
        f64 fa = aot_as_f64(a), fb = aot_as_f64(b), res = 0.0;
        u8 rt = (a.type == (u8)YSCRIPT_TYPE_F64 || b.type == (u8)YSCRIPT_TYPE_F64) ? (u8)YSCRIPT_TYPE_F64 : (u8)YSCRIPT_TYPE_F32;
        if (op == YSCRIPT_OP_ADD) res = fa + fb;
        else if (op == YSCRIPT_OP_SUB) res = fa - fb;
        else if (op == YSCRIPT_OP_MUL) res = fa * fb;
        else if (op == YSCRIPT_OP_DIV) {
            if (fb == 0.0) return YSCRIPT_ERR_RUNTIME_TRAP;
            res = fa / fb;
        } else if (op == YSCRIPT_OP_MOD) {
            if (fb == 0.0) return YSCRIPT_ERR_RUNTIME_TRAP;
            res = fmod(fa, fb);
        } else {
            return YSCRIPT_ERR_RUNTIME_TRAP;
        }
        *out = (YSAOT_VAL){.type = rt, .as.f = res};
        return YSCRIPT_OK;
    }

    i64 ia = aot_as_i64(a), ib = aot_as_i64(b), res = 0;
    u8 rt = (a.type == (u8)YSCRIPT_TYPE_I64 || b.type == (u8)YSCRIPT_TYPE_I64) ? (u8)YSCRIPT_TYPE_I64 : (u8)YSCRIPT_TYPE_I32;
    if (op == YSCRIPT_OP_ADD) res = (i64)((u64)ia + (u64)ib);
    else if (op == YSCRIPT_OP_SUB) res = (i64)((u64)ia - (u64)ib);
    else if (op == YSCRIPT_OP_MUL) res = (i64)((u64)ia * (u64)ib);
    else if (op == YSCRIPT_OP_DIV) {
        if (ib == 0 || (ia == INT64_MIN && ib == -1)) return YSCRIPT_ERR_RUNTIME_TRAP;
        res = ia / ib;
    } else if (op == YSCRIPT_OP_MOD) {
        if (ib == 0 || (ia == INT64_MIN && ib == -1)) return YSCRIPT_ERR_RUNTIME_TRAP;
        res = ia % ib;
    } else {
        return YSCRIPT_ERR_RUNTIME_TRAP;
    }
    *out = (YSAOT_VAL){.type = rt, .as.i = (rt == (u8)YSCRIPT_TYPE_I32) ? (i32)res : res};
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_neg(YSAOT_CTX* ctx, YSAOT_VAL v, YSAOT_VAL* out) {
    (void)ctx;
    if (val_is_vec(v)) {
        for (u32 i = 0; i < 4U; ++i) v.as.vec[i] = -v.as.vec[i];
    } else if (val_is_float(v)) {
        v.as.f = -v.as.f;
    } else {
        v.as.i = -v.as.i;
    }
    *out = v;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_not(YSAOT_CTX* ctx, YSAOT_VAL v, YSAOT_VAL* out) {
    (void)ctx;
    *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = !aot_as_bool(v)};
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_cast(YSAOT_CTX* ctx, u32 target_type, YSAOT_VAL v, YSAOT_VAL* out) {
    (void)ctx;
    u8 dt = (u8)target_type;
    if (dt == (u8)YSCRIPT_TYPE_F32 || dt == (u8)YSCRIPT_TYPE_F64) *out = (YSAOT_VAL){.type = dt, .as.f = aot_as_f64(v)};
    else if (dt == (u8)YSCRIPT_TYPE_I32 || dt == (u8)YSCRIPT_TYPE_I64) *out = (YSAOT_VAL){.type = dt, .as.i = aot_as_i64(v)};
    else if (dt == (u8)YSCRIPT_TYPE_BOOL) *out = (YSAOT_VAL){.type = dt, .as.b = aot_as_bool(v)};
    else *out = v;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_global_set(YSAOT_CTX* ctx, u32 g, YSAOT_VAL v) {
    if (!ctx || !ctx->mod || g >= ctx->global_count) return YSCRIPT_ERR_RUNTIME_TRAP;
    u32 gtype = ctx->mod->globals[g].type;
    if (gtype == (u32)YSCRIPT_TYPE_STRING && v.type == (u8)YSCRIPT_TYPE_STRING) {
        u32 slen = 0;
        const char* s = aot_val_cstr(ctx, v, &slen);
        return aot_global_set_string(ctx, g, s, slen) ? YSCRIPT_OK : YSCRIPT_ERR_NO_MEMORY;
    }
    if (gtype == (u32)YSCRIPT_TYPE_ARRAY && v.type == (u8)YSCRIPT_TYPE_ARRAY) {
        YSAOT_ARR* src = aot_get_arr(ctx, v.as.arr_id);
        YSAOT_ARR* dst = &ctx->global_arrays[g];
        if (src && src != dst) {
            dst->count = 0;
            for (u32 i = 0; i < src->count; ++i) {
                if (!aot_arr_push(ctx, dst, src->items[i])) return YSCRIPT_ERR_NO_MEMORY;
            }
        }
        ctx->globals[g] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_ARRAY, .as.arr_id = YSAOT_ARR_FLAG_GLOBAL | g};
        return YSCRIPT_OK;
    }
    ctx->globals[g] = v;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_array_new(YSAOT_CTX* ctx, const YSAOT_VAL* items, u32 count, YSAOT_VAL* out) {
    u32 aid = aot_new_temp_arr(ctx, count);
    if (aid == YSCRIPT_IR_NONE) return YSCRIPT_ERR_NO_MEMORY;
    for (u32 i = 0; i < count; ++i) {
        if (!aot_arr_push(ctx, &ctx->temp_arrays[aid], items[i])) return YSCRIPT_ERR_NO_MEMORY;
    }
    *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_ARRAY, .as.arr_id = aid};
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_array_get(YSAOT_CTX* ctx, YSAOT_VAL arr_val, YSAOT_VAL idx_val, YSAOT_VAL* out) {
    YSAOT_ARR* arr = aot_get_arr(ctx, arr_val.as.arr_id);
    i64 idx = aot_as_i64(idx_val);
    if (!arr || idx < 0 || (u64)idx >= (u64)arr->count) return YSCRIPT_ERR_RUNTIME_TRAP;
    *out = arr->items[(u32)idx];
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_array_set(YSAOT_CTX* ctx, YSAOT_VAL arr_val, YSAOT_VAL idx_val, YSAOT_VAL val) {
    YSAOT_ARR* arr = aot_get_arr(ctx, arr_val.as.arr_id);
    i64 idx = aot_as_i64(idx_val);
    if (!arr || idx < 0 || (u64)idx >= (u64)arr->count) return YSCRIPT_ERR_RUNTIME_TRAP;
    arr->items[(u32)idx] = val;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_array_len(YSAOT_CTX* ctx, YSAOT_VAL arr_val, YSAOT_VAL* out) {
    YSAOT_ARR* arr = aot_get_arr(ctx, arr_val.as.arr_id);
    *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = arr ? (i64)arr->count : 0};
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_array_push(YSAOT_CTX* ctx, YSAOT_VAL arr_val, YSAOT_VAL val) {
    YSAOT_ARR* arr = aot_get_arr(ctx, arr_val.as.arr_id);
    if (!arr || !aot_arr_push(ctx, arr, val)) return YSCRIPT_ERR_NO_MEMORY;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS aot_op_call_host(
    YSAOT_CTX* ctx,
    const YSCRIPT_CALL_ARGS* call_args,
    u32 builtin_id,
    const YSAOT_VAL* args,
    u32 argc,
    YSAOT_VAL* out) {
    E_YSCRIPT_HOST_BUILTIN hb = (E_YSCRIPT_HOST_BUILTIN)builtin_id;
    YSCRIPT_WORLD_HANDLE world = call_args ? call_args->world : YSCRIPT_WORLD_HANDLE_INVALID;
    ENTITY_HANDLE self = (call_args && entity_handle_is_valid(call_args->entity)) ? call_args->entity : ctx->entity;
    *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VOID};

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
                format_val(ctx, args[i], part, sizeof(part));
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
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_entity_is_alive(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_SPAWN:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_ENTITY, .as.entity = yhost_entity_spawn(world, argc >= 1 ? val_as_yname(ctx, args[0]) : YNAME_NONE)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_DESPAWN:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_entity_despawn(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_FIND_BY_NAME:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_ENTITY, .as.entity = (argc >= 1) ? yhost_entity_find_by_name(world, val_as_yname(ctx, args[0])) : ENTITY_HANDLE_INVALID};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_ENTITY_PARENT_SET: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            ENTITY_HANDLE parent = (argc >= 2) ? args[1].as.entity : (argc == 1 ? args[0].as.entity : ENTITY_HANDLE_INVALID);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_entity_parent_set(world, e, parent) : false};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_POSITION_GET: {
            Vector3 p = {0};
            (void)yhost_position_get(world, argc >= 1 ? args[0].as.entity : self, &p);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC3, .as.vec = {p.x, p.y, p.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_POSITION_SET: {
            ENTITY_HANDLE e = self;
            Vector3 v = {0};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)aot_as_f64(args[0]), (f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2]), (f32)aot_as_f64(args[3])}}}; }
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_position_set(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_TRANSLATE: {
            ENTITY_HANDLE e = self;
            Vector3 v = {0};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)aot_as_f64(args[0]), (f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2]), (f32)aot_as_f64(args[3])}}}; }
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_translate(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATION_GET: {
            Quaternion q = Quaternion_identity();
            (void)yhost_rotation_get(world, argc >= 1 ? args[0].as.entity : self, &q);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_QUAT, .as.vec = {q.x, q.y, q.z, q.w}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATION_SET: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            Quaternion q = (argc >= 2) ? val_as_quat(args[1]) : (argc == 1 ? val_as_quat(args[0]) : Quaternion_identity());
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_rotation_set(world, e, q)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_ROTATE_AXIS_ANGLE: {
            ENTITY_HANDLE e = self;
            Vector3 axis = {{{0.0f, 1.0f, 0.0f}}};
            f32 angle = 0.0f;
            if (argc == 2) { axis = val_as_vec3(args[0]); angle = (f32)aot_as_f64(args[1]); }
            else if (argc == 3) { e = args[0].as.entity; axis = val_as_vec3(args[1]); angle = (f32)aot_as_f64(args[2]); }
            else if (argc == 4) { axis = (Vector3){{{(f32)aot_as_f64(args[0]), (f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2])}}}; angle = (f32)aot_as_f64(args[3]); }
            else if (argc >= 5) { e = args[0].as.entity; axis = (Vector3){{{(f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2]), (f32)aot_as_f64(args[3])}}}; angle = (f32)aot_as_f64(args[4]); }
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_rotate_axis_angle(world, e, axis, angle)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_SCALE_GET: {
            Vector3 s = {{{1.0f, 1.0f, 1.0f}}};
            (void)yhost_scale_get(world, argc >= 1 ? args[0].as.entity : self, &s);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC3, .as.vec = {s.x, s.y, s.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_SCALE_SET: {
            ENTITY_HANDLE e = self;
            Vector3 v = {{{1.0f, 1.0f, 1.0f}}};
            if (argc == 1 && val_is_vec(args[0])) v = val_as_vec3(args[0]);
            else if (argc == 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) { e = args[0].as.entity; v = val_as_vec3(args[1]); }
            else if (argc == 3) v = (Vector3){{{(f32)aot_as_f64(args[0]), (f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2])}}};
            else if (argc >= 4) { e = args[0].as.entity; v = (Vector3){{{(f32)aot_as_f64(args[1]), (f32)aot_as_f64(args[2]), (f32)aot_as_f64(args[3])}}}; }
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_scale_set(world, e, v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_COMPONENT_HAS: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            yname cn = (argc >= 2) ? val_as_yname(ctx, args[1]) : (argc == 1 ? val_as_yname(ctx, args[0]) : YNAME_NONE);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_component_has(world, e, cn)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_F32: {
            f32 v = 0.0f;
            if (argc >= 3) (void)yhost_property_get_f32(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_f32(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), &v);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_F32: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_f32(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), (f32)aot_as_f64(args[3]));
            else if (argc == 3) ok = yhost_property_set_f32(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), (f32)aot_as_f64(args[2]));
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_I32: {
            i32 v = 0;
            if (argc >= 3) (void)yhost_property_get_i32(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_i32(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), &v);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = (i64)v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_I32: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_i32(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), (i32)aot_as_i64(args[3]));
            else if (argc == 3) ok = yhost_property_set_i32(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), (i32)aot_as_i64(args[2]));
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_BOOL: {
            b8 v = false;
            if (argc >= 3) (void)yhost_property_get_bool(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_bool(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), &v);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = v};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_BOOL: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_bool(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), aot_as_bool(args[3]));
            else if (argc == 3) ok = yhost_property_set_bool(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), aot_as_bool(args[2]));
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_GET_VEC3: {
            Vector3 v = {0};
            if (argc >= 3) (void)yhost_property_get_vec3(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), &v);
            else if (argc == 2) (void)yhost_property_get_vec3(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), &v);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC3, .as.vec = {v.x, v.y, v.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PROPERTY_SET_VEC3: {
            b8 ok = false;
            if (argc >= 4) ok = yhost_property_set_vec3(world, args[0].as.entity, val_as_yname(ctx, args[1]), val_as_yname(ctx, args[2]), val_as_vec3(args[3]));
            else if (argc == 3) ok = yhost_property_set_vec3(world, self, val_as_yname(ctx, args[0]), val_as_yname(ctx, args[1]), val_as_vec3(args[2]));
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = ok};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_INPUT_ACTION_DOWN:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_down(world, aot_val_cstr(ctx, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_JUST_PRESSED:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_just_pressed(world, aot_val_cstr(ctx, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_JUST_RELEASED:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = (argc >= 1) ? yhost_input_action_just_released(world, aot_val_cstr(ctx, args[0], 0)) : false};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_VALUE:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (argc >= 1) ? (f64)yhost_input_action_value(world, aot_val_cstr(ctx, args[0], 0)) : 0.0};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_INPUT_ACTION_VECTOR2: {
            Vector2 v = (argc >= 1) ? yhost_input_action_vector2(world, aot_val_cstr(ctx, args[0], 0)) : (Vector2){0};
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC2, .as.vec = {v.x, v.y, 0.0f, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_FORCE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 f = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_force_add(world, e, f)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_IMPULSE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 im = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_impulse_add(world, e, im)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_TORQUE_ADD: {
            ENTITY_HANDLE e = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? args[0].as.entity : self;
            Vector3 tq = (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ENTITY) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_torque_add(world, e, tq)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_PHYSICS_VELOCITY_SET: {
            ENTITY_HANDLE e = (argc >= 3) ? args[0].as.entity : self;
            Vector3 lin = (argc >= 3) ? val_as_vec3(args[1]) : (argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0});
            Vector3 ang = (argc >= 3) ? val_as_vec3(args[2]) : (argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0});
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_physics_velocity_set(world, e, lin, ang)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_AUDIO_PLAY:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_play(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_AUDIO_STOP:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_stop(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_AUDIO_PAUSE: {
            ENTITY_HANDLE e = (argc >= 2) ? args[0].as.entity : self;
            b8 paused = (argc >= 2) ? aot_as_bool(args[1]) : (argc == 1 ? aot_as_bool(args[0]) : true);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_pause(world, e, paused)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_AUDIO_IS_PLAYING:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_audio_is_playing(world, argc >= 1 ? args[0].as.entity : self)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_EVENT_EMIT: {
            YSCRIPT_EVENT ev = {.sender = self};
            if (argc >= 1) ev.name = val_as_yname(ctx, args[0]);
            if (argc >= 2) ev.payload.i64_val[0] = aot_as_i64(args[1]);
            if (argc >= 3 && args[2].type == (u8)YSCRIPT_TYPE_ENTITY) ev.sender = args[2].as.entity;
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_event_emit(world, &ev)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LOG: {
            E_YSCRIPT_LOG_LEVEL lvl = (argc >= 2) ? (E_YSCRIPT_LOG_LEVEL)aot_as_i64(args[0]) : YSCRIPT_LOG_INFO;
            const char* msg = (argc >= 2) ? aot_val_cstr(ctx, args[1], 0) : (argc == 1 ? aot_val_cstr(ctx, args[0], 0) : "");
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_BOOL, .as.b = yhost_log(world, lvl, msg)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LAST_ERROR:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = (i64)yhost_last_error(world)};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_SIN: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = sin(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_COS: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = cos(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_TAN: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = tan(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_SQRT: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = sqrt(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_ABS: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = fabs(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_FLOOR: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = floor(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_CEIL: *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = ceil(argc >= 1 ? aot_as_f64(args[0]) : 0.0)}; return YSCRIPT_OK;
        case YSCRIPT_HOST_MIN: {
            f64 a = argc >= 1 ? aot_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? aot_as_f64(args[1]) : 0.0;
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = a < b ? a : b};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_MAX: {
            f64 a = argc >= 1 ? aot_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? aot_as_f64(args[1]) : 0.0;
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = a > b ? a : b};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_CLAMP: {
            f64 x = argc >= 1 ? aot_as_f64(args[0]) : 0.0;
            f64 lo = argc >= 2 ? aot_as_f64(args[1]) : 0.0;
            f64 hi = argc >= 3 ? aot_as_f64(args[2]) : 1.0;
            if (x < lo) x = lo;
            if (x > hi) x = hi;
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = x};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_LERP: {
            f64 a = argc >= 1 ? aot_as_f64(args[0]) : 0.0;
            f64 b = argc >= 2 ? aot_as_f64(args[1]) : 0.0;
            f64 t = argc >= 3 ? aot_as_f64(args[2]) : 0.0;
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = a + (b - a) * t};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_DEG_TO_RAD:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)deg_to_rad((f32)(argc >= 1 ? aot_as_f64(args[0]) : 0.0))};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_RAD_TO_DEG:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)rad_to_deg((f32)(argc >= 1 ? aot_as_f64(args[0]) : 0.0))};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_VEC3_LENGTH: {
            Vector3 v = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)Vector3_length(v)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_NORMALIZE: {
            Vector3 v = argc >= 1 ? Vector3_normalized(val_as_vec3(args[0])) : (Vector3){0};
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC3, .as.vec = {v.x, v.y, v.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_DOT: {
            Vector3 a = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            Vector3 b = argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0};
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)Vector3_dot(a, b)};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_VEC3_CROSS: {
            Vector3 a = argc >= 1 ? val_as_vec3(args[0]) : (Vector3){0};
            Vector3 b = argc >= 2 ? val_as_vec3(args[1]) : (Vector3){0};
            Vector3 c = Vector3_cross(a, b);
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_VEC3, .as.vec = {c.x, c.y, c.z, 0.0f}};
            return YSCRIPT_OK;
        }
        case YSCRIPT_HOST_YNAME_HASH:
            *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_NAME, .as.name = (argc >= 1) ? val_as_yname(ctx, args[0]) : YNAME_NONE};
            return YSCRIPT_OK;
        case YSCRIPT_HOST_LEN:
            if (argc >= 1 && args[0].type == (u8)YSCRIPT_TYPE_ARRAY) {
                YSAOT_ARR* arr = aot_get_arr(ctx, args[0].as.arr_id);
                *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = arr ? (i64)arr->count : 0};
            } else if (argc >= 1 && args[0].type == (u8)YSCRIPT_TYPE_STRING) {
                u32 len = 0;
                (void)aot_val_cstr(ctx, args[0], &len);
                *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = (i64)len};
            } else {
                *out = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I32, .as.i = 0};
            }
            return YSCRIPT_OK;
        case YSCRIPT_HOST_PUSH:
            if (argc >= 2 && args[0].type == (u8)YSCRIPT_TYPE_ARRAY) {
                YSAOT_ARR* arr = aot_get_arr(ctx, args[0].as.arr_id);
                if (!arr || !aot_arr_push(ctx, arr, args[1])) return YSCRIPT_ERR_NO_MEMORY;
            }
            return YSCRIPT_OK;
        default:
            return YSCRIPT_ERR_RUNTIME_TRAP;
    }
}

static const YSCRIPT_AOT_HOST_API s_default_host_api = {
    .api_version = YSCRIPT_AOT_API_VERSION,
    .binary = aot_op_binary,
    .unary_neg = aot_op_neg,
    .unary_not = aot_op_not,
    .cast = aot_op_cast,
    .global_set = aot_op_global_set,
    .array_new = aot_op_array_new,
    .array_get = aot_op_array_get,
    .array_set = aot_op_array_set,
    .array_len = aot_op_array_len,
    .array_push = aot_op_array_push,
    .call_host = aot_op_call_host,
    .as_bool = aot_as_bool,
    .as_f64 = aot_as_f64,
    .as_i64 = aot_as_i64,
    .registry_add = yscript_aot_registry_add,
    .registry_remove = yscript_aot_registry_remove,
};

const YSCRIPT_AOT_HOST_API* yscript_aot_host_api_default(void) {
    return &s_default_host_api;
}

// ---- Process-local AOT module registry ----

#define YSCRIPT_AOT_REGISTRY_MAX 256U

static const YSCRIPT_AOT_MODULE* s_aot_registry[YSCRIPT_AOT_REGISTRY_MAX];
static u32 s_aot_registry_count = 0;

#ifndef YMEMORY_NO_THREADS
static YMUTEX s_aot_registry_mutex;
static b8 s_aot_registry_mutex_init = false;
static volatile i32 s_aot_registry_spin = 0;

static void aot_reg_lock(void) {
    while (__atomic_exchange_n(&s_aot_registry_spin, 1, __ATOMIC_ACQUIRE)) {
    }
    if (!s_aot_registry_mutex_init) {
        s_aot_registry_mutex_init = ymutex_create(&s_aot_registry_mutex);
    }
    __atomic_store_n(&s_aot_registry_spin, 0, __ATOMIC_RELEASE);
    if (s_aot_registry_mutex_init) ymutex_lock(&s_aot_registry_mutex);
}

static void aot_reg_unlock(void) {
    if (s_aot_registry_mutex_init) ymutex_unlock(&s_aot_registry_mutex);
}
#else
static void aot_reg_lock(void) {}
static void aot_reg_unlock(void) {}
#endif

b8 yscript_aot_registry_add(const YSCRIPT_AOT_MODULE* module) {
    if (!module || module->api_version != YSCRIPT_AOT_API_VERSION || !module->exec_func) return false;
    aot_reg_lock();
    for (u32 i = 0; i < s_aot_registry_count; ++i) {
        if (s_aot_registry[i] == module) {
            aot_reg_unlock();
            return true;
        }
        if (asset_id_is_valid(module->asset_id) && asset_id_equal(s_aot_registry[i]->asset_id, module->asset_id)) {
            s_aot_registry[i] = module;
            aot_reg_unlock();
            return true;
        }
        if (module->path && module->path[0] && s_aot_registry[i]->path && strcmp(s_aot_registry[i]->path, module->path) == 0) {
            s_aot_registry[i] = module;
            aot_reg_unlock();
            return true;
        }
    }
    if (s_aot_registry_count >= YSCRIPT_AOT_REGISTRY_MAX) {
        aot_reg_unlock();
        return false;
    }
    s_aot_registry[s_aot_registry_count++] = module;
    aot_reg_unlock();
    return true;
}

void yscript_aot_registry_remove(const YSCRIPT_AOT_MODULE* module) {
    if (!module) return;
    aot_reg_lock();
    for (u32 i = 0; i < s_aot_registry_count; ++i) {
        if (s_aot_registry[i] == module) {
            s_aot_registry[i] = s_aot_registry[s_aot_registry_count - 1U];
            s_aot_registry[--s_aot_registry_count] = 0;
            break;
        }
    }
    aot_reg_unlock();
}

const YSCRIPT_AOT_MODULE* yscript_aot_registry_find_by_id(ASSET_ID id) {
    if (!asset_id_is_valid(id)) return 0;
    aot_reg_lock();
    const YSCRIPT_AOT_MODULE* found = 0;
    for (u32 i = 0; i < s_aot_registry_count; ++i) {
        if (asset_id_equal(s_aot_registry[i]->asset_id, id)) {
            found = s_aot_registry[i];
            break;
        }
    }
    aot_reg_unlock();
    return found;
}

const YSCRIPT_AOT_MODULE* yscript_aot_registry_find_by_path(const char* path) {
    if (!path || !path[0]) return 0;
    aot_reg_lock();
    const YSCRIPT_AOT_MODULE* found = 0;
    for (u32 i = 0; i < s_aot_registry_count; ++i) {
        if (s_aot_registry[i]->path && strcmp(s_aot_registry[i]->path, path) == 0) {
            found = s_aot_registry[i];
            break;
        }
    }
    aot_reg_unlock();
    return found;
}

u32 yscript_aot_registry_count(void) {
    aot_reg_lock();
    u32 c = s_aot_registry_count;
    aot_reg_unlock();
    return c;
}

void yscript_aot_registry_clear(void) {
    aot_reg_lock();
    s_aot_registry_count = 0;
    aot_reg_unlock();
}

// ---- Dynamic AOT bundle loader ----

b8 yscript_aot_library_load(const char* bundle_dir, YSCRIPT_AOT_LIBRARY* out_lib) {
    if (!out_lib) return false;
    memset(out_lib, 0, sizeof(*out_lib));
#if defined(YSCRIPT_STANDALONE) || defined(__EMSCRIPTEN__)
    (void)bundle_dir;
    return false;
#else
    char candidates[3][VFS_PATH_MAX];
    u32 count = 0;
    const char* prefix = platform_dynamic_library_prefix();
    if (prefix[0] == '.' && prefix[1] == '/') prefix += 2;
    const char* ext = platform_dynamic_library_extension();
#ifdef YPLATFORM_ANDROID
    (void)bundle_dir;
    snprintf(candidates[count++], VFS_PATH_MAX, "%sywmaa_aot_scripts%s", prefix, ext);
#else
    const char* dir = (bundle_dir && bundle_dir[0]) ? bundle_dir : ".";
    snprintf(candidates[count++], VFS_PATH_MAX, "%s/lib/%sywmaa_aot_scripts%s", dir, prefix, ext);
    snprintf(candidates[count++], VFS_PATH_MAX, "%s/%sywmaa_aot_scripts%s", dir, prefix, ext);
#endif
    char reason[256] = {0};
    for (u32 i = 0; i < count; ++i) {
        if (!platform_dynamic_library_open(candidates[i], &out_lib->dyn_lib, reason, sizeof(reason))) continue;
        if (!platform_dynamic_library_load_function("ywmaa_aot_scripts_register", &out_lib->dyn_lib)) {
            platform_dynamic_library_unload(&out_lib->dyn_lib);
            continue;
        }
        PFN_ysaot_bundle_register reg_fn = (PFN_ysaot_bundle_register)(uintptr_t)out_lib->dyn_lib.functions[0].pfn;
        PFN_ysaot_bundle_unregister unreg_fn = 0;
        if (platform_dynamic_library_load_function("ywmaa_aot_scripts_unregister", &out_lib->dyn_lib)) {
            unreg_fn = (PFN_ysaot_bundle_unregister)(uintptr_t)out_lib->dyn_lib.functions[1].pfn;
        }
        reg_fn(yscript_aot_host_api_default());
        out_lib->unregister_fn = unreg_fn;
        out_lib->loaded = true;
        PRINT_INFO("Loaded AOT YScript bundle from '%s' (%u registered).", candidates[i], yscript_aot_registry_count());
        return true;
    }
    return false;
#endif
}

void yscript_aot_library_unload(YSCRIPT_AOT_LIBRARY* lib) {
    if (!lib || !lib->loaded) return;
#if !defined(YSCRIPT_STANDALONE) && !defined(__EMSCRIPTEN__)
    if (lib->unregister_fn) lib->unregister_fn(yscript_aot_host_api_default());
    platform_dynamic_library_unload(&lib->dyn_lib);
#endif
    memset(lib, 0, sizeof(*lib));
}

// ---- SCRIPT_BACKEND implementation ----

typedef struct YSCRIPT_AOT_BACKEND_CTX {
    YSCRIPT_RUNTIME* runtime;
    YSCRIPT_AOT_CONFIG config;
} YSCRIPT_AOT_BACKEND_CTX;

typedef struct YSCRIPT_AOT_MOD_IMPL {
    YSCRIPT_AOT_BACKEND_CTX* backend;
    const YSCRIPT_AOT_MODULE* aot;
    u64 memory_cap_bytes;
} YSCRIPT_AOT_MOD_IMPL;

typedef struct YSCRIPT_AOT_INST_IMPL {
    YSCRIPT_AOT_MOD_IMPL* mod;
    YSAOT_CTX ctx;
} YSCRIPT_AOT_INST_IMPL;

static E_YSCRIPT_STATUS yaot_load_module(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    YSCRIPT_AOT_BACKEND_CTX* ctx = backend_ctx;
    if (!ctx || !desc || !out_module) return YSCRIPT_ERR_INVALID_ARG;

    const YSCRIPT_AOT_MODULE* aot = 0;
    if (desc->bytes && desc->byte_size == sizeof(YSCRIPT_AOT_MODULE)) {
        const YSCRIPT_AOT_MODULE* cand = (const YSCRIPT_AOT_MODULE*)desc->bytes;
        if (cand->api_version == YSCRIPT_AOT_API_VERSION && cand->exec_func) aot = cand;
    }
    if (!aot && asset_id_is_valid(desc->asset_id)) {
        aot = yscript_aot_registry_find_by_id(desc->asset_id);
    }
    if (!aot && desc->path && desc->path[0]) {
        aot = yscript_aot_registry_find_by_path(desc->path);
    }
    if (!aot) return YSCRIPT_ERR_LOAD_FAILED;
    if (aot->api_version != YSCRIPT_AOT_API_VERSION) return YSCRIPT_ERR_API_VERSION_MISMATCH;
    if (!aot->exec_func) return YSCRIPT_ERR_LOAD_FAILED;
    if (aot->schema && !ystruct_check(aot->schema)) return YSCRIPT_ERR_LOAD_FAILED;

    const ALLOCATOR* alloc = yscript_runtime_allocator(ctx->runtime);
    YSCRIPT_AOT_MOD_IMPL* impl = allocator_allocate(alloc, sizeof(YSCRIPT_AOT_MOD_IMPL), _Alignof(YSCRIPT_AOT_MOD_IMPL), MEMORY_TAG_GAME);
    if (!impl) return YSCRIPT_ERR_NO_MEMORY;
    impl->backend = ctx;
    impl->aot = aot;
    impl->memory_cap_bytes = desc->memory_cap_bytes ? desc->memory_cap_bytes : ctx->config.default_memory_cap_bytes;
    *out_module = impl;
    return YSCRIPT_OK;
}

static void yaot_unload_module(void* backend_ctx, void* module) {
    YSCRIPT_AOT_BACKEND_CTX* ctx = backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* impl = module;
    if (!ctx || !impl) return;
    allocator_free(yscript_runtime_allocator(ctx->runtime), impl, sizeof(YSCRIPT_AOT_MOD_IMPL));
}

static void yaot_destroy_ctx(YSAOT_CTX* ctx) {
    aot_clear_temps(ctx);
    aot_free(ctx, ctx->temp_strings, (u64)ctx->temp_str_cap * sizeof(YSAOT_STR));
    aot_free(ctx, ctx->temp_arrays, (u64)ctx->temp_arr_cap * sizeof(YSAOT_ARR));
    if (ctx->global_strings) {
        for (u32 g = 0; g < ctx->global_count; ++g) {
            aot_free(ctx, ctx->global_strings[g].data, ctx->global_strings[g].cap);
        }
        allocator_free(&ctx->base_alloc, ctx->global_strings, (u64)ctx->global_count * sizeof(YSAOT_STR));
    }
    if (ctx->global_arrays) {
        for (u32 g = 0; g < ctx->global_count; ++g) {
            aot_free(ctx, ctx->global_arrays[g].items, (u64)ctx->global_arrays[g].cap * sizeof(YSAOT_VAL));
        }
        allocator_free(&ctx->base_alloc, ctx->global_arrays, (u64)ctx->global_count * sizeof(YSAOT_ARR));
    }
    allocator_free(&ctx->base_alloc, ctx->globals, (u64)ctx->global_count * sizeof(YSAOT_VAL));
}

static E_YSCRIPT_STATUS yaot_create_instance(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    YSCRIPT_AOT_BACKEND_CTX* bctx = backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* mod = module;
    if (!bctx || !mod || !out_instance) return YSCRIPT_ERR_INVALID_ARG;
    const ALLOCATOR* alloc = yscript_runtime_allocator(bctx->runtime);

    YSCRIPT_AOT_INST_IMPL* inst = allocator_allocate(alloc, sizeof(YSCRIPT_AOT_INST_IMPL), _Alignof(YSCRIPT_AOT_INST_IMPL), MEMORY_TAG_GAME);
    if (!inst) return YSCRIPT_ERR_NO_MEMORY;
    memset(inst, 0, sizeof(*inst));
    inst->mod = mod;
    inst->ctx.base_alloc = *alloc;
    inst->ctx.mod = mod->aot;
    inst->ctx.entity = entity;
    inst->ctx.memory_cap_bytes = mod->memory_cap_bytes;
    inst->ctx.max_call_depth = bctx->config.max_call_depth ? bctx->config.max_call_depth : YSCRIPT_AOT_MAX_CALL_DEPTH;

    u32 gc = mod->aot->global_count;
    if (gc > 0) {
        inst->ctx.globals = allocator_allocate(alloc, (u64)gc * sizeof(YSAOT_VAL), _Alignof(YSAOT_VAL), MEMORY_TAG_GAME);
        inst->ctx.global_strings = allocator_allocate(alloc, (u64)gc * sizeof(YSAOT_STR), _Alignof(YSAOT_STR), MEMORY_TAG_GAME);
        inst->ctx.global_arrays = allocator_allocate(alloc, (u64)gc * sizeof(YSAOT_ARR), _Alignof(YSAOT_ARR), MEMORY_TAG_GAME);
        if (!inst->ctx.globals || !inst->ctx.global_strings || !inst->ctx.global_arrays) {
            yaot_destroy_ctx(&inst->ctx);
            allocator_free(alloc, inst, sizeof(YSCRIPT_AOT_INST_IMPL));
            return YSCRIPT_ERR_NO_MEMORY;
        }
        inst->ctx.global_count = gc;
        for (u32 g = 0; g < gc; ++g) {
            const YSCRIPT_AOT_GLOBAL_DESC* gl = &mod->aot->globals[g];
            YSAOT_VAL v = {.type = (u8)gl->type};
            switch ((E_YSCRIPT_IR_TYPE)gl->type) {
                case YSCRIPT_TYPE_BOOL: v.as.b = gl->default_b; break;
                case YSCRIPT_TYPE_I32:
                case YSCRIPT_TYPE_I64: v.as.i = gl->default_i; break;
                case YSCRIPT_TYPE_F32:
                case YSCRIPT_TYPE_F64: v.as.f = gl->default_f; break;
                case YSCRIPT_TYPE_VEC2:
                case YSCRIPT_TYPE_VEC3:
                case YSCRIPT_TYPE_VEC4:
                case YSCRIPT_TYPE_QUAT:
                case YSCRIPT_TYPE_COLOR:
                    memcpy(v.as.vec, gl->default_vec, sizeof(v.as.vec));
                    if (gl->type == (u32)YSCRIPT_TYPE_QUAT && !gl->has_default) v.as.vec[3] = 1.0f;
                    break;
                case YSCRIPT_TYPE_STRING: {
                    const char* s = gl->default_str ? gl->default_str : "";
                    (void)aot_global_set_string(&inst->ctx, g, s, (u32)strlen(s));
                    continue;
                }
                case YSCRIPT_TYPE_ARRAY:
                    v.as.arr_id = YSAOT_ARR_FLAG_GLOBAL | g;
                    break;
                case YSCRIPT_TYPE_NAME: v.as.name = (yname)gl->default_u; break;
                case YSCRIPT_TYPE_ENTITY: v.as.entity = ENTITY_HANDLE_INVALID; break;
                default: break;
            }
            inst->ctx.globals[g] = v;
        }
    }

    *out_instance = inst;
    return YSCRIPT_OK;
}

static void yaot_destroy_instance(void* backend_ctx, void* module, void* instance) {
    YSCRIPT_AOT_BACKEND_CTX* bctx = backend_ctx;
    (void)module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!inst) return;
    yaot_destroy_ctx(&inst->ctx);
    if (bctx) allocator_free(yscript_runtime_allocator(bctx->runtime), inst, sizeof(YSCRIPT_AOT_INST_IMPL));
}

static E_YSCRIPT_STATUS yaot_call_lifecycle(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    (void)backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* mod = module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!mod || !inst || !args) return YSCRIPT_ERR_INVALID_ARG;
    const YSCRIPT_AOT_HOST_API* host = yscript_aot_host_api_default();

    if (!inst->ctx.initialized && mod->aot->init_func >= 0) {
        inst->ctx.initialized = true;
        inst->ctx.call_depth = 0;
        YSAOT_VAL ret = {0};
        E_YSCRIPT_STATUS ist = mod->aot->exec_func(host, &inst->ctx, args, (u32)mod->aot->init_func, 0, 0, &ret);
        aot_clear_temps(&inst->ctx);
        if (ist != YSCRIPT_OK) return ist;
    } else {
        inst->ctx.initialized = true;
    }

    if ((u32)hook >= 5U) return YSCRIPT_ERR_INVALID_ARG;
    i32 fn_idx = mod->aot->lifecycle_funcs[hook];
    if (fn_idx < 0) return YSCRIPT_OK;

    YSAOT_VAL hargs[3] = {0};
    u32 argc = 0;
    if (hook == YSCRIPT_LIFECYCLE_ON_UPDATE || hook == YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE) {
        hargs[0] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_F32, .as.f = (f64)args->delta_time};
        argc = 1U;
    } else if (hook == YSCRIPT_LIFECYCLE_ON_EVENT && args->event) {
        hargs[0] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_NAME, .as.name = args->event->name};
        hargs[1] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_ENTITY, .as.entity = args->event->sender};
        hargs[2] = (YSAOT_VAL){.type = (u8)YSCRIPT_TYPE_I64, .as.i = args->event->payload.i64_val[0]};
        argc = 3U;
    }

    inst->ctx.call_depth = 0;
    YSAOT_VAL ret = {0};
    E_YSCRIPT_STATUS st = mod->aot->exec_func(host, &inst->ctx, args, (u32)fn_idx, hargs, argc, &ret);
    aot_clear_temps(&inst->ctx);
    return st;
}

static const YSTRUCT_DESC* yaot_reflect_properties(void* backend_ctx, void* module) {
    (void)backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* mod = module;
    return (mod && mod->aot) ? mod->aot->schema : 0;
}

static E_YSCRIPT_STATUS yaot_property_buffer_get(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* mod = module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!mod || !inst || !out_buf || !mod->aot->schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (buf_size != mod->aot->schema->size) return YSCRIPT_ERR_INVALID_ARG;

    u8* dst = out_buf;
    memset(dst, 0, buf_size);
    for (u32 i = 0; i < mod->aot->prop_count; ++i) {
        const YSCRIPT_AOT_PROP_MAP* pm = &mod->aot->prop_maps[i];
        YSAOT_VAL v = inst->ctx.globals[pm->global_idx];
        u8* p = dst + pm->offset;
        switch ((E_YSCRIPT_IR_TYPE)pm->type) {
            case YSCRIPT_TYPE_BOOL: { b8 x = v.as.b; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_I32: { i32 x = (i32)v.as.i; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_I64: { i64 x = v.as.i; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_F32: { f32 x = (f32)v.as.f; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_F64: { f64 x = v.as.f; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_VEC2: memcpy(p, v.as.vec, sizeof(Vector2)); break;
            case YSCRIPT_TYPE_VEC3: memcpy(p, v.as.vec, sizeof(Vector3)); break;
            case YSCRIPT_TYPE_VEC4: memcpy(p, v.as.vec, sizeof(Vector4)); break;
            case YSCRIPT_TYPE_QUAT: memcpy(p, v.as.vec, sizeof(Quaternion)); break;
            case YSCRIPT_TYPE_COLOR: memcpy(p, v.as.vec, sizeof(Color)); break;
            case YSCRIPT_TYPE_STRING: {
                u32 len = 0;
                const char* s = aot_val_cstr(&inst->ctx, v, &len);
                if (len >= YSCRIPT_IR_STRING_PROP_MAX) len = YSCRIPT_IR_STRING_PROP_MAX - 1U;
                if (len > 0) memcpy(p, s, len);
                p[len] = '\0';
                break;
            }
            case YSCRIPT_TYPE_NAME: { yname x = v.as.name; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_ENTITY: { ENTITY_HANDLE x = v.as.entity; memcpy(p, &x, sizeof(x)); break; }
            default: break;
        }
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS yaot_property_buffer_set(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    (void)backend_ctx;
    YSCRIPT_AOT_MOD_IMPL* mod = module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!mod || !inst || !buf || !mod->aot->schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (buf_size != mod->aot->schema->size) return YSCRIPT_ERR_INVALID_ARG;

    const u8* src = buf;
    for (u32 i = 0; i < mod->aot->prop_count; ++i) {
        const YSCRIPT_AOT_PROP_MAP* pm = &mod->aot->prop_maps[i];
        const u8* p = src + pm->offset;
        YSAOT_VAL v = {.type = (u8)pm->type};
        switch ((E_YSCRIPT_IR_TYPE)pm->type) {
            case YSCRIPT_TYPE_BOOL: { b8 x = false; memcpy(&x, p, sizeof(x)); v.as.b = x; break; }
            case YSCRIPT_TYPE_I32: { i32 x = 0; memcpy(&x, p, sizeof(x)); v.as.i = (i64)x; break; }
            case YSCRIPT_TYPE_I64: { i64 x = 0; memcpy(&x, p, sizeof(x)); v.as.i = x; break; }
            case YSCRIPT_TYPE_F32: { f32 x = 0.0f; memcpy(&x, p, sizeof(x)); v.as.f = (f64)x; break; }
            case YSCRIPT_TYPE_F64: { f64 x = 0.0; memcpy(&x, p, sizeof(x)); v.as.f = x; break; }
            case YSCRIPT_TYPE_VEC2: memcpy(v.as.vec, p, sizeof(Vector2)); break;
            case YSCRIPT_TYPE_VEC3: memcpy(v.as.vec, p, sizeof(Vector3)); break;
            case YSCRIPT_TYPE_VEC4: memcpy(v.as.vec, p, sizeof(Vector4)); break;
            case YSCRIPT_TYPE_QUAT: memcpy(v.as.vec, p, sizeof(Quaternion)); break;
            case YSCRIPT_TYPE_COLOR: memcpy(v.as.vec, p, sizeof(Color)); break;
            case YSCRIPT_TYPE_STRING: {
                char tmp[YSCRIPT_IR_STRING_PROP_MAX];
                memcpy(tmp, p, sizeof(tmp));
                tmp[sizeof(tmp) - 1U] = '\0';
                if (!aot_global_set_string(&inst->ctx, pm->global_idx, tmp, (u32)strlen(tmp))) {
                    return YSCRIPT_ERR_NO_MEMORY;
                }
                continue;
            }
            case YSCRIPT_TYPE_NAME: { yname x = YNAME_NONE; memcpy(&x, p, sizeof(x)); v.as.name = x; break; }
            case YSCRIPT_TYPE_ENTITY: { ENTITY_HANDLE x = ENTITY_HANDLE_INVALID; memcpy(&x, p, sizeof(x)); v.as.entity = x; break; }
            default: continue;
        }
        inst->ctx.globals[pm->global_idx] = v;
    }
    return YSCRIPT_OK;
}

// Byte-for-byte identical to script_yscript_backend.c snapshot format ("YSSP" v1).
typedef struct YS_AOT_SNAP_HDR {
    u32 magic;
    u32 version;
    u32 global_count;
    u32 initialized;
} YS_AOT_SNAP_HDR;

typedef struct YS_AOT_SNAP_ENTRY {
    u32 type;
    u32 reserved;
    union {
        u64 raw[2];
        f32 vec[4];
        char str[YSCRIPT_IR_STRING_PROP_MAX];
    } data;
} YS_AOT_SNAP_ENTRY;

static E_YSCRIPT_STATUS yaot_snapshot_save(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)backend_ctx;
    (void)module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!inst || !out_size) return YSCRIPT_ERR_INVALID_ARG;
    u64 total = sizeof(YS_AOT_SNAP_HDR) + (u64)inst->ctx.global_count * sizeof(YS_AOT_SNAP_ENTRY);
    *out_size = total;
    if (!out_buf || cap < total) return YSCRIPT_ERR_NO_MEMORY;

    YS_AOT_SNAP_HDR hdr = {
        .magic = YSCRIPT_AOT_SNAPSHOT_MAGIC,
        .version = YSCRIPT_AOT_SNAPSHOT_VERSION,
        .global_count = inst->ctx.global_count,
        .initialized = inst->ctx.initialized ? 1U : 0U,
    };
    memcpy(out_buf, &hdr, sizeof(hdr));
    u8* cursor = (u8*)out_buf + sizeof(hdr);
    for (u32 g = 0; g < inst->ctx.global_count; ++g) {
        YS_AOT_SNAP_ENTRY e = {.type = inst->ctx.globals[g].type};
        if (e.type == (u32)YSCRIPT_TYPE_STRING) {
            u32 len = 0;
            const char* s = aot_val_cstr(&inst->ctx, inst->ctx.globals[g], &len);
            if (len >= sizeof(e.data.str)) len = (u32)sizeof(e.data.str) - 1U;
            if (len > 0) memcpy(e.data.str, s, len);
            e.data.str[len] = '\0';
        } else if (e.type == (u32)YSCRIPT_TYPE_VEC2 || e.type == (u32)YSCRIPT_TYPE_VEC3 ||
                   e.type == (u32)YSCRIPT_TYPE_VEC4 || e.type == (u32)YSCRIPT_TYPE_QUAT ||
                   e.type == (u32)YSCRIPT_TYPE_COLOR) {
            memcpy(e.data.vec, inst->ctx.globals[g].as.vec, sizeof(e.data.vec));
        } else {
            memcpy(&e.data.raw, &inst->ctx.globals[g].as, sizeof(inst->ctx.globals[g].as) < sizeof(e.data.raw) ? sizeof(inst->ctx.globals[g].as) : sizeof(e.data.raw));
        }
        memcpy(cursor, &e, sizeof(e));
        cursor += sizeof(e);
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS yaot_snapshot_restore(void* backend_ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)backend_ctx;
    (void)module;
    YSCRIPT_AOT_INST_IMPL* inst = instance;
    if (!inst || !buf || size < sizeof(YS_AOT_SNAP_HDR)) return YSCRIPT_ERR_INVALID_ARG;
    YS_AOT_SNAP_HDR hdr = {0};
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != YSCRIPT_AOT_SNAPSHOT_MAGIC || hdr.version != YSCRIPT_AOT_SNAPSHOT_VERSION || hdr.global_count != inst->ctx.global_count) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    u64 total = sizeof(YS_AOT_SNAP_HDR) + (u64)hdr.global_count * sizeof(YS_AOT_SNAP_ENTRY);
    if (size != total) return YSCRIPT_ERR_INVALID_ARG;

    inst->ctx.initialized = (hdr.initialized != 0);
    const u8* cursor = (const u8*)buf + sizeof(hdr);
    for (u32 g = 0; g < hdr.global_count; ++g) {
        YS_AOT_SNAP_ENTRY e = {0};
        memcpy(&e, cursor, sizeof(e));
        cursor += sizeof(e);
        if (e.type == (u32)YSCRIPT_TYPE_STRING) {
            e.data.str[sizeof(e.data.str) - 1U] = '\0';
            if (!aot_global_set_string(&inst->ctx, g, e.data.str, (u32)strlen(e.data.str))) return YSCRIPT_ERR_NO_MEMORY;
        } else if (e.type == (u32)YSCRIPT_TYPE_VEC2 || e.type == (u32)YSCRIPT_TYPE_VEC3 ||
                   e.type == (u32)YSCRIPT_TYPE_VEC4 || e.type == (u32)YSCRIPT_TYPE_QUAT ||
                   e.type == (u32)YSCRIPT_TYPE_COLOR) {
            inst->ctx.globals[g].type = (u8)e.type;
            memcpy(inst->ctx.globals[g].as.vec, e.data.vec, sizeof(e.data.vec));
        } else {
            inst->ctx.globals[g].type = (u8)e.type;
            memcpy(&inst->ctx.globals[g].as, &e.data.raw, sizeof(inst->ctx.globals[g].as) < sizeof(e.data.raw) ? sizeof(inst->ctx.globals[g].as) : sizeof(e.data.raw));
        }
    }
    return YSCRIPT_OK;
}

static void yaot_shutdown(void* backend_ctx) {
    YSCRIPT_AOT_BACKEND_CTX* ctx = backend_ctx;
    if (ctx) allocator_free(yscript_runtime_allocator(ctx->runtime), ctx, sizeof(YSCRIPT_AOT_BACKEND_CTX));
}

E_YSCRIPT_STATUS yscript_aot_backend_register(YSCRIPT_RUNTIME* runtime, const YSCRIPT_AOT_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime) return YSCRIPT_ERR_INVALID_ARG;
    if (out_id) *out_id = YSCRIPT_BACKEND_ID_INVALID;
    const ALLOCATOR* alloc = yscript_runtime_allocator(runtime);
    YSCRIPT_AOT_BACKEND_CTX* ctx = allocator_allocate(alloc, sizeof(YSCRIPT_AOT_BACKEND_CTX), _Alignof(YSCRIPT_AOT_BACKEND_CTX), MEMORY_TAG_GAME);
    if (!ctx) return YSCRIPT_ERR_NO_MEMORY;
    ctx->runtime = runtime;
    ctx->config = (YSCRIPT_AOT_CONFIG){
        .default_memory_cap_bytes = (config && config->default_memory_cap_bytes) ? config->default_memory_cap_bytes : YSCRIPT_AOT_DEFAULT_MEMORY_CAP,
        .max_call_depth = (config && config->max_call_depth) ? config->max_call_depth : YSCRIPT_AOT_MAX_CALL_DEPTH,
    };
    const SCRIPT_BACKEND vtable = {
        .api_version = YSCRIPT_API_VERSION,
        .name = YSCRIPT_BACKEND_YSCRIPT_AOT_NAME,
        .user_data = ctx,
        .load_module = yaot_load_module,
        .unload_module = yaot_unload_module,
        .reload_module = 0,
        .create_instance = yaot_create_instance,
        .destroy_instance = yaot_destroy_instance,
        .call_lifecycle = yaot_call_lifecycle,
        .reflect_properties = yaot_reflect_properties,
        .property_buffer_get = yaot_property_buffer_get,
        .property_buffer_set = yaot_property_buffer_set,
        .snapshot_save = yaot_snapshot_save,
        .snapshot_restore = yaot_snapshot_restore,
        .shutdown = yaot_shutdown,
    };
    E_YSCRIPT_STATUS st = yscript_backend_register(runtime, &vtable, out_id);
    if (st != YSCRIPT_OK) allocator_free(alloc, ctx, sizeof(YSCRIPT_AOT_BACKEND_CTX));
    return st;
}

E_YSCRIPT_STATUS yscript_aot_module_load(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID backend_id, const YSCRIPT_AOT_MODULE* aot_mod, YSCRIPT_MODULE_HANDLE* out_module) {
    if (!runtime || !aot_mod || !out_module) return YSCRIPT_ERR_INVALID_ARG;
    const YSCRIPT_MODULE_DESC desc = {
        .asset_id = aot_mod->asset_id,
        .name = aot_mod->name,
        .bytes = (const u8*)aot_mod,
        .byte_size = sizeof(*aot_mod),
        .path = aot_mod->path,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    };
    return yscript_module_load(runtime, backend_id, &desc, out_module);
}
