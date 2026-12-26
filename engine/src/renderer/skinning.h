#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"

/**
 * @brief Moves the vertices of skinned meshes to where their joints are, with one compute dispatch per frame
 * (builtin.skinning.compute.wgsl).
 *
 * Every instance of a mesh has its own vertices in the shared vertex buffer, and the shader writes the posed ones over
 * them. The mesh as it was bound is kept in a buffer of its own, once for all instances of it.
 *
 * A frame: skinning_begin(), then skinning_joints_push() and skinning_geometry_push() for whatever has a new pose, then
 * skinning_dispatch() before anything is drawn. What isn't pushed keeps the pose it had.
 */

/** @brief Vertices handled by one workgroup. The shader has this number written in it as well. */
#define SKINNING_CHUNK_VERTICES 64u
/** @brief Most vertices of different skinned meshes. Instances of the same mesh count once. */
#define SKINNING_MAX_SOURCE_VERTICES (512u * 1024u)

//START Layouts shared with the shader
/** @brief A vertex as it was bound (52 bytes). */
typedef struct SKIN_SOURCE_VERTEX {
    Vector3 position;
    Vector3 normal;
    Vector3 tangent;
    u16 joints[SKIN_JOINTS_PER_VERTEX];
    /** @brief 65535 is 1, and the four add up to exactly that. */
    u16 weights[SKIN_JOINTS_PER_VERTEX];
} SKIN_SOURCE_VERTEX;

typedef struct SKIN_CHUNK {
    u32 source_first;
    u32 vertex_first;
    u32 vertex_count;
    u32 joint_first;
} SKIN_CHUNK;

/** @brief The part of a joint's matrix that isn't constant, as rows for dot(row, (position, 1)). */
typedef struct SKIN_JOINT_ROWS {
    Vector4 rows[3];
} SKIN_JOINT_ROWS;
//END Layouts shared with the shader

/** @brief A box around the vertices one joint moves, in the mesh's space as it was bound. */
typedef struct SKIN_JOINT_BOX {
    u32 joint;
    Vector3 center;
    Vector3 half_extents;
} SKIN_JOINT_BOX;

//START Parts that need no renderer
YAPI void skinning_source_vertex_pack(const Vertex3D* vertex, const SKIN_VERTEX* skin, SKIN_SOURCE_VERTEX* out_vertex);
YAPI void skinning_joint_rows(const Matrice4* matrix, SKIN_JOINT_ROWS* out_rows);
/**
 * @brief Finds a box per joint that moves any of the vertices.
 *
 * @param out_boxes As many as there are joints, or 0 to only count them.
 * @return How many boxes.
 */
YAPI u32 skinning_joint_boxes(u32 vertex_count, const Vertex3D* vertices, const SKIN_VERTEX* skin, SKIN_JOINT_BOX* out_boxes);
/** @brief A box around the posed mesh. Never too small, because a vertex is always between where its joints put it. */
YAPI Extents3D skinning_posed_extents(u32 box_count, const SKIN_JOINT_BOX* boxes, const Matrice4* skin_matrices);
//END Parts that need no renderer

/**
 * @brief Keeps the mesh as it was bound, so it can be posed. The geometry has to have its place on the GPU already.
 * If it fails, the geometry is drawn as it was bound.
 */
b8 skinning_geometry_add(GEOMETRY* geometry, u32 vertex_count, const Vertex3D* vertices, const SKIN_VERTEX* skin);
/** @brief Has to come before the geometry itself is freed. No picture may use it any more. */
void skinning_geometry_remove(GEOMETRY* geometry);

/** @brief Starts collecting poses. Drops those that were pushed before but never dispatched. */
void skinning_begin(void);
/** @return Where they are, for skinning_geometry_push(). */
u32 skinning_joints_push(const Matrice4* skin_matrices, u32 count);
/** @brief Poses a geometry in the next dispatch, and updates its extents. */
void skinning_geometry_push(GEOMETRY* geometry, u32 joint_first, const Matrice4* skin_matrices);
/** @brief A number for what has been pushed since skinning_begin(). It is on the GPU once skinning_is_done() says so. */
u64 skinning_batch_get(void);
b8 skinning_is_done(u64 batch);

struct RENDER_EXTRACT_SKINNING;
/** @brief Copies the currently staged skinning joints/chunks into a double-buffered extract snapshot. */
b8 skinning_extract_snapshot(struct RENDER_EXTRACT_SKINNING* dst);

/**
 * @brief Poses everything that was pushed. Call it outside any renderpass. Does nothing if there is nothing new.
 *
 * @param slot Which part of the buffers to use: one no frame in flight still reads.
 */
b8 skinning_dispatch(u32 slot, u32 slot_count);

/** @brief Frees what is on the GPU, before the device goes away. All geometries have to be gone already. */
void skinning_shutdown(void);
