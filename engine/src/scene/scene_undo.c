#include "scene_undo.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "scene_source.h"

#include <string.h>

// Steps don't have handles of entities but numbers, which stay the same when an entity gets another handle. In kept values,
// an ENTITY_HANDLE has the number as its index, and generation 1. 0: no entity.
#define NO_MEMORY_NUMBER 0xFFFFFFFFU
#define HANDLES_BEFORE 4

typedef struct NUMBERED {
    ENTITY_HANDLE now;  // Can be gone.
    ENTITY_HANDLE before[HANDLES_BEFORE];
    u32 refs;
    u32 next_free;
    u32 watch;  // In `watches`, + 1.
} NUMBERED;

typedef struct HANDLE_LINE {
    u64 handle;  // 0: free.
    u64 number;
} HANDLE_LINE;

// The table of a component type when a value was kept.
typedef struct LAYOUT {
    YSTRUCT_DESC* desc;
    u64 desc_size;
    u32 refs;
    u32 registrations;  // When it was compared with the type.
} LAYOUT;

// An entity whose changes are found by comparing.
typedef struct WATCH {
    u32 number;
    u8* entity;  // A KEPT_ENTITY.
    u64 size;
} WATCH;

struct SCENE_UNDO {
    SCENE_TREE* tree;
    YUNDO* journal;
    u32 type;
    LAYOUT* layouts[YWORLD_MAX_COMPONENTS + 1];  // The newest.
    NUMBERED* numbered;  // From 1 on.
    u32 numbered_count;
    u32 numbered_capacity;
    u32 first_free;
    HANDLE_LINE* handles;  // Also of those before.
    u32 handle_count;
    u32 handle_capacity;  // A power of two.
    u32* returned;  // Numbers of entities with a new handle that others don't have yet. Referenced.
    u32 returned_count;
    u32 returned_capacity;
    WATCH* watches;
    u32 watch_count;
    u32 watch_capacity;
    void* scratch[3];
    u64 scratch_size[3];
};

typedef enum KIND {
    KIND_PROPERTY,   // `component`, `property`, `layout`. Then the other value.
    KIND_COMPONENT,  // `component`, `layout` if it isn't a tag. With has_value, the component that isn't there follows.
    KIND_PLACE,      // `parent` and `before`, where it isn't.
    KIND_TREE,       // With has_value, `count` KEPT_ENTITYs follow, which aren't there: the first goes to `parent` and `before`. Otherwise their numbers.
    KIND_KEPT,       // SCENE_ENTITY_COMP.kept follows, with `serial`.
    // What saving changed:
    KIND_IDENTITY,  // `scope`, `id` and `serial` of an entity.
    KIND_SCOPE,     // `parent_scope` and `id` of `scope`.
    KIND_TEXT,      // The text of `scope` follows.
} KIND;

typedef struct CHANGE {
    KIND kind;
    u32 number;  // Of the entity.
    COMPONENT_ID component;
    u32 size;  // Of what follows. Not for KIND_TREE.
    yname property;
    LAYOUT* layout;
    SCENE_SCOPE* scope;
    SCENE_SCOPE* parent_scope;
    u32 parent;
    u32 before;
    u32 count;
    u32 id;
    u32 serial;
    b8 has_value;
} CHANGE;

typedef struct KEPT_COMPONENT {
    COMPONENT_ID component;
    u32 size;        // Of the value, which follows.
    LAYOUT* layout;  // 0: a tag.
} KEPT_COMPONENT;

// Followed by `kept`, and by its components.
typedef struct KEPT_ENTITY {
    u32 number;
    u32 parent;  // An earlier one. NO_PLACE for the first.
    u32 component_count;
    u32 id;
    u32 kept_size;
    u32 kept_serial;
    u64 roots;  // Of which scopes it is the first entity, its own one being bit 0, the next one above bit 1.
    SCENE_SCOPE* scope;
    b8 has_scene_entity;
    b8 has_hierarchy;
} KEPT_ENTITY;

#define PAD(size) (((u64)(size) + 15) & ~15ULL)
#define CHANGE_HEAD PAD(sizeof(CHANGE))

static ECS_MEMORY* memory_of(const SCENE_UNDO* undo) {
    return &yworld_storage(undo->tree->world)->memory;
}

static void* payload(CHANGE* change) {
    return (u8*)change + CHANGE_HEAD;
}

// Zeros. Valid until the same place is asked for again.
static void* scratch_get(SCENE_UNDO* undo, u32 place, u64 size) {
    if (undo->scratch_size[place] < size) {
        if (undo->scratch[place]) yfree(undo->scratch[place]);
        undo->scratch[place] = yallocate_aligned(size, YWORLD_MAX_COMPONENT_ALIGNMENT, MEMORY_TAG_SCENE);
        undo->scratch_size[place] = size;
    }
    memset(undo->scratch[place], 0, size);
    return undo->scratch[place];
}

static b8 list_reserve(SCENE_UNDO* undo, void** list, u32 count, u32* capacity, u64 size) {
    if (count <= *capacity) return true;
    u32 larger = *capacity ? *capacity * 2 : 16;
    while (larger < count) larger *= 2;
    void* grown = yundo_allocate(undo->journal, larger * size);
    if (!grown) return false;
    if (*list) memcpy(grown, *list, *capacity * size);
    yundo_free(undo->journal, *list, *capacity * size);
    *list = grown;
    *capacity = larger;
    return true;
}

// ---- Numbers of entities ----

static u64 handle_key(ENTITY_HANDLE handle) {
    return (u64)handle.index << 32 | handle.generation;
}

static u32 handle_place(const SCENE_UNDO* undo, u64 key) {
    u32 i = (u32)mix(key) & (undo->handle_capacity - 1);
    while (undo->handles[i].handle && undo->handles[i].handle != key) i = (i + 1) & (undo->handle_capacity - 1);
    return i;
}

// 0: it has none.
static u32 number_find(const SCENE_UNDO* undo, ENTITY_HANDLE handle) {
    if (!undo->handle_count || !entity_handle_is_valid(handle)) return 0;
    return (u32)undo->handles[handle_place(undo, handle_key(handle))].number;
}

static b8 handles_reserve(SCENE_UNDO* undo, u32 more) {
    if ((undo->handle_count + more) * 2 <= undo->handle_capacity) return true;
    u32 capacity = undo->handle_capacity ? undo->handle_capacity : 64;
    while ((undo->handle_count + more) * 2 > capacity) capacity *= 2;
    HANDLE_LINE* handles = yundo_allocate(undo->journal, sizeof(HANDLE_LINE) * capacity);
    if (!handles) return false;
    HANDLE_LINE* old = undo->handles;
    const u32 old_capacity = undo->handle_capacity;
    undo->handles = handles;
    undo->handle_capacity = capacity;
    for (u32 i = 0; i < old_capacity; ++i) {
        if (old[i].handle) handles[handle_place(undo, old[i].handle)] = old[i];
    }
    yundo_free(undo->journal, old, sizeof(HANDLE_LINE) * old_capacity);
    return true;
}

static void handle_put(SCENE_UNDO* undo, ENTITY_HANDLE handle, u32 number) {
    HANDLE_LINE* line = &undo->handles[handle_place(undo, handle_key(handle))];
    if (!line->handle) ++undo->handle_count;
    *line = (HANDLE_LINE){handle_key(handle), number};
}

static void handle_forget(SCENE_UNDO* undo, ENTITY_HANDLE handle) {
    if (!entity_handle_is_valid(handle)) return;
    const u32 mask = undo->handle_capacity - 1;
    u32 hole = handle_place(undo, handle_key(handle));
    if (!undo->handles[hole].handle) return;
    --undo->handle_count;
    // Those behind it come closer to where they belong.
    for (u32 i = (hole + 1) & mask; undo->handles[i].handle; i = (i + 1) & mask) {
        const u32 wanted = (u32)mix(undo->handles[i].handle) & mask;
        if (((i - wanted) & mask) < ((i - hole) & mask)) continue;
        undo->handles[hole] = undo->handles[i];
        hole = i;
    }
    undo->handles[hole] = (HANDLE_LINE){0};
}

// Referenced for the caller. 0 for no entity, NO_MEMORY_NUMBER without memory.
static u32 number_take(SCENE_UNDO* undo, ENTITY_HANDLE handle) {
    if (!entity_handle_is_valid(handle)) return 0;
    u32 number = number_find(undo, handle);
    if (!number) {
        if (!handles_reserve(undo, 1)) return NO_MEMORY_NUMBER;
        if (undo->first_free) {
            number = undo->first_free;
            undo->first_free = undo->numbered[number].next_free;
        } else {
            if (!list_reserve(undo, (void**)&undo->numbered, undo->numbered_count + 2, &undo->numbered_capacity, sizeof(NUMBERED))) return NO_MEMORY_NUMBER;
            number = ++undo->numbered_count;
        }
        undo->numbered[number] = (NUMBERED){.now = handle};
        handle_put(undo, handle, number);
    }
    ++undo->numbered[number].refs;
    return number;
}

static void number_release(SCENE_UNDO* undo, u32 number) {
    if (!number || number == NO_MEMORY_NUMBER || --undo->numbered[number].refs) return;
    NUMBERED* numbered = &undo->numbered[number];
    handle_forget(undo, numbered->now);
    for (u32 i = 0; i < HANDLES_BEFORE; ++i) handle_forget(undo, numbered->before[i]);
    *numbered = (NUMBERED){.next_free = undo->first_free};
    undo->first_free = number;
}

// It came back. There is room in the table.
static void number_move(SCENE_UNDO* undo, u32 number, ENTITY_HANDLE handle) {
    NUMBERED* numbered = &undo->numbered[number];
    handle_forget(undo, numbered->before[HANDLES_BEFORE - 1]);
    for (u32 i = HANDLES_BEFORE - 1; i; --i) numbered->before[i] = numbered->before[i - 1];
    numbered->before[0] = numbered->now;
    numbered->now = handle;
    handle_put(undo, handle, number);
}

static ENTITY_HANDLE entity_of(const SCENE_UNDO* undo, u32 number) {
    return undo->numbered[number].now;
}

static b8 is_there(const SCENE_UNDO* undo, u32 number) {
    return number && yworld_is_alive(undo->tree->world, entity_of(undo, number));
}

// ---- Tables ----

static void layout_release(SCENE_UNDO* undo, LAYOUT* layout) {
    if (!layout || --layout->refs) return;
    const ALLOCATOR allocator = yworld_storage(undo->tree->world)->memory.allocator;
    ystruct_free(layout->desc, &allocator, layout->desc_size);
    yundo_free(undo->journal, layout, sizeof(LAYOUT));
}

// Of a type with properties, as they are now. Not referenced for the caller. 0 without memory.
static LAYOUT* layout_now(SCENE_UNDO* undo, COMPONENT_ID component) {
    LAYOUT* layout = undo->layouts[component];
    const u32 registrations = yworld_registration_count(undo->tree->world);
    if (layout && layout->registrations == registrations) return layout;
    const YSTRUCT_DESC* desc = yworld_component_desc(undo->tree->world, component)->properties;
    // Also the other way, so that no field is missing, or has another name.
    if (layout && ystruct_is_same(layout->desc, desc) && ystruct_is_same(desc, layout->desc)) {
        layout->registrations = registrations;
        return layout;
    }
    LAYOUT* made = yundo_allocate(undo->journal, sizeof(LAYOUT));
    if (!made) return 0;
    *made = (LAYOUT){.refs = 1, .registrations = registrations};
    const ALLOCATOR allocator = yworld_storage(undo->tree->world)->memory.allocator;
    made->desc = ystruct_copy(desc, &allocator, MEMORY_TAG_SCENE, &made->desc_size);
    if (!made->desc) {
        yundo_free(undo->journal, made, sizeof(LAYOUT));
        return 0;
    }
    undo->layouts[component] = made;
    layout_release(undo, layout);
    return made;
}

// ---- Values ----

typedef struct TAKING {
    SCENE_UNDO* undo;
    b8 is_out;
} TAKING;

static void handle_take(ENTITY_HANDLE* handle, void* context) {
    TAKING* taking = context;
    const u32 number = taking->is_out ? NO_MEMORY_NUMBER : number_take(taking->undo, *handle);
    if (number == NO_MEMORY_NUMBER) taking->is_out = true;
    *handle = number && number != NO_MEMORY_NUMBER ? (ENTITY_HANDLE){number, 1} : ENTITY_HANDLE_INVALID;
}

static void handle_release(ENTITY_HANDLE* handle, void* context) {
    if (entity_handle_is_valid(*handle)) number_release(context, handle->index);
    *handle = ENTITY_HANDLE_INVALID;
}

static void handle_reference(ENTITY_HANDLE* handle, void* context) {
    if (entity_handle_is_valid(*handle)) ++((SCENE_UNDO*)context)->numbered[handle->index].refs;
}

static void handle_resolve(ENTITY_HANDLE* handle, void* context) {
    if (entity_handle_is_valid(*handle)) *handle = entity_of(context, handle->index);
}

// From handles to numbers, which are referenced then. False without memory, and none is.
static b8 value_take(SCENE_UNDO* undo, const YPROPERTY_DESC* property, void* value) {
    TAKING taking = {undo, false};
    scene_handles_visit_value(property, value, handle_take, &taking);
    if (taking.is_out) scene_handles_visit_value(property, value, handle_release, undo);
    return !taking.is_out;
}

static b8 struct_take(SCENE_UNDO* undo, const YSTRUCT_DESC* desc, void* structure) {
    TAKING taking = {undo, false};
    scene_handles_visit(desc, structure, handle_take, &taking);
    if (taking.is_out) scene_handles_visit(desc, structure, handle_release, undo);
    return !taking.is_out;
}

// What files know of a component. Everything else can be a pointer that somebody frees.
static void struct_copy(const YSTRUCT_DESC* desc, const void* from, void* to) {
    memcpy(to, desc->default_value, desc->size);
    for (u32 i = 0; i < desc->property_count; ++i) yproperty_set(&desc->properties[i], to, yproperty_get(&desc->properties[i], from));
}

static const YPROPERTY_DESC* own_property(const LAYOUT* layout, yname name) {
    for (u32 i = 0; i < layout->desc->property_count; ++i) {
        if (yname_hash(layout->desc->properties[i].name) == name) return &layout->desc->properties[i];
    }
    return 0;
}

static b8 can_undo_component(const SCENE_UNDO* undo, COMPONENT_ID component) {
    return scene_component_is_in_files(undo->tree, component, yworld_component_desc(undo->tree->world, component));
}

// ---- Kept entities ----

static b8 is_kept(const SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component) {
    return yworld_has(undo->tree->world, entity, component) && can_undo_component(undo, component);
}

static u64 entity_size(const SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    const YWORLD* world = undo->tree->world;
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(world, entity, undo->tree->scene_entity);
    u64 size = PAD(sizeof(KEPT_ENTITY)) + PAD(scene_entity ? scene_entity->kept_size : 0);
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (is_kept(undo, entity, component)) size += PAD(sizeof(KEPT_COMPONENT)) + PAD(yworld_component_desc(world, component)->size);
    }
    return size;
}

// `at` has entity_size bytes of zeros. Whatever is there afterwards can be released, also without memory.
static b8 entity_keep(SCENE_UNDO* undo, ENTITY_HANDLE entity, u32 parent, u8** at) {
    const YWORLD* world = undo->tree->world;
    KEPT_ENTITY* kept = (KEPT_ENTITY*)*at;
    *at += PAD(sizeof(KEPT_ENTITY));
    *kept = (KEPT_ENTITY){.number = number_take(undo, entity), .parent = parent};
    if (kept->number == NO_MEMORY_NUMBER) return false;
    kept->has_hierarchy = yworld_has(world, entity, undo->tree->hierarchy);
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(world, entity, undo->tree->scene_entity);
    if (scene_entity) {
        kept->has_scene_entity = true;
        kept->id = scene_entity->id;
        kept->kept_serial = scene_entity->kept_serial;
        kept->scope = scene_entity->scope;
        if (kept->scope) ++kept->scope->refs;
        u32 bit = 0;
        for (const SCENE_SCOPE* scope = kept->scope; scope && bit < 64; scope = scope->parent, ++bit) {
            if (entity_handle_equals(scope->root, entity)) kept->roots |= 1ULL << bit;
        }
        if (scene_entity->kept) {
            kept->kept_size = scene_entity->kept_size;
            memcpy(*at, scene_entity->kept, scene_entity->kept_size);
            *at += PAD(scene_entity->kept_size);
        }
    }
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (!is_kept(undo, entity, component)) continue;
        KEPT_COMPONENT* line = (KEPT_COMPONENT*)*at;
        *line = (KEPT_COMPONENT){.component = component};
        *at += PAD(sizeof(KEPT_COMPONENT));
        const COMPONENT_DESC* desc = yworld_component_desc(world, component);
        if (desc->size) {
            LAYOUT* layout = layout_now(undo, component);
            if (!layout) return false;
            struct_copy(layout->desc, yworld_get(world, entity, component), *at);
            if (!struct_take(undo, layout->desc, *at)) return false;
            line->layout = layout;
            line->size = desc->size;
            ++layout->refs;
            *at += PAD(desc->size);
        }
        ++kept->component_count;
    }
    return true;
}

static KEPT_COMPONENT* first_component(KEPT_ENTITY* entity) {
    return (KEPT_COMPONENT*)((u8*)entity + PAD(sizeof(KEPT_ENTITY)) + PAD(entity->kept_size));
}

static void* component_value(KEPT_COMPONENT* component) {
    return (u8*)component + PAD(sizeof(KEPT_COMPONENT));
}

static KEPT_COMPONENT* next_component(KEPT_COMPONENT* component) {
    return (KEPT_COMPONENT*)((u8*)component_value(component) + PAD(component->size));
}

// What comes after the last component is the next entity.
static KEPT_ENTITY* next_entity(KEPT_ENTITY* entity) {
    KEPT_COMPONENT* component = first_component(entity);
    for (u32 i = 0; i < entity->component_count; ++i) component = next_component(component);
    return (KEPT_ENTITY*)component;
}

static void entity_release(SCENE_UNDO* undo, KEPT_ENTITY* entity) {
    KEPT_COMPONENT* component = first_component(entity);
    for (u32 i = 0; i < entity->component_count; ++i, component = next_component(component)) {
        if (!component->layout) continue;
        scene_handles_visit(component->layout->desc, component_value(component), handle_release, undo);
        layout_release(undo, component->layout);
    }
    scene_scope_release(undo->tree, entity->scope);
    number_release(undo, entity->number);
}

// ---- Steps ----

static void change_release(SCENE_UNDO* undo, CHANGE* change) {
    if (change->kind == KIND_TREE) {
        if (change->has_value) {
            KEPT_ENTITY* entity = payload(change);
            for (u32 i = 0; i < change->count; ++i) {
                KEPT_ENTITY* next = next_entity(entity);
                entity_release(undo, entity);
                entity = next;
            }
        } else {
            const u32* numbers = payload(change);
            for (u32 i = 0; i < change->count; ++i) number_release(undo, numbers[i]);
        }
    } else if (change->layout) {
        if (change->kind == KIND_PROPERTY) {
            scene_handles_visit_value(own_property(change->layout, change->property), payload(change), handle_release, undo);
        } else if (change->has_value) {
            scene_handles_visit(change->layout->desc, payload(change), handle_release, undo);
        }
    }
    layout_release(undo, change->layout);
    scene_scope_release(undo->tree, change->scope);
    scene_scope_release(undo->tree, change->parent_scope);
    number_release(undo, change->number);
    number_release(undo, change->parent);
    number_release(undo, change->before);
}

static void undo_drop(YUNDO* journal, YUNDO_STEP* step, void* user_data) {
    (void)journal;
    change_release(user_data, step->data);
}

static void step_replace(SCENE_UNDO* undo, YUNDO_STEP* step, CHANGE* change, u64 size) {
    yundo_free(undo->journal, step->data, step->size);
    *step = (YUNDO_STEP){change, size};
}

// Where an entity is. False without memory, and nothing is referenced.
static b8 place_take(SCENE_UNDO* undo, ENTITY_HANDLE entity, u32* out_parent, u32* out_before) {
    const HIERARCHY_COMP* links = yworld_get(undo->tree->world, entity, undo->tree->hierarchy);
    const u32 parent = number_take(undo, links ? links->parent : ENTITY_HANDLE_INVALID);
    const u32 before = number_take(undo, links ? links->next_sibling : ENTITY_HANDLE_INVALID);
    if (parent == NO_MEMORY_NUMBER || before == NO_MEMORY_NUMBER) {
        number_release(undo, parent);
        number_release(undo, before);
        return false;
    }
    *out_parent = parent;
    *out_before = before;
    return true;
}

static b8 is_below(const SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE above) {
    while (entity_handle_is_valid(entity)) {
        if (entity_handle_equals(entity, above)) return true;
        const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
        entity = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    return false;
}

// Before `before`, if that is still there. Otherwise as the last child.
static b8 place_set(SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent, u32 before) {
    ENTITY_HANDLE sibling = is_there(undo, before) ? entity_of(undo, before) : ENTITY_HANDLE_INVALID;
    const HIERARCHY_COMP* links = yworld_get(undo->tree->world, sibling, undo->tree->hierarchy);
    if (!links || !entity_handle_is_valid(parent) || !entity_handle_equals(links->parent, parent)) sibling = ENTITY_HANDLE_INVALID;
    return scene_tree_parent_set_before(undo->tree, entity, parent, sibling);
}

static E_YUNDO_RESULT property_apply(SCENE_UNDO* undo, YUNDO_STEP* step, b8 is_cancel) {
    CHANGE* change = step->data;
    YWORLD* world = undo->tree->world;
    const COMPONENT_DESC* desc = yworld_component_desc(world, change->component);
    if (!is_there(undo, change->number) || !desc->properties) return YUNDO_NOTHING;
    const ENTITY_HANDLE entity = entity_of(undo, change->number);
    const void* live = yworld_get(world, entity, change->component);
    if (!live) return YUNDO_NOTHING;
    LAYOUT* layout = layout_now(undo, change->component);
    if (!layout) return YUNDO_FAILED;

    const YPROPERTY_DESC* old_property = own_property(change->layout, change->property);
    const YPROPERTY_DESC* property = layout == change->layout ? old_property : 0;
    const void* wanted = payload(change);
    if (!property) {
        for (u32 i = 0; i < layout->desc->property_count && !property; ++i) {
            if (ystruct_convert_source(change->layout->desc, &layout->desc->properties[i]) == old_property) property = &layout->desc->properties[i];
        }
        if (!property) return YUNDO_NOTHING;
        void* old_struct = scratch_get(undo, 0, change->layout->desc->size);
        memcpy(old_struct, change->layout->desc->default_value, change->layout->desc->size);
        yproperty_set(old_property, old_struct, wanted);
        void* new_struct = scratch_get(undo, 1, layout->desc->size);
        ystruct_convert(change->layout->desc, old_struct, layout->desc, new_struct);
        wanted = yproperty_get(property, new_struct);
    }
    if (is_cancel && layout == change->layout) {
        void* value = scratch_get(undo, 0, property->size);
        memcpy(value, wanted, property->size);
        scene_handles_visit_value(property, value, handle_resolve, undo);
        yworld_property_set(world, entity, change->component, yname_hash(property->name), value);
        return YUNDO_DONE;
    }
    void* now = scratch_get(undo, 2, property->size);
    memcpy(now, yproperty_get(property, live), property->size);
    if (!value_take(undo, property, now)) return YUNDO_FAILED;
    if (yproperty_equals(property, now, wanted)) {
        scene_handles_visit_value(property, now, handle_release, undo);
        return YUNDO_NOTHING;
    }
    CHANGE* next = change;
    if (layout != change->layout) {
        next = yundo_allocate(undo->journal, CHANGE_HEAD + property->size);
        if (!next) {
            scene_handles_visit_value(property, now, handle_release, undo);
            return YUNDO_FAILED;
        }
        *next = (CHANGE){.kind = KIND_PROPERTY, .number = change->number, .component = change->component, .size = property->size,
            .property = yname_hash(property->name), .layout = layout};
        ++layout->refs;
        ++undo->numbered[next->number].refs;
    }
    void* value = scratch_get(undo, 0, property->size);
    memcpy(value, wanted, property->size);
    scene_handles_visit_value(property, value, handle_resolve, undo);
    yworld_property_set(world, entity, change->component, yname_hash(property->name), value);
    if (next == change) {
        scene_handles_visit_value(property, payload(change), handle_release, undo);
    } else {
        change_release(undo, change);
        step_replace(undo, step, next, CHANGE_HEAD + property->size);
    }
    memcpy(payload(next), now, property->size);
    return YUNDO_DONE;
}

// A step for a component as it is now, or that isn't there. 0 without memory.
static CHANGE* component_change_make(SCENE_UNDO* undo, u32 number, COMPONENT_ID component, u64* out_size) {
    YWORLD* world = undo->tree->world;
    const ENTITY_HANDLE entity = entity_of(undo, number);
    const b8 has_value = yworld_has(world, entity, component);
    const u32 size = yworld_component_desc(world, component)->size;
    LAYOUT* layout = size ? layout_now(undo, component) : 0;
    if (size && !layout) return 0;
    *out_size = CHANGE_HEAD + (has_value ? size : 0);
    CHANGE* change = yundo_allocate(undo->journal, *out_size);
    if (!change) return 0;
    *change = (CHANGE){.kind = KIND_COMPONENT, .component = component, .has_value = has_value};
    if (has_value && size) {
        struct_copy(layout->desc, yworld_get(world, entity, component), payload(change));
        if (!struct_take(undo, layout->desc, payload(change))) {
            yundo_free(undo->journal, change, *out_size);
            return 0;
        }
        change->size = size;
    }
    change->number = number;
    ++undo->numbered[number].refs;
    change->layout = layout;
    if (layout) ++layout->refs;
    return change;
}

static E_YUNDO_RESULT component_apply(SCENE_UNDO* undo, YUNDO_STEP* step, b8 is_cancel) {
    CHANGE* change = step->data;
    YWORLD* world = undo->tree->world;
    if (!is_there(undo, change->number) || !can_undo_component(undo, change->component)) return YUNDO_NOTHING;
    const ENTITY_HANDLE entity = entity_of(undo, change->number);
    const u32 desc_size = yworld_component_desc(world, change->component)->size;
    if (yworld_has(world, entity, change->component) == change->has_value || (desc_size != 0) != (change->layout != 0)) return YUNDO_NOTHING;
    if (is_cancel && !change->has_value) return yworld_remove(world, entity, change->component) ? YUNDO_DONE : YUNDO_FAILED;
    u64 size;
    CHANGE* next = component_change_make(undo, change->number, change->component, &size);
    if (!next) return YUNDO_FAILED;
    b8 ok;
    if (next->has_value) {
        ok = yworld_remove(world, entity, change->component);
    } else if (desc_size) {
        void* value = scratch_get(undo, 0, desc_size);
        const YSTRUCT_DESC* desc = next->layout->desc;
        if (change->layout == next->layout) {
            memcpy(value, payload(change), desc_size);
        } else {
            ystruct_convert(change->layout->desc, payload(change), desc, value);
        }
        scene_handles_visit(desc, value, handle_resolve, undo);
        ok = yworld_add(world, entity, change->component, value);
    } else {
        ok = yworld_add(world, entity, change->component, 0);
    }
    if (!ok) {
        change_release(undo, next);
        yundo_free(undo->journal, next, size);
        return YUNDO_FAILED;
    }
    change_release(undo, change);
    step_replace(undo, step, next, size);
    return YUNDO_DONE;
}

static E_YUNDO_RESULT place_apply(SCENE_UNDO* undo, YUNDO_STEP* step, b8 is_cancel) {
    CHANGE* change = step->data;
    if (!is_there(undo, change->number) || (change->parent && !is_there(undo, change->parent))) return YUNDO_NOTHING;
    const ENTITY_HANDLE entity = entity_of(undo, change->number);
    const ENTITY_HANDLE parent = change->parent ? entity_of(undo, change->parent) : ENTITY_HANDLE_INVALID;
    if (is_below(undo->tree, parent, entity)) return YUNDO_NOTHING;
    if (is_cancel) return place_set(undo, entity, parent, change->before) ? YUNDO_DONE : YUNDO_FAILED;
    u32 old_parent, old_before;
    if (!place_take(undo, entity, &old_parent, &old_before)) return YUNDO_FAILED;
    if (!place_set(undo, entity, parent, change->before)) {
        number_release(undo, old_parent);
        number_release(undo, old_before);
        return YUNDO_FAILED;
    }
    number_release(undo, change->parent);
    number_release(undo, change->before);
    change->parent = old_parent;
    change->before = old_before;
    return YUNDO_DONE;
}

static u64 tree_size(const SCENE_UNDO* undo, ENTITY_HANDLE root) {
    u64 size = CHANGE_HEAD;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(undo->tree, root, entity)) size += entity_size(undo, entity);
    return size;
}

// Fills `change`, which has tree_size bytes of zeros. It can be released also if this is false, without memory.
static b8 tree_keep(SCENE_UNDO* undo, ENTITY_HANDLE root, CHANGE* change) {
    const SCENE_TREE* tree = undo->tree;
    *change = (CHANGE){.kind = KIND_TREE, .has_value = true};
    if (!place_take(undo, root, &change->parent, &change->before)) return false;
    const u32 number = number_take(undo, root);
    if (number == NO_MEMORY_NUMBER) return false;
    change->number = number;
    MAP places = {0};
    u8* at = payload(change);
    b8 ok = true;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity) && ok; entity = scene_tree_next(tree, root, entity)) {
        const HIERARCHY_COMP* links = change->count ? yworld_get(tree->world, entity, tree->hierarchy) : 0;
        const u32 parent = links ? (u32)map_get(&places, (u64)links->parent.index + 1) - 1 : NO_PLACE;
        ok = entity_keep(undo, entity, parent, &at);
        ++change->count;
        map_put(&places, (u64)entity.index + 1, change->count);
    }
    map_destroy(&places);
    return ok;
}

static void tree_remove(const SCENE_UNDO* undo, ENTITY_HANDLE root) {
    // One by one from the last one on: removing children with their parent can need memory.
    while (yworld_is_alive(undo->tree->world, root)) {
        ENTITY_HANDLE last = root;
        for (const HIERARCHY_COMP* links; (links = yworld_get(undo->tree->world, last, undo->tree->hierarchy)) && entity_handle_is_valid(links->last_child);) last = links->last_child;
        if (!yworld_despawn(undo->tree->world, last)) break;
    }
}

// With numbers instead of handles in its components.
static ENTITY_HANDLE entity_spawn(SCENE_UNDO* undo, KEPT_ENTITY* entity) {
    const SCENE_TREE* tree = undo->tree;
    COMPONENT_VALUE values[YWORLD_MAX_COMPONENTS + 3];
    u32 count = 0;
    u64 size = 0;
    KEPT_COMPONENT* component = first_component(entity);
    for (u32 i = 0; i < entity->component_count; ++i, component = next_component(component)) {
        size += yworld_component_desc(tree->world, component->component)->size + YWORLD_MAX_COMPONENT_ALIGNMENT;
    }
    u8* room = scratch_get(undo, 0, size + 1);
    component = first_component(entity);
    for (u32 i = 0; i < entity->component_count; ++i, component = next_component(component)) {
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component->component);
        if (!can_undo_component(undo, component->component) || (desc->size != 0) != (component->layout != 0)) continue;
        values[count++] = (COMPONENT_VALUE){component->component, desc->size ? room : 0};
        if (desc->size) ystruct_convert(component->layout->desc, component_value(component), desc->properties, room);
        room += (desc->size + YWORLD_MAX_COMPONENT_ALIGNMENT - 1) & ~(u64)(YWORLD_MAX_COMPONENT_ALIGNMENT - 1);
        if (component->component == tree->transform) values[count++] = (COMPONENT_VALUE){tree->world_transform, 0};
    }
    if (entity->has_hierarchy) values[count++] = (COMPONENT_VALUE){tree->hierarchy, 0};
    SCENE_ENTITY_COMP scene_entity = {.id = entity->id, .kept_serial = entity->kept_serial, .scope = entity->scope};
    if (entity->kept_size) {
        scene_entity.kept = ecs_allocate(memory_of(undo), entity->kept_size, 1);
        if (!scene_entity.kept) return ENTITY_HANDLE_INVALID;
        memcpy(scene_entity.kept, (u8*)entity + PAD(sizeof(KEPT_ENTITY)), entity->kept_size);
        scene_entity.kept_size = entity->kept_size;
    }
    if (entity->has_scene_entity) values[count++] = (COMPONENT_VALUE){tree->scene_entity, &scene_entity};
    const ENTITY_HANDLE spawned = yworld_spawn(tree->world, values, count);
    if (!entity_handle_is_valid(spawned)) {
        scene_kept_free(undo->tree, &scene_entity);
    } else if (entity->scope) {
        ++entity->scope->refs;
    }
    return spawned;
}

static E_YUNDO_RESULT tree_restore(SCENE_UNDO* undo, YUNDO_STEP* step) {
    CHANGE* change = step->data;
    SCENE_TREE* tree = undo->tree;
    if (is_there(undo, change->number) || (change->parent && !is_there(undo, change->parent))) return YUNDO_NOTHING;
    const u32 count = change->count;
    const u64 size = CHANGE_HEAD + sizeof(u32) * count;
    if (!handles_reserve(undo, count) || !list_reserve(undo, (void**)&undo->returned, undo->returned_count + count, &undo->returned_capacity, sizeof(u32))) return YUNDO_FAILED;
    CHANGE* next = yundo_allocate(undo->journal, size);
    if (!next) return YUNDO_FAILED;

    ENTITY_HANDLE* entities = yallocate_aligned(sizeof(ENTITY_HANDLE) * count, 8, MEMORY_TAG_SCENE);
    u32 made = 0;
    b8 ok = true;
    KEPT_ENTITY* entity = payload(change);
    for (; made < count && ok; entity = next_entity(entity)) {
        entities[made] = entity_spawn(undo, entity);
        ok = entity_handle_is_valid(entities[made]);
        if (!ok) break;
        const u32 place = made++;
        if (place) {
            ok = scene_tree_parent_set(tree, entities[place], entities[entity->parent]);
        } else if (change->parent) {
            ok = place_set(undo, entities[0], entity_of(undo, change->parent), change->before);
        }
    }
    if (!ok) {
        while (made) yworld_despawn(tree->world, entities[--made]);
        yfree(entities);
        yundo_free(undo->journal, next, size);
        return YUNDO_FAILED;
    }

    *next = (CHANGE){.kind = KIND_TREE, .number = change->number, .count = count};
    ++undo->numbered[next->number].refs;
    entity = payload(change);
    for (u32 i = 0; i < count; ++i, entity = next_entity(entity)) {
        number_move(undo, entity->number, entities[i]);
        ((u32*)payload(next))[i] = entity->number;
        undo->returned[undo->returned_count++] = entity->number;
        undo->numbered[entity->number].refs += 2;
        u32 bit = 0;
        for (SCENE_SCOPE* scope = entity->scope; scope && bit < 64; scope = scope->parent, ++bit) {
            if (entity->roots >> bit & 1) scope->root = entities[i];
        }
    }
    entity = payload(change);
    for (u32 i = 0; i < count; ++i, entity = next_entity(entity)) {
        const KEPT_COMPONENT* component = first_component(entity);
        for (u32 k = 0; k < entity->component_count; ++k, component = next_component((KEPT_COMPONENT*)component)) {
            void* value = component->layout ? yworld_get(tree->world, entities[i], component->component) : 0;
            if (value) scene_handles_visit(yworld_component_desc(tree->world, component->component)->properties, value, handle_resolve, undo);
        }
    }
    yfree(entities);
    change_release(undo, change);
    step_replace(undo, step, next, size);
    return YUNDO_DONE;
}

static E_YUNDO_RESULT tree_apply(SCENE_UNDO* undo, YUNDO_STEP* step, b8 is_cancel) {
    CHANGE* change = step->data;
    if (change->has_value) return tree_restore(undo, step);
    if (!is_there(undo, change->number)) return YUNDO_NOTHING;
    const ENTITY_HANDLE root = entity_of(undo, change->number);
    if (is_cancel) {
        tree_remove(undo, root);
        return YUNDO_DONE;
    }
    const u64 size = tree_size(undo, root);
    CHANGE* next = yundo_allocate(undo->journal, size);
    if (!next) return YUNDO_FAILED;
    if (!tree_keep(undo, root, next)) {
        change_release(undo, next);
        yundo_free(undo->journal, next, size);
        return YUNDO_FAILED;
    }
    tree_remove(undo, root);
    change_release(undo, change);
    step_replace(undo, step, next, size);
    return YUNDO_DONE;
}

static E_YUNDO_RESULT kept_apply(SCENE_UNDO* undo, YUNDO_STEP* step) {
    CHANGE* change = step->data;
    SCENE_ENTITY_COMP* scene_entity = is_there(undo, change->number) ? yworld_get(undo->tree->world, entity_of(undo, change->number), undo->tree->scene_entity) : 0;
    if (!scene_entity) return YUNDO_NOTHING;
    const u32 old_size = scene_entity->kept ? scene_entity->kept_size : 0;
    const u64 size = CHANGE_HEAD + old_size;
    char* text = change->size ? ecs_allocate(memory_of(undo), change->size, 1) : 0;
    CHANGE* next = !change->size || text ? yundo_allocate(undo->journal, size) : 0;
    if (!next) {
        ecs_free(memory_of(undo), text, change->size);
        return YUNDO_FAILED;
    }
    *next = *change;
    next->size = old_size;
    next->serial = scene_entity->kept_serial;
    if (old_size) memcpy(payload(next), scene_entity->kept, old_size);
    scene_kept_free(undo->tree, scene_entity);
    if (text) memcpy(text, payload(change), change->size);
    scene_entity->kept = text;
    scene_entity->kept_size = change->size;
    scene_entity->kept_serial = change->serial;
    step_replace(undo, step, next, size);
    return YUNDO_DONE;
}

static void saving_apply(SCENE_UNDO* undo, CHANGE* change) {
    const u32 id = change->id, serial = change->serial;
    if (change->kind == KIND_SCOPE) {
        SCENE_SCOPE* parent = change->parent_scope;
        change->parent_scope = change->scope->parent;
        change->id = change->scope->id_in_parent;
        change->scope->parent = parent;
        change->scope->id_in_parent = id;
        return;
    }
    SCENE_ENTITY_COMP* scene_entity = is_there(undo, change->number) ? yworld_get(undo->tree->world, entity_of(undo, change->number), undo->tree->scene_entity) : 0;
    if (!scene_entity) return;
    SCENE_SCOPE* scope = change->scope;
    change->scope = scene_entity->scope;
    change->id = scene_entity->id;
    change->serial = scene_entity->kept_serial;
    scene_entity->scope = scope;
    scene_entity->id = id;
    scene_entity->kept_serial = serial;
}

static E_YUNDO_RESULT text_apply(SCENE_UNDO* undo, YUNDO_STEP* step) {
    CHANGE* change = step->data;
    SCENE_SCOPE* scope = change->scope;
    const u64 size = CHANGE_HEAD + scope->text_size;
    char* text = ecs_allocate(memory_of(undo), change->size, 1);
    CHANGE* next = text ? yundo_allocate(undo->journal, size) : 0;
    if (!next) {
        ecs_free(memory_of(undo), text, change->size);
        return YUNDO_FAILED;
    }
    *next = *change;
    next->size = scope->text_size;
    memcpy(payload(next), scope->text, scope->text_size);
    memcpy(text, payload(change), change->size);
    ecs_free(memory_of(undo), scope->text, scope->text_size);
    scope->text = text;
    scope->text_size = change->size;
    step_replace(undo, step, next, size);
    return YUNDO_NOTHING;
}

static E_YUNDO_RESULT undo_apply(YUNDO* journal, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)journal;
    const b8 is_cancel = direction == YUNDO_CANCEL;
    SCENE_UNDO* undo = user_data;
    if (yworld_is_busy(undo->tree->world)) {
        PRINT_ERROR("Changes to a scene can't be undone while a query runs, or in a component's init or drop.");
        return YUNDO_FAILED;
    }
    switch (((CHANGE*)step->data)->kind) {
        case KIND_PROPERTY: return property_apply(undo, step, is_cancel);
        case KIND_COMPONENT: return component_apply(undo, step, is_cancel);
        case KIND_PLACE: return place_apply(undo, step, is_cancel);
        case KIND_TREE: return tree_apply(undo, step, is_cancel);
        case KIND_KEPT: return kept_apply(undo, step);
        case KIND_TEXT: return text_apply(undo, step);
        case KIND_IDENTITY:
        case KIND_SCOPE: saving_apply(undo, step->data); break;
    }
    return YUNDO_NOTHING;
}

// ---- After undo and redo ----

typedef struct CORRECTING {
    const SCENE_UNDO* undo;
    b8 is_changed;
} CORRECTING;

static void handle_correct(ENTITY_HANDLE* handle, void* context) {
    CORRECTING* correcting = context;
    const u32 number = number_find(correcting->undo, *handle);
    if (!number || !is_there(correcting->undo, number) || entity_handle_equals(*handle, entity_of(correcting->undo, number))) return;
    *handle = entity_of(correcting->undo, number);
    correcting->is_changed = true;
}

// All entities that have the handle from before get the new one.
static void handles_correct(SCENE_UNDO* undo) {
    YWORLD* world = undo->tree->world;
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        const YSTRUCT_DESC* desc = yworld_component_desc(world, component)->properties;
        if (!desc || !scene_has_handles(desc)) continue;
        void* value = scratch_get(undo, 0, desc->size);
        YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {component}});
        while (yquery_next(&query)) {
            const u8* values = yquery_column(&query, component);
            for (u32 i = 0; i < query.count; ++i) {
                CORRECTING correcting = {undo, false};
                memcpy(value, values + (u64)i * desc->size, desc->size);
                scene_handles_visit(desc, value, handle_correct, &correcting);
                for (u32 k = 0; k < desc->property_count && correcting.is_changed; ++k) {
                    yworld_property_set(world, query.entities[i], component, yname_hash(desc->properties[k].name), yproperty_get(&desc->properties[k], value));
                }
            }
        }
    }
    while (undo->returned_count) number_release(undo, undo->returned[--undo->returned_count]);
}

// ---- Entities that other code changes ----

static void watch_forget(SCENE_UNDO* undo, u32 index) {
    WATCH* watch = &undo->watches[index];
    undo->numbered[watch->number].watch = 0;
    if (watch->entity) {
        entity_release(undo, (KEPT_ENTITY*)watch->entity);
        yundo_free(undo->journal, watch->entity, watch->size);
    }
    number_release(undo, watch->number);
    *watch = undo->watches[--undo->watch_count];
    if (index < undo->watch_count) undo->numbered[watch->number].watch = index + 1;
}

static b8 watch_keep(SCENE_UNDO* undo, WATCH* watch) {
    const ENTITY_HANDLE entity = entity_of(undo, watch->number);
    const u64 size = entity_size(undo, entity);
    u8* kept = yundo_allocate(undo->journal, size);
    if (!kept) return false;
    u8* at = kept;
    if (!entity_keep(undo, entity, NO_PLACE, &at)) {
        entity_release(undo, (KEPT_ENTITY*)kept);
        yundo_free(undo->journal, kept, size);
        return false;
    }
    if (watch->entity) {
        entity_release(undo, (KEPT_ENTITY*)watch->entity);
        yundo_free(undo->journal, watch->entity, watch->size);
    }
    watch->entity = kept;
    watch->size = size;
    return true;
}

static u64 property_key(u32 number, COMPONENT_ID component, yname property) {
    return mix(mix((u64)number << 32 | component) + property);
}

// A value with numbers in it. False if it isn't in the journal.
static b8 property_push(SCENE_UNDO* undo, u32 number, COMPONENT_ID component, LAYOUT* layout, const YPROPERTY_DESC* property, const void* value) {
    const yname name = yname_hash(property->name);
    CHANGE* change = yundo_push(undo->journal, undo->type, property_key(number, component, name), 0, CHANGE_HEAD + property->size);
    if (!change) return false;
    *change = (CHANGE){.kind = KIND_PROPERTY, .number = number, .component = component, .size = property->size, .property = name, .layout = layout};
    memcpy(payload(change), value, property->size);
    ++undo->numbered[number].refs;
    ++layout->refs;
    scene_handles_visit_value(property, payload(change), handle_reference, undo);
    return true;
}

static b8 watch_compare(SCENE_UNDO* undo, const WATCH* watch) {
    YWORLD* world = undo->tree->world;
    KEPT_ENTITY* was = (KEPT_ENTITY*)watch->entity;
    const ENTITY_HANDLE entity = entity_of(undo, watch->number);
    if (!yworld_is_alive(world, entity)) {
        PRINT_WARNING("An entity was removed after scene_undo_watch, without scene_undo_despawn. That can't be undone.");
        return true;
    }
    u64 known[(YWORLD_MAX_COMPONENTS + 1) / 64 + 1] = {0};
    KEPT_COMPONENT* line = first_component(was);
    for (u32 i = 0; i < was->component_count; ++i, line = next_component(line)) {
        const COMPONENT_ID component = line->component;
        known[component / 64] |= 1ULL << (component % 64);
        if (!can_undo_component(undo, component)) return false;
        LAYOUT* layout = line->layout ? layout_now(undo, component) : 0;
        if (layout != line->layout) return false;  // The type got other fields while something was dragged.
        if (!yworld_has(world, entity, component)) {
            CHANGE* change = yundo_push(undo->journal, undo->type, 0, 0, CHANGE_HEAD + line->size);
            if (!change) return false;
            *change = (CHANGE){.kind = KIND_COMPONENT, .number = watch->number, .component = component, .size = line->size, .layout = layout, .has_value = true};
            ++undo->numbered[watch->number].refs;
            if (!layout) continue;
            memcpy(payload(change), component_value(line), line->size);
            ++layout->refs;
            scene_handles_visit(layout->desc, payload(change), handle_reference, undo);
        } else if (layout) {
            void* now = scratch_get(undo, 0, line->size);
            struct_copy(layout->desc, yworld_get(world, entity, component), now);
            if (!struct_take(undo, layout->desc, now)) return false;
            b8 ok = true;
            for (u32 k = 0; k < layout->desc->property_count && ok; ++k) {
                const YPROPERTY_DESC* property = &layout->desc->properties[k];
                const void* before = yproperty_get(property, component_value(line));
                if (yproperty_equals(property, before, yproperty_get(property, now))) continue;
                if (yundo_has(undo->journal, undo->type, property_key(watch->number, component, yname_hash(property->name)))) continue;
                ok = property_push(undo, watch->number, component, layout, property, before);
            }
            scene_handles_visit(layout->desc, now, handle_release, undo);
            if (!ok) return false;
        }
    }
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (known[component / 64] >> (component % 64) & 1 || !is_kept(undo, entity, component)) continue;
        LAYOUT* layout = yworld_component_desc(world, component)->size ? layout_now(undo, component) : 0;
        if (yworld_component_desc(world, component)->size && !layout) return false;
        CHANGE* change = yundo_push(undo->journal, undo->type, 0, 0, CHANGE_HEAD);
        if (!change) return false;
        *change = (CHANGE){.kind = KIND_COMPONENT, .number = watch->number, .component = component, .layout = layout};
        ++undo->numbered[watch->number].refs;
        if (layout) ++layout->refs;
    }
    return true;
}

static void changes_lose(SCENE_UNDO* undo) {
    if (yundo_is_lost(undo->journal)) return;
    PRINT_ERROR("Changes to a scene can't be noted, because there is no memory or a component type is another one now. Nothing before them can be undone.");
    yundo_lose(undo->journal);
}

// Pushes what is different by now. Afterwards that counts as noted.
static void watches_push(SCENE_UNDO* undo, b8 is_last) {
    for (u32 i = undo->watch_count; i--;) {
        if (!yundo_is_lost(undo->journal) && !watch_compare(undo, &undo->watches[i])) changes_lose(undo);
        const b8 stays = !is_last && !yundo_is_lost(undo->journal) && is_there(undo, undo->watches[i].number);
        if (stays && watch_keep(undo, &undo->watches[i])) continue;
        if (stays) changes_lose(undo);
        watch_forget(undo, i);
    }
}

static void watch_push(SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    const u32 number = undo->watch_count ? number_find(undo, entity) : 0;
    const u32 index = number ? undo->numbered[number].watch : 0;
    if (!index || yundo_is_lost(undo->journal)) return;
    if (!watch_compare(undo, &undo->watches[index - 1])) changes_lose(undo);
}

// After a change that is noted already.
static void watch_renew(SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    const u32 number = undo->watch_count ? number_find(undo, entity) : 0;
    const u32 index = number ? undo->numbered[number].watch : 0;
    if (index && !watch_keep(undo, &undo->watches[index - 1])) {
        changes_lose(undo);
        watch_forget(undo, index - 1);
    }
}

static void undo_record(YUNDO* journal, b8 is_last, void* user_data) {
    (void)journal;
    watches_push(user_data, is_last);
}

static void undo_done(YUNDO* journal, void* user_data) {
    (void)journal;
    SCENE_UNDO* undo = user_data;
    if (undo->returned_count) handles_correct(undo);
    // A group in the running one was cancelled.
    for (u32 i = undo->watch_count; i--;) {
        if (is_there(undo, undo->watches[i].number) && watch_keep(undo, &undo->watches[i])) continue;
        if (is_there(undo, undo->watches[i].number)) changes_lose(undo);
        watch_forget(undo, i);
    }
}

b8 scene_undo_watch(SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    if (!yundo_is_in_group(undo->journal)) {
        PRINT_ERROR("scene_undo_watch was called without yundo_group_begin.");
        return false;
    }
    if (!yworld_is_alive(undo->tree->world, entity)) return false;
    if (yundo_is_lost(undo->journal)) return true;
    const u32 number = number_take(undo, entity);
    if (number == NO_MEMORY_NUMBER) return false;
    if (!undo->numbered[number].watch && list_reserve(undo, (void**)&undo->watches, undo->watch_count + 1, &undo->watch_capacity, sizeof(WATCH))) {
        WATCH watch = {.number = number};
        if (watch_keep(undo, &watch)) {
            undo->watches[undo->watch_count++] = watch;
            undo->numbered[number].watch = undo->watch_count;
            return true;
        }
    }
    const b8 is_watched = undo->numbered[number].watch != 0;
    number_release(undo, number);
    return is_watched;
}

// ---- Creating and destroying ----

SCENE_UNDO* scene_undo_create(SCENE_TREE* tree, YUNDO* journal) {
    if (tree->undo) {
        PRINT_ERROR("A scene tree can have only one SCENE_UNDO.");
        return 0;
    }
    SCENE_UNDO* undo = yundo_allocate(journal, sizeof(SCENE_UNDO));
    if (!undo) return 0;
    *undo = (SCENE_UNDO){.tree = tree, .journal = journal};
    undo->type = yundo_type_register(journal, &(YUNDO_TYPE_DESC){.name = "scene", .apply = undo_apply, .drop = undo_drop, .record = undo_record, .done = undo_done, .user_data = undo});
    if (!undo->type) {
        yundo_free(journal, undo, sizeof(SCENE_UNDO));
        return 0;
    }
    tree->undo = undo;
    return undo;
}

void scene_undo_destroy(SCENE_UNDO* undo) {
    if (!undo) return;
    while (undo->watch_count) watch_forget(undo, undo->watch_count - 1);
    yundo_type_remove(undo->journal, undo->type);
    while (undo->returned_count) number_release(undo, undo->returned[--undo->returned_count]);
    for (u32 i = 0; i <= YWORLD_MAX_COMPONENTS; ++i) layout_release(undo, undo->layouts[i]);
    yundo_free(undo->journal, undo->numbered, sizeof(NUMBERED) * undo->numbered_capacity);
    yundo_free(undo->journal, undo->handles, sizeof(HANDLE_LINE) * undo->handle_capacity);
    yundo_free(undo->journal, undo->returned, sizeof(u32) * undo->returned_capacity);
    yundo_free(undo->journal, undo->watches, sizeof(WATCH) * undo->watch_capacity);
    for (u32 i = 0; i < 3; ++i) {
        if (undo->scratch[i]) yfree(undo->scratch[i]);
    }
    undo->tree->undo = 0;
    yundo_free(undo->journal, undo, sizeof(SCENE_UNDO));
}

YUNDO* scene_undo_journal(const SCENE_UNDO* undo) {
    return undo->journal;
}

SCENE_TREE* scene_undo_tree(const SCENE_UNDO* undo) {
    return undo->tree;
}

ENTITY_HANDLE scene_undo_entity_now(const SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    if (yworld_is_alive(undo->tree->world, entity)) return entity;
    const u32 number = number_find(undo, entity);
    return is_there(undo, number) ? entity_of(undo, number) : ENTITY_HANDLE_INVALID;
}

// ---- Changes ----

static b8 can_change(const SCENE_UNDO* undo) {
    if (!yworld_is_busy(undo->tree->world)) return true;
    PRINT_ERROR("Changes that can be undone aren't possible while a query runs, or in a component's init or drop.");
    return false;
}

static b8 can_change_component(const SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component) {
    if (!can_change(undo) || !yworld_is_alive(undo->tree->world, entity)) return false;
    if (can_undo_component(undo, component)) return true;
    const COMPONENT_DESC* desc = yworld_component_desc(undo->tree->world, component);
    PRINT_ERROR("Changes to the component '%s' can't be undone: it has no properties, or is a sparse tag.", desc ? desc->name : "");
    return false;
}

// A group of its own if there is none, so that its last step can be taken out again.
static b8 group_open(SCENE_UNDO* undo) {
    return !yundo_is_in_group(undo->journal) && yundo_group_begin(undo->journal, 0);
}

static b8 group_close(SCENE_UNDO* undo, b8 is_own, b8 result) {
    if (is_own) yundo_group_end(undo->journal);
    return result;
}

// The value from before a change. True if the change can be made: it is noted, was already, or is too large for that.
static b8 property_note(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, const YPROPERTY_DESC* property) {
    if (yundo_is_lost(undo->journal)) return true;
    const u32 known = number_find(undo, entity);
    if (known && yundo_has(undo->journal, undo->type, property_key(known, component, yname_hash(property->name)))) return true;
    const u32 number = number_take(undo, entity);
    if (number == NO_MEMORY_NUMBER) return false;
    LAYOUT* layout = layout_now(undo, component);
    void* value = scratch_get(undo, 0, property->size);
    memcpy(value, yproperty_get(property, yworld_get(undo->tree->world, entity, component)), property->size);
    b8 ok = layout && value_take(undo, property, value);
    if (ok) {
        ok = property_push(undo, number, component, layout, own_property(layout, yname_hash(property->name)), value) || yundo_is_lost(undo->journal);
        scene_handles_visit_value(property, value, handle_release, undo);
    }
    number_release(undo, number);
    return ok;
}

b8 scene_undo_property_set(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, yname name, const void* value) {
    if (!can_change_component(undo, entity, component)) return false;
    YWORLD* world = undo->tree->world;
    const YSTRUCT_DESC* desc = yworld_component_desc(world, component)->properties;
    const YPROPERTY_DESC* property = desc ? ystruct_property_find(desc, name) : 0;
    const void* there = yworld_get(world, entity, component);
    if (!property || !there) return false;
    if (yproperty_equals(property, yproperty_get(property, there), value)) return true;
    watch_push(undo, entity);
    const b8 ok = property_note(undo, entity, component, property) && yworld_property_set(world, entity, component, name, value);
    watch_renew(undo, entity);
    return ok;
}

b8 scene_undo_property_reset(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, yname name) {
    const COMPONENT_DESC* desc = yworld_component_desc(undo->tree->world, component);
    const YPROPERTY_DESC* property = desc && desc->properties ? ystruct_property_find(desc->properties, name) : 0;
    return property && scene_undo_property_set(undo, entity, component, name, yproperty_default(property, desc->properties));
}

// The same for a whole component, as it is now.
static b8 component_note(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component) {
    if (yundo_is_lost(undo->journal)) return true;
    const u32 number = number_take(undo, entity);
    if (number == NO_MEMORY_NUMBER) return false;
    u64 size;
    CHANGE* change = component_change_make(undo, number, component, &size);
    b8 ok = change != 0;
    if (ok) {
        ok = yundo_push(undo->journal, undo->type, 0, change, size) != 0;
        if (!ok) change_release(undo, change);
        yundo_free(undo->journal, change, size);
        ok = ok || yundo_is_lost(undo->journal);
    }
    number_release(undo, number);
    return ok;
}

static void note_take_back(SCENE_UNDO* undo) {
    if (!yundo_is_lost(undo->journal)) yundo_pop(undo->journal);
}

static b8 component_change(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value, b8 is_removed) {
    YWORLD* world = undo->tree->world;
    const b8 is_own = group_open(undo);
    watch_push(undo, entity);
    b8 ok = component_note(undo, entity, component);
    if (ok) {
        ok = is_removed ? yworld_remove(world, entity, component) : yworld_add(world, entity, component, value);
        if (!ok) note_take_back(undo);
    }
    watch_renew(undo, entity);
    return group_close(undo, is_own, ok);
}

b8 scene_undo_component_add(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    if (!can_change_component(undo, entity, component)) return false;
    YWORLD* world = undo->tree->world;
    const void* there = yworld_get(world, entity, component);
    if (!yworld_has(world, entity, component)) return component_change(undo, entity, component, value, false);
    if (!there || !value) return true;
    // Another value: only what is different.
    const YSTRUCT_DESC* desc = yworld_component_desc(world, component)->properties;
    const b8 is_own = group_open(undo);
    watch_push(undo, entity);
    b8 ok = true;
    for (u32 i = 0; i < desc->property_count && ok; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        if (!yproperty_equals(property, yproperty_get(property, there), yproperty_get(property, value))) ok = property_note(undo, entity, component, property);
    }
    // What was noted without a change is the same when it is undone.
    ok = ok && yworld_add(world, entity, component, value);
    watch_renew(undo, entity);
    return group_close(undo, is_own, ok);
}

b8 scene_undo_component_remove(SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component) {
    if (!can_change_component(undo, entity, component)) return false;
    return !yworld_has(undo->tree->world, entity, component) || component_change(undo, entity, component, 0, true);
}

static b8 place_note(SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    if (yundo_is_lost(undo->journal)) return true;
    CHANGE change = {.kind = KIND_PLACE, .number = number_take(undo, entity)};
    if (change.number == NO_MEMORY_NUMBER) return false;
    if (place_take(undo, entity, &change.parent, &change.before)) {
        CHANGE* pushed = yundo_push(undo->journal, undo->type, 0, 0, CHANGE_HEAD);
        if (pushed) {
            *pushed = change;
            return true;
        }
        number_release(undo, change.parent);
        number_release(undo, change.before);
    }
    number_release(undo, change.number);
    return yundo_is_lost(undo->journal);
}

b8 scene_undo_parent_set_before(SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE sibling) {
    SCENE_TREE* tree = undo->tree;
    if (!can_change(undo) || !yworld_is_alive(tree->world, entity) || entity_handle_equals(entity, sibling)) return entity_handle_equals(entity, sibling);
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    const ENTITY_HANDLE now = links ? links->parent : ENTITY_HANDLE_INVALID;
    const ENTITY_HANDLE next = links ? links->next_sibling : ENTITY_HANDLE_INVALID;
    if ((entity_handle_equals(now, parent) || (!entity_handle_is_valid(now) && !entity_handle_is_valid(parent))) &&
        (entity_handle_equals(next, sibling) || (!entity_handle_is_valid(next) && !entity_handle_is_valid(sibling)))) return true;
    if (entity_handle_is_valid(parent) && (!yworld_is_alive(tree->world, parent) || is_below(tree, parent, entity))) return scene_tree_parent_set(tree, entity, parent);  // It tells why not.
    const b8 is_own = group_open(undo);
    b8 ok = place_note(undo, entity);
    if (ok) {
        ok = scene_tree_parent_set_before(tree, entity, parent, sibling);
        if (!ok) note_take_back(undo);
    }
    return group_close(undo, is_own, ok);
}

b8 scene_undo_parent_set(SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    return scene_undo_parent_set_before(undo, entity, parent, ENTITY_HANDLE_INVALID);
}

b8 scene_undo_spawned(SCENE_UNDO* undo, ENTITY_HANDLE root) {
    const SCENE_TREE* tree = undo->tree;
    if (!can_change(undo) || !yworld_is_alive(tree->world, root)) return false;
    if (yundo_is_lost(undo->journal)) return true;
    u32 count = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) ++count;
    const b8 is_own = group_open(undo);
    CHANGE* change = yundo_push(undo->journal, undo->type, 0, 0, CHANGE_HEAD + sizeof(u32) * count);
    if (!change) return group_close(undo, is_own, yundo_is_lost(undo->journal));
    *change = (CHANGE){.kind = KIND_TREE};
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const u32 number = number_take(undo, entity);
        if (number == NO_MEMORY_NUMBER) {
            yundo_pop(undo->journal);
            return group_close(undo, is_own, false);
        }
        ((u32*)payload(change))[change->count++] = number;
    }
    change->number = ((u32*)payload(change))[0];
    ++undo->numbered[change->number].refs;
    return group_close(undo, is_own, true);
}

b8 scene_undo_despawn(SCENE_UNDO* undo, ENTITY_HANDLE root) {
    SCENE_TREE* tree = undo->tree;
    if (!can_change(undo) || !yworld_is_alive(tree->world, root)) return false;
    const b8 is_own = group_open(undo);
    watches_push(undo, false);
    CHANGE* change = yundo_is_lost(undo->journal) ? 0 : yundo_push(undo->journal, undo->type, 0, 0, tree_size(undo, root));
    b8 ok = true;
    if (change) {
        ok = tree_keep(undo, root, change);
        if (ok) {
            tree_remove(undo, root);
        } else {
            yundo_pop(undo->journal);
        }
    } else {
        ok = yundo_is_lost(undo->journal) && yworld_despawn(tree->world, root);
    }
    for (u32 i = undo->watch_count; i--;) {
        if (!is_there(undo, undo->watches[i].number)) watch_forget(undo, i);
    }
    return group_close(undo, is_own, ok);
}

// ---- For the other files ----

b8 scene_undo_kept_push(SCENE_UNDO* undo, ENTITY_HANDLE entity) {
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(undo->tree->world, entity, undo->tree->scene_entity);
    if (!scene_entity || yundo_is_lost(undo->journal)) return true;
    const u32 number = number_take(undo, entity);
    if (number == NO_MEMORY_NUMBER) return false;
    const u32 size = scene_entity->kept ? scene_entity->kept_size : 0;
    CHANGE* change = yundo_push(undo->journal, undo->type, 0, 0, CHANGE_HEAD + size);
    if (!change) {
        number_release(undo, number);
        return yundo_is_lost(undo->journal);
    }
    *change = (CHANGE){.kind = KIND_KEPT, .number = number, .size = size, .serial = scene_entity->kept_serial};
    if (size) memcpy(payload(change), scene_entity->kept, size);
    return true;
}

static b8 note_attach(SCENE_UNDO* undo, CHANGE* change, const void* text) {
    const u64 size = CHANGE_HEAD + change->size;
    CHANGE* whole = yundo_allocate(undo->journal, size);
    if (whole) {
        *whole = *change;
        if (change->size) memcpy(payload(whole), text, change->size);
    }
    const b8 ok = whole && yundo_attach(undo->journal, undo->type, whole, size);
    if (whole) yundo_free(undo->journal, whole, size);
    if (!ok) change_release(undo, change);
    return ok;
}

b8 scene_undo_note_entity(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    SCENE_UNDO* undo = tree->undo;
    if (!undo || !yundo_undo_label(undo->journal)) return true;
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    CHANGE change = {.kind = KIND_IDENTITY, .number = number_take(undo, entity), .scope = scene_entity->scope, .id = scene_entity->id, .serial = scene_entity->kept_serial};
    if (change.number == NO_MEMORY_NUMBER) return false;
    if (change.scope) ++change.scope->refs;
    return note_attach(undo, &change, 0);
}

b8 scene_undo_note_scope(SCENE_TREE* tree, SCENE_SCOPE* scope) {
    SCENE_UNDO* undo = tree->undo;
    if (!undo || !yundo_undo_label(undo->journal)) return true;
    CHANGE change = {.kind = KIND_SCOPE, .scope = scope, .parent_scope = scope->parent, .id = scope->id_in_parent};
    ++scope->refs;
    if (scope->parent) ++scope->parent->refs;
    return note_attach(undo, &change, 0);
}

b8 scene_undo_note_text(SCENE_TREE* tree, SCENE_SCOPE* scope, const char* text, u32 text_size) {
    SCENE_UNDO* undo = tree->undo;
    if (!undo || !text || !yundo_undo_label(undo->journal)) return true;
    CHANGE change = {.kind = KIND_TEXT, .scope = scope, .size = text_size};
    ++scope->refs;
    return note_attach(undo, &change, text);
}
