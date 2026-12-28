#pragma once
// Points of components that can be dragged in the world: properties with YPROP_POINT or YPROP_WAY (core/yreflect.h), also those in
// arrays and lists. They are shown for an entity that is selected alone. The gizmo moves the one that was clicked.

#include <defines.h>
#include <math/math_types.h>
#include <scene/scene_tree.h>

struct EDITOR;

#define EDITOR_POINTS_MAX 64

/** @brief Which one. Without a component, none. */
typedef struct EDITOR_POINT_ID {
    ENTITY_HANDLE entity;
    COMPONENT_ID component;
    u32 property;  // of the component's table
    u32 offset;    // of the point in the property
} EDITOR_POINT_ID;

static inline b8 editor_point_id_equals(const EDITOR_POINT_ID* a, const EDITOR_POINT_ID* b) {
    return entity_handle_equals(a->entity, b->entity) && a->component == b->component && a->property == b->property && a->offset == b->offset;
}

typedef struct EDITOR_POINT {
    EDITOR_POINT_ID id;
    const char* name;  // the property's
    b8 is_next;        // it comes after the one before it in a list
    Vector3 value;
    Vector3 world;
    Matrice4 space;    // what the value is in: a point's is the entity's, a way's its parent's. Without the place for a way
} EDITOR_POINT;

/** @brief All of the entity that is selected. None if there are several. */
u32 editor_points_find(const struct EDITOR* editor, EDITOR_POINT out_points[EDITOR_POINTS_MAX]);
/** @brief False if it isn't there anymore, or if its entity isn't the one that is selected. */
b8 editor_point_get(const struct EDITOR* editor, const EDITOR_POINT_ID* id, EDITOR_POINT* out_point);
/** @brief With undo. */
b8 editor_point_set(struct EDITOR* editor, const EDITOR_POINT_ID* id, Vector3 value);
