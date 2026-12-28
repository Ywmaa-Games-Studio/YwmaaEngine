#include "editor_points.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/yreflect.h>
#include <core/ymemory.h>
#include <math/ymath.h>

#include <string.h>

#define POINT_FLAGS (YPROP_POINT | YPROP_WAY)

typedef struct SEARCH {
    EDITOR_POINT* points;
    u32 count;
    EDITOR_POINT_ID id;
    Matrice4 world, parent;
    Vector3 position;
} SEARCH;

static void point_add(SEARCH* search, const YPROPERTY_DESC* property, u32 flags, const char* name, const u8* top, const u8* at, b8 is_next) {
    if (property->type != YPROPERTY_TYPE_VEC3 || search->count == EDITOR_POINTS_MAX) return;
    EDITOR_POINT* point = &search->points[search->count++];
    *point = (EDITOR_POINT){.id = search->id, .name = name, .is_next = is_next, .space = flags & YPROP_WAY ? search->parent : search->world};
    point->id.offset = (u32)(at - top);
    memcpy(&point->value, at, sizeof(Vector3));
    point->world = Vector3_transform(point->value, point->space);
    // A way begins where the entity is, along the axes that its position has.
    if (flags & YPROP_WAY) {
        const Vector3 origin = Vector3_transform(Vector3_zero(), point->space);
        point->world = Vector3_add(search->position, Vector3_sub(point->world, origin));
    }
}

static void property_look(SEARCH* search, const YPROPERTY_DESC* property, const u8* value) {
    if (property->flags & YPROP_READONLY || !(property->flags & YPROP_INSPECT)) return;
    const char* name = property->label ? property->label : property->name;
    if (property->type == YPROPERTY_TYPE_STRUCT) {
        for (u32 i = 0; i < property->structure->property_count; ++i) {
            const YPROPERTY_DESC* inner = &property->structure->properties[i];
            if (inner->flags & POINT_FLAGS && inner->type == YPROPERTY_TYPE_VEC3) point_add(search, inner, inner->flags, inner->label ? inner->label : inner->name, value, value + inner->offset, false);
        }
        return;
    }
    if (!(property->flags & POINT_FLAGS)) return;
    if (property->type == YPROPERTY_TYPE_VEC3) {
        point_add(search, property, property->flags, name, value, value, false);
    } else if ((property->type == YPROPERTY_TYPE_ARRAY || property->type == YPROPERTY_TYPE_LIST) && property->element->type == YPROPERTY_TYPE_VEC3) {
        const u32 count = yproperty_item_count(property, value);
        const u32 first = property->element->offset - property->offset;
        for (u32 i = 0; i < count; ++i) point_add(search, property->element, property->flags, name, value, value + first + i * property->element->size, i > 0);
    }
}

u32 editor_points_find(const EDITOR* editor, EDITOR_POINT out_points[EDITOR_POINTS_MAX]) {
    const SCENE_TREE* tree = editor->edit.tree;
    if (!tree || editor->edit.selection.count != 1) return 0;
    const YWORLD* world = tree->world;
    const ENTITY_HANDLE entity = editor->edit.selection.entities[0];
    const WORLD_TRANSFORM_COMP* place = yworld_get(world, entity, tree->world_transform);
    if (!place) return 0;
    SEARCH search = {.points = out_points, .id.entity = entity, .world = place->matrix, .parent = Matrice4_identity()};
    search.position = Vector3_transform(Vector3_zero(), place->matrix);
    const HIERARCHY_COMP* links = yworld_get(world, entity, tree->hierarchy);
    const WORLD_TRANSFORM_COMP* parent = links && entity_handle_is_valid(links->parent) ? yworld_get(world, links->parent, tree->world_transform) : 0;
    if (parent) search.parent = parent->matrix;
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, component);
        const u8* value = desc->properties && !yworld_component_is_detached(world, component) ? yworld_get(world, entity, component) : 0;
        if (!value) continue;
        search.id.component = component;
        for (u32 i = 0; i < desc->properties->property_count; ++i) {
            search.id.property = i;
            property_look(&search, &desc->properties->properties[i], value + desc->properties->properties[i].offset);
        }
    }
    return search.count;
}

b8 editor_point_get(const EDITOR* editor, const EDITOR_POINT_ID* id, EDITOR_POINT* out_point) {
    if (!id->component) return false;
    EDITOR_POINT points[EDITOR_POINTS_MAX];
    const u32 count = editor_points_find(editor, points);
    for (u32 i = 0; i < count; ++i) {
        if (!editor_point_id_equals(&points[i].id, id)) continue;
        *out_point = points[i];
        return true;
    }
    return false;
}

b8 editor_point_set(EDITOR* editor, const EDITOR_POINT_ID* id, Vector3 value) {
    const YWORLD* world = editor->edit.tree->world;
    const COMPONENT_DESC* desc = yworld_component_desc(world, id->component);
    const void* component = yworld_get(world, id->entity, id->component);
    if (!desc || !component || !editor->edit.undo) return false;
    // Lists are written as a whole.
    const YPROPERTY_DESC* property = &desc->properties->properties[id->property];
    u8* copy = yallocate_aligned(property->size, 16, MEMORY_TAG_GAME);
    if (!copy) return false;
    memcpy(copy, yproperty_get(property, component), property->size);
    memcpy(copy + id->offset, &value, sizeof(value));
    const b8 ok = scene_undo_property_set(editor->edit.undo, id->entity, id->component, yname_hash(property->name), copy);
    yfree(copy);
    return ok;
}
#endif  // YUI_YWMAA
