#include "scene_copy.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "scene_file.h"
#include "scene_source.h"
#include "scene_undo.h"

#include <string.h>

// A reference to an entity that isn't copied. The text can't have it.
typedef struct OUTSIDE {
    u32 entity;       // Which one of all, in the order of the tree.
    yname component;
    u32 size;         // Of the component, to notice another version of it.
    u32 offset;
    ENTITY_HANDLE target;
} OUTSIDE;

struct SCENE_COPY {
    char* text;
    u64 length;
    u32 count;
    u32 entity_count;  // With those below them.
    const SCENE_TREE* tree;  // Only to compare. 0: forgotten.
    OUTSIDE* outside;  // darray
};

static b8 is_listed(const ENTITY_HANDLE* entities, u32 count, ENTITY_HANDLE entity) {
    for (u32 i = 0; i < count; ++i) if (entity_handle_equals(entities[i], entity)) return true;
    return false;
}

static ENTITY_HANDLE parent_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    return links ? links->parent : ENTITY_HANDLE_INVALID;
}

static b8 is_inside(const SCENE_TREE* tree, const ENTITY_HANDLE* entities, u32 count, ENTITY_HANDLE entity) {
    for (; entity_handle_is_valid(entity); entity = parent_of(tree, entity)) if (is_listed(entities, count, entity)) return true;
    return false;
}

typedef struct OUTSIDE_SEARCH {
    SCENE_COPY* copy;
    const ENTITY_HANDLE* tops;
    const u8* component_start;
    OUTSIDE found;
} OUTSIDE_SEARCH;

static void outside_note(ENTITY_HANDLE* handle, void* context) {
    OUTSIDE_SEARCH* search = context;
    const SCENE_TREE* tree = search->copy->tree;
    if (!yworld_is_alive(tree->world, *handle) || is_inside(tree, search->tops, search->copy->count, *handle)) return;
    search->found.offset = (u32)((const u8*)handle - search->component_start);
    search->found.target = *handle;
    darray_push(search->copy->outside, search->found);
}

SCENE_COPY* scene_copy_create(SCENE_TREE* tree, ENTITY_HANDLE root, const ENTITY_HANDLE* entities, u32 count) {
    if (!yworld_is_alive(tree->world, root)) return 0;
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("Entities can't be copied while a query runs, or in a component's init or drop.");
        return 0;
    }
    ENTITY_HANDLE* tops = darray_create(ENTITY_HANDLE);
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        if (is_listed(entities, count, entity) && !is_inside(tree, entities, count, parent_of(tree, entity))) darray_push(tops, entity);
    }
    SCENE_COPY* copy = yallocate_aligned(sizeof(SCENE_COPY), 8, MEMORY_TAG_SCENE);
    *copy = (SCENE_COPY){.count = (u32)darray_length(tops), .tree = tree, .outside = darray_create(OUTSIDE)};
    if (copy->count) copy->text = scene_entities_write(tree, root, tops, copy->count, &copy->length);
    if (!copy->text) {
        darray_destroy(tops);
        scene_copy_destroy(copy);
        return 0;
    }
    OUTSIDE_SEARCH search = {.copy = copy, .tops = tops};
    for (u32 i = 0; i < copy->count; ++i) {
        for (ENTITY_HANDLE entity = tops[i]; entity_handle_is_valid(entity); entity = scene_tree_next(tree, tops[i], entity)) {
            for (COMPONENT_ID component = 1; component <= yworld_component_count(tree->world); ++component) {
                const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
                if (!desc->properties || !yworld_has(tree->world, entity, component)) continue;
                u8* value = yworld_get(tree->world, entity, component);
                search.component_start = value;
                search.found = (OUTSIDE){.entity = copy->entity_count, .component = yname_hash(desc->name), .size = desc->size};
                scene_handles_visit(desc->properties, value, outside_note, &search);
            }
            ++copy->entity_count;
        }
    }
    darray_destroy(tops);
    return copy;
}

void scene_copy_destroy(SCENE_COPY* copy) {
    if (!copy) return;
    if (copy->text) yfree(copy->text);
    darray_destroy(copy->outside);
    yfree(copy);
}

u32 scene_copy_count(const SCENE_COPY* copy) {
    return copy ? copy->count : 0;
}

void scene_copy_tree_forget(SCENE_COPY* copy) {
    if (copy) copy->tree = 0;
}

static COMPONENT_ID component_find(const YWORLD* world, yname name) {
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (yname_hash(yworld_component_desc(world, component)->name) == name) return component;
    }
    return COMPONENT_ID_INVALID;
}

static void outside_set(const SCENE_COPY* copy, SCENE_TREE* tree, const ENTITY_HANDLE* pasted) {
    const u32 count = (u32)darray_length(copy->outside);
    if (copy->tree != tree || !count) return;
    u32 at = 0, next = 0;
    for (u32 i = 0; i < copy->count; ++i) {
        for (ENTITY_HANDLE entity = pasted[i]; entity_handle_is_valid(entity); entity = scene_tree_next(tree, pasted[i], entity), ++at) {
            for (; next < count && copy->outside[next].entity == at; ++next) {
                const OUTSIDE* outside = &copy->outside[next];
                const COMPONENT_ID component = component_find(tree->world, outside->component);
                u8* value = component != COMPONENT_ID_INVALID && yworld_has(tree->world, entity, component) ? yworld_get(tree->world, entity, component) : 0;
                if (!value || yworld_component_desc(tree->world, component)->size != outside->size) continue;
                // It can have been removed and brought back since.
                const ENTITY_HANDLE target = tree->undo ? scene_undo_entity_now(tree->undo, outside->target) : outside->target;
                if (yworld_is_alive(tree->world, target)) memcpy(value + outside->offset, &target, sizeof(target));
            }
        }
    }
}

b8 scene_copy_paste(const SCENE_COPY* copy, SCENE_TREE* tree, ENTITY_HANDLE parent, ENTITY_HANDLE before, ENTITY_HANDLE* out_entities) {
    const ENTITY_HANDLE above = scene_file_read(tree, copy->text, copy->length, "what was copied", ENTITY_HANDLE_INVALID);
    if (!entity_handle_is_valid(above)) return false;
    u32 count = 0, entity_count = 0;
    for (ENTITY_HANDLE entity = scene_tree_next(tree, above, above); entity_handle_is_valid(entity); entity = scene_tree_next(tree, above, entity)) {
        ++entity_count;
        if (!entity_handle_equals(parent_of(tree, entity), above)) continue;
        if (count < copy->count) out_entities[count] = entity;
        ++count;
    }
    b8 ok = count == copy->count;
    for (u32 i = 0; i < count && ok; ++i) {
        ok = entity_handle_is_valid(before) ? scene_tree_parent_set_before(tree, out_entities[i], parent, before) : scene_tree_parent_set(tree, out_entities[i], parent);
    }
    // A scene in it can have changed since.
    if (ok && entity_count == copy->entity_count) outside_set(copy, tree, out_entities);
    for (u32 i = 0; i < count && i < copy->count && !ok; ++i) yworld_despawn(tree->world, out_entities[i]);
    yworld_despawn(tree->world, above);
    return ok;
}
