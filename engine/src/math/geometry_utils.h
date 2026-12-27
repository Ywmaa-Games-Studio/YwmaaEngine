#pragma once

#include "math_types.h"
#include "resources/resource_types.h"

/**
 * @brief Calculates normals for the given vertex and index data. Modifies vertices in place.
 * 
 * @param vertex_count The number of vertices.
 * @param vertices An array of vertices.
 * @param index_count The number of indices.
 * @param indices An array of vertices.
 */
void geometry_generate_normals(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices);

/**
 * @brief Calculates tangents for the given vertex and index data. Modifies vertices in place.
 * 
 * @param vertex_count The number of vertices.
 * @param vertices An array of vertices.
 * @param index_count The number of indices.
 * @param indices An array of vertices.
 */
void geometry_generate_tangents(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices);

/**
 * @brief De-duplicates vertices, leaving only unique ones. Leaves the original vertices array intact.
 * Allocates a new array in out_vertices. Modifies indices in-place. Original
 * vertex array should be freed by caller.
 *
 * @param vertex_count The number of vertices in the array.
 * @param vertices The original array of vertices to be de-duplicated. Not modified.
 * @param index_count The number of indices in the array.
 * @param indices The array of indices. Modified in-place as vertices are removed.
 * @param out_vertex_count A pointer to hold the final vertex count.
 * @param out_vertices A pointer to hold the array of de-duplicated vertices.
 * @param skin Optional, one per vertex: vertices with different joints or weights are kept apart.
 * @param out_skin Required with skin: a new array, one per de-duplicated vertex.
 */
void geometry_deduplicate_vertices(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices, u32* out_vertex_count, Vertex3D** out_vertices,
                                   const SKIN_VERTEX* skin, SKIN_VERTEX** out_skin);


/**
 * @brief Finds out which way an outline goes from each vertex, so that it has no gaps at hard edges, and keeps it in the
 * lengths of the normals and tangents, which mean nothing otherwise: whatever draws makes them 1 long.
 *
 * All vertices at the same position go the same way: the middle of their faces, or away from where the surface ends. In a corner
 * they go up to twice as far. A normal and a tangent that are both 1 long mean "along the normal". Otherwise the way is an
 * octahedral pair u, v from -1 to 1 along the vertex's own tangent, bitangent and normal, and it is 1 + steps / 15 long:
 * the normal's length is (1 + u / 2) * 4^(steps % 4), the tangent's is (1 + v / 2) * 4^(steps / 4).
 *
 * outline_way() in shader.wgsl reads it. Doing it again changes nothing.
 */
YAPI void geometry_outline_ways_write(u32 vertex_count, Vertex3D* vertices, u32 index_count, const u32* indices);
