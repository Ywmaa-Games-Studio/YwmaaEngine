#include "geometry_utils.h"

#include "ymath.h"
#include "core/logger.h"

void geometry_generate_normals(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices) {
    for (u32 i = 0; i < index_count; i += 3) {
        u32 i0 = indices[i + 0];
        u32 i1 = indices[i + 1];
        u32 i2 = indices[i + 2];

        Vector3 edge1 = Vector3_sub(vertices[i1].position, vertices[i0].position);
        Vector3 edge2 = Vector3_sub(vertices[i2].position, vertices[i0].position);

        Vector3 normal = Vector3_normalized(Vector3_cross(edge1, edge2));

        // NOTE: This just generates a face normal. Smoothing out should be done in a separate pass if desired.
        vertices[i0].normal = normal;
        vertices[i1].normal = normal;
        vertices[i2].normal = normal;
    }
}

void geometry_generate_tangents(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices) {
    for (u32 i = 0; i < index_count; i += 3) {
        u32 i0 = indices[i + 0];
        u32 i1 = indices[i + 1];
        u32 i2 = indices[i + 2];

        Vector3 edge1 = Vector3_sub(vertices[i1].position, vertices[i0].position);
        Vector3 edge2 = Vector3_sub(vertices[i2].position, vertices[i0].position);

        f32 deltaU1 = vertices[i1].texcoord.x - vertices[i0].texcoord.x;
        f32 deltaV1 = vertices[i1].texcoord.y - vertices[i0].texcoord.y;

        f32 deltaU2 = vertices[i2].texcoord.x - vertices[i0].texcoord.x;
        f32 deltaV2 = vertices[i2].texcoord.y - vertices[i0].texcoord.y;

        f32 dividend = (deltaU1 * deltaV2 - deltaU2 * deltaV1);
        // Without an area in the texture (a face of one color) there is no direction to follow: any along the face will do.
        Vector3 tangent = edge1;
        if (dividend != 0.0f) {
            f32 fc = 1.0f / dividend;
            tangent = (Vector3){
                (fc * (deltaV2 * edge1.x - deltaV1 * edge2.x)),
                (fc * (deltaV2 * edge1.y - deltaV1 * edge2.y)),
                (fc * (deltaV2 * edge1.z - deltaV1 * edge2.z))};
        }

        tangent = Vector3_normalized(tangent);

        f32 sx = deltaU1, sy = deltaU2;
        f32 tx = deltaV1, ty = deltaV2;
        f32 handedness = ((tx * sy - ty * sx) < 0.0f) ? -1.0f : 1.0f;

        Vector3 t4 = Vector3_multiply_scalar(tangent, handedness);
        vertices[i0].tangent = t4;
        vertices[i1].tangent = t4;
        vertices[i2].tangent = t4;
    }
}

b8 vertex3d_equal(Vertex3D vert_0, Vertex3D vert_1) {
    return Vector3_compare(vert_0.position, vert_1.position, Y_FLOAT_EPSILON) &&
           Vector3_compare(vert_0.normal, vert_1.normal, Y_FLOAT_EPSILON) &&
           Vector2_compare(vert_0.texcoord, vert_1.texcoord, Y_FLOAT_EPSILON) &&
           Vector4_compare(vert_0.color, vert_1.color, Y_FLOAT_EPSILON) &&
           Vector3_compare(vert_0.tangent, vert_1.tangent, Y_FLOAT_EPSILON);
}

static b8 skin_vertex_equal(const SKIN_VERTEX* a, const SKIN_VERTEX* b) {
    for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
        if (a->joints[i] != b->joints[i] || a->weights[i] != b->weights[i]) {
            return false;
        }
    }
    return true;
}

#define CELLS_PER_SIDE 4096
#define NO_VERTEX 0xFFFFFFFFu

// Vertices by place: the size is cut into cells, and equal vertices are in the same cell, or in neighbors at a border.
typedef struct VERTEX_CELLS {
    Vector3 min;
    f64 cell_size;
    u32* heads;  // By hash, the last vertex of a list.
    u32* next;   // By vertex.
    u32 mask;
} VERTEX_CELLS;

static b8 is_finite(f32 value) {
    return value - value == 0.0f;
}

static u32 cell_of(const VERTEX_CELLS* cells, f64 value, u32 axis) {
    const f64 cell = (value - (f64)cells->min.elements[axis]) / cells->cell_size;
    return cell > 0.0 ? (u32)cell : 0;  // Also for what isn't a number.
}

static u32 cell_hash(const VERTEX_CELLS* cells, u32 x, u32 y, u32 z) {
    u32 hash = (x * 73856093u) ^ (y * 19349663u) ^ (z * 83492791u);
    hash ^= hash >> 15;
    return hash & cells->mask;
}

void geometry_deduplicate_vertices(u32 vertex_count, Vertex3D* vertices, u32 index_count, u32* indices, u32* out_vertex_count, Vertex3D** out_vertices,
                                   const SKIN_VERTEX* skin, SKIN_VERTEX** out_skin) {
    if (out_skin) *out_skin = 0;
    *out_vertex_count = 0;
    *out_vertices = 0;
    if (vertex_count == 0 || vertices == 0 || index_count == 0 || indices == 0) {
        PRINT_WARNING("geometry_deduplicate_vertices: Invalid input parameters. No vertices or indices provided.");
        return;
    }

    VERTEX_CELLS cells = {.cell_size = 1e-5};
    for (u32 axis = 0; axis < 3; ++axis) {
        f32 min = 0.0f, max = 0.0f;
        b8 is_first = true;
        for (u32 v = 0; v < vertex_count; ++v) {
            const f32 value = vertices[v].position.elements[axis];
            if (!is_finite(value)) continue;
            if (is_first || value < min) min = value;
            if (is_first || value > max) max = value;
            is_first = false;
        }
        cells.min.elements[axis] = min;
        const f64 size = ((f64)max - (f64)min) / CELLS_PER_SIDE;
        if (size > cells.cell_size) cells.cell_size = size;
    }
    u32 slot_count = 16;
    while (slot_count < vertex_count && slot_count < 0x80000000u) slot_count *= 2;
    cells.mask = slot_count - 1;
    cells.heads = yallocate_aligned(sizeof(u32) * (u64)slot_count, 4, MEMORY_TAG_ARRAY);
    cells.next = yallocate_aligned(sizeof(u32) * (u64)vertex_count, 4, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < slot_count; ++i) cells.heads[i] = NO_VERTEX;

    u32* places = yallocate_aligned(sizeof(u32) * (u64)vertex_count, 4, MEMORY_TAG_ARRAY);  // Where each vertex went.
    Vertex3D* unique_verts = yallocate(sizeof(Vertex3D) * vertex_count, MEMORY_TAG_ARRAY);
    SKIN_VERTEX* unique_skin = skin ? yallocate_aligned(sizeof(SKIN_VERTEX) * vertex_count, 4, MEMORY_TAG_ARRAY) : 0;
    u32 unique_count = 0;
    for (u32 v = 0; v < vertex_count; ++v) {
        u32 low[3], high[3], own[3];
        for (u32 axis = 0; axis < 3; ++axis) {
            const f64 value = (f64)vertices[v].position.elements[axis];
            const b8 has_place = is_finite(vertices[v].position.elements[axis]);
            own[axis] = has_place ? cell_of(&cells, value, axis) : 0;
            low[axis] = has_place ? cell_of(&cells, value - 2.0 * (f64)Y_FLOAT_EPSILON, axis) : 0;
            high[axis] = has_place ? cell_of(&cells, value + 2.0 * (f64)Y_FLOAT_EPSILON, axis) : 0;
        }
        // The first of the equal ones, wherever it is.
        u32 found = NO_VERTEX;
        for (u32 x = low[0]; x <= high[0]; ++x) {
            for (u32 y = low[1]; y <= high[1]; ++y) {
                for (u32 z = low[2]; z <= high[2]; ++z) {
                    for (u32 u = cells.heads[cell_hash(&cells, x, y, z)]; u != NO_VERTEX; u = cells.next[u]) {
                        if (u < found && vertex3d_equal(vertices[v], unique_verts[u]) && (!skin || skin_vertex_equal(&skin[v], &unique_skin[u]))) found = u;
                    }
                }
            }
        }
        if (found == NO_VERTEX) {
            found = unique_count++;
            unique_verts[found] = vertices[v];
            if (skin) unique_skin[found] = skin[v];
            const u32 slot = cell_hash(&cells, own[0], own[1], own[2]);
            cells.next[found] = cells.heads[slot];
            cells.heads[slot] = found;
        }
        places[v] = found;
    }
    for (u32 i = 0; i < index_count; ++i) {
        if (indices[i] < vertex_count) indices[i] = places[indices[i]];
    }
    yfree(places);
    yfree(cells.next);
    yfree(cells.heads);

    *out_vertex_count = unique_count;
    *out_vertices = yallocate(sizeof(Vertex3D) * unique_count, MEMORY_TAG_ARRAY);
    ycopy_memory(*out_vertices, unique_verts, sizeof(Vertex3D) * unique_count);
    yfree(unique_verts);
    if (skin) {
        if (out_skin) {
            *out_skin = yallocate_aligned(sizeof(SKIN_VERTEX) * unique_count, 4, MEMORY_TAG_ARRAY);
            ycopy_memory(*out_skin, unique_skin, sizeof(SKIN_VERTEX) * unique_count);
        }
        yfree(unique_skin);
    }
    PRINT_DEBUG("geometry_deduplicate_vertices: removed %d vertices, orig/now %d/%d.", vertex_count - unique_count, vertex_count, unique_count);
}
