#include "render_objects.h"

#include "core/ymemory.h"
#include "math/ymath.h"

#define RENDER_OBJECT_UNBOUNDED_EXTENT 1e6f

//START Persistent world objects
// Shared by all lists: an object from another list can never look older than what a copy already holds.
static u64 last_revision = 0;
static u64 next_source_id = 0;

static b8 model_equal(const Matrice4* a, const Matrice4* b) {
    for (u32 i = 0; i < 16; ++i) {
        if (a->data[i] != b->data[i]) {
            return false;
        }
    }
    return true;
}

static void* array_grow(void* old, u64 old_size, u64 new_size) {
    void* grown = yallocate_aligned(new_size, 16, MEMORY_TAG_SCENE);
    if (old) {
        ycopy_memory(grown, old, old_size);
        yfree(old);
    }
    return grown;
}

static void box_update(RENDER_OBJECT* object) {
    const MATERIAL* material = object->draw.material;
    render_object_bounds(object->draw.geometry, &object->draw.model, &object->center, &object->half_extents);
    object->move_max = material ? material->move_max : 0.0f;
    if (object->move_max <= 0.0f) return;
    for (u32 i = 0; i < 3; ++i) object->half_extents.elements[i] += object->move_max;
}

static b8 has_move_changed(const RENDER_OBJECT* object) {
    return object->move_max != (object->draw.material ? object->draw.material->move_max : 0.0f);
}

void render_object_list_begin(RENDER_OBJECT_LIST* list, b8 mark_all) {
    if (list->source_id == 0) {
        list->source_id = ++next_source_id;
    }
    list->previous_count = list->count;
    list->count = 0;
    list->transparent_count = 0;
    list->max_unique_id = 0;
    list->pending_revision = ++last_revision;
    list->mark_all = mark_all;
    list->changed = false;
}

void render_object_list_push(RENDER_OBJECT_LIST* list, const GEOMETRY_RENDER_DATA* draw, b8 transparent) {
    if (list->count == list->capacity) {
        u32 capacity = list->capacity ? list->capacity * 2 : 256;
        list->objects = array_grow(list->objects, sizeof(RENDER_OBJECT) * list->capacity, sizeof(RENDER_OBJECT) * capacity);
        list->transparent_indices = array_grow(list->transparent_indices, sizeof(u32) * list->capacity, sizeof(u32) * capacity);
        list->capacity = capacity;
    }
    u32 index = list->count++;
    RENDER_OBJECT* object = &list->objects[index];
    if (list->mark_all || index >= list->previous_count ||
        object->draw.geometry != draw->geometry ||
        object->draw.material != draw->material ||
        object->draw.unique_id != draw->unique_id ||
        object->transparent != transparent ||
        has_move_changed(object) ||
        !model_equal(&object->draw.model, &draw->model)) {
        object->draw = *draw;
        object->transparent = transparent;
        object->revision = list->pending_revision;
        box_update(object);
        list->changed = true;
    }
    if (transparent) {
        list->transparent_indices[list->transparent_count++] = index;
    }
    if (draw->unique_id > list->max_unique_id) {
        list->max_unique_id = draw->unique_id;
    }
}

void render_object_list_end(RENDER_OBJECT_LIST* list) {
    if (list->changed || list->count != list->previous_count) {
        list->revision = list->pending_revision;
    }
}

void render_object_list_model_set(RENDER_OBJECT_LIST* list, u32 index, const Matrice4* model) {
    if (index >= list->count) {
        return;
    }
    RENDER_OBJECT* object = &list->objects[index];
    if (model_equal(&object->draw.model, model)) {
        return;
    }
    object->draw.model = *model;
    box_update(object);
    object->revision = ++last_revision;
    list->revision = object->revision;
}

void render_object_list_shape_changed(RENDER_OBJECT_LIST* list, u32 index) {
    if (index >= list->count) {
        return;
    }
    RENDER_OBJECT* object = &list->objects[index];
    box_update(object);
    object->revision = ++last_revision;
    list->revision = object->revision;
}

void render_object_list_moves_refresh(RENDER_OBJECT_LIST* list) {
    for (u32 i = 0; i < list->count; ++i) {
        if (has_move_changed(&list->objects[i])) render_object_list_shape_changed(list, i);
    }
}

void render_object_list_destroy(RENDER_OBJECT_LIST* list) {
    if (list->objects) {
        yfree(list->objects);
    }
    if (list->transparent_indices) {
        yfree(list->transparent_indices);
    }
    yzero_memory(list, sizeof(RENDER_OBJECT_LIST));
}

void render_object_bounds(const GEOMETRY* geometry, const Matrice4* model, Vector3* out_center, Vector3* out_half_extents) {
    Vector3 min = geometry->extents.min;
    Vector3 max = geometry->extents.max;
    Vector3 center = {{{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f}}};
    Vector3 half = {{{(max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f, (max.z - min.z) * 0.5f}}};

    // Row vectors (p' = p * M). The absolute values give the box around the rotated box.
    const f32* m = model->data;
    out_center->x = center.x * m[0] + center.y * m[4] + center.z * m[8] + m[12];
    out_center->y = center.x * m[1] + center.y * m[5] + center.z * m[9] + m[13];
    out_center->z = center.x * m[2] + center.y * m[6] + center.z * m[10] + m[14];

    b8 has_bounds = half.x >= 0.0f && half.y >= 0.0f && half.z >= 0.0f && (half.x + half.y + half.z) > 1e-6f;
    if (!has_bounds) {
        *out_half_extents = (Vector3){{{RENDER_OBJECT_UNBOUNDED_EXTENT, RENDER_OBJECT_UNBOUNDED_EXTENT, RENDER_OBJECT_UNBOUNDED_EXTENT}}};
        return;
    }
    out_half_extents->x = half.x * yabs(m[0]) + half.y * yabs(m[4]) + half.z * yabs(m[8]);
    out_half_extents->y = half.x * yabs(m[1]) + half.y * yabs(m[5]) + half.z * yabs(m[9]);
    out_half_extents->z = half.x * yabs(m[2]) + half.y * yabs(m[6]) + half.z * yabs(m[10]);
}

b8 render_object_hit_by_ray(const RENDER_OBJECT* object, Vector3 origin, Vector3 direction, f32 spread) {
    Vector3 to_center = Vector3_sub(object->center, origin);
    f32 reach = Vector3_length(to_center) + Vector3_length(object->half_extents);
    f32 grow = reach * spread;

    f32 t_min = 0.0f;
    f32 t_max = reach / Vector3_length(direction) + 1.0f;
    for (u32 axis = 0; axis < 3; ++axis) {
        f32 c = to_center.elements[axis];
        f32 h = object->half_extents.elements[axis] + grow;
        f32 d = direction.elements[axis];
        if (yabs(d) < 1e-8f) {
            if (yabs(c) > h) {
                return false;
            }
            continue;
        }
        f32 t0 = (c - h) / d;
        f32 t1 = (c + h) / d;
        if (t0 > t1) {
            f32 swap = t0;
            t0 = t1;
            t1 = swap;
        }
        if (t0 > t_min) t_min = t0;
        if (t1 < t_max) t_max = t1;
        if (t_min > t_max) {
            return false;
        }
    }
    return true;
}
//END Persistent world objects
