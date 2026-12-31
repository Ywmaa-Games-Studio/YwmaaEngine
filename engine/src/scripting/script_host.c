#include "scripting/script_host.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/file_watch.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"
#include "scene/scene_tree.h"
#include "scripting/script_components.h"
#include "scripting/script_wasm.h"
#include "scripting/script_yscript.h"
#include "scripting/yhost_api.h"
#include "scripting/yscript_aot.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <string.h>

// How often the files are looked at.
#define RELOAD_INTERVAL 0.25

typedef struct SCRIPT_ENTRY {
    ASSET_ID id;
    char path[VFS_PATH_MAX];
    YSCRIPT_MODULE_HANDLE module;
    YSCRIPT_BACKEND_ID backend;
    FILE_LOOK loaded;  // the file as the module was made from it
    FILE_LOOK seen;    // the file at the last look
    u32 watch;         // io/file_watch.h, 0: none
    b8 is_broken;      // the file that is there doesn't load. Not tried again before it changes.
    char error[256];   // last load/reload error, "" when ok
} SCRIPT_ENTRY;

struct SCRIPT_HOST {
    SCRIPT_HOST_CONFIG config;
    YSCRIPT_RUNTIME* runtime;
    YSCRIPT_BACKEND_ID aot_backend;
    YSCRIPT_BACKEND_ID yscript_backend;
    YSCRIPT_BACKEND_ID wasm_backend;
    YSCRIPT_WORLD_HANDLE world;
    SCRIPT_WORLD_RUNNER* runner;

    SCRIPT_ENTRY* entries;
    u32 entry_count;
    u32 entry_capacity;
    u32 generation;
    f64 since_look;
};

static b8 path_ends_with(const char* path, const char* ending) {
    const u64 length = strlen(path), ending_length = strlen(ending);
    if (length < ending_length) return false;
    for (u64 i = 0; i < ending_length; ++i) {
        char c = path[length - ending_length + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ending[i]) return false;
    }
    return true;
}

static b8 resolve_default(void* user, ASSET_ID id, char* out_path, u32 path_size) {
    (void)user;
    ASSET_REGISTRY* registry = resource_system_registry();
    ASSET_INFO info;
    if (registry && asset_registry_get(registry, id, &info) && info.path && info.path[0] && !info.key[0]) {
        snprintf(out_path, path_size, "%s", info.path);
        return true;
    }
    char pak_path[VFS_PATH_MAX];
    if (vfs_pak_find_by_id("res", id, pak_path)) {
        snprintf(out_path, path_size, "%s", pak_path);
        return true;
    }
    return false;
}

SCRIPT_HOST* script_host_create(const SCRIPT_HOST_CONFIG* config) {
    SCRIPT_HOST* host = yallocate(sizeof(SCRIPT_HOST), MEMORY_TAG_GAME);
    if (!host) return 0;
    *host = (SCRIPT_HOST){.config = config ? *config : (SCRIPT_HOST_CONFIG){0}};
    if (!host->config.resolve) host->config.resolve = resolve_default;
    host->runtime = yscript_runtime_create(0);
    if (!host->runtime) {
        yfree(host);
        return 0;
    }
    // Always register zero-interpreter AOT backend first so stripped builds execute AOT scripts natively.
    (void)yscript_aot_backend_register(host->runtime, 0, &host->aot_backend);
    // A backend that isn't built in says so, and is left out.
    if (script_yscript_is_available()) (void)script_yscript_backend_register(host->runtime, 0, &host->yscript_backend);
    if (script_wasm_is_available()) (void)script_wasm_backend_register(host->runtime, 0, &host->wasm_backend);

    SCENE_TREE* tree = host->config.tree;
    if (tree) {
        host->world = yhost_world_register(host->runtime, &(YHOST_WORLD_BINDING){.world = tree->world,
                                                                                .tree = tree,
                                                                                .physics = host->config.physics,
                                                                                .audio = host->config.audio,
                                                                                .input_map = host->config.input_map,
                                                                                .input_snapshot = host->config.input_snapshot});
        host->runner = script_world_runner_create(host->runtime, host->world, tree->world, tree->script);
        if (!yscript_world_handle_is_valid(host->world) || !host->runner) {
            script_host_destroy(host);
            return 0;
        }
    }
    return host;
}

void script_host_destroy(SCRIPT_HOST* host) {
    if (!host) return;
    script_world_runner_destroy(host->runner);
    if (host->runtime) {
        for (u32 i = 0; i < host->entry_count; ++i) {
            if (yscript_module_handle_is_valid(host->entries[i].module)) (void)yscript_module_unload(host->runtime, host->entries[i].module);
            file_watch_remove(host->entries[i].watch);
        }
        if (yscript_world_handle_is_valid(host->world)) (void)yhost_world_unregister(host->world);
        yscript_runtime_destroy(host->runtime);
    }
    if (host->entries) yfree(host->entries);
    yfree(host);
}

static SCRIPT_ENTRY* entry_find(SCRIPT_HOST* host, ASSET_ID id) {
    for (u32 i = 0; i < host->entry_count; ++i) {
        if (asset_id_equal(host->entries[i].id, id)) return &host->entries[i];
    }
    return 0;
}

static SCRIPT_ENTRY* entry_add(SCRIPT_HOST* host, ASSET_ID id) {
    if (host->entry_count == host->entry_capacity) {
        const u32 capacity = host->entry_capacity ? host->entry_capacity * 2 : 8;
        SCRIPT_ENTRY* grown = yallocate((u64)capacity * sizeof(SCRIPT_ENTRY), MEMORY_TAG_GAME);
        if (!grown) return 0;
        if (host->entries) {
            memcpy(grown, host->entries, (u64)host->entry_count * sizeof(SCRIPT_ENTRY));
            yfree(host->entries);
        }
        host->entries = grown;
        host->entry_capacity = capacity;
    }
    SCRIPT_ENTRY* entry = &host->entries[host->entry_count++];
    *entry = (SCRIPT_ENTRY){.id = id};
    return entry;
}

// Reads the file and loads it, or loads it again. The module that was there stays if this fails.
static b8 entry_load(SCRIPT_HOST* host, SCRIPT_ENTRY* entry, yname backend_override) {
    const b8 is_wasm = entry->path[0] && path_ends_with(entry->path, ".wasm");
    const b8 force_vm = (backend_override != YNAME_NONE && strcmp(yname_string(backend_override), YSCRIPT_BACKEND_YSCRIPT_NAME) == 0);
    // Prefer AOT-compiled YScript modules when registered (works even if source was stripped and -Dscript-yscript=false).
    if (!is_wasm && !force_vm && host->aot_backend != YSCRIPT_BACKEND_ID_INVALID) {
        const YSCRIPT_AOT_MODULE* aot = yscript_aot_registry_find_by_id(entry->id);
        if (!aot && entry->path[0]) aot = yscript_aot_registry_find_by_path(entry->path);
        if (aot) {
            if (yscript_module_handle_is_valid(entry->module) && entry->backend == host->aot_backend) {
                entry->error[0] = 0;
                entry->is_broken = false;
                return true;
            }
            YSCRIPT_MODULE_HANDLE fresh = YSCRIPT_MODULE_HANDLE_INVALID;
            E_YSCRIPT_STATUS st = yscript_aot_module_load(host->runtime, host->aot_backend, aot, &fresh);
            if (st == YSCRIPT_OK) {
                if (yscript_module_handle_is_valid(entry->module)) (void)yscript_module_unload(host->runtime, entry->module);
                entry->module = fresh;
                entry->backend = host->aot_backend;
                entry->error[0] = 0;
                entry->is_broken = false;
                ++host->generation;
                return true;
            }
            snprintf(entry->error, sizeof(entry->error), "AOT load failed (%s).", yscript_status_name(st));
            PRINT_ERROR("AOT script '%s' failed to load: %s.", entry->path[0] ? entry->path : (aot->name ? aot->name : "<aot>"), yscript_status_name(st));
            entry->is_broken = true;
            return false;
        }
    }
    entry->loaded = entry->seen = file_look_get(entry->path);
    YSCRIPT_BACKEND_ID backend = is_wasm ? host->wasm_backend : host->yscript_backend;
    if (backend_override != YNAME_NONE) {
        const char* bname = yname_string(backend_override);
        if (bname && bname[0]) {
            const YSCRIPT_BACKEND_ID found = yscript_backend_find(host->runtime, bname);
            if (found != YSCRIPT_BACKEND_ID_INVALID) backend = found;
        }
    }
    if (backend == YSCRIPT_BACKEND_ID_INVALID) {
        snprintf(entry->error, sizeof(entry->error), "Backend '%s' is not available in this build.", is_wasm ? "wasm" : "yscript");
        PRINT_ERROR("Script '%s' can't run: this program was built without the %s backend.", entry->path, is_wasm ? "wasm" : "yscript");
        entry->is_broken = true;
        return false;
    }
    u64 size = 0;
    u8* bytes = filesystem_read_file(entry->path, &size);
    if (!bytes || size == 0) {
        snprintf(entry->error, sizeof(entry->error), "File '%s' could not be read.", entry->path);
        PRINT_ERROR("Script '%s' can't be read.", entry->path);
        if (bytes) yfree(bytes);
        entry->is_broken = true;
        return false;
    }
    const YSCRIPT_MODULE_DESC desc = {.asset_id = entry->id, .name = entry->path, .bytes = bytes, .byte_size = size, .path = entry->path, .capabilities = YSCRIPT_CAP_SAFE_DEFAULT};
    E_YSCRIPT_STATUS status;
    const b8 is_again = yscript_module_handle_is_valid(entry->module) && entry->backend == backend;
    if (is_again) {
        status = yscript_module_reload(host->runtime, entry->module, &desc);
    } else {
        YSCRIPT_MODULE_HANDLE fresh = YSCRIPT_MODULE_HANDLE_INVALID;
        status = yscript_module_load(host->runtime, backend, &desc, &fresh);
        if (status == YSCRIPT_OK) {
            if (yscript_module_handle_is_valid(entry->module)) (void)yscript_module_unload(host->runtime, entry->module);
            entry->module = fresh;
            entry->backend = backend;
        }
    }
    yfree(bytes);
    if (status != YSCRIPT_OK) {
        snprintf(entry->error, sizeof(entry->error), "%s (%s)%s", is_again ? "Reload failed" : "Load failed", yscript_status_name(status), is_again ? "; keeping previous version." : ".");
        PRINT_ERROR("Script '%s' %s: %s.%s", entry->path, is_again ? "can't be loaded again" : "can't be loaded", yscript_status_name(status), is_again ? " The one before goes on." : "");
        entry->is_broken = true;
        return false;
    }
    entry->error[0] = 0;
    entry->is_broken = false;
    ++host->generation;
    return true;
}

static b8 entry_is_managed_module(const SCRIPT_HOST* host, YSCRIPT_MODULE_HANDLE module) {
    if (!yscript_module_handle_is_valid(module)) return false;
    for (u32 i = 0; i < host->entry_count; ++i) {
        if (yscript_module_handle_equals(host->entries[i].module, module)) return true;
    }
    return false;
}

static SCRIPT_ENTRY* entry_get(SCRIPT_HOST* host, ASSET_ID script, yname backend_override) {
    if (!host || !asset_id_is_valid(script)) return 0;
    SCRIPT_ENTRY* entry = entry_find(host, script);
    if (entry) return entry;
    char path[VFS_PATH_MAX];
    if (!host->config.resolve(host->config.resolve_user, script, path, sizeof(path))) {
        const YSCRIPT_AOT_MODULE* aot = yscript_aot_registry_find_by_id(script);
        if (aot) {
            entry = entry_add(host, script);
            if (!entry) return 0;
            if (aot->path && aot->path[0]) snprintf(entry->path, sizeof(entry->path), "%s", aot->path);
            entry_load(host, entry, backend_override);
            return entry;
        }
        char text[UUID_TEXT_SIZE];
        asset_id_to_string(script, text);
        PRINT_ERROR("A script that an entity names is not among the assets: %s.", text);
        entry = entry_add(host, script);
        if (entry) {
            entry->is_broken = true;  // not asked again until refresh_paths
            snprintf(entry->error, sizeof(entry->error), "Script asset not found (%s).", text);
        }
        return entry;
    }
    entry = entry_add(host, script);
    if (!entry) return 0;
    snprintf(entry->path, sizeof(entry->path), "%s", path);
    if (host->config.watches_files) entry->watch = file_watch_add(path);
    entry_load(host, entry, backend_override);
    return entry;
}

b8 script_host_module_get(SCRIPT_HOST* host, ASSET_ID script, YSCRIPT_MODULE_HANDLE* out_module) {
    SCRIPT_ENTRY* entry = entry_get(host, script, YNAME_NONE);
    if (!entry || !yscript_module_handle_is_valid(entry->module)) return false;
    if (out_module) *out_module = entry->module;
    return true;
}

const YSTRUCT_DESC* script_host_schema(SCRIPT_HOST* host, ASSET_ID script) {
    YSCRIPT_MODULE_HANDLE module;
    return script_host_module_get(host, script, &module) ? yscript_module_reflect(host->runtime, module) : 0;
}

const char* script_host_error(const SCRIPT_HOST* host, ASSET_ID script) {
    if (!host || !asset_id_is_valid(script)) return "";
    const SCRIPT_ENTRY* entry = entry_find((SCRIPT_HOST*)host, script);
    return entry ? entry->error : "";
}

void script_host_refresh_paths(SCRIPT_HOST* host) {
    if (!host) return;
    for (u32 i = 0; i < host->entry_count; ++i) {
        SCRIPT_ENTRY* entry = &host->entries[i];
        char path[VFS_PATH_MAX];
        if (!host->config.resolve(host->config.resolve_user, entry->id, path, sizeof(path))) continue;
        if (entry->path[0] && strcmp(entry->path, path) == 0) continue;
        if (entry->watch) {
            file_watch_remove(entry->watch);
            entry->watch = 0;
        }
        snprintf(entry->path, sizeof(entry->path), "%s", path);
        if (host->config.watches_files) entry->watch = file_watch_add(path);
        (void)entry_load(host, entry, YNAME_NONE);
    }
}

// Gives the Script components the modules of their assets.
static void components_resolve(SCRIPT_HOST* host) {
    SCENE_TREE* tree = host->config.tree;
    if (!tree) return;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->script}});
    while (yquery_next(&query)) {
        SCRIPT_COMP* scripts = yquery_column(&query, tree->script);
        for (u32 i = 0; i < query.count; ++i) {
            SCRIPT_COMP* script = &scripts[i];
            if (!asset_id_is_valid(script->script_asset)) {
                if (entry_is_managed_module(host, script->module_handle)) {
                    script->module_handle = YSCRIPT_MODULE_HANDLE_INVALID;
                    script->created_called = false;
                }
                continue;
            }
            if (!script->enabled) continue;
            SCRIPT_ENTRY* entry = entry_get(host, script->script_asset, script->backend_name);
            if (!entry || !yscript_module_handle_is_valid(entry->module)) continue;
            // A module handle that isn't this one anymore (a copy from another scene, or switched asset) is changed.
            if (!yscript_module_handle_equals(script->module_handle, entry->module)) {
                script->module_handle = entry->module;
                script->created_called = false;
            }
        }
    }
}

u32 script_host_reload_changed(SCRIPT_HOST* host) {
    if (!host) return 0;
    u32 count = 0;
    for (u32 i = 0; i < host->entry_count; ++i) {
        SCRIPT_ENTRY* entry = &host->entries[i];
        if (!entry->path[0] || entry->backend == host->aot_backend) continue;
        const FILE_LOOK now = file_look_get(entry->path);
        if (file_look_is_same(now, entry->loaded)) {
            entry->seen = now;
            continue;
        }
        // Only when it stayed the same for one more look: a compiler or an editor that is still writing isn't finished.
        if (!file_look_is_same(now, entry->seen)) {
            entry->seen = now;
            continue;
        }
        if (!now.exists) continue;
        if (entry_load(host, entry, YNAME_NONE)) ++count;
    }
    return count;
}

b8 script_host_file_changed(SCRIPT_HOST* host, u32 watch) {
    if (!host || !watch) return false;
    for (u32 i = 0; i < host->entry_count; ++i) {
        SCRIPT_ENTRY* entry = &host->entries[i];
        if (entry->watch != watch) continue;
        char prev_error[sizeof(entry->error)];
        memcpy(prev_error, entry->error, sizeof(prev_error));
        const b8 ok = entry_load(host, entry, YNAME_NONE);
        return ok || strcmp(prev_error, entry->error) != 0;
    }
    return false;
}

u32 script_host_generation(const SCRIPT_HOST* host) {
    return host ? host->generation : 0;
}

void script_host_fixed_update(SCRIPT_HOST* host, f32 fixed_dt, f64 time, u64 step) {
    if (!host || !host->runner) return;
    components_resolve(host);
    script_world_runner_fixed_update(host->runner, fixed_dt, time, step);
}

void script_host_update(SCRIPT_HOST* host, f32 delta_time, f64 time, u64 frame) {
    if (!host || !host->runner) return;
    host->since_look += delta_time;
    if (host->since_look >= RELOAD_INTERVAL) {
        host->since_look = 0.0;
        (void)script_host_reload_changed(host);
    }
    components_resolve(host);
    script_world_runner_update(host->runner, delta_time, time, frame);
}

YSCRIPT_RUNTIME* script_host_runtime(SCRIPT_HOST* host) {
    return host ? host->runtime : 0;
}

u32 script_host_active_count(const SCRIPT_HOST* host) {
    return host && host->runner ? script_world_runner_active_count(host->runner) : 0;
}

u32 script_host_exec_trace(const SCRIPT_HOST* host, ASSET_ID script, u32* out_lines, u32 max_lines, u64* out_seq) {
    if (out_seq) *out_seq = 0;
    if (!host || !host->runtime || !host->config.tree || !asset_id_is_valid(script)) return 0;
    u32 total = 0;
    u64 max_seq = 0;
    u32 tmp[64];
    YQUERY query = yquery_begin(host->config.tree->world, &(YQUERY_DESC){.with = {host->config.tree->script}});
    while (yquery_next(&query)) {
        const SCRIPT_COMP* scripts = yquery_column(&query, host->config.tree->script);
        for (u32 i = 0; i < query.count; ++i) {
            if (!asset_id_equal(scripts[i].script_asset, script) || !yscript_instance_handle_is_valid(scripts[i].instance_handle)) continue;
            u64 seq = 0;
            const u32 n = script_yscript_instance_exec_trace(host->runtime, scripts[i].instance_handle, tmp, 64U, &seq);
            if (seq > max_seq) max_seq = seq;
            for (u32 k = 0; k < n; ++k) {
                b8 dup = false;
                if (out_lines) {
                    for (u32 j = 0; j < total; ++j) {
                        if (out_lines[j] == tmp[k]) {
                            dup = true;
                            break;
                        }
                    }
                    if (!dup && total < max_lines) out_lines[total++] = tmp[k];
                } else {
                    ++total;
                }
            }
        }
    }
    if (out_seq) *out_seq = max_seq;
    return total;
}

YSCRIPT_INSTANCE_HANDLE script_host_first_instance(const SCRIPT_HOST* host, ASSET_ID script) {
    if (!host || !host->runtime || !host->config.tree || !asset_id_is_valid(script)) return YSCRIPT_INSTANCE_HANDLE_INVALID;
    YQUERY query = yquery_begin(host->config.tree->world, &(YQUERY_DESC){.with = {host->config.tree->script}});
    while (yquery_next(&query)) {
        const SCRIPT_COMP* scripts = yquery_column(&query, host->config.tree->script);
        for (u32 i = 0; i < query.count; ++i) {
            if (asset_id_equal(scripts[i].script_asset, script) && yscript_instance_handle_is_valid(scripts[i].instance_handle)) {
                return scripts[i].instance_handle;
            }
        }
    }
    return YSCRIPT_INSTANCE_HANDLE_INVALID;
}

u32 script_host_debug_sync_breakpoints(SCRIPT_HOST* host, ASSET_ID script, const u32* lines, u32 count) {
    if (!host || !host->runtime || !host->config.tree || !asset_id_is_valid(script)) return 0;
    u32 updated = 0;
    YQUERY query = yquery_begin(host->config.tree->world, &(YQUERY_DESC){.with = {host->config.tree->script}});
    while (yquery_next(&query)) {
        const SCRIPT_COMP* scripts = yquery_column(&query, host->config.tree->script);
        for (u32 i = 0; i < query.count; ++i) {
            if (!asset_id_equal(scripts[i].script_asset, script) || !yscript_instance_handle_is_valid(scripts[i].instance_handle)) continue;
            if (script_yscript_debug_set_enabled(host->runtime, scripts[i].instance_handle, count > 0)) {
                (void)script_yscript_debug_set_breakpoints(host->runtime, scripts[i].instance_handle, lines, count);
                ++updated;
            }
        }
    }
    return updated;
}
