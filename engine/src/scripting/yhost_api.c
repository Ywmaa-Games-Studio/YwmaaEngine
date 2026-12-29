#include "scripting/yhost_api.h"

#include "core/logger.h"
#include "math/ymath.h"

#ifndef YSCRIPT_STANDALONE
#include "scene/scene_audio.h"
#include "scene/scene_physics.h"
#endif

#ifndef YMEMORY_NO_THREADS
#include <stdatomic.h>
#endif
#include <string.h>

#define YHOST_MAX_WORLDS 64U
#define YHOST_CAP_STACK_MAX 16U
#define YHOST_EVENT_RING_CAP 256U
#define YHOST_RETIRED_GENERATION 0xFFFFFFFFU

typedef struct YHOST_WORLD_SLOT {
    u32 generation;
    b8 in_use;
    YSCRIPT_RUNTIME* runtime;
    YHOST_WORLD_BINDING binding;

    u64 cap_stack[YHOST_CAP_STACK_MAX];
    u32 cap_depth;
    E_YSCRIPT_STATUS last_error;

    YSCRIPT_EVENT event_ring[YHOST_EVENT_RING_CAP];
    u32 event_head;
    u32 event_tail;
    u32 event_count;
} YHOST_WORLD_SLOT;

static YHOST_WORLD_SLOT g_worlds[YHOST_MAX_WORLDS];

#ifndef YMEMORY_NO_THREADS
static atomic_flag g_worlds_lock = ATOMIC_FLAG_INIT;
static inline void worlds_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_worlds_lock, memory_order_acquire)) {
    }
}
static inline void worlds_unlock(void) {
    atomic_flag_clear_explicit(&g_worlds_lock, memory_order_release);
}
#else
static inline void worlds_lock(void) {}
static inline void worlds_unlock(void) {}
#endif

static YHOST_WORLD_SLOT* world_slot_get(YSCRIPT_WORLD_HANDLE handle) {
    if (!yscript_world_handle_is_valid(handle) || handle.index >= YHOST_MAX_WORLDS) return 0;
    YHOST_WORLD_SLOT* slot = &g_worlds[handle.index];
    if (!slot->in_use || slot->generation != handle.generation) return 0;
    return slot;
}

static u64 effective_caps(const YHOST_WORLD_SLOT* slot) {
    if (slot->cap_depth == 0) return YSCRIPT_CAP_ALL;
    return slot->cap_stack[slot->cap_depth - 1U];
}

static YHOST_WORLD_SLOT* world_require(YSCRIPT_WORLD_HANDLE handle, u64 required_caps, const char* fn_name) {
    YHOST_WORLD_SLOT* slot = world_slot_get(handle);
    if (!slot) return 0;
    u64 caps = effective_caps(slot);
    if ((caps & required_caps) != required_caps) {
        slot->last_error = YSCRIPT_ERR_CAPABILITY_DENIED;
        PRINT_WARNING("yhost: '%s' denied (missing capability 0x%llx, granted 0x%llx).",
                      fn_name, (unsigned long long)required_caps, (unsigned long long)caps);
        return 0;
    }
    slot->last_error = YSCRIPT_OK;
    return slot;
}

static COMPONENT_ID transform_comp_id(const YHOST_WORLD_SLOT* slot) {
    if (slot->binding.tree) return slot->binding.tree->transform;
    return yworld_component_find(slot->binding.world, yname_hash("Transform"));
}

static void mark_entity_dirty(YHOST_WORLD_SLOT* slot, ENTITY_HANDLE entity) {
    if (slot->binding.tree && slot->binding.tree->dirty != COMPONENT_ID_INVALID) {
        (void)yworld_add(slot->binding.world, entity, slot->binding.tree->dirty, 0);
    }
}

// ---- World registration & capability stack ----

YSCRIPT_WORLD_HANDLE yhost_world_register(YSCRIPT_RUNTIME* runtime, const YHOST_WORLD_BINDING* binding) {
    if (!binding) return YSCRIPT_WORLD_HANDLE_INVALID;
    YWORLD* world = binding->world ? binding->world : (binding->tree ? binding->tree->world : 0);
    if (!world) return YSCRIPT_WORLD_HANDLE_INVALID;

    worlds_lock();
    YSCRIPT_WORLD_HANDLE result = YSCRIPT_WORLD_HANDLE_INVALID;
    for (u32 i = 0; i < YHOST_MAX_WORLDS; ++i) {
        YHOST_WORLD_SLOT* slot = &g_worlds[i];
        if (slot->in_use || slot->generation >= YHOST_RETIRED_GENERATION) continue;
        u32 gen = slot->generation ? slot->generation : 1U;
        *slot = (YHOST_WORLD_SLOT){
            .generation = gen,
            .in_use = true,
            .runtime = runtime,
            .binding = *binding,
        };
        slot->binding.world = world;
        slot->last_error = YSCRIPT_OK;
        result = (YSCRIPT_WORLD_HANDLE){i, gen};
        break;
    }
    worlds_unlock();
    return result;
}

E_YSCRIPT_STATUS yhost_world_unregister(YSCRIPT_WORLD_HANDLE world) {
    worlds_lock();
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    if (!slot) {
        worlds_unlock();
        return YSCRIPT_ERR_STALE_HANDLE;
    }
    slot->in_use = false;
    slot->runtime = 0;
    slot->binding = (YHOST_WORLD_BINDING){0};
    slot->cap_depth = 0;
    slot->event_head = slot->event_tail = slot->event_count = 0;
    slot->generation = (slot->generation < YHOST_RETIRED_GENERATION) ? (slot->generation + 1U) : YHOST_RETIRED_GENERATION;
    worlds_unlock();
    return YSCRIPT_OK;
}

b8 yhost_world_is_valid(YSCRIPT_WORLD_HANDLE world) {
    worlds_lock();
    b8 valid = world_slot_get(world) != 0;
    worlds_unlock();
    return valid;
}

E_YSCRIPT_STATUS yhost_world_input_set(YSCRIPT_WORLD_HANDLE world, const INPUT_ACTION_MAP* map, const INPUT_ACTION_SNAPSHOT* snapshot) {
    worlds_lock();
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    if (!slot) {
        worlds_unlock();
        return YSCRIPT_ERR_STALE_HANDLE;
    }
    slot->binding.input_map = map;
    slot->binding.input_snapshot = snapshot;
    worlds_unlock();
    return YSCRIPT_OK;
}

void yhost_worlds_unregister_runtime(YSCRIPT_RUNTIME* runtime) {
    if (!runtime) return;
    worlds_lock();
    for (u32 i = 0; i < YHOST_MAX_WORLDS; ++i) {
        YHOST_WORLD_SLOT* slot = &g_worlds[i];
        if (!slot->in_use || slot->runtime != runtime) continue;
        slot->in_use = false;
        slot->runtime = 0;
        slot->binding = (YHOST_WORLD_BINDING){0};
        slot->cap_depth = 0;
        slot->event_head = slot->event_tail = slot->event_count = 0;
        slot->generation = (slot->generation < YHOST_RETIRED_GENERATION) ? (slot->generation + 1U) : YHOST_RETIRED_GENERATION;
    }
    worlds_unlock();
}

E_YSCRIPT_STATUS yhost_capability_push(YSCRIPT_WORLD_HANDLE world, u64 capabilities) {
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    if (!slot) return YSCRIPT_ERR_STALE_HANDLE;
    if (slot->cap_depth >= YHOST_CAP_STACK_MAX) {
        slot->last_error = YSCRIPT_ERR_BUSY;
        return YSCRIPT_ERR_BUSY;
    }
    slot->cap_stack[slot->cap_depth++] = capabilities;
    return YSCRIPT_OK;
}

E_YSCRIPT_STATUS yhost_capability_pop(YSCRIPT_WORLD_HANDLE world) {
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    if (!slot) return YSCRIPT_ERR_STALE_HANDLE;
    if (slot->cap_depth == 0) return YSCRIPT_ERR_INVALID_ARG;
    --slot->cap_depth;
    return YSCRIPT_OK;
}

u64 yhost_capabilities_get(YSCRIPT_WORLD_HANDLE world) {
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    return slot ? effective_caps(slot) : YSCRIPT_CAP_NONE;
}

E_YSCRIPT_STATUS yhost_last_error(YSCRIPT_WORLD_HANDLE world) {
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    return slot ? slot->last_error : YSCRIPT_ERR_STALE_HANDLE;
}

// ---- Entity lifecycle & tree ----

b8 yhost_entity_is_alive(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_entity_is_alive");
    if (!slot) return false;
    return yworld_is_alive(slot->binding.world, entity);
}

ENTITY_HANDLE yhost_entity_spawn(YSCRIPT_WORLD_HANDLE world, yname name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_entity_spawn");
    if (!slot) return ENTITY_HANDLE_INVALID;
    YWORLD* w = slot->binding.world;
    if (slot->binding.tree) {
        TRANSFORM_COMP tr = TRANSFORM_COMP_DEFAULT;
        NAME_COMP nm = {.name = name};
        COMPONENT_VALUE vals[2];
        u32 count = 0;
        vals[count++] = (COMPONENT_VALUE){slot->binding.tree->transform, &tr};
        if (name != YNAME_NONE) {
            vals[count++] = (COMPONENT_VALUE){slot->binding.tree->name, &nm};
        }
        return yworld_spawn(w, vals, count);
    }
    return yworld_spawn(w, 0, 0);
}

b8 yhost_entity_despawn(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_entity_despawn");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    return yworld_despawn(slot->binding.world, entity);
}

yname yhost_entity_name_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_entity_name_get");
    if (!slot) return YNAME_NONE;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return YNAME_NONE;
    }
    COMPONENT_ID name_id = slot->binding.tree ? slot->binding.tree->name : yworld_component_find(slot->binding.world, yname_hash("Name"));
    if (name_id == COMPONENT_ID_INVALID) return YNAME_NONE;
    const NAME_COMP* nm = yworld_get(slot->binding.world, entity, name_id);
    return nm ? nm->name : YNAME_NONE;
}

b8 yhost_entity_name_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_entity_name_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID name_id = slot->binding.tree ? slot->binding.tree->name : yworld_component_find(slot->binding.world, yname_hash("Name"));
    if (name_id == COMPONENT_ID_INVALID) return false;
    NAME_COMP nm = {.name = name};
    return yworld_add(slot->binding.world, entity, name_id, &nm);
}

ENTITY_HANDLE yhost_entity_find_by_name(YSCRIPT_WORLD_HANDLE world, yname name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_entity_find_by_name");
    if (!slot || name == YNAME_NONE) return ENTITY_HANDLE_INVALID;
    COMPONENT_ID name_id = slot->binding.tree ? slot->binding.tree->name : yworld_component_find(slot->binding.world, yname_hash("Name"));
    if (name_id == COMPONENT_ID_INVALID) return ENTITY_HANDLE_INVALID;

    ENTITY_HANDLE found = ENTITY_HANDLE_INVALID;
    YQUERY q = yquery_begin(slot->binding.world, &(YQUERY_DESC){.with = {name_id}});
    while (yquery_next(&q)) {
        const NAME_COMP* names = yquery_column(&q, name_id);
        for (u32 i = 0; i < q.count; ++i) {
            if (names[i].name == name) {
                found = q.entities[i];
                yquery_end(&q);
                return found;
            }
        }
    }
    return found;
}

b8 yhost_entity_parent_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_entity_parent_set");
    if (!slot || !slot->binding.tree) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    return scene_tree_parent_set(slot->binding.tree, entity, parent);
}

// ---- Transform helpers ----

b8 yhost_transform_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, TRANSFORM_COMP* out_transform) {
    if (!out_transform) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_transform_get");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    const TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    *out_transform = *tr;
    return true;
}

b8 yhost_transform_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, const TRANSFORM_COMP* transform) {
    if (!transform) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_transform_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return yworld_add(slot->binding.world, entity, tr_id, transform);
    *tr = *transform;
    mark_entity_dirty(slot, entity);
    return true;
}

b8 yhost_position_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3* out_position) {
    if (!out_position) return false;
    TRANSFORM_COMP tr;
    if (!yhost_transform_get(world, entity, &tr)) return false;
    *out_position = tr.position;
    return true;
}

b8 yhost_position_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 position) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_position_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    tr->position = position;
    mark_entity_dirty(slot, entity);
    return true;
}

b8 yhost_translate(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 delta) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_translate");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    tr->position = Vector3_add(tr->position, delta);
    mark_entity_dirty(slot, entity);
    return true;
}

b8 yhost_rotation_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Quaternion* out_rotation) {
    if (!out_rotation) return false;
    TRANSFORM_COMP tr;
    if (!yhost_transform_get(world, entity, &tr)) return false;
    *out_rotation = tr.rotation;
    return true;
}

b8 yhost_rotation_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Quaternion rotation) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_rotation_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    tr->rotation = rotation;
    mark_entity_dirty(slot, entity);
    return true;
}

b8 yhost_rotate_axis_angle(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 axis, f32 angle_radians) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_rotate_axis_angle");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    Quaternion turn = Quaternion_from_axis_angle(axis, angle_radians, true);
    tr->rotation = Quaternion_multiply(turn, tr->rotation);
    mark_entity_dirty(slot, entity);
    return true;
}

b8 yhost_scale_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3* out_scale) {
    if (!out_scale) return false;
    TRANSFORM_COMP tr;
    if (!yhost_transform_get(world, entity, &tr)) return false;
    *out_scale = tr.scale;
    return true;
}

b8 yhost_scale_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 scale) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_scale_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID tr_id = transform_comp_id(slot);
    if (tr_id == COMPONENT_ID_INVALID) return false;
    TRANSFORM_COMP* tr = yworld_get(slot->binding.world, entity, tr_id);
    if (!tr) return false;
    tr->scale = scale;
    mark_entity_dirty(slot, entity);
    return true;
}

// ---- Reflected components & properties ----

b8 yhost_component_has(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_component_has");
    if (!slot || component_name == YNAME_NONE) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID comp_id = yworld_component_find(slot->binding.world, component_name);
    if (comp_id == COMPONENT_ID_INVALID) return false;
    return yworld_has(slot->binding.world, entity, comp_id);
}

b8 yhost_property_get(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, void* out_value, u32 value_size) {
    if (!out_value || component_name == YNAME_NONE || prop_name == YNAME_NONE) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_READ, "yhost_property_get");
    if (!slot) return false;
    YWORLD* w = slot->binding.world;
    if (!yworld_is_alive(w, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID comp_id = yworld_component_find(w, component_name);
    if (comp_id == COMPONENT_ID_INVALID) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    const COMPONENT_DESC* desc = yworld_component_desc(w, comp_id);
    const void* data = yworld_get(w, entity, comp_id);
    if (!desc || !desc->properties || !data) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    const YPROPERTY_DESC* prop = ystruct_property_find(desc->properties, prop_name);
    if (!prop) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    if (value_size != prop->size) {
        slot->last_error = YSCRIPT_ERR_INVALID_ARG;
        return false;
    }
    memcpy(out_value, yproperty_get(prop, data), prop->size);
    return true;
}

b8 yhost_property_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, const void* value, u32 value_size) {
    if (!value || component_name == YNAME_NONE || prop_name == YNAME_NONE) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_WORLD_WRITE, "yhost_property_set");
    if (!slot) return false;
    YWORLD* w = slot->binding.world;
    if (!yworld_is_alive(w, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    COMPONENT_ID comp_id = yworld_component_find(w, component_name);
    if (comp_id == COMPONENT_ID_INVALID) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    const COMPONENT_DESC* desc = yworld_component_desc(w, comp_id);
    if (!desc || !desc->properties) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    const YPROPERTY_DESC* prop = ystruct_property_find(desc->properties, prop_name);
    if (!prop) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    if (value_size != prop->size) {
        slot->last_error = YSCRIPT_ERR_INVALID_ARG;
        return false;
    }
    if (!yworld_property_set(w, entity, comp_id, prop_name, value)) {
        slot->last_error = YSCRIPT_ERR_PROPERTY_NOT_FOUND;
        return false;
    }
    return true;
}

b8 yhost_property_get_f32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, f32* out_value) {
    return yhost_property_get(world, entity, component_name, prop_name, out_value, sizeof(f32));
}
b8 yhost_property_set_f32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, f32 value) {
    return yhost_property_set(world, entity, component_name, prop_name, &value, sizeof(f32));
}
b8 yhost_property_get_i32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, i32* out_value) {
    return yhost_property_get(world, entity, component_name, prop_name, out_value, sizeof(i32));
}
b8 yhost_property_set_i32(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, i32 value) {
    return yhost_property_set(world, entity, component_name, prop_name, &value, sizeof(i32));
}
b8 yhost_property_get_bool(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, b8* out_value) {
    return yhost_property_get(world, entity, component_name, prop_name, out_value, sizeof(b8));
}
b8 yhost_property_set_bool(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, b8 value) {
    return yhost_property_set(world, entity, component_name, prop_name, &value, sizeof(b8));
}
b8 yhost_property_get_vec3(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, Vector3* out_value) {
    return yhost_property_get(world, entity, component_name, prop_name, out_value, sizeof(Vector3));
}
b8 yhost_property_set_vec3(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, yname component_name, yname prop_name, Vector3 value) {
    return yhost_property_set(world, entity, component_name, prop_name, &value, sizeof(Vector3));
}

// ---- Input actions ----

static INPUT_ACTION find_action(const YHOST_WORLD_SLOT* slot, const char* action_name) {
    if (!action_name || !slot->binding.input_map || !slot->binding.input_snapshot) return INPUT_ACTION_INVALID;
    return input_action_find(slot->binding.input_map, action_name);
}

b8 yhost_input_action_down(YSCRIPT_WORLD_HANDLE world, const char* action_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_INPUT_READ, "yhost_input_action_down");
    if (!slot) return false;
    INPUT_ACTION action = find_action(slot, action_name);
    if (action == INPUT_ACTION_INVALID) return false;
    return input_action_down(slot->binding.input_snapshot, action);
}

b8 yhost_input_action_just_pressed(YSCRIPT_WORLD_HANDLE world, const char* action_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_INPUT_READ, "yhost_input_action_just_pressed");
    if (!slot) return false;
    INPUT_ACTION action = find_action(slot, action_name);
    if (action == INPUT_ACTION_INVALID) return false;
    return input_action_just_pressed(slot->binding.input_snapshot, action);
}

b8 yhost_input_action_just_released(YSCRIPT_WORLD_HANDLE world, const char* action_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_INPUT_READ, "yhost_input_action_just_released");
    if (!slot) return false;
    INPUT_ACTION action = find_action(slot, action_name);
    if (action == INPUT_ACTION_INVALID) return false;
    return input_action_just_released(slot->binding.input_snapshot, action);
}

f32 yhost_input_action_value(YSCRIPT_WORLD_HANDLE world, const char* action_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_INPUT_READ, "yhost_input_action_value");
    if (!slot) return 0.0f;
    INPUT_ACTION action = find_action(slot, action_name);
    if (action == INPUT_ACTION_INVALID) return 0.0f;
    return input_action_value(slot->binding.input_snapshot, action);
}

Vector2 yhost_input_action_vector2(YSCRIPT_WORLD_HANDLE world, const char* action_name) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_INPUT_READ, "yhost_input_action_vector2");
    if (!slot) return (Vector2){0};
    INPUT_ACTION action = find_action(slot, action_name);
    if (action == INPUT_ACTION_INVALID) return (Vector2){0};
    return input_action_vector2(slot->binding.input_snapshot, action);
}

// ---- Physics ----

b8 yhost_physics_raycast(YSCRIPT_WORLD_HANDLE world, Vector3 origin, Vector3 direction, f32 max_distance, YHOST_RAY_HIT* out_hit) {
    if (!out_hit) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_PHYSICS_READ, "yhost_physics_raycast");
    if (!slot) return false;
    if (slot->binding.physics_ops && slot->binding.physics_ops->raycast) {
        return slot->binding.physics_ops->raycast(slot->binding.physics_ops_ctx, origin, direction, max_distance, out_hit);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.physics) {
        PHYSICS_RAY_HIT hit = {0};
        if (!scene_physics_ray_cast(slot->binding.physics, origin, direction, max_distance, 0, &hit)) return false;
        *out_hit = (YHOST_RAY_HIT){
            .entity = hit.entity,
            .position = hit.position,
            .normal = hit.normal,
            .distance = hit.distance,
        };
        return true;
    }
#endif
    return false;
}

b8 yhost_physics_force_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 force) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_PHYSICS_WRITE, "yhost_physics_force_add");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.physics_ops && slot->binding.physics_ops->force_add) {
        return slot->binding.physics_ops->force_add(slot->binding.physics_ops_ctx, entity, force);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.physics) return scene_physics_force_add(slot->binding.physics, entity, force);
#endif
    return false;
}

b8 yhost_physics_impulse_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 impulse) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_PHYSICS_WRITE, "yhost_physics_impulse_add");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.physics_ops && slot->binding.physics_ops->impulse_add) {
        return slot->binding.physics_ops->impulse_add(slot->binding.physics_ops_ctx, entity, impulse);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.physics) return scene_physics_impulse_add(slot->binding.physics, entity, impulse);
#endif
    return false;
}

b8 yhost_physics_torque_add(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 torque) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_PHYSICS_WRITE, "yhost_physics_torque_add");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.physics_ops && slot->binding.physics_ops->torque_add) {
        return slot->binding.physics_ops->torque_add(slot->binding.physics_ops_ctx, entity, torque);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.physics) return scene_physics_torque_add(slot->binding.physics, entity, torque);
#endif
    return false;
}

b8 yhost_physics_velocity_set(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_PHYSICS_WRITE, "yhost_physics_velocity_set");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.physics_ops && slot->binding.physics_ops->velocity_set) {
        return slot->binding.physics_ops->velocity_set(slot->binding.physics_ops_ctx, entity, linear, angular);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.physics) return scene_physics_velocity_set(slot->binding.physics, entity, linear, angular);
#endif
    return false;
}

// ---- Audio ----

b8 yhost_audio_play(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_AUDIO_PLAY, "yhost_audio_play");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.audio_ops && slot->binding.audio_ops->play) {
        return slot->binding.audio_ops->play(slot->binding.audio_ops_ctx, entity);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.audio) return scene_audio_play(slot->binding.audio, entity);
#endif
    return false;
}

b8 yhost_audio_stop(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_AUDIO_PLAY, "yhost_audio_stop");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.audio_ops && slot->binding.audio_ops->stop) {
        return slot->binding.audio_ops->stop(slot->binding.audio_ops_ctx, entity);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.audio) return scene_audio_stop(slot->binding.audio, entity);
#endif
    return false;
}

b8 yhost_audio_pause(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity, b8 is_paused) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_AUDIO_PLAY, "yhost_audio_pause");
    if (!slot) return false;
    if (entity_handle_is_valid(entity) && !yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.audio_ops && slot->binding.audio_ops->pause) {
        slot->binding.audio_ops->pause(slot->binding.audio_ops_ctx, entity, is_paused);
        return true;
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.audio) {
        scene_audio_pause(slot->binding.audio, entity, is_paused);
        return true;
    }
#endif
    return false;
}

b8 yhost_audio_is_playing(YSCRIPT_WORLD_HANDLE world, ENTITY_HANDLE entity) {
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_AUDIO_PLAY, "yhost_audio_is_playing");
    if (!slot) return false;
    if (!yworld_is_alive(slot->binding.world, entity)) {
        slot->last_error = YSCRIPT_ERR_STALE_HANDLE;
        return false;
    }
    if (slot->binding.audio_ops && slot->binding.audio_ops->is_playing) {
        return slot->binding.audio_ops->is_playing(slot->binding.audio_ops_ctx, entity);
    }
#ifndef YSCRIPT_STANDALONE
    if (slot->binding.audio) return scene_audio_is_playing(slot->binding.audio, entity);
#endif
    return false;
}

// ---- Events ----

b8 yhost_event_emit(YSCRIPT_WORLD_HANDLE world, const YSCRIPT_EVENT* event) {
    if (!event || event->name == YNAME_NONE) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_EVENTS, "yhost_event_emit");
    if (!slot) return false;
    if (slot->event_count >= YHOST_EVENT_RING_CAP) {
        slot->last_error = YSCRIPT_ERR_BUSY;
        PRINT_WARNING("yhost: event queue full (capacity %u).", YHOST_EVENT_RING_CAP);
        return false;
    }
    slot->event_ring[slot->event_tail] = *event;
    slot->event_tail = (slot->event_tail + 1U) % YHOST_EVENT_RING_CAP;
    ++slot->event_count;
    return true;
}

b8 yhost_event_pop(YSCRIPT_WORLD_HANDLE world, YSCRIPT_EVENT* out_event) {
    if (!out_event) return false;
    YHOST_WORLD_SLOT* slot = world_slot_get(world);
    if (!slot || slot->event_count == 0) return false;
    *out_event = slot->event_ring[slot->event_head];
    slot->event_head = (slot->event_head + 1U) % YHOST_EVENT_RING_CAP;
    --slot->event_count;
    return true;
}

// ---- Logging ----

b8 yhost_log(YSCRIPT_WORLD_HANDLE world, E_YSCRIPT_LOG_LEVEL level, const char* message) {
    if (!message) return false;
    YHOST_WORLD_SLOT* slot = world_require(world, YSCRIPT_CAP_LOG, "yhost_log");
    if (!slot) return false;
    E_LOG_LEVEL engine_level = LOG_LEVEL_INFO;
    switch (level) {
        case YSCRIPT_LOG_DEBUG: engine_level = LOG_LEVEL_DEBUG; break;
        case YSCRIPT_LOG_INFO: engine_level = LOG_LEVEL_INFO; break;
        case YSCRIPT_LOG_WARN: engine_level = LOG_LEVEL_WARNING; break;
        case YSCRIPT_LOG_ERROR: engine_level = LOG_LEVEL_ERROR; break;
        default: break;
    }
    log_output(engine_level, "[script] %s", message);
    return true;
}

