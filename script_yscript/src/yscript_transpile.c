#include "scripting/yscript_transpile.h"
#include "yscript_ast.h"

#include "core/yreflect.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Growable string builder ----

typedef struct STRBUF {
    ALLOCATOR alloc;
    char* data;
    u64 len;
    u64 cap;
    b8 oom;
} STRBUF;

static void sb_init(STRBUF* sb, const ALLOCATOR* alloc) {
    memset(sb, 0, sizeof(*sb));
    sb->alloc = alloc ? *alloc : allocator_heap(MEMORY_TAG_STRING);
}

static void sb_free(STRBUF* sb) {
    if (sb->data) allocator_free(&sb->alloc, sb->data, sb->cap);
    sb->data = 0;
    sb->len = 0;
    sb->cap = 0;
}

static b8 sb_reserve(STRBUF* sb, u64 extra) {
    if (sb->oom) return false;
    u64 need = sb->len + extra + 1U;
    if (need <= sb->cap) return true;
    u64 ncap = sb->cap ? (sb->cap * 2U) : 1024U;
    while (ncap < need) ncap *= 2U;
    char* next = allocator_reallocate(&sb->alloc, sb->data, sb->cap, ncap, 1, MEMORY_TAG_STRING);
    if (!next) {
        sb->oom = true;
        return false;
    }
    sb->data = next;
    sb->cap = ncap;
    return true;
}

static void sb_puts(STRBUF* sb, const char* s) {
    if (!s) return;
    u64 n = (u64)strlen(s);
    if (!sb_reserve(sb, n)) return;
    memcpy(sb->data + sb->len, s, (size_t)n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_putf(STRBUF* sb, const char* fmt, ...) {
    if (sb->oom) return;
    char stack[512];
    va_list args, args2;
    va_start(args, fmt);
    va_copy(args2, args);
    int n = vsnprintf(stack, sizeof(stack), fmt, args);
    va_end(args);
    if (n < 0) {
        va_end(args2);
        return;
    }
    if ((u64)n < sizeof(stack)) {
        va_end(args2);
        if (!sb_reserve(sb, (u64)n)) return;
        memcpy(sb->data + sb->len, stack, (size_t)n);
        sb->len += (u64)n;
        sb->data[sb->len] = '\0';
        return;
    }
    if (!sb_reserve(sb, (u64)n)) {
        va_end(args2);
        return;
    }
    vsnprintf(sb->data + sb->len, (size_t)n + 1U, fmt, args2);
    va_end(args2);
    sb->len += (u64)n;
}

static void sb_put_c_escaped(STRBUF* sb, const char* s, u32 len) {
    sb_puts(sb, "\"");
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '\\': sb_puts(sb, "\\\\"); break;
            case '"':  sb_puts(sb, "\\\""); break;
            case '\n': sb_puts(sb, "\\n"); break;
            case '\r': sb_puts(sb, "\\r"); break;
            case '\t': sb_puts(sb, "\\t"); break;
            default:
                if (c >= 0x20 && c < 0x7F) {
                    if (sb_reserve(sb, 1)) {
                        sb->data[sb->len++] = (char)c;
                        sb->data[sb->len] = '\0';
                    }
                } else {
                    // Octal escapes avoid C99 hex-escape greediness ("\x0a1" bug).
                    sb_putf(sb, "\\%03o", (unsigned int)c);
                }
                break;
        }
    }
    sb_puts(sb, "\"");
}

static void sb_put_zig_escaped(STRBUF* sb, const char* s, u32 len) {
    sb_puts(sb, "\"");
    for (u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '\\': sb_puts(sb, "\\\\"); break;
            case '"':  sb_puts(sb, "\\\""); break;
            case '\n': sb_puts(sb, "\\n"); break;
            case '\r': sb_puts(sb, "\\r"); break;
            case '\t': sb_puts(sb, "\\t"); break;
            default:
                if (c >= 0x20 && c < 0x7F) {
                    if (sb_reserve(sb, 1)) {
                        sb->data[sb->len++] = (char)c;
                        sb->data[sb->len] = '\0';
                    }
                } else {
                    sb_putf(sb, "\\x%02x", (unsigned int)c);
                }
                break;
        }
    }
    sb_puts(sb, "\"");
}

static void sb_put_c_float(STRBUF* sb, f64 v) {
    if (isnan(v)) {
        sb_puts(sb, "(0.0/0.0)");
        return;
    }
    if (isinf(v)) {
        sb_puts(sb, v < 0 ? "(-1.0/0.0)" : "(1.0/0.0)");
        return;
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%.17g", v);
    if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E')) {
        size_t l = strlen(buf);
        if (l + 2 < sizeof(buf)) {
            buf[l] = '.';
            buf[l + 1] = '0';
            buf[l + 2] = '\0';
        }
    }
    sb_puts(sb, buf);
}

static void sb_put_c_f32(STRBUF* sb, f32 v) {
    if (isnan(v)) {
        sb_puts(sb, "(0.0f/0.0f)");
        return;
    }
    if (isinf(v)) {
        sb_puts(sb, v < 0 ? "(-1.0f/0.0f)" : "(1.0f/0.0f)");
        return;
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%.9g", (double)v);
    if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E')) {
        size_t l = strlen(buf);
        if (l + 2 < sizeof(buf)) {
            buf[l] = '.';
            buf[l + 1] = '0';
            buf[l + 2] = '\0';
        }
    }
    sb_putf(sb, "%sf", buf);
}

static void sb_put_zig_float(STRBUF* sb, f64 v) {
    if (isnan(v)) {
        sb_puts(sb, "@as(f64, 0.0) / 0.0");
        return;
    }
    if (isinf(v)) {
        sb_puts(sb, v < 0 ? "@as(f64, -1.0) / 0.0" : "@as(f64, 1.0) / 0.0");
        return;
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%.17g", v);
    if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E')) {
        size_t l = strlen(buf);
        if (l + 2 < sizeof(buf)) {
            buf[l] = '.';
            buf[l + 1] = '0';
            buf[l + 2] = '\0';
        }
    }
    sb_puts(sb, buf);
}

static void sb_put_c_i64(STRBUF* sb, i64 v) {
    if (v == INT64_MIN) sb_puts(sb, "(-9223372036854775807LL - 1LL)");
    else sb_putf(sb, "%lldLL", (long long)v);
}

static void sb_put_c_i32(STRBUF* sb, i32 v) {
    if (v == INT32_MIN) sb_puts(sb, "(-2147483647 - 1)");
    else sb_putf(sb, "%d", (int)v);
}

static void sb_put_zig_i64(STRBUF* sb, i64 v) {
    sb_putf(sb, "%lld", (long long)v);
}

static void set_err(char* err_buf, u32 err_cap, const char* fmt, ...) {
    if (!err_buf || !err_cap) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(err_buf, err_cap, fmt, args);
    va_end(args);
}

// ---- Shared schema layout builder (matches script_yscript_backend.c) ----

typedef struct EMIT_PROP {
    u32 global_idx;
    E_YPROPERTY_TYPE prop_type;
    u32 offset;
    u32 size;
    E_YSCRIPT_IR_TYPE ir_type;
} EMIT_PROP;

static b8 ir_type_to_yprop_layout(E_YSCRIPT_IR_TYPE t, E_YPROPERTY_TYPE* out_pt, u32* out_size, u32* out_align) {
    switch (t) {
        case YSCRIPT_TYPE_BOOL:   *out_pt = YPROPERTY_TYPE_BOOL;          *out_size = 1U;                         *out_align = 1U; return true;
        case YSCRIPT_TYPE_I32:    *out_pt = YPROPERTY_TYPE_I32;           *out_size = 4U;                         *out_align = 4U; return true;
        case YSCRIPT_TYPE_I64:    *out_pt = YPROPERTY_TYPE_I64;           *out_size = 8U;                         *out_align = 8U; return true;
        case YSCRIPT_TYPE_F32:    *out_pt = YPROPERTY_TYPE_F32;           *out_size = 4U;                         *out_align = 4U; return true;
        case YSCRIPT_TYPE_F64:    *out_pt = YPROPERTY_TYPE_F64;           *out_size = 8U;                         *out_align = 8U; return true;
        case YSCRIPT_TYPE_VEC2:   *out_pt = YPROPERTY_TYPE_VEC2;          *out_size = 8U;                         *out_align = 4U; return true;
        case YSCRIPT_TYPE_VEC3:   *out_pt = YPROPERTY_TYPE_VEC3;          *out_size = 12U;                        *out_align = 4U; return true;
        case YSCRIPT_TYPE_VEC4:   *out_pt = YPROPERTY_TYPE_VEC4;          *out_size = 16U;                        *out_align = 4U; return true;
        case YSCRIPT_TYPE_QUAT:   *out_pt = YPROPERTY_TYPE_QUAT;          *out_size = 16U;                        *out_align = 4U; return true;
        case YSCRIPT_TYPE_COLOR:  *out_pt = YPROPERTY_TYPE_COLOR;         *out_size = 16U;                        *out_align = 4U; return true;
        case YSCRIPT_TYPE_STRING: *out_pt = YPROPERTY_TYPE_STRING;        *out_size = YSCRIPT_IR_STRING_PROP_MAX; *out_align = 1U; return true;
        case YSCRIPT_TYPE_NAME:   *out_pt = YPROPERTY_TYPE_YNAME;         *out_size = 8U;                         *out_align = 8U; return true;
        case YSCRIPT_TYPE_ENTITY: *out_pt = YPROPERTY_TYPE_ENTITY_HANDLE; *out_size = 8U;                         *out_align = 4U; return true;
        default: return false;
    }
}

static u32 align_up_u32(u32 v, u32 a) {
    if (a <= 1U) return v;
    return (v + a - 1U) & ~(a - 1U);
}

static void write_global_default_bytes(const YSCRIPT_IR_GLOBAL* gl, u8* dst) {
    switch (gl->type) {
        case YSCRIPT_TYPE_BOOL: { b8 v = gl->default_val.b ? 1 : 0; memcpy(dst, &v, 1); break; }
        case YSCRIPT_TYPE_I32: { i32 v = (i32)gl->default_val.i; memcpy(dst, &v, 4); break; }
        case YSCRIPT_TYPE_I64: { i64 v = gl->default_val.i; memcpy(dst, &v, 8); break; }
        case YSCRIPT_TYPE_F32: { f32 v = (f32)gl->default_val.f; memcpy(dst, &v, 4); break; }
        case YSCRIPT_TYPE_F64: { f64 v = gl->default_val.f; memcpy(dst, &v, 8); break; }
        case YSCRIPT_TYPE_VEC2: memcpy(dst, gl->default_val.vec, 8); break;
        case YSCRIPT_TYPE_VEC3: memcpy(dst, gl->default_val.vec, 12); break;
        case YSCRIPT_TYPE_VEC4: memcpy(dst, gl->default_val.vec, 16); break;
        case YSCRIPT_TYPE_QUAT: {
            f32 q[4] = {gl->default_val.vec[0], gl->default_val.vec[1], gl->default_val.vec[2], gl->has_default ? gl->default_val.vec[3] : 1.0f};
            memcpy(dst, q, 16);
            break;
        }
        case YSCRIPT_TYPE_COLOR: memcpy(dst, gl->default_val.vec, 16); break;
        case YSCRIPT_TYPE_STRING: {
            u32 len = (u32)strlen(gl->default_val.str);
            if (len >= YSCRIPT_IR_STRING_PROP_MAX) len = YSCRIPT_IR_STRING_PROP_MAX - 1U;
            if (len > 0) memcpy(dst, gl->default_val.str, len);
            dst[len] = '\0';
            break;
        }
        case YSCRIPT_TYPE_NAME: { u64 v = gl->default_val.u; memcpy(dst, &v, 8); break; }
        default: break;
    }
}

typedef struct EMIT_SCHEMA {
    EMIT_PROP* props;
    u32 prop_count;
    u32 total_size;
    u32 max_align;
    u8* default_bytes;
} EMIT_SCHEMA;

static void build_emit_schema(const YSCRIPT_IR* ir, const ALLOCATOR* alloc, EMIT_SCHEMA* out) {
    memset(out, 0, sizeof(*out));
    u32 count = 0;
    for (u32 g = 0; g < ir->global_count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
        if (gl->is_const || gl->hidden) continue;
        E_YPROPERTY_TYPE pt;
        u32 sz, al;
        if (ir_type_to_yprop_layout(gl->type, &pt, &sz, &al)) ++count;
    }
    if (count == 0) return;
    out->props = allocator_allocate(alloc, (u64)count * sizeof(EMIT_PROP), _Alignof(EMIT_PROP), MEMORY_TAG_GAME);
    if (!out->props) return;
    u32 offset = 0;
    u32 max_align = 1U;
    u32 idx = 0;
    for (u32 g = 0; g < ir->global_count; ++g) {
        const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
        if (gl->is_const || gl->hidden) continue;
        E_YPROPERTY_TYPE pt = YPROPERTY_TYPE_NONE;
        u32 sz = 0, al = 1U;
        if (!ir_type_to_yprop_layout(gl->type, &pt, &sz, &al)) continue;
        offset = align_up_u32(offset, al);
        if (al > max_align) max_align = al;
        out->props[idx++] = (EMIT_PROP){
            .global_idx = g,
            .prop_type = pt,
            .offset = offset,
            .size = sz,
            .ir_type = gl->type,
        };
        offset += sz;
    }
    u32 total = align_up_u32(offset, max_align);
    out->prop_count = count;
    out->total_size = total;
    out->max_align = max_align;
    out->default_bytes = allocator_allocate(alloc, total, 1, MEMORY_TAG_GAME);
    if (out->default_bytes) {
        memset(out->default_bytes, 0, total);
        for (u32 i = 0; i < count; ++i) {
            write_global_default_bytes(&ir->globals[out->props[i].global_idx], out->default_bytes + out->props[i].offset);
        }
    }
}

static void free_emit_schema(EMIT_SCHEMA* s, const ALLOCATOR* alloc) {
    if (s->props) allocator_free(alloc, s->props, (u64)s->prop_count * sizeof(EMIT_PROP));
    if (s->default_bytes) allocator_free(alloc, s->default_bytes, s->total_size);
    memset(s, 0, sizeof(*s));
}

static void normalize_prefix(const YSCRIPT_TRANSPILE_OPTIONS* opts, char out[64]) {
    if (opts && opts->symbol_prefix && opts->symbol_prefix[0]) {
        yscript_transpile_make_symbol(opts->symbol_prefix, out);
    } else if (opts && opts->source_path && opts->source_path[0]) {
        yscript_transpile_make_symbol(opts->source_path, out);
    } else {
        snprintf(out, 64, "ys_script");
    }
}

b8 yscript_transpiler_is_available(void) {
    return true;
}

void yscript_transpile_make_symbol(const char* name_or_path, char out_symbol[64]) {
    if (!out_symbol) return;
    const char* s = (name_or_path && name_or_path[0]) ? name_or_path : "script";
    // Strip scheme prefix like "res://".
    const char* scheme = strstr(s, "://");
    if (scheme) s = scheme + 3;
    // Strip directory prefix only if long, wait — include short stem to preserve uniqueness.
    u32 len = 0;
    const char* dot = strrchr(s, '.');
    u64 src_len = (dot && dot > s && strcmp(dot, ".yscript") == 0) ? (u64)(dot - s) : (u64)strlen(s);
    if (!isalpha((unsigned char)s[0]) && s[0] != '_') {
        out_symbol[len++] = 'y';
        out_symbol[len++] = 's';
        out_symbol[len++] = '_';
    }
    for (u64 i = 0; i < src_len && len + 1U < 64U; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (isalnum(c) || c == '_') out_symbol[len++] = (char)tolower(c);
        else if (len > 0 && out_symbol[len - 1U] != '_') out_symbol[len++] = '_';
    }
    while (len > 0 && out_symbol[len - 1U] == '_') --len;
    if (len == 0) {
        snprintf(out_symbol, 64, "ys_script");
        return;
    }
    out_symbol[len] = '\0';
}

// Compute jump target flags for a function's blocks so unused labels are never emitted.
static void compute_block_targets(const YSCRIPT_IR* ir, const YSCRIPT_IR_FUNC* fn, u8* targets) {
    memset(targets, 0, fn->block_count);
    for (u32 b = 0; b < fn->block_count; ++b) {
        const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
        if (blk->term == YSCRIPT_TERM_JUMP) {
            if (blk->succ_true >= fn->block_start && blk->succ_true < fn->block_start + fn->block_count) {
                targets[blk->succ_true - fn->block_start] = 1;
            }
        } else if (blk->term == YSCRIPT_TERM_BRANCH) {
            if (blk->succ_true >= fn->block_start && blk->succ_true < fn->block_start + fn->block_count) {
                targets[blk->succ_true - fn->block_start] = 1;
            }
            if (blk->succ_false >= fn->block_start && blk->succ_false < fn->block_start + fn->block_count) {
                targets[blk->succ_false - fn->block_start] = 1;
            }
        }
    }
}

// ---- C99 Emitter ----

static void emit_c_line_directive(STRBUF* sb, b8 enabled, u32* last_line, u32 line, const char* source_path) {
    if (!enabled || line == 0 || line == *last_line) return;
    *last_line = line;
    sb_putf(sb, "#line %u ", line);
    const char* p = (source_path && source_path[0]) ? source_path : "<yscript>";
    sb_put_c_escaped(sb, p, (u32)strlen(p));
    sb_puts(sb, "\n");
}

char* yscript_ir_emit_c99(
    const YSCRIPT_IR* ir,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc_opt,
    u64* out_length,
    char* err_buf,
    u32 err_cap) {
    if (out_length) *out_length = 0;
    if (!ir) {
        set_err(err_buf, err_cap, "NULL YSCRIPT_IR.");
        return 0;
    }
    char v_err[256] = {0};
    if (!yscript_ir_validate(ir, v_err, sizeof(v_err))) {
        set_err(err_buf, err_cap, "Invalid YSCRIPT_IR: %s", v_err);
        return 0;
    }

    ALLOCATOR alloc = alloc_opt ? *alloc_opt : ir->allocator;
    char prefix[64];
    normalize_prefix(opts, prefix);
    const char* src_path = (opts && opts->source_path && opts->source_path[0]) ? opts->source_path : "";
    const b8 emit_lines = opts ? opts->emit_line_directives : true;
    ASSET_ID id = opts ? opts->asset_id : ASSET_ID_NONE;

    EMIT_SCHEMA schema;
    build_emit_schema(ir, &alloc, &schema);

    STRBUF sb;
    sb_init(&sb, &alloc);

    sb_puts(&sb, "/* Auto-generated by YwmaaEngine YScript AOT transpiler (C99). Do not edit. */\n");
    sb_puts(&sb, "#include \"scripting/yscript_aot.h\"\n");
    sb_puts(&sb, "#include <string.h>\n\n");

    // Constant string table.
    if (ir->string_count > 0) {
        sb_putf(&sb, "static const char* const %s_strings[%u] = {\n", prefix, ir->string_count);
        for (u32 i = 0; i < ir->string_count; ++i) {
            u32 slen = 0;
            const char* s = yscript_ir_string_get(ir, i, &slen);
            sb_puts(&sb, "    ");
            sb_put_c_escaped(&sb, s ? s : "", slen);
            sb_puts(&sb, ",\n");
        }
        sb_puts(&sb, "};\n");
        sb_putf(&sb, "static const u32 %s_string_lens[%u] = {\n", prefix, ir->string_count);
        for (u32 i = 0; i < ir->string_count; ++i) {
            u32 slen = 0;
            (void)yscript_ir_string_get(ir, i, &slen);
            sb_putf(&sb, "    %uU,\n", slen);
        }
        sb_puts(&sb, "};\n\n");
    }

    // Global metadata table.
    if (ir->global_count > 0) {
        sb_putf(&sb, "static const YSCRIPT_AOT_GLOBAL_DESC %s_globals[%u] = {\n", prefix, ir->global_count);
        for (u32 g = 0; g < ir->global_count; ++g) {
            const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
            sb_puts(&sb, "    { ");
            sb_put_c_escaped(&sb, gl->name, (u32)strlen(gl->name));
            sb_putf(&sb, ", %uU, %uU, %uU, %uU, %uU, %uU, {0}, ",
                    (u32)gl->type,
                    gl->is_const ? 1U : 0U,
                    gl->hidden ? 1U : 0U,
                    gl->is_readonly ? 1U : 0U,
                    gl->has_default ? 1U : 0U,
                    gl->default_val.b ? 1U : 0U);
            sb_put_c_i64(&sb, gl->default_val.i);
            sb_puts(&sb, ", ");
            sb_put_c_float(&sb, gl->default_val.f);
            sb_putf(&sb, ", %lluULL, { ", (unsigned long long)gl->default_val.u);
            for (u32 k = 0; k < 4U; ++k) {
                if (k) sb_puts(&sb, ", ");
                sb_put_c_f32(&sb, gl->default_val.vec[k]);
            }
            sb_puts(&sb, " }, ");
            if (gl->type == YSCRIPT_TYPE_STRING && gl->default_val.str[0]) {
                sb_put_c_escaped(&sb, gl->default_val.str, (u32)strlen(gl->default_val.str));
            } else {
                sb_puts(&sb, "0");
            }
            sb_puts(&sb, " },\n");
        }
        sb_puts(&sb, "};\n\n");
    }

    // Reflected YSTRUCT_DESC schema.
    if (schema.prop_count > 0 && schema.default_bytes) {
        sb_putf(&sb, "static const YPROPERTY_DESC %s_props[%u] = {\n", prefix, schema.prop_count);
        for (u32 i = 0; i < schema.prop_count; ++i) {
            const EMIT_PROP* ep = &schema.props[i];
            const YSCRIPT_IR_GLOBAL* gl = &ir->globals[ep->global_idx];
            sb_puts(&sb, "    { .name = ");
            sb_put_c_escaped(&sb, gl->name, (u32)strlen(gl->name));
            sb_puts(&sb, ", .old_name = ");
            if (gl->old_name[0]) sb_put_c_escaped(&sb, gl->old_name, (u32)strlen(gl->old_name));
            else sb_puts(&sb, "0");
            sb_puts(&sb, ", .label = ");
            if (gl->label[0]) sb_put_c_escaped(&sb, gl->label, (u32)strlen(gl->label));
            else sb_puts(&sb, "0");
            sb_puts(&sb, ", .tooltip = ");
            if (gl->tooltip[0]) sb_put_c_escaped(&sb, gl->tooltip, (u32)strlen(gl->tooltip));
            else sb_puts(&sb, "0");
            sb_putf(&sb, ", .type = (E_YPROPERTY_TYPE)%uU, .flags = %uU, .offset = %uU, .size = %uU, .min = ",
                    (u32)ep->prop_type, gl->prop_flags, ep->offset, ep->size);
            sb_put_c_float(&sb, gl->min);
            sb_puts(&sb, ", .max = ");
            sb_put_c_float(&sb, gl->max);
            sb_puts(&sb, ", .step = ");
            sb_put_c_float(&sb, gl->step);
            sb_puts(&sb, " },\n");
        }
        sb_puts(&sb, "};\n");

        sb_putf(&sb, "static const YSCRIPT_AOT_PROP_MAP %s_prop_maps[%u] = {\n", prefix, schema.prop_count);
        for (u32 i = 0; i < schema.prop_count; ++i) {
            const EMIT_PROP* ep = &schema.props[i];
            sb_putf(&sb, "    { %uU, %uU, %uU, %uU },\n", ep->global_idx, ep->offset, ep->size, (u32)ep->ir_type);
        }
        sb_puts(&sb, "};\n");

        sb_putf(&sb, "static const u8 %s_prop_defaults[%u] = {\n    ", prefix, schema.total_size);
        for (u32 i = 0; i < schema.total_size; ++i) {
            if (i > 0) sb_puts(&sb, (i % 16U == 0) ? ",\n    " : ", ");
            sb_putf(&sb, "0x%02x", (unsigned int)schema.default_bytes[i]);
        }
        sb_puts(&sb, "\n};\n");

        sb_putf(&sb, "static const YSTRUCT_DESC %s_schema = {\n", prefix);
        sb_puts(&sb, "    .name = \"YScriptProps\",\n");
        sb_putf(&sb, "    .size = %uU,\n", schema.total_size);
        sb_putf(&sb, "    .alignment = %uU,\n", schema.max_align);
        sb_putf(&sb, "    .property_count = %uU,\n", schema.prop_count);
        sb_putf(&sb, "    .properties = %s_props,\n", prefix);
        sb_putf(&sb, "    .default_value = %s_prop_defaults,\n", prefix);
        sb_puts(&sb, "};\n\n");
    }

    // Forward declarations for all functions.
    for (u32 f = 0; f < ir->func_count; ++f) {
        sb_putf(&sb,
                "static E_YSCRIPT_STATUS %s_fn_%u(const YSCRIPT_AOT_HOST_API* host, YSAOT_CTX* ctx, "
                "const YSCRIPT_CALL_ARGS* call_args, const YSAOT_VAL* args, u32 arg_count, YSAOT_VAL* out_ret);\n",
                prefix, f);
    }
    sb_puts(&sb, "\n");

    // Function definitions.
    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        u8* is_target = fn->block_count ? allocator_allocate(&alloc, fn->block_count, 1, MEMORY_TAG_GAME) : 0;
        if (is_target) compute_block_targets(ir, fn, is_target);

        u32 last_line = 0;
        sb_putf(&sb, "/* func %s */\n", fn->name);
        sb_putf(&sb,
                "static E_YSCRIPT_STATUS %s_fn_%u(const YSCRIPT_AOT_HOST_API* host, YSAOT_CTX* ctx, "
                "const YSCRIPT_CALL_ARGS* call_args, const YSAOT_VAL* args, u32 arg_count, YSAOT_VAL* out_ret) {\n",
                prefix, f);
        sb_putf(&sb, "    YSAOT_VAL r[%u];\n", fn->reg_count ? fn->reg_count : 1U);
        sb_puts(&sb, "    E_YSCRIPT_STATUS _st = YSCRIPT_OK;\n");
        sb_puts(&sb, "    (void)host; (void)ctx; (void)call_args; (void)args; (void)arg_count; (void)out_ret; (void)_st;\n");
        sb_puts(&sb, "    memset(r, 0, sizeof(r));\n");
        sb_puts(&sb, "    if (ctx->call_depth >= ctx->max_call_depth) return YSCRIPT_ERR_RUNTIME_TRAP;\n");
        sb_puts(&sb, "    ctx->call_depth++;\n");

        // Copy incoming parameters into their assigned registers.
        for (u32 p = 0; p < fn->param_count; ++p) {
            const YSCRIPT_IR_PARAM* pr = &ir->params[fn->param_start + p];
            if (pr->reg < fn->reg_count) {
                sb_putf(&sb, "    if (%uU < arg_count && args) r[%u] = args[%u];\n", p, pr->reg, p);
            }
        }

        for (u32 b = 0; b < fn->block_count; ++b) {
            u32 bidx = fn->block_start + b;
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[bidx];
            if (is_target && is_target[b]) {
                sb_putf(&sb, "bb_%u:\n", b);
            }
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_NOP) continue;
                emit_c_line_directive(&sb, emit_lines, &last_line, ins->line, src_path);
                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CONST_BOOL:
                        sb_putf(&sb, "    r[%u] = ysaot_bool(%u);\n", ins->dst, ins->imm.i ? 1U : 0U);
                        break;
                    case YSCRIPT_OP_CONST_I32:
                        sb_puts(&sb, "    r[");
                        sb_putf(&sb, "%u] = ysaot_i32(", ins->dst);
                        sb_put_c_i32(&sb, (i32)ins->imm.i);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_I64:
                        sb_putf(&sb, "    r[%u] = ysaot_i64(", ins->dst);
                        sb_put_c_i64(&sb, ins->imm.i);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_F32:
                        sb_putf(&sb, "    r[%u] = ysaot_f32(", ins->dst);
                        sb_put_c_float(&sb, ins->imm.f);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_F64:
                        sb_putf(&sb, "    r[%u] = ysaot_f64(", ins->dst);
                        sb_put_c_float(&sb, ins->imm.f);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_STRING:
                        sb_putf(&sb, "    r[%u] = ysaot_str_const(%uU);\n", ins->dst, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_MOV:
                        sb_putf(&sb, "    r[%u] = r[%u];\n", ins->dst, ins->src_a);
                        break;
                    case YSCRIPT_OP_CAST:
                        sb_putf(&sb, "    _st = host->cast(ctx, %uU, r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                (u32)ins->type, ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_GLOBAL_GET:
                        sb_putf(&sb, "    r[%u] = ctx->globals[%uU];\n", ins->dst, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_GLOBAL_SET: {
                        E_YSCRIPT_IR_TYPE gt = ir->globals[ins->imm_u32].type;
                        if (gt == YSCRIPT_TYPE_STRING || gt == YSCRIPT_TYPE_ARRAY) {
                            sb_putf(&sb, "    _st = host->global_set(ctx, %uU, r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                    ins->imm_u32, ins->src_a);
                        } else {
                            sb_putf(&sb, "    ctx->globals[%uU] = r[%u];\n", ins->imm_u32, ins->src_a);
                        }
                        break;
                    }
                    case YSCRIPT_OP_SELF_ENTITY:
                        sb_puts(&sb, "    r[");
                        sb_putf(&sb, "%u] = ysaot_entity((call_args && call_args->entity.generation != 0) ? call_args->entity : ctx->entity);\n", ins->dst);
                        break;
                    case YSCRIPT_OP_ADD:
                    case YSCRIPT_OP_SUB:
                    case YSCRIPT_OP_MUL:
                    case YSCRIPT_OP_DIV:
                    case YSCRIPT_OP_MOD:
                    case YSCRIPT_OP_EQ:
                    case YSCRIPT_OP_NE:
                    case YSCRIPT_OP_LT:
                    case YSCRIPT_OP_LE:
                    case YSCRIPT_OP_GT:
                    case YSCRIPT_OP_GE:
                    case YSCRIPT_OP_AND:
                    case YSCRIPT_OP_OR:
                        sb_putf(&sb, "    _st = host->binary(ctx, %uU, r[%u], r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                (u32)ins->op, ins->src_a, ins->src_b, ins->dst);
                        break;
                    case YSCRIPT_OP_NEG:
                        sb_putf(&sb, "    _st = host->unary_neg(ctx, r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_NOT:
                        sb_putf(&sb, "    _st = host->unary_not(ctx, r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_MAKE_VEC2:
                    case YSCRIPT_OP_MAKE_VEC3:
                    case YSCRIPT_OP_MAKE_VEC4:
                    case YSCRIPT_OP_MAKE_QUAT:
                    case YSCRIPT_OP_MAKE_COLOR:
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "    r[%u] = ysaot_make_vec(%uU, 0, 0U);\n", ins->dst, (u32)ins->type);
                        } else {
                            sb_putf(&sb, "    { YSAOT_VAL _va[%u] = { ", ins->src_b);
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; r[%u] = ysaot_make_vec(%uU, _va, %uU); }\n", ins->dst, (u32)ins->type, ins->src_b);
                        }
                        break;
                    case YSCRIPT_OP_FIELD_GET:
                        sb_putf(&sb, "    r[%u] = ysaot_field_get(r[%u], %uU);\n", ins->dst, ins->src_a, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_FIELD_SET:
                        sb_putf(&sb, "    ysaot_field_set(&r[%u], %uU, r[%u]);\n", ins->dst, ins->imm_u32, ins->src_a);
                        break;
                    case YSCRIPT_OP_ARRAY_NEW:
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "    _st = host->array_new(ctx, 0, 0U, &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n", ins->dst);
                        } else {
                            sb_putf(&sb, "    { YSAOT_VAL _aa[%u] = { ", ins->src_b);
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; _st = host->array_new(ctx, _aa, %uU, &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; } }\n", ins->src_b, ins->dst);
                        }
                        break;
                    case YSCRIPT_OP_ARRAY_GET:
                        sb_putf(&sb, "    _st = host->array_get(ctx, r[%u], r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->src_b, ins->dst);
                        break;
                    case YSCRIPT_OP_ARRAY_SET:
                        sb_putf(&sb, "    _st = host->array_set(ctx, r[%u], r[%u], r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->src_b, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_ARRAY_LEN:
                        sb_putf(&sb, "    _st = host->array_len(ctx, r[%u], &r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_ARRAY_PUSH:
                        sb_putf(&sb, "    _st = host->array_push(ctx, r[%u], r[%u]); if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; }\n",
                                ins->src_a, ins->src_b);
                        break;
                    case YSCRIPT_OP_CALL_FUNC: {
                        const char* ret_expr = (ins->dst != YSCRIPT_IR_NONE) ? 0 : "&_discard";
                        sb_puts(&sb, "    { YSAOT_VAL _discard = {0}; ");
                        if (ins->src_b == 0) {
                            if (ret_expr) {
                                sb_putf(&sb, "_st = %s_fn_%u(host, ctx, call_args, 0, 0U, %s); ", prefix, ins->imm_u32, ret_expr);
                            } else {
                                sb_putf(&sb, "_st = %s_fn_%u(host, ctx, call_args, 0, 0U, &r[%u]); ", prefix, ins->imm_u32, ins->dst);
                            }
                        } else {
                            sb_putf(&sb, "YSAOT_VAL _ca[%u] = { ", ins->src_b);
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            if (ret_expr) {
                                sb_putf(&sb, " }; _st = %s_fn_%u(host, ctx, call_args, _ca, %uU, %s); ", prefix, ins->imm_u32, ins->src_b, ret_expr);
                            } else {
                                sb_putf(&sb, " }; _st = %s_fn_%u(host, ctx, call_args, _ca, %uU, &r[%u]); ", prefix, ins->imm_u32, ins->src_b, ins->dst);
                            }
                        }
                        sb_puts(&sb, "(void)_discard; if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; } }\n");
                        break;
                    }
                    case YSCRIPT_OP_CALL_HOST: {
                        sb_puts(&sb, "    { YSAOT_VAL _hret = {0}; ");
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "_st = host->call_host(ctx, call_args, %uU, 0, 0U, &_hret); ", ins->imm_u32);
                        } else {
                            sb_putf(&sb, "YSAOT_VAL _ha[%u] = { ", ins->src_b);
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; _st = host->call_host(ctx, call_args, %uU, _ha, %uU, &_hret); ", ins->imm_u32, ins->src_b);
                        }
                        sb_puts(&sb, "if (_st != YSCRIPT_OK) { ctx->call_depth--; return _st; } ");
                        if (ins->dst != YSCRIPT_IR_NONE) sb_putf(&sb, "r[%u] = _hret; ", ins->dst);
                        sb_puts(&sb, "}\n");
                        break;
                    }
                    default:
                        break;
                }
            }

            // Block terminator.
            emit_c_line_directive(&sb, emit_lines, &last_line, blk->line, src_path);
            switch ((E_YSCRIPT_IR_TERM)blk->term) {
                case YSCRIPT_TERM_JUMP:
                    sb_putf(&sb, "    goto bb_%u;\n", blk->succ_true - fn->block_start);
                    break;
                case YSCRIPT_TERM_BRANCH:
                    sb_putf(&sb, "    if (ysaot_as_bool_inline(r[%u])) goto bb_%u; else goto bb_%u;\n",
                            blk->cond_reg,
                            blk->succ_true - fn->block_start,
                            blk->succ_false - fn->block_start);
                    break;
                case YSCRIPT_TERM_RETURN:
                    sb_putf(&sb, "    if (out_ret) *out_ret = r[%u];\n", blk->ret_reg);
                    sb_puts(&sb, "    ctx->call_depth--;\n    return YSCRIPT_OK;\n");
                    break;
                default:
                    sb_puts(&sb, "    if (out_ret) *out_ret = ysaot_void();\n");
                    sb_puts(&sb, "    ctx->call_depth--;\n    return YSCRIPT_OK;\n");
                    break;
            }
        }
        if (fn->block_count == 0) {
            sb_puts(&sb, "    if (out_ret) *out_ret = ysaot_void();\n");
            sb_puts(&sb, "    ctx->call_depth--;\n    return YSCRIPT_OK;\n");
        }
        sb_puts(&sb, "}\n\n");
        if (is_target) allocator_free(&alloc, is_target, fn->block_count);
    }

    // Dispatch entrypoint.
    sb_putf(&sb,
            "static E_YSCRIPT_STATUS %s_exec(const YSCRIPT_AOT_HOST_API* host, YSAOT_CTX* ctx, "
            "const YSCRIPT_CALL_ARGS* call_args, u32 func_idx, const YSAOT_VAL* args, u32 arg_count, YSAOT_VAL* out_ret) {\n",
            prefix);
    sb_puts(&sb, "    switch (func_idx) {\n");
    for (u32 f = 0; f < ir->func_count; ++f) {
        sb_putf(&sb, "        case %uU: return %s_fn_%u(host, ctx, call_args, args, arg_count, out_ret);\n", f, prefix, f);
    }
    sb_puts(&sb, "        default: (void)host; (void)ctx; (void)call_args; (void)args; (void)arg_count; (void)out_ret; return YSCRIPT_ERR_INVALID_ARG;\n");
    sb_puts(&sb, "    }\n}\n\n");

    // Module descriptor.
    i32 init_func = -1;
    i32 lc[5] = {-1, -1, -1, -1, -1};
    for (u32 f = 0; f < ir->func_count; ++f) {
        if (ir->funcs[f].is_init) init_func = (i32)f;
        if (ir->funcs[f].lifecycle_hook >= 0 && ir->funcs[f].lifecycle_hook < 5) {
            lc[ir->funcs[f].lifecycle_hook] = (i32)f;
        }
    }

    sb_putf(&sb, "static const YSCRIPT_AOT_MODULE %s_module_desc = {\n", prefix);
    sb_puts(&sb, "    .api_version = YSCRIPT_AOT_API_VERSION,\n");
    sb_putf(&sb, "    .asset_id = { %lluULL, %lluULL },\n", (unsigned long long)id.lo, (unsigned long long)id.hi);
    sb_puts(&sb, "    .path = ");
    if (src_path[0]) sb_put_c_escaped(&sb, src_path, (u32)strlen(src_path));
    else sb_puts(&sb, "0");
    sb_puts(&sb, ",\n    .name = ");
    sb_put_c_escaped(&sb, prefix, (u32)strlen(prefix));
    sb_puts(&sb, ",\n");
    sb_putf(&sb, "    .const_strings = %s%s,\n", ir->string_count ? prefix : "0", ir->string_count ? "_strings" : "");
    sb_putf(&sb, "    .const_string_lens = %s%s,\n", ir->string_count ? prefix : "0", ir->string_count ? "_string_lens" : "");
    sb_putf(&sb, "    .const_string_count = %uU,\n", ir->string_count);
    sb_putf(&sb, "    .global_count = %uU,\n", ir->global_count);
    sb_putf(&sb, "    .globals = %s%s,\n", ir->global_count ? prefix : "0", ir->global_count ? "_globals" : "");
    if (schema.prop_count > 0 && schema.default_bytes) {
        sb_putf(&sb, "    .schema = &%s_schema,\n", prefix);
        sb_putf(&sb, "    .prop_maps = %s_prop_maps,\n", prefix);
        sb_putf(&sb, "    .prop_count = %uU,\n", schema.prop_count);
    } else {
        sb_puts(&sb, "    .schema = 0,\n    .prop_maps = 0,\n    .prop_count = 0U,\n");
    }
    sb_putf(&sb, "    .init_func = %d,\n", (int)init_func);
    sb_putf(&sb, "    .lifecycle_funcs = { %d, %d, %d, %d, %d },\n", (int)lc[0], (int)lc[1], (int)lc[2], (int)lc[3], (int)lc[4]);
    sb_putf(&sb, "    .exec_func = %s_exec,\n", prefix);
    sb_puts(&sb, "};\n\n");
    sb_putf(&sb, "const YSCRIPT_AOT_MODULE* %s_aot_module(void) {\n    return &%s_module_desc;\n}\n", prefix, prefix);

    free_emit_schema(&schema, &alloc);
    if (sb.oom) {
        sb_free(&sb);
        set_err(err_buf, err_cap, "Out of memory emitting C99 source.");
        return 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}

// ---- Zig 0.17 Emitter ----

char* yscript_ir_emit_zig(
    const YSCRIPT_IR* ir,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc_opt,
    u64* out_length,
    char* err_buf,
    u32 err_cap) {
    if (out_length) *out_length = 0;
    if (!ir) {
        set_err(err_buf, err_cap, "NULL YSCRIPT_IR.");
        return 0;
    }
    char v_err[256] = {0};
    if (!yscript_ir_validate(ir, v_err, sizeof(v_err))) {
        set_err(err_buf, err_cap, "Invalid YSCRIPT_IR: %s", v_err);
        return 0;
    }

    ALLOCATOR alloc = alloc_opt ? *alloc_opt : ir->allocator;
    char prefix[64];
    normalize_prefix(opts, prefix);
    const char* src_path = (opts && opts->source_path && opts->source_path[0]) ? opts->source_path : "";
    const b8 emit_lines = opts ? opts->emit_line_directives : true;
    ASSET_ID id = opts ? opts->asset_id : ASSET_ID_NONE;

    EMIT_SCHEMA schema;
    build_emit_schema(ir, &alloc, &schema);

    STRBUF sb;
    sb_init(&sb, &alloc);

    sb_puts(&sb, "// Auto-generated by YwmaaEngine YScript AOT transpiler (Zig 0.17). Do not edit.\n");
    sb_puts(&sb, "const rt = @import(\"yscript_aot_rt\");\n\n");

    // Constant string table.
    if (ir->string_count > 0) {
        sb_putf(&sb, "const %s_strings = [_][*:0]const u8{\n", prefix);
        for (u32 i = 0; i < ir->string_count; ++i) {
            u32 slen = 0;
            const char* s = yscript_ir_string_get(ir, i, &slen);
            sb_puts(&sb, "    ");
            sb_put_zig_escaped(&sb, s ? s : "", slen);
            sb_puts(&sb, ",\n");
        }
        sb_puts(&sb, "};\n");
        sb_putf(&sb, "const %s_string_lens = [_]u32{\n", prefix);
        for (u32 i = 0; i < ir->string_count; ++i) {
            u32 slen = 0;
            (void)yscript_ir_string_get(ir, i, &slen);
            sb_putf(&sb, "    %u,\n", slen);
        }
        sb_puts(&sb, "};\n\n");
    }

    // Global metadata table.
    if (ir->global_count > 0) {
        sb_putf(&sb, "const %s_globals = [_]rt.YscriptAotGlobalDesc{\n", prefix);
        for (u32 g = 0; g < ir->global_count; ++g) {
            const YSCRIPT_IR_GLOBAL* gl = &ir->globals[g];
            sb_puts(&sb, "    .{ .name = ");
            sb_put_zig_escaped(&sb, gl->name, (u32)strlen(gl->name));
            sb_putf(&sb, ", .type = %u, .is_const = %u, .hidden = %u, .is_readonly = %u, .has_default = %u, .default_b = %u, .default_i = ",
                    (u32)gl->type,
                    gl->is_const ? 1U : 0U,
                    gl->hidden ? 1U : 0U,
                    gl->is_readonly ? 1U : 0U,
                    gl->has_default ? 1U : 0U,
                    gl->default_val.b ? 1U : 0U);
            sb_put_zig_i64(&sb, gl->default_val.i);
            sb_puts(&sb, ", .default_f = ");
            sb_put_zig_float(&sb, gl->default_val.f);
            sb_putf(&sb, ", .default_u = %llu, .default_vec = .{ ", (unsigned long long)gl->default_val.u);
            for (u32 k = 0; k < 4U; ++k) {
                if (k) sb_puts(&sb, ", ");
                sb_put_zig_float(&sb, (f64)gl->default_val.vec[k]);
            }
            sb_puts(&sb, " }, .default_str = ");
            if (gl->type == YSCRIPT_TYPE_STRING && gl->default_val.str[0]) {
                sb_put_zig_escaped(&sb, gl->default_val.str, (u32)strlen(gl->default_val.str));
            } else {
                sb_puts(&sb, "null");
            }
            sb_puts(&sb, " },\n");
        }
        sb_puts(&sb, "};\n\n");
    }

    // Reflected YstructDesc schema.
    if (schema.prop_count > 0 && schema.default_bytes) {
        sb_putf(&sb, "const %s_props = [_]rt.YpropertyDesc{\n", prefix);
        for (u32 i = 0; i < schema.prop_count; ++i) {
            const EMIT_PROP* ep = &schema.props[i];
            const YSCRIPT_IR_GLOBAL* gl = &ir->globals[ep->global_idx];
            sb_puts(&sb, "    .{ .name = ");
            sb_put_zig_escaped(&sb, gl->name, (u32)strlen(gl->name));
            sb_puts(&sb, ", .old_name = ");
            if (gl->old_name[0]) sb_put_zig_escaped(&sb, gl->old_name, (u32)strlen(gl->old_name));
            else sb_puts(&sb, "null");
            sb_puts(&sb, ", .label = ");
            if (gl->label[0]) sb_put_zig_escaped(&sb, gl->label, (u32)strlen(gl->label));
            else sb_puts(&sb, "null");
            sb_puts(&sb, ", .tooltip = ");
            if (gl->tooltip[0]) sb_put_zig_escaped(&sb, gl->tooltip, (u32)strlen(gl->tooltip));
            else sb_puts(&sb, "null");
            sb_putf(&sb, ", .type = %u, .flags = %u, .offset = %u, .size = %u, .min = ",
                    (u32)ep->prop_type, gl->prop_flags, ep->offset, ep->size);
            sb_put_zig_float(&sb, gl->min);
            sb_puts(&sb, ", .max = ");
            sb_put_zig_float(&sb, gl->max);
            sb_puts(&sb, ", .step = ");
            sb_put_zig_float(&sb, gl->step);
            sb_puts(&sb, " },\n");
        }
        sb_puts(&sb, "};\n");

        sb_putf(&sb, "const %s_prop_maps = [_]rt.YscriptAotPropMap{\n", prefix);
        for (u32 i = 0; i < schema.prop_count; ++i) {
            const EMIT_PROP* ep = &schema.props[i];
            sb_putf(&sb, "    .{ .global_idx = %u, .offset = %u, .size = %u, .type = %u },\n",
                    ep->global_idx, ep->offset, ep->size, (u32)ep->ir_type);
        }
        sb_puts(&sb, "};\n");

        sb_putf(&sb, "const %s_prop_defaults = [_]u8{\n    ", prefix);
        for (u32 i = 0; i < schema.total_size; ++i) {
            if (i > 0) sb_puts(&sb, (i % 16U == 0) ? ",\n    " : ", ");
            sb_putf(&sb, "0x%02x", (unsigned int)schema.default_bytes[i]);
        }
        sb_puts(&sb, "\n};\n");

        sb_putf(&sb, "const %s_schema: rt.YstructDesc = .{\n", prefix);
        sb_puts(&sb, "    .name = \"YScriptProps\",\n");
        sb_putf(&sb, "    .size = %u,\n", schema.total_size);
        sb_putf(&sb, "    .alignment = %u,\n", schema.max_align);
        sb_putf(&sb, "    .property_count = %u,\n", schema.prop_count);
        sb_putf(&sb, "    .properties = &%s_props,\n", prefix);
        sb_putf(&sb, "    .default_value = &%s_prop_defaults,\n", prefix);
        sb_puts(&sb, "};\n\n");
    }

    // Function definitions using Zig labeled switch for flat CFG.
    for (u32 f = 0; f < ir->func_count; ++f) {
        const YSCRIPT_IR_FUNC* fn = &ir->funcs[f];
        u32 last_line = 0;
        b8 has_jump = false, used_host = false, used_ctx = false, used_cargs = false, used_args = false, used_ret = false, used_r = false;
        used_ctx = true; // ctx.call_depth always used
        if (fn->param_count > 0) { used_args = true; used_r = true; }
        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
            if (blk->term == YSCRIPT_TERM_JUMP || blk->term == YSCRIPT_TERM_BRANCH) has_jump = true;
            if (blk->term == YSCRIPT_TERM_BRANCH) used_r = true;
            if (blk->term == YSCRIPT_TERM_RETURN || blk->term == YSCRIPT_TERM_RETURN_VOID) used_ret = true;
            if (blk->term == YSCRIPT_TERM_RETURN) used_r = true;
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_NOP) continue;
                used_r = true;
                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CAST:
                    case YSCRIPT_OP_ADD: case YSCRIPT_OP_SUB: case YSCRIPT_OP_MUL: case YSCRIPT_OP_DIV: case YSCRIPT_OP_MOD:
                    case YSCRIPT_OP_EQ: case YSCRIPT_OP_NE: case YSCRIPT_OP_LT: case YSCRIPT_OP_LE: case YSCRIPT_OP_GT: case YSCRIPT_OP_GE:
                    case YSCRIPT_OP_AND: case YSCRIPT_OP_OR:
                    case YSCRIPT_OP_NEG: case YSCRIPT_OP_NOT:
                    case YSCRIPT_OP_ARRAY_NEW: case YSCRIPT_OP_ARRAY_GET: case YSCRIPT_OP_ARRAY_SET: case YSCRIPT_OP_ARRAY_LEN: case YSCRIPT_OP_ARRAY_PUSH:
                        used_host = true;
                        break;
                    case YSCRIPT_OP_GLOBAL_SET:
                        if (ir->globals[ins->imm_u32].type == YSCRIPT_TYPE_STRING || ir->globals[ins->imm_u32].type == YSCRIPT_TYPE_ARRAY) {
                            used_host = true;
                        }
                        break;
                    case YSCRIPT_OP_SELF_ENTITY:
                        used_cargs = true;
                        break;
                    case YSCRIPT_OP_CALL_FUNC:
                        used_host = true;
                        used_cargs = true;
                        break;
                    case YSCRIPT_OP_CALL_HOST:
                        used_host = true;
                        used_cargs = true;
                        break;
                    default:
                        break;
                }
            }
        }
        if (fn->block_count == 0) used_ret = true;

        sb_putf(&sb, "// func %s\n", fn->name);
        sb_putf(&sb,
                "fn %s_fn_%u(host: *const rt.YscriptAotHostApi, ctx: *rt.YsaotCtx, "
                "call_args: *const rt.YscriptCallArgs, args: ?[*]const rt.YsaotVal, "
                "arg_count: u32, out_ret: *rt.YsaotVal) rt.E_YSCRIPT_STATUS {\n",
                prefix, f);
        sb_putf(&sb, "    var r: [%u]rt.YsaotVal = @splat(rt.valVoid());\n",
                fn->reg_count ? fn->reg_count : 1U);
        if (!used_r) sb_puts(&sb, "    _ = &r;\n");
        if (!used_host) sb_puts(&sb, "    _ = host;\n");
        if (!used_ctx) sb_puts(&sb, "    _ = ctx;\n");
        if (!used_cargs) sb_puts(&sb, "    _ = call_args;\n");
        if (!used_args) sb_puts(&sb, "    _ = args;\n    _ = arg_count;\n");
        if (!used_ret) sb_puts(&sb, "    _ = out_ret;\n");
        sb_puts(&sb, "    if (ctx.call_depth >= ctx.max_call_depth) return rt.YSCRIPT_ERR_RUNTIME_TRAP;\n");
        sb_puts(&sb, "    ctx.call_depth += 1;\n");
        sb_puts(&sb, "    defer ctx.call_depth -= 1;\n");

        for (u32 p = 0; p < fn->param_count; ++p) {
            const YSCRIPT_IR_PARAM* pr = &ir->params[fn->param_start + p];
            if (pr->reg < fn->reg_count) {
                sb_putf(&sb, "    if (%u < arg_count) { if (args) |ap| r[%u] = ap[%u]; }\n", p, pr->reg, p);
            }
        }

        if (fn->block_count == 0) {
            sb_puts(&sb, "    out_ret.* = rt.valVoid();\n    return rt.YSCRIPT_OK;\n}\n\n");
            continue;
        }

        if (has_jump) sb_puts(&sb, "    blk: switch (@as(u32, 0)) {\n");
        else sb_puts(&sb, "    switch (@as(u32, 0)) {\n");
        for (u32 b = 0; b < fn->block_count; ++b) {
            const YSCRIPT_IR_BLOCK* blk = &ir->blocks[fn->block_start + b];
            sb_putf(&sb, "        %u => {\n", b);
            for (u32 k = 0; k < blk->inst_count; ++k) {
                const YSCRIPT_IR_INST* ins = &ir->insts[blk->inst_start + k];
                if (ins->op == YSCRIPT_OP_NOP) continue;
                if (emit_lines && ins->line > 0 && ins->line != last_line) {
                    last_line = ins->line;
                    sb_putf(&sb, "            // @yscript %s:%u\n", src_path[0] ? src_path : "<yscript>", ins->line);
                }
                switch ((E_YSCRIPT_IR_OP)ins->op) {
                    case YSCRIPT_OP_CONST_BOOL:
                        sb_putf(&sb, "            r[%u] = rt.constBool(%s);\n", ins->dst, ins->imm.i ? "true" : "false");
                        break;
                    case YSCRIPT_OP_CONST_I32:
                        sb_putf(&sb, "            r[%u] = rt.constI32(%d);\n", ins->dst, (int)(i32)ins->imm.i);
                        break;
                    case YSCRIPT_OP_CONST_I64:
                        sb_puts(&sb, "            r[");
                        sb_putf(&sb, "%u] = rt.constI64(", ins->dst);
                        sb_put_zig_i64(&sb, ins->imm.i);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_F32:
                        sb_putf(&sb, "            r[%u] = rt.constF32(", ins->dst);
                        sb_put_zig_float(&sb, ins->imm.f);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_F64:
                        sb_putf(&sb, "            r[%u] = rt.constF64(", ins->dst);
                        sb_put_zig_float(&sb, ins->imm.f);
                        sb_puts(&sb, ");\n");
                        break;
                    case YSCRIPT_OP_CONST_STRING:
                        sb_putf(&sb, "            r[%u] = rt.constStr(%u);\n", ins->dst, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_MOV:
                        sb_putf(&sb, "            r[%u] = r[%u];\n", ins->dst, ins->src_a);
                        break;
                    case YSCRIPT_OP_CAST:
                        sb_putf(&sb, "            { const st = host.cast(ctx, %u, r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                (u32)ins->type, ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_GLOBAL_GET:
                        sb_putf(&sb, "            r[%u] = ctx.globals[%u];\n", ins->dst, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_GLOBAL_SET: {
                        E_YSCRIPT_IR_TYPE gt = ir->globals[ins->imm_u32].type;
                        if (gt == YSCRIPT_TYPE_STRING || gt == YSCRIPT_TYPE_ARRAY) {
                            sb_putf(&sb, "            { const st = host.global_set(ctx, %u, r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                    ins->imm_u32, ins->src_a);
                        } else {
                            sb_putf(&sb, "            ctx.globals[%u] = r[%u];\n", ins->imm_u32, ins->src_a);
                        }
                        break;
                    }
                    case YSCRIPT_OP_SELF_ENTITY:
                        sb_putf(&sb, "            r[%u] = rt.valEntity(if (call_args.entity.generation != 0) call_args.entity else ctx.entity);\n", ins->dst);
                        break;
                    case YSCRIPT_OP_ADD:
                    case YSCRIPT_OP_SUB:
                    case YSCRIPT_OP_MUL:
                    case YSCRIPT_OP_DIV:
                    case YSCRIPT_OP_MOD:
                    case YSCRIPT_OP_EQ:
                    case YSCRIPT_OP_NE:
                    case YSCRIPT_OP_LT:
                    case YSCRIPT_OP_LE:
                    case YSCRIPT_OP_GT:
                    case YSCRIPT_OP_GE:
                    case YSCRIPT_OP_AND:
                    case YSCRIPT_OP_OR:
                        sb_putf(&sb, "            { const st = host.binary(ctx, %u, r[%u], r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                (u32)ins->op, ins->src_a, ins->src_b, ins->dst);
                        break;
                    case YSCRIPT_OP_NEG:
                        sb_putf(&sb, "            { const st = host.unary_neg(ctx, r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_NOT:
                        sb_putf(&sb, "            { const st = host.unary_not(ctx, r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_MAKE_VEC2:
                    case YSCRIPT_OP_MAKE_VEC3:
                    case YSCRIPT_OP_MAKE_VEC4:
                    case YSCRIPT_OP_MAKE_QUAT:
                    case YSCRIPT_OP_MAKE_COLOR:
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "            r[%u] = rt.makeVec(%u, &.{});\n", ins->dst, (u32)ins->type);
                        } else {
                            sb_puts(&sb, "            { const va = [_]rt.YsaotVal{ ");
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; r[%u] = rt.makeVec(%u, &va); }\n", ins->dst, (u32)ins->type);
                        }
                        break;
                    case YSCRIPT_OP_FIELD_GET:
                        sb_putf(&sb, "            r[%u] = rt.fieldGet(r[%u], %u);\n", ins->dst, ins->src_a, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_FIELD_SET:
                        sb_putf(&sb, "            rt.fieldSet(&r[%u], %u, r[%u]);\n", ins->dst, ins->imm_u32, ins->src_a);
                        break;
                    case YSCRIPT_OP_ARRAY_NEW:
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "            { const st = host.array_new(ctx, null, 0, &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n", ins->dst);
                        } else {
                            sb_puts(&sb, "            { const aa = [_]rt.YsaotVal{ ");
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; const st = host.array_new(ctx, &aa, %u, &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n", ins->src_b, ins->dst);
                        }
                        break;
                    case YSCRIPT_OP_ARRAY_GET:
                        sb_putf(&sb, "            { const st = host.array_get(ctx, r[%u], r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->src_b, ins->dst);
                        break;
                    case YSCRIPT_OP_ARRAY_SET:
                        sb_putf(&sb, "            { const st = host.array_set(ctx, r[%u], r[%u], r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->src_b, ins->imm_u32);
                        break;
                    case YSCRIPT_OP_ARRAY_LEN:
                        sb_putf(&sb, "            { const st = host.array_len(ctx, r[%u], &r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->dst);
                        break;
                    case YSCRIPT_OP_ARRAY_PUSH:
                        sb_putf(&sb, "            { const st = host.array_push(ctx, r[%u], r[%u]); if (st != rt.YSCRIPT_OK) return st; }\n",
                                ins->src_a, ins->src_b);
                        break;
                    case YSCRIPT_OP_CALL_FUNC:
                        if (ins->dst == YSCRIPT_IR_NONE) {
                            sb_puts(&sb, "            { var discard: rt.YsaotVal = rt.valVoid(); ");
                        } else {
                            sb_puts(&sb, "            { ");
                        }
                        if (ins->src_b == 0) {
                            if (ins->dst == YSCRIPT_IR_NONE) {
                                sb_putf(&sb, "const st = %s_fn_%u(host, ctx, call_args, null, 0, &discard); ", prefix, ins->imm_u32);
                            } else {
                                sb_putf(&sb, "const st = %s_fn_%u(host, ctx, call_args, null, 0, &r[%u]); ", prefix, ins->imm_u32, ins->dst);
                            }
                        } else {
                            sb_puts(&sb, "const ca = [_]rt.YsaotVal{ ");
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            if (ins->dst == YSCRIPT_IR_NONE) {
                                sb_putf(&sb, " }; const st = %s_fn_%u(host, ctx, call_args, &ca, %u, &discard); ", prefix, ins->imm_u32, ins->src_b);
                            } else {
                                sb_putf(&sb, " }; const st = %s_fn_%u(host, ctx, call_args, &ca, %u, &r[%u]); ", prefix, ins->imm_u32, ins->src_b, ins->dst);
                            }
                        }
                        sb_puts(&sb, "if (st != rt.YSCRIPT_OK) return st; }\n");
                        break;
                    case YSCRIPT_OP_CALL_HOST:
                        sb_puts(&sb, "            { var hret: rt.YsaotVal = rt.valVoid(); ");
                        if (ins->src_b == 0) {
                            sb_putf(&sb, "const st = host.call_host(ctx, call_args, %u, null, 0, &hret); ", ins->imm_u32);
                        } else {
                            sb_puts(&sb, "const ha = [_]rt.YsaotVal{ ");
                            for (u32 a = 0; a < ins->src_b; ++a) {
                                if (a) sb_puts(&sb, ", ");
                                sb_putf(&sb, "r[%u]", ir->arg_regs[ins->src_a + a]);
                            }
                            sb_putf(&sb, " }; const st = host.call_host(ctx, call_args, %u, &ha, %u, &hret); ", ins->imm_u32, ins->src_b);
                        }
                        sb_puts(&sb, "if (st != rt.YSCRIPT_OK) return st; ");
                        if (ins->dst != YSCRIPT_IR_NONE) sb_putf(&sb, "r[%u] = hret; ", ins->dst);
                        sb_puts(&sb, "}\n");
                        break;
                    default:
                        break;
                }
            }

            switch ((E_YSCRIPT_IR_TERM)blk->term) {
                case YSCRIPT_TERM_JUMP:
                    sb_putf(&sb, "            continue :blk %u;\n", blk->succ_true - fn->block_start);
                    break;
                case YSCRIPT_TERM_BRANCH:
                    sb_putf(&sb, "            if (rt.asBool(r[%u])) continue :blk %u else continue :blk %u;\n",
                            blk->cond_reg,
                            blk->succ_true - fn->block_start,
                            blk->succ_false - fn->block_start);
                    break;
                case YSCRIPT_TERM_RETURN:
                    sb_putf(&sb, "            out_ret.* = r[%u];\n            return rt.YSCRIPT_OK;\n", blk->ret_reg);
                    break;
                default:
                    sb_puts(&sb, "            out_ret.* = rt.valVoid();\n            return rt.YSCRIPT_OK;\n");
                    break;
            }
            sb_puts(&sb, "        },\n");
        }
        sb_puts(&sb, "        else => return rt.YSCRIPT_ERR_RUNTIME_TRAP,\n");
        sb_puts(&sb, "    }\n}\n\n");
    }

    // Dispatch entrypoint.
    sb_putf(&sb,
            "fn %s_exec(host: *const rt.YscriptAotHostApi, ctx: *rt.YsaotCtx, "
            "call_args: *const rt.YscriptCallArgs, func_idx: u32, args: ?[*]const rt.YsaotVal, "
            "arg_count: u32, out_ret: *rt.YsaotVal) callconv(.c) rt.E_YSCRIPT_STATUS {\n",
            prefix);
    if (ir->func_count == 0) {
        sb_puts(&sb, "    _ = host; _ = ctx; _ = call_args; _ = args; _ = arg_count; _ = out_ret;\n");
    }
    sb_puts(&sb, "    return switch (func_idx) {\n");
    for (u32 f = 0; f < ir->func_count; ++f) {
        sb_putf(&sb, "        %u => %s_fn_%u(host, ctx, call_args, args, arg_count, out_ret),\n", f, prefix, f);
    }
    sb_puts(&sb, "        else => 1,\n");
    sb_puts(&sb, "    };\n}\n\n");

    i32 init_func = -1;
    i32 lc[5] = {-1, -1, -1, -1, -1};
    for (u32 f = 0; f < ir->func_count; ++f) {
        if (ir->funcs[f].is_init) init_func = (i32)f;
        if (ir->funcs[f].lifecycle_hook >= 0 && ir->funcs[f].lifecycle_hook < 5) {
            lc[ir->funcs[f].lifecycle_hook] = (i32)f;
        }
    }

    sb_putf(&sb, "pub const %s_module_desc: rt.YscriptAotModule = .{\n", prefix);
    sb_puts(&sb, "    .api_version = rt.YSCRIPT_AOT_API_VERSION,\n");
    sb_putf(&sb, "    .asset_id = .{ .lo = %llu, .hi = %llu },\n", (unsigned long long)id.lo, (unsigned long long)id.hi);
    sb_puts(&sb, "    .path = ");
    if (src_path[0]) sb_put_zig_escaped(&sb, src_path, (u32)strlen(src_path));
    else sb_puts(&sb, "null");
    sb_puts(&sb, ",\n    .name = ");
    sb_put_zig_escaped(&sb, prefix, (u32)strlen(prefix));
    sb_puts(&sb, ",\n");
    if (ir->string_count > 0) {
        sb_putf(&sb, "    .const_strings = &%s_strings,\n", prefix);
        sb_putf(&sb, "    .const_string_lens = &%s_string_lens,\n", prefix);
    } else {
        sb_puts(&sb, "    .const_strings = null,\n    .const_string_lens = null,\n");
    }
    sb_putf(&sb, "    .const_string_count = %u,\n", ir->string_count);
    sb_putf(&sb, "    .global_count = %u,\n", ir->global_count);
    if (ir->global_count > 0) sb_putf(&sb, "    .globals = &%s_globals,\n", prefix);
    else sb_puts(&sb, "    .globals = null,\n");
    if (schema.prop_count > 0 && schema.default_bytes) {
        sb_putf(&sb, "    .schema = &%s_schema,\n", prefix);
        sb_putf(&sb, "    .prop_maps = &%s_prop_maps,\n", prefix);
        sb_putf(&sb, "    .prop_count = %u,\n", schema.prop_count);
    } else {
        sb_puts(&sb, "    .schema = null,\n    .prop_maps = null,\n    .prop_count = 0,\n");
    }
    sb_putf(&sb, "    .init_func = %d,\n", (int)init_func);
    sb_putf(&sb, "    .lifecycle_funcs = .{ %d, %d, %d, %d, %d },\n", (int)lc[0], (int)lc[1], (int)lc[2], (int)lc[3], (int)lc[4]);
    sb_putf(&sb, "    .exec_func = %s_exec,\n", prefix);
    sb_puts(&sb, "};\n\n");
    sb_putf(&sb, "pub export fn %s_aot_module() callconv(.c) *const rt.YscriptAotModule {\n    return &%s_module_desc;\n}\n", prefix, prefix);

    free_emit_schema(&schema, &alloc);
    if (sb.oom) {
        sb_free(&sb);
        set_err(err_buf, err_cap, "Out of memory emitting Zig source.");
        return 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}

// ---- High-level source -> C99 / Zig ----

char* yscript_transpile_source(
    const char* source,
    u64 length,
    const YSCRIPT_TRANSPILE_OPTIONS* opts,
    const ALLOCATOR* alloc_opt,
    u64* out_length,
    char* err_buf,
    u32 err_cap) {
    if (out_length) *out_length = 0;
    if (!source || length == 0) {
        set_err(err_buf, err_cap, "Empty YScript source.");
        return 0;
    }
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_AST* ast = yscript_parse(source, length, &alloc);
    if (!ast) {
        set_err(err_buf, err_cap, "Out of memory parsing YScript source.");
        return 0;
    }
    YSCRIPT_IR* ir = 0;
    char lerr[256] = {0};
    b8 ok = yscript_ir_lower_ast(ast, &alloc, &ir, lerr, sizeof(lerr));
    yscript_ast_destroy(ast);
    if (!ok || !ir) {
        set_err(err_buf, err_cap, "%s", lerr[0] ? lerr : "Failed to lower YScript AST.");
        return 0;
    }
    b8 do_opt = opts ? opts->optimize_ir : true;
    if (do_opt) {
        (void)yscript_ir_const_fold(ir);
        (void)yscript_ir_dce(ir);
    }
    YSCRIPT_TRANSPILE_OPTIONS eff = opts ? *opts : (YSCRIPT_TRANSPILE_OPTIONS){.lang = YSCRIPT_TRANSPILE_C99, .emit_line_directives = true, .optimize_ir = true};
    char* out = (eff.lang == YSCRIPT_TRANSPILE_ZIG)
                    ? yscript_ir_emit_zig(ir, &eff, &alloc, out_length, err_buf, err_cap)
                    : yscript_ir_emit_c99(ir, &eff, &alloc, out_length, err_buf, err_cap);
    yscript_ir_destroy(ir);
    return out;
}

// ---- Deterministic bundle registration emitter ----

typedef struct BUNDLE_SORT_ITEM {
    YSCRIPT_AOT_BUNDLE_ENTRY entry;
    const char* zig_import;
    char symbol[64];
} BUNDLE_SORT_ITEM;

static int cmp_bundle_items(const void* a, const void* b) {
    const BUNDLE_SORT_ITEM* x = a;
    const BUNDLE_SORT_ITEM* y = b;
    i32 c = asset_id_compare(x->entry.asset_id, y->entry.asset_id);
    if (c != 0) return (int)c;
    return strcmp(x->symbol, y->symbol);
}

char* yscript_aot_emit_bundle(
    E_YSCRIPT_TRANSPILE_LANG lang,
    const YSCRIPT_AOT_BUNDLE_ENTRY* entries,
    const char* const* zig_import_names,
    u32 entry_count,
    const ALLOCATOR* alloc_opt,
    u64* out_length,
    char* err_buf,
    u32 err_cap) {
    if (out_length) *out_length = 0;
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : allocator_heap(MEMORY_TAG_STRING);
    BUNDLE_SORT_ITEM* sorted = entry_count ? allocator_allocate(&alloc, (u64)entry_count * sizeof(BUNDLE_SORT_ITEM), _Alignof(BUNDLE_SORT_ITEM), MEMORY_TAG_GAME) : 0;
    if (entry_count && !sorted) {
        set_err(err_buf, err_cap, "Out of memory sorting bundle entries.");
        return 0;
    }
    for (u32 i = 0; i < entry_count; ++i) {
        sorted[i].entry = entries[i];
        sorted[i].zig_import = (zig_import_names && zig_import_names[i]) ? zig_import_names[i] : 0;
        if (entries[i].symbol_prefix && entries[i].symbol_prefix[0]) {
            yscript_transpile_make_symbol(entries[i].symbol_prefix, sorted[i].symbol);
        } else {
            yscript_transpile_make_symbol(entries[i].source_path, sorted[i].symbol);
        }
    }
    if (entry_count > 1U) qsort(sorted, entry_count, sizeof(BUNDLE_SORT_ITEM), cmp_bundle_items);

    STRBUF sb;
    sb_init(&sb, &alloc);

    if (lang == YSCRIPT_TRANSPILE_C99) {
        sb_puts(&sb, "/* Auto-generated YScript AOT bundle registry (C99). Do not edit. */\n");
        sb_puts(&sb, "#include \"scripting/yscript_aot.h\"\n\n");
        sb_puts(&sb, "#ifdef _WIN32\n#define YSAOT_BUNDLE_EXPORT __declspec(dllexport)\n#else\n#define YSAOT_BUNDLE_EXPORT __attribute__((visibility(\"default\")))\n#endif\n\n");
        for (u32 i = 0; i < entry_count; ++i) {
            sb_putf(&sb, "extern const YSCRIPT_AOT_MODULE* %s_aot_module(void);\n", sorted[i].symbol);
        }
        sb_puts(&sb, "\nYSAOT_BUNDLE_EXPORT void ywmaa_aot_scripts_register(const YSCRIPT_AOT_HOST_API* host) {\n");
        sb_puts(&sb, "    if (!host || !host->registry_add) return;\n");
        for (u32 i = 0; i < entry_count; ++i) {
            sb_putf(&sb, "    (void)host->registry_add(%s_aot_module());\n", sorted[i].symbol);
        }
        sb_puts(&sb, "}\n\n");
        sb_puts(&sb, "YSAOT_BUNDLE_EXPORT void ywmaa_aot_scripts_unregister(const YSCRIPT_AOT_HOST_API* host) {\n");
        sb_puts(&sb, "    if (!host || !host->registry_remove) return;\n");
        for (u32 i = 0; i < entry_count; ++i) {
            sb_putf(&sb, "    host->registry_remove(%s_aot_module());\n", sorted[i].symbol);
        }
        sb_puts(&sb, "}\n");
    } else {
        sb_puts(&sb, "// Auto-generated YScript AOT bundle registry (Zig 0.17). Do not edit.\n");
        sb_puts(&sb, "const rt = @import(\"yscript_aot_rt\");\n");
        for (u32 i = 0; i < entry_count; ++i) {
            const char* imp = sorted[i].zig_import ? sorted[i].zig_import : sorted[i].symbol;
            sb_putf(&sb, "const m_%u = @import(\"%s\");\n", i, imp);
        }
        sb_puts(&sb, "\npub export fn ywmaa_aot_scripts_register(host: *const rt.YscriptAotHostApi) callconv(.c) void {\n");
        if (entry_count == 0) sb_puts(&sb, "    _ = host;\n");
        for (u32 i = 0; i < entry_count; ++i) {
            sb_putf(&sb, "    _ = host.registry_add(m_%u.%s_aot_module());\n", i, sorted[i].symbol);
        }
        sb_puts(&sb, "}\n\n");
        sb_puts(&sb, "pub export fn ywmaa_aot_scripts_unregister(host: *const rt.YscriptAotHostApi) callconv(.c) void {\n");
        if (entry_count == 0) sb_puts(&sb, "    _ = host;\n");
        for (u32 i = 0; i < entry_count; ++i) {
            sb_putf(&sb, "    host.registry_remove(m_%u.%s_aot_module());\n", i, sorted[i].symbol);
        }
        sb_puts(&sb, "}\n");
    }

    if (sorted) allocator_free(&alloc, sorted, (u64)entry_count * sizeof(BUNDLE_SORT_ITEM));
    if (sb.oom) {
        sb_free(&sb);
        set_err(err_buf, err_cap, "Out of memory emitting AOT bundle.");
        return 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}
