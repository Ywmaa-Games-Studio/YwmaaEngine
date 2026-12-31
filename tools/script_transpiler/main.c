// Standalone CLI tool transpiling `.yscript` sources into deterministic C99 or Zig AOT modules.
//
// Usage:
//   script_transpiler --lang=c|zig [--out=<file> | --out-dir=<dir>] [--bundle-out=<file>]
//                     [--no-line-directives] --input <path>[=<uuid>[:<symbol>]] ...

#include "core/logger.h"
#include "core/uuid.h"
#include "core/ymemory.h"
#include "scripting/yscript_transpile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct INPUT_SPEC {
    const char* path;
    char source_path[256];
    char symbol[64];
    ASSET_ID asset_id;
} INPUT_SPEC;

static u8* read_file_all(const char* path, u64* out_size) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        return 0;
    }
    u8* buf = malloc((size_t)sz + 1U);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t got = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    buf[got] = '\0';
    *out_size = (u64)got;
    return buf;
}

static b8 write_file_all(const char* path, const char* data, u64 len) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    size_t wrote = len > 0 ? fwrite(data, 1, (size_t)len, f) : 0;
    fclose(f);
    return wrote == (size_t)len;
}

static b8 parse_input_spec(const char* raw, INPUT_SPEC* out) {
    memset(out, 0, sizeof(*out));
    const char* eq = strchr(raw, '=');
    static char path_bufs[128][512];
    static u32 next_buf = 0;
    if (!eq) {
        out->path = raw;
        snprintf(out->source_path, sizeof(out->source_path), "%s", raw);
        yscript_transpile_make_symbol(raw, out->symbol);
        return true;
    }
    if (next_buf >= 128) return false;
    char* pbuf = path_bufs[next_buf++];
    size_t plen = (size_t)(eq - raw);
    if (plen >= 512) plen = 511;
    memcpy(pbuf, raw, plen);
    pbuf[plen] = '\0';
    out->path = pbuf;
    snprintf(out->source_path, sizeof(out->source_path), "%s", pbuf);

    const char* rest = eq + 1;
    const char* colon = strchr(rest, ':');
    char id_str[64];
    if (colon) {
        size_t ilen = (size_t)(colon - rest);
        if (ilen >= sizeof(id_str)) ilen = sizeof(id_str) - 1;
        memcpy(id_str, rest, ilen);
        id_str[ilen] = '\0';
        yscript_transpile_make_symbol(colon + 1, out->symbol);
    } else {
        snprintf(id_str, sizeof(id_str), "%s", rest);
        yscript_transpile_make_symbol(pbuf, out->symbol);
    }
    if (id_str[0] && !asset_id_from_string(id_str, &out->asset_id)) {
        fprintf(stderr, "script_transpiler: invalid UUID '%s'\n", id_str);
        return false;
    }
    return true;
}

int main(int argc, char** argv) {
    E_YSCRIPT_TRANSPILE_LANG lang = YSCRIPT_TRANSPILE_C99;
    const char* out_file = 0;
    const char* out_dir = 0;
    const char* bundle_out = 0;
    b8 emit_lines = true;
    INPUT_SPEC inputs[128];
    u32 input_count = 0;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (strcmp(a, "--lang=c") == 0 || strcmp(a, "--lang=c99") == 0) {
            lang = YSCRIPT_TRANSPILE_C99;
        } else if (strcmp(a, "--lang=zig") == 0) {
            lang = YSCRIPT_TRANSPILE_ZIG;
        } else if (strncmp(a, "--out=", 6) == 0) {
            out_file = a + 6;
        } else if (strncmp(a, "--out-dir=", 10) == 0) {
            out_dir = a + 10;
        } else if (strncmp(a, "--bundle-out=", 13) == 0) {
            bundle_out = a + 13;
        } else if (strcmp(a, "--no-line-directives") == 0) {
            emit_lines = false;
        } else if (strcmp(a, "--input") == 0 && i + 1 < argc) {
            if (input_count >= 128) {
                fprintf(stderr, "script_transpiler: too many inputs\n");
                return 1;
            }
            if (!parse_input_spec(argv[++i], &inputs[input_count++])) return 1;
        } else {
            fprintf(stderr, "script_transpiler: unknown argument '%s'\n", a);
            return 2;
        }
    }

    if (input_count == 0) {
        fprintf(stderr, "script_transpiler: no --input files specified\n");
        return 2;
    }

    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    ALLOCATOR alloc = allocator_heap(MEMORY_TAG_GAME);
    const char* ext = (lang == YSCRIPT_TRANSPILE_ZIG) ? ".zig" : ".c";

    YSCRIPT_AOT_BUNDLE_ENTRY bundle_entries[128];
    const char* zig_imports[128];
    char zig_import_bufs[128][128];
    int rc = 0;

    for (u32 i = 0; i < input_count; ++i) {
        u64 src_len = 0;
        u8* src = read_file_all(inputs[i].path, &src_len);
        if (!src) {
            fprintf(stderr, "script_transpiler: failed to read '%s'\n", inputs[i].path);
            rc = 1;
            break;
        }
        YSCRIPT_TRANSPILE_OPTIONS opts = {
            .lang = lang,
            .source_path = inputs[i].source_path,
            .symbol_prefix = inputs[i].symbol,
            .asset_id = inputs[i].asset_id,
            .emit_line_directives = emit_lines,
            .optimize_ir = true,
        };
        u64 out_len = 0;
        char err[256] = {0};
        char* emitted = yscript_transpile_source((const char*)src, src_len, &opts, &alloc, &out_len, err, sizeof(err));
        free(src);
        if (!emitted) {
            fprintf(stderr, "script_transpiler: '%s': %s\n", inputs[i].path, err[0] ? err : "transpile failed");
            rc = 1;
            break;
        }

        char dst[1024];
        if (out_file && input_count == 1) {
            snprintf(dst, sizeof(dst), "%s", out_file);
        } else if (out_dir) {
            snprintf(dst, sizeof(dst), "%s/%s%s", out_dir, inputs[i].symbol, ext);
        } else {
            snprintf(dst, sizeof(dst), "%s%s", inputs[i].symbol, ext);
        }
        if (!write_file_all(dst, emitted, out_len)) {
            fprintf(stderr, "script_transpiler: failed to write '%s'\n", dst);
            allocator_free(&alloc, emitted, out_len + 1U);
            rc = 1;
            break;
        }
        allocator_free(&alloc, emitted, out_len + 1U);

        bundle_entries[i] = (YSCRIPT_AOT_BUNDLE_ENTRY){
            .asset_id = inputs[i].asset_id,
            .source_path = inputs[i].source_path,
            .symbol_prefix = inputs[i].symbol,
        };
        snprintf(zig_import_bufs[i], sizeof(zig_import_bufs[i]), "%s.zig", inputs[i].symbol);
        zig_imports[i] = zig_import_bufs[i];
    }

    if (rc == 0 && bundle_out) {
        u64 blen = 0;
        char err[256] = {0};
        char* bundle_src = yscript_aot_emit_bundle(lang, bundle_entries, lang == YSCRIPT_TRANSPILE_ZIG ? zig_imports : 0, input_count, &alloc, &blen, err, sizeof(err));
        if (!bundle_src) {
            fprintf(stderr, "script_transpiler: bundle failed: %s\n", err);
            rc = 1;
        } else {
            if (!write_file_all(bundle_out, bundle_src, blen)) {
                fprintf(stderr, "script_transpiler: failed to write bundle '%s'\n", bundle_out);
                rc = 1;
            }
            allocator_free(&alloc, bundle_src, blen + 1U);
        }
    }

    memory_system_shutdown(0);
    return rc;
}
