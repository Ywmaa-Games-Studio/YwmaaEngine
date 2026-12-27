#include "jolt_world.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>

ShapeSlot* shape_find(World* world, YPHYS_SHAPE_HANDLE shape) {
    if (shape.index >= world->shapes.size() || !(shape.generation & 1U)) return nullptr;
    ShapeSlot& slot = world->shapes[shape.index];
    return slot.generation == shape.generation ? &slot : nullptr;
}

using ShapeResult = JPH::ShapeSettings::ShapeResult;

static bool points_check(const YPHYS_SHAPE_DESC* desc, u32 min_count, const char* what) {
    if (!desc->points || desc->point_count < min_count) {
        PRINT_ERROR("A %s needs at least %u points, not %u.", what, min_count, desc->points ? desc->point_count : 0U);
        return false;
    }
    for (u32 i = 0; i < desc->point_count; ++i) {
        const f32 sum = desc->points[i].x + desc->points[i].y + desc->points[i].z;
        if (!(sum - sum == 0.0f)) {
            PRINT_ERROR("Point %u of a %s isn't a number.", i, what);
            return false;
        }
    }
    return true;
}

template <class Settings>
static ShapeResult convex_create(Settings& settings, f32 density) {
    settings.SetEmbedded();
    settings.SetDensity(density);
    return settings.Create();
}

static bool box_create(const YPHYS_SHAPE_DESC* desc, f32 density, ShapeResult& out_result) {
    const Vector3 half = desc->half_extents;
    if (!(half.x > 0.0f) || !(half.y > 0.0f) || !(half.z > 0.0f)) {
        PRINT_ERROR("A box needs half extents above 0, not (%f, %f, %f).", half.x, half.y, half.z);
        return false;
    }
    // Jolt rounds the edges a little, which has to fit into a thin box.
    const f32 smallest = JPH::min(half.x, JPH::min(half.y, half.z));
    JPH::BoxShapeSettings settings(to_jolt(half), JPH::min(JPH::cDefaultConvexRadius, smallest * 0.5f));
    out_result = convex_create(settings, density);
    return true;
}

static bool sphere_create(const YPHYS_SHAPE_DESC* desc, f32 density, ShapeResult& out_result) {
    if (!(desc->radius > 0.0f)) {
        PRINT_ERROR("A sphere needs a radius above 0, not %f.", desc->radius);
        return false;
    }
    JPH::SphereShapeSettings settings(desc->radius);
    out_result = convex_create(settings, density);
    return true;
}

static bool capsule_create(const YPHYS_SHAPE_DESC* desc, f32 density, ShapeResult& out_result) {
    if (!(desc->radius > 0.0f) || !(desc->half_height >= 0.0f)) {
        PRINT_ERROR("A capsule needs a radius above 0 and a half height from 0, not %f and %f.", desc->radius, desc->half_height);
        return false;
    }
    if (desc->half_height == 0.0f) return sphere_create(desc, density, out_result);
    JPH::CapsuleShapeSettings settings(desc->half_height, desc->radius);
    out_result = convex_create(settings, density);
    return true;
}

static bool cylinder_create(const YPHYS_SHAPE_DESC* desc, f32 density, ShapeResult& out_result) {
    if (!(desc->radius > 0.0f) || !(desc->half_height > 0.0f)) {
        PRINT_ERROR("A cylinder needs a radius and a half height above 0, not %f and %f.", desc->radius, desc->half_height);
        return false;
    }
    JPH::CylinderShapeSettings settings(desc->half_height, desc->radius, JPH::min(JPH::cDefaultConvexRadius, JPH::min(desc->half_height, desc->radius) * 0.5f));
    out_result = convex_create(settings, density);
    return true;
}

static bool hull_create(const YPHYS_SHAPE_DESC* desc, f32 density, ShapeResult& out_result) {
    if (!points_check(desc, 4, "hull")) return false;
    JPH::Array<JPH::Vec3> points;
    points.reserve(desc->point_count);
    for (u32 i = 0; i < desc->point_count; ++i) points.push_back(to_jolt(desc->points[i]));
    JPH::ConvexHullShapeSettings settings(points);
    out_result = convex_create(settings, density);
    return true;
}

static bool mesh_create(const YPHYS_SHAPE_DESC* desc, ShapeResult& out_result) {
    if (!points_check(desc, 3, "mesh")) return false;
    if (!desc->indices || desc->index_count < 3 || desc->index_count % 3 != 0) {
        PRINT_ERROR("A mesh needs three indices per triangle, not %u in all.", desc->indices ? desc->index_count : 0U);
        return false;
    }
    JPH::VertexList vertices;
    vertices.reserve(desc->point_count);
    for (u32 i = 0; i < desc->point_count; ++i) vertices.push_back(JPH::Float3(desc->points[i].x, desc->points[i].y, desc->points[i].z));
    JPH::IndexedTriangleList triangles;
    triangles.reserve(desc->index_count / 3);
    for (u32 i = 0; i < desc->index_count; i += 3) {
        const u32* corner = &desc->indices[i];
        if (corner[0] >= desc->point_count || corner[1] >= desc->point_count || corner[2] >= desc->point_count) {
            PRINT_ERROR("Triangle %u of a mesh uses a point that doesn't exist: there are %u.", i / 3, desc->point_count);
            return false;
        }
        triangles.push_back(JPH::IndexedTriangle(corner[0], corner[1], corner[2]));
    }
    JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    settings.SetEmbedded();
    out_result = settings.Create();
    return true;
}

static bool compound_create(World* world, const YPHYS_SHAPE_DESC* desc, ShapeResult& out_result) {
    if (!desc->children || !desc->child_count) {
        PRINT_ERROR("A compound needs at least one shape.");
        return false;
    }
    JPH::StaticCompoundShapeSettings settings;
    settings.SetEmbedded();
    settings.mSubShapes.reserve(desc->child_count);
    for (u32 i = 0; i < desc->child_count; ++i) {
        const YPHYS_SHAPE_CHILD& child = desc->children[i];
        const ShapeSlot* slot = shape_find(world, child.shape);
        if (!slot) {
            PRINT_ERROR("Shape %u of a compound doesn't exist.", i);
            return false;
        }
        settings.AddShape(to_jolt(child.position), to_jolt(child.rotation), slot->shape);
    }
    out_result = settings.Create();
    return true;
}

static b8 shape_create(void* memory, const YPHYS_SHAPE_DESC* desc, YPHYS_SHAPE_HANDLE* out_shape) {
    World* world = static_cast<World*>(memory);
    if (world->first_free_shape == INVALID_ID) {
        PRINT_ERROR("Can't create a shape: the world has %u already.", world->shape_count);
        return false;
    }
    const f32 density = desc->density > 0.0f ? desc->density : 1000.0f;
    ShapeResult result;
    bool ok = false;
    switch (desc->type) {
        case YPHYS_SHAPE_TYPE_BOX: ok = box_create(desc, density, result); break;
        case YPHYS_SHAPE_TYPE_SPHERE: ok = sphere_create(desc, density, result); break;
        case YPHYS_SHAPE_TYPE_CAPSULE: ok = capsule_create(desc, density, result); break;
        case YPHYS_SHAPE_TYPE_CYLINDER: ok = cylinder_create(desc, density, result); break;
        case YPHYS_SHAPE_TYPE_HULL: ok = hull_create(desc, density, result); break;
        case YPHYS_SHAPE_TYPE_MESH: ok = mesh_create(desc, result); break;
        case YPHYS_SHAPE_TYPE_COMPOUND: ok = compound_create(world, desc, result); break;
        default: PRINT_ERROR("Unknown shape type %u.", (u32)desc->type); break;
    }
    if (!ok) return false;
    if (result.HasError()) {
        PRINT_ERROR("Can't create a shape: %s", result.GetError().c_str());
        return false;
    }

    const u32 index = world->first_free_shape;
    ShapeSlot& slot = world->shapes[index];
    world->first_free_shape = slot.next_free;
    slot.next_free = INVALID_ID;
    slot.shape = result.Get();
    ++slot.generation;
    ++world->shape_count;
    out_shape->index = index;
    out_shape->generation = slot.generation;
    return true;
}

static b8 shape_destroy(void* memory, YPHYS_SHAPE_HANDLE shape) {
    World* world = static_cast<World*>(memory);
    ShapeSlot* slot = shape_find(world, shape);
    if (!slot) return false;
    slot->shape = nullptr;  // bodies and compounds that have it keep it alive
    ++slot->generation;
    slot->next_free = world->first_free_shape;
    world->first_free_shape = shape.index;
    --world->shape_count;
    return true;
}

void shapes_register(YPHYSICS_PLUGIN* plugin) {
    plugin->shape_create = shape_create;
    plugin->shape_destroy = shape_destroy;
}
