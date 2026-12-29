#include "scripting/script_native.h"

#include "core/logger.h"
#include "scene/scene_tree.h"

#include <stdio.h>
#include <string.h>

typedef struct SCRIPT_NATIVE_COMPONENT_ENTRY {
    SCRIPT_NATIVE_COMPONENT_INFO info;
    YSTRUCT_DESC* schema_copy;
    u64 schema_size;
} SCRIPT_NATIVE_COMPONENT_ENTRY;

typedef struct SCRIPT_NATIVE_MODULE {
    E_SCRIPT_NATIVE_KIND kind;
    char name[64];

    // GAME_LIB state (FILE / STATIC).
    GAME_LIB_LOADED loaded;
    GAME_LIB functions;
    SCRIPT_NATIVE_COMPONENT_ENTRY* components;
    u32 component_count;

    // BEHAVIOR state.
    YNATIVE_SCRIPT_DESC behavior;
    YSTRUCT_DESC* behavior_schema;
    u64 behavior_schema_size;
    u32 state_size;
    u32 state_align;
} SCRIPT_NATIVE_MODULE;

typedef struct SCRIPT_NATIVE_INSTANCE {
    ENTITY_HANDLE entity;
    GAME* bound_game;  // For GAME_LIB_* instances.
    void* state;       // For BEHAVIOR instances.
    u32 state_size;
    u32 state_align;
} SCRIPT_NATIVE_INSTANCE;

typedef struct SCRIPT_NATIVE_CONTEXT {
    ALLOCATOR allocator;
    SCRIPT_NATIVE_CONFIG config;
} SCRIPT_NATIVE_CONTEXT;

static void write_problem(const SCRIPT_NATIVE_LOAD_PARAMS* params, const char* msg) {
    if (params && params->out_problem && params->problem_size > 0 && msg) {
        snprintf(params->out_problem, (size_t)params->problem_size, "%s", msg);
    }
}

static void copy_text(char* dst, u64 dst_size, const char* src) {
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    u64 len = strlen(src);
    if (len >= dst_size) len = dst_size - 1U;
    memcpy(dst, src, (size_t)len);
    dst[len] = '\0';
}

static u32 normalize_align(u32 alignment) {
    if (alignment == 0) return 16U;
    // Round up to power of two if needed.
    u32 a = 1U;
    while (a < alignment && a < 64U) a <<= 1U;
    return a;
}

static void free_components(const ALLOCATOR* alloc, SCRIPT_NATIVE_COMPONENT_ENTRY* items, u32 count) {
    if (!items) return;
    for (u32 i = 0; i < count; ++i) {
        if (items[i].schema_copy) {
            ystruct_free(items[i].schema_copy, alloc, items[i].schema_size);
        }
    }
    allocator_free(alloc, items, (u64)count * sizeof(SCRIPT_NATIVE_COMPONENT_ENTRY));
}

static E_YSCRIPT_STATUS discover_components(
    const ALLOCATOR* alloc,
    const GAME_LIB* functions,
    SCRIPT_NATIVE_COMPONENT_ENTRY** out_items,
    u32* out_count,
    char* out_problem,
    u64 problem_size) {
    *out_items = 0;
    *out_count = 0;
    if (!functions || !functions->types_register) return YSCRIPT_OK;

    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) {
        if (out_problem && problem_size > 0) snprintf(out_problem, (size_t)problem_size, "there is no memory to try it");
        return YSCRIPT_ERR_NO_MEMORY;
    }

    const u32 engine_count = tree->engine_component_count;
    const char** engine_names = allocator_allocate(alloc, (u64)(engine_count + 1U) * sizeof(const char*), _Alignof(const char*), MEMORY_TAG_GAME);
    if (!engine_names) {
        scene_tree_destroy(tree);
        if (out_problem && problem_size > 0) snprintf(out_problem, (size_t)problem_size, "there is no memory to try it");
        return YSCRIPT_ERR_NO_MEMORY;
    }
    for (u32 i = 1; i <= engine_count; ++i) {
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, (COMPONENT_ID)i);
        engine_names[i] = desc ? desc->name : 0;
    }

    E_YSCRIPT_STATUS status = YSCRIPT_OK;
    if (!functions->types_register(tree->world)) {
        if (out_problem && problem_size > 0) {
            snprintf(out_problem, (size_t)problem_size, "it couldn't register its component types. The console may say why");
        }
        status = YSCRIPT_ERR_LOAD_FAILED;
    }
    for (u32 i = 1; i <= engine_count && status == YSCRIPT_OK; ++i) {
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, (COMPONENT_ID)i);
        if ((desc ? desc->name : 0) != engine_names[i]) {
            if (out_problem && problem_size > 0) {
                snprintf(out_problem, (size_t)problem_size, "it has a component type with the name of one of the engine's");
            }
            status = YSCRIPT_ERR_LOAD_FAILED;
        }
    }
    allocator_free(alloc, engine_names, (u64)(engine_count + 1U) * sizeof(const char*));

    if (status == YSCRIPT_OK) {
        const u32 total = yworld_component_count(tree->world);
        const u32 custom_count = (total > engine_count) ? (total - engine_count) : 0U;
        if (custom_count > 0) {
            SCRIPT_NATIVE_COMPONENT_ENTRY* entries = allocator_allocate(
                alloc,
                (u64)custom_count * sizeof(SCRIPT_NATIVE_COMPONENT_ENTRY),
                _Alignof(SCRIPT_NATIVE_COMPONENT_ENTRY),
                MEMORY_TAG_GAME);
            if (!entries) {
                status = YSCRIPT_ERR_NO_MEMORY;
            } else {
                for (u32 i = 0; i < custom_count; ++i) {
                    const COMPONENT_DESC* desc = yworld_component_desc(tree->world, (COMPONENT_ID)(engine_count + 1U + i));
                    SCRIPT_NATIVE_COMPONENT_ENTRY* entry = &entries[i];
                    if (!desc) continue;
                    copy_text(entry->info.name, sizeof(entry->info.name), desc->name);
                    copy_text(entry->info.old_name, sizeof(entry->info.old_name), desc->old_name);
                    copy_text(entry->info.description, sizeof(entry->info.description), desc->description);
                    entry->info.size = desc->size;
                    entry->info.alignment = desc->alignment;
                    entry->info.has_drop = (desc->drop != 0);
                    if (desc->properties) {
                        u64 schema_size = 0;
                        YSTRUCT_DESC* copy = ystruct_copy(desc->properties, alloc, MEMORY_TAG_GAME, &schema_size);
                        if (!copy) {
                            free_components(alloc, entries, custom_count);
                            entries = 0;
                            status = YSCRIPT_ERR_NO_MEMORY;
                            break;
                        }
                        entry->schema_copy = copy;
                        entry->schema_size = schema_size;
                        entry->info.properties = copy;
                    }
                }
                if (status == YSCRIPT_OK) {
                    *out_items = entries;
                    *out_count = custom_count;
                }
            }
        }
    }

    scene_tree_destroy(tree);
    return status;
}

static E_YSCRIPT_STATUS check_game_lib_version(const GAME_LIB* lib, char* out_problem, u64 problem_size) {
    if (!lib) return YSCRIPT_ERR_INVALID_ARG;
    if (lib->api_version < GAME_LIB_API_VERSION_OLDEST || lib->api_version > GAME_LIB_API_VERSION) {
        if (out_problem && problem_size > 0) {
            snprintf(out_problem, (size_t)problem_size,
                     "it was built for version %u of the engine's interface, and this program has %u. Build it again",
                     lib->api_version, GAME_LIB_API_VERSION);
        }
        return YSCRIPT_ERR_API_VERSION_MISMATCH;
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS load_game_lib_payload(
    const ALLOCATOR* alloc,
    const YSCRIPT_MODULE_DESC* desc,
    const SCRIPT_NATIVE_LOAD_PARAMS* params,
    GAME_LIB_LOADED* out_loaded,
    GAME_LIB* out_functions,
    SCRIPT_NATIVE_COMPONENT_ENTRY** out_components,
    u32* out_component_count) {
    *out_loaded = (GAME_LIB_LOADED){0};
    *out_functions = (GAME_LIB){0};
    *out_components = 0;
    *out_component_count = 0;

    char problem[384] = {0};
    E_YSCRIPT_STATUS st = YSCRIPT_OK;

    if (params->kind == SCRIPT_NATIVE_KIND_GAME_LIB_STATIC) {
        if (!params->static_lib) {
            write_problem(params, "missing GAME_LIB pointer");
            return YSCRIPT_ERR_INVALID_ARG;
        }
        st = check_game_lib_version(params->static_lib, problem, sizeof(problem));
        if (st == YSCRIPT_OK) {
            *out_functions = *params->static_lib;
        }
    } else if (params->kind == SCRIPT_NATIVE_KIND_GAME_LIB_FILE) {
#ifdef YSCRIPT_STANDALONE
        (void)desc;
        snprintf(problem, sizeof(problem), "dynamic GAME_LIB loading is unavailable in standalone builds");
        st = YSCRIPT_ERR_NOT_SUPPORTED;
#else
        if (!params->project || !desc->name || !desc->name[0] || !desc->path || !desc->path[0]) {
            write_problem(params, "missing project, library name, or path");
            return YSCRIPT_ERR_INVALID_ARG;
        }
        if (!game_lib_load(params->project, desc->name, desc->path, out_loaded, problem, sizeof(problem))) {
            st = strstr(problem, "version ") ? YSCRIPT_ERR_API_VERSION_MISMATCH : YSCRIPT_ERR_LOAD_FAILED;
        } else {
            *out_functions = out_loaded->functions;
        }
#endif
    } else {
        return YSCRIPT_ERR_INVALID_ARG;
    }

    if (st == YSCRIPT_OK) {
        st = discover_components(alloc, out_functions, out_components, out_component_count, problem, sizeof(problem));
        if (st != YSCRIPT_OK) {
#ifndef YSCRIPT_STANDALONE
            if (params->kind == SCRIPT_NATIVE_KIND_GAME_LIB_FILE) game_lib_unload(out_loaded);
#endif
            *out_loaded = (GAME_LIB_LOADED){0};
            *out_functions = (GAME_LIB){0};
        }
    }

    if (st != YSCRIPT_OK && problem[0]) write_problem(params, problem);
    return st;
}

static const SCRIPT_NATIVE_LOAD_PARAMS* parse_params(const YSCRIPT_MODULE_DESC* desc) {
    if (!desc || !desc->bytes || desc->byte_size < sizeof(SCRIPT_NATIVE_LOAD_PARAMS)) return 0;
    const SCRIPT_NATIVE_LOAD_PARAMS* params = (const SCRIPT_NATIVE_LOAD_PARAMS*)desc->bytes;
    if (params->magic != SCRIPT_NATIVE_DESC_MAGIC) return 0;
    return params;
}

static E_YSCRIPT_STATUS copy_behavior_desc(
    const ALLOCATOR* alloc,
    const YNATIVE_SCRIPT_DESC* src,
    YSTRUCT_DESC** out_schema,
    u64* out_schema_size,
    u32* out_state_size,
    u32* out_state_align) {
    *out_schema = 0;
    *out_schema_size = 0;
    *out_state_size = 0;
    *out_state_align = 16U;
    if (!src) return YSCRIPT_ERR_INVALID_ARG;

    if (src->properties) {
        if (!ystruct_check(src->properties)) return YSCRIPT_ERR_LOAD_FAILED;
        u64 schema_size = 0;
        YSTRUCT_DESC* copy = ystruct_copy(src->properties, alloc, MEMORY_TAG_GAME, &schema_size);
        if (!copy) return YSCRIPT_ERR_NO_MEMORY;
        *out_schema = copy;
        *out_schema_size = schema_size;
        *out_state_size = copy->size;
        *out_state_align = normalize_align(copy->alignment);
    } else {
        *out_state_size = src->state_size;
        *out_state_align = normalize_align(src->state_alignment);
    }
    return YSCRIPT_OK;
}

// ---- SCRIPT_BACKEND vtable callbacks ----

static E_YSCRIPT_STATUS native_load_module(void* backend_ctx, const YSCRIPT_MODULE_DESC* desc, void** out_module) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    const SCRIPT_NATIVE_LOAD_PARAMS* params = parse_params(desc);
    if (!ctx || !params || !out_module) return YSCRIPT_ERR_INVALID_ARG;

    SCRIPT_NATIVE_MODULE* mod = allocator_allocate(&ctx->allocator, sizeof(SCRIPT_NATIVE_MODULE), _Alignof(SCRIPT_NATIVE_MODULE), MEMORY_TAG_GAME);
    if (!mod) return YSCRIPT_ERR_NO_MEMORY;
    mod->kind = params->kind;
    copy_text(mod->name, sizeof(mod->name), desc->name);

    E_YSCRIPT_STATUS st = YSCRIPT_OK;
    if (params->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) {
        if (!params->behavior) {
            allocator_free(&ctx->allocator, mod, sizeof(SCRIPT_NATIVE_MODULE));
            return YSCRIPT_ERR_INVALID_ARG;
        }
        st = copy_behavior_desc(&ctx->allocator, params->behavior, &mod->behavior_schema, &mod->behavior_schema_size, &mod->state_size, &mod->state_align);
        if (st == YSCRIPT_OK) {
            mod->behavior = *params->behavior;
            mod->behavior.properties = mod->behavior_schema;
            if (!mod->name[0]) copy_text(mod->name, sizeof(mod->name), params->behavior->name);
        }
    } else {
        st = load_game_lib_payload(&ctx->allocator, desc, params, &mod->loaded, &mod->functions, &mod->components, &mod->component_count);
    }

    if (st != YSCRIPT_OK) {
        allocator_free(&ctx->allocator, mod, sizeof(SCRIPT_NATIVE_MODULE));
        return st;
    }

    *out_module = mod;
    return YSCRIPT_OK;
}

static void native_unload_module(void* backend_ctx, void* module) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    if (!ctx || !mod) return;

    if (mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) {
        if (mod->behavior_schema) {
            ystruct_free(mod->behavior_schema, &ctx->allocator, mod->behavior_schema_size);
        }
    } else {
        // Unregister/detach in host worlds BEFORE calling unload() or unmapping the dynamic library.
        if (ctx->config.on_exchange) {
            ctx->config.on_exchange(ctx->config.exchange_user_data, 0, &mod->functions);
        }
        if (mod->functions.unload) mod->functions.unload();
        free_components(&ctx->allocator, mod->components, mod->component_count);
#ifndef YSCRIPT_STANDALONE
        if (mod->kind == SCRIPT_NATIVE_KIND_GAME_LIB_FILE) game_lib_unload(&mod->loaded);
#endif
    }

    allocator_free(&ctx->allocator, mod, sizeof(SCRIPT_NATIVE_MODULE));
}

static E_YSCRIPT_STATUS native_reload_module(void* backend_ctx, void* module, const YSCRIPT_MODULE_DESC* new_desc) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    const SCRIPT_NATIVE_LOAD_PARAMS* params = parse_params(new_desc);
    if (!ctx || !mod || !params) return YSCRIPT_ERR_INVALID_ARG;

    if (mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) {
        if (params->kind != SCRIPT_NATIVE_KIND_BEHAVIOR || !params->behavior) return YSCRIPT_ERR_INVALID_ARG;
        YSTRUCT_DESC* new_schema = 0;
        u64 new_schema_size = 0;
        u32 new_state_size = 0;
        u32 new_state_align = 16U;
        E_YSCRIPT_STATUS st = copy_behavior_desc(&ctx->allocator, params->behavior, &new_schema, &new_schema_size, &new_state_size, &new_state_align);
        if (st != YSCRIPT_OK) return st;

        if (mod->behavior_schema) {
            ystruct_free(mod->behavior_schema, &ctx->allocator, mod->behavior_schema_size);
        }
        mod->behavior = *params->behavior;
        mod->behavior_schema = new_schema;
        mod->behavior_schema_size = new_schema_size;
        mod->behavior.properties = new_schema;
        mod->state_size = new_state_size;
        mod->state_align = new_state_align;
        if (new_desc->name && new_desc->name[0]) copy_text(mod->name, sizeof(mod->name), new_desc->name);
        else if (params->behavior->name) copy_text(mod->name, sizeof(mod->name), params->behavior->name);
        return YSCRIPT_OK;
    }

    if (params->kind != SCRIPT_NATIVE_KIND_GAME_LIB_FILE && params->kind != SCRIPT_NATIVE_KIND_GAME_LIB_STATIC) {
        return YSCRIPT_ERR_INVALID_ARG;
    }

    // 1. Load & validate replacement completely before touching live state (rollback-safe on failure).
    GAME_LIB_LOADED new_loaded = {0};
    GAME_LIB new_functions = {0};
    SCRIPT_NATIVE_COMPONENT_ENTRY* new_components = 0;
    u32 new_component_count = 0;
    E_YSCRIPT_STATUS st = load_game_lib_payload(&ctx->allocator, new_desc, params, &new_loaded, &new_functions, &new_components, &new_component_count);
    if (st != YSCRIPT_OK) return st;

    // 2. Save old module state and install replacement.
    const E_SCRIPT_NATIVE_KIND old_kind = mod->kind;
    GAME_LIB_LOADED old_loaded = mod->loaded;
    GAME_LIB old_functions = mod->functions;
    SCRIPT_NATIVE_COMPONENT_ENTRY* old_components = mod->components;
    const u32 old_component_count = mod->component_count;

    mod->kind = params->kind;
    mod->loaded = new_loaded;
    mod->functions = new_functions;
    mod->components = new_components;
    mod->component_count = new_component_count;
    if (new_desc->name && new_desc->name[0]) copy_text(mod->name, sizeof(mod->name), new_desc->name);

    // 3. Exchange host worlds (detach old components, re-register new types) while old library is STILL mapped.
    if (ctx->config.on_exchange) {
        ctx->config.on_exchange(ctx->config.exchange_user_data, &mod->functions, &old_functions);
    }

    // 4. Safely finalize & unload old library.
    if (old_functions.unload) old_functions.unload();
    free_components(&ctx->allocator, old_components, old_component_count);
#ifndef YSCRIPT_STANDALONE
    if (old_kind == SCRIPT_NATIVE_KIND_GAME_LIB_FILE) game_lib_unload(&old_loaded);
#else
    (void)old_kind;
    (void)old_loaded;
#endif
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS instance_resize_state(const ALLOCATOR* alloc, SCRIPT_NATIVE_INSTANCE* inst, const SCRIPT_NATIVE_MODULE* mod, const void* init_data, u32 init_size) {
    u32 target_size = mod->state_size;
    u32 target_align = normalize_align(mod->state_align);
    void* new_state = 0;
    if (target_size > 0) {
        new_state = allocator_allocate(alloc, target_size, target_align, MEMORY_TAG_GAME);
        if (!new_state) return YSCRIPT_ERR_NO_MEMORY;
        if (init_data && init_size > 0) {
            u32 copy_bytes = init_size < target_size ? init_size : target_size;
            memcpy(new_state, init_data, copy_bytes);
        } else if (mod->behavior_schema && mod->behavior_schema->default_value) {
            memcpy(new_state, mod->behavior_schema->default_value, target_size);
        }
    }
    if (inst->state) {
        allocator_free(alloc, inst->state, inst->state_size);
    }
    inst->state = new_state;
    inst->state_size = target_size;
    inst->state_align = target_align;
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS native_create_instance(void* backend_ctx, void* module, ENTITY_HANDLE entity, void** out_instance) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    if (!ctx || !mod || !out_instance) return YSCRIPT_ERR_INVALID_ARG;

    SCRIPT_NATIVE_INSTANCE* inst = allocator_allocate(&ctx->allocator, sizeof(SCRIPT_NATIVE_INSTANCE), _Alignof(SCRIPT_NATIVE_INSTANCE), MEMORY_TAG_GAME);
    if (!inst) return YSCRIPT_ERR_NO_MEMORY;
    inst->entity = entity;

    if (mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR && mod->state_size > 0) {
        E_YSCRIPT_STATUS st = instance_resize_state(&ctx->allocator, inst, mod, 0, 0);
        if (st != YSCRIPT_OK) {
            allocator_free(&ctx->allocator, inst, sizeof(SCRIPT_NATIVE_INSTANCE));
            return st;
        }
    }

    *out_instance = inst;
    return YSCRIPT_OK;
}

static void native_destroy_instance(void* backend_ctx, void* module, void* instance) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    (void)module;
    if (!ctx || !inst) return;
    if (inst->state) {
        allocator_free(&ctx->allocator, inst->state, inst->state_size);
    }
    allocator_free(&ctx->allocator, inst, sizeof(SCRIPT_NATIVE_INSTANCE));
}

static E_YSCRIPT_STATUS native_call_lifecycle(void* backend_ctx, void* module, void* instance, E_YSCRIPT_LIFECYCLE hook, const YSCRIPT_CALL_ARGS* args) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    if (!ctx || !mod || !inst || !args) return YSCRIPT_ERR_INVALID_ARG;

    if (mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) {
        if (inst->state_size != mod->state_size) {
            E_YSCRIPT_STATUS st = instance_resize_state(&ctx->allocator, inst, mod, inst->state, inst->state_size);
            if (st != YSCRIPT_OK) return st;
        }
        const ENTITY_HANDLE entity = entity_handle_is_valid(args->entity) ? args->entity : inst->entity;
        switch (hook) {
            case YSCRIPT_LIFECYCLE_ON_CREATE:
                if (mod->behavior.on_create) mod->behavior.on_create(args->world, entity, inst->state);
                return YSCRIPT_OK;
            case YSCRIPT_LIFECYCLE_ON_UPDATE:
                if (mod->behavior.on_update) mod->behavior.on_update(args->world, entity, inst->state, args->delta_time);
                return YSCRIPT_OK;
            case YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE:
                if (mod->behavior.on_fixed_update) mod->behavior.on_fixed_update(args->world, entity, inst->state, args->delta_time);
                return YSCRIPT_OK;
            case YSCRIPT_LIFECYCLE_ON_EVENT:
                if (mod->behavior.on_event && args->event) mod->behavior.on_event(args->world, entity, inst->state, args->event);
                return YSCRIPT_OK;
            case YSCRIPT_LIFECYCLE_ON_DESTROY:
                if (mod->behavior.on_destroy) mod->behavior.on_destroy(args->world, entity, inst->state);
                return YSCRIPT_OK;
            default:
                return YSCRIPT_ERR_INVALID_ARG;
        }
    }

    // Direct GAME_LIB dispatch.
    GAME* game = inst->bound_game;
    if (!game) return YSCRIPT_ERR_INVALID_ARG;
    switch (hook) {
        case YSCRIPT_LIFECYCLE_ON_CREATE:
            if (mod->functions.start && !mod->functions.start(game)) return YSCRIPT_ERR_RUNTIME_TRAP;
            return YSCRIPT_OK;
        case YSCRIPT_LIFECYCLE_ON_UPDATE:
            game->delta_time = args->delta_time;
            game->time = args->time;
            game->frame = args->tick;
            if (mod->functions.update) mod->functions.update(game);
            return YSCRIPT_OK;
        case YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE:
            game->delta_time = args->delta_time;
            game->time = args->time;
            game->step = args->tick;
            if (mod->functions.fixed_update) mod->functions.fixed_update(game);
            return YSCRIPT_OK;
        case YSCRIPT_LIFECYCLE_ON_EVENT:
            return YSCRIPT_OK;
        case YSCRIPT_LIFECYCLE_ON_DESTROY:
            if (mod->functions.stop) mod->functions.stop(game);
            return YSCRIPT_OK;
        default:
            return YSCRIPT_ERR_INVALID_ARG;
    }
}

static const YSTRUCT_DESC* native_reflect_properties(void* backend_ctx, void* module) {
    (void)backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    if (!mod || mod->kind != SCRIPT_NATIVE_KIND_BEHAVIOR) return 0;
    return mod->behavior_schema;
}

static E_YSCRIPT_STATUS native_property_buffer_get(void* backend_ctx, void* module, void* instance, void* out_buf, u32 buf_size) {
    (void)backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    if (!mod || !inst || mod->kind != SCRIPT_NATIVE_KIND_BEHAVIOR) return YSCRIPT_ERR_NOT_SUPPORTED;
    if (!out_buf || buf_size < inst->state_size) return YSCRIPT_ERR_INVALID_ARG;
    if (inst->state && inst->state_size > 0) {
        memcpy(out_buf, inst->state, inst->state_size);
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS native_property_buffer_set(void* backend_ctx, void* module, void* instance, const void* buf, u32 buf_size) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    if (!ctx || !mod || !inst || mod->kind != SCRIPT_NATIVE_KIND_BEHAVIOR) return YSCRIPT_ERR_NOT_SUPPORTED;
    if (!buf && buf_size > 0) return YSCRIPT_ERR_INVALID_ARG;
    if (inst->state_size != mod->state_size) {
        E_YSCRIPT_STATUS st = instance_resize_state(&ctx->allocator, inst, mod, buf, buf_size);
        if (st != YSCRIPT_OK) return st;
        return YSCRIPT_OK;
    }
    if (inst->state && buf_size > 0) {
        u32 copy_bytes = buf_size < inst->state_size ? buf_size : inst->state_size;
        memcpy(inst->state, buf, copy_bytes);
    }
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS native_snapshot_save(void* backend_ctx, void* module, void* instance, void* out_buf, u64 cap, u64* out_size) {
    (void)backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    if (!mod || !inst || !out_size || mod->kind != SCRIPT_NATIVE_KIND_BEHAVIOR) return YSCRIPT_ERR_NOT_SUPPORTED;
    *out_size = inst->state_size;
    if (!out_buf || cap < inst->state_size) return YSCRIPT_ERR_NO_MEMORY;
    if (inst->state && inst->state_size > 0) memcpy(out_buf, inst->state, inst->state_size);
    return YSCRIPT_OK;
}

static E_YSCRIPT_STATUS native_snapshot_restore(void* backend_ctx, void* module, void* instance, const void* buf, u64 size) {
    (void)backend_ctx;
    SCRIPT_NATIVE_MODULE* mod = module;
    SCRIPT_NATIVE_INSTANCE* inst = instance;
    if (!mod || !inst || mod->kind != SCRIPT_NATIVE_KIND_BEHAVIOR) return YSCRIPT_ERR_NOT_SUPPORTED;
    if (size != inst->state_size || (size > 0 && !buf)) return YSCRIPT_ERR_INVALID_ARG;
    if (inst->state && size > 0) memcpy(inst->state, buf, (size_t)size);
    return YSCRIPT_OK;
}

static void native_shutdown(void* backend_ctx) {
    SCRIPT_NATIVE_CONTEXT* ctx = backend_ctx;
    if (!ctx) return;
    ALLOCATOR alloc = ctx->allocator;
    allocator_free(&alloc, ctx, sizeof(SCRIPT_NATIVE_CONTEXT));
}

// ---- Public API ----

E_YSCRIPT_STATUS script_native_backend_register(YSCRIPT_RUNTIME* runtime, const SCRIPT_NATIVE_CONFIG* config, YSCRIPT_BACKEND_ID* out_id) {
    if (!runtime) return YSCRIPT_ERR_INVALID_ARG;
    const ALLOCATOR* rt_alloc = yscript_runtime_allocator(runtime);
    ALLOCATOR alloc = rt_alloc ? *rt_alloc : (ALLOCATOR){0};
    SCRIPT_NATIVE_CONTEXT* ctx = allocator_allocate(&alloc, sizeof(SCRIPT_NATIVE_CONTEXT), _Alignof(SCRIPT_NATIVE_CONTEXT), MEMORY_TAG_GAME);
    if (!ctx) return YSCRIPT_ERR_NO_MEMORY;
    ctx->allocator = alloc;
    if (config) ctx->config = *config;

    SCRIPT_BACKEND vtable = {
        .api_version = YSCRIPT_API_VERSION,
        .name = YSCRIPT_BACKEND_NATIVE_NAME,
        .user_data = ctx,
        .load_module = native_load_module,
        .unload_module = native_unload_module,
        .reload_module = native_reload_module,
        .create_instance = native_create_instance,
        .destroy_instance = native_destroy_instance,
        .call_lifecycle = native_call_lifecycle,
        .reflect_properties = native_reflect_properties,
        .property_buffer_get = native_property_buffer_get,
        .property_buffer_set = native_property_buffer_set,
        .snapshot_save = native_snapshot_save,
        .snapshot_restore = native_snapshot_restore,
        .shutdown = native_shutdown,
    };

    E_YSCRIPT_STATUS st = yscript_backend_register(runtime, &vtable, out_id);
    if (st != YSCRIPT_OK) {
        allocator_free(&alloc, ctx, sizeof(SCRIPT_NATIVE_CONTEXT));
    }
    return st;
}

E_YSCRIPT_STATUS script_native_module_load_library(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const struct PROJECT* project,
    const char* name,
    const char* path,
    YSCRIPT_MODULE_HANDLE* out_module,
    char* out_problem,
    u64 problem_size) {
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_GAME_LIB_FILE,
        .project = project,
        .out_problem = out_problem,
        .problem_size = problem_size,
    };
    YSCRIPT_MODULE_DESC desc = {
        .name = name,
        .path = path,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_load(runtime, backend_id, &desc, out_module);
}

E_YSCRIPT_STATUS script_native_module_reload_library(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const struct PROJECT* project,
    const char* name,
    const char* path,
    char* out_problem,
    u64 problem_size) {
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_GAME_LIB_FILE,
        .project = project,
        .out_problem = out_problem,
        .problem_size = problem_size,
    };
    YSCRIPT_MODULE_DESC desc = {
        .name = name,
        .path = path,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_reload(runtime, module, &desc);
}

E_YSCRIPT_STATUS script_native_module_load_static(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const char* name,
    const GAME_LIB* game_lib,
    YSCRIPT_MODULE_HANDLE* out_module,
    char* out_problem,
    u64 problem_size) {
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_GAME_LIB_STATIC,
        .static_lib = game_lib,
        .out_problem = out_problem,
        .problem_size = problem_size,
    };
    YSCRIPT_MODULE_DESC desc = {
        .name = name,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_load(runtime, backend_id, &desc, out_module);
}

E_YSCRIPT_STATUS script_native_module_reload_static(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const char* name,
    const GAME_LIB* game_lib,
    char* out_problem,
    u64 problem_size) {
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_GAME_LIB_STATIC,
        .static_lib = game_lib,
        .out_problem = out_problem,
        .problem_size = problem_size,
    };
    YSCRIPT_MODULE_DESC desc = {
        .name = name,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_reload(runtime, module, &desc);
}

E_YSCRIPT_STATUS script_native_behavior_load(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_BACKEND_ID backend_id,
    const YNATIVE_SCRIPT_DESC* desc,
    YSCRIPT_MODULE_HANDLE* out_module) {
    if (!desc) return YSCRIPT_ERR_INVALID_ARG;
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_BEHAVIOR,
        .behavior = desc,
    };
    YSCRIPT_MODULE_DESC mod_desc = {
        .name = desc->name,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_load(runtime, backend_id, &mod_desc, out_module);
}

E_YSCRIPT_STATUS script_native_behavior_reload(
    YSCRIPT_RUNTIME* runtime,
    YSCRIPT_MODULE_HANDLE module,
    const YNATIVE_SCRIPT_DESC* desc) {
    if (!desc) return YSCRIPT_ERR_INVALID_ARG;
    SCRIPT_NATIVE_LOAD_PARAMS params = {
        .magic = SCRIPT_NATIVE_DESC_MAGIC,
        .kind = SCRIPT_NATIVE_KIND_BEHAVIOR,
        .behavior = desc,
    };
    YSCRIPT_MODULE_DESC mod_desc = {
        .name = desc->name,
        .bytes = (const u8*)&params,
        .byte_size = sizeof(params),
        .capabilities = YSCRIPT_CAP_ALL,
    };
    return yscript_module_reload(runtime, module, &mod_desc);
}

static const SCRIPT_NATIVE_MODULE* get_native_module(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    if (!runtime || !yscript_module_is_valid(runtime, module)) return 0;
    const YSCRIPT_BACKEND_ID bid = yscript_module_backend(runtime, module);
    const char* bname = yscript_backend_name(runtime, bid);
    if (!bname || strcmp(bname, YSCRIPT_BACKEND_NATIVE_NAME) != 0) return 0;
    return (const SCRIPT_NATIVE_MODULE*)yscript_module_impl_get(runtime, module);
}

const GAME_LIB* script_native_module_game_lib(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const SCRIPT_NATIVE_MODULE* mod = get_native_module(runtime, module);
    if (!mod || mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) return 0;
    return &mod->functions;
}

b8 script_native_module_types_register(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, YWORLD* world) {
    const GAME_LIB* lib = script_native_module_game_lib(runtime, module);
    if (!lib || !lib->types_register) return true;
    return lib->types_register(world);
}

b8 script_native_world_detach_components(YWORLD* world, u32 engine_component_count) {
    if (!world) return false;
    b8 ok = true;
    const u32 count = yworld_component_count(world);
    for (u32 i = engine_component_count + 1U; i <= count; ++i) {
        ok &= yworld_component_detach(world, (COMPONENT_ID)i);
    }
    return ok;
}

u32 script_native_module_component_count(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module) {
    const SCRIPT_NATIVE_MODULE* mod = get_native_module(runtime, module);
    return mod ? mod->component_count : 0U;
}

const SCRIPT_NATIVE_COMPONENT_INFO* script_native_module_component_get(const YSCRIPT_RUNTIME* runtime, YSCRIPT_MODULE_HANDLE module, u32 index) {
    const SCRIPT_NATIVE_MODULE* mod = get_native_module(runtime, module);
    if (!mod || index >= mod->component_count) return 0;
    return &mod->components[index].info;
}

E_YSCRIPT_STATUS script_native_game_instance_bind(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE instance, GAME* game) {
    if (!runtime || !yscript_instance_is_valid(runtime, instance)) return YSCRIPT_ERR_STALE_HANDLE;
    const YSCRIPT_MODULE_HANDLE module = yscript_instance_module(runtime, instance);
    const SCRIPT_NATIVE_MODULE* mod = get_native_module(runtime, module);
    if (!mod || mod->kind == SCRIPT_NATIVE_KIND_BEHAVIOR) return YSCRIPT_ERR_INVALID_ARG;
    SCRIPT_NATIVE_INSTANCE* inst = (SCRIPT_NATIVE_INSTANCE*)yscript_instance_impl_get(runtime, instance);
    if (!inst) return YSCRIPT_ERR_STALE_HANDLE;
    inst->bound_game = game;
    return YSCRIPT_OK;
}
