#include "scripting/yscript_backend.h"

#include "core/logger.h"
#include "scripting/yhost_api.h"

#include <string.h>

#define YSCRIPT_RETIRED_GENERATION 0xFFFFFFFFU

typedef struct YSCRIPT_BACKEND_SLOT {
    YSCRIPT_BACKEND_ID id;
    SCRIPT_BACKEND vtable;
    char name[64];
    b8 in_use;
} YSCRIPT_BACKEND_SLOT;

typedef struct YSCRIPT_MODULE_SLOT {
    u32 generation;
    b8 in_use;
    YSCRIPT_BACKEND_ID backend_id;
    void* impl;
    ASSET_ID asset_id;
    char name[64];
    u64 capabilities;
    u64 memory_cap_bytes;
    u64 tick_fuel_budget;
} YSCRIPT_MODULE_SLOT;

typedef struct YSCRIPT_INSTANCE_SLOT {
    u32 generation;
    b8 in_use;
    YSCRIPT_MODULE_HANDLE module;
    ENTITY_HANDLE entity;
    void* impl;
} YSCRIPT_INSTANCE_SLOT;

struct YSCRIPT_RUNTIME {
    ALLOCATOR allocator;

    YSCRIPT_BACKEND_SLOT* backends;
    u32 backend_count;
    u32 backend_capacity;
    YSCRIPT_BACKEND_ID next_backend_id;

    YSCRIPT_MODULE_SLOT* modules;
    u32 module_count;
    u32 module_capacity;

    YSCRIPT_INSTANCE_SLOT* instances;
    u32 instance_count;
    u32 instance_capacity;
};

static b8 grow_array(const ALLOCATOR* alloc, void** ptr, u32* capacity, u32 elem_size, u32 min_capacity) {
    if (min_capacity <= *capacity) return true;
    u32 new_cap = *capacity ? (*capacity * 2U) : 8U;
    while (new_cap < min_capacity) new_cap *= 2U;
    void* grown = allocator_reallocate(alloc, *ptr, (u64)(*capacity) * elem_size, (u64)new_cap * elem_size, 16, MEMORY_TAG_GAME);
    if (!grown) return false;
    *ptr = grown;
    *capacity = new_cap;
    return true;
}

static YSCRIPT_BACKEND_SLOT* backend_slot_find(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id) {
    if (!runtime || id == YSCRIPT_BACKEND_ID_INVALID) return 0;
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        if (runtime->backends[i].in_use && runtime->backends[i].id == id) return &runtime->backends[i];
    }
    return 0;
}

static const YSCRIPT_BACKEND_SLOT* backend_slot_find_const(const YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id) {
    if (!runtime || id == YSCRIPT_BACKEND_ID_INVALID) return 0;
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        if (runtime->backends[i].in_use && runtime->backends[i].id == id) return &runtime->backends[i];
    }
    return 0;
}

static YSCRIPT_MODULE_SLOT* module_slot_get(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE h) {
    if (!runtime || !yscript_module_handle_is_valid(h) || h.index >= runtime->module_count) return 0;
    YSCRIPT_MODULE_SLOT* slot = &runtime->modules[h.index];
    if (!slot->in_use || slot->generation != h.generation) return 0;
    return slot;
}

static const YSCRIPT_MODULE_SLOT* module_slot_get_const(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE h) {
    if (!runtime || !yscript_module_handle_is_valid(h) || h.index >= runtime->module_count) return 0;
    const YSCRIPT_MODULE_SLOT* slot = &runtime->modules[h.index];
    if (!slot->in_use || slot->generation != h.generation) return 0;
    return slot;
}

static YSCRIPT_INSTANCE_SLOT* instance_slot_get(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE h) {
    if (!runtime || !yscript_instance_handle_is_valid(h) || h.index >= runtime->instance_count) return 0;
    YSCRIPT_INSTANCE_SLOT* slot = &runtime->instances[h.index];
    if (!slot->in_use || slot->generation != h.generation) return 0;
    return slot;
}

static const YSCRIPT_INSTANCE_SLOT* instance_slot_get_const(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE h) {
    if (!runtime || !yscript_instance_handle_is_valid(h) || h.index >= runtime->instance_count) return 0;
    const YSCRIPT_INSTANCE_SLOT* slot = &runtime->instances[h.index];
    if (!slot->in_use || slot->generation != h.generation) return 0;
    return slot;
}

static void copy_name(char dst[64], const char* src) {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    u64 len = strlen(src);
    if (len >= 64) len = 63;
    memcpy(dst, src, (size_t)len);
    dst[len] = '\0';
}

const char* yscript_status_name(E_YSCRIPT_STATUS status) {
    switch (status) {
        case YSCRIPT_OK: return "OK";
        case YSCRIPT_ERR_INVALID_ARG: return "INVALID_ARG";
        case YSCRIPT_ERR_API_VERSION_MISMATCH: return "API_VERSION_MISMATCH";
        case YSCRIPT_ERR_BACKEND_NOT_FOUND: return "BACKEND_NOT_FOUND";
        case YSCRIPT_ERR_STALE_HANDLE: return "STALE_HANDLE";
        case YSCRIPT_ERR_CAPABILITY_DENIED: return "CAPABILITY_DENIED";
        case YSCRIPT_ERR_LOAD_FAILED: return "LOAD_FAILED";
        case YSCRIPT_ERR_NO_MEMORY: return "NO_MEMORY";
        case YSCRIPT_ERR_FUEL_EXHAUSTED: return "FUEL_EXHAUSTED";
        case YSCRIPT_ERR_RUNTIME_TRAP: return "RUNTIME_TRAP";
        case YSCRIPT_ERR_PROPERTY_NOT_FOUND: return "PROPERTY_NOT_FOUND";
        case YSCRIPT_ERR_NOT_SUPPORTED: return "NOT_SUPPORTED";
        case YSCRIPT_ERR_BUSY: return "BUSY";
        case YSCRIPT_STATUS_PAUSED: return "PAUSED";
        default: return "UNKNOWN";
    }
}

YSCRIPT_RUNTIME* yscript_runtime_create(const YSCRIPT_RUNTIME_CONFIG* config) {
    ALLOCATOR alloc = config ? config->allocator : (ALLOCATOR){0};
    YSCRIPT_RUNTIME* runtime = allocator_allocate(&alloc, sizeof(YSCRIPT_RUNTIME), _Alignof(YSCRIPT_RUNTIME), MEMORY_TAG_GAME);
    if (!runtime) return 0;
    runtime->allocator = alloc;
    runtime->next_backend_id = 1U;
    return runtime;
}

void yscript_runtime_destroy(YSCRIPT_RUNTIME* runtime) {
    if (!runtime) return;

    // Destroy all live instances first.
    for (u32 i = 0; i < runtime->instance_count; ++i) {
        YSCRIPT_INSTANCE_SLOT* inst = &runtime->instances[i];
        if (!inst->in_use) continue;
        YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
        YSCRIPT_BACKEND_SLOT* backend = mod ? backend_slot_find(runtime, mod->backend_id) : 0;
        if (backend && backend->vtable.destroy_instance) {
            backend->vtable.destroy_instance(backend->vtable.user_data, mod->impl, inst->impl);
        }
        inst->in_use = false;
        inst->impl = 0;
    }

    // Unload all live modules.
    for (u32 i = 0; i < runtime->module_count; ++i) {
        YSCRIPT_MODULE_SLOT* mod = &runtime->modules[i];
        if (!mod->in_use) continue;
        YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
        if (backend && backend->vtable.unload_module) {
            backend->vtable.unload_module(backend->vtable.user_data, mod->impl);
        }
        mod->in_use = false;
        mod->impl = 0;
    }

    // Shut down all registered backends.
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        YSCRIPT_BACKEND_SLOT* backend = &runtime->backends[i];
        if (!backend->in_use) continue;
        if (backend->vtable.shutdown) {
            backend->vtable.shutdown(backend->vtable.user_data);
        }
        backend->in_use = false;
    }

    // Unregister any host worlds bound to this runtime.
    yhost_worlds_unregister_runtime(runtime);

    ALLOCATOR alloc = runtime->allocator;
    allocator_free(&alloc, runtime->instances, (u64)runtime->instance_capacity * sizeof(YSCRIPT_INSTANCE_SLOT));
    allocator_free(&alloc, runtime->modules, (u64)runtime->module_capacity * sizeof(YSCRIPT_MODULE_SLOT));
    allocator_free(&alloc, runtime->backends, (u64)runtime->backend_capacity * sizeof(YSCRIPT_BACKEND_SLOT));
    allocator_free(&alloc, runtime, sizeof(YSCRIPT_RUNTIME));
}

const ALLOCATOR* yscript_runtime_allocator(const YSCRIPT_RUNTIME* runtime) {
    return runtime ? &runtime->allocator : 0;
}

// ---- Backends ----

E_YSCRIPT_STATUS yscript_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_BACKEND* backend, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime || !backend || !backend->name || !backend->name[0]) return YSCRIPT_ERR_INVALID_ARG;
    if (backend->api_version < YSCRIPT_API_VERSION_MIN || backend->api_version > YSCRIPT_API_VERSION) {
        PRINT_ERROR("Script backend '%s' has unsupported API version %u (expected %u..%u).",
                    backend->name, backend->api_version, YSCRIPT_API_VERSION_MIN, YSCRIPT_API_VERSION);
        return YSCRIPT_ERR_API_VERSION_MISMATCH;
    }
    if (!backend->load_module || !backend->unload_module || !backend->create_instance || !backend->destroy_instance || !backend->call_lifecycle) {
        PRINT_ERROR("Script backend '%s' is missing required vtable callbacks.", backend->name);
        return YSCRIPT_ERR_INVALID_ARG;
    }
    if (yscript_backend_find(runtime, backend->name) != YSCRIPT_BACKEND_ID_INVALID) {
        PRINT_WARNING("Script backend '%s' is already registered.", backend->name);
        return YSCRIPT_ERR_INVALID_ARG;
    }

    // Reuse a free slot if available.
    YSCRIPT_BACKEND_SLOT* slot = 0;
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        if (!runtime->backends[i].in_use) {
            slot = &runtime->backends[i];
            break;
        }
    }
    if (!slot) {
        if (!grow_array(&runtime->allocator, (void**)&runtime->backends, &runtime->backend_capacity, sizeof(YSCRIPT_BACKEND_SLOT), runtime->backend_count + 1U)) {
            return YSCRIPT_ERR_NO_MEMORY;
        }
        slot = &runtime->backends[runtime->backend_count++];
    }

    YSCRIPT_BACKEND_ID id = runtime->next_backend_id++;
    if (runtime->next_backend_id == YSCRIPT_BACKEND_ID_INVALID) runtime->next_backend_id = 1U;

    *slot = (YSCRIPT_BACKEND_SLOT){
        .id = id,
        .vtable = *backend,
        .in_use = true,
    };
    copy_name(slot->name, backend->name);
    slot->vtable.name = slot->name;
    if (out_id) *out_id = id;
    return YSCRIPT_OK;
}

E_YSCRIPT_STATUS yscript_backend_unregister(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id) {
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;

    // Unload all modules (and their live instances) belonging to this backend cleanly.
    for (u32 i = 0; i < runtime->module_count; ++i) {
        YSCRIPT_MODULE_SLOT* mod = &runtime->modules[i];
        if (!mod->in_use || mod->backend_id != id) continue;
        YSCRIPT_MODULE_HANDLE mh = {i, mod->generation};
        (void)yscript_module_unload(runtime, mh);
    }

    if (backend->vtable.shutdown) {
        backend->vtable.shutdown(backend->vtable.user_data);
    }
    backend->in_use = false;
    backend->id = YSCRIPT_BACKEND_ID_INVALID;
    return YSCRIPT_OK;
}

YSCRIPT_BACKEND_ID yscript_backend_find(const YSCRIPT_RUNTIME* runtime, const char* name) {
    if (!runtime || !name || !name[0]) return YSCRIPT_BACKEND_ID_INVALID;
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        if (runtime->backends[i].in_use && strcmp(runtime->backends[i].name, name) == 0) {
            return runtime->backends[i].id;
        }
    }
    return YSCRIPT_BACKEND_ID_INVALID;
}

const char* yscript_backend_name(const YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID id) {
    const YSCRIPT_BACKEND_SLOT* backend = backend_slot_find_const(runtime, id);
    return backend ? backend->name : 0;
}

u32 yscript_backend_count(const YSCRIPT_RUNTIME* runtime) {
    if (!runtime) return 0;
    u32 count = 0;
    for (u32 i = 0; i < runtime->backend_count; ++i) {
        if (runtime->backends[i].in_use) ++count;
    }
    return count;
}

// ---- Modules ----

E_YSCRIPT_STATUS yscript_module_load(YSCRIPT_RUNTIME* runtime, YSCRIPT_BACKEND_ID backend_id, const YSCRIPT_MODULE_DESC* desc, YSCRIPT_MODULE_HANDLE* out_module) {
    if (!runtime || !desc || !out_module) return YSCRIPT_ERR_INVALID_ARG;
    *out_module = YSCRIPT_MODULE_HANDLE_INVALID;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;

    void* impl = 0;
    E_YSCRIPT_STATUS st = backend->vtable.load_module(backend->vtable.user_data, desc, &impl);
    if (st != YSCRIPT_OK) return st;

    if (backend->vtable.reflect_properties) {
        const YSTRUCT_DESC* schema = backend->vtable.reflect_properties(backend->vtable.user_data, impl);
        if (schema && !ystruct_check(schema)) {
            backend->vtable.unload_module(backend->vtable.user_data, impl);
            return YSCRIPT_ERR_LOAD_FAILED;
        }
    }

    u32 index = runtime->module_count;
    for (u32 i = 0; i < runtime->module_count; ++i) {
        if (!runtime->modules[i].in_use && runtime->modules[i].generation < YSCRIPT_RETIRED_GENERATION) {
            index = i;
            break;
        }
    }
    if (index == runtime->module_count) {
        if (!grow_array(&runtime->allocator, (void**)&runtime->modules, &runtime->module_capacity, sizeof(YSCRIPT_MODULE_SLOT), runtime->module_count + 1U)) {
            backend->vtable.unload_module(backend->vtable.user_data, impl);
            return YSCRIPT_ERR_NO_MEMORY;
        }
        ++runtime->module_count;
    }

    YSCRIPT_MODULE_SLOT* slot = &runtime->modules[index];
    u32 gen = slot->generation ? slot->generation : 1U;
    *slot = (YSCRIPT_MODULE_SLOT){
        .generation = gen,
        .in_use = true,
        .backend_id = backend_id,
        .impl = impl,
        .asset_id = desc->asset_id,
        .capabilities = desc->capabilities,
        .memory_cap_bytes = desc->memory_cap_bytes,
        .tick_fuel_budget = desc->tick_fuel_budget,
    };
    copy_name(slot->name, desc->name);
    *out_module = (YSCRIPT_MODULE_HANDLE){index, gen};
    return YSCRIPT_OK;
}

E_YSCRIPT_STATUS yscript_module_unload(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;

    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    // Destroy all live instances referencing this module first.
    for (u32 i = 0; i < runtime->instance_count; ++i) {
        YSCRIPT_INSTANCE_SLOT* inst = &runtime->instances[i];
        if (!inst->in_use || !yscript_module_handle_equals(inst->module, module)) continue;
        if (backend && backend->vtable.destroy_instance) {
            backend->vtable.destroy_instance(backend->vtable.user_data, mod->impl, inst->impl);
        }
        inst->in_use = false;
        inst->impl = 0;
        inst->module = YSCRIPT_MODULE_HANDLE_INVALID;
        inst->entity = ENTITY_HANDLE_INVALID;
        inst->generation = (inst->generation < YSCRIPT_RETIRED_GENERATION) ? (inst->generation + 1U) : YSCRIPT_RETIRED_GENERATION;
    }

    if (backend && backend->vtable.unload_module) {
        backend->vtable.unload_module(backend->vtable.user_data, mod->impl);
    }
    mod->in_use = false;
    mod->impl = 0;
    mod->backend_id = YSCRIPT_BACKEND_ID_INVALID;
    mod->generation = (mod->generation < YSCRIPT_RETIRED_GENERATION) ? (mod->generation + 1U) : YSCRIPT_RETIRED_GENERATION;
    return YSCRIPT_OK;
}

typedef struct RELOAD_SNAPSHOT {
    u32 instance_index;
    void* buffer;
    u32 buffer_size;
} RELOAD_SNAPSHOT;

static void free_reload_snapshots(const ALLOCATOR* alloc, RELOAD_SNAPSHOT* snaps, u32 count, YSTRUCT_DESC* old_desc_copy, u64 old_desc_size) {
    if (snaps) {
        for (u32 i = 0; i < count; ++i) {
            if (snaps[i].buffer) allocator_free(alloc, snaps[i].buffer, snaps[i].buffer_size);
        }
        allocator_free(alloc, snaps, (u64)count * sizeof(RELOAD_SNAPSHOT));
    }
    if (old_desc_copy) {
        ystruct_free(old_desc_copy, alloc, old_desc_size);
    }
}

E_YSCRIPT_STATUS yscript_module_reload(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, const YSCRIPT_MODULE_DESC* new_desc) {
    if (!runtime || !new_desc) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;

    const ALLOCATOR* alloc = &runtime->allocator;

    // 1. Snapshot old YSTRUCT_DESC (copied so it survives unload) and every live instance's properties.
    const YSTRUCT_DESC* old_schema = backend->vtable.reflect_properties
        ? backend->vtable.reflect_properties(backend->vtable.user_data, mod->impl)
        : 0;
    YSTRUCT_DESC* old_desc_copy = 0;
    u64 old_desc_size = 0;
    if (old_schema) {
        old_desc_copy = ystruct_copy(old_schema, alloc, MEMORY_TAG_GAME, &old_desc_size);
        if (!old_desc_copy) return YSCRIPT_ERR_NO_MEMORY;
    }

    u32 live_count = 0;
    for (u32 i = 0; i < runtime->instance_count; ++i) {
        if (runtime->instances[i].in_use && yscript_module_handle_equals(runtime->instances[i].module, module)) {
            ++live_count;
        }
    }

    RELOAD_SNAPSHOT* snaps = 0;
    if (live_count > 0) {
        snaps = allocator_allocate(alloc, (u64)live_count * sizeof(RELOAD_SNAPSHOT), _Alignof(RELOAD_SNAPSHOT), MEMORY_TAG_GAME);
        if (!snaps) {
            free_reload_snapshots(alloc, 0, 0, old_desc_copy, old_desc_size);
            return YSCRIPT_ERR_NO_MEMORY;
        }
        u32 idx = 0;
        for (u32 i = 0; i < runtime->instance_count; ++i) {
            YSCRIPT_INSTANCE_SLOT* inst = &runtime->instances[i];
            if (!inst->in_use || !yscript_module_handle_equals(inst->module, module)) continue;
            snaps[idx].instance_index = i;
            if (old_desc_copy && old_desc_copy->size > 0 && backend->vtable.property_buffer_get) {
                u32 align = old_desc_copy->alignment ? old_desc_copy->alignment : 1U;
                void* buf = allocator_allocate(alloc, old_desc_copy->size, align, MEMORY_TAG_GAME);
                if (!buf) {
                    free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
                    return YSCRIPT_ERR_NO_MEMORY;
                }
                snaps[idx].buffer = buf;
                snaps[idx].buffer_size = old_desc_copy->size;
                E_YSCRIPT_STATUS st = backend->vtable.property_buffer_get(backend->vtable.user_data, mod->impl, inst->impl, buf, old_desc_copy->size);
                if (st != YSCRIPT_OK) {
                    free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
                    return st;
                }
            }
            ++idx;
        }
    }

    // 2. Load replacement module (in-place if reload_module provided, else swap).
    void* old_impl = mod->impl;
    void* new_impl = old_impl;
    b8 in_place = (backend->vtable.reload_module != 0);
    E_YSCRIPT_STATUS load_status = YSCRIPT_OK;
    if (in_place) {
        load_status = backend->vtable.reload_module(backend->vtable.user_data, mod->impl, new_desc);
    } else {
        load_status = backend->vtable.load_module(backend->vtable.user_data, new_desc, &new_impl);
    }
    if (load_status != YSCRIPT_OK) {
        free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
        return load_status;
    }

    // 3. Validate new schema.
    const YSTRUCT_DESC* new_schema = backend->vtable.reflect_properties
        ? backend->vtable.reflect_properties(backend->vtable.user_data, new_impl)
        : 0;
    if (new_schema && !ystruct_check(new_schema)) {
        if (!in_place) backend->vtable.unload_module(backend->vtable.user_data, new_impl);
        free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
        return YSCRIPT_ERR_LOAD_FAILED;
    }

    // 4. Recreate instance impls if not in-place (preserving each YSCRIPT_INSTANCE_HANDLE) and migrate properties.
    void* new_buf = 0;
    u32 new_buf_size = (new_schema && new_schema->size > 0) ? new_schema->size : 0;
    if (live_count > 0 && old_desc_copy && new_schema && new_buf_size > 0 && backend->vtable.property_buffer_set) {
        u32 align = new_schema->alignment ? new_schema->alignment : 1U;
        new_buf = allocator_allocate(alloc, new_buf_size, align, MEMORY_TAG_GAME);
        if (!new_buf) {
            if (!in_place) backend->vtable.unload_module(backend->vtable.user_data, new_impl);
            free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
            return YSCRIPT_ERR_NO_MEMORY;
        }
    }

    for (u32 i = 0; i < live_count; ++i) {
        YSCRIPT_INSTANCE_SLOT* inst = &runtime->instances[snaps[i].instance_index];
        if (!in_place) {
            void* created = 0;
            E_YSCRIPT_STATUS st = backend->vtable.create_instance(backend->vtable.user_data, new_impl, inst->entity, &created);
            if (st == YSCRIPT_OK) {
                backend->vtable.destroy_instance(backend->vtable.user_data, old_impl, inst->impl);
                inst->impl = created;
            } else {
                PRINT_WARNING("Script hot-reload failed to recreate instance %u for entity %u: %s.",
                              snaps[i].instance_index, inst->entity.index, yscript_status_name(st));
                continue;
            }
        }
        if (new_buf && snaps[i].buffer) {
            ystruct_convert(old_desc_copy, snaps[i].buffer, new_schema, new_buf);
            E_YSCRIPT_STATUS st = backend->vtable.property_buffer_set(backend->vtable.user_data, new_impl, inst->impl, new_buf, new_buf_size);
            if (st != YSCRIPT_OK) {
                PRINT_WARNING("Script hot-reload failed to restore properties for instance %u: %s.",
                              snaps[i].instance_index, yscript_status_name(st));
            }
        }
    }

    if (new_buf) allocator_free(alloc, new_buf, new_buf_size);
    if (!in_place && backend->vtable.unload_module) {
        backend->vtable.unload_module(backend->vtable.user_data, old_impl);
    }

    mod->impl = new_impl;
    mod->asset_id = new_desc->asset_id;
    mod->capabilities = new_desc->capabilities;
    mod->memory_cap_bytes = new_desc->memory_cap_bytes;
    mod->tick_fuel_budget = new_desc->tick_fuel_budget;
    if (new_desc->name) copy_name(mod->name, new_desc->name);

    free_reload_snapshots(alloc, snaps, live_count, old_desc_copy, old_desc_size);
    return YSCRIPT_OK;
}

b8 yscript_module_is_valid(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    return module_slot_get_const(runtime, module) != 0;
}

const YSTRUCT_DESC* yscript_module_reflect(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const YSCRIPT_MODULE_SLOT* mod = module_slot_get_const(runtime, module);
    if (!mod) return 0;
    const YSCRIPT_BACKEND_SLOT* backend = backend_slot_find_const(runtime, mod->backend_id);
    if (!backend || !backend->vtable.reflect_properties) return 0;
    return backend->vtable.reflect_properties(backend->vtable.user_data, mod->impl);
}

u64 yscript_module_capabilities(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const YSCRIPT_MODULE_SLOT* mod = module_slot_get_const(runtime, module);
    return mod ? mod->capabilities : YSCRIPT_CAP_NONE;
}

YSCRIPT_BACKEND_ID yscript_module_backend(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const YSCRIPT_MODULE_SLOT* mod = module_slot_get_const(runtime, module);
    return mod ? mod->backend_id : YSCRIPT_BACKEND_ID_INVALID;
}

// ---- Instances ----

E_YSCRIPT_STATUS yscript_instance_create(YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, ENTITY_HANDLE entity, YSCRIPT_INSTANCE_HANDLE* out_instance) {
    if (!runtime || !out_instance) return YSCRIPT_ERR_INVALID_ARG;
    *out_instance = YSCRIPT_INSTANCE_HANDLE_INVALID;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;

    void* impl = 0;
    E_YSCRIPT_STATUS st = backend->vtable.create_instance(backend->vtable.user_data, mod->impl, entity, &impl);
    if (st != YSCRIPT_OK) return st;

    u32 index = runtime->instance_count;
    for (u32 i = 0; i < runtime->instance_count; ++i) {
        if (!runtime->instances[i].in_use && runtime->instances[i].generation < YSCRIPT_RETIRED_GENERATION) {
            index = i;
            break;
        }
    }
    if (index == runtime->instance_count) {
        if (!grow_array(&runtime->allocator, (void**)&runtime->instances, &runtime->instance_capacity, sizeof(YSCRIPT_INSTANCE_SLOT), runtime->instance_count + 1U)) {
            backend->vtable.destroy_instance(backend->vtable.user_data, mod->impl, impl);
            return YSCRIPT_ERR_NO_MEMORY;
        }
        ++runtime->instance_count;
    }

    YSCRIPT_INSTANCE_SLOT* slot = &runtime->instances[index];
    u32 gen = slot->generation ? slot->generation : 1U;
    *slot = (YSCRIPT_INSTANCE_SLOT){
        .generation = gen,
        .in_use = true,
        .module = module,
        .entity = entity,
        .impl = impl,
    };
    *out_instance = (YSCRIPT_INSTANCE_HANDLE){index, gen};
    return YSCRIPT_OK;
}

E_YSCRIPT_STATUS yscript_instance_destroy(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;

    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    YSCRIPT_BACKEND_SLOT* backend = mod ? backend_slot_find(runtime, mod->backend_id) : 0;
    if (backend && backend->vtable.destroy_instance) {
        backend->vtable.destroy_instance(backend->vtable.user_data, mod->impl, inst->impl);
    }

    inst->in_use = false;
    inst->impl = 0;
    inst->module = YSCRIPT_MODULE_HANDLE_INVALID;
    inst->entity = ENTITY_HANDLE_INVALID;
    inst->generation = (inst->generation < YSCRIPT_RETIRED_GENERATION) ? (inst->generation + 1U) : YSCRIPT_RETIRED_GENERATION;
    return YSCRIPT_OK;
}

b8 yscript_instance_is_valid(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    return instance_slot_get_const(runtime, instance) != 0;
}

E_YSCRIPT_STATUS yscript_instance_call(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    if (!runtime || !args) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;

    YSCRIPT_CALL_ARGS effective = *args;
    if (!entity_handle_is_valid(effective.entity)) effective.entity = inst->entity;
    if (effective.fuel_budget == 0) effective.fuel_budget = mod->tick_fuel_budget;

    b8 pushed = false;
    if (yscript_world_handle_is_valid(effective.world)) {
        E_YSCRIPT_STATUS cap_st = yhost_capability_push(effective.world, mod->capabilities);
        if (cap_st != YSCRIPT_OK) return cap_st;
        pushed = true;
    }

    E_YSCRIPT_STATUS st = backend->vtable.call_lifecycle(backend->vtable.user_data, mod->impl, inst->impl, hook, &effective);

    if (pushed) {
        (void)yhost_capability_pop(effective.world);
    }
    return st;
}

ENTITY_HANDLE yscript_instance_entity(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    const YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get_const(runtime, instance);
    return inst ? inst->entity : ENTITY_HANDLE_INVALID;
}

YSCRIPT_MODULE_HANDLE yscript_instance_module(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    const YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get_const(runtime, instance);
    return inst ? inst->module : YSCRIPT_MODULE_HANDLE_INVALID;
}

// ---- Reflected properties ----

E_YSCRIPT_STATUS yscript_instance_property_get(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name, void* out_value, u32 value_size) {
    if (!runtime || prop_name == YNAME_NONE || !out_value) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;
    if (!backend->vtable.reflect_properties || !backend->vtable.property_buffer_get) return YSCRIPT_ERR_NOT_SUPPORTED;

    const YSTRUCT_DESC* schema = backend->vtable.reflect_properties(backend->vtable.user_data, mod->impl);
    if (!schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    const YPROPERTY_DESC* prop = ystruct_property_find(schema, prop_name);
    if (!prop) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (value_size != prop->size) return YSCRIPT_ERR_INVALID_ARG;

    u32 align = schema->alignment ? schema->alignment : 1U;
    void* buf = allocator_allocate(&runtime->allocator, schema->size, align, MEMORY_TAG_GAME);
    if (!buf) return YSCRIPT_ERR_NO_MEMORY;

    E_YSCRIPT_STATUS st = backend->vtable.property_buffer_get(backend->vtable.user_data, mod->impl, inst->impl, buf, schema->size);
    if (st == YSCRIPT_OK) {
        memcpy(out_value, yproperty_get(prop, buf), prop->size);
    }
    allocator_free(&runtime->allocator, buf, schema->size);
    return st;
}

E_YSCRIPT_STATUS yscript_instance_property_set(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name, const void* value, u32 value_size) {
    if (!runtime || prop_name == YNAME_NONE || !value) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;
    if (!backend->vtable.reflect_properties || !backend->vtable.property_buffer_get || !backend->vtable.property_buffer_set) return YSCRIPT_ERR_NOT_SUPPORTED;

    const YSTRUCT_DESC* schema = backend->vtable.reflect_properties(backend->vtable.user_data, mod->impl);
    if (!schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    const YPROPERTY_DESC* prop = ystruct_property_find(schema, prop_name);
    if (!prop) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    if (value_size != prop->size) return YSCRIPT_ERR_INVALID_ARG;

    u32 align = schema->alignment ? schema->alignment : 1U;
    void* buf = allocator_allocate(&runtime->allocator, schema->size, align, MEMORY_TAG_GAME);
    if (!buf) return YSCRIPT_ERR_NO_MEMORY;

    E_YSCRIPT_STATUS st = backend->vtable.property_buffer_get(backend->vtable.user_data, mod->impl, inst->impl, buf, schema->size);
    if (st == YSCRIPT_OK) {
        yproperty_set(prop, buf, value);
        st = backend->vtable.property_buffer_set(backend->vtable.user_data, mod->impl, inst->impl, buf, schema->size);
    }
    allocator_free(&runtime->allocator, buf, schema->size);
    return st;
}

E_YSCRIPT_STATUS yscript_instance_property_reset(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, yname prop_name) {
    if (!runtime || prop_name == YNAME_NONE) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;
    if (!backend->vtable.reflect_properties || !backend->vtable.property_buffer_get || !backend->vtable.property_buffer_set) return YSCRIPT_ERR_NOT_SUPPORTED;

    const YSTRUCT_DESC* schema = backend->vtable.reflect_properties(backend->vtable.user_data, mod->impl);
    if (!schema || !schema->default_value) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;
    const YPROPERTY_DESC* prop = ystruct_property_find(schema, prop_name);
    if (!prop) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;

    u32 align = schema->alignment ? schema->alignment : 1U;
    void* buf = allocator_allocate(&runtime->allocator, schema->size, align, MEMORY_TAG_GAME);
    if (!buf) return YSCRIPT_ERR_NO_MEMORY;

    E_YSCRIPT_STATUS st = backend->vtable.property_buffer_get(backend->vtable.user_data, mod->impl, inst->impl, buf, schema->size);
    if (st == YSCRIPT_OK) {
        yproperty_reset(prop, schema, buf);
        st = backend->vtable.property_buffer_set(backend->vtable.user_data, mod->impl, inst->impl, buf, schema->size);
    }
    allocator_free(&runtime->allocator, buf, schema->size);
    return st;
}

// ---- Snapshots ----

E_YSCRIPT_STATUS yscript_instance_snapshot_save(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, void* out_buf, u64 cap, u64* out_size) {
    if (!runtime || !out_size) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;
    if (!backend->vtable.snapshot_save) return YSCRIPT_ERR_NOT_SUPPORTED;
    return backend->vtable.snapshot_save(backend->vtable.user_data, mod->impl, inst->impl, out_buf, cap, out_size);
}

E_YSCRIPT_STATUS yscript_instance_snapshot_restore(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, const void* buf, u64 size) {
    if (!runtime || (!buf && size > 0)) return YSCRIPT_ERR_INVALID_ARG;
    YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_MODULE_SLOT* mod = module_slot_get(runtime, inst->module);
    if (!mod) return YSCRIPT_ERR_STALE_HANDLE;
    YSCRIPT_BACKEND_SLOT* backend = backend_slot_find(runtime, mod->backend_id);
    if (!backend) return YSCRIPT_ERR_BACKEND_NOT_FOUND;
    if (!backend->vtable.snapshot_restore) return YSCRIPT_ERR_NOT_SUPPORTED;
    return backend->vtable.snapshot_restore(backend->vtable.user_data, mod->impl, inst->impl, buf, size);
}

void* yscript_module_impl_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const YSCRIPT_MODULE_SLOT* mod = module_slot_get_const(runtime, module);
    return mod ? mod->impl : 0;
}

void* yscript_instance_impl_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance) {
    const YSCRIPT_INSTANCE_SLOT* inst = instance_slot_get_const(runtime, instance);
    return inst ? inst->impl : 0;
}

