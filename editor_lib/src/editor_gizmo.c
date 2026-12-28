#include "editor_gizmo.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <renderer/debug_lines.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// UI units.
#define SIZE 88.0f
#define GRAB_DISTANCE 8.0f
// Parts of the size.
#define PLANE_START 0.26f
#define PLANE_END 0.46f
#define VIEW_RING 1.18f

#define RING_SEGMENTS 64
#define SMALLEST_SCALE 0.001f

//START View
EDITOR_VIEW editor_view_create(const Camera* camera, Vector2 size) {
    Camera copy = *camera;
    return (EDITOR_VIEW){
        .position = copy.position,
        .forward = camera_forward(&copy),
        .right = camera_right(&copy),
        .up = camera_up(&copy),
        .near_clip = copy.near_clip,
        .half_height = ytan(copy.fov * 0.5f),
        .size = size};
}

b8 editor_view_project(const EDITOR_VIEW* view, Vector3 world, Vector2* out_point) {
    const Vector3 way = Vector3_sub(world, view->position);
    const f32 depth = Vector3_dot(way, view->forward);
    if (depth < view->near_clip) return false;
    const f32 pixels = view->size.y * 0.5f / (depth * view->half_height);
    *out_point = (Vector2){{{view->size.x * 0.5f + Vector3_dot(way, view->right) * pixels, view->size.y * 0.5f - Vector3_dot(way, view->up) * pixels}}};
    return true;
}

Vector3 editor_view_ray(const EDITOR_VIEW* view, Vector2 point) {
    const f32 unit = view->half_height * 2.0f / view->size.y;
    const Vector3 sideways = Vector3_multiply_scalar(view->right, (point.x - view->size.x * 0.5f) * unit);
    const Vector3 upwards = Vector3_multiply_scalar(view->up, (view->size.y * 0.5f - point.y) * unit);
    return Vector3_normalized(Vector3_add(view->forward, Vector3_add(sideways, upwards)));
}

f32 editor_view_length(const EDITOR_VIEW* view, Vector3 world, f32 pixels) {
    const f32 depth = Vector3_dot(Vector3_sub(world, view->position), view->forward);
    return YMAX(depth, view->near_clip) * view->half_height * 2.0f * pixels / view->size.y;
}

static Vector3 along(Vector3 from, Vector3 direction, f32 distance) {
    return Vector3_add(from, Vector3_multiply_scalar(direction, distance));
}

// False if the ray doesn't meet the plane in front of the camera.
static b8 plane_hit(const EDITOR_VIEW* view, Vector2 pointer, Vector3 point, Vector3 normal, Vector3* out_hit) {
    const Vector3 ray = editor_view_ray(view, pointer);
    const f32 towards = Vector3_dot(ray, normal);
    if (yabs(towards) < 1e-4f) return false;
    const f32 distance = Vector3_dot(Vector3_sub(point, view->position), normal) / towards;
    if (distance <= 0.0f) return false;
    *out_hit = along(view->position, ray, distance);
    return true;
}

// How far along a line the point is that is nearest to what the pointer shows.
static b8 axis_hit(const EDITOR_VIEW* view, Vector2 pointer, Vector3 point, Vector3 axis, f32* out_distance) {
    const Vector3 ray = editor_view_ray(view, pointer);
    const f32 both = Vector3_dot(ray, axis);
    const f32 denominator = 1.0f - both * both;
    if (denominator < 1e-4f) return false;
    const Vector3 way = Vector3_sub(view->position, point);
    const f32 on_axis = Vector3_dot(axis, way), on_ray = Vector3_dot(ray, way);
    if (both * on_axis - on_ray < 0.0f) return false;  // it would be behind the camera
    *out_distance = (on_axis - both * on_ray) / denominator;
    return true;
}

static f32 distance_to_segment(Vector2 p, Vector2 a, Vector2 b) {
    const f32 x = b.x - a.x, y = b.y - a.y, length = x * x + y * y;
    f32 t = length > 0.0f ? ((p.x - a.x) * x + (p.y - a.y) * y) / length : 0.0f;
    t = YCLAMP(t, 0.0f, 1.0f);
    const f32 dx = p.x - (a.x + x * t), dy = p.y - (a.y + y * t);
    return ysqrt(dx * dx + dy * dy);
}
//END View

//START Selection
static Vector3 matrix_row(const Matrice4* matrix, u32 row) {
    return (Vector3){{{matrix->data[row * 4], matrix->data[row * 4 + 1], matrix->data[row * 4 + 2]}}};
}

// A position is the last row, so directions don't get it.
static Vector3 direction_transform(Vector3 v, const Matrice4* matrix) {
    return along(along(Vector3_multiply_scalar(matrix_row(matrix, 0), v.x), matrix_row(matrix, 1), v.y), matrix_row(matrix, 2), v.z);
}

static b8 has_selected_parent(const EDITOR* editor, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = editor->edit.tree;
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    while (links && entity_handle_is_valid(links->parent)) {
        if (edit_selection_contains(&editor->edit, links->parent)) return true;
        links = yworld_get(tree->world, links->parent, tree->hierarchy);
    }
    return false;
}

static b8 point_get(const EDITOR* editor, EDITOR_POINT* out_point) {
    return editor_point_get(editor, &editor->gizmo.point, out_point);
}

static E_EDITOR_TOOL tool_get(const EDITOR* editor) {
    EDITOR_POINT point;
    return point_get(editor, &point) ? EDITOR_TOOL_MOVE : editor->gizmo.tool;
}

void editor_gizmo_point_leave(EDITOR_GIZMO* gizmo) {
    gizmo->point = (EDITOR_POINT_ID){0};
}

// Where the handles are. False if nothing is selected that has a place.
static b8 place_get(const EDITOR* editor, Vector3* out_pivot, Vector3 out_axes[3]) {
    const SCENE_TREE* tree = editor->edit.tree;
    out_axes[0] = (Vector3){{{1, 0, 0}}};
    out_axes[1] = (Vector3){{{0, 1, 0}}};
    out_axes[2] = (Vector3){{{0, 0, 1}}};
    if (!tree) return false;
    Vector3 sum = Vector3_zero();
    u32 count = 0;
    for (u32 i = 0; i < editor->edit.selection.count; ++i) {
        const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, editor->edit.selection.entities[i], tree->world_transform);
        if (!world || !yworld_has(tree->world, editor->edit.selection.entities[i], tree->transform)) continue;
        sum = Vector3_add(sum, matrix_row(&world->matrix, 3));
        ++count;
    }
    if (!count) return false;
    *out_pivot = Vector3_multiply_scalar(sum, 1.0f / (f32)count);
    EDITOR_POINT point;
    const b8 is_point = point_get(editor, &point);
    if (is_point) *out_pivot = point.world;
    // Sizes are always along an entity's own axes.
    const b8 is_local = editor->gizmo.is_quick ? editor->gizmo.is_quick_local : editor->gizmo.is_local;
    if (!is_local && (is_point || editor->gizmo.tool != EDITOR_TOOL_SCALE)) return true;
    const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, editor->edit.selection.primary, tree->world_transform);
    for (u32 i = 0; world && i < 3; ++i) {
        const Vector3 row = matrix_row(&world->matrix, i);
        if (Vector3_length_squared(row) > 1e-12f) out_axes[i] = Vector3_normalized(row);
    }
    return true;
}

static b8 items_collect(EDITOR* editor) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    const SCENE_TREE* tree = editor->edit.tree;
    if (editor->edit.selection.count > gizmo->item_capacity) {
        if (gizmo->items) yfree(gizmo->items);
        gizmo->item_capacity = YMAX(editor->edit.selection.count, 16u);
        gizmo->items = yallocate_aligned(sizeof(EDITOR_GIZMO_ITEM) * gizmo->item_capacity, 16, MEMORY_TAG_GAME);
        if (!gizmo->items) gizmo->item_capacity = 0;
    }
    gizmo->item_count = 0;
    for (u32 i = 0; i < editor->edit.selection.count && gizmo->items; ++i) {
        const ENTITY_HANDLE entity = editor->edit.selection.entities[i];
        const TRANSFORM_COMP* transform = yworld_get(tree->world, entity, tree->transform);
        const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, entity, tree->world_transform);
        // It moves with its parent.
        if (!transform || !world || has_selected_parent(editor, entity)) continue;
        EDITOR_GIZMO_ITEM* item = &gizmo->items[gizmo->item_count++];
        *item = (EDITOR_GIZMO_ITEM){.entity = entity, .start = *transform, .world = matrix_row(&world->matrix, 3), .to_parent = Matrice4_identity()};
        const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
        const WORLD_TRANSFORM_COMP* parent = links && entity_handle_is_valid(links->parent) ? yworld_get(tree->world, links->parent, tree->world_transform) : 0;
        if (parent) item->to_parent = Matrice4_inverse(parent->matrix);
    }
    EDITOR_POINT point;
    if (gizmo->item_count == 1 && point_get(editor, &point)) {
        gizmo->point_start = point.value;
        gizmo->items[0].to_parent = Matrice4_inverse(point.space);
    }
    return gizmo->item_count > 0;
}
//END Selection

//START Changing entities
static void property_set(EDITOR* editor, const EDITOR_GIZMO_ITEM* item, const char* name, const void* value) {
    scene_undo_property_set(editor->edit.undo, item->entity, editor->edit.tree->transform, yname_hash(name), value);
}

static void items_place(EDITOR* editor, const EDITOR_GIZMO_ITEM* item, Vector3 distance) {
    const Vector3 position = Vector3_add(item->start.position, direction_transform(distance, &item->to_parent));
    property_set(editor, item, "position", &position);
}

static void items_move(EDITOR* editor, Vector3 distance) {
    EDITOR_POINT point;
    if (editor->gizmo.item_count == 1 && point_get(editor, &point)) {
        editor_point_set(editor, &point.id, Vector3_add(editor->gizmo.point_start, direction_transform(distance, &editor->gizmo.items[0].to_parent)));
        return;
    }
    for (u32 i = 0; i < editor->gizmo.item_count; ++i) items_place(editor, &editor->gizmo.items[i], distance);
}

static void items_rotate(EDITOR* editor, Vector3 axis, f32 angle) {
    const EDITOR_GIZMO* gizmo = &editor->gizmo;
    const Matrice4 turn = Quaternion_to_Matrice4(Quaternion_from_axis_angle(axis, angle, true));
    for (u32 i = 0; i < gizmo->item_count; ++i) {
        const EDITOR_GIZMO_ITEM* item = &gizmo->items[i];
        const Vector3 way = Vector3_sub(item->world, gizmo->pivot);
        items_place(editor, item, Vector3_sub(direction_transform(way, &turn), way));
        // The same turn, as its parent sees it. A mirrored parent sees it the other way round.
        const Matrice4* m = &item->to_parent;
        const Vector3 parent_axis = direction_transform(axis, m);
        if (Vector3_length_squared(parent_axis) < 1e-20f) continue;
        const b8 is_mirrored = Vector3_dot(Vector3_cross(matrix_row(m, 0), matrix_row(m, 1)), matrix_row(m, 2)) < 0.0f;
        const Quaternion local = Quaternion_from_axis_angle(Vector3_normalized(parent_axis), is_mirrored ? -angle : angle, true);
        const Quaternion rotation = angle == 0.0f ? item->start.rotation : Quaternion_normalize(Quaternion_multiply(local, item->start.rotation));
        property_set(editor, item, "rotation", &rotation);
    }
}

static void items_scale(EDITOR* editor, Vector3 factors) {
    const EDITOR_GIZMO* gizmo = &editor->gizmo;
    for (u32 i = 0; i < gizmo->item_count; ++i) {
        const EDITOR_GIZMO_ITEM* item = &gizmo->items[i];
        const Vector3 way = Vector3_sub(item->world, gizmo->pivot);
        Vector3 distance = Vector3_zero();
        for (u32 axis = 0; axis < 3; ++axis) distance = along(distance, gizmo->axes[axis], Vector3_dot(way, gizmo->axes[axis]) * (factors.elements[axis] - 1.0f));
        if (gizmo->item_count > 1) items_place(editor, item, distance);
        const Vector3 scale = Vector3_multiply(item->start.scale, factors);
        property_set(editor, item, "scale", &scale);
    }
}
//END Changing entities

void editor_gizmo_init(EDITOR_GIZMO* gizmo) {
    *gizmo = (EDITOR_GIZMO){.tool = EDITOR_TOOL_MOVE, .snap_move = 0.5f, .snap_degrees = 15.0f, .snap_scale = 0.1f};
}

void editor_gizmo_destroy(EDITOR_GIZMO* gizmo) {
    if (gizmo->items) yfree(gizmo->items);
    *gizmo = (EDITOR_GIZMO){0};
}

//START Finding the handle
static b8 axis_is_visible(const EDITOR_VIEW* view, Vector3 pivot, Vector3 axis) {
    return yabs(Vector3_dot(Vector3_normalized(Vector3_sub(pivot, view->position)), axis)) < 0.985f;
}

static b8 plane_is_visible(const EDITOR_VIEW* view, Vector3 pivot, Vector3 normal) {
    return yabs(Vector3_dot(Vector3_normalized(Vector3_sub(pivot, view->position)), normal)) > 0.12f;
}

static void plane_corners(Vector3 pivot, Vector3 a, Vector3 b, f32 size, Vector3 out_corners[4]) {
    const f32 start = size * PLANE_START, end = size * PLANE_END;
    out_corners[0] = along(along(pivot, a, start), b, start);
    out_corners[1] = along(along(pivot, a, end), b, start);
    out_corners[2] = along(along(pivot, a, end), b, end);
    out_corners[3] = along(along(pivot, a, start), b, end);
}

static b8 is_in_quad(const EDITOR_VIEW* view, Vector2 pointer, const Vector3 corners[4]) {
    Vector2 points[4];
    for (u32 i = 0; i < 4; ++i) if (!editor_view_project(view, corners[i], &points[i])) return false;
    u32 left = 0;
    for (u32 i = 0; i < 4; ++i) {
        const Vector2 a = points[i], b = points[(i + 1) % 4];
        left += (b.x - a.x) * (pointer.y - a.y) - (b.y - a.y) * (pointer.x - a.x) > 0.0f;
    }
    return left == 0 || left == 4;
}

static void ring_sides(Vector3 axis, Vector3* out_a, Vector3* out_b) {
    *out_a = Vector3_normalized(Vector3_cross(axis, yabs(axis.y) < 0.9f ? Vector3_up() : Vector3_right()));
    *out_b = Vector3_cross(axis, *out_a);
}

static Vector3 ring_point(Vector3 center, Vector3 a, Vector3 b, f32 radius, u32 i) {
    const f32 angle = Y_2PI * (f32)i / (f32)RING_SEGMENTS;
    return along(along(center, a, ycos(angle) * radius), b, ysin(angle) * radius);
}

// The far side of a ring is only a hint, so that the near one can be told from it.
static b8 ring_is_near(const EDITOR_VIEW* view, Vector3 pivot, Vector3 point) {
    return Vector3_dot(Vector3_sub(point, pivot), Vector3_sub(view->position, pivot)) >= 0.0f;
}

static f32 ring_distance(const EDITOR_VIEW* view, Vector2 pointer, Vector3 pivot, Vector3 axis, f32 radius, b8 is_whole) {
    Vector3 a, b;
    ring_sides(axis, &a, &b);
    f32 nearest = Y_INFINITY;
    for (u32 i = 0; i < RING_SEGMENTS; ++i) {
        const Vector3 from = ring_point(pivot, a, b, radius, i), to = ring_point(pivot, a, b, radius, i + 1);
        Vector2 p, q;
        if ((!is_whole && !ring_is_near(view, pivot, from)) || !editor_view_project(view, from, &p) || !editor_view_project(view, to, &q)) continue;
        nearest = YMIN(nearest, distance_to_segment(pointer, p, q));
    }
    return nearest;
}

static E_GIZMO_HANDLE handle_find(const EDITOR* editor, const EDITOR_VIEW* view, Vector2 pointer, f32 ui_scale, Vector3 pivot, const Vector3 axes[3]) {
    const E_EDITOR_TOOL tool = tool_get(editor);
    Vector2 center;
    if (!editor_view_project(view, pivot, &center)) return GIZMO_HANDLE_NONE;
    const f32 size = editor_view_length(view, pivot, SIZE * ui_scale);
    f32 nearest = GRAB_DISTANCE * ui_scale;
    E_GIZMO_HANDLE found = GIZMO_HANDLE_NONE;
    if (tool == EDITOR_TOOL_ROTATE) {
        for (u32 i = 0; i < 3; ++i) {
            const f32 distance = ring_distance(view, pointer, pivot, axes[i], size, false);
            if (distance >= nearest) continue;
            nearest = distance;
            found = (E_GIZMO_HANDLE)(GIZMO_HANDLE_X + i);
        }
        if (found) return found;
        const Vector3 to_camera = Vector3_normalized(Vector3_sub(view->position, pivot));
        return ring_distance(view, pointer, pivot, to_camera, size * VIEW_RING, true) < nearest ? GIZMO_HANDLE_ALL : GIZMO_HANDLE_NONE;
    }
    if (distance_to_segment(pointer, center, center) < nearest) return GIZMO_HANDLE_ALL;
    for (u32 i = 0; i < 3 && tool == EDITOR_TOOL_MOVE; ++i) {
        Vector3 corners[4];
        plane_corners(pivot, axes[(i + 1) % 3], axes[(i + 2) % 3], size, corners);
        if (plane_is_visible(view, pivot, axes[i]) && is_in_quad(view, pointer, corners)) return (E_GIZMO_HANDLE)(GIZMO_HANDLE_YZ + i);
    }
    for (u32 i = 0; i < 3; ++i) {
        Vector2 end;
        if (!axis_is_visible(view, pivot, axes[i]) || !editor_view_project(view, along(pivot, axes[i], size), &end)) continue;
        const f32 distance = distance_to_segment(pointer, center, end);
        if (distance >= nearest) continue;
        nearest = distance;
        found = (E_GIZMO_HANDLE)(GIZMO_HANDLE_X + i);
    }
    return found;
}
//END Finding the handle

//START Dragging
static Vector3 turn_axis_get(const EDITOR_GIZMO* gizmo, const EDITOR_VIEW* view) {
    return gizmo->dragged == GIZMO_HANDLE_ALL ? Vector3_normalized(Vector3_sub(view->position, gizmo->pivot)) : gizmo->axes[gizmo->dragged - GIZMO_HANDLE_X];
}

static Vector3 plane_normal_get(const EDITOR_GIZMO* gizmo, const EDITOR_VIEW* view) {
    return gizmo->dragged == GIZMO_HANDLE_ALL ? view->forward : gizmo->axes[gizmo->dragged - GIZMO_HANDLE_YZ];
}

static b8 is_axis(E_GIZMO_HANDLE handle) {
    return handle >= GIZMO_HANDLE_X && handle <= GIZMO_HANDLE_Z;
}

static f32 ring_angle(const EDITOR_GIZMO* gizmo, Vector3 axis, Vector3 point) {
    Vector3 a, b;
    ring_sides(axis, &a, &b);
    const Vector3 way = Vector3_sub(point, gizmo->pivot);
    return yatan2(Vector3_dot(way, b), Vector3_dot(way, a));
}

// False if it can't be dragged from here, such as an axis that points at the camera.
static b8 drag_begin(EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input, E_GIZMO_HANDLE handle) {
    static const char* const labels[EDITOR_TOOL_COUNT] = {"", "Move", "Rotate", "Scale"};
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (!editor->edit.undo || !place_get(editor, &gizmo->pivot, gizmo->axes) || !items_collect(editor)) return false;
    const E_EDITOR_TOOL tool = tool_get(editor);
    gizmo->pivot_now = gizmo->pivot;
    gizmo->start_pointer = input->pointer;
    gizmo->dragged = handle;
    gizmo->text[0] = 0;
    b8 is_possible = true;
    if (tool == EDITOR_TOOL_ROTATE) {
        const Vector3 axis = turn_axis_get(gizmo, view), to_camera = Vector3_normalized(Vector3_sub(view->position, gizmo->pivot));
        gizmo->angle = 0.0f;
        gizmo->is_edge_on = yabs(Vector3_dot(axis, to_camera)) < 0.2f;
        if (gizmo->is_edge_on) {
            // From the point of the ring that faces the camera, the way it moves on the screen.
            const Vector3 ahead = Vector3_cross(axis, to_camera);
            Vector2 from, to;
            const f32 size = editor_view_length(view, gizmo->pivot, SIZE * input->ui_scale);
            is_possible = editor_view_project(view, gizmo->pivot, &from) && editor_view_project(view, along(gizmo->pivot, Vector3_normalized(ahead), size), &to);
            const f32 x = to.x - from.x, y = to.y - from.y, length = is_possible ? ysqrt(x * x + y * y) : 0.0f;
            is_possible = is_possible && length > 1.0f;
            if (is_possible) gizmo->edge_direction = (Vector2){{{x / length, y / length}}};
            gizmo->edge_radius = SIZE * input->ui_scale;
        } else {
            Vector3 point;
            is_possible = plane_hit(view, input->pointer, gizmo->pivot, axis, &point);
            if (is_possible) gizmo->last_angle = ring_angle(gizmo, axis, point);
        }
    } else if (is_axis(handle)) {
        is_possible = axis_hit(view, input->pointer, gizmo->pivot, gizmo->axes[handle - GIZMO_HANDLE_X], &gizmo->start_distance);
        if (tool == EDITOR_TOOL_SCALE) is_possible = is_possible && yabs(gizmo->start_distance) > 1e-6f;
    } else if (tool == EDITOR_TOOL_MOVE) {
        is_possible = plane_hit(view, input->pointer, gizmo->pivot, plane_normal_get(gizmo, view), &gizmo->start_point);
    }
    if (is_possible) {
        // What is typed or dragged in the Inspector is a step of its own.
        panel_inspector_edit_finish(&editor->edit, &editor->inspector_panel);
        EDITOR_POINT point;
        is_possible = yundo_group_begin(editor->edit.journal, point_get(editor, &point) ? "Move Point" : labels[tool]);
    }
    if (!is_possible) gizmo->dragged = GIZMO_HANDLE_NONE;
    return is_possible;
}

static void distance_text(EDITOR_GIZMO* gizmo, Vector3 distance) {
    // No "-0.00".
    for (u32 i = 0; i < 3; ++i) distance.elements[i] = yabs(distance.elements[i]) < 0.005f ? 0.0f : distance.elements[i];
    string_format(gizmo->text, "%.2f, %.2f, %.2f", distance.x, distance.y, distance.z);
}

static f32 snap(f32 value, f32 step) {
    return step > 0.0f ? floorf(value / step + 0.5f) * step : value;
}

static void drag_move(EDITOR* editor, const EDITOR_VIEW* view, Vector2 pointer, b8 snaps) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    Vector3 distance = Vector3_zero();
    if (is_axis(gizmo->dragged)) {
        const Vector3 axis = gizmo->axes[gizmo->dragged - GIZMO_HANDLE_X];
        f32 now;
        if (!axis_hit(view, pointer, gizmo->pivot, axis, &now)) return;
        now -= gizmo->start_distance;
        distance = Vector3_multiply_scalar(axis, snaps ? snap(now, gizmo->snap_move) : now);
    } else {
        Vector3 point;
        if (!plane_hit(view, pointer, gizmo->pivot, plane_normal_get(gizmo, view), &point)) return;
        distance = Vector3_sub(point, gizmo->start_point);
        if (snaps) {
            const Vector3 whole = distance;
            distance = Vector3_zero();
            for (u32 i = 0; i < 3; ++i) distance = along(distance, gizmo->axes[i], snap(Vector3_dot(whole, gizmo->axes[i]), gizmo->snap_move));
        }
    }
    gizmo->pivot_now = Vector3_add(gizmo->pivot, distance);
    items_move(editor, distance);
    EDITOR_POINT moved;
    // Of a point, what it is now: that is the number in the Inspector.
    distance_text(gizmo, point_get(editor, &moved) ? moved.value : distance);
}

static void drag_rotate(EDITOR* editor, const EDITOR_VIEW* view, Vector2 pointer, b8 snaps) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    const Vector3 axis = turn_axis_get(gizmo, view);
    if (gizmo->is_edge_on) {
        const f32 x = pointer.x - gizmo->start_pointer.x, y = pointer.y - gizmo->start_pointer.y;
        gizmo->angle = (x * gizmo->edge_direction.x + y * gizmo->edge_direction.y) / gizmo->edge_radius;
    } else {
        Vector3 point;
        if (!plane_hit(view, pointer, gizmo->pivot, axis, &point)) return;
        // Added up, so that it can go around more than once.
        const f32 now = ring_angle(gizmo, axis, point);
        f32 step = now - gizmo->last_angle;
        if (step > Y_PI) step -= Y_2PI;
        else if (step < -Y_PI) step += Y_2PI;
        gizmo->last_angle = now;
        gizmo->angle += step;
    }
    const f32 angle = snaps ? snap(gizmo->angle, deg_to_rad(gizmo->snap_degrees)) : gizmo->angle;
    items_rotate(editor, axis, angle);
    string_format(gizmo->text, "%.1f\xC2\xB0", rad_to_deg(angle));
}

static void drag_scale(EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input, b8 snaps) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    f32 factor;
    if (is_axis(gizmo->dragged)) {
        if (!axis_hit(view, input->pointer, gizmo->pivot, gizmo->axes[gizmo->dragged - GIZMO_HANDLE_X], &factor)) return;
        factor /= gizmo->start_distance;
    } else {
        factor = 1.0f + (input->pointer.x - gizmo->start_pointer.x - (input->pointer.y - gizmo->start_pointer.y)) / (SIZE * input->ui_scale);
    }
    if (snaps) factor = snap(factor, gizmo->snap_scale);
    // At 0 the entity would be flat, and nothing could make it larger again.
    factor = YMAX(factor, SMALLEST_SCALE);
    Vector3 factors = {{{factor, factor, factor}}};
    for (u32 i = 0; i < 3 && is_axis(gizmo->dragged); ++i) if (i != (u32)(gizmo->dragged - GIZMO_HANDLE_X)) factors.elements[i] = 1.0f;
    items_scale(editor, factors);
    string_format(gizmo->text, "\xC3\x97 %.2f", factor);
}

static void drag_end(EDITOR* editor, b8 is_kept) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    YUNDO* journal = editor->edit.journal;
    gizmo->dragged = GIZMO_HANDLE_NONE;
    gizmo->text[0] = 0;
    if (gizmo->is_quick) gizmo->tool = gizmo->tool_before;
    gizmo->is_quick = false;
    if (journal && yundo_is_in_group(journal)) {
        if (is_kept) yundo_group_end(journal);
        else yundo_group_cancel(journal);
    }
    if (gizmo->is_in_step && journal && yundo_is_in_group(journal)) yundo_group_end(journal);
    gizmo->is_in_step = false;
    engine_request_redraw();
}

void editor_gizmo_finish(EDITOR* editor) {
    if (editor_gizmo_is_dragging(&editor->gizmo)) drag_end(editor, true);
}

//START Quick actions
b8 editor_gizmo_quick_begin(EDITOR* editor, const EDITOR_VIEW* view, E_EDITOR_TOOL tool, Vector2 pointer, b8 is_in_step) {
    static const char* const labels[EDITOR_TOOL_COUNT] = {"", "Move", "Rotate", "Scale"};
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (gizmo->is_quick) {
        // It starts again from where the entities were, and stays in the same step.
        if (gizmo->tool == tool) return true;
        is_in_step = gizmo->is_in_step;
        gizmo->is_in_step = false;
        pointer = gizmo->quick_last;
        drag_end(editor, false);
        if (editor->edit.is_document) scene_tree_update(editor->edit.tree);
    }
    b8 is_possible = editor->edit.undo && tool != EDITOR_TOOL_SELECT && !editor_gizmo_is_dragging(gizmo);
    if (tool != EDITOR_TOOL_MOVE || is_in_step) editor_gizmo_point_leave(gizmo);  // a point has no size, and a copy is an entity
    const E_EDITOR_TOOL tool_before = gizmo->tool;
    if (is_possible) {
        gizmo->tool = tool;
        gizmo->is_quick = true;
        for (u32 i = 0; i < 2 && is_possible; ++i) {
            gizmo->is_quick_local = i != 0;
            is_possible = place_get(editor, &gizmo->pivot, gizmo->quick_axes[i]);
        }
        is_possible = is_possible && editor_view_project(view, gizmo->pivot, &gizmo->quick_center) && items_collect(editor);
        if (is_possible) {
            panel_inspector_edit_finish(&editor->edit, &editor->inspector_panel);
            is_possible = yundo_group_begin(editor->edit.journal, labels[tool]);
        }
    }
    if (!is_possible) {
        gizmo->tool = tool_before;
        gizmo->is_quick = false;
        if (is_in_step) yundo_group_end(editor->edit.journal);
        return false;
    }
    gizmo->tool_before = tool_before;
    gizmo->is_in_step = is_in_step;
    gizmo->is_quick_local = gizmo->is_local;
    memcpy(gizmo->axes, gizmo->quick_axes[gizmo->is_quick_local], sizeof(gizmo->axes));
    gizmo->dragged = GIZMO_HANDLE_ALL;
    gizmo->pivot_now = gizmo->pivot;
    gizmo->start_pointer = gizmo->quick_last = pointer;
    gizmo->quick_way = (Vector2){0};
    // As if the pivot itself had been taken.
    gizmo->start_point = gizmo->pivot;
    gizmo->start_distance = 0.0f;
    gizmo->last_angle = yatan2(pointer.y - gizmo->quick_center.y, pointer.x - gizmo->quick_center.x);
    gizmo->angle = 0.0f;
    gizmo->typed[0] = 0;
    engine_request_redraw();
    return true;
}

void editor_gizmo_quick_axis(EDITOR* editor, E_GIZMO_HANDLE handle) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (!gizmo->is_quick || handle == GIZMO_HANDLE_NONE) return;
    // Something turns around an axis, not in a plane without it.
    if (gizmo->tool == EDITOR_TOOL_ROTATE && handle >= GIZMO_HANDLE_YZ && handle <= GIZMO_HANDLE_XY) handle = (E_GIZMO_HANDLE)(handle - 3);
    if (gizmo->dragged != handle) {
        gizmo->dragged = handle;
        gizmo->is_quick_local = gizmo->is_local;
    } else if (gizmo->tool != EDITOR_TOOL_SCALE && gizmo->is_quick_local == gizmo->is_local) {
        gizmo->is_quick_local = !gizmo->is_local;
    } else {
        gizmo->dragged = GIZMO_HANDLE_ALL;
        gizmo->is_quick_local = gizmo->is_local;
    }
    memcpy(gizmo->axes, gizmo->quick_axes[gizmo->is_quick_local], sizeof(gizmo->axes));
    engine_request_redraw();
}

void editor_gizmo_quick_type(EDITOR* editor, u32 codepoint) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (!gizmo->is_quick) return;
    char* typed = gizmo->typed;
    const u64 length = strlen(typed);
    if (codepoint == '\b') {
        if (length) typed[length - 1] = 0;
    } else if (codepoint == '-') {
        if (typed[0] == '-') memmove(typed, typed + 1, length);
        else if (length + 1 < sizeof(gizmo->typed)) {
            memmove(typed + 1, typed, length + 1);
            typed[0] = '-';
        }
    } else if (length + 1 < sizeof(gizmo->typed)) {
        if (codepoint == ',') codepoint = '.';
        if ((codepoint < '0' || codepoint > '9') && (codepoint != '.' || strchr(typed, '.'))) return;
        typed[length] = (char)codepoint;
        typed[length + 1] = 0;
    }
    engine_request_redraw();
}

// False as long as there is no digit.
static b8 typed_get(const EDITOR_GIZMO* gizmo, f32* out_number) {
    if (!strpbrk(gizmo->typed, "0123456789")) return false;
    // Without strtof, which wants a comma in some languages.
    f64 number = 0.0, unit = 0.0;
    for (const char* c = gizmo->typed; *c; ++c) {
        if (*c == '.') unit = 1.0;
        if (*c < '0' || *c > '9') continue;
        number = number * 10.0 + (*c - '0');
        unit *= 10.0;
    }
    if (unit > 0.0) number /= unit;
    *out_number = (f32)(gizmo->typed[0] == '-' ? -number : number);
    return true;
}

static b8 is_plane(E_GIZMO_HANDLE handle) {
    return handle >= GIZMO_HANDLE_YZ && handle <= GIZMO_HANDLE_XY;
}

static void quick_update(EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    const f32 speed = input->is_slow ? 0.1f : 1.0f;
    gizmo->quick_way.x += (input->pointer.x - gizmo->quick_last.x) * speed;
    gizmo->quick_way.y += (input->pointer.y - gizmo->quick_last.y) * speed;
    gizmo->quick_last = input->pointer;
    f32 number;
    const b8 is_typed = typed_get(gizmo, &number), snaps = gizmo->is_snapping != input->inverts_snap;
    // From the pivot to the pointer, now and at the start.
    const f32 start_x = gizmo->start_pointer.x - gizmo->quick_center.x, start_y = gizmo->start_pointer.y - gizmo->quick_center.y;
    const f32 x = start_x + gizmo->quick_way.x, y = start_y + gizmo->quick_way.y;
    const u32 axis_index = is_axis(gizmo->dragged) ? gizmo->dragged - GIZMO_HANDLE_X : gizmo->dragged == GIZMO_HANDLE_YZ ? 1 : 0;
    if (gizmo->tool == EDITOR_TOOL_MOVE) {
        if (is_typed) {
            const Vector3 distance = Vector3_multiply_scalar(gizmo->axes[axis_index], number);
            gizmo->pivot_now = Vector3_add(gizmo->pivot, distance);
            items_move(editor, distance);
            distance_text(gizmo, distance);
        } else {
            drag_move(editor, view, (Vector2){{{gizmo->quick_center.x + gizmo->quick_way.x, gizmo->quick_center.y + gizmo->quick_way.y}}}, snaps);
        }
    } else if (gizmo->tool == EDITOR_TOOL_ROTATE) {
        if (x * x + y * y > 1.0f) {
            const f32 now = yatan2(y, x);
            f32 step = now - gizmo->last_angle;
            if (step > Y_PI) step -= Y_2PI;
            else if (step < -Y_PI) step += Y_2PI;
            gizmo->last_angle = now;
            gizmo->angle -= step;  // y goes down in the picture
        }
        const Vector3 axis = turn_axis_get(gizmo, view);
        const b8 is_from_behind = Vector3_dot(axis, Vector3_sub(view->position, gizmo->pivot)) < 0.0f;
        f32 angle = is_from_behind ? -gizmo->angle : gizmo->angle;
        if (snaps) angle = snap(angle, deg_to_rad(gizmo->snap_degrees));
        if (is_typed) angle = deg_to_rad(number);
        items_rotate(editor, axis, angle);
        string_format(gizmo->text, "%.1f\xC2\xB0", rad_to_deg(angle));
    } else {
        // Near the pivot, the smallest movement would be many times the size.
        const f32 start = ysqrt(start_x * start_x + start_y * start_y), least = 12.0f * input->ui_scale;
        f32 factor = 1.0f + (ysqrt(x * x + y * y) - start) / YMAX(start, least);
        if (snaps) factor = snap(factor, gizmo->snap_scale);
        if (is_typed) factor = number;
        // Not 0, and not mirrored.
        factor = YMAX(factor, SMALLEST_SCALE);
        Vector3 factors = {{{factor, factor, factor}}};
        for (u32 i = 0; i < 3; ++i) {
            if (is_axis(gizmo->dragged) ? i != axis_index : is_plane(gizmo->dragged) && i == (u32)(gizmo->dragged - GIZMO_HANDLE_YZ)) factors.elements[i] = 1.0f;
        }
        items_scale(editor, factors);
        string_format(gizmo->text, "\xC3\x97 %.2f", factor);
    }
    static const char* const names[] = {"", "X", "Y", "Z", "YZ", "ZX", "XY", ""};
    char value[sizeof(gizmo->text)];
    memcpy(value, gizmo->text, sizeof(value));
    const b8 is_own = gizmo->is_quick_local || gizmo->tool == EDITOR_TOOL_SCALE;
    snprintf(gizmo->text, sizeof(gizmo->text), "%s%s%s%.40s", names[gizmo->dragged], gizmo->dragged == GIZMO_HANDLE_ALL ? "" : is_own ? " local  " : "  ", gizmo->typed[0] ? "= " : "", value);
}
//END Quick actions

static b8 point_is_apart(const EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_POINT* point, f32 ui_scale) {
    const WORLD_TRANSFORM_COMP* world = yworld_get(editor->edit.tree->world, point->id.entity, editor->edit.tree->world_transform);
    Vector2 home, place;
    return !world || !editor_view_project(view, matrix_row(&world->matrix, 3), &home) || !editor_view_project(view, point->world, &place) || distance_to_segment(place, home, home) > GRAB_DISTANCE * 1.5f * ui_scale;
}

// The point under the pointer, or the entity's own place while a point has the gizmo. What has it now isn't looked for.
static b8 points_hover(EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    EDITOR_POINT points[EDITOR_POINTS_MAX], chosen;
    const u32 count = editor_points_find(editor, points);
    const b8 has_chosen = point_get(editor, &chosen);
    f32 nearest = GRAB_DISTANCE * input->ui_scale;
    Vector2 place;
    for (u32 i = 0; i < count; ++i) {
        if (has_chosen && editor_point_id_equals(&points[i].id, &chosen.id)) continue;
        // One that is where the gizmo is, such as the middle of a collider: the arrows are more important. The Inspector moves it.
        if (!point_is_apart(editor, view, &points[i], input->ui_scale)) continue;
        if (!editor_view_project(view, points[i].world, &place)) continue;
        const f32 distance = distance_to_segment(input->pointer, place, place);
        if (distance >= nearest) continue;
        nearest = distance;
        gizmo->hovered_point = points[i].id;
    }
    const WORLD_TRANSFORM_COMP* world = has_chosen ? yworld_get(editor->edit.tree->world, chosen.id.entity, editor->edit.tree->world_transform) : 0;
    if (!gizmo->hovered_point.component && world && editor_view_project(view, matrix_row(&world->matrix, 3), &place)) gizmo->is_home_hovered = distance_to_segment(input->pointer, place, place) < nearest;
    return gizmo->is_home_hovered || gizmo->hovered_point.component;
}

b8 editor_gizmo_update(EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (gizmo->waits_for_release) {
        gizmo->waits_for_release = input->is_down;
        return true;
    }
    if (editor_gizmo_is_dragging(gizmo)) {
        if (input->is_cancelled) {
            gizmo->waits_for_release = input->is_down;
            drag_end(editor, false);
            return true;
        }
        if (gizmo->is_quick) {
            quick_update(editor, view, input);
            if (input->is_confirmed) {
                gizmo->waits_for_release = input->is_down;
                drag_end(editor, true);
            }
            return true;
        }
        if (!input->is_down) {
            editor_gizmo_finish(editor);
            return true;
        }
        const b8 snaps = gizmo->is_snapping != input->inverts_snap;
        const E_EDITOR_TOOL tool = tool_get(editor);
        if (tool == EDITOR_TOOL_MOVE) drag_move(editor, view, input->pointer, snaps);
        else if (tool == EDITOR_TOOL_ROTATE) drag_rotate(editor, view, input->pointer, snaps);
        else drag_scale(editor, view, input, snaps);
        return true;
    }
    Vector3 pivot, axes[3];
    gizmo->hovered = GIZMO_HANDLE_NONE;
    gizmo->hovered_point = (EDITOR_POINT_ID){0};
    gizmo->is_home_hovered = false;
    if (!input->is_over || gizmo->tool == EDITOR_TOOL_SELECT || !place_get(editor, &pivot, axes)) return false;
    // While something else is dragged with the button down, the handles aren't for it.
    if (input->is_down && !input->is_pressed) return false;
    if (points_hover(editor, view, input)) {
        if (!input->is_pressed) return true;
        // It is taken right away, so one drag is enough.
        gizmo->point = gizmo->hovered_point;
        engine_request_redraw();
        if (gizmo->is_home_hovered) gizmo->waits_for_release = true;
        else drag_begin(editor, view, input, GIZMO_HANDLE_ALL);
        return true;
    }
    gizmo->hovered = handle_find(editor, view, input->pointer, input->ui_scale, pivot, axes);
    if (gizmo->hovered && input->is_pressed) drag_begin(editor, view, input, gizmo->hovered);
    return gizmo->hovered != GIZMO_HANDLE_NONE;
}

b8 editor_gizmo_nudge(EDITOR* editor, Vector3 distance) {
    if (!editor->edit.undo || editor_gizmo_is_dragging(&editor->gizmo) || !items_collect(editor)) return false;
    panel_inspector_edit_finish(&editor->edit, &editor->inspector_panel);
    const u64 key = 0x4E55444745ull ^ edit_entity_pack(editor->edit.selection.primary) * 0x9E3779B97F4A7C15ull ^ editor->edit.selection.count;
    if (!yundo_group_begin_joined(editor->edit.journal, "Move", key)) return false;
    items_move(editor, distance);
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return true;
}
//END Dragging

//START Drawing
static Vector4 handle_color(const EDITOR_GIZMO* gizmo, E_GIZMO_HANDLE handle, f32 alpha) {
    static const Vector4 colors[] = {{{{1, 1, 1, 1}}}, {{{0.93f, 0.22f, 0.30f, 1}}}, {{{0.45f, 0.80f, 0.12f, 1}}}, {{{0.20f, 0.52f, 0.98f, 1}}}};
    const E_GIZMO_HANDLE active = gizmo->dragged ? gizmo->dragged : gizmo->hovered;
    Vector4 color = active == handle ? (Vector4){{{1.0f, 0.85f, 0.2f, 1}}} : colors[handle <= GIZMO_HANDLE_Z ? handle : (handle == GIZMO_HANDLE_ALL ? 0 : handle - 3)];
    color.w = alpha;
    return color;
}

// Filled, whatever the direction: many lines from the tip to the edge of its foot.
static void cone_draw(Vector3 tip, Vector3 axis, f32 length, f32 radius, const DEBUG_LINE_STYLE* style) {
    Vector3 a, b;
    ring_sides(axis, &a, &b);
    const Vector3 foot = along(tip, axis, -length);
    for (u32 i = 0; i < RING_SEGMENTS; i += 4) debug_line(tip, ring_point(foot, a, b, radius, i), style);
}

// A square that faces the camera is a line as wide as it is long.
static void square_draw(const EDITOR_VIEW* view, Vector3 center, f32 pixels, Vector4 color) {
    const f32 half = editor_view_length(view, center, pixels) * 0.5f;
    debug_line(along(center, view->right, -half), along(center, view->right, half), &(DEBUG_LINE_STYLE){.color = color, .width = pixels, .overlay = true});
}

static void ring_draw(const EDITOR_VIEW* view, Vector3 pivot, Vector3 axis, f32 radius, b8 is_whole, Vector4 color, f32 width) {
    Vector3 a, b;
    ring_sides(axis, &a, &b);
    for (u32 i = 0; i < RING_SEGMENTS; ++i) {
        const Vector3 from = ring_point(pivot, a, b, radius, i), to = ring_point(pivot, a, b, radius, i + 1);
        Vector4 shade = color;
        if (!is_whole && !ring_is_near(view, pivot, from)) shade.w *= 0.2f;
        debug_line(from, to, &(DEBUG_LINE_STYLE){.color = shade, .width = width, .overlay = true});
    }
}

// The points of what is selected, with lines from the entity to each, or from one to the next in a list.
static void points_draw(const EDITOR* editor, const EDITOR_VIEW* view, f32 ui_scale) {
    const EDITOR_GIZMO* gizmo = &editor->gizmo;
    const SCENE_TREE* tree = editor->edit.tree;
    EDITOR_POINT points[EDITOR_POINTS_MAX], chosen;
    const u32 count = editor_points_find(editor, points);
    const b8 has_chosen = point_get(editor, &chosen);
    const WORLD_TRANSFORM_COMP* world = count ? yworld_get(tree->world, points[0].id.entity, tree->world_transform) : 0;
    if (!world) return;
    const Vector3 home = matrix_row(&world->matrix, 3);
    const Vector4 color = {{{0.25f, 0.9f, 0.95f, 1.0f}}}, hot = {{{1.0f, 0.85f, 0.2f, 1.0f}}};
    const DEBUG_LINE_STYLE line = {.color = {{{color.x, color.y, color.z, 0.6f}}}, .width = 1.5f * ui_scale, .overlay = true};
    for (u32 i = 0; i < count; ++i) {
        const b8 is_chosen = has_chosen && editor_point_id_equals(&points[i].id, &chosen.id);
        if (!is_chosen && !point_is_apart(editor, view, &points[i], ui_scale)) continue;
        debug_line(points[i].is_next ? points[i - 1].world : home, points[i].world, &line);
        const b8 is_hovered = editor_point_id_equals(&points[i].id, &gizmo->hovered_point);
        if (!is_chosen) square_draw(view, points[i].world, 11.0f * ui_scale, is_hovered ? hot : color);
    }
    if (has_chosen) square_draw(view, home, 9.0f * ui_scale, gizmo->is_home_hovered ? hot : color);
}

void editor_gizmo_draw(EDITOR* editor, const EDITOR_VIEW* view, f32 ui_scale) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    Vector3 pivot, axes[3];
    if (gizmo->tool == EDITOR_TOOL_SELECT || !place_get(editor, &pivot, axes)) return;
    if (gizmo->dragged) pivot = gizmo->pivot_now;
    points_draw(editor, view, ui_scale);
    const E_EDITOR_TOOL tool = tool_get(editor);
    // The axes that it is held to, from one side of the picture to the other.
    for (u32 i = 0; i < 3 && gizmo->is_quick; ++i) {
        const b8 is_used = is_axis(gizmo->dragged) ? i == (u32)(gizmo->dragged - GIZMO_HANDLE_X) : is_plane(gizmo->dragged) && i != (u32)(gizmo->dragged - GIZMO_HANDLE_YZ);
        if (!is_used) continue;
        static const Vector4 colors[3] = {{{{0.93f, 0.22f, 0.30f, 0.8f}}}, {{{0.45f, 0.80f, 0.12f, 0.8f}}}, {{{0.20f, 0.52f, 0.98f, 0.8f}}}};
        // Only as far as it is in front of the camera.
        const f32 length = editor_view_length(view, gizmo->pivot, view->size.x * 2.0f), towards = Vector3_dot(gizmo->axes[i], view->forward);
        const f32 depth = Vector3_dot(Vector3_sub(gizmo->pivot, view->position), view->forward) - view->near_clip * 2.0f;
        const f32 most = yabs(towards) > 1e-5f ? YMAX(depth, 0.0f) / yabs(towards) : length;
        const f32 back = towards > 0.0f ? YMIN(length, most) : length, ahead = towards < 0.0f ? YMIN(length, most) : length;
        debug_line(along(gizmo->pivot, gizmo->axes[i], -back), along(gizmo->pivot, gizmo->axes[i], ahead), &(DEBUG_LINE_STYLE){.color = colors[i], .width = 1.5f * ui_scale, .overlay = true});
    }
    Vector2 center;
    if (!editor_view_project(view, pivot, &center)) return;
    const f32 size = editor_view_length(view, pivot, SIZE * ui_scale), width = 3.0f * ui_scale;
    if (tool == EDITOR_TOOL_ROTATE) {
        for (u32 i = 0; i < 3; ++i) {
            const E_GIZMO_HANDLE handle = (E_GIZMO_HANDLE)(GIZMO_HANDLE_X + i);
            // Alone while it is dragged, so that the angle can be seen.
            if (!gizmo->dragged || gizmo->dragged == handle) ring_draw(view, pivot, axes[i], size, gizmo->dragged != 0, handle_color(gizmo, handle, 1.0f), width);
        }
        const Vector3 to_camera = Vector3_normalized(Vector3_sub(view->position, pivot));
        if (!gizmo->dragged || gizmo->dragged == GIZMO_HANDLE_ALL) ring_draw(view, pivot, to_camera, size * VIEW_RING, true, handle_color(gizmo, GIZMO_HANDLE_ALL, 0.6f), width * 0.7f);
        return;
    }
    const b8 moves = tool == EDITOR_TOOL_MOVE;
    for (u32 i = 0; i < 3 && moves; ++i) {
        const E_GIZMO_HANDLE handle = (E_GIZMO_HANDLE)(GIZMO_HANDLE_YZ + i);
        if (!plane_is_visible(view, pivot, axes[i])) continue;
        Vector3 corners[4];
        plane_corners(pivot, axes[(i + 1) % 3], axes[(i + 2) % 3], size, corners);
        const DEBUG_LINE_STYLE edge = {.color = handle_color(gizmo, handle, 0.95f), .width = 1.5f * ui_scale, .overlay = true};
        const DEBUG_LINE_STYLE fill = {.color = handle_color(gizmo, handle, 0.35f), .width = 3.0f * ui_scale, .overlay = true};
        for (u32 n = 1; n < 7; ++n) {
            const f32 t = (f32)n / 7.0f;
            debug_line(Vector3_add(corners[0], Vector3_multiply_scalar(Vector3_sub(corners[3], corners[0]), t)),
                       Vector3_add(corners[1], Vector3_multiply_scalar(Vector3_sub(corners[2], corners[1]), t)), &fill);
        }
        for (u32 n = 0; n < 4; ++n) debug_line(corners[n], corners[(n + 1) % 4], &edge);
    }
    for (u32 i = 0; i < 3; ++i) {
        if (!axis_is_visible(view, pivot, axes[i])) continue;
        const Vector4 color = handle_color(gizmo, (E_GIZMO_HANDLE)(GIZMO_HANDLE_X + i), 1.0f);
        const DEBUG_LINE_STYLE style = {.color = color, .width = width, .overlay = true};
        const Vector3 end = along(pivot, axes[i], size);
        debug_line(along(pivot, axes[i], size * 0.1f), along(end, axes[i], size * (moves ? -0.16f : -0.03f)), &style);
        if (moves) cone_draw(end, axes[i], size * 0.2f, size * 0.06f, &(DEBUG_LINE_STYLE){.color = color, .width = 2.0f * ui_scale, .overlay = true});
        else square_draw(view, end, 11.0f * ui_scale, color);
    }
    square_draw(view, pivot, 10.0f * ui_scale, handle_color(gizmo, GIZMO_HANDLE_ALL, 0.9f));
}
//END Drawing
#endif  // YUI_YWMAA
