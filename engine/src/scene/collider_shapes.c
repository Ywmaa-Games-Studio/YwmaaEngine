#include "collider_shapes.h"

#include "assets/asset_types.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "scene_sync.h"
#include "systems/geometry_system.h"
#include "systems/resource_system.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define SIZE_MIN 0.0005f  // In meters. What is thinner has no volume for the physics.

//START Pieces

static f32 size_get(f32 size) {
    return YMAX(yabs(size), SIZE_MIN);
}

PLACE_PARTS place_parts_get(const Matrice4* matrix) {
    const f32* m = matrix->data;
    Vector3 rows[3];
    PLACE_PARTS parts = {.position = {{{m[12], m[13], m[14]}}}};
    for (u32 i = 0; i < 3; ++i) {
        rows[i] = (Vector3){{{m[i * 4], m[i * 4 + 1], m[i * 4 + 2]}}};
        parts.scale.elements[i] = Vector3_length(rows[i]);
        if (parts.scale.elements[i] > 0.0f) {
            rows[i] = Vector3_multiply_scalar(rows[i], 1.0f / parts.scale.elements[i]);
        } else {
            rows[i] = (Vector3){{{i == 0, i == 1, i == 2}}};
        }
    }
    parts.is_sheared = yabs(Vector3_dot(rows[0], rows[1])) > 0.01f || yabs(Vector3_dot(rows[0], rows[2])) > 0.01f || yabs(Vector3_dot(rows[1], rows[2])) > 0.01f;
    if (Vector3_dot(Vector3_cross(rows[0], rows[1]), rows[2]) < 0.0f) {
        parts.scale.x = -parts.scale.x;
        rows[0] = Vector3_multiply_scalar(rows[0], -1.0f);
    }
    // At right angles to each other.
    rows[1] = Vector3_sub(rows[1], Vector3_multiply_scalar(rows[0], Vector3_dot(rows[0], rows[1])));
    rows[1] = Vector3_length_squared(rows[1]) > 0.0f ? Vector3_normalized(rows[1]) : (Vector3){{{-rows[0].y, rows[0].x, 0.0f}}};
    rows[2] = Vector3_cross(rows[0], rows[1]);

    // From the largest part, which is the most exact.
    const f32 xx = rows[0].x, yy = rows[1].y, zz = rows[2].z;
    Quaternion q;
    if (xx + yy + zz > 0.0f) {
        const f32 s = sqrtf(xx + yy + zz + 1.0f) * 2.0f;
        q = (Quaternion){(rows[1].z - rows[2].y) / s, (rows[2].x - rows[0].z) / s, (rows[0].y - rows[1].x) / s, 0.25f * s};
    } else if (xx > yy && xx > zz) {
        const f32 s = sqrtf(1.0f + xx - yy - zz) * 2.0f;
        q = (Quaternion){0.25f * s, (rows[0].y + rows[1].x) / s, (rows[2].x + rows[0].z) / s, (rows[1].z - rows[2].y) / s};
    } else if (yy > zz) {
        const f32 s = sqrtf(1.0f + yy - xx - zz) * 2.0f;
        q = (Quaternion){(rows[0].y + rows[1].x) / s, 0.25f * s, (rows[1].z + rows[2].y) / s, (rows[2].x - rows[0].z) / s};
    } else {
        const f32 s = sqrtf(1.0f + zz - xx - yy) * 2.0f;
        q = (Quaternion){(rows[2].x + rows[0].z) / s, (rows[1].z + rows[2].y) / s, 0.25f * s, (rows[0].y - rows[1].x) / s};
    }
    if (q.w < 0.0f) q = (Quaternion){-q.x, -q.y, -q.z, -q.w};
    parts.rotation = Quaternion_normalize(q);
    return parts;
}

void character_size_get(const CHARACTER_CONTROLLER_COMP* character, const Matrice4* place, f32* out_height, f32* out_radius) {
    const Vector3 scale = place_parts_get(place).scale;
    *out_radius = size_get(character->radius * YMAX(yabs(scale.x), yabs(scale.z)));
    *out_height = YMAX(size_get(character->height * scale.y), *out_radius * 2.0f);
}

Vector3 character_up_get(const CHARACTER_CONTROLLER_COMP* character) {
    const f32 length = Vector3_length(character->up);
    return length > 0.0001f && length < INFINITY ? Vector3_multiply_scalar(character->up, 1.0f / length) : (Vector3){{{0, 1, 0}}};
}

b8 collider_is_group(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return yworld_has(tree->world, entity, tree->rigid_body) || yworld_has(tree->world, entity, tree->trigger_area) || yworld_has(tree->world, entity, tree->character_controller);
}

ENTITY_HANDLE collider_owner_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    for (ENTITY_HANDLE above = entity; entity_handle_is_valid(above);) {
        if (collider_is_group(tree, above) && yworld_has(tree->world, above, tree->transform)) return above;
        const HIERARCHY_COMP* links = yworld_get(tree->world, above, tree->hierarchy);
        above = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    return entity;
}

b8 collider_piece_create(const COLLIDER_COMP* collider, const MESH_INSTANCE_COMP* instance, const Matrice4* place, b8 has_no_meshes, COLLIDER_PIECE* out_piece, u32* out_flags) {
    const PLACE_PARTS parts = place_parts_get(place);
    const Vector3 scale = {{{yabs(parts.scale.x), yabs(parts.scale.y), yabs(parts.scale.z)}}};
    *out_flags = 0;
    *out_piece = (COLLIDER_PIECE){.shape = collider->shape, .density = collider->density, .position = Vector3_transform(collider->center, *place), .rotation = parts.rotation};
    if (parts.is_sheared && collider->shape != COLLIDER_SPHERE) *out_flags |= COLLIDER_PIECE_SHEARED;
    switch (collider->shape) {
        case COLLIDER_BOX:
            for (u32 i = 0; i < 3; ++i) out_piece->size.elements[i] = size_get(collider->size.elements[i] * 0.5f * scale.elements[i]);
            break;
        case COLLIDER_SPHERE:
            out_piece->size.x = size_get(collider->radius * YMAX(scale.x, YMAX(scale.y, scale.z)));
            out_piece->rotation = Quaternion_identity();
            break;
        case COLLIDER_CAPSULE:
            out_piece->size.x = size_get(collider->radius * YMAX(scale.x, scale.z));
            out_piece->size.y = collider->height * 0.5f * scale.y - out_piece->size.x;
            // Only the round ends are left.
            if (out_piece->size.y < SIZE_MIN) {
                out_piece->shape = COLLIDER_SPHERE;
                out_piece->size.y = 0.0f;
                out_piece->rotation = Quaternion_identity();
            }
            break;
        case COLLIDER_CYLINDER:
            out_piece->size.x = size_get(collider->radius * YMAX(scale.x, scale.z));
            out_piece->size.y = size_get(collider->height * 0.5f * scale.y);
            break;
        case COLLIDER_HULL:
        case COLLIDER_MESH:
            out_piece->mesh = asset_id_is_valid(collider->mesh) || !instance ? collider->mesh : instance->mesh;
            out_piece->size = parts.scale;
            if (collider->shape == COLLIDER_MESH && has_no_meshes) {
                out_piece->shape = COLLIDER_HULL;
                *out_flags |= COLLIDER_PIECE_MESH_AS_HULL;
            }
            return asset_id_is_valid(out_piece->mesh);
        default: return false;
    }
    return true;
}

static b8 nearly_equal(const f32* a, const f32* b, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        // Also false for what isn't a number.
        if (!(yabs(a[i] - b[i]) <= 0.0001f * YMAX(1.0f, yabs(a[i])))) return false;
    }
    return true;
}

b8 collider_pieces_equal(const COLLIDER_PIECE* a, u32 a_count, const COLLIDER_PIECE* b, u32 b_count) {
    if (a_count != b_count) return false;
    for (u32 i = 0; i < a_count; ++i) {
        // For small things, less makes a difference.
        const f32 size = YMAX(yabs(a[i].size.x), YMAX(yabs(a[i].size.y), yabs(a[i].size.z)));
        for (u32 k = 0; k < 3; ++k) {
            if (!(yabs(a[i].size.elements[k] - b[i].size.elements[k]) <= size * 0.0001f)) return false;
        }
        if (a[i].shape != b[i].shape || a[i].density != b[i].density || !asset_id_equal(a[i].mesh, b[i].mesh)) return false;
        if (!nearly_equal(a[i].position.elements, b[i].position.elements, 3)) return false;
        if (yabs(Quaternion_dot(a[i].rotation, b[i].rotation)) < 0.9999999f) return false;
    }
    return true;
}

//END Pieces

//START Shapes

static u32 number_hash(u32 hash, f32 number) {
    const f32 rounded = roundf(number * 256.0f);
    const i32 value = rounded > -1e9f && rounded < 1e9f ? (i32)rounded : 0;
    return (hash ^ (u32)value) * 0x01000193U;
}

// Rounded: those that are nearly the same usually have the same one. If not, there are two shapes.
static u32 pieces_hash(const COLLIDER_PIECE* pieces, u32 count) {
    u32 hash = 0x811C9DC5U ^ count;
    for (u32 i = 0; i < count; ++i) {
        hash = (hash ^ (u32)pieces[i].shape ^ (u32)pieces[i].mesh.lo) * 0x01000193U;
        for (u32 k = 0; k < 3; ++k) hash = number_hash(number_hash(hash, pieces[i].size.elements[k]), pieces[i].position.elements[k]);
    }
    return hash ^ hash >> 16;
}

typedef struct TRIANGLES {
    Vector3* points;
    u32* indices;
    u32 point_count;
    u32 index_count;
} TRIANGLES;

static void triangles_free(TRIANGLES* triangles) {
    if (triangles->points) yfree(triangles->points);
    if (triangles->indices) yfree(triangles->indices);
}

static b8 triangles_allocate(TRIANGLES* triangles, u64 point_count, u64 index_count) {
    *triangles = (TRIANGLES){0};
    if (!point_count || !index_count || point_count > UINT32_MAX || index_count > UINT32_MAX) return false;
    triangles->points = yallocate(point_count * sizeof(Vector3), MEMORY_TAG_PHYSICS);
    triangles->indices = yallocate(index_count * sizeof(u32), MEMORY_TAG_PHYSICS);
    if (triangles->points && triangles->indices) return true;
    triangles_free(triangles);
    return false;
}

static b8 box_triangles_get(TRIANGLES* triangles) {
    static const u32 indices[36] = {0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6};
    if (!triangles_allocate(triangles, 8, 36)) return false;
    for (u32 i = 0; i < 8; ++i) triangles->points[i] = (Vector3){{{i & 1U ? 0.5f : -0.5f, i & 2U ? 0.5f : -0.5f, i & 4U ? 0.5f : -0.5f}}};
    memcpy(triangles->indices, indices, sizeof(indices));
    triangles->point_count = 8;
    triangles->index_count = 36;
    return true;
}

static b8 model_triangles_get(ASSET_ID mesh, TRIANGLES* triangles) {
    if (asset_id_equal(mesh, SCENE_BOX_MESH)) return box_triangles_get(triangles);
    char name[256];
    if (!scene_sync_asset_name_get(mesh, ASSET_TYPE_MODEL, "Collider", "mesh", "models", name)) return false;
    RESOURCE resource = {0};
    if (!resource_system_load(name, RESOURCE_TYPE_MESH, 0, &resource)) return false;
    const GEOMETRY_CONFIG* geometries = resource.data;
    u64 point_count = 0, index_count = 0;
    for (u64 i = 0; i < resource.data_size; ++i) {
        point_count += geometries[i].vertex_count;
        index_count += geometries[i].index_count / 3 * 3;
    }
    const b8 ok = triangles_allocate(triangles, point_count, index_count);
    for (u64 i = 0; ok && i < resource.data_size; ++i) {
        const GEOMETRY_CONFIG* geometry = &geometries[i];
        // A vertex starts with its position.
        for (u32 k = 0; k < geometry->vertex_count; ++k) memcpy(&triangles->points[triangles->point_count + k], (const u8*)geometry->vertices + (u64)k * geometry->vertex_size, sizeof(Vector3));
        const u32* indices = geometry->indices;
        for (u32 k = 0; k < geometry->index_count / 3 * 3; ++k) triangles->indices[triangles->index_count + k] = triangles->point_count + indices[k];
        triangles->point_count += geometry->vertex_count;
        triangles->index_count += geometry->index_count / 3 * 3;
    }
    resource_system_unload(&resource);
    if (!ok) PRINT_ERROR("The model '%s' can't be a Collider's mesh: it has no triangles, or there is no memory.", name);
    return ok;
}

static b8 piece_shape_create(YPHYSICS_WORLD world, const COLLIDER_PIECE* piece, YPHYS_SHAPE_HANDLE* out_shape) {
    YPHYS_SHAPE_DESC desc = {.half_extents = piece->size, .radius = piece->size.x, .half_height = piece->size.y, .density = piece->density};
    switch (piece->shape) {
        case COLLIDER_BOX: desc.type = YPHYS_SHAPE_TYPE_BOX; break;
        case COLLIDER_SPHERE: desc.type = YPHYS_SHAPE_TYPE_SPHERE; break;
        case COLLIDER_CAPSULE: desc.type = YPHYS_SHAPE_TYPE_CAPSULE; break;
        case COLLIDER_CYLINDER: desc.type = YPHYS_SHAPE_TYPE_CYLINDER; break;
        default: desc.type = piece->shape == COLLIDER_MESH ? YPHYS_SHAPE_TYPE_MESH : YPHYS_SHAPE_TYPE_HULL; break;
    }
    if (piece->shape != COLLIDER_HULL && piece->shape != COLLIDER_MESH) return yphysics_shape_create(world, &desc, out_shape);
    TRIANGLES triangles;
    if (!model_triangles_get(piece->mesh, &triangles)) return false;
    for (u32 i = 0; i < triangles.point_count; ++i) triangles.points[i] = Vector3_multiply(triangles.points[i], piece->size);
    // Mirrored, the front of a triangle would be its back.
    for (u32 i = 0; piece->size.x < 0.0f && i < triangles.index_count; i += 3) {
        const u32 second = triangles.indices[i + 1];
        triangles.indices[i + 1] = triangles.indices[i + 2];
        triangles.indices[i + 2] = second;
    }
    desc.points = triangles.points;
    desc.point_count = triangles.point_count;
    desc.indices = triangles.indices;
    desc.index_count = triangles.index_count;
    const b8 ok = yphysics_shape_create(world, &desc, out_shape);
    triangles_free(&triangles);
    return ok;
}

// Pieces that can't be made are left out.
static YPHYS_SHAPE_HANDLE pieces_shape_create(YPHYSICS_WORLD world, const COLLIDER_PIECE* pieces, u32 count) {
    YPHYS_SHAPE_HANDLE result = {0};
    const Quaternion straight = Quaternion_identity();
    if (count == 1 && Vector3_length_squared(pieces[0].position) == 0.0f && Quaternion_dot(pieces[0].rotation, straight) == 1.0f) {
        if (!piece_shape_create(world, pieces, &result)) result = (YPHYS_SHAPE_HANDLE){0};
        return result;
    }
    YPHYS_SHAPE_CHILD* children = yallocate(count * sizeof(YPHYS_SHAPE_CHILD), MEMORY_TAG_PHYSICS);
    if (!children) return result;
    u32 child_count = 0;
    for (u32 i = 0; i < count; ++i) {
        YPHYS_SHAPE_CHILD child = {.position = pieces[i].position, .rotation = pieces[i].rotation};
        if (piece_shape_create(world, &pieces[i], &child.shape)) children[child_count++] = child;
    }
    if (child_count && !yphysics_shape_create(world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_COMPOUND, .children = children, .child_count = child_count}, &result)) result = (YPHYS_SHAPE_HANDLE){0};
    for (u32 i = 0; i < child_count; ++i) yphysics_shape_destroy(world, children[i].shape);
    yfree(children);
    return result;
}

COLLIDER_SHAPE* collider_shape_take(COLLIDER_SHAPES* shapes, const COLLIDER_PIECE* pieces, u32 count) {
    const u32 hash = pieces_hash(pieces, count);
    COLLIDER_SHAPE** bucket = &shapes->buckets[hash % COLLIDER_SHAPE_BUCKETS];
    for (COLLIDER_SHAPE* shape = *bucket; shape; shape = shape->next) {
        if (shape->hash != hash || !collider_pieces_equal(shape->pieces, shape->piece_count, pieces, count)) continue;
        ++shape->use_count;
        return shape;
    }
    COLLIDER_SHAPE* shape = yallocate(sizeof(COLLIDER_SHAPE) + count * sizeof(COLLIDER_PIECE), MEMORY_TAG_PHYSICS);
    if (!shape) return 0;
    *shape = (COLLIDER_SHAPE){.pieces = (COLLIDER_PIECE*)(shape + 1), .piece_count = count, .use_count = 1, .hash = hash, .next = *bucket};
    memcpy(shape->pieces, pieces, count * sizeof(COLLIDER_PIECE));
    shape->shape = pieces_shape_create(shapes->world, pieces, count);
    *bucket = shape;
    return shape;
}

void collider_shape_release(COLLIDER_SHAPES* shapes, COLLIDER_SHAPE* shape) {
    if (!shape || --shape->use_count) return;
    COLLIDER_SHAPE** link = &shapes->buckets[shape->hash % COLLIDER_SHAPE_BUCKETS];
    while (*link != shape) link = &(*link)->next;
    *link = shape->next;
    if (shape->shape.generation) yphysics_shape_destroy(shapes->world, shape->shape);
    yfree(shape);
}

//END Shapes
