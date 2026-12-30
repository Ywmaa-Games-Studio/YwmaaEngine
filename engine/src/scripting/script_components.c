#include "scripting/script_components.h"

#include "core/logger.h"

#include <string.h>

YPROPERTY_STRUCT(SCRIPT_PROPERTY_OVERRIDE, ((SCRIPT_PROPERTY_OVERRIDE){0}),
    YPROPERTY_YNAME(SCRIPT_PROPERTY_OVERRIDE, name, YPROP_ALL),
    YPROPERTY_I32(SCRIPT_PROPERTY_OVERRIDE, type, YPROP_ALL),
    YPROPERTY_I64(SCRIPT_PROPERTY_OVERRIDE, i64_val, YPROP_ALL),
    YPROPERTY_F64(SCRIPT_PROPERTY_OVERRIDE, f64_val, YPROP_ALL),
    YPROPERTY_VEC4(SCRIPT_PROPERTY_OVERRIDE, vec4_val, YPROP_ALL),
    YPROPERTY_ASSET_ID(SCRIPT_PROPERTY_OVERRIDE, asset_val, YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(SCRIPT_PROPERTY_OVERRIDE, entity_val, YPROP_ALL),
    YPROPERTY_YNAME(SCRIPT_PROPERTY_OVERRIDE, name_val, YPROP_ALL),
    YPROPERTY_STRING(SCRIPT_PROPERTY_OVERRIDE, str_val, YPROP_ALL));

YPROPERTY_STRUCT(SCRIPT_COMP, SCRIPT_COMP_DEFAULT,
    YPROPERTY_YNAME(SCRIPT_COMP, backend_name, YPROP_ALL, .label = "Backend", .tooltip = YHELP("Scripting backend name (leave empty to infer from the script file)")),
    YPROPERTY_ASSET_ID(SCRIPT_COMP, script_asset, YPROP_ALL, .label = "Script", .asset_type = ASSET_TYPE_SCRIPT, .tooltip = YHELP("Script asset (.yscript or .wasm)")),
    YPROPERTY_BOOL(SCRIPT_COMP, enabled, YPROP_ALL, .label = "Enabled", .tooltip = YHELP("Whether lifecycle hooks run for this entity")),
    YPROPERTY_LIST(SCRIPT_COMP, overrides, YPROPERTY_NESTED(SCRIPT_COMP, overrides.items[0], SCRIPT_PROPERTY_OVERRIDE, 0), YPROP_SERIALIZE, .tooltip = YHELP("Per-entity reflected property overrides")));

const YSTRUCT_DESC* script_component_struct_desc(void) {
    return YSTRUCT_OF(SCRIPT_COMP);
}

COMPONENT_ID script_components_register(YWORLD* world) {
    if (!world) return COMPONENT_ID_INVALID;
    return yworld_component_register(world, &(COMPONENT_DESC){
        .name = "Script",
        .description = YHELP("Attaches a script module instance from any registered SCRIPT_BACKEND."),
        .size = sizeof(SCRIPT_COMP),
        .alignment = _Alignof(SCRIPT_COMP),
        .properties = YSTRUCT_OF(SCRIPT_COMP),
    });
}

// ---- Overrides ----

static b8 pack_override(SCRIPT_PROPERTY_OVERRIDE* ov, E_YPROPERTY_TYPE type, const void* value, u32 value_size) {
    ov->type = (i32)type;
    ov->i64_val = 0;
    ov->f64_val = 0.0;
    ov->vec4_val = (Vector4){0};
    ov->asset_val = ASSET_ID_NONE;
    ov->entity_val = ENTITY_HANDLE_INVALID;
    ov->name_val = YNAME_NONE;
    ov->str_val[0] = '\0';

    switch (type) {
        case YPROPERTY_TYPE_BOOL:
            if (value_size != sizeof(b8)) return false;
            ov->i64_val = *(const b8*)value ? 1 : 0;
            return true;
        case YPROPERTY_TYPE_I32:
            if (value_size != sizeof(i32)) return false;
            ov->i64_val = *(const i32*)value;
            return true;
        case YPROPERTY_TYPE_U32:
            if (value_size != sizeof(u32)) return false;
            ov->i64_val = (i64)(*(const u32*)value);
            return true;
        case YPROPERTY_TYPE_I64:
            if (value_size != sizeof(i64)) return false;
            ov->i64_val = *(const i64*)value;
            return true;
        case YPROPERTY_TYPE_U64:
            if (value_size != sizeof(u64)) return false;
            ov->i64_val = (i64)(*(const u64*)value);
            return true;
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS:
            if (value_size == 1) ov->i64_val = *(const i8*)value;
            else if (value_size == 2) ov->i64_val = *(const i16*)value;
            else if (value_size == 4) ov->i64_val = *(const i32*)value;
            else if (value_size == 8) ov->i64_val = *(const i64*)value;
            else return false;
            return true;
        case YPROPERTY_TYPE_F32:
            if (value_size != sizeof(f32)) return false;
            ov->f64_val = (f64)(*(const f32*)value);
            return true;
        case YPROPERTY_TYPE_F64:
            if (value_size != sizeof(f64)) return false;
            ov->f64_val = *(const f64*)value;
            return true;
        case YPROPERTY_TYPE_VEC2:
            if (value_size != sizeof(Vector2)) return false;
            ov->vec4_val.x = ((const Vector2*)value)->x;
            ov->vec4_val.y = ((const Vector2*)value)->y;
            return true;
        case YPROPERTY_TYPE_VEC3:
            if (value_size != sizeof(Vector3)) return false;
            ov->vec4_val.x = ((const Vector3*)value)->x;
            ov->vec4_val.y = ((const Vector3*)value)->y;
            ov->vec4_val.z = ((const Vector3*)value)->z;
            return true;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            if (value_size != sizeof(Vector4)) return false;
            ov->vec4_val = *(const Vector4*)value;
            return true;
        case YPROPERTY_TYPE_STRING: {
            u32 copy_len = value_size;
            if (copy_len >= SCRIPT_PROPERTY_STR_MAX) copy_len = SCRIPT_PROPERTY_STR_MAX - 1U;
            if (copy_len > 0) memcpy(ov->str_val, value, copy_len);
            ov->str_val[copy_len] = '\0';
            return true;
        }
        case YPROPERTY_TYPE_YNAME:
            if (value_size != sizeof(yname)) return false;
            ov->name_val = *(const yname*)value;
            return true;
        case YPROPERTY_TYPE_ASSET_ID:
            if (value_size != sizeof(ASSET_ID)) return false;
            ov->asset_val = *(const ASSET_ID*)value;
            return true;
        case YPROPERTY_TYPE_ENTITY_HANDLE:
            if (value_size != sizeof(ENTITY_HANDLE)) return false;
            ov->entity_val = *(const ENTITY_HANDLE*)value;
            return true;
        default:
            return false;
    }
}

static E_YSCRIPT_STATUS apply_one_override(YSCRIPT_RUNTIME* runtime, YSCRIPT_INSTANCE_HANDLE inst, const YPROPERTY_DESC* prop, const SCRIPT_PROPERTY_OVERRIDE* ov) {
    switch ((E_YPROPERTY_TYPE)ov->type) {
        case YPROPERTY_TYPE_BOOL: {
            b8 v = ov->i64_val != 0;
            return yscript_instance_property_set(runtime, inst, prop->name ? yname_hash(prop->name) : ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_I32: {
            i32 v = (i32)ov->i64_val;
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_U32: {
            u32 v = (u32)ov->i64_val;
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_I64:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->i64_val, sizeof(i64));
        case YPROPERTY_TYPE_U64: {
            u64 v = (u64)ov->i64_val;
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS: {
            if (prop->size == 1) {
                i8 v = (i8)ov->i64_val;
                return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
            }
            if (prop->size == 2) {
                i16 v = (i16)ov->i64_val;
                return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
            }
            if (prop->size == 4) {
                i32 v = (i32)ov->i64_val;
                return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
            }
            if (prop->size == 8) {
                return yscript_instance_property_set(runtime, inst, ov->name, &ov->i64_val, sizeof(i64));
            }
            return YSCRIPT_ERR_INVALID_ARG;
        }
        case YPROPERTY_TYPE_F32: {
            f32 v = (f32)ov->f64_val;
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_F64:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->f64_val, sizeof(f64));
        case YPROPERTY_TYPE_VEC2: {
            Vector2 v = {{{ov->vec4_val.x, ov->vec4_val.y}}};
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_VEC3: {
            Vector3 v = {{{ov->vec4_val.x, ov->vec4_val.y, ov->vec4_val.z}}};
            return yscript_instance_property_set(runtime, inst, ov->name, &v, sizeof(v));
        }
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->vec4_val, sizeof(Vector4));
        case YPROPERTY_TYPE_STRING: {
            char tmp[SCRIPT_PROPERTY_STR_MAX];
            u32 dst_size = prop->size;
            if (dst_size > SCRIPT_PROPERTY_STR_MAX) {
                const ALLOCATOR* alloc = yscript_runtime_allocator(runtime);
                char* dyn = allocator_allocate(alloc, dst_size, 1, MEMORY_TAG_GAME);
                if (!dyn) return YSCRIPT_ERR_NO_MEMORY;
                u64 len = strlen(ov->str_val);
                if (len >= dst_size) len = dst_size - 1U;
                if (len > 0) memcpy(dyn, ov->str_val, (size_t)len);
                E_YSCRIPT_STATUS st = yscript_instance_property_set(runtime, inst, ov->name, dyn, dst_size);
                allocator_free(alloc, dyn, dst_size);
                return st;
            }
            memset(tmp, 0, sizeof(tmp));
            u64 len = strlen(ov->str_val);
            if (dst_size > 0 && len >= dst_size) len = dst_size - 1U;
            if (len > 0) memcpy(tmp, ov->str_val, (size_t)len);
            return yscript_instance_property_set(runtime, inst, ov->name, tmp, dst_size);
        }
        case YPROPERTY_TYPE_YNAME:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->name_val, sizeof(yname));
        case YPROPERTY_TYPE_ASSET_ID:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->asset_val, sizeof(ASSET_ID));
        case YPROPERTY_TYPE_ENTITY_HANDLE:
            return yscript_instance_property_set(runtime, inst, ov->name, &ov->entity_val, sizeof(ENTITY_HANDLE));
        default:
            return YSCRIPT_ERR_NOT_SUPPORTED;
    }
}

b8 script_override_set(SCRIPT_COMP* comp, yname prop_name, E_YPROPERTY_TYPE type, const void* value, u32 value_size) {
    if (!comp || prop_name == YNAME_NONE || !value) return false;
    for (u32 i = 0; i < comp->overrides.count; ++i) {
        if (comp->overrides.items[i].name == prop_name) {
            return pack_override(&comp->overrides.items[i], type, value, value_size);
        }
    }
    if (comp->overrides.count >= SCRIPT_MAX_PROPERTY_OVERRIDES) return false;
    SCRIPT_PROPERTY_OVERRIDE* ov = &comp->overrides.items[comp->overrides.count];
    memset(ov, 0, sizeof(*ov));
    ov->name = prop_name;
    if (!pack_override(ov, type, value, value_size)) return false;
    ++comp->overrides.count;
    return true;
}

b8 script_override_remove(SCRIPT_COMP* comp, yname prop_name) {
    if (!comp || prop_name == YNAME_NONE) return false;
    for (u32 i = 0; i < comp->overrides.count; ++i) {
        if (comp->overrides.items[i].name == prop_name) {
            comp->overrides.items[i] = comp->overrides.items[--comp->overrides.count];
            return true;
        }
    }
    return false;
}

const SCRIPT_PROPERTY_OVERRIDE* script_override_find(const SCRIPT_COMP* comp, yname prop_name) {
    if (!comp || prop_name == YNAME_NONE) return 0;
    for (u32 i = 0; i < comp->overrides.count; ++i) {
        if (comp->overrides.items[i].name == prop_name) return &comp->overrides.items[i];
    }
    return 0;
}

E_YSCRIPT_STATUS script_override_apply_all(YSCRIPT_RUNTIME* runtime, const SCRIPT_COMP* comp) {
    if (!runtime || !comp) return YSCRIPT_ERR_INVALID_ARG;
    if (!yscript_instance_is_valid(runtime, comp->instance_handle)) return YSCRIPT_ERR_STALE_HANDLE;
    const YSTRUCT_DESC* schema = yscript_module_reflect(runtime, yscript_instance_module(runtime, comp->instance_handle));
    if (!schema) return comp->overrides.count == 0 ? YSCRIPT_OK : YSCRIPT_ERR_PROPERTY_NOT_FOUND;

    E_YSCRIPT_STATUS first_err = YSCRIPT_OK;
    for (u32 i = 0; i < comp->overrides.count; ++i) {
        const SCRIPT_PROPERTY_OVERRIDE* ov = &comp->overrides.items[i];
        const YPROPERTY_DESC* prop = ystruct_property_find(schema, ov->name);
        if (!prop) {
            if (first_err == YSCRIPT_OK) first_err = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
            continue;
        }
        E_YSCRIPT_STATUS st = apply_one_override(runtime, comp->instance_handle, prop, ov);
        if (st != YSCRIPT_OK && first_err == YSCRIPT_OK) first_err = st;
    }
    return first_err;
}

E_YSCRIPT_STATUS script_override_capture_all(YSCRIPT_RUNTIME* runtime, SCRIPT_COMP* comp) {
    if (!runtime || !comp) return YSCRIPT_ERR_INVALID_ARG;
    if (!yscript_instance_is_valid(runtime, comp->instance_handle)) return YSCRIPT_ERR_STALE_HANDLE;
    const YSTRUCT_DESC* schema = yscript_module_reflect(runtime, yscript_instance_module(runtime, comp->instance_handle));
    if (!schema) return YSCRIPT_ERR_PROPERTY_NOT_FOUND;

    const ALLOCATOR* alloc = yscript_runtime_allocator(runtime);
    u32 align = schema->alignment ? schema->alignment : 1U;
    void* tmp_buf = allocator_allocate(alloc, schema->size, align, MEMORY_TAG_GAME);
    if (!tmp_buf) return YSCRIPT_ERR_NO_MEMORY;

    comp->overrides.count = 0;
    for (u32 i = 0; i < schema->property_count && comp->overrides.count < SCRIPT_MAX_PROPERTY_OVERRIDES; ++i) {
        const YPROPERTY_DESC* prop = &schema->properties[i];
        if (!prop->name || prop->size == 0 || prop->size > schema->size) continue;
        yname name = yname_create(prop->name);
        E_YSCRIPT_STATUS st = yscript_instance_property_get(runtime, comp->instance_handle, name, tmp_buf, prop->size);
        if (st != YSCRIPT_OK) continue;
        (void)script_override_set(comp, name, prop->type, tmp_buf, prop->size);
    }

    allocator_free(alloc, tmp_buf, schema->size);
    return YSCRIPT_OK;
}

// ---- Per-world script lifecycle runner ----

typedef struct SCRIPT_BINDING {
    ENTITY_HANDLE entity;
    YSCRIPT_INSTANCE_HANDLE instance;
} SCRIPT_BINDING;

struct SCRIPT_WORLD_RUNNER {
    YSCRIPT_RUNTIME* runtime;
    ALLOCATOR allocator;
    YSCRIPT_WORLD_HANDLE host_world;
    YWORLD* world;
    COMPONENT_ID script_comp_id;

    SCRIPT_BINDING* bindings;
    u32 binding_count;
    u32 binding_capacity;
};

static b8 runner_grow_bindings(SCRIPT_WORLD_RUNNER* runner, u32 min_cap) {
    if (min_cap <= runner->binding_capacity) return true;
    u32 new_cap = runner->binding_capacity ? (runner->binding_capacity * 2U) : 16U;
    while (new_cap < min_cap) new_cap *= 2U;
    SCRIPT_BINDING* grown = allocator_reallocate(
        &runner->allocator,
        runner->bindings,
        (u64)runner->binding_capacity * sizeof(SCRIPT_BINDING),
        (u64)new_cap * sizeof(SCRIPT_BINDING),
        _Alignof(SCRIPT_BINDING),
        MEMORY_TAG_GAME);
    if (!grown) return false;
    runner->bindings = grown;
    runner->binding_capacity = new_cap;
    return true;
}

SCRIPT_WORLD_RUNNER* script_world_runner_create(YSCRIPT_RUNTIME* runtime, YSCRIPT_WORLD_HANDLE host_world, YWORLD* world, COMPONENT_ID script_comp_id) {
    if (!runtime || !world || script_comp_id == COMPONENT_ID_INVALID) return 0;
    const ALLOCATOR* runtime_alloc = yscript_runtime_allocator(runtime);
    ALLOCATOR alloc = runtime_alloc ? *runtime_alloc : (ALLOCATOR){0};
    SCRIPT_WORLD_RUNNER* runner = allocator_allocate(&alloc, sizeof(SCRIPT_WORLD_RUNNER), _Alignof(SCRIPT_WORLD_RUNNER), MEMORY_TAG_GAME);
    if (!runner) return 0;
    runner->runtime = runtime;
    runner->allocator = alloc;
    runner->host_world = host_world;
    runner->world = world;
    runner->script_comp_id = script_comp_id;
    return runner;
}

void script_world_runner_destroy(SCRIPT_WORLD_RUNNER* runner) {
    if (!runner) return;
    for (u32 i = 0; i < runner->binding_count; ++i) {
        SCRIPT_BINDING b = runner->bindings[i];
        if (yscript_instance_is_valid(runner->runtime, b.instance)) {
            YSCRIPT_CALL_ARGS args = {.world = runner->host_world, .entity = b.entity};
            (void)yscript_instance_call(runner->runtime, b.instance, YSCRIPT_LIFECYCLE_ON_DESTROY, &args);
            (void)yscript_instance_destroy(runner->runtime, b.instance);
        }
        if (yworld_is_alive(runner->world, b.entity)) {
            SCRIPT_COMP* sc = yworld_get(runner->world, b.entity, runner->script_comp_id);
            if (sc && yscript_instance_handle_equals(sc->instance_handle, b.instance)) {
                sc->instance_handle = YSCRIPT_INSTANCE_HANDLE_INVALID;
                sc->created_called = false;
            }
        }
    }
    ALLOCATOR alloc = runner->allocator;
    allocator_free(&alloc, runner->bindings, (u64)runner->binding_capacity * sizeof(SCRIPT_BINDING));
    allocator_free(&alloc, runner, sizeof(SCRIPT_WORLD_RUNNER));
}

void script_world_runner_sync(SCRIPT_WORLD_RUNNER* runner) {
    if (!runner) return;

    // 1. Reclaim bindings whose entity was despawned, lost Script, or whose instance became invalid.
    for (u32 i = 0; i < runner->binding_count;) {
        SCRIPT_BINDING b = runner->bindings[i];
        b8 alive = yworld_is_alive(runner->world, b.entity);
        SCRIPT_COMP* sc = alive ? yworld_get(runner->world, b.entity, runner->script_comp_id) : 0;
        b8 inst_valid = yscript_instance_is_valid(runner->runtime, b.instance);
        b8 same_module = inst_valid && sc && yscript_module_handle_equals(yscript_instance_module(runner->runtime, b.instance), sc->module_handle);
        b8 still_attached = alive && sc && inst_valid && yscript_instance_handle_equals(sc->instance_handle, b.instance) && same_module;
        if (!still_attached) {
            if (inst_valid) {
                YSCRIPT_CALL_ARGS args = {.world = runner->host_world, .entity = b.entity};
                (void)yscript_instance_call(runner->runtime, b.instance, YSCRIPT_LIFECYCLE_ON_DESTROY, &args);
                (void)yscript_instance_destroy(runner->runtime, b.instance);
            }
            if (sc && yscript_instance_handle_equals(sc->instance_handle, b.instance)) {
                sc->instance_handle = YSCRIPT_INSTANCE_HANDLE_INVALID;
                sc->created_called = false;
            }
            runner->bindings[i] = runner->bindings[--runner->binding_count];
            continue;
        }
        ++i;
    }

    // 2. Collect entities needing instance creation (create & invoke on_create outside the query).
    typedef struct PENDING_CREATE {
        ENTITY_HANDLE entity;
        YSCRIPT_MODULE_HANDLE module;
    } PENDING_CREATE;

    PENDING_CREATE* pending = 0;
    u32 pending_count = 0;
    u32 pending_cap = 0;

    YQUERY q = yquery_begin(runner->world, &(YQUERY_DESC){.with = {runner->script_comp_id}});
    while (yquery_next(&q)) {
        const SCRIPT_COMP* scripts = yquery_column(&q, runner->script_comp_id);
        for (u32 i = 0; i < q.count; ++i) {
            const SCRIPT_COMP* sc = &scripts[i];
            if (!yscript_module_handle_is_valid(sc->module_handle)) continue;
            if (yscript_instance_is_valid(runner->runtime, sc->instance_handle)) continue;
            if (pending_count == pending_cap) {
                u32 new_cap = pending_cap ? (pending_cap * 2U) : 8U;
                PENDING_CREATE* grown = allocator_reallocate(
                    &runner->allocator, pending,
                    (u64)pending_cap * sizeof(PENDING_CREATE),
                    (u64)new_cap * sizeof(PENDING_CREATE),
                    _Alignof(PENDING_CREATE), MEMORY_TAG_GAME);
                if (!grown) break;
                pending = grown;
                pending_cap = new_cap;
            }
            pending[pending_count++] = (PENDING_CREATE){.entity = q.entities[i], .module = sc->module_handle};
        }
    }

    for (u32 i = 0; i < pending_count; ++i) {
        ENTITY_HANDLE entity = pending[i].entity;
        if (!yworld_is_alive(runner->world, entity)) continue;
        SCRIPT_COMP* sc = yworld_get(runner->world, entity, runner->script_comp_id);
        if (!sc || yscript_instance_is_valid(runner->runtime, sc->instance_handle)) continue;

        YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
        E_YSCRIPT_STATUS st = yscript_instance_create(runner->runtime, pending[i].module, entity, &inst);
        if (st != YSCRIPT_OK) {
            PRINT_WARNING("script_world_runner: failed to create instance for entity %u: %s.",
                          entity.index, yscript_status_name(st));
            continue;
        }
        if (!runner_grow_bindings(runner, runner->binding_count + 1U)) {
            (void)yscript_instance_destroy(runner->runtime, inst);
            continue;
        }
        sc->instance_handle = inst;
        sc->backend_id = yscript_module_backend(runner->runtime, pending[i].module);
        (void)script_override_apply_all(runner->runtime, sc);
        runner->bindings[runner->binding_count++] = (SCRIPT_BINDING){.entity = entity, .instance = inst};

        if (!sc->created_called) {
            sc->created_called = true;
            YSCRIPT_CALL_ARGS args = {.world = runner->host_world, .entity = entity};
            (void)yscript_instance_call(runner->runtime, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &args);
        }
    }

    allocator_free(&runner->allocator, pending, (u64)pending_cap * sizeof(PENDING_CREATE));
}

static void drain_events(SCRIPT_WORLD_RUNNER* runner, const SCRIPT_BINDING* snap, u32 snap_count, f32 dt, f64 time, u64 tick) {
    if (!yscript_world_handle_is_valid(runner->host_world)) return;
    YSCRIPT_EVENT ev;
    u32 drained = 0;
    while (drained < 256U && yhost_event_pop(runner->host_world, &ev)) {
        ++drained;
        for (u32 i = 0; i < snap_count; ++i) {
            if (!yworld_is_alive(runner->world, snap[i].entity)) continue;
            SCRIPT_COMP* sc = yworld_get(runner->world, snap[i].entity, runner->script_comp_id);
            if (!sc || !sc->enabled) continue;
            if (!yscript_instance_is_valid(runner->runtime, snap[i].instance)) continue;
            YSCRIPT_CALL_ARGS args = {
                .world = runner->host_world,
                .entity = snap[i].entity,
                .delta_time = dt,
                .time = time,
                .tick = tick,
                .event = &ev,
            };
            (void)yscript_instance_call(runner->runtime, snap[i].instance, YSCRIPT_LIFECYCLE_ON_EVENT, &args);
        }
    }
}

static void run_hook(SCRIPT_WORLD_RUNNER* runner, E_YSCRIPT_LIFECYCLE hook, f32 dt, f64 time, u64 tick) {
    if (!runner) return;
    script_world_runner_sync(runner);
    if (runner->binding_count == 0) return;

    u32 snap_count = runner->binding_count;
    SCRIPT_BINDING* snap = allocator_allocate(&runner->allocator, (u64)snap_count * sizeof(SCRIPT_BINDING), _Alignof(SCRIPT_BINDING), MEMORY_TAG_GAME);
    if (!snap) return;
    memcpy(snap, runner->bindings, (u64)snap_count * sizeof(SCRIPT_BINDING));

    for (u32 i = 0; i < snap_count; ++i) {
        if (!yworld_is_alive(runner->world, snap[i].entity)) continue;
        SCRIPT_COMP* sc = yworld_get(runner->world, snap[i].entity, runner->script_comp_id);
        if (!sc || !sc->enabled) continue;
        if (!yscript_instance_is_valid(runner->runtime, snap[i].instance)) continue;
        YSCRIPT_CALL_ARGS args = {
            .world = runner->host_world,
            .entity = snap[i].entity,
            .delta_time = dt,
            .time = time,
            .tick = tick,
        };
        (void)yscript_instance_call(runner->runtime, snap[i].instance, hook, &args);
    }

    drain_events(runner, snap, snap_count, dt, time, tick);
    allocator_free(&runner->allocator, snap, (u64)snap_count * sizeof(SCRIPT_BINDING));
}

void script_world_runner_update(SCRIPT_WORLD_RUNNER* runner, f32 delta_time, f64 time, u64 frame) {
    run_hook(runner, YSCRIPT_LIFECYCLE_ON_UPDATE, delta_time, time, frame);
}

void script_world_runner_fixed_update(SCRIPT_WORLD_RUNNER* runner, f32 fixed_dt, f64 time, u64 step) {
    run_hook(runner, YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE, fixed_dt, time, step);
}

u32 script_world_runner_active_count(const SCRIPT_WORLD_RUNNER* runner) {
    return runner ? runner->binding_count : 0U;
}

