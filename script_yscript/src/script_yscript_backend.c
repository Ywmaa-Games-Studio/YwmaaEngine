#include "script_yscript_internal.h"
#include "yscript_ast.h"
#include "yscript_vm.h"

#include "core/logger.h"

#include <string.h>

#define YSCRIPT_SNAPSHOT_MAGIC   0x59535350U  // "YSSP"
#define YSCRIPT_SNAPSHOT_VERSION 1U

typedef struct YSCRIPT_BACKEND_CTX {
    YSCRIPT_RUNTIME* runtime;
    SCRIPT_YSCRIPT_CONFIG config;
} YSCRIPT_BACKEND_CTX;

typedef struct YSCRIPT_PROP_MAP {
    u32 global_idx;
    u32 offset;
    u32 size;
    E_YSCRIPT_IR_TYPE type;
} YSCRIPT_PROP_MAP;

typedef struct YSCRIPT_MODULE_IMPL {
    YSCRIPT_BACKEND_CTX* backend;
    YSCRIPT_IR* ir;
    YSCRIPT_BC_MODULE* bc;
    u64 memory_cap_bytes;
    u64 tick_fuel_budget;

    // Dynamically constructed YSTRUCT_DESC for reflected var globals.
    b8 has_schema;
    YSTRUCT_DESC schema;
    YPROPERTY_DESC* props;
    YSCRIPT_PROP_MAP* prop_maps;
    u32 prop_count;
    u8* default_bytes;
    u32 default_size;
} YSCRIPT_MODULE_IMPL;

typedef struct YSCRIPT_INSTANCE_IMPL {
    YSCRIPT_MODULE_IMPL* mod;
    YSCRIPT_VM_INSTANCE* vm;
} YSCRIPT_INSTANCE_IMPL;

static b8 ir_type_to_yprop(E_YSCRIPT_IR_TYPE t, E_YPROPERTY_TYPE* out_pt, u32* out_size, u32* out_align) {
    switch (t) {
        case YSCRIPT_TYPE_BOOL:   *out_pt = YPROPERTY_TYPE_BOOL;          *out_size = (u32)sizeof(b8);            *out_align = (u32)_Alignof(b8);            return true;
        case YSCRIPT_TYPE_I32:    *out_pt = YPROPERTY_TYPE_I32;           *out_size = (u32)sizeof(i32);           *out_align = (u32)_Alignof(i32);           return true;
        case YSCRIPT_TYPE_I64:    *out_pt = YPROPERTY_TYPE_I64;           *out_size = (u32)sizeof(i64);           *out_align = (u32)_Alignof(i64);           return true;
        case YSCRIPT_TYPE_F32:    *out_pt = YPROPERTY_TYPE_F32;           *out_size = (u32)sizeof(f32);           *out_align = (u32)_Alignof(f32);           return true;
        case YSCRIPT_TYPE_F64:    *out_pt = YPROPERTY_TYPE_F64;           *out_size = (u32)sizeof(f64);           *out_align = (u32)_Alignof(f64);           return true;
        case YSCRIPT_TYPE_VEC2:   *out_pt = YPROPERTY_TYPE_VEC2;          *out_size = (u32)sizeof(Vector2);       *out_align = (u32)_Alignof(Vector2);       return true;
        case YSCRIPT_TYPE_VEC3:   *out_pt = YPROPERTY_TYPE_VEC3;          *out_size = (u32)sizeof(Vector3);       *out_align = (u32)_Alignof(Vector3);       return true;
        case YSCRIPT_TYPE_VEC4:   *out_pt = YPROPERTY_TYPE_VEC4;          *out_size = (u32)sizeof(Vector4);       *out_align = (u32)_Alignof(Vector4);       return true;
        case YSCRIPT_TYPE_QUAT:   *out_pt = YPROPERTY_TYPE_QUAT;          *out_size = (u32)sizeof(Quaternion);    *out_align = (u32)_Alignof(Quaternion);    return true;
        case YSCRIPT_TYPE_COLOR:  *out_pt = YPROPERTY_TYPE_COLOR;         *out_size = (u32)sizeof(Color);         *out_align = (u32)_Alignof(Color);         return true;
        case YSCRIPT_TYPE_STRING: *out_pt = YPROPERTY_TYPE_STRING;        *out_size = YSCRIPT_IR_STRING_PROP_MAX; *out_align = 1U;                             return true;
        case YSCRIPT_TYPE_NAME:   *out_pt = YPROPERTY_TYPE_YNAME;         *out_size = (u32)sizeof(yname);         *out_align = (u32)_Alignof(yname);         return true;
        case YSCRIPT_TYPE_ENTITY: *out_pt = YPROPERTY_TYPE_ENTITY_HANDLE; *out_size = (u32)sizeof(ENTITY_HANDLE); *out_align = (u32)_Alignof(ENTITY_HANDLE); return true;
        default: return false;
    }
}

static u32 align_up_u32(u32 v, u32 a) {
    if (a <= 1U) return v;
    return (v + a - 1U) & ~(a - 1U);
}

static void write_global_default_to_buf(const YSCRIPT_IR_GLOBAL* gl, u8* dst) {
    switch (gl->type) {
        case YSCRIPT_TYPE_BOOL:   { b8 v = gl->default_val.b; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_I32:    { i32 v = (i32)gl->default_val.i; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_I64:    { i64 v = gl->default_val.i; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_F32:    { f32 v = (f32)gl->default_val.f; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_F64:    { f64 v = gl->default_val.f; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_VEC2:   memcpy(dst, gl->default_val.vec, sizeof(Vector2)); break;
        case YSCRIPT_TYPE_VEC3:   memcpy(dst, gl->default_val.vec, sizeof(Vector3)); break;
        case YSCRIPT_TYPE_VEC4:   memcpy(dst, gl->default_val.vec, sizeof(Vector4)); break;
        case YSCRIPT_TYPE_QUAT: {
            Quaternion q = {{{gl->default_val.vec[0], gl->default_val.vec[1], gl->default_val.vec[2], gl->has_default ? gl->default_val.vec[3] : 1.0f}}};
            memcpy(dst, &q, sizeof(q));
            break;
        }
        case YSCRIPT_TYPE_COLOR:  memcpy(dst, gl->default_val.vec, sizeof(Color)); break;
        case YSCRIPT_TYPE_STRING: {
            u32 len = (u32)strlen(gl->default_val.str);
            if (len >= YSCRIPT_IR_STRING_PROP_MAX) len = YSCRIPT_IR_STRING_PROP_MAX - 1U;
            if (len > 0) memcpy(dst, gl->default_val.str, len);
            dst[len] = '\0';
            break;
        }
        case YSCRIPT_TYPE_NAME:   { yname v = (yname)gl->default_val.u; memcpy(dst, &v, sizeof(v)); break; }
        case YSCRIPT_TYPE_ENTITY: { ENTITY_HANDLE h = ENTITY_HANDLE_INVALID; memcpy(dst, &h, sizeof(h)); break; }
        default: break;
    }
}

static void build_schema(YSCRIPT_MODULE_IMPL* mod, const ALLOCATOR* alloc) {
    u32 count = 0;
    for (u32 g = 0; g < mod->ir->global_count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &mod->ir->globals[g];
        if (gl->is_const || gl->hidden) continue;
        E_YPROPERTY_TYPE pt;
        u32 sz, al;
        if (ir_type_to_yprop(gl->type, &pt, &sz, &al)) ++count;
    }
    if (count == 0) return;

    mod->props = allocator_allocate(alloc, (u64)count * sizeof(YPROPERTY_DESC), _Alignof(YPROPERTY_DESC), MEMORY_TAG_GAME);
    mod->prop_maps = allocator_allocate(alloc, (u64)count * sizeof(YSCRIPT_PROP_MAP), _Alignof(YSCRIPT_PROP_MAP), MEMORY_TAG_GAME);
    if (!mod->props || !mod->prop_maps) return;

    u32 offset = 0;
    u32 max_align = 1U;
    u32 idx = 0;
    for (u32 g = 0; g < mod->ir->global_count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &mod->ir->globals[g];
        if (gl->is_const || gl->hidden) continue;
        E_YPROPERTY_TYPE pt = YPROPERTY_TYPE_NONE;
        u32 sz = 0, al = 1U;
        if (!ir_type_to_yprop(gl->type, &pt, &sz, &al)) continue;
        offset = align_up_u32(offset, al);
        if (al > max_align) max_align = al;
        mod->props[idx] = (YPROPERTY_DESC){
            .name = gl->name,
            .old_name = gl->old_name[0] ? gl->old_name : 0,
            .label = gl->label[0] ? gl->label : 0,
            .tooltip = gl->tooltip[0] ? gl->tooltip : 0,
            .type = pt,
            .flags = gl->prop_flags,
            .offset = offset,
            .size = sz,
            .min = gl->min,
            .max = gl->max,
            .step = gl->step,
        };
        mod->prop_maps[idx] = (YSCRIPT_PROP_MAP){
            .global_idx = g,
            .offset = offset,
            .size = sz,
            .type = gl->type,
        };
        offset += sz;
        ++idx;
    }

    u32 total_size = align_up_u32(offset, max_align);
    mod->default_bytes = allocator_allocate(alloc, total_size, max_align, MEMORY_TAG_GAME);
    if (!mod->default_bytes) return;
    mod->default_size = total_size;
    mod->prop_count = count;

    for (u32 i = 0; i < count; ++i) {
        write_global_default_to_buf(&mod->ir->globals[mod->prop_maps[i].global_idx], mod->default_bytes + mod->prop_maps[i].offset);
    }

    mod->schema = (YSTRUCT_DESC){
        .name = "YScriptProps",
        .size = total_size,
        .alignment = max_align,
        .property_count = count,
        .properties = mod->props,
        .default_value = mod->default_bytes,
    };
    if (ystruct_check(&mod->schema)) {
        mod->has_schema = true;
    }
}

static void free_module_impl(YSCRIPT_MODULE_IMPL* mod) {
    if (!mod) return;
    const ALLOCATOR* alloc = yscript_runtime_allocator(mod->backend->runtime);
    allocator_free(alloc, mod->props, (u64)mod->prop_count * sizeof(YPROPERTY_DESC));
    allocator_free(alloc, mod->prop_maps, (u64)mod->prop_count * sizeof(YSCRIPT_PROP_MAP));
    allocator_free(alloc, mod->default_bytes, mod->default_size);
    yscript_vm_module_destroy(mod->bc);
    yscript_ir_destroy(mod->ir);
    allocator_free(alloc, mod, sizeof(YSCRIPT_MODULE_IMPL));
}

static E_YSCRIPT_STATUS ys_load_module(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    YSCRIPT_BACKEND_CTX* ctx = backend_ctx;
    if (!ctx || !desc || !out_module || !desc->bytes || desc->byte_size == 0) return YSCRIPT_ERR_INVALID_ARG;
    const ALLOCATOR* alloc = yscript_runtime_allocator(ctx->runtime);

    YSCRIPT_AST* ast = yscript_parse((const char*)desc->bytes, desc->byte_size, alloc);
    if (!ast) return YSCRIPT_ERR_NO_MEMORY;

    YSCRIPT_IR* ir = 0;
    char err[256] = {0};
    b8 lowered = yscript_ir_lower_ast(ast, alloc, &ir, err, sizeof(err));
    yscript_ast_destroy(ast);
    if (!lowered || !ir) {
        PRINT_ERROR("YScript '%s' compile failed: %s", desc->name ? desc->name : "<unnamed>", err[0] ? err : "unknown error");
        return YSCRIPT_ERR_LOAD_FAILED;
    }

    YSCRIPT_BC_MODULE* bc = yscript_vm_compile(ir, alloc);
    if (!bc) {
        yscript_ir_destroy(ir);
        return YSCRIPT_ERR_NO_MEMORY;
    }

    YSCRIPT_MODULE_IMPL* mod = allocator_allocate(alloc, sizeof(YSCRIPT_MODULE_IMPL), _Alignof(YSCRIPT_MODULE_IMPL), MEMORY_TAG_GAME);
    if (!mod) {
        yscript_vm_module_destroy(bc);
        yscript_ir_destroy(ir);
        return YSCRIPT_ERR_NO_MEMORY;
    }
    mod->backend = ctx;
    mod->ir = ir;
    mod->bc = bc;
    mod->memory_cap_bytes = desc->memory_cap_bytes ? desc->memory_cap_bytes : ctx->config.default_memory_cap_bytes;
    mod->tick_fuel_budget = desc->tick_fuel_budget ? desc->tick_fuel_budget : ctx->config.default_tick_fuel;
    build_schema(mod, alloc);

    *out_module = mod;
    return YSCRIPT_OK;
}

static void ys_unload_module(void* backend_ctx, void* module) {
    (void)backend_ctx;
    free_module_impl((YSCRIPT_MODULE_IMPL*)module);
}

static E_YSCRIPT_STATUS ys_create_instance(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    YSCRIPT_BACKEND_CTX* ctx = backend_ctx;
    YSCRIPT_MODULE_IMPL* mod = module;
    if (!ctx || !mod || !out_instance) return YSCRIPT_ERR_INVALID_ARG;
    const ALLOCATOR* alloc = yscript_runtime_allocator(ctx->runtime);

    YSCRIPT_VM_INSTANCE* vm = yscript_vm_instance_create(
        mod->bc,
        alloc,
        entity,
        mod->memory_cap_bytes,
        mod->tick_fuel_budget,
        ctx->config.max_call_depth);
    if (!vm) return YSCRIPT_ERR_NO_MEMORY;

    YSCRIPT_INSTANCE_IMPL* inst = allocator_allocate(alloc, sizeof(YSCRIPT_INSTANCE_IMPL), _Alignof(YSCRIPT_INSTANCE_IMPL), MEMORY_TAG_GAME);
    if (!inst) {
        yscript_vm_instance_destroy(vm);
        return YSCRIPT_ERR_NO_MEMORY;
    }
    inst->mod = mod;
    inst->vm = vm;
    *out_instance = inst;
    return YSCRIPT_OK;
}

static void ys_destroy_instance(void* backend_ctx, void* module, void* instance) {
    YSCRIPT_BACKEND_CTX* ctx = backend_ctx;
    (void)module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!inst) return;
    yscript_vm_instance_destroy(inst->vm);
    if (ctx) allocator_free(yscript_runtime_allocator(ctx->runtime), inst, sizeof(YSCRIPT_INSTANCE_IMPL));
}

static E_YSCRIPT_STATUS ys_call_lifecycle(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    (void)backend_ctx;
    YSCRIPT_MODULE_IMPL* mod = module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!mod || !inst || !args) return YSCRIPT_ERR_INVALID_ARG;

    if (inst->vm->dbg.paused) return YSCRIPT_STATUS_PAUSED;

    if (!inst->vm->initialized && mod->bc->init_func >= 0) {
        inst->vm->initialized = true;
        b8 saved_pause_req = inst->vm->dbg.pause_requested;
        inst->vm->dbg.pause_requested = false;
        E_YSCRIPT_STATUS ist = yscript_vm_exec(inst->vm, (u32)mod->bc->init_func, 0, 0, args, 0);
        inst->vm->dbg.pause_requested = saved_pause_req;
        if (ist != YSCRIPT_OK) return ist;
    } else {
        inst->vm->initialized = true;
    }

    if ((u32)hook >= 5U) return YSCRIPT_ERR_INVALID_ARG;
    i32 fn_idx = mod->bc->lifecycle_funcs[hook];
    if (fn_idx < 0) return YSCRIPT_OK;

    YSCRIPT_VAL hargs[3] = {0};
    u32 argc = 0;
    if (hook == YSCRIPT_LIFECYCLE_ON_UPDATE || hook == YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE) {
        hargs[0] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_F32, .as.f = (f64)args->delta_time};
        argc = 1U;
    } else if (hook == YSCRIPT_LIFECYCLE_ON_EVENT && args->event) {
        hargs[0] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_NAME, .as.name = args->event->name};
        hargs[1] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_ENTITY, .as.entity = args->event->sender};
        hargs[2] = (YSCRIPT_VAL){.type = YSCRIPT_TYPE_I64, .as.i = args->event->payload.i64_val[0]};
        argc = 3U;
    }

    return yscript_vm_exec(inst->vm, (u32)fn_idx, hargs, argc, args, 0);
}

static const YSTRUCT_DESC* ys_reflect_properties(void* backend_ctx, void* module) {
    (void)backend_ctx;
    YSCRIPT_MODULE_IMPL* mod = module;
    return (mod && mod->has_schema) ? &mod->schema : 0;
}

static E_YSCRIPT_STATUS ys_property_buffer_get(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)backend_ctx;
    YSCRIPT_MODULE_IMPL* mod = module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!mod || !inst || !out_buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;

    u8* dst = out_buf;
    memset(dst, 0, buf_size);
    for (u32 i = 0; i < mod->prop_count; ++i) {
        const YSCRIPT_PROP_MAP* pm = &mod->prop_maps[i];
        YSCRIPT_VAL v = inst->vm->globals[pm->global_idx];
        u8* p = dst + pm->offset;
        switch (pm->type) {
            case YSCRIPT_TYPE_BOOL:   { b8 x = v.as.b; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_I32:    { i32 x = (i32)v.as.i; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_I64:    { i64 x = v.as.i; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_F32:    { f32 x = (f32)v.as.f; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_F64:    { f64 x = v.as.f; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_VEC2:   memcpy(p, v.as.vec, sizeof(Vector2)); break;
            case YSCRIPT_TYPE_VEC3:   memcpy(p, v.as.vec, sizeof(Vector3)); break;
            case YSCRIPT_TYPE_VEC4:   memcpy(p, v.as.vec, sizeof(Vector4)); break;
            case YSCRIPT_TYPE_QUAT:   memcpy(p, v.as.vec, sizeof(Quaternion)); break;
            case YSCRIPT_TYPE_COLOR:  memcpy(p, v.as.vec, sizeof(Color)); break;
            case YSCRIPT_TYPE_STRING: {
                u32 len = 0;
                const char* s = yscript_vm_val_cstr(inst->vm, v, &len);
                if (len >= YSCRIPT_IR_STRING_PROP_MAX) len = YSCRIPT_IR_STRING_PROP_MAX - 1U;
                if (len > 0) memcpy(p, s, len);
                p[len] = '\0';
                break;
            }
            case YSCRIPT_TYPE_NAME:   { yname x = v.as.name; memcpy(p, &x, sizeof(x)); break; }
            case YSCRIPT_TYPE_ENTITY: { ENTITY_HANDLE x = v.as.entity; memcpy(p, &x, sizeof(x)); break; }
            default: break;
        }
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS ys_property_buffer_set(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    (void)backend_ctx;
    YSCRIPT_MODULE_IMPL* mod = module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!mod || !inst || !buf || !mod->has_schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (buf_size != mod->schema.size) return YSCRIPT_ERR_INVALID_ARG;

    const u8* src = buf;
    for (u32 i = 0; i < mod->prop_count; ++i) {
        const YSCRIPT_PROP_MAP* pm = &mod->prop_maps[i];
        const u8* p = src + pm->offset;
        YSCRIPT_VAL v = {.type = (u8)pm->type};
        switch (pm->type) {
            case YSCRIPT_TYPE_BOOL:   { b8 x = false; memcpy(&x, p, sizeof(x)); v.as.b = x; break; }
            case YSCRIPT_TYPE_I32:    { i32 x = 0; memcpy(&x, p, sizeof(x)); v.as.i = (i64)x; break; }
            case YSCRIPT_TYPE_I64:    { i64 x = 0; memcpy(&x, p, sizeof(x)); v.as.i = x; break; }
            case YSCRIPT_TYPE_F32:    { f32 x = 0.0f; memcpy(&x, p, sizeof(x)); v.as.f = (f64)x; break; }
            case YSCRIPT_TYPE_F64:    { f64 x = 0.0; memcpy(&x, p, sizeof(x)); v.as.f = x; break; }
            case YSCRIPT_TYPE_VEC2:   memcpy(v.as.vec, p, sizeof(Vector2)); break;
            case YSCRIPT_TYPE_VEC3:   memcpy(v.as.vec, p, sizeof(Vector3)); break;
            case YSCRIPT_TYPE_VEC4:   memcpy(v.as.vec, p, sizeof(Vector4)); break;
            case YSCRIPT_TYPE_QUAT:   memcpy(v.as.vec, p, sizeof(Quaternion)); break;
            case YSCRIPT_TYPE_COLOR:  memcpy(v.as.vec, p, sizeof(Color)); break;
            case YSCRIPT_TYPE_STRING: {
                char tmp[YSCRIPT_IR_STRING_PROP_MAX];
                memcpy(tmp, p, sizeof(tmp));
                tmp[sizeof(tmp) - 1U] = '\0';
                if (!yscript_vm_global_set_string(inst->vm, pm->global_idx, tmp, (u32)strlen(tmp))) {
                    return YSCRIPT_ERR_NO_MEMORY;
                }
                continue;
            }
            case YSCRIPT_TYPE_NAME:   { yname x = YNAME_NONE; memcpy(&x, p, sizeof(x)); v.as.name = x; break; }
            case YSCRIPT_TYPE_ENTITY: { ENTITY_HANDLE x = ENTITY_HANDLE_INVALID; memcpy(&x, p, sizeof(x)); v.as.entity = x; break; }
            default: continue;
        }
        inst->vm->globals[pm->global_idx] = v;
    }
    return YSCRIPT_OK;
}

typedef struct YS_SNAP_HDR {
    u32 magic;
    u32 version;
    u32 global_count;
    u32 initialized;
} YS_SNAP_HDR;

typedef struct YS_SNAP_ENTRY {
    u32 type;
    u32 reserved;
    union {
        u64 raw[2];
        f32 vec[4];
        char str[YSCRIPT_IR_STRING_PROP_MAX];
    } data;
} YS_SNAP_ENTRY;

static E_YSCRIPT_STATUS ys_snapshot_save(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)backend_ctx;
    (void)module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!inst || !out_size) return YSCRIPT_ERR_INVALID_ARG;
    u64 total = sizeof(YS_SNAP_HDR) + (u64)inst->vm->global_count * sizeof(YS_SNAP_ENTRY);
    *out_size = total;
    if (!out_buf || cap < total) return YSCRIPT_ERR_NO_MEMORY;

    YS_SNAP_HDR hdr = {
        .magic = YSCRIPT_SNAPSHOT_MAGIC,
        .version = YSCRIPT_SNAPSHOT_VERSION,
        .global_count = inst->vm->global_count,
        .initialized = inst->vm->initialized ? 1U : 0U,
    };
    memcpy(out_buf, &hdr, sizeof(hdr));
    u8* cursor = (u8*)out_buf + sizeof(hdr);
    for (u32 g = 0; g < inst->vm->global_count; ++g) {
        YS_SNAP_ENTRY e = {.type = inst->vm->globals[g].type};
        if (e.type == YSCRIPT_TYPE_STRING) {
            u32 len = 0;
            const char* s = yscript_vm_val_cstr(inst->vm, inst->vm->globals[g], &len);
            if (len >= sizeof(e.data.str)) len = (u32)sizeof(e.data.str) - 1U;
            if (len > 0) memcpy(e.data.str, s, len);
            e.data.str[len] = '\0';
        } else if (e.type == YSCRIPT_TYPE_VEC2 || e.type == YSCRIPT_TYPE_VEC3 ||
                   e.type == YSCRIPT_TYPE_VEC4 || e.type == YSCRIPT_TYPE_QUAT || e.type == YSCRIPT_TYPE_COLOR) {
            memcpy(e.data.vec, inst->vm->globals[g].as.vec, sizeof(e.data.vec));
        } else {
            memcpy(&e.data.raw, &inst->vm->globals[g].as, sizeof(inst->vm->globals[g].as) < sizeof(e.data.raw) ? sizeof(inst->vm->globals[g].as) : sizeof(e.data.raw));
        }
        memcpy(cursor, &e, sizeof(e));
        cursor += sizeof(e);
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS ys_snapshot_restore(void* backend_ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)backend_ctx;
    (void)module;
    YSCRIPT_INSTANCE_IMPL* inst = instance;
    if (!inst || !buf || size < sizeof(YS_SNAP_HDR)) return YSCRIPT_ERR_INVALID_ARG;
    YS_SNAP_HDR hdr = {0};
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != YSCRIPT_SNAPSHOT_MAGIC || hdr.version != YSCRIPT_SNAPSHOT_VERSION || hdr.global_count != inst->vm->global_count) {
        return YSCRIPT_ERR_INVALID_ARG;
    }
    u64 total = sizeof(YS_SNAP_HDR) + (u64)hdr.global_count * sizeof(YS_SNAP_ENTRY);
    if (size != total) return YSCRIPT_ERR_INVALID_ARG;

    inst->vm->initialized = (hdr.initialized != 0);
    const u8* cursor = (const u8*)buf + sizeof(hdr);
    for (u32 g = 0; g < hdr.global_count; ++g) {
        YS_SNAP_ENTRY e = {0};
        memcpy(&e, cursor, sizeof(e));
        cursor += sizeof(e);
        if (e.type == YSCRIPT_TYPE_STRING) {
            e.data.str[sizeof(e.data.str) - 1U] = '\0';
            if (!yscript_vm_global_set_string(inst->vm, g, e.data.str, (u32)strlen(e.data.str))) return YSCRIPT_ERR_NO_MEMORY;
        } else if (e.type == YSCRIPT_TYPE_VEC2 || e.type == YSCRIPT_TYPE_VEC3 ||
                   e.type == YSCRIPT_TYPE_VEC4 || e.type == YSCRIPT_TYPE_QUAT || e.type == YSCRIPT_TYPE_COLOR) {
            inst->vm->globals[g].type = (u8)e.type;
            memcpy(inst->vm->globals[g].as.vec, e.data.vec, sizeof(e.data.vec));
        } else {
            inst->vm->globals[g].type = (u8)e.type;
            memcpy(&inst->vm->globals[g].as, &e.data.raw, sizeof(inst->vm->globals[g].as) < sizeof(e.data.raw) ? sizeof(inst->vm->globals[g].as) : sizeof(e.data.raw));
        }
    }
    return YSCRIPT_OK;
}

static void ys_shutdown(void* backend_ctx) {
    YSCRIPT_BACKEND_CTX* ctx = backend_ctx;
    if (ctx) allocator_free(yscript_runtime_allocator(ctx->runtime), ctx, sizeof(YSCRIPT_BACKEND_CTX));
}

E_YSCRIPT_STATUS script_yscript_vm_create_backend(YSCRIPT_RUNTIME* runtime, const SCRIPT_YSCRIPT_CONFIG* config, SCRIPT_BACKEND* out_vtable) {
    if (!runtime || !out_vtable) return YSCRIPT_ERR_INVALID_ARG;
    const ALLOCATOR* alloc = yscript_runtime_allocator(runtime);
    YSCRIPT_BACKEND_CTX* ctx = allocator_allocate(alloc, sizeof(YSCRIPT_BACKEND_CTX), _Alignof(YSCRIPT_BACKEND_CTX), MEMORY_TAG_GAME);
    if (!ctx) return YSCRIPT_ERR_NO_MEMORY;
    ctx->runtime = runtime;
    ctx->config = (SCRIPT_YSCRIPT_CONFIG){
        .default_memory_cap_bytes = (config && config->default_memory_cap_bytes) ? config->default_memory_cap_bytes : YSCRIPT_YSCRIPT_DEFAULT_MEMORY_CAP,
        .default_tick_fuel = (config && config->default_tick_fuel) ? config->default_tick_fuel : YSCRIPT_YSCRIPT_DEFAULT_TICK_FUEL,
        .max_call_depth = (config && config->max_call_depth) ? config->max_call_depth : YSCRIPT_YSCRIPT_MAX_CALL_DEPTH,
    };
    *out_vtable = (SCRIPT_BACKEND){
        .api_version = YSCRIPT_API_VERSION,
        .name = YSCRIPT_BACKEND_YSCRIPT_NAME,
        .user_data = ctx,
        .load_module = ys_load_module,
        .unload_module = ys_unload_module,
        .reload_module = 0,  // Uses runtime snapshot + ystruct_convert migration + failure rollback.
        .create_instance = ys_create_instance,
        .destroy_instance = ys_destroy_instance,
        .call_lifecycle = ys_call_lifecycle,
        .reflect_properties = ys_reflect_properties,
        .property_buffer_get = ys_property_buffer_get,
        .property_buffer_set = ys_property_buffer_set,
        .snapshot_save = ys_snapshot_save,
        .snapshot_restore = ys_snapshot_restore,
        .shutdown = ys_shutdown,
    };
    return YSCRIPT_OK;
}

u64 script_yscript_vm_instance_last_fuel_used(const void* instance_impl) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? inst->vm->last_fuel_used : 0;
}

u32 script_yscript_vm_instance_exec_trace(const void* instance_impl, u32* out_lines, u32 max_lines, u64* out_seq) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    if (!inst || !inst->vm) {
        if (out_seq) *out_seq = 0;
        return 0;
    }
    if (out_seq) *out_seq = inst->vm->exec_call_seq;
    const u32 count = inst->vm->exec_trace_count;
    const u32 copy_count = (out_lines && max_lines < count) ? max_lines : count;
    if (out_lines && copy_count > 0) {
        memcpy(out_lines, inst->vm->exec_trace_lines, (size_t)copy_count * sizeof(u32));
    }
    return out_lines ? copy_count : count;
}

const YSCRIPT_IR* script_yscript_vm_module_ir(const void* module_impl) {
    const YSCRIPT_MODULE_IMPL* mod = module_impl;
    return mod ? mod->ir : 0;
}

b8 script_yscript_vm_debug_set_enabled(void* instance_impl, b8 enabled) {
    YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_set_enabled(inst->vm, enabled) : false;
}

b8 script_yscript_vm_debug_set_breakpoints(void* instance_impl, const u32* lines, u32 count) {
    YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_set_breakpoints(inst->vm, lines, count) : false;
}

b8 script_yscript_vm_debug_request_pause(void* instance_impl) {
    YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_request_pause(inst->vm) : false;
}

E_YSCRIPT_STATUS script_yscript_vm_debug_resume(void* instance_impl, E_YSCRIPT_DEBUG_STEP mode) {
    YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_resume(inst->vm, mode) : YSCRIPT_ERR_INVALID_ARG;
}

b8 script_yscript_vm_debug_abort(void* instance_impl) {
    YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_abort(inst->vm) : false;
}

b8 script_yscript_vm_debug_state_get(const void* instance_impl, YSCRIPT_DEBUG_STATE* out_state) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_state_get(inst->vm, out_state) : false;
}

u32 script_yscript_vm_debug_callstack_get(const void* instance_impl, YSCRIPT_DEBUG_FRAME* out_frames, u32 max_frames) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_callstack_get(inst->vm, out_frames, max_frames) : 0;
}

u32 script_yscript_vm_debug_locals_get(const void* instance_impl, u32 frame_depth, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_locals_get(inst->vm, frame_depth, out_vars, max_vars) : 0;
}

u32 script_yscript_vm_debug_globals_get(const void* instance_impl, YSCRIPT_DEBUG_VAR* out_vars, u32 max_vars) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_globals_get(inst->vm, out_vars, max_vars) : 0;
}

b8 script_yscript_vm_debug_eval_watch(const void* instance_impl, u32 frame_depth, const char* expr, char* out_value, u32 out_cap, char* out_type, u32 out_type_cap) {
    const YSCRIPT_INSTANCE_IMPL* inst = instance_impl;
    return (inst && inst->vm) ? yscript_vm_debug_eval_watch(inst->vm, frame_depth, expr, out_value, out_cap, out_type, out_type_cap) : false;
}
