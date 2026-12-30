#include "mod_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/uuid.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <io/vfs_pak.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scripting/script_components.h>
#include <scripting/script_wasm.h>
#include <scripting/yhost_api.h>
#include <scripting/ymod_loader.h>
#include <scripting/yscript_backend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
static unsigned long test_get_pid(void) { return (unsigned long)GetCurrentProcessId(); }
#else
#include <unistd.h>
static unsigned long test_get_pid(void) { return (unsigned long)getpid(); }
#endif

#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)
extern const u8 g_wasm_sample_c_spinner[];
extern const u64 g_wasm_sample_c_spinner_size;
extern const u8 g_wasm_fixture_hostile[];
extern const u64 g_wasm_fixture_hostile_size;
#endif

// ---- Self-contained in-memory .ypak builder ----

typedef struct MOD_PAK_ITEM {
    const char* rel_path;
    const u8* data;
    u64 size;
    ASSET_ID id;
    b8 compress;
} MOD_PAK_ITEM;

static int cmp_pak_items(const void* a, const void* b) {
    return strcmp(((const MOD_PAK_ITEM*)a)->rel_path, ((const MOD_PAK_ITEM*)b)->rel_path);
}

static int cmp_id_entries(const void* a, const void* b) {
    const YPAK_ID_ENTRY* ea = (const YPAK_ID_ENTRY*)a;
    const YPAK_ID_ENTRY* eb = (const YPAK_ID_ENTRY*)b;
    if (ea->id.hi != eb->id.hi) return ea->id.hi < eb->id.hi ? -1 : 1;
    if (ea->id.lo != eb->id.lo) return ea->id.lo < eb->id.lo ? -1 : 1;
    return 0;
}

static u8* build_mod_pak(MOD_PAK_ITEM* items, u32 count, u64* out_size) {
    if (count > 1U) qsort(items, count, sizeof(MOD_PAK_ITEM), cmp_pak_items);
    char* strings = darray_create(char);
    const char nul = 0;
    darray_push(strings, nul);

    YPAK_ENTRY* entries = yallocate_aligned(sizeof(YPAK_ENTRY) * (count ? count : 1U), 8, MEMORY_TAG_RESOURCE);
    YPAK_ID_ENTRY* ids = darray_create(YPAK_ID_ENTRY);
    u8* payloads = darray_create(u8);

    for (u32 i = 0; i < count; ++i) {
        const u32 po = (u32)darray_length(strings);
        for (const char* c = items[i].rel_path;; ++c) {
            darray_push(strings, *c);
            if (!*c) break;
        }
        const u32 crc = ypak_crc32(items[i].data, items[i].size);
        u32 comp = YPAK_COMPRESS_NONE;
        const u8* src = items[i].data;
        u64 stored = items[i].size;
        u8* cbuf = 0;
        if (items[i].compress && items[i].size > 0) {
            const u64 bound = ypak_lz4_compress_bound(items[i].size);
            cbuf = yallocate(bound, MEMORY_TAG_RESOURCE);
            u64 csize = 0;
            if (cbuf && ypak_lz4_compress(items[i].data, items[i].size, cbuf, bound, &csize) && csize < items[i].size) {
                comp = YPAK_COMPRESS_LZ4;
                src = cbuf;
                stored = csize;
            }
        }
        const u8 zero = 0;
        while (darray_length(payloads) % 16 != 0) darray_push(payloads, zero);
        const u64 off = darray_length(payloads);
        for (u64 b = 0; b < stored; ++b) darray_push(payloads, src[b]);
        entries[i] = (YPAK_ENTRY){
            .id = items[i].id,
            .path_offset = po,
            .asset_type = ASSET_TYPE_NONE,
            .data_offset = off,
            .stored_size = stored,
            .uncompressed_size = items[i].size,
            .compression = comp,
            .crc32 = crc,
        };
        if (asset_id_is_valid(items[i].id)) {
            const YPAK_ID_ENTRY ide = {.id = items[i].id, .entry_index = i, .source_entry_index = YPAK_NONE_INDEX};
            darray_push(ids, ide);
        }
        yfree(cbuf);
    }

    const u32 id_count = (u32)darray_length(ids);
    if (id_count > 1U) qsort(ids, id_count, sizeof(YPAK_ID_ENTRY), cmp_id_entries);

    const u64 strings_sz = darray_length(strings);
    const u64 entries_sz = sizeof(YPAK_ENTRY) * count;
    const u64 ids_sz = sizeof(YPAK_ID_ENTRY) * id_count;
    const u64 payload_sz = darray_length(payloads);

    const u64 entries_off = sizeof(YPAK_HEADER);
    const u64 ids_off = entries_off + entries_sz;
    const u64 strings_off = ids_off + ids_sz;
    const u64 data_base = (strings_off + strings_sz + 15ULL) & ~15ULL;
    const u64 total = data_base + payload_sz;
    for (u32 i = 0; i < count; ++i) entries[i].data_offset += data_base;

    YPAK_HEADER h = {
        .magic = YPAK_MAGIC,
        .version = YPAK_VERSION,
        .target = ASSET_TARGET_PC,
        .entry_count = count,
        .id_entry_count = id_count,
        .entries_offset = entries_off,
        .id_table_offset = ids_off,
        .strings_offset = strings_off,
        .strings_size = strings_sz,
        .total_file_size = total,
    };
    u8* buf = yallocate_aligned(total, 16, MEMORY_TAG_RESOURCE);
    if (buf) {
        memcpy(buf, &h, sizeof(h));
        if (entries_sz) memcpy(buf + entries_off, entries, (size_t)entries_sz);
        if (ids_sz) memcpy(buf + ids_off, ids, (size_t)ids_sz);
        memcpy(buf + strings_off, strings, (size_t)strings_sz);
        if (payload_sz) memcpy(buf + data_base, payloads, (size_t)payload_sz);
    }

    yfree(entries);
    darray_destroy(ids);
    darray_destroy(strings);
    darray_destroy(payloads);
    *out_size = total;
    return buf;
}

static u8* build_manifest_only_pak(const char* manifest_text, u64* out_size) {
    MOD_PAK_ITEM items[1] = {
        {"mod.yproj", (const u8*)manifest_text, strlen(manifest_text), ASSET_ID_NONE, false},
    };
    return build_mod_pak(items, 1U, out_size);
}

// ---- Mock backend (used for capability tests and non-WASM builds) ----

typedef struct MOCK_MOD_STATE {
    u64 caps;
    u64 mem_cap;
    u64 fuel;
    u32 update_calls;
} MOCK_MOD_STATE;

static E_YSCRIPT_STATUS mock_load(void* ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    (void)ctx;
    MOCK_MOD_STATE* st = yallocate_aligned(sizeof(MOCK_MOD_STATE), 8, MEMORY_TAG_GAME);
    if (!st) return YSCRIPT_ERR_NO_MEMORY;
    *st = (MOCK_MOD_STATE){
        .caps = desc->capabilities,
        .mem_cap = desc->memory_cap_bytes,
        .fuel = desc->tick_fuel_budget,
    };
    *out_module = st;
    return YSCRIPT_OK;
}
static void mock_unload(void* ctx, void* module) {
    (void)ctx;
    yfree(module);
}
static E_YSCRIPT_STATUS mock_create_inst(void* ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    (void)ctx;
    (void)entity;
    *out_instance = module;
    return YSCRIPT_OK;
}
static void mock_destroy_inst(void* ctx, void* module, void* instance) {
    (void)ctx;
    (void)module;
    (void)instance;
}
static E_YSCRIPT_STATUS mock_call(void* ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    (void)ctx;
    (void)instance;
    MOCK_MOD_STATE* st = (MOCK_MOD_STATE*)module;
    if (hook == YSCRIPT_LIFECYCLE_ON_UPDATE) {
        ++st->update_calls;
        if (args) (void)yhost_translate(args->world, args->entity, (Vector3){{{1.0f, 0.0f, 0.0f}}});
    }
    return YSCRIPT_OK;
}

static const SCRIPT_BACKEND g_mock_backend = {
    .api_version = YSCRIPT_API_VERSION,
    .name = "mock_mod",
    .load_module = mock_load,
    .unload_module = mock_unload,
    .create_instance = mock_create_inst,
    .destroy_instance = mock_destroy_inst,
    .call_lifecycle = mock_call,
};

// ---- Test 1: Manifest parsing & validation ----

static u8 test_mod_manifest_parse_and_validation(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* valid_text =
        "!version = 1\n"
        "id = \"b81f3a2c-4d5e-4f6a-8b9c-0d1e2f3a4b5c\"\n"
        "name = \"AwesomeMod\"\n"
        "author = \"Modder\"\n"
        "description = \"Test mod manifest\"\n"
        "version = \"1.2.3\"\n"
        "engine_version = \"0.1.0\"\n"
        "priority = 5\n"
        "\n"
        "[entry]\n"
        "backend = \"wasm\"\n"
        "script = \"scripts/main.wasm\"\n"
        "\n"
        "[dependencies]\n"
        "11111111-2222-3333-4444-555555555555 = \">=1.0.0\"\n"
        "helper_mod = { version = \"^2.1.0\", optional = true }\n"
        "\n"
        "[capabilities]\n"
        "world_read = true\n"
        "assets_override = true\n"
        "audio_play = true\n"
        "fs_user_read = false\n"
        "net_http = false\n"
        "unknown_future_cap = true\n"
        "\n"
        "[limits]\n"
        "memory_mib = 16\n"
        "tick_fuel = 250000\n";

    YMOD_MANIFEST m;
    char err[YMOD_ERROR_MSG_MAX] = {0};
    expect_should_be(YMOD_OK, ymod_manifest_parse_text(valid_text, strlen(valid_text), "mod.yproj", &m, err, sizeof(err)));
    ASSET_ID expected_id = ASSET_ID_NONE;
    expect_to_be_true(asset_id_from_string("b81f3a2c-4d5e-4f6a-8b9c-0d1e2f3a4b5c", &expected_id));
    expect_to_be_true(asset_id_equal(m.id, expected_id));
    expect_should_be(0, strcmp(m.name, "AwesomeMod"));
    expect_should_be(0, strcmp(m.author, "Modder"));
    expect_should_be(0, strcmp(m.version_string, "1.2.3"));
    expect_should_be(1U, m.version.major);
    expect_should_be(2U, m.version.minor);
    expect_should_be(3U, m.version.patch);
    expect_should_be(5, m.priority);
    expect_should_be(0, strcmp(m.entry_script, "scripts/main.wasm"));
    expect_should_be(0, strcmp(m.entry_backend, "wasm"));
    expect_should_be(2U, m.dependency_count);
    expect_should_be(YSCRIPT_CAP_WORLD_READ | YSCRIPT_CAP_ASSETS_OVERRIDE | YSCRIPT_CAP_AUDIO_PLAY, m.requested_capabilities);
    expect_should_be(16ULL, m.memory_mib);
    expect_should_be(250000ULL, m.tick_fuel);

    // Omitted capabilities default to 0 (least privilege).
    const char* minimal_text =
        "!version = 1\n"
        "id = \"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee\"\n"
        "name = \"Minimal\"\n"
        "version = \"0.1.0\"\n";
    expect_should_be(YMOD_OK, ymod_manifest_parse_text(minimal_text, strlen(minimal_text), "mod.yproj", &m, err, sizeof(err)));
    expect_should_be(YSCRIPT_CAP_NONE, m.requested_capabilities);
    expect_should_be(0U, m.dependency_count);

    // Invalid ytext / missing UUID / invalid SemVer.
    const char* bad_syntax = "this is not ytext";
    expect_should_be(YMOD_ERR_PARSE_FAILED, ymod_manifest_parse_text(bad_syntax, strlen(bad_syntax), "bad.yproj", &m, err, sizeof(err)));
    const char* bad_uuid = "!version = 1\nid = \"not-a-uuid\"\nname = \"Bad\"\nversion = \"1.0.0\"\n";
    expect_should_be(YMOD_ERR_PARSE_FAILED, ymod_manifest_parse_text(bad_uuid, strlen(bad_uuid), "bad.yproj", &m, err, sizeof(err)));
    const char* bad_ver = "!version = 1\nid = \"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeee01\"\nname = \"Bad\"\nversion = \"1.2\"\n";
    expect_should_be(YMOD_ERR_PARSE_FAILED, ymod_manifest_parse_text(bad_ver, strlen(bad_ver), "bad.yproj", &m, err, sizeof(err)));

    // Unsafe entry.script paths rejected.
    const char* unsafe_paths[] = {
        "../escape.wasm",
        "scripts/../../escape.wasm",
        "/etc/passwd",
        "C:/evil.wasm",
        "user://save.bin",
        "scripts\\evil.wasm",
        "./main.wasm",
        "scripts//main.wasm",
        "scripts/",
    };
    for (u32 i = 0; i < (u32)(sizeof(unsafe_paths) / sizeof(unsafe_paths[0])); ++i) {
        expect_to_be_false(ymod_rel_path_is_safe(unsafe_paths[i]));
        char escaped[128];
        u32 ep = 0;
        for (const char* p = unsafe_paths[i]; *p && ep + 2U < sizeof(escaped); ++p) {
            if (*p == '\\') escaped[ep++] = '\\';
            escaped[ep++] = *p;
        }
        escaped[ep] = 0;
        char buf[256];
        int n = snprintf(buf, sizeof(buf),
                         "!version = 1\nid = \"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeee02\"\nname = \"Evil\"\nversion = \"1.0.0\"\n[entry]\nscript = \"%s\"\n",
                         escaped);
        expect_should_be(YMOD_ERR_UNSAFE_PATH, ymod_manifest_parse_text(buf, (u64)n, "evil.yproj", &m, err, sizeof(err)));
    }
    expect_to_be_true(ymod_rel_path_is_safe("scripts/main.wasm"));
    expect_to_be_true(ymod_rel_path_is_safe("mod.wasm"));

    // SemVer constraint checks.
    YSEMVER v = {0};
    expect_to_be_true(ysemver_parse("1.2.3", &v));
    expect_to_be_true(ymod_version_satisfies(&v, ""));
    expect_to_be_true(ymod_version_satisfies(&v, "*"));
    expect_to_be_true(ymod_version_satisfies(&v, "1.2.3"));
    expect_to_be_true(ymod_version_satisfies(&v, "=1.2.3"));
    expect_to_be_true(ymod_version_satisfies(&v, "==1.2.3"));
    expect_to_be_true(ymod_version_satisfies(&v, ">=1.2.0"));
    expect_to_be_false(ymod_version_satisfies(&v, ">=1.2.4"));
    expect_to_be_true(ymod_version_satisfies(&v, ">1.2.2"));
    expect_to_be_false(ymod_version_satisfies(&v, ">1.2.3"));
    expect_to_be_true(ymod_version_satisfies(&v, "<=1.2.3"));
    expect_to_be_false(ymod_version_satisfies(&v, "<1.2.3"));
    expect_to_be_true(ymod_version_satisfies(&v, "^1.0.0"));
    expect_to_be_false(ymod_version_satisfies(&v, "^2.0.0"));
    YSEMVER v02 = {0};
    expect_to_be_true(ysemver_parse("0.2.5", &v02));
    expect_to_be_true(ymod_version_satisfies(&v02, "^0.2.0"));
    expect_to_be_false(ymod_version_satisfies(&v02, "^0.3.0"));
    expect_to_be_false(ymod_version_satisfies(&v02, "^0.1.0"));

    // Newer engine_version rejected on stage.
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);
    const char* future_text =
        "!version = 1\n"
        "id = \"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeee99\"\n"
        "name = \"FutureMod\"\n"
        "version = \"1.0.0\"\n"
        "engine_version = \"99.0.0\"\n";
    u64 pak_sz = 0;
    u8* pak = build_manifest_only_pak(future_text, &pak_sz);
    expect_should_be(YMOD_ERR_VERSION_MISMATCH, ymod_loader_stage_pak_memory(loader, "future", pak, pak_sz, 0));
    yfree(pak);
    ymod_loader_destroy(loader);
    yscript_runtime_destroy(rt);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_manifest_parse_and_validation"));
    return true;
}

// ---- Test 2: Dependency topo sort, optional/missing/version, cycles, duplicate IDs ----

static u8 test_mod_dependency_topo_sort_and_cycles(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);

    // Diamond DAG: D -> B, C; B -> A; C -> A (staged in reverse order).
    const char* mod_a = "!version = 1\nid = \"00000000-0000-0000-0000-000000000001\"\nname = \"ModA\"\nversion = \"1.0.0\"\n";
    const char* mod_b = "!version = 1\nid = \"00000000-0000-0000-0000-000000000002\"\nname = \"ModB\"\nversion = \"1.0.0\"\npriority = 2\n[dependencies]\n00000000-0000-0000-0000-000000000001 = \">=1.0.0\"\n";
    const char* mod_c = "!version = 1\nid = \"00000000-0000-0000-0000-000000000003\"\nname = \"ModC\"\nversion = \"1.0.0\"\npriority = 1\n[dependencies]\n00000000-0000-0000-0000-000000000001 = \"^1.0.0\"\nmissing_opt = { version = \">=1.0.0\", optional = true }\n";
    const char* mod_d = "!version = 1\nid = \"00000000-0000-0000-0000-000000000004\"\nname = \"ModD\"\nversion = \"1.0.0\"\n[dependencies]\nModB = \"1.0.0\"\nModC = \"1.0.0\"\n";

    const char* texts[4] = {mod_d, mod_b, mod_c, mod_a};
    ASSET_ID ids[4];
    for (u32 i = 0; i < 4U; ++i) {
        u64 sz = 0;
        u8* p = build_manifest_only_pak(texts[i], &sz);
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "m", p, sz, &ids[i]));
        yfree(p);
    }
    // Duplicate ID rejected.
    {
        u64 sz = 0;
        u8* p = build_manifest_only_pak(mod_a, &sz);
        expect_should_be(YMOD_ERR_DUPLICATE_ID, ymod_loader_stage_pak_memory(loader, "dup", p, sz, 0));
        yfree(p);
    }

    expect_should_be(YMOD_OK, ymod_loader_resolve_order(loader));
    ASSET_ID order[4];
    expect_should_be(4U, ymod_loader_get_order(loader, order, 4U));
    // Deterministic: A first, then C (priority 1) before B (priority 2), then D.
    expect_to_be_true(asset_id_equal(order[0], ids[3]));  // A
    expect_to_be_true(asset_id_equal(order[1], ids[2]));  // C
    expect_to_be_true(asset_id_equal(order[2], ids[1]));  // B
    expect_to_be_true(asset_id_equal(order[3], ids[0]));  // D
    ymod_loader_destroy(loader);

    // Missing required dependency.
    loader = ymod_loader_create(rt, 0);
    {
        const char* miss = "!version = 1\nid = \"00000000-0000-0000-0000-000000000010\"\nname = \"NeedBase\"\nversion = \"1.0.0\"\n[dependencies]\nNoSuchMod = \">=1.0.0\"\n";
        u64 sz = 0;
        u8* p = build_manifest_only_pak(miss, &sz);
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "miss", p, sz, 0));
        yfree(p);
        expect_should_be(YMOD_ERR_MISSING_DEPENDENCY, ymod_loader_resolve_order(loader));
    }
    ymod_loader_destroy(loader);

    // Optional dependency version mismatch.
    loader = ymod_loader_create(rt, 0);
    {
        const char* opt_bad = "!version = 1\nid = \"00000000-0000-0000-0000-000000000011\"\nname = \"OptBad\"\nversion = \"1.0.0\"\n[dependencies]\nModA = { version = \">=2.0.0\", optional = true }\n";
        u64 sz1 = 0, sz2 = 0;
        u8* p1 = build_manifest_only_pak(mod_a, &sz1);
        u8* p2 = build_manifest_only_pak(opt_bad, &sz2);
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "a", p1, sz1, 0));
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "opt", p2, sz2, 0));
        yfree(p1);
        yfree(p2);
        expect_should_be(YMOD_ERR_VERSION_MISMATCH, ymod_loader_resolve_order(loader));
    }
    ymod_loader_destroy(loader);

    // Self-cycle.
    loader = ymod_loader_create(rt, 0);
    {
        const char* self = "!version = 1\nid = \"00000000-0000-0000-0000-000000000012\"\nname = \"Self\"\nversion = \"1.0.0\"\n[dependencies]\nSelf = \"*\"\n";
        u64 sz = 0;
        u8* p = build_manifest_only_pak(self, &sz);
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "self", p, sz, 0));
        yfree(p);
        expect_should_be(YMOD_ERR_DEPENDENCY_CYCLE, ymod_loader_resolve_order(loader));
    }
    ymod_loader_destroy(loader);

    // 2-cycle & 3-cycle.
    loader = ymod_loader_create(rt, 0);
    {
        const char* c1 = "!version = 1\nid = \"00000000-0000-0000-0000-000000000021\"\nname = \"C1\"\nversion = \"1.0.0\"\n[dependencies]\nC2 = \"*\"\n";
        const char* c2 = "!version = 1\nid = \"00000000-0000-0000-0000-000000000022\"\nname = \"C2\"\nversion = \"1.0.0\"\n[dependencies]\nC1 = \"*\"\n";
        u64 s1 = 0, s2 = 0;
        u8* p1 = build_manifest_only_pak(c1, &s1);
        u8* p2 = build_manifest_only_pak(c2, &s2);
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "c1", p1, s1, 0));
        expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "c2", p2, s2, 0));
        yfree(p1);
        yfree(p2);
        expect_should_be(YMOD_ERR_DEPENDENCY_CYCLE, ymod_loader_resolve_order(loader));
    }
    ymod_loader_destroy(loader);

    loader = ymod_loader_create(rt, 0);
    {
        const char* x1 = "!version = 1\nid = \"00000000-0000-0000-0000-000000000031\"\nname = \"X1\"\nversion = \"1.0.0\"\n[dependencies]\nX2 = \"*\"\n";
        const char* x2 = "!version = 1\nid = \"00000000-0000-0000-0000-000000000032\"\nname = \"X2\"\nversion = \"1.0.0\"\n[dependencies]\nX3 = \"*\"\n";
        const char* x3 = "!version = 1\nid = \"00000000-0000-0000-0000-000000000033\"\nname = \"X3\"\nversion = \"1.0.0\"\n[dependencies]\nX1 = \"*\"\n";
        const char* xs[3] = {x1, x2, x3};
        for (u32 i = 0; i < 3U; ++i) {
            u64 s = 0;
            u8* p = build_manifest_only_pak(xs[i], &s);
            expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "x", p, s, 0));
            yfree(p);
        }
        expect_should_be(YMOD_ERR_DEPENDENCY_CYCLE, ymod_loader_resolve_order(loader));
    }
    ymod_loader_destroy(loader);
    yscript_runtime_destroy(rt);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_dependency_topo_sort_and_cycles"));
    return true;
}

// ---- Test 3: .ypak overlay override by ASSET_ID, read-only VFS & unload restore ----

static u8 test_mod_ypak_overlay_and_unload_restore(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const ASSET_ID id_a = {0x1001ULL, 0xAAAAULL};
    const ASSET_ID id_b = {0x1002ULL, 0xBBBBULL};
    const char* base_a = "BASE_A";
    const char* base_b = "BASE_B";
    const char* mod1_a = "MOD1_A";
    const char* mod1_b = "MOD1_B_NEWPATH";
    const char* mod2_a = "MOD2_A_TOP";

    MOD_PAK_ITEM base_items[2] = {
        {"data/a.txt", (const u8*)base_a, strlen(base_a), id_a, false},
        {"data/b.txt", (const u8*)base_b, strlen(base_b), id_b, false},
    };
    u64 base_sz = 0;
    u8* base_pak_bytes = build_mod_pak(base_items, 2U, &base_sz);
    VFS_PAK* base_pak = vfs_pak_mount_memory("res", base_pak_bytes, base_sz, false, 0);
    expect_to_be_true(base_pak != 0);

    const char* m1_text =
        "!version = 1\n"
        "id = \"10000000-0000-0000-0000-000000000001\"\n"
        "name = \"AssetMod1\"\n"
        "version = \"1.0.0\"\n"
        "[capabilities]\n"
        "assets_override = true\n";
    MOD_PAK_ITEM m1_items[3] = {
        {"mod.yproj", (const u8*)m1_text, strlen(m1_text), ASSET_ID_NONE, false},
        {"data/a.txt", (const u8*)mod1_a, strlen(mod1_a), id_a, false},
        {"alt/b_override.txt", (const u8*)mod1_b, strlen(mod1_b), id_b, false},
    };
    u64 m1_sz = 0;
    u8* m1_bytes = build_mod_pak(m1_items, 3U, &m1_sz);

    const char* m2_text =
        "!version = 1\n"
        "id = \"10000000-0000-0000-0000-000000000002\"\n"
        "name = \"AssetMod2\"\n"
        "version = \"1.0.0\"\n"
        "[dependencies]\n"
        "AssetMod1 = \">=1.0.0\"\n"
        "[capabilities]\n"
        "assets_override = true\n";
    MOD_PAK_ITEM m2_items[2] = {
        {"mod.yproj", (const u8*)m2_text, strlen(m2_text), ASSET_ID_NONE, false},
        {"data/a.txt", (const u8*)mod2_a, strlen(mod2_a), id_a, false},
    };
    u64 m2_sz = 0;
    u8* m2_bytes = build_mod_pak(m2_items, 2U, &m2_sz);

    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);

    ASSET_ID m1_id = ASSET_ID_NONE, m2_id = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "m2", m2_bytes, m2_sz, &m2_id));
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "m1", m1_bytes, m1_sz, &m1_id));
    yfree(m1_bytes);
    yfree(m2_bytes);

    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));

    // Verify ASSET_ID A resolves to Mod 2, B resolves to Mod 1's new path.
    char resolved[VFS_PATH_MAX];
    char read_buf[64];
    u64 read_sz = 0;
    expect_to_be_true(yhost_asset_resolve_id(wh, id_a, resolved, sizeof(resolved)));
    expect_should_be(0, strcmp(resolved, "res://data/a.txt"));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(mod2_a), read_sz);
    expect_should_be(0, memcmp(read_buf, mod2_a, (size_t)read_sz));

    expect_to_be_true(yhost_asset_resolve_id(wh, id_b, resolved, sizeof(resolved)));
    expect_should_be(0, strcmp(resolved, "res://alt/b_override.txt"));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(mod1_b), read_sz);
    expect_should_be(0, memcmp(read_buf, mod1_b, (size_t)read_sz));

    // Read-only / path-escape checks.
    expect_to_be_false(yhost_vfs_path_is_safe("res://../secret.txt", false));
    expect_to_be_false(yhost_vfs_path_is_safe("user://save.dat", false));
    expect_to_be_false(yhost_vfs_path_is_safe("/etc/passwd", false));
    expect_to_be_false(yhost_vfs_path_is_safe("res://data\\a.txt", false));
    expect_to_be_false(yhost_asset_read(wh, "res://../secret.txt", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(YSCRIPT_ERR_INVALID_ARG, yhost_last_error(wh));
    FILE_HANDLE fh = {0};
    expect_to_be_false(filesystem_open("res://data/a.txt", FILE_MODE_WRITE, true, &fh));

    // Cannot unload Mod 1 while Mod 2 depends on it.
    expect_should_be(YMOD_ERR_HAS_DEPENDENTS, ymod_loader_unload(loader, m1_id, false));

    // Unload Mod 2 -> restores Mod 1 for ASSET_ID A.
    expect_should_be(YMOD_OK, ymod_loader_unload(loader, m2_id, false));
    expect_to_be_true(yhost_asset_resolve_id(wh, id_a, resolved, sizeof(resolved)));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(mod1_a), read_sz);
    expect_should_be(0, memcmp(read_buf, mod1_a, (size_t)read_sz));

    // Unload Mod 1 -> restores base for both A and B.
    expect_should_be(YMOD_OK, ymod_loader_unload(loader, m1_id, false));
    expect_to_be_true(yhost_asset_resolve_id(wh, id_a, resolved, sizeof(resolved)));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(base_a), read_sz);
    expect_should_be(0, memcmp(read_buf, base_a, (size_t)read_sz));
    expect_to_be_true(yhost_asset_resolve_id(wh, id_b, resolved, sizeof(resolved)));
    expect_should_be(0, strcmp(resolved, "res://data/b.txt"));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(base_b), read_sz);
    expect_should_be(0, memcmp(read_buf, base_b, (size_t)read_sz));

    // Reload both and verify cascade unload restores base in one call.
    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));
    expect_should_be(YMOD_OK, ymod_loader_unload(loader, m1_id, true));
    YMOD_INFO info1, info2;
    expect_to_be_true(ymod_loader_find(loader, m1_id, &info1));
    expect_to_be_true(ymod_loader_find(loader, m2_id, &info2));
    expect_should_be(YMOD_STATE_STAGED, info1.state);
    expect_should_be(YMOD_STATE_STAGED, info2.state);
    expect_to_be_true(yhost_asset_resolve_id(wh, id_a, resolved, sizeof(resolved)));
    expect_to_be_true(yhost_asset_read(wh, resolved, read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(0, memcmp(read_buf, base_a, (size_t)read_sz));

    ymod_loader_destroy(loader);
    yhost_world_unregister(wh);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    vfs_pak_unmount(base_pak);
    yfree(base_pak_bytes);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_ypak_overlay_and_unload_restore"));
    return true;
}

// ---- Test 4: Capability gates, dangerous cap stripping, limit clamping ----

typedef struct FAKE_IO_STATE {
    char saved[128];
    u64 saved_len;
    u32 read_calls;
    u32 write_calls;
    u32 http_calls;
} FAKE_IO_STATE;

static b8 fake_user_read(void* ctx, const char* rel_path, void* out_buf, u64 buf_cap, u64* out_size) {
    (void)rel_path;
    FAKE_IO_STATE* s = (FAKE_IO_STATE*)ctx;
    ++s->read_calls;
    if (out_size) *out_size = s->saved_len;
    if (s->saved_len > buf_cap) return false;
    if (s->saved_len) memcpy(out_buf, s->saved, (size_t)s->saved_len);
    return true;
}

static b8 fake_user_write(void* ctx, const char* rel_path, const void* data, u64 size) {
    (void)rel_path;
    FAKE_IO_STATE* s = (FAKE_IO_STATE*)ctx;
    ++s->write_calls;
    if (size > sizeof(s->saved)) return false;
    if (size) memcpy(s->saved, data, (size_t)size);
    s->saved_len = size;
    return true;
}

static b8 fake_http_get(void* ctx, const char* url, void* out_buf, u64 buf_cap, u64* out_size) {
    (void)url;
    FAKE_IO_STATE* s = (FAKE_IO_STATE*)ctx;
    ++s->http_calls;
    const char* body = "HTTP_OK";
    u64 len = strlen(body);
    if (out_size) *out_size = len;
    if (len > buf_cap) return false;
    memcpy(out_buf, body, (size_t)len);
    return true;
}

static u64 approve_all_cb(void* user, const YMOD_MANIFEST* m, u64 req, u64 def_allowed) {
    (void)user;
    (void)m;
    (void)def_allowed;
    return req;
}

static u8 test_mod_capabilities_and_dangerous_gates(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const ASSET_ID id_base = {0x2001ULL, 0xCCCCULL};
    const char* base_txt = "BASE_UNTOUCHED";
    const char* hijack_txt = "HIJACKED";
    MOD_PAK_ITEM base_items[1] = {
        {"data/cfg.txt", (const u8*)base_txt, strlen(base_txt), id_base, false},
    };
    u64 base_sz = 0;
    u8* base_bytes = build_mod_pak(base_items, 1U, &base_sz);
    VFS_PAK* base_pak = vfs_pak_mount_memory("res", base_bytes, base_sz, false, 0);
    expect_to_be_true(base_pak != 0);

    // Mod requests dangerous caps and huge limits, and does NOT request assets_override.
    const char* greedy_manifest =
        "!version = 1\n"
        "id = \"20000000-0000-0000-0000-000000000001\"\n"
        "name = \"GreedyMod\"\n"
        "version = \"1.0.0\"\n"
        "[capabilities]\n"
        "world_read = true\n"
        "fs_user_read = true\n"
        "fs_user_write = true\n"
        "net_http = true\n"
        "[limits]\n"
        "memory_mib = 512\n"
        "tick_fuel = 999999999\n";
    MOD_PAK_ITEM greedy_items[2] = {
        {"mod.yproj", (const u8*)greedy_manifest, strlen(greedy_manifest), ASSET_ID_NONE, false},
        {"data/cfg.txt", (const u8*)hijack_txt, strlen(hijack_txt), id_base, false},
    };
    u64 greedy_sz = 0;
    u8* greedy_bytes = build_mod_pak(greedy_items, 2U, &greedy_sz);

    FAKE_IO_STATE io_state = {0};
    const YHOST_FS_OPS fs_ops = {.user_read = fake_user_read, .user_write = fake_user_write};
    const YHOST_NET_OPS net_ops = {.http_get = fake_http_get};
    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .tree = tree,
        .fs_ops = &fs_ops,
        .fs_ops_ctx = &io_state,
        .net_ops = &net_ops,
        .net_ops_ctx = &io_state,
    });

    // Default policy strips all dangerous caps and clamps limits.
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);
    ASSET_ID gid = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "greedy", greedy_bytes, greedy_sz, &gid));
    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));

    YMOD_INFO info;
    expect_to_be_true(ymod_loader_find(loader, gid, &info));
    expect_should_be(YSCRIPT_CAP_WORLD_READ, info.granted_capabilities);
    expect_should_be(YMOD_CAP_DANGEROUS, info.denied_capabilities);
    expect_should_be(YMOD_DEFAULT_MAX_MEMORY_CAP, info.effective_memory_cap_bytes);
    expect_should_be(YMOD_DEFAULT_MAX_TICK_FUEL, info.effective_tick_fuel);
    expect_to_be_false(info.assets_mounted);

    // Base asset was NOT overridden.
    char read_buf[64];
    u64 read_sz = 0;
    expect_to_be_true(yhost_asset_read(wh, "res://data/cfg.txt", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(strlen(base_txt), read_sz);
    expect_should_be(0, memcmp(read_buf, base_txt, (size_t)read_sz));

    // Verify capability enforcement under granted capabilities.
    expect_should_be(YSCRIPT_OK, yhost_capability_push(wh, info.granted_capabilities));
    expect_to_be_false(yhost_fs_user_write(wh, "save.dat", "abc", 3U));
    expect_should_be(YSCRIPT_ERR_CAPABILITY_DENIED, yhost_last_error(wh));
    expect_to_be_false(yhost_fs_user_read(wh, "save.dat", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(YSCRIPT_ERR_CAPABILITY_DENIED, yhost_last_error(wh));
    expect_to_be_false(yhost_net_http_get(wh, "https://example.com", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(YSCRIPT_ERR_CAPABILITY_DENIED, yhost_last_error(wh));
    expect_to_be_false(entity_handle_is_valid(yhost_entity_spawn(wh, yname_hash("Bad"))));
    expect_should_be(YSCRIPT_ERR_CAPABILITY_DENIED, yhost_last_error(wh));
    expect_should_be(YSCRIPT_OK, yhost_capability_pop(wh));
    expect_should_be(0U, io_state.read_calls + io_state.write_calls + io_state.http_calls);
    ymod_loader_destroy(loader);

    // Explicit approval callback grants requested dangerous capabilities.
    YMOD_LOADER_CONFIG approve_cfg = {.approve_fn = approve_all_cb};
    loader = ymod_loader_create(rt, &approve_cfg);
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "greedy", greedy_bytes, greedy_sz, &gid));
    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));
    expect_to_be_true(ymod_loader_find(loader, gid, &info));
    expect_should_be(YSCRIPT_CAP_WORLD_READ | YMOD_CAP_DANGEROUS, info.granted_capabilities);
    expect_should_be(0ULL, info.denied_capabilities);

    expect_should_be(YSCRIPT_OK, yhost_capability_push(wh, info.granted_capabilities));
    expect_to_be_true(yhost_fs_user_write(wh, "saves/slot1.dat", "hello", 5U));
    expect_to_be_true(yhost_fs_user_read(wh, "saves/slot1.dat", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(5ULL, read_sz);
    expect_should_be(0, memcmp(read_buf, "hello", 5));
    expect_to_be_true(yhost_net_http_get(wh, "https://example.com/data", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(7ULL, read_sz);
    expect_should_be(0, memcmp(read_buf, "HTTP_OK", 7));
    // Path traversal and invalid URL schemes remain blocked even with full capability.
    expect_to_be_false(yhost_fs_user_write(wh, "../escape.dat", "x", 1U));
    expect_should_be(YSCRIPT_ERR_INVALID_ARG, yhost_last_error(wh));
    expect_to_be_false(yhost_fs_user_read(wh, "user://slot1.dat", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(YSCRIPT_ERR_INVALID_ARG, yhost_last_error(wh));
    expect_to_be_false(yhost_net_http_get(wh, "file:///etc/passwd", read_buf, sizeof(read_buf), &read_sz));
    expect_should_be(YSCRIPT_ERR_INVALID_ARG, yhost_last_error(wh));
    expect_should_be(YSCRIPT_OK, yhost_capability_pop(wh));

    char fmt[128];
    ymod_capabilities_format(YSCRIPT_CAP_NONE, fmt, sizeof(fmt));
    expect_should_be(0, strcmp(fmt, "none"));
    ymod_capabilities_format(YSCRIPT_CAP_WORLD_READ | YSCRIPT_CAP_NET_HTTP, fmt, sizeof(fmt));
    expect_to_be_true(strstr(fmt, "world_read") != 0 && strstr(fmt, "net_http") != 0);

    ymod_loader_destroy(loader);
    yfree(greedy_bytes);
    yhost_world_unregister(wh);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    vfs_pak_unmount(base_pak);
    yfree(base_bytes);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_capabilities_and_dangerous_gates"));
    return true;
}

// ---- Test 5: End-to-end asset-only mod + WASM (or mock) code mod + hostile sandbox ----

static u8 test_mod_wasm_code_and_asset_end_to_end(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const ASSET_ID tex_id = {0x3001ULL, 0xDDDDULL};
    const char* base_tex = "BASE_TEX";
    const char* mod_tex = "MOD_TEX_GLOW";
    MOD_PAK_ITEM base_items[1] = {
        {"textures/hero.txt", (const u8*)base_tex, strlen(base_tex), tex_id, false},
    };
    u64 base_sz = 0;
    u8* base_bytes = build_mod_pak(base_items, 1U, &base_sz);
    VFS_PAK* base_pak = vfs_pak_mount_memory("res", base_bytes, base_sz, false, 0);
    expect_to_be_true(base_pak != 0);

    SCENE_TREE* tree = scene_tree_create(0);
    COMPONENT_ID script_id = script_components_register(tree->world);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.tree = tree});
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);

    const char* asset_mod_text =
        "!version = 1\n"
        "id = \"30000000-0000-0000-0000-000000000001\"\n"
        "name = \"GlowTextures\"\n"
        "version = \"1.0.0\"\n"
        "[capabilities]\n"
        "assets_override = true\n";
    MOD_PAK_ITEM asset_items[2] = {
        {"mod.yproj", (const u8*)asset_mod_text, strlen(asset_mod_text), ASSET_ID_NONE, false},
        {"textures/hero.txt", (const u8*)mod_tex, strlen(mod_tex), tex_id, false},
    };
    u64 asset_pak_sz = 0;
    u8* asset_pak = build_mod_pak(asset_items, 2U, &asset_pak_sz);
    ASSET_ID asset_mod_id = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "glow", asset_pak, asset_pak_sz, &asset_mod_id));
    yfree(asset_pak);

#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)
    YSCRIPT_BACKEND_ID wasm_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be(YSCRIPT_OK, script_wasm_backend_register(rt, 0, &wasm_id));

    const char* code_mod_text =
        "!version = 1\n"
        "id = \"30000000-0000-0000-0000-000000000002\"\n"
        "name = \"SpinnerCodeMod\"\n"
        "version = \"1.0.0\"\n"
        "[dependencies]\n"
        "GlowTextures = \"^1.0.0\"\n"
        "[entry]\n"
        "backend = \"wasm\"\n"
        "script = \"scripts/spinner.wasm\"\n"
        "[capabilities]\n"
        "world_read = true\n"
        "world_write = true\n"
        "log = true\n"
        "[limits]\n"
        "memory_mib = 2\n"
        "tick_fuel = 100000\n";
    MOD_PAK_ITEM code_items[2] = {
        {"mod.yproj", (const u8*)code_mod_text, strlen(code_mod_text), ASSET_ID_NONE, false},
        {"scripts/spinner.wasm", g_wasm_sample_c_spinner, g_wasm_sample_c_spinner_size, ASSET_ID_NONE, false},
    };
    u64 code_pak_sz = 0;
    u8* code_pak = build_mod_pak(code_items, 2U, &code_pak_sz);
    ASSET_ID code_mod_id = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "spinner", code_pak, code_pak_sz, &code_mod_id));
    yfree(code_pak);

    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));

    // Verify asset override active.
    char buf[64];
    u64 rsz = 0;
    expect_to_be_true(yhost_asset_read(wh, "res://textures/hero.txt", buf, sizeof(buf), &rsz));
    expect_should_be(strlen(mod_tex), rsz);
    expect_should_be(0, memcmp(buf, mod_tex, (size_t)rsz));

    // Instantiate code mod module on an entity via SCRIPT_WORLD_RUNNER.
    YMOD_INFO code_info;
    expect_to_be_true(ymod_loader_find(loader, code_mod_id, &code_info));
    expect_to_be_true(yscript_module_handle_is_valid(code_info.module_handle));

    ENTITY_HANDLE ent = yhost_entity_spawn(wh, yname_hash("SpinnerEnt"));
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.backend_id = wasm_id;
    sc.module_handle = code_info.module_handle;
    expect_to_be_true(yworld_add(tree->world, ent, script_id, &sc));

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, wh, tree->world, script_id);
    script_world_runner_update(runner, 0.5f, 0.5, 1);

    Vector3 pos = {0};
    expect_to_be_true(yhost_position_get(wh, ent, &pos));
    expect_to_be_true(pos.y > 0.1f);
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    script_world_runner_destroy(runner);

    // Hostile mod: capability denial (mode 4) & fuel exhaustion (mode 1).
    const char* hostile_text =
        "!version = 1\n"
        "id = \"30000000-0000-0000-0000-000000000003\"\n"
        "name = \"HostileMod\"\n"
        "version = \"1.0.0\"\n"
        "[entry]\n"
        "backend = \"wasm\"\n"
        "script = \"scripts/hostile.wasm\"\n"
        "[capabilities]\n"
        "world_read = true\n"
        "[limits]\n"
        "memory_mib = 2\n"
        "tick_fuel = 5000\n";
    MOD_PAK_ITEM hostile_items[2] = {
        {"mod.yproj", (const u8*)hostile_text, strlen(hostile_text), ASSET_ID_NONE, false},
        {"scripts/hostile.wasm", g_wasm_fixture_hostile, g_wasm_fixture_hostile_size, ASSET_ID_NONE, false},
    };
    u64 hostile_sz = 0;
    u8* hostile_pak = build_mod_pak(hostile_items, 2U, &hostile_sz);
    ASSET_ID hostile_id = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "hostile", hostile_pak, hostile_sz, &hostile_id));
    yfree(hostile_pak);
    expect_should_be(YMOD_OK, ymod_loader_load(loader, hostile_id));

    YMOD_INFO hinfo;
    expect_to_be_true(ymod_loader_find(loader, hostile_id, &hinfo));
    YSCRIPT_INSTANCE_HANDLE hinst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be(YSCRIPT_OK, yscript_instance_create(rt, hinfo.module_handle, ent, &hinst));

    i32 mode = 4, result = 0;
    expect_should_be(YSCRIPT_OK, yscript_instance_property_set(rt, hinst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be(YSCRIPT_OK, yscript_instance_call(rt, hinst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.world = wh, .entity = ent, .delta_time = 0.016f}));
    expect_should_be(YSCRIPT_OK, yscript_instance_property_get(rt, hinst, yname_hash("result"), &result, sizeof(result)));
    expect_should_be(31, result);

    mode = 1;  // infinite loop -> fuel abort
    expect_should_be(YSCRIPT_OK, yscript_instance_property_set(rt, hinst, yname_hash("mode"), &mode, sizeof(mode)));
    expect_should_be(YSCRIPT_ERR_FUEL_EXHAUSTED, yscript_instance_call(rt, hinst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.world = wh, .entity = ent, .delta_time = 0.016f}));

    // Unload all -> invalidates module handle and restores base texture.
    ymod_loader_unload_all(loader);
    expect_to_be_false(yscript_module_is_valid(rt, code_info.module_handle));
    expect_to_be_true(yhost_asset_read(wh, "res://textures/hero.txt", buf, sizeof(buf), &rsz));
    expect_should_be(strlen(base_tex), rsz);
    expect_should_be(0, memcmp(buf, base_tex, (size_t)rsz));
#else
    YSCRIPT_BACKEND_ID mock_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be(YSCRIPT_OK, yscript_backend_register(rt, &g_mock_backend, &mock_id));

    const char* code_mod_text =
        "!version = 1\n"
        "id = \"30000000-0000-0000-0000-000000000002\"\n"
        "name = \"MockCodeMod\"\n"
        "version = \"1.0.0\"\n"
        "[dependencies]\n"
        "GlowTextures = \"^1.0.0\"\n"
        "[entry]\n"
        "backend = \"mock_mod\"\n"
        "script = \"scripts/dummy.bin\"\n"
        "[capabilities]\n"
        "world_read = true\n"
        "world_write = true\n";
    const u8 dummy[] = {1, 2, 3, 4};
    MOD_PAK_ITEM code_items[2] = {
        {"mod.yproj", (const u8*)code_mod_text, strlen(code_mod_text), ASSET_ID_NONE, false},
        {"scripts/dummy.bin", dummy, sizeof(dummy), ASSET_ID_NONE, false},
    };
    u64 code_pak_sz = 0;
    u8* code_pak = build_mod_pak(code_items, 2U, &code_pak_sz);
    ASSET_ID code_mod_id = ASSET_ID_NONE;
    expect_should_be(YMOD_OK, ymod_loader_stage_pak_memory(loader, "mock", code_pak, code_pak_sz, &code_mod_id));
    yfree(code_pak);

    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));
    YMOD_INFO code_info;
    expect_to_be_true(ymod_loader_find(loader, code_mod_id, &code_info));
    ENTITY_HANDLE ent = yhost_entity_spawn(wh, yname_hash("MockEnt"));
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be(YSCRIPT_OK, yscript_instance_create(rt, code_info.module_handle, ent, &inst));
    expect_should_be(YSCRIPT_OK, yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.world = wh, .entity = ent, .delta_time = 0.016f}));
    Vector3 pos = {0};
    expect_to_be_true(yhost_position_get(wh, ent, &pos));
    expect_to_be_true(pos.x > 0.5f);

    ymod_loader_unload_all(loader);
    expect_to_be_false(yscript_module_is_valid(rt, code_info.module_handle));
    char buf[64];
    u64 rsz = 0;
    expect_to_be_true(yhost_asset_read(wh, "res://textures/hero.txt", buf, sizeof(buf), &rsz));
    expect_should_be(0, memcmp(buf, base_tex, (size_t)rsz));
    (void)script_id;
#endif

    ymod_loader_destroy(loader);
    yhost_world_unregister(wh);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    vfs_pak_unmount(base_pak);
    yfree(base_bytes);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_wasm_code_and_asset_end_to_end"));
    return true;
}

// ---- Test 6: Disk directory mod & scan_directory ----

static u8 test_mod_disk_directory_and_scan(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    char root_dir[VFS_PATH_MAX];
    char pak_mod_path[VFS_PATH_MAX];
    char dir_mod_path[VFS_PATH_MAX];
    char dir_manifest_path[VFS_PATH_MAX];
    char dir_scripts_path[VFS_PATH_MAX];
    char dir_script_path[VFS_PATH_MAX];

    const unsigned long pid = test_get_pid();
    snprintf(root_dir, sizeof(root_dir), ".zig-cache/mod_loader_test_%lu", pid);
    snprintf(pak_mod_path, sizeof(pak_mod_path), "%s/disk_asset.ypak", root_dir);
    snprintf(dir_mod_path, sizeof(dir_mod_path), "%s/dir_mod", root_dir);
    snprintf(dir_manifest_path, sizeof(dir_manifest_path), "%s/mod.yproj", dir_mod_path);
    snprintf(dir_scripts_path, sizeof(dir_scripts_path), "%s/scripts", dir_mod_path);
    snprintf(dir_script_path, sizeof(dir_script_path), "%s/main.bin", dir_scripts_path);

    (void)filesystem_create_parent_folders(dir_script_path);

    const ASSET_ID disk_id = {0x4001ULL, 0xEEEEULL};
    const char* disk_txt = "DISK_OVERRIDE";
    const char* pak_manifest =
        "!version = 1\n"
        "id = \"40000000-0000-0000-0000-000000000001\"\n"
        "name = \"DiskPakMod\"\n"
        "version = \"1.0.0\"\n"
        "[capabilities]\n"
        "assets_override = true\n";
    MOD_PAK_ITEM items[2] = {
        {"mod.yproj", (const u8*)pak_manifest, strlen(pak_manifest), ASSET_ID_NONE, false},
        {"data/disk.txt", (const u8*)disk_txt, strlen(disk_txt), disk_id, false},
    };
    u64 pak_sz = 0;
    u8* pak_bytes = build_mod_pak(items, 2U, &pak_sz);
    expect_to_be_true(filesystem_write_file(pak_mod_path, pak_bytes, pak_sz));
    yfree(pak_bytes);

    const char* dir_manifest =
        "!version = 1\n"
        "id = \"40000000-0000-0000-0000-000000000002\"\n"
        "name = \"DiskDirMod\"\n"
        "version = \"1.0.0\"\n"
        "[dependencies]\n"
        "DiskPakMod = \"1.0.0\"\n"
        "[entry]\n"
        "backend = \"mock_mod\"\n"
        "script = \"scripts/main.bin\"\n"
        "[capabilities]\n"
        "world_read = true\n"
        "world_write = true\n";
    const u8 dummy[] = {9, 8, 7, 6};
    expect_to_be_true(filesystem_write_file(dir_manifest_path, dir_manifest, strlen(dir_manifest)));
    expect_to_be_true(filesystem_write_file(dir_script_path, dummy, sizeof(dummy)));

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID mock_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be(YSCRIPT_OK, yscript_backend_register(rt, &g_mock_backend, &mock_id));
    YMOD_LOADER* loader = ymod_loader_create(rt, 0);

    u32 staged = 0;
    expect_should_be(YMOD_OK, ymod_loader_scan_directory(loader, root_dir, &staged));
    expect_should_be(2U, staged);
    expect_should_be(YMOD_OK, ymod_loader_load_all(loader));

    char resolved[VFS_PATH_MAX];
    expect_to_be_true(vfs_pak_find_by_id("res", disk_id, resolved));
    expect_should_be(0, strcmp(resolved, "res://data/disk.txt"));

    u64 fsz = 0;
    void* data = filesystem_read_file(resolved, &fsz);
    expect_to_be_true(data != 0);
    expect_should_be(strlen(disk_txt), fsz);
    expect_should_be(0, memcmp(data, disk_txt, (size_t)fsz));
    yfree(data);

    ymod_loader_destroy(loader);
    yscript_runtime_destroy(rt);
    expect_to_be_false(vfs_pak_find_by_id("res", disk_id, resolved));

    // Clean up temporary files and directories.
    (void)filesystem_remove(dir_script_path);
    (void)filesystem_remove(dir_scripts_path);
    (void)filesystem_remove(dir_manifest_path);
    (void)filesystem_remove(dir_mod_path);
    (void)filesystem_remove(pak_mod_path);
    (void)filesystem_remove(root_dir);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_mod_disk_directory_and_scan"));
    return true;
}

void mod_register_tests(void) {
    test_manager_register_test(test_mod_manifest_parse_and_validation, "mod: manifest parsing, validation, path safety, SemVer");
    test_manager_register_test(test_mod_dependency_topo_sort_and_cycles, "mod: dependency topo sort, optional/version errors, cycles");
    test_manager_register_test(test_mod_ypak_overlay_and_unload_restore, "mod: .ypak overlay override by ASSET_ID and unload restore");
    test_manager_register_test(test_mod_capabilities_and_dangerous_gates, "mod: capability gates, dangerous cap denial, limit clamping");
    test_manager_register_test(test_mod_wasm_code_and_asset_end_to_end, "mod: end-to-end asset-only + code mod and hostile sandbox");
    test_manager_register_test(test_mod_disk_directory_and_scan, "mod: disk directory mod and scan_directory");
}
