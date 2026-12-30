#include "scripting/ymod_loader.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic u32 g_tmp_mount_seq = 0U;

typedef struct YMOD_ENTRY {
    b8 in_use;
    YMOD_MANIFEST manifest;
    E_YMOD_SOURCE_KIND source_kind;
    E_YMOD_STATE state;
    char source_path[VFS_PATH_MAX];

    // Owned copy of .ypak bytes when source_kind == YMOD_SOURCE_PAK_MEMORY.
    u8* pak_bytes;
    u64 pak_size;

    // Runtime mount & script handles.
    VFS_PAK* res_pak;
    char dir_mount[VFS_MOUNT_NAME_MAX];
    b8 dir_mounted;
    b8 assets_mounted;
    YSCRIPT_MODULE_HANDLE module_handle;

    // Effective resolved policy & order.
    u64 granted_capabilities;
    u64 denied_capabilities;
    u64 effective_memory_cap_bytes;
    u64 effective_tick_fuel;
    i32 load_order_index;
    i32 overlay_priority;
    E_YMOD_STATUS last_status;
} YMOD_ENTRY;

struct YMOD_LOADER {
    YSCRIPT_RUNTIME* runtime;
    ALLOCATOR allocator;
    YMOD_LOADER_CONFIG config;

    YMOD_ENTRY entries[YMOD_MAX_MODS];
    u32 count;

    u32 order[YMOD_MAX_MODS];
    u32 order_count;
    b8 order_valid;

    char last_error[YMOD_ERROR_MSG_MAX];
};

// ---- Small helpers ----

static void set_err_buf(char* buf, u32 cap, const char* fmt, ...) {
    if (!buf || cap == 0) return;
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(buf, cap, fmt, args);
    va_end(args);
    buf[cap - 1U] = 0;
}

static void loader_set_error(YMOD_LOADER* loader, const char* fmt, ...) {
    if (!loader) return;
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(loader->last_error, sizeof(loader->last_error), fmt, args);
    va_end(args);
    loader->last_error[sizeof(loader->last_error) - 1U] = 0;
}

static void copy_str(char* dst, u32 dst_size, const char* src) {
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = 0;
        return;
    }
    u64 len = strlen(src);
    if (len >= dst_size) len = dst_size - 1U;
    if (len > 0) memcpy(dst, src, (size_t)len);
    dst[len] = 0;
}

static void strip_trailing_slashes(char* path) {
    if (!path) return;
    u64 len = strlen(path);
    while (len > 1U && (path[len - 1U] == '/' || path[len - 1U] == '\\')) {
        path[--len] = 0;
    }
}

static void next_tmp_mount(char out_name[VFS_MOUNT_NAME_MAX]) {
    u32 seq = atomic_fetch_add_explicit(&g_tmp_mount_seq, 1U, memory_order_relaxed);
    (void)snprintf(out_name, VFS_MOUNT_NAME_MAX, "ymodtmp%u", seq);
}

static u64 effective_default_allowed(const YMOD_LOADER* loader) {
    return loader->config.allowed_capabilities ? loader->config.allowed_capabilities : YMOD_CAP_DEFAULT_ALLOWED;
}

static u64 effective_max_memory(const YMOD_LOADER* loader) {
    return loader->config.max_memory_cap_bytes ? loader->config.max_memory_cap_bytes : YMOD_DEFAULT_MAX_MEMORY_CAP;
}

static u64 effective_max_fuel(const YMOD_LOADER* loader) {
    return loader->config.max_tick_fuel ? loader->config.max_tick_fuel : YMOD_DEFAULT_MAX_TICK_FUEL;
}

const char* ymod_status_name(E_YMOD_STATUS status) {
    switch (status) {
        case YMOD_OK: return "YMOD_OK";
        case YMOD_ERR_INVALID_ARG: return "YMOD_ERR_INVALID_ARG";
        case YMOD_ERR_NOT_FOUND: return "YMOD_ERR_NOT_FOUND";
        case YMOD_ERR_IO_FAILED: return "YMOD_ERR_IO_FAILED";
        case YMOD_ERR_PARSE_FAILED: return "YMOD_ERR_PARSE_FAILED";
        case YMOD_ERR_UNSAFE_PATH: return "YMOD_ERR_UNSAFE_PATH";
        case YMOD_ERR_DUPLICATE_ID: return "YMOD_ERR_DUPLICATE_ID";
        case YMOD_ERR_MISSING_DEPENDENCY: return "YMOD_ERR_MISSING_DEPENDENCY";
        case YMOD_ERR_DEPENDENCY_CYCLE: return "YMOD_ERR_DEPENDENCY_CYCLE";
        case YMOD_ERR_VERSION_MISMATCH: return "YMOD_ERR_VERSION_MISMATCH";
        case YMOD_ERR_SCRIPT_LOAD_FAILED: return "YMOD_ERR_SCRIPT_LOAD_FAILED";
        case YMOD_ERR_MOUNT_FAILED: return "YMOD_ERR_MOUNT_FAILED";
        case YMOD_ERR_HAS_DEPENDENTS: return "YMOD_ERR_HAS_DEPENDENTS";
        case YMOD_ERR_CAPACITY_FULL: return "YMOD_ERR_CAPACITY_FULL";
        case YMOD_ERR_NO_MEMORY: return "YMOD_ERR_NO_MEMORY";
        default: return "YMOD_ERR_UNKNOWN";
    }
}

// ---- Path sanitization & version matching ----

b8 ymod_rel_path_is_safe(const char* rel_path) {
    if (!rel_path || !rel_path[0]) return false;
    if (rel_path[0] == '/') return false;

    u64 len = 0;
    for (const char* p = rel_path; *p; ++p) {
        if ((u8)*p < 0x20U || *p == '\\' || *p == ':') return false;
        ++len;
        if (len >= VFS_PATH_MAX) return false;
    }

    const char* p = rel_path;
    while (*p) {
        const char* start = p;
        while (*p && *p != '/') ++p;
        u64 seg = (u64)(p - start);
        if (seg == 0U) return false;
        if (seg == 1U && start[0] == '.') return false;
        if (seg == 2U && start[0] == '.' && start[1] == '.') return false;
        if (*p == '/') {
            ++p;
            if (!*p) return false;  // trailing slash
        }
    }
    return true;
}

b8 ymod_version_satisfies(const YSEMVER* version, const char* constraint) {
    if (!version) return false;
    if (!constraint || !constraint[0] || strcmp(constraint, "*") == 0) return true;

    while (*constraint == ' ' || *constraint == '\t') ++constraint;
    if (!constraint[0] || strcmp(constraint, "*") == 0) return true;

    if (constraint[0] == '^') {
        YSEMVER base = {0};
        if (!ysemver_parse(constraint + 1, &base)) return false;
        if (ysemver_compare(version, &base) < 0) return false;
        YSEMVER upper = {0};
        if (base.major > 0U) {
            upper.major = base.major + 1U;
        } else if (base.minor > 0U) {
            upper.minor = base.minor + 1U;
        } else {
            upper.patch = base.patch + 1U;
        }
        return ysemver_compare(version, &upper) < 0;
    }

    enum { CMP_EQ, CMP_GE, CMP_GT, CMP_LE, CMP_LT } op = CMP_EQ;
    const char* ver_str = constraint;
    if (strncmp(constraint, ">=", 2) == 0) {
        op = CMP_GE;
        ver_str = constraint + 2;
    } else if (strncmp(constraint, "<=", 2) == 0) {
        op = CMP_LE;
        ver_str = constraint + 2;
    } else if (strncmp(constraint, "==", 2) == 0) {
        op = CMP_EQ;
        ver_str = constraint + 2;
    } else if (constraint[0] == '>') {
        op = CMP_GT;
        ver_str = constraint + 1;
    } else if (constraint[0] == '<') {
        op = CMP_LT;
        ver_str = constraint + 1;
    } else if (constraint[0] == '=') {
        op = CMP_EQ;
        ver_str = constraint + 1;
    }
    while (*ver_str == ' ' || *ver_str == '\t') ++ver_str;

    YSEMVER target = {0};
    if (!ysemver_parse(ver_str, &target)) return false;
    i32 cmp = ysemver_compare(version, &target);
    switch (op) {
        case CMP_EQ: return cmp == 0;
        case CMP_GE: return cmp >= 0;
        case CMP_GT: return cmp > 0;
        case CMP_LE: return cmp <= 0;
        case CMP_LT: return cmp < 0;
    }
    return false;
}

typedef struct YMOD_CAP_NAME {
    const char* key;
    u64 bit;
} YMOD_CAP_NAME;

static const YMOD_CAP_NAME g_cap_table[] = {
    {"world_read", YSCRIPT_CAP_WORLD_READ},
    {"world_write", YSCRIPT_CAP_WORLD_WRITE},
    {"input_read", YSCRIPT_CAP_INPUT_READ},
    {"physics_read", YSCRIPT_CAP_PHYSICS_READ},
    {"physics_write", YSCRIPT_CAP_PHYSICS_WRITE},
    {"audio_play", YSCRIPT_CAP_AUDIO_PLAY},
    {"events", YSCRIPT_CAP_EVENTS},
    {"log", YSCRIPT_CAP_LOG},
    {"assets_override", YSCRIPT_CAP_ASSETS_OVERRIDE},
    {"fs_user_read", YSCRIPT_CAP_FS_USER_READ},
    {"fs_user_write", YSCRIPT_CAP_FS_USER_WRITE},
    {"net_http", YSCRIPT_CAP_NET_HTTP},
};

u32 ymod_capabilities_format(u64 capabilities, char* out_buf, u32 buf_size) {
    if (!out_buf || buf_size == 0) return 0;
    out_buf[0] = 0;
    if (capabilities == YSCRIPT_CAP_NONE) {
        copy_str(out_buf, buf_size, "none");
        return (u32)strlen(out_buf);
    }

    u32 written = 0;
    u64 remaining = capabilities;
    for (u32 i = 0; i < (u32)(sizeof(g_cap_table) / sizeof(g_cap_table[0])); ++i) {
        if ((capabilities & g_cap_table[i].bit) == 0ULL) continue;
        remaining &= ~g_cap_table[i].bit;
        if (written > 0U && written + 2U < buf_size) {
            out_buf[written++] = ',';
            out_buf[written++] = ' ';
            out_buf[written] = 0;
        }
        int n = snprintf(out_buf + written, buf_size - written, "%s", g_cap_table[i].key);
        if (n > 0) {
            written += ((u32)n < buf_size - written) ? (u32)n : (buf_size - written - 1U);
        }
    }
    if (remaining != 0ULL && written + 1U < buf_size) {
        if (written > 0U && written + 2U < buf_size) {
            out_buf[written++] = ',';
            out_buf[written++] = ' ';
            out_buf[written] = 0;
        }
        int n = snprintf(out_buf + written, buf_size - written, "0x%llx", (unsigned long long)remaining);
        if (n > 0) {
            written += ((u32)n < buf_size - written) ? (u32)n : (buf_size - written - 1U);
        }
    }
    return written;
}

static b8 lookup_cap_bit(const char* key, u64* out_bit) {
    if (!key) return false;
    for (u32 i = 0; i < (u32)(sizeof(g_cap_table) / sizeof(g_cap_table[0])); ++i) {
        if (strcmp(g_cap_table[i].key, key) == 0) {
            *out_bit = g_cap_table[i].bit;
            return true;
        }
    }
    return false;
}

// ---- Manifest parsing ----

E_YMOD_STATUS ymod_manifest_parse_text(const char* text, u64 length, const char* source_name, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap) {
    if (out_error && error_cap) out_error[0] = 0;
    if (!text || !out_manifest) {
        set_err_buf(out_error, error_cap, "Invalid argument parsing mod manifest.");
        return YMOD_ERR_INVALID_ARG;
    }
    yzero_memory(out_manifest, sizeof(*out_manifest));

    YTEXT* doc = ytext_parse(text, length, source_name ? source_name : YMOD_MANIFEST_FILENAME, false);
    if (!doc) {
        set_err_buf(out_error, error_cap, "Failed to parse ytext manifest '%s'.", source_name ? source_name : YMOD_MANIFEST_FILENAME);
        return YMOD_ERR_PARSE_FAILED;
    }

    YTEXT_TABLE* root = ytext_root(doc);
    ASSET_ID id = ytext_get_id(root, "id");
    if (!asset_id_is_valid(id)) {
        set_err_buf(out_error, error_cap, "Manifest '%s' is missing a valid UUID 'id'.", source_name ? source_name : YMOD_MANIFEST_FILENAME);
        ytext_destroy(doc);
        return YMOD_ERR_PARSE_FAILED;
    }
    const char* name = ytext_get_string(root, "name", "");
    if (!name || !name[0]) {
        set_err_buf(out_error, error_cap, "Manifest '%s' is missing non-empty 'name'.", source_name ? source_name : YMOD_MANIFEST_FILENAME);
        ytext_destroy(doc);
        return YMOD_ERR_PARSE_FAILED;
    }
    const char* ver_str = ytext_get_string(root, "version", "");
    if (!ver_str || !ver_str[0] || !ysemver_parse(ver_str, &out_manifest->version)) {
        set_err_buf(out_error, error_cap, "Manifest '%s' has invalid or missing SemVer 'version'.", source_name ? source_name : YMOD_MANIFEST_FILENAME);
        ytext_destroy(doc);
        return YMOD_ERR_PARSE_FAILED;
    }

    out_manifest->id = id;
    copy_str(out_manifest->name, sizeof(out_manifest->name), name);
    copy_str(out_manifest->version_string, sizeof(out_manifest->version_string), ver_str);
    copy_str(out_manifest->author, sizeof(out_manifest->author), ytext_get_string(root, "author", ""));
    copy_str(out_manifest->description, sizeof(out_manifest->description), ytext_get_string(root, "description", ""));
    out_manifest->priority = (i32)ytext_get_i64(root, "priority", 0);

    const char* eng_ver = ytext_get_string(root, "engine_version", "");
    if (eng_ver && eng_ver[0]) {
        YSEMVER parsed = {0};
        if (!ysemver_parse(eng_ver, &parsed)) {
            set_err_buf(out_error, error_cap, "Manifest '%s' has invalid 'engine_version' '%s'.", out_manifest->name, eng_ver);
            ytext_destroy(doc);
            return YMOD_ERR_PARSE_FAILED;
        }
        copy_str(out_manifest->engine_version, sizeof(out_manifest->engine_version), eng_ver);
    }

    // Optional [entry] section.
    YTEXT_SECTION* entry_sec = ytext_section(doc, "entry");
    if (entry_sec) {
        const char* script_path = ytext_get_string(&entry_sec->values, "script", "");
        if (script_path && script_path[0]) {
            if (!ymod_rel_path_is_safe(script_path)) {
                set_err_buf(out_error, error_cap, "Manifest '%s' has unsafe entry.script path '%s'.", out_manifest->name, script_path);
                ytext_destroy(doc);
                return YMOD_ERR_UNSAFE_PATH;
            }
            copy_str(out_manifest->entry_script, sizeof(out_manifest->entry_script), script_path);
            const char* backend = ytext_get_string(&entry_sec->values, "backend", "");
            copy_str(out_manifest->entry_backend, sizeof(out_manifest->entry_backend), (backend && backend[0]) ? backend : "wasm");
        } else {
            const char* backend = ytext_get_string(&entry_sec->values, "backend", "");
            if (backend && backend[0]) copy_str(out_manifest->entry_backend, sizeof(out_manifest->entry_backend), backend);
        }
        out_manifest->entry_script_asset = ytext_get_id(&entry_sec->values, "script_asset");
    }

    // Optional [dependencies] section.
    YTEXT_SECTION* deps_sec = ytext_section(doc, "dependencies");
    if (deps_sec) {
        if (deps_sec->values.count > YMOD_MAX_DEPS) {
            set_err_buf(out_error, error_cap, "Manifest '%s' exceeds max dependencies (%u).", out_manifest->name, YMOD_MAX_DEPS);
            ytext_destroy(doc);
            return YMOD_ERR_CAPACITY_FULL;
        }
        for (u32 i = 0; i < deps_sec->values.count; ++i) {
            const YTEXT_ENTRY* e = &deps_sec->values.entries[i];
            YMOD_DEPENDENCY* dep = &out_manifest->dependencies[out_manifest->dependency_count++];
            yzero_memory(dep, sizeof(*dep));

            ASSET_ID dep_id = ASSET_ID_NONE;
            if (asset_id_from_string(e->key, &dep_id) && asset_id_is_valid(dep_id)) {
                dep->id = dep_id;
            } else {
                copy_str(dep->name, sizeof(dep->name), e->key);
            }

            if (e->value.type == YTEXT_TYPE_STRING) {
                copy_str(dep->version_constraint, sizeof(dep->version_constraint), e->value.string);
            } else if (e->value.type == YTEXT_TYPE_TABLE && e->value.table) {
                copy_str(dep->version_constraint, sizeof(dep->version_constraint), ytext_get_string(e->value.table, "version", ""));
                dep->optional = ytext_get_b8(e->value.table, "optional", false);
            } else {
                set_err_buf(out_error, error_cap, "Manifest '%s' dependency '%s' must be a string or table.", out_manifest->name, e->key);
                ytext_destroy(doc);
                return YMOD_ERR_PARSE_FAILED;
            }
        }
    }

    // Optional [capabilities] section (everything defaults to false / least privilege).
    YTEXT_SECTION* caps_sec = ytext_section(doc, "capabilities");
    if (caps_sec) {
        for (u32 i = 0; i < caps_sec->values.count; ++i) {
            const YTEXT_ENTRY* e = &caps_sec->values.entries[i];
            if (e->value.type != YTEXT_TYPE_BOOL) {
                set_err_buf(out_error, error_cap, "Manifest '%s' capability '%s' must be a boolean.", out_manifest->name, e->key);
                ytext_destroy(doc);
                return YMOD_ERR_PARSE_FAILED;
            }
            u64 bit = 0ULL;
            if (!lookup_cap_bit(e->key, &bit)) {
                PRINT_WARNING("ymod: mod '%s' requested unknown capability '%s' (ignored).", out_manifest->name, e->key);
                continue;
            }
            if (e->value.boolean) {
                out_manifest->requested_capabilities |= bit;
            }
        }
    }

    // Optional [limits] section.
    YTEXT_SECTION* limits_sec = ytext_section(doc, "limits");
    if (limits_sec) {
        const YTEXT_VALUE* mem_val = ytext_get(&limits_sec->values, "memory_mib");
        if (mem_val) {
            if (mem_val->type != YTEXT_TYPE_INT || (!mem_val->is_large && mem_val->integer < 0)) {
                set_err_buf(out_error, error_cap, "Manifest '%s' limits.memory_mib must be a non-negative integer.", out_manifest->name);
                ytext_destroy(doc);
                return YMOD_ERR_PARSE_FAILED;
            }
            u64 mib = (u64)mem_val->integer;
            if (mib > UINT64_MAX / (1024ULL * 1024ULL)) {
                set_err_buf(out_error, error_cap, "Manifest '%s' limits.memory_mib overflows.", out_manifest->name);
                ytext_destroy(doc);
                return YMOD_ERR_PARSE_FAILED;
            }
            out_manifest->memory_mib = mib;
        }
        const YTEXT_VALUE* fuel_val = ytext_get(&limits_sec->values, "tick_fuel");
        if (fuel_val) {
            if (fuel_val->type != YTEXT_TYPE_INT || (!fuel_val->is_large && fuel_val->integer < 0)) {
                set_err_buf(out_error, error_cap, "Manifest '%s' limits.tick_fuel must be a non-negative integer.", out_manifest->name);
                ytext_destroy(doc);
                return YMOD_ERR_PARSE_FAILED;
            }
            out_manifest->tick_fuel = (u64)fuel_val->integer;
        }
    }

    ytext_destroy(doc);
    return YMOD_OK;
}

E_YMOD_STATUS ymod_manifest_parse_file(const char* path, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap) {
    if (!path || !path[0] || !out_manifest) {
        set_err_buf(out_error, error_cap, "Invalid argument reading mod manifest file.");
        return YMOD_ERR_INVALID_ARG;
    }
    if (!filesystem_exists(path)) {
        set_err_buf(out_error, error_cap, "Manifest file '%s' not found.", path);
        return YMOD_ERR_NOT_FOUND;
    }
    u64 size = 0;
    void* raw = filesystem_read_file(path, &size);
    if (!raw) {
        set_err_buf(out_error, error_cap, "Failed to read manifest file '%s'.", path);
        return YMOD_ERR_IO_FAILED;
    }
    E_YMOD_STATUS st = ymod_manifest_parse_text((const char*)raw, size, path, out_manifest, out_error, error_cap);
    yfree(raw);
    return st;
}

E_YMOD_STATUS ymod_manifest_parse_pak_file(const char* pak_path, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap) {
    if (!pak_path || !pak_path[0] || !out_manifest) {
        set_err_buf(out_error, error_cap, "Invalid argument reading mod manifest from pak file.");
        return YMOD_ERR_INVALID_ARG;
    }
    void* raw = 0;
    u64 size = 0;
    if (!vfs_pak_peek_file(pak_path, YMOD_MANIFEST_FILENAME, &raw, &size)) {
        set_err_buf(out_error, error_cap, "Failed to read '%s' from pak '%s'.", YMOD_MANIFEST_FILENAME, pak_path);
        return YMOD_ERR_NOT_FOUND;
    }
    E_YMOD_STATUS st = ymod_manifest_parse_text((const char*)raw, size, pak_path, out_manifest, out_error, error_cap);
    free(raw);
    return st;
}

E_YMOD_STATUS ymod_manifest_parse_pak_memory(const void* pak_bytes, u64 pak_size, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap) {
    if (!pak_bytes || pak_size == 0 || !out_manifest) {
        set_err_buf(out_error, error_cap, "Invalid argument reading mod manifest from memory pak.");
        return YMOD_ERR_INVALID_ARG;
    }
    char tmp_mount[VFS_MOUNT_NAME_MAX];
    next_tmp_mount(tmp_mount);
    VFS_PAK* pak = vfs_pak_mount_memory(tmp_mount, pak_bytes, pak_size, false, 0);
    if (!pak) {
        set_err_buf(out_error, error_cap, "Failed to mount memory pak while reading '%s'.", YMOD_MANIFEST_FILENAME);
        return YMOD_ERR_MOUNT_FAILED;
    }
    char vfs_path[VFS_PATH_MAX];
    (void)snprintf(vfs_path, sizeof(vfs_path), "%s://%s", tmp_mount, YMOD_MANIFEST_FILENAME);
    u64 size = 0;
    void* raw = filesystem_read_file(vfs_path, &size);
    vfs_pak_unmount(pak);
    if (!raw) {
        set_err_buf(out_error, error_cap, "Pak does not contain '%s'.", YMOD_MANIFEST_FILENAME);
        return YMOD_ERR_NOT_FOUND;
    }
    E_YMOD_STATUS st = ymod_manifest_parse_text((const char*)raw, size, YMOD_MANIFEST_FILENAME, out_manifest, out_error, error_cap);
    yfree(raw);
    return st;
}

// ---- Loader lifecycle ----

YMOD_LOADER* ymod_loader_create(YSCRIPT_RUNTIME* runtime, const YMOD_LOADER_CONFIG* config) {
    if (!runtime) return 0;
    ALLOCATOR alloc = config ? config->allocator : (ALLOCATOR){0};
    YMOD_LOADER* loader = (YMOD_LOADER*)allocator_allocate(&alloc, sizeof(YMOD_LOADER), 16, MEMORY_TAG_GAME);
    if (!loader) return 0;
    yzero_memory(loader, sizeof(*loader));
    loader->runtime = runtime;
    loader->allocator = alloc;
    if (config) loader->config = *config;
    loader->config.allocator = alloc;
    return loader;
}

void ymod_loader_destroy(YMOD_LOADER* loader) {
    if (!loader) return;
    ymod_loader_unload_all(loader);
    for (u32 i = 0; i < loader->count; ++i) {
        if (loader->entries[i].pak_bytes) {
            allocator_free(&loader->allocator, loader->entries[i].pak_bytes, loader->entries[i].pak_size);
            loader->entries[i].pak_bytes = 0;
            loader->entries[i].pak_size = 0;
        }
    }
    ALLOCATOR alloc = loader->allocator;
    allocator_free(&alloc, loader, sizeof(YMOD_LOADER));
}

const char* ymod_loader_last_error(const YMOD_LOADER* loader) {
    return loader ? loader->last_error : "";
}

// ---- Internal entry lookup & staging ----

static i32 find_entry_by_id(const YMOD_LOADER* loader, ASSET_ID id) {
    if (!loader || !asset_id_is_valid(id)) return -1;
    for (u32 i = 0; i < loader->count; ++i) {
        if (loader->entries[i].in_use && asset_id_equal(loader->entries[i].manifest.id, id)) {
            return (i32)i;
        }
    }
    return -1;
}

static i32 find_dep_target(const YMOD_LOADER* loader, const YMOD_DEPENDENCY* dep) {
    if (asset_id_is_valid(dep->id)) {
        return find_entry_by_id(loader, dep->id);
    }
    if (!dep->name[0]) return -1;
    for (u32 i = 0; i < loader->count; ++i) {
        if (loader->entries[i].in_use && strcmp(loader->entries[i].manifest.name, dep->name) == 0) {
            return (i32)i;
        }
    }
    return -1;
}

static b8 mod_depends_on_index(const YMOD_LOADER* loader, u32 mod_idx, u32 target_idx) {
    const YMOD_MANIFEST* m = &loader->entries[mod_idx].manifest;
    for (u32 d = 0; d < m->dependency_count; ++d) {
        if (find_dep_target(loader, &m->dependencies[d]) == (i32)target_idx) return true;
    }
    return false;
}

static E_YMOD_STATUS validate_manifest_for_stage(YMOD_LOADER* loader, const YMOD_MANIFEST* manifest) {
    if (loader->count >= YMOD_MAX_MODS) {
        loader_set_error(loader, "Mod loader capacity full (max %u).", YMOD_MAX_MODS);
        return YMOD_ERR_CAPACITY_FULL;
    }
    if (find_entry_by_id(loader, manifest->id) >= 0) {
        char id_str[UUID_TEXT_SIZE];
        asset_id_to_string(manifest->id, id_str);
        loader_set_error(loader, "Duplicate mod id '%s' (%s).", id_str, manifest->name);
        return YMOD_ERR_DUPLICATE_ID;
    }
    if (manifest->engine_version[0]) {
        E_YVERSION_COMPAT compat = yengine_version_check_project(manifest->engine_version);
        if (compat == YVERSION_COMPAT_NEWER_ENGINE) {
            loader_set_error(loader, "Mod '%s' requires newer engine version '%s' (running '%s').",
                             manifest->name, manifest->engine_version, yengine_version_string());
            return YMOD_ERR_VERSION_MISMATCH;
        }
    }
    if (manifest->entry_script[0] && !ymod_rel_path_is_safe(manifest->entry_script)) {
        loader_set_error(loader, "Mod '%s' has unsafe entry.script '%s'.", manifest->name, manifest->entry_script);
        return YMOD_ERR_UNSAFE_PATH;
    }
    return YMOD_OK;
}

static E_YMOD_STATUS commit_staged_entry(
    YMOD_LOADER* loader,
    const YMOD_MANIFEST* manifest,
    E_YMOD_SOURCE_KIND source_kind,
    const char* source_path,
    u8* owned_pak_bytes,
    u64 pak_size,
    ASSET_ID* out_id) {
    YMOD_ENTRY* entry = &loader->entries[loader->count++];
    yzero_memory(entry, sizeof(*entry));
    entry->in_use = true;
    entry->manifest = *manifest;
    entry->source_kind = source_kind;
    entry->state = YMOD_STATE_STAGED;
    copy_str(entry->source_path, sizeof(entry->source_path), source_path);
    entry->pak_bytes = owned_pak_bytes;
    entry->pak_size = pak_size;
    entry->load_order_index = -1;
    entry->last_status = YMOD_OK;
    loader->order_valid = false;
    if (out_id) *out_id = manifest->id;
    return YMOD_OK;
}

E_YMOD_STATUS ymod_loader_stage_pak_file(YMOD_LOADER* loader, const char* pak_path, ASSET_ID* out_id) {
    if (!loader || !pak_path || !pak_path[0]) return YMOD_ERR_INVALID_ARG;
    YMOD_MANIFEST manifest;
    E_YMOD_STATUS st = ymod_manifest_parse_pak_file(pak_path, &manifest, loader->last_error, sizeof(loader->last_error));
    if (st != YMOD_OK) return st;
    st = validate_manifest_for_stage(loader, &manifest);
    if (st != YMOD_OK) return st;
    return commit_staged_entry(loader, &manifest, YMOD_SOURCE_PAK_FILE, pak_path, 0, 0, out_id);
}

E_YMOD_STATUS ymod_loader_stage_pak_memory(YMOD_LOADER* loader, const char* label, const void* pak_bytes, u64 pak_size, ASSET_ID* out_id) {
    if (!loader || !pak_bytes || pak_size == 0) return YMOD_ERR_INVALID_ARG;
    YMOD_MANIFEST manifest;
    E_YMOD_STATUS st = ymod_manifest_parse_pak_memory(pak_bytes, pak_size, &manifest, loader->last_error, sizeof(loader->last_error));
    if (st != YMOD_OK) return st;
    st = validate_manifest_for_stage(loader, &manifest);
    if (st != YMOD_OK) return st;

    u8* copy = (u8*)allocator_allocate(&loader->allocator, pak_size, 16, MEMORY_TAG_GAME);
    if (!copy) {
        loader_set_error(loader, "Out of memory staging mod '%s' (%llu bytes).", manifest.name, (unsigned long long)pak_size);
        return YMOD_ERR_NO_MEMORY;
    }
    memcpy(copy, pak_bytes, (size_t)pak_size);
    return commit_staged_entry(loader, &manifest, YMOD_SOURCE_PAK_MEMORY, label ? label : manifest.name, copy, pak_size, out_id);
}

E_YMOD_STATUS ymod_loader_stage_directory(YMOD_LOADER* loader, const char* dir_path, ASSET_ID* out_id) {
    if (!loader || !dir_path || !dir_path[0]) return YMOD_ERR_INVALID_ARG;
    char clean_dir[VFS_PATH_MAX];
    copy_str(clean_dir, sizeof(clean_dir), dir_path);
    strip_trailing_slashes(clean_dir);

    char manifest_path[VFS_PATH_MAX];
    int n = snprintf(manifest_path, sizeof(manifest_path), "%s/%s", clean_dir, YMOD_MANIFEST_FILENAME);
    if (n <= 0 || (u64)n >= sizeof(manifest_path)) {
        loader_set_error(loader, "Mod directory path too long: '%s'.", clean_dir);
        return YMOD_ERR_INVALID_ARG;
    }

    YMOD_MANIFEST manifest;
    E_YMOD_STATUS st = ymod_manifest_parse_file(manifest_path, &manifest, loader->last_error, sizeof(loader->last_error));
    if (st != YMOD_OK) return st;
    st = validate_manifest_for_stage(loader, &manifest);
    if (st != YMOD_OK) return st;
    return commit_staged_entry(loader, &manifest, YMOD_SOURCE_DIRECTORY, clean_dir, 0, 0, out_id);
}

typedef struct YMOD_SCAN_ITEM {
    char path[VFS_PATH_MAX];
    b8 is_dir;
} YMOD_SCAN_ITEM;

typedef struct YMOD_SCAN_CTX {
    const char* mods_dir;
    YMOD_SCAN_ITEM items[YMOD_MAX_MODS];
    u32 count;
} YMOD_SCAN_CTX;

static b8 ends_with_ypak(const char* name) {
    u64 len = strlen(name);
    return len > 5U && strcmp(name + len - 5U, ".ypak") == 0;
}

static b8 scan_visit_cb(const FILESYSTEM_ENTRY* entry, void* user) {
    YMOD_SCAN_CTX* ctx = (YMOD_SCAN_CTX*)user;
    if (!entry || !entry->name[0] || entry->name[0] == '.') return true;
    if (ctx->count >= YMOD_MAX_MODS) return false;

    char full[VFS_PATH_MAX];
    int n = snprintf(full, sizeof(full), "%s/%s", ctx->mods_dir, entry->name);
    if (n <= 0 || (u64)n >= sizeof(full)) return true;

    if (entry->is_folder) {
        char manifest_path[VFS_PATH_MAX];
        int mn = snprintf(manifest_path, sizeof(manifest_path), "%s/%s", full, YMOD_MANIFEST_FILENAME);
        if (mn > 0 && (u64)mn < sizeof(manifest_path) && filesystem_exists(manifest_path)) {
            copy_str(ctx->items[ctx->count].path, sizeof(ctx->items[ctx->count].path), full);
            ctx->items[ctx->count].is_dir = true;
            ++ctx->count;
        }
    } else if (ends_with_ypak(entry->name)) {
        copy_str(ctx->items[ctx->count].path, sizeof(ctx->items[ctx->count].path), full);
        ctx->items[ctx->count].is_dir = false;
        ++ctx->count;
    }
    return true;
}

static int compare_scan_items(const void* a, const void* b) {
    const YMOD_SCAN_ITEM* ia = (const YMOD_SCAN_ITEM*)a;
    const YMOD_SCAN_ITEM* ib = (const YMOD_SCAN_ITEM*)b;
    return strcmp(ia->path, ib->path);
}

E_YMOD_STATUS ymod_loader_scan_directory(YMOD_LOADER* loader, const char* mods_dir, u32* out_staged_count) {
    if (out_staged_count) *out_staged_count = 0;
    if (!loader || !mods_dir || !mods_dir[0]) return YMOD_ERR_INVALID_ARG;

    char clean_dir[VFS_PATH_MAX];
    copy_str(clean_dir, sizeof(clean_dir), mods_dir);
    strip_trailing_slashes(clean_dir);

    YMOD_SCAN_CTX* ctx = (YMOD_SCAN_CTX*)allocator_allocate(&loader->allocator, sizeof(YMOD_SCAN_CTX), 8, MEMORY_TAG_GAME);
    if (!ctx) return YMOD_ERR_NO_MEMORY;
    yzero_memory(ctx, sizeof(*ctx));
    ctx->mods_dir = clean_dir;

    if (!filesystem_visit(clean_dir, scan_visit_cb, ctx)) {
        allocator_free(&loader->allocator, ctx, sizeof(YMOD_SCAN_CTX));
        loader_set_error(loader, "Mods directory '%s' not found or unreadable.", clean_dir);
        return YMOD_ERR_NOT_FOUND;
    }

    if (ctx->count > 1U) {
        qsort(ctx->items, ctx->count, sizeof(YMOD_SCAN_ITEM), compare_scan_items);
    }

    u32 staged = 0;
    E_YMOD_STATUS first_err = YMOD_OK;
    for (u32 i = 0; i < ctx->count; ++i) {
        E_YMOD_STATUS st = ctx->items[i].is_dir
                               ? ymod_loader_stage_directory(loader, ctx->items[i].path, 0)
                               : ymod_loader_stage_pak_file(loader, ctx->items[i].path, 0);
        if (st == YMOD_OK) {
            ++staged;
        } else if (first_err == YMOD_OK) {
            first_err = st;
        }
    }

    allocator_free(&loader->allocator, ctx, sizeof(YMOD_SCAN_CTX));
    if (out_staged_count) *out_staged_count = staged;
    return first_err;
}

// ---- Dependency resolution (deterministic Kahn topological sort) ----

static i32 compare_mod_priority(const YMOD_LOADER* loader, u32 a_idx, u32 b_idx) {
    const YMOD_MANIFEST* a = &loader->entries[a_idx].manifest;
    const YMOD_MANIFEST* b = &loader->entries[b_idx].manifest;
    if (a->priority != b->priority) return (a->priority < b->priority) ? -1 : 1;
    int name_cmp = strcmp(a->name, b->name);
    if (name_cmp != 0) return name_cmp;
    return asset_id_compare(a->id, b->id);
}

E_YMOD_STATUS ymod_loader_resolve_order(YMOD_LOADER* loader) {
    if (!loader) return YMOD_ERR_INVALID_ARG;
    loader->order_count = 0;
    loader->order_valid = false;
    loader->last_error[0] = 0;

    u32 n = loader->count;
    if (n == 0) {
        loader->order_valid = true;
        return YMOD_OK;
    }

    u32 indegree[YMOD_MAX_MODS];
    b8 edges[YMOD_MAX_MODS][YMOD_MAX_MODS];
    b8 emitted[YMOD_MAX_MODS];
    yzero_memory(indegree, sizeof(indegree));
    yzero_memory(edges, sizeof(edges));
    yzero_memory(emitted, sizeof(emitted));

    for (u32 i = 0; i < n; ++i) {
        const YMOD_MANIFEST* m = &loader->entries[i].manifest;
        for (u32 d = 0; d < m->dependency_count; ++d) {
            const YMOD_DEPENDENCY* dep = &m->dependencies[d];
            i32 target = find_dep_target(loader, dep);
            if (target < 0) {
                if (dep->optional) continue;
                char dep_label[YMOD_NAME_MAX];
                if (asset_id_is_valid(dep->id)) {
                    char id_str[UUID_TEXT_SIZE];
                    asset_id_to_string(dep->id, id_str);
                    copy_str(dep_label, sizeof(dep_label), id_str);
                } else {
                    copy_str(dep_label, sizeof(dep_label), dep->name);
                }
                loader_set_error(loader, "Mod '%s' is missing required dependency '%s'.", m->name, dep_label);
                return YMOD_ERR_MISSING_DEPENDENCY;
            }
            if ((u32)target == i) {
                loader_set_error(loader, "Mod '%s' depends on itself (cycle).", m->name);
                return YMOD_ERR_DEPENDENCY_CYCLE;
            }
            const YMOD_MANIFEST* target_m = &loader->entries[target].manifest;
            if (!ymod_version_satisfies(&target_m->version, dep->version_constraint)) {
                loader_set_error(loader, "Mod '%s' requires '%s' %s, found %s.",
                                 m->name, target_m->name, dep->version_constraint, target_m->version_string);
                return YMOD_ERR_VERSION_MISMATCH;
            }
            if (!edges[target][i]) {
                edges[target][i] = true;
                ++indegree[i];
            }
        }
    }

    u32 processed = 0;
    while (processed < n) {
        i32 best = -1;
        for (u32 i = 0; i < n; ++i) {
            if (emitted[i] || indegree[i] != 0U) continue;
            if (best < 0 || compare_mod_priority(loader, i, (u32)best) < 0) {
                best = (i32)i;
            }
        }
        if (best < 0) {
            // Format participating cyclic mod names.
            char names[192] = {0};
            u32 pos = 0;
            for (u32 i = 0; i < n; ++i) {
                if (emitted[i]) continue;
                int w = snprintf(names + pos, sizeof(names) - pos, "%s%s", pos ? ", " : "", loader->entries[i].manifest.name);
                if (w > 0 && (u32)w < sizeof(names) - pos) pos += (u32)w;
            }
            loader_set_error(loader, "Dependency cycle detected among mods: %s.", names);
            return YMOD_ERR_DEPENDENCY_CYCLE;
        }
        u32 bi = (u32)best;
        emitted[bi] = true;
        loader->order[processed] = bi;
        loader->entries[bi].load_order_index = (i32)processed;
        ++processed;

        for (u32 j = 0; j < n; ++j) {
            if (edges[bi][j] && indegree[j] > 0U) --indegree[j];
        }
    }

    loader->order_count = n;
    loader->order_valid = true;
    return YMOD_OK;
}

// ---- Script byte loading & asset overlay helpers ----

static b8 pak_has_non_manifest_entries(const YMOD_ENTRY* entry) {
    char tmp_mount[VFS_MOUNT_NAME_MAX];
    next_tmp_mount(tmp_mount);
    VFS_PAK* tmp = (entry->source_kind == YMOD_SOURCE_PAK_FILE)
                       ? vfs_pak_mount(tmp_mount, entry->source_path, 0)
                       : vfs_pak_mount_memory(tmp_mount, entry->pak_bytes, entry->pak_size, false, 0);
    if (!tmp) return false;
    u32 count = vfs_pak_entry_count(tmp);
    b8 has_assets = false;
    if (count > 1U) {
        has_assets = true;
    } else if (count == 1U) {
        char manifest_vfs[VFS_PATH_MAX];
        (void)snprintf(manifest_vfs, sizeof(manifest_vfs), "%s://%s", tmp_mount, YMOD_MANIFEST_FILENAME);
        has_assets = !filesystem_exists(manifest_vfs);
    }
    vfs_pak_unmount(tmp);
    return has_assets;
}

static void* read_entry_script_bytes(const YMOD_ENTRY* entry, u64* out_size) {
    *out_size = 0;
    if (!ymod_rel_path_is_safe(entry->manifest.entry_script)) return 0;

    if (entry->source_kind == YMOD_SOURCE_DIRECTORY) {
        if (!entry->dir_mounted) return 0;
        char vfs_path[VFS_PATH_MAX];
        int n = snprintf(vfs_path, sizeof(vfs_path), "%s://%s", entry->dir_mount, entry->manifest.entry_script);
        if (n <= 0 || (u64)n >= sizeof(vfs_path)) return 0;
        return filesystem_read_file(vfs_path, out_size);
    }

    // Read from a temporary private mount of this mod's own pak so higher-priority overlays
    // cannot hijack this mod's entry script bytes.
    char tmp_mount[VFS_MOUNT_NAME_MAX];
    next_tmp_mount(tmp_mount);
    VFS_PAK* tmp = (entry->source_kind == YMOD_SOURCE_PAK_FILE)
                       ? vfs_pak_mount(tmp_mount, entry->source_path, 0)
                       : vfs_pak_mount_memory(tmp_mount, entry->pak_bytes, entry->pak_size, false, 0);
    if (!tmp) return 0;
    char vfs_path[VFS_PATH_MAX];
    int n = snprintf(vfs_path, sizeof(vfs_path), "%s://%s", tmp_mount, entry->manifest.entry_script);
    void* bytes = (n > 0 && (u64)n < sizeof(vfs_path)) ? filesystem_read_file(vfs_path, out_size) : 0;
    vfs_pak_unmount(tmp);
    return bytes;
}

static void teardown_entry_runtime(YMOD_LOADER* loader, YMOD_ENTRY* entry) {
    if (yscript_module_handle_is_valid(entry->module_handle)) {
        (void)yscript_module_unload(loader->runtime, entry->module_handle);
        entry->module_handle = YSCRIPT_MODULE_HANDLE_INVALID;
    }
    if (entry->res_pak) {
        vfs_pak_unmount(entry->res_pak);
        entry->res_pak = 0;
    }
    entry->assets_mounted = false;
    if (entry->dir_mounted) {
        vfs_unmount(entry->dir_mount);
        entry->dir_mounted = false;
        entry->dir_mount[0] = 0;
    }
}

static E_YMOD_STATUS load_entry_at_index(YMOD_LOADER* loader, u32 idx) {
    YMOD_ENTRY* entry = &loader->entries[idx];
    if (entry->state == YMOD_STATE_LOADED) return YMOD_OK;

    // Evaluate capability policy (dangerous caps are NEVER granted silently by default).
    u64 requested = entry->manifest.requested_capabilities;
    u64 default_allowed = effective_default_allowed(loader);
    u64 approved = loader->config.approve_fn
                       ? loader->config.approve_fn(loader->config.approve_user_data, &entry->manifest, requested, default_allowed)
                       : default_allowed;
    u64 granted = requested & approved;
    u64 denied = requested & ~granted;
    entry->granted_capabilities = granted;
    entry->denied_capabilities = denied;

    if (denied != 0ULL) {
        char denied_buf[256];
        (void)ymod_capabilities_format(denied, denied_buf, sizeof(denied_buf));
        PRINT_WARNING("ymod: mod '%s' denied capabilities: %s.", entry->manifest.name, denied_buf);
    }

    // Clamp resource limits.
    u64 max_mem = effective_max_memory(loader);
    u64 req_mem = entry->manifest.memory_mib * (1024ULL * 1024ULL);
    if (req_mem == 0ULL) {
        entry->effective_memory_cap_bytes = 0ULL;
    } else if (req_mem > max_mem) {
        PRINT_WARNING("ymod: mod '%s' memory_mib clamped from %llu MiB to %llu bytes.",
                      entry->manifest.name, (unsigned long long)entry->manifest.memory_mib, (unsigned long long)max_mem);
        entry->effective_memory_cap_bytes = max_mem;
    } else {
        entry->effective_memory_cap_bytes = req_mem;
    }

    u64 max_fuel = effective_max_fuel(loader);
    u64 req_fuel = entry->manifest.tick_fuel;
    if (req_fuel == 0ULL) {
        entry->effective_tick_fuel = 0ULL;
    } else if (req_fuel > max_fuel) {
        PRINT_WARNING("ymod: mod '%s' tick_fuel clamped from %llu to %llu.",
                      entry->manifest.name, (unsigned long long)req_fuel, (unsigned long long)max_fuel);
        entry->effective_tick_fuel = max_fuel;
    } else {
        entry->effective_tick_fuel = req_fuel;
    }

    i32 overlay_prio = YMOD_OVERLAY_PRIORITY_BASE + (entry->load_order_index >= 0 ? entry->load_order_index : 0);
    entry->overlay_priority = overlay_prio;

    // Mount read-only directory or .ypak res:// overlay.
    if (entry->source_kind == YMOD_SOURCE_DIRECTORY) {
        (void)snprintf(entry->dir_mount, sizeof(entry->dir_mount), "mod_%u", idx);
        if (!vfs_mount(entry->dir_mount, entry->source_path, true)) {
            entry->dir_mount[0] = 0;
            entry->state = YMOD_STATE_FAILED;
            entry->last_status = YMOD_ERR_MOUNT_FAILED;
            loader_set_error(loader, "Failed to mount directory mod '%s' read-only.", entry->manifest.name);
            return YMOD_ERR_MOUNT_FAILED;
        }
        entry->dir_mounted = true;
    } else {
        if ((granted & YSCRIPT_CAP_ASSETS_OVERRIDE) != 0ULL) {
            entry->res_pak = (entry->source_kind == YMOD_SOURCE_PAK_FILE)
                                 ? vfs_pak_mount("res", entry->source_path, overlay_prio)
                                 : vfs_pak_mount_memory("res", entry->pak_bytes, entry->pak_size, false, overlay_prio);
            if (!entry->res_pak) {
                entry->state = YMOD_STATE_FAILED;
                entry->last_status = YMOD_ERR_MOUNT_FAILED;
                loader_set_error(loader, "Failed to mount asset overlay for mod '%s'.", entry->manifest.name);
                return YMOD_ERR_MOUNT_FAILED;
            }
            entry->assets_mounted = true;
        } else if (pak_has_non_manifest_entries(entry)) {
            PRINT_WARNING("ymod: mod '%s' contains assets but lacks 'assets_override' capability; overlay skipped.", entry->manifest.name);
        }
    }

    // Load optional entry script module.
    if (entry->manifest.entry_script[0]) {
        if (!ymod_rel_path_is_safe(entry->manifest.entry_script)) {
            teardown_entry_runtime(loader, entry);
            entry->state = YMOD_STATE_FAILED;
            entry->last_status = YMOD_ERR_UNSAFE_PATH;
            loader_set_error(loader, "Mod '%s' has unsafe entry.script '%s'.", entry->manifest.name, entry->manifest.entry_script);
            return YMOD_ERR_UNSAFE_PATH;
        }

        const char* backend_name = entry->manifest.entry_backend[0] ? entry->manifest.entry_backend : "wasm";
        YSCRIPT_BACKEND_ID backend_id = yscript_backend_find(loader->runtime, backend_name);
        if (backend_id == YSCRIPT_BACKEND_ID_INVALID) {
            teardown_entry_runtime(loader, entry);
            entry->state = YMOD_STATE_FAILED;
            entry->last_status = YMOD_ERR_SCRIPT_LOAD_FAILED;
            loader_set_error(loader, "Mod '%s' requested unknown script backend '%s'.", entry->manifest.name, backend_name);
            return YMOD_ERR_SCRIPT_LOAD_FAILED;
        }

        u64 script_size = 0;
        void* script_bytes = read_entry_script_bytes(entry, &script_size);
        if (!script_bytes) {
            teardown_entry_runtime(loader, entry);
            entry->state = YMOD_STATE_FAILED;
            entry->last_status = YMOD_ERR_NOT_FOUND;
            loader_set_error(loader, "Mod '%s' entry script '%s' not found.", entry->manifest.name, entry->manifest.entry_script);
            return YMOD_ERR_NOT_FOUND;
        }

        YSCRIPT_MODULE_DESC desc = {
            .asset_id = asset_id_is_valid(entry->manifest.entry_script_asset) ? entry->manifest.entry_script_asset : entry->manifest.id,
            .name = entry->manifest.name,
            .bytes = (const u8*)script_bytes,
            .byte_size = script_size,
            .path = entry->manifest.entry_script,
            .capabilities = granted,
            .memory_cap_bytes = entry->effective_memory_cap_bytes,
            .tick_fuel_budget = entry->effective_tick_fuel,
        };
        E_YSCRIPT_STATUS sst = yscript_module_load(loader->runtime, backend_id, &desc, &entry->module_handle);
        yfree(script_bytes);
        if (sst != YSCRIPT_OK) {
            teardown_entry_runtime(loader, entry);
            entry->state = YMOD_STATE_FAILED;
            entry->last_status = YMOD_ERR_SCRIPT_LOAD_FAILED;
            loader_set_error(loader, "Mod '%s' script load failed: %s.", entry->manifest.name, yscript_status_name(sst));
            return YMOD_ERR_SCRIPT_LOAD_FAILED;
        }
    }

    entry->state = YMOD_STATE_LOADED;
    entry->last_status = YMOD_OK;
    return YMOD_OK;
}

E_YMOD_STATUS ymod_loader_load_all(YMOD_LOADER* loader) {
    if (!loader) return YMOD_ERR_INVALID_ARG;
    E_YMOD_STATUS st = ymod_loader_resolve_order(loader);
    if (st != YMOD_OK) return st;

    for (u32 i = 0; i < loader->order_count; ++i) {
        u32 idx = loader->order[i];
        st = load_entry_at_index(loader, idx);
        if (st != YMOD_OK) return st;
    }
    return YMOD_OK;
}

E_YMOD_STATUS ymod_loader_load(YMOD_LOADER* loader, ASSET_ID mod_id) {
    if (!loader || !asset_id_is_valid(mod_id)) return YMOD_ERR_INVALID_ARG;
    if (!loader->order_valid) {
        E_YMOD_STATUS st = ymod_loader_resolve_order(loader);
        if (st != YMOD_OK) return st;
    }
    i32 idx = find_entry_by_id(loader, mod_id);
    if (idx < 0) {
        loader_set_error(loader, "Mod not found.");
        return YMOD_ERR_NOT_FOUND;
    }
    const YMOD_ENTRY* entry = &loader->entries[idx];
    for (u32 d = 0; d < entry->manifest.dependency_count; ++d) {
        const YMOD_DEPENDENCY* dep = &entry->manifest.dependencies[d];
        i32 target = find_dep_target(loader, dep);
        if (target < 0) {
            if (dep->optional) continue;
            loader_set_error(loader, "Mod '%s' has missing required dependency.", entry->manifest.name);
            return YMOD_ERR_MISSING_DEPENDENCY;
        }
        if (loader->entries[target].state != YMOD_STATE_LOADED && !dep->optional) {
            loader_set_error(loader, "Mod '%s' requires dependency '%s' to be loaded first.",
                             entry->manifest.name, loader->entries[target].manifest.name);
            return YMOD_ERR_MISSING_DEPENDENCY;
        }
    }
    return load_entry_at_index(loader, (u32)idx);
}

static E_YMOD_STATUS unload_entry_internal(YMOD_LOADER* loader, u32 idx, b8 cascade) {
    YMOD_ENTRY* entry = &loader->entries[idx];
    if (entry->state != YMOD_STATE_LOADED) return YMOD_OK;

    // Check for loaded dependents.
    for (u32 i = 0; i < loader->count; ++i) {
        if (i == idx || loader->entries[i].state != YMOD_STATE_LOADED) continue;
        if (!mod_depends_on_index(loader, i, idx)) continue;
        if (!cascade) {
            loader_set_error(loader, "Cannot unload mod '%s': '%s' depends on it.",
                             entry->manifest.name, loader->entries[i].manifest.name);
            return YMOD_ERR_HAS_DEPENDENTS;
        }
    }

    if (cascade) {
        // Unload dependents in reverse resolved order first.
        if (loader->order_valid) {
            for (u32 k = loader->order_count; k > 0; --k) {
                u32 dep_idx = loader->order[k - 1U];
                if (dep_idx == idx || loader->entries[dep_idx].state != YMOD_STATE_LOADED) continue;
                if (mod_depends_on_index(loader, dep_idx, idx)) {
                    (void)unload_entry_internal(loader, dep_idx, true);
                }
            }
        } else {
            for (u32 i = 0; i < loader->count; ++i) {
                if (i == idx || loader->entries[i].state != YMOD_STATE_LOADED) continue;
                if (mod_depends_on_index(loader, i, idx)) {
                    (void)unload_entry_internal(loader, i, true);
                }
            }
        }
    }

    teardown_entry_runtime(loader, entry);
    entry->state = YMOD_STATE_STAGED;
    entry->last_status = YMOD_OK;
    return YMOD_OK;
}

E_YMOD_STATUS ymod_loader_unload(YMOD_LOADER* loader, ASSET_ID mod_id, b8 cascade) {
    if (!loader || !asset_id_is_valid(mod_id)) return YMOD_ERR_INVALID_ARG;
    i32 idx = find_entry_by_id(loader, mod_id);
    if (idx < 0) {
        loader_set_error(loader, "Mod not found.");
        return YMOD_ERR_NOT_FOUND;
    }
    return unload_entry_internal(loader, (u32)idx, cascade);
}

void ymod_loader_unload_all(YMOD_LOADER* loader) {
    if (!loader) return;
    if (loader->order_valid) {
        for (u32 k = loader->order_count; k > 0; --k) {
            u32 idx = loader->order[k - 1U];
            if (loader->entries[idx].state == YMOD_STATE_LOADED) {
                teardown_entry_runtime(loader, &loader->entries[idx]);
                loader->entries[idx].state = YMOD_STATE_STAGED;
            }
        }
    }
    for (u32 i = 0; i < loader->count; ++i) {
        if (loader->entries[i].state == YMOD_STATE_LOADED) {
            teardown_entry_runtime(loader, &loader->entries[i]);
            loader->entries[i].state = YMOD_STATE_STAGED;
        }
    }
}

// ---- Inspection ----

static void fill_info(const YMOD_ENTRY* entry, YMOD_INFO* out_info) {
    yzero_memory(out_info, sizeof(*out_info));
    out_info->manifest = entry->manifest;
    out_info->source_kind = entry->source_kind;
    out_info->state = entry->state;
    copy_str(out_info->source_path, sizeof(out_info->source_path), entry->source_path);
    out_info->granted_capabilities = entry->granted_capabilities;
    out_info->denied_capabilities = entry->denied_capabilities;
    out_info->effective_memory_cap_bytes = entry->effective_memory_cap_bytes;
    out_info->effective_tick_fuel = entry->effective_tick_fuel;
    out_info->load_order_index = entry->load_order_index;
    out_info->overlay_priority = entry->overlay_priority;
    out_info->assets_mounted = entry->assets_mounted;
    out_info->module_handle = entry->module_handle;
    out_info->last_status = entry->last_status;
}

u32 ymod_loader_count(const YMOD_LOADER* loader) {
    return loader ? loader->count : 0;
}

b8 ymod_loader_info_at(const YMOD_LOADER* loader, u32 index, YMOD_INFO* out_info) {
    if (!loader || !out_info || index >= loader->count) return false;
    fill_info(&loader->entries[index], out_info);
    return true;
}

b8 ymod_loader_find(const YMOD_LOADER* loader, ASSET_ID mod_id, YMOD_INFO* out_info) {
    if (!loader || !out_info) return false;
    i32 idx = find_entry_by_id(loader, mod_id);
    if (idx < 0) return false;
    fill_info(&loader->entries[idx], out_info);
    return true;
}

u32 ymod_loader_get_order(const YMOD_LOADER* loader, ASSET_ID* out_ids, u32 max_count) {
    if (!loader || !loader->order_valid) return 0;
    u32 count = loader->order_count;
    if (out_ids && max_count > 0) {
        u32 copy_count = count < max_count ? count : max_count;
        for (u32 i = 0; i < copy_count; ++i) {
            out_ids[i] = loader->entries[loader->order[i]].manifest.id;
        }
    }
    return count;
}
