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

//START Outline directions
// A way is 1 to 2 long, in this many steps.
#define OUTLINE_LENGTH_STEPS 15u

typedef struct OUTLINE_PLACE {
    /** @brief The normals of its faces, by how much of the place each takes. */
    Vector3 normal;
    /** @brief Away from the surface, where it ends here. */
    Vector3 rim;
    Vector3 way;
    /** @brief How far one step along the way is from the faces, at least. */
    f32 smallest_step;
} OUTLINE_PLACE;

typedef struct OUTLINE_EDGE {
    /** @brief NO_VERTEX if this one is free. */
    u32 low, high;
    /** @brief Where the edge starts in the indices, or NO_VERTEX if several faces share it. */
    u32 only_index;
} OUTLINE_EDGE;

static u32 hash_mix(u32 hash) {
    hash ^= hash >> 16;
    hash *= 0x7FEB352Du;
    hash ^= hash >> 15;
    hash *= 0x846CA68Bu;
    return hash ^ (hash >> 16);
}

static Vector3 direction_or_zero(Vector3 v) {
    const f32 length = Vector3_length(v);
    return length > 1e-20f ? Vector3_multiply_scalar(v, 1.0f / length) : Vector3_zero();
}

// Every vertex gets the first one at the same position.
static void places_find(const Vertex3D* vertices, u32 vertex_count, u32* out_places) {
    u32 slot_count = 16;
    while (slot_count < vertex_count * 2u && slot_count < 0x80000000u) slot_count *= 2;
    u32* slots = yallocate_aligned(sizeof(u32) * (u64)slot_count, 4, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < slot_count; ++i) slots[i] = NO_VERTEX;
    for (u32 v = 0; v < vertex_count; ++v) {
        u32 bits[3], hash = 0;
        for (u32 axis = 0; axis < 3; ++axis) {
            const f32 value = vertices[v].position.elements[axis] + 0.0f;  // -0 is 0.
            ycopy_memory(&bits[axis], &value, sizeof(value));
            hash = hash_mix(hash ^ bits[axis]);
        }
        u32 slot = hash & (slot_count - 1);
        while (slots[slot] != NO_VERTEX) {
            const Vector3 a = vertices[slots[slot]].position, b = vertices[v].position;
            if (a.x == b.x && a.y == b.y && a.z == b.z) break;
            slot = (slot + 1) & (slot_count - 1);
        }
        if (slots[slot] == NO_VERTEX) slots[slot] = v;
        out_places[v] = slots[slot];
    }
    yfree(slots);
}

static void edge_add(OUTLINE_EDGE* edges, u32 mask, u32 from, u32 to, u32 index) {
    const u32 low = from < to ? from : to, high = from < to ? to : from;
    u32 slot = hash_mix(hash_mix(low) ^ high) & mask;
    while (edges[slot].low != NO_VERTEX && (edges[slot].low != low || edges[slot].high != high)) slot = (slot + 1) & mask;
    edges[slot].only_index = edges[slot].low == NO_VERTEX ? index : NO_VERTEX;
    edges[slot].low = low;
    edges[slot].high = high;
}

static void vector_length_set(Vector3* v, f32 current, f32 wanted) {
    // What is already right stays the same to the last bit.
    if (yabs(current - wanted) > 1e-4f * wanted) *v = Vector3_multiply_scalar(*v, wanted / current);
}

static void outline_way_write(Vertex3D* vertex, const OUTLINE_PLACE* place) {
    const f32 normal_length = Vector3_length(vertex->normal);
    f32 tangent_length = Vector3_length(vertex->tangent);
    if (!(normal_length > 1e-10f)) return;
    const Vector3 normal = Vector3_multiply_scalar(vertex->normal, 1.0f / normal_length);
    const f32 length = place->smallest_step > 0.5f ? 1.0f / place->smallest_step : 2.0f;
    const u32 steps = (u32)((YMIN(length, 2.0f) - 1.0f) * OUTLINE_LENGTH_STEPS + 0.5f);
    const b8 has_way = Vector3_dot(place->way, place->way) > 0.0f;
    // Along the normal, which is also what a vertex without a tangent means.
    if (!has_way || (steps == 0 && Vector3_dot(place->way, normal) > 0.9995f)) {
        vector_length_set(&vertex->normal, normal_length, 1.0f);
        if (tangent_length > 1e-10f) vector_length_set(&vertex->tangent, tangent_length, 1.0f);
        return;
    }
    if (!(tangent_length > 1e-10f)) {
        const Vector3 other = yabs(normal.x) < 0.7f ? (Vector3){{{1.0f, 0.0f, 0.0f}}} : (Vector3){{{0.0f, 1.0f, 0.0f}}};
        vertex->tangent = direction_or_zero(Vector3_cross(other, normal));
        tangent_length = 1.0f;
    }
    // The same axes as outline_way() in shader.wgsl.
    const Vector3 along = Vector3_multiply_scalar(vertex->tangent, 1.0f / tangent_length);
    const Vector3 tangent = direction_or_zero(Vector3_sub(along, Vector3_multiply_scalar(normal, Vector3_dot(along, normal))));
    const Vector3 bitangent = Vector3_cross(normal, tangent);
    const f32 x = Vector3_dot(place->way, tangent), y = Vector3_dot(place->way, bitangent), z = Vector3_dot(place->way, normal);
    // An octahedron, folded into a square.
    const f32 sum = yabs(x) + yabs(y) + yabs(z);
    f32 u = x / sum, v = y / sum;
    if (z < 0.0f) {
        const f32 folded_u = (1.0f - yabs(v)) * (u < 0.0f ? -1.0f : 1.0f);
        v = (1.0f - yabs(u)) * (v < 0.0f ? -1.0f : 1.0f);
        u = folded_u;
    }
    static const f32 scales[4] = {1.0f, 4.0f, 16.0f, 64.0f};
    vector_length_set(&vertex->normal, normal_length, (1.0f + 0.5f * u) * scales[steps & 3u]);
    vector_length_set(&vertex->tangent, tangent_length, (1.0f + 0.5f * v) * scales[steps >> 2u]);
}

void geometry_outline_ways_write(u32 vertex_count, Vertex3D* vertices, u32 index_count, const u32* indices) {
    const u32 triangle_count = index_count / 3;
    if (vertex_count == 0 || triangle_count == 0 || vertex_count > 0x40000000u || index_count > 0x30000000u) return;
    for (u32 i = 0; i < triangle_count * 3; ++i) {
        if (indices[i] >= vertex_count) return;
    }
    u32* place_of = yallocate_aligned(sizeof(u32) * (u64)vertex_count, 4, MEMORY_TAG_ARRAY);
    OUTLINE_PLACE* places = yallocate_aligned(sizeof(OUTLINE_PLACE) * (u64)vertex_count, 4, MEMORY_TAG_ARRAY);
    Vector3* face_normals = yallocate_aligned(sizeof(Vector3) * (u64)triangle_count, 4, MEMORY_TAG_ARRAY);
    u32 edge_count = 16;
    while (edge_count < triangle_count * 4u) edge_count *= 2;
    OUTLINE_EDGE* edges = yallocate_aligned(sizeof(OUTLINE_EDGE) * (u64)edge_count, 4, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < edge_count; ++i) edges[i] = (OUTLINE_EDGE){NO_VERTEX, NO_VERTEX, NO_VERTEX};
    for (u32 i = 0; i < vertex_count; ++i) places[i] = (OUTLINE_PLACE){.smallest_step = 1.0f};
    places_find(vertices, vertex_count, place_of);

    for (u32 t = 0; t < triangle_count; ++t) {
        u32 at[3];
        Vector3 corners[3];
        for (u32 c = 0; c < 3; ++c) {
            at[c] = place_of[indices[t * 3 + c]];
            corners[c] = vertices[at[c]].position;
        }
        face_normals[t] = direction_or_zero(Vector3_cross(Vector3_sub(corners[1], corners[0]), Vector3_sub(corners[2], corners[0])));
        if (Vector3_dot(face_normals[t], face_normals[t]) == 0.0f) continue;
        for (u32 c = 0; c < 3; ++c) {
            const Vector3 to_next = direction_or_zero(Vector3_sub(corners[(c + 1) % 3], corners[c]));
            const Vector3 to_last = direction_or_zero(Vector3_sub(corners[(c + 2) % 3], corners[c]));
            // Not yacos(), which is far too coarse in a sharp tip.
            const f32 angle = yatan2(Vector3_length(Vector3_cross(to_next, to_last)), Vector3_dot(to_next, to_last));
            places[at[c]].normal = Vector3_add(places[at[c]].normal, Vector3_multiply_scalar(face_normals[t], angle));
            edge_add(edges, edge_count - 1, at[c], at[(c + 1) % 3], t * 3 + c);
        }
    }

    // Where a surface ends, as cloth does, the outline goes past its end.
    for (u32 pass = 0; pass < 2; ++pass) {
        for (u32 i = 0; i < edge_count; ++i) {
            if (edges[i].low == NO_VERTEX || edges[i].only_index == NO_VERTEX) continue;
            const u32 index = edges[i].only_index, triangle = index / 3;
            const u32 from = place_of[indices[index]], to = place_of[indices[triangle * 3 + (index + 1) % 3]];
            const Vector3 out = direction_or_zero(Vector3_cross(Vector3_sub(vertices[to].position, vertices[from].position), face_normals[triangle]));
            OUTLINE_PLACE* const ends[2] = {&places[from], &places[to]};
            for (u32 e = 0; e < 2; ++e) {
                if (pass == 0) {
                    ends[e]->rim = Vector3_add(ends[e]->rim, out);
                } else {
                    const f32 step = Vector3_dot(ends[e]->way, out);
                    ends[e]->smallest_step = YMIN(ends[e]->smallest_step, step);
                }
            }
        }
        for (u32 v = 0; v < vertex_count && pass == 0; ++v) {
            const Vector3 normal = direction_or_zero(places[v].normal), rim = direction_or_zero(places[v].rim);
            places[v].rim = rim;
            places[v].way = Vector3_dot(rim, rim) > 0.0f ? direction_or_zero(Vector3_add(rim, Vector3_multiply_scalar(normal, 0.5f))) : normal;
        }
    }
    for (u32 i = 0; i < triangle_count * 3; ++i) {
        OUTLINE_PLACE* place = &places[place_of[indices[i]]];
        if (Vector3_dot(place->rim, place->rim) > 0.0f || Vector3_dot(face_normals[i / 3], face_normals[i / 3]) == 0.0f) continue;
        const f32 step = Vector3_dot(place->way, face_normals[i / 3]);
        place->smallest_step = YMIN(place->smallest_step, step);
    }
    for (u32 v = 0; v < vertex_count; ++v) outline_way_write(&vertices[v], &places[place_of[v]]);
    yfree(edges);
    yfree(face_normals);
    yfree(places);
    yfree(place_of);
}
//END Outline directions
