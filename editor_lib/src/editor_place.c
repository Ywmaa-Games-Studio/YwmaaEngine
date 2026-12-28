#include "editor_assets.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_cooked.h>
#include <assets/asset_registry.h>
#include <data_structures/darray.h>
#include <math/ymath.h>
#include <systems/animation_system.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>

#include <math.h>
#include <string.h>

// Found on the CPU from the cooked files, so that it doesn't matter what the renderer has loaded, and there is no picture to wait for.
typedef struct PLACE_MODEL {
    ASSET_ID id;
    b8 has_box;
    b8 is_loaded;  // the triangles were asked for
    Extents3D box;
    GEOMETRY_CONFIG* geometries;  // darray, or 0
} PLACE_MODEL;

void editor_place_models_free(EDITOR* editor) {
    PLACE_MODEL* models = editor->assets.models;
    if (!models) return;
    for (u32 i = 0; i < darray_length(models); ++i) {
        for (u32 g = 0; models[i].geometries && g < darray_length(models[i].geometries); ++g) geometry_system_config_dispose(&models[i].geometries[g]);
        if (models[i].geometries) darray_destroy(models[i].geometries);
    }
    darray_clear(models);
}

static b8 box_read(ASSET_ID id, Extents3D* out_box) {
    if (asset_id_equal(id, SCENE_BOX_MESH)) {
        *out_box = (Extents3D){.min = {{{-0.5f, -0.5f, -0.5f}}}, .max = {{{0.5f, 0.5f, 0.5f}}}};
        return true;
    }
    ASSET_INFO info;
    COOKED_FILE file;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !asset_registry_get(registry, id, &info)) return false;
    // A part of a model shows the whole of it.
    if (info.key[0] && !asset_registry_get(registry, info.file_id, &info)) return false;
    if (!info.cooked_path[0] || !asset_cooked_open(info.cooked_path, true, &file)) return false;
    memcpy(out_box->min.elements, file.header->box_min, sizeof(f32) * 3);
    memcpy(out_box->max.elements, file.header->box_max, sizeof(f32) * 3);
    asset_cooked_close(&file);
    return out_box->min.x <= out_box->max.x;
}

static PLACE_MODEL* model_get(EDITOR* editor, ASSET_ID id) {
    EDITOR_ASSETS* assets = &editor->assets;
    if (!assets->models) assets->models = darray_create(PLACE_MODEL);
    for (u32 i = 0; i < darray_length(assets->models); ++i) {
        PLACE_MODEL* model = &assets->models[i];
        if (!asset_id_equal(model->id, id)) continue;
        // It may be cooked just now.
        if (!model->has_box) model->has_box = box_read(id, &model->box);
        return model;
    }
    PLACE_MODEL model = {.id = id};
    model.has_box = box_read(id, &model.box);
    darray_push(assets->models, model);
    return &assets->models[darray_length(assets->models) - 1];
}

b8 editor_place_box_get(EDITOR* editor, ASSET_ID id, Extents3D* out_box) {
    const PLACE_MODEL* model = model_get(editor, id);
    *out_box = model->box;
    return model->has_box;
}

static void triangles_load(PLACE_MODEL* model) {
    if (model->is_loaded) return;
    model->is_loaded = true;
    ASSET_INFO info;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !asset_registry_get(registry, model->id, &info) || (info.key[0] && !asset_registry_get(registry, info.file_id, &info)) || !info.cooked_path[0]) return;
    SKELETON* skeleton = 0;
    if (!asset_cooked_model_load(info.cooked_path, &model->geometries, &skeleton)) model->geometries = 0;
    if (skeleton) skeleton_destroy(skeleton);
}

typedef struct RAY {
    Vector3 origin, way;  // the way isn't normalized: how far is the same number for the model and the world
} RAY;

// How far it is until the ray is in the box, 0 if it starts there. Below 0: it doesn't meet it.
static f32 box_hit(const RAY* ray, const Extents3D* box, Vector3* out_normal) {
    f32 enter = 0.0f, leave = INFINITY;
    *out_normal = Vector3_zero();
    for (u32 axis = 0; axis < 3; ++axis) {
        const f32 origin = ray->origin.elements[axis], way = ray->way.elements[axis];
        if (yabs(way) < 1e-12f) {
            if (origin < box->min.elements[axis] || origin > box->max.elements[axis]) return -1.0f;
            continue;
        }
        f32 a = (box->min.elements[axis] - origin) / way, b = (box->max.elements[axis] - origin) / way;
        if (a > b) {
            const f32 other = a;
            a = b;
            b = other;
        }
        if (a > enter) {
            enter = a;
            *out_normal = Vector3_zero();
            out_normal->elements[axis] = way > 0.0f ? -1.0f : 1.0f;
        }
        leave = YMIN(leave, b);
    }
    return enter <= leave ? enter : -1.0f;
}

static f32 triangle_hit(const RAY* ray, Vector3 a, Vector3 b, Vector3 c) {
    const Vector3 ab = Vector3_sub(b, a), ac = Vector3_sub(c, a), p = Vector3_cross(ray->way, ac);
    const f32 determinant = Vector3_dot(ab, p);
    if (determinant == 0.0f) return -1.0f;
    const Vector3 from = Vector3_sub(ray->origin, a);
    const f32 u = Vector3_dot(from, p) / determinant;
    if (u < 0.0f || u > 1.0f) return -1.0f;
    const Vector3 q = Vector3_cross(from, ab);
    const f32 v = Vector3_dot(ray->way, q) / determinant;
    return v < 0.0f || u + v > 1.0f ? -1.0f : Vector3_dot(ac, q) / determinant;
}

static Vector3 vertex_get(const GEOMETRY_CONFIG* geometry, u32 index) {
    const u32 vertex = geometry->indices ? ((const u32*)geometry->indices)[index] : index;
    Vector3 position;
    memcpy(&position, (const u8*)geometry->vertices + (u64)vertex * geometry->vertex_size, sizeof(position));
    return position;
}

// Both in the space of the model.
static f32 triangles_hit(const PLACE_MODEL* model, const RAY* ray, f32 nearest, Vector3 out_triangle[3], yname* out_slot) {
    f32 found = -1.0f;
    for (u32 g = 0; model->geometries && g < darray_length(model->geometries); ++g) {
        const GEOMETRY_CONFIG* geometry = &model->geometries[g];
        if (geometry->indices && geometry->index_size != sizeof(u32)) continue;
        const Extents3D box = {.min = geometry->min_extents, .max = geometry->max_extents};
        Vector3 side;
        const f32 distance = box_hit(ray, &box, &side);
        if (distance < 0.0f || distance >= nearest) continue;
        const u32 count = geometry->indices ? geometry->index_count : geometry->vertex_count;
        for (u32 i = 0; i + 2 < count; i += 3) {
            const Vector3 a = vertex_get(geometry, i), b = vertex_get(geometry, i + 1), c = vertex_get(geometry, i + 2);
            const f32 hit = triangle_hit(ray, a, b, c);
            if (hit <= 0.0f || hit >= nearest) continue;
            nearest = found = hit;
            out_triangle[0] = a;
            out_triangle[1] = b;
            out_triangle[2] = c;
            *out_slot = geometry->material_slot;
        }
    }
    return found;
}

static Vector3 direction_to(Vector3 v, const Matrice4* m) {
    return Vector3_sub(Vector3_transform(v, *m), Vector3_transform(Vector3_zero(), *m));
}

EDITOR_PLACE editor_place_find(EDITOR* editor, const EDITOR_VIEW* view, Vector2 point, b8 snaps) {
    const RAY ray = {view->position, editor_view_ray(view, point)};
    EDITOR_PLACE place = {.normal = Vector3_up(), .entity = ENTITY_HANDLE_INVALID};
    f32 nearest = INFINITY;
    const SCENE_TREE* tree = editor->edit.tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->mesh_instance, tree->world_transform}});
    while (yquery_next(&query)) {
        const MESH_INSTANCE_COMP* meshes = yquery_column(&query, tree->mesh_instance);
        const WORLD_TRANSFORM_COMP* worlds = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) {
            if (meshes[i].is_hidden) continue;
            PLACE_MODEL* model = model_get(editor, meshes[i].mesh);
            if (!model->has_box) continue;
            const Matrice4 to_model = Matrice4_inverse(worlds[i].matrix);
            const RAY inside = {Vector3_transform(ray.origin, to_model), direction_to(ray.way, &to_model)};
            Vector3 side;
            f32 hit = box_hit(&inside, &model->box, &side);
            if (!(hit >= 0.0f && hit < nearest)) continue;  // also what has no size
            Vector3 normal;
            yname slot = YNAME_NONE;
            if (asset_id_equal(model->id, SCENE_BOX_MESH)) {
                if (hit == 0.0f) continue;  // the camera is in it
                // As a plane, so that it is right for boxes that are longer than wide.
                normal = (Vector3){{{Vector3_dot(side, (Vector3){{{to_model.data[0], to_model.data[1], to_model.data[2]}}}), Vector3_dot(side, (Vector3){{{to_model.data[4], to_model.data[5], to_model.data[6]}}}),
                                     Vector3_dot(side, (Vector3){{{to_model.data[8], to_model.data[9], to_model.data[10]}}})}}};
            } else {
                Vector3 triangle[3];
                triangles_load(model);
                hit = triangles_hit(model, &inside, nearest, triangle, &slot);
                if (hit <= 0.0f) continue;
                for (u32 corner = 0; corner < 3; ++corner) triangle[corner] = Vector3_transform(triangle[corner], worlds[i].matrix);
                normal = Vector3_cross(Vector3_sub(triangle[1], triangle[0]), Vector3_sub(triangle[2], triangle[0]));
            }
            if (Vector3_length_squared(normal) > 0.0f) normal = Vector3_normalized(normal);
            else normal = Vector3_up();
            if (Vector3_dot(normal, ray.way) > 0.0f) normal = Vector3_multiply_scalar(normal, -1.0f);
            nearest = hit;
            place.normal = normal;
            place.entity = query.entities[i];
            place.slot = slot;
        }
    }
    if (nearest == INFINITY) {
        // The ground, if it isn't almost at the horizon.
        const f32 ground = yabs(ray.way.y) > 1e-4f ? -ray.origin.y / ray.way.y : -1.0f;
        const f32 farthest = YMAX(200.0f, yabs(ray.origin.y) * 20.0f);
        nearest = ground > 0.0f && ground < farthest ? ground : YMAX(editor->viewport.distance, 1.0f);
    }
    place.position = Vector3_add(ray.origin, Vector3_multiply_scalar(ray.way, nearest));
    place.room = nearest;
    const f32 step = editor->gizmo.snap_move;
    if (snaps && step > 0.0f) {
        // Along the surface, but not into it.
        u32 upright = 0;
        for (u32 axis = 1; axis < 3; ++axis) if (yabs(place.normal.elements[axis]) > yabs(place.normal.elements[upright])) upright = axis;
        for (u32 axis = 0; axis < 3; ++axis) if (axis != upright) place.position.elements[axis] = floorf(place.position.elements[axis] / step + 0.5f) * step;
    }
    return place;
}

Vector3 editor_place_stand(const EDITOR_PLACE* place, const Extents3D* box) {
    f32 depth = 0.0f;
    for (u32 i = 0; i < 8; ++i) {
        const Vector3 corner = {{{i & 1u ? box->max.x : box->min.x, i & 2u ? box->max.y : box->min.y, i & 4u ? box->max.z : box->min.z}}};
        depth = YMAX(depth, -Vector3_dot(corner, place->normal));
    }
    // At a wall, something that is larger than the room before it would be behind the camera.
    if (yabs(place->normal.y) < 0.7f && depth > place->room) depth = 0.0f;
    return Vector3_add(place->position, Vector3_multiply_scalar(place->normal, depth));
}

yname editor_place_slot(EDITOR* editor, const EDITOR_PLACE* place) {
    const MESH_INSTANCE_COMP* mesh = yworld_get(editor->edit.tree->world, place->entity, editor->edit.tree->mesh_instance);
    const EDIT_MATERIAL_SLOT* slots;
    return mesh && edit_materials_slots(&editor->edit, mesh->mesh, &slots) > 1 ? place->slot : YNAME_NONE;
}
#endif  // YUI_YWMAA
