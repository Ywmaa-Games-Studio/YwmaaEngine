#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "renderer/renderer_types.inl"

// Most objects the GPU buffers hold.
#define RENDER_OBJECT_MAX_COUNT 4096u

//START Persistent world objects
/** @brief One geometry of one instance, kept from frame to frame. */
typedef struct RENDER_OBJECT {
    GEOMETRY_RENDER_DATA draw;
    // World-space bounding box, with room for what the vertex() of its material can do.
    Vector3 center;
    Vector3 half_extents;
    // MATERIAL.move_max, as it is in the box.
    f32 move_max;
    b8 transparent;
    // When this object last changed. Newer changes always have higher numbers, across all lists.
    u64 revision;
} RENDER_OBJECT;

/**
 * @brief The world's objects. The list only changes when the scene does, so whoever keeps a copy (such as a GPU
 * buffer) remembers the revision it copied and later updates only objects with a higher one.
 */
typedef struct RENDER_OBJECT_LIST {
    RENDER_OBJECT* objects;
    u32 count;
    u32 capacity;
    // Indices of the transparent objects, which are sorted and drawn one by one.
    u32* transparent_indices;
    u32 transparent_count;
    u32 max_unique_id;
    // The highest revision of any change, including removed objects.
    u64 revision;
    // Stable identity preserved across double-buffered extract snapshots.
    u64 source_id;

    // Only used between begin and end.
    u32 previous_count;
    u64 pending_revision;
    b8 mark_all;
    b8 changed;
} RENDER_OBJECT_LIST;

/**
 * @brief Starts refilling the list. Objects that come out the same as before keep their revision.
 * @param mark_all Marks every object as changed, for when something they point to (material, texture) has changed.
 */
YAPI void render_object_list_begin(RENDER_OBJECT_LIST* list, b8 mark_all);
YAPI void render_object_list_push(RENDER_OBJECT_LIST* list, const GEOMETRY_RENDER_DATA* draw, b8 transparent);
YAPI void render_object_list_end(RENDER_OBJECT_LIST* list);
/** @brief Moves one object. Does nothing if the matrix is the same. */
YAPI void render_object_list_model_set(RENDER_OBJECT_LIST* list, u32 index, const Matrice4* model);
/** @brief For an object whose vertices or geometry extents changed: marks it as changed, and updates its box. */
YAPI void render_object_list_shape_changed(RENDER_OBJECT_LIST* list, u32 index);
/** @brief For when some material's move_max changed: updates the boxes of the objects that have it. */
YAPI void render_object_list_moves_refresh(RENDER_OBJECT_LIST* list);
YAPI void render_object_list_destroy(RENDER_OBJECT_LIST* list);

/** @brief World-space bounding box of a geometry. Geometry without bounds gets a huge box, so it is never culled. */
YAPI void render_object_bounds(const GEOMETRY* geometry, const Matrice4* model, Vector3* out_center, Vector3* out_half_extents);

/**
 * @brief True if a ray passes through the object's bounding box.
 * @param spread How much wider the ray gets per unit of distance, so a pixel's whole area is covered.
 */
YAPI b8 render_object_hit_by_ray(const RENDER_OBJECT* object, Vector3 origin, Vector3 direction, f32 spread);
//END Persistent world objects
