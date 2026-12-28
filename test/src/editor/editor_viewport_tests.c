#ifdef YUI_YWMAA
#include "editor_viewport_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yname.h>
#include <editor_internal.h>
#include <panel_viewport_camera.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <renderer/camera_texture.h>
#include <renderer/debug_lines.h>
#include <scene/collider_lines.h>

#include <math.h>
#include <string.h>

typedef struct VIEW_HOST {
    EDITOR editor;
    SCENE_TREE* tree;
    ENTITY_HANDLE parent, child, other;
    EDITOR_VIEW view;
} VIEW_HOST;

static ENTITY_HANDLE spawn(VIEW_HOST* host, TRANSFORM_COMP place, ENTITY_HANDLE parent) {
    const ENTITY_HANDLE entity = yworld_spawn(host->tree->world, (COMPONENT_VALUE[]){{host->tree->transform, &place}, {host->tree->world_transform, 0}}, 2);
    if (entity_handle_is_valid(parent)) scene_tree_parent_set(host->tree, entity, parent);
    return entity;
}

static b8 host_begin(VIEW_HOST* host) {
    memset(host, 0, sizeof(*host));
    if (!yname_system_init()) return false;
    host->tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    host->editor.edit.tree = host->tree;
    host->editor.edit.journal = yundo_create(0);
    host->editor.edit.undo = scene_undo_create(host->tree, host->editor.edit.journal);
    panel_inspector_init(&host->editor.inspector_panel);
    editor_assets_init(&host->editor);
    panel_asset_browser_init(&host->editor.asset_browser);
    panel_asset_inspector_init(&host->editor.asset_inspector);
    editor_gizmo_init(&host->editor.gizmo);

    // A parent that is turned and twice as large, so that the world's and its own directions differ.
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = (Vector3){{{1.0f, 0.0f, 0.0f}}};
    place.rotation = Quaternion_from_axis_angle(Vector3_up(), Y_HALF_PI, true);
    place.scale = (Vector3){{{2.0f, 2.0f, 2.0f}}};
    host->parent = spawn(host, place, ENTITY_HANDLE_INVALID);
    place = TRANSFORM_COMP_DEFAULT;
    place.position = (Vector3){{{0.5f, 0.0f, 0.0f}}};
    host->child = spawn(host, place, host->parent);
    place.position = (Vector3){{{-3.0f, 1.0f, 0.0f}}};
    host->other = spawn(host, place, ENTITY_HANDLE_INVALID);
    scene_tree_update(host->tree);

    // From above, a little from the side, so that no axis points at it.
    Camera camera = camera_create();
    camera_position_set(&camera, (Vector3){{{4.0f, 5.0f, 10.0f}}});
    camera_rotation_euler_set(&camera, (Vector3){{{deg_to_rad(-25.0f), deg_to_rad(20.0f), 0.0f}}});
    camera_lens_set(&camera, deg_to_rad(60.0f), 0.05f, 1000.0f);
    host->view = editor_view_create(&camera, (Vector2){{{800.0f, 600.0f}}});
    return true;
}

static void host_end(VIEW_HOST* host) {
    edit_context_destroy(&host->editor.edit);
    scene_tree_destroy(host->tree);
    panel_inspector_destroy(&host->editor.inspector_panel);
    panel_asset_inspector_destroy(&host->editor.asset_inspector);
    panel_asset_browser_destroy(&host->editor.asset_browser);
    editor_assets_destroy(&host->editor);
    editor_gizmo_destroy(&host->editor.gizmo);
}

static Vector3 world_position(const VIEW_HOST* host, ENTITY_HANDLE entity) {
    const WORLD_TRANSFORM_COMP* world = yworld_get(host->tree->world, entity, host->tree->world_transform);
    return (Vector3){{{world->matrix.data[12], world->matrix.data[13], world->matrix.data[14]}}};
}

static TRANSFORM_COMP transform_of(const VIEW_HOST* host, ENTITY_HANDLE entity) {
    return *(const TRANSFORM_COMP*)yworld_get(host->tree->world, entity, host->tree->transform);
}

static b8 update(VIEW_HOST* host, Vector2 pointer, b8 is_down, b8 is_pressed, b8 is_cancelled) {
    const b8 is_taken = editor_gizmo_update(&host->editor, &host->view, &(EDITOR_GIZMO_INPUT){
        .pointer = pointer, .is_over = true, .is_down = is_down, .is_pressed = is_pressed, .is_cancelled = is_cancelled, .ui_scale = 1.0f});
    scene_tree_update(host->tree);
    return is_taken;
}

// Where a point of the world is in the picture.
static Vector2 seen(const VIEW_HOST* host, Vector3 point) {
    Vector2 result = {0};
    editor_view_project(&host->view, point, &result);
    return result;
}

static Vector3 on_handle(const VIEW_HOST* host, Vector3 pivot, Vector3 axis) {
    return Vector3_add(pivot, Vector3_multiply_scalar(axis, editor_view_length(&host->view, pivot, 60.0f)));
}

static u8 editor_view_there_and_back(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    const Vector3 point = {{{-1.0f, 2.0f, 0.5f}}};
    const Vector3 ray = editor_view_ray(&host.view, seen(&host, point));
    const Vector3 way = Vector3_normalized(Vector3_sub(point, host.view.position));
    expect_to_be_true(Vector3_compare(ray, way, 0.0001f));
    Vector2 unused;
    expect_to_be_false(editor_view_project(&host.view, (Vector3){{{4.0f, 5.0f, 20.0f}}}, &unused));

    // The same as what the renderer does with the camera.
    Camera camera = camera_create();
    camera_position_set(&camera, (Vector3){{{4.0f, 5.0f, 10.0f}}});
    camera_rotation_euler_set(&camera, (Vector3){{{deg_to_rad(-25.0f), deg_to_rad(20.0f), 0.0f}}});
    camera_lens_set(&camera, deg_to_rad(60.0f), 0.05f, 1000.0f);
    const Matrice4 both = Matrice4_multiply(camera_view_get(&camera), camera_projection_get(&camera, 800.0f / 600.0f));
    const Vector4 clip = Vector4_multiply_Matrice4((Vector4){{{point.x, point.y, point.z, 1.0f}}}, both);
    expect_float_to_be((clip.x / clip.w * 0.5f + 0.5f) * 800.0f, seen(&host, point).x);
    host_end(&host);
    return true;
}

typedef struct PATROL {
    Vector3 way;
    f32 speed;
    YLIST(Vector3, 4) stops;
    Vector3 not_a_place;
} PATROL;
YPROPERTY_STRUCT(PATROL, ((PATROL){.way = {{{0.0f, 1.5f, 0.0f}}}, .stops = {.count = 2, .items = {{{{2.0f, 0.0f, 0.0f}}}, {{{2.0f, 0.0f, 1.0f}}}}}}),
    YPROPERTY_VEC3(PATROL, way, YPROP_ALL | YPROP_WAY),
    YPROPERTY_F32(PATROL, speed, YPROP_ALL),
    YPROPERTY_LIST(PATROL, stops, YPROPERTY_VEC3(PATROL, stops.items[0], 0), YPROP_ALL | YPROP_POINT),
    YPROPERTY_VEC3(PATROL, not_a_place, YPROP_ALL));

static u8 editor_points_are_dragged(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR* editor = &host.editor;
    const COMPONENT_ID type = yworld_component_register(host.tree->world, &COMPONENT_DESC_OF(PATROL, .properties = YSTRUCT_OF(PATROL)));
    expect_to_be_true(yworld_add(host.tree->world, host.child, type, 0) != 0);
    EDITOR_POINT points[EDITOR_POINTS_MAX];
    expect_should_be(0, editor_points_find(editor, points));
    edit_selection_set(&editor->edit, host.child);
    expect_should_be(3, editor_points_find(editor, points));
    // The parent is twice as large and turned: along its X is along the world's -Z. A way starts at the entity.
    const Vector3 home = world_position(&host, host.child);
    expect_to_be_true(Vector3_compare(points[0].world, Vector3_add(home, (Vector3){{{0.0f, 3.0f, 0.0f}}}), 0.001f));
    expect_to_be_true(Vector3_compare(points[1].world, Vector3_add(home, (Vector3){{{0.0f, 0.0f, -4.0f}}}), 0.001f));
    expect_to_be_true(!points[1].is_next && points[2].is_next);

    // One press takes it and drags it, also with another tool. The entity stays.
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    gizmo->tool = EDITOR_TOOL_ROTATE;
    const Vector2 start = seen(&host, points[2].world);
    expect_to_be_true(update(&host, start, false, false, false) && gizmo->hovered_point.component == type);
    expect_to_be_true(update(&host, start, true, true, false) && editor_gizmo_is_dragging(gizmo));
    update(&host, (Vector2){{{start.x + 40.0f, start.y}}}, true, false, false);
    update(&host, (Vector2){{{start.x + 40.0f, start.y}}}, false, false, false);
    const PATROL* patrol = yworld_get(host.tree->world, host.child, type);
    expect_to_be_true(!editor_gizmo_is_dragging(gizmo) && !Vector3_compare(patrol->stops.items[1], (Vector3){{{2.0f, 0.0f, 1.0f}}}, 0.01f));
    expect_to_be_true(patrol->stops.count == 2 && patrol->stops.items[0].x == 2.0f && Vector3_compare(world_position(&host, host.child), home, 0.0001f));
    EDITOR_POINT now;
    expect_to_be_true(editor_point_get(editor, &gizmo->point, &now));
    expect_to_be_true(yabs(seen(&host, now.world).x - start.x - 40.0f) < 0.5f && yabs(seen(&host, now.world).y - start.y) < 0.5f);
    expect_to_be_true(strcmp(yundo_undo_label(editor->edit.journal), "Move Point") == 0 && yundo_undo(editor->edit.journal));
    patrol = yworld_get(host.tree->world, host.child, type);
    expect_to_be_true(patrol->stops.items[1].z == 1.0f);

    // Now it has the arrows: straight up in the world.
    editor_point_get(editor, &gizmo->point, &now);
    const Vector3 up = Vector3_up(), from = on_handle(&host, now.world, up);
    expect_to_be_true(update(&host, seen(&host, from), false, false, false) && gizmo->hovered == GIZMO_HANDLE_Y);
    update(&host, seen(&host, from), true, true, false);
    update(&host, seen(&host, Vector3_add(from, up)), true, false, false);
    update(&host, seen(&host, Vector3_add(from, up)), false, false, false);
    patrol = yworld_get(host.tree->world, host.child, type);
    expect_to_be_true(Vector3_compare(patrol->stops.items[1], (Vector3){{{2.0f, 0.5f, 1.0f}}}, 0.01f));
    // Clicking the entity's own place, or choosing another entity, gives it back.
    expect_to_be_true(update(&host, seen(&host, home), false, false, false) && gizmo->is_home_hovered);
    update(&host, seen(&host, home), true, true, false);
    update(&host, seen(&host, home), false, false, false);
    expect_to_be_false(editor_point_get(editor, &gizmo->point, &now) || editor_gizmo_is_dragging(gizmo));
    gizmo->point = points[0].id;
    edit_selection_set(&editor->edit, host.other);
    expect_to_be_false(editor_point_get(editor, &gizmo->point, &now));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_moves_and_undoes(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    // The parent is selected too, and moves the child only once.
    edit_selection_set(&host.editor.edit, host.child);
    const TRANSFORM_COMP before = transform_of(&host, host.child);
    const Vector3 pivot = world_position(&host, host.child), axis = {{{1.0f, 0.0f, 0.0f}}};
    const Vector3 grabbed = on_handle(&host, pivot, axis);

    expect_to_be_true(update(&host, seen(&host, grabbed), false, false, false));
    expect_should_be(GIZMO_HANDLE_X, host.editor.gizmo.hovered);
    expect_to_be_true(update(&host, seen(&host, grabbed), true, true, false));
    for (u32 i = 1; i <= 4; ++i) update(&host, seen(&host, Vector3_add(grabbed, (Vector3){{{0.5f * (f32)i, 0.0f, 0.0f}}})), true, false, false);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), Vector3_add(pivot, (Vector3){{{2.0f, 0.0f, 0.0f}}}), 0.002f));
    expect_to_be_true(yundo_is_in_group(host.editor.edit.journal));
    update(&host, seen(&host, grabbed), false, false, false);
    expect_to_be_false(yundo_is_in_group(host.editor.edit.journal));
    const TRANSFORM_COMP after = transform_of(&host, host.child);

    // The whole drag is one step, and every bit comes back.
    expect_to_be_true(yundo_undo(host.editor.edit.journal));
    TRANSFORM_COMP now = transform_of(&host, host.child);
    expect_should_be(0, memcmp(&now, &before, sizeof(before)));
    expect_to_be_false(yundo_undo(host.editor.edit.journal));
    expect_to_be_true(yundo_redo(host.editor.edit.journal));
    now = transform_of(&host, host.child);
    expect_should_be(0, memcmp(&now, &after, sizeof(after)));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_cancels_and_snaps(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    edit_selection_set(&host.editor.edit, host.other);
    const TRANSFORM_COMP before = transform_of(&host, host.other);
    const Vector3 pivot = world_position(&host, host.other), axis = {{{0.0f, 1.0f, 0.0f}}}, grabbed = on_handle(&host, pivot, axis);
    host.editor.gizmo.is_snapping = true;
    update(&host, seen(&host, grabbed), true, true, false);
    update(&host, seen(&host, Vector3_add(grabbed, (Vector3){{{0.0f, 1.13f, 0.0f}}})), true, false, false);
    expect_float_to_be(2.0f, world_position(&host, host.other).y);  // 1 and two steps of 0.5

    update(&host, seen(&host, grabbed), true, false, true);
    TRANSFORM_COMP now = transform_of(&host, host.other);
    expect_should_be(0, memcmp(&now, &before, sizeof(before)));
    expect_to_be_false(yundo_is_in_group(host.editor.edit.journal));
    // The button is still down, which must not start anything.
    expect_to_be_true(update(&host, seen(&host, grabbed), true, false, false));
    now = transform_of(&host, host.other);
    expect_should_be(0, memcmp(&now, &before, sizeof(before)));
    update(&host, seen(&host, grabbed), false, false, false);
    expect_to_be_false(yundo_undo(host.editor.edit.journal));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_rotates_and_scales(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR_GIZMO* gizmo = &host.editor.gizmo;
    edit_selection_set(&host.editor.edit, host.child);
    const TRANSFORM_COMP before = transform_of(&host, host.child);
    const Vector3 pivot = world_position(&host, host.child);
    gizmo->tool = EDITOR_TOOL_ROTATE;
    const f32 radius = editor_view_length(&host.view, pivot, 88.0f);
    // Around y, a quarter, on the side that faces the camera. Not from +z, where the ring around x is, too.
    const f32 first = deg_to_rad(-30.0f);
    const Vector3 start = Vector3_add(pivot, (Vector3){{{ysin(first) * radius, 0.0f, ycos(first) * radius}}});
    update(&host, seen(&host, start), false, false, false);
    expect_should_be(GIZMO_HANDLE_Y, gizmo->hovered);
    update(&host, seen(&host, start), true, true, false);
    for (u32 i = 1; i <= 9; ++i) {
        const f32 angle = first + deg_to_rad(10.0f * (f32)i);
        update(&host, seen(&host, Vector3_add(pivot, (Vector3){{{ysin(angle) * radius, 0.0f, ycos(angle) * radius}}})), true, false, false);
    }
    update(&host, seen(&host, start), false, false, false);
    const Quaternion wanted = Quaternion_from_axis_angle(Vector3_up(), Y_HALF_PI, true), got = transform_of(&host, host.child).rotation;
    expect_to_be_true(yabs(Quaternion_dot(wanted, got)) > 0.99999f);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), pivot, 0.0001f));
    expect_to_be_true(yundo_undo(host.editor.edit.journal));

    gizmo->tool = EDITOR_TOOL_SCALE;
    scene_tree_update(host.tree);
    // Its own x axis is the world's -z, because of the parent.
    const Vector3 handle = on_handle(&host, pivot, (Vector3){{{0.0f, 0.0f, -1.0f}}});
    update(&host, seen(&host, handle), true, true, false);
    expect_should_be(GIZMO_HANDLE_X, gizmo->dragged);
    const Vector3 farther = Vector3_add(pivot, Vector3_multiply_scalar(Vector3_sub(handle, pivot), 1.5f));
    update(&host, seen(&host, farther), true, false, false);
    const Vector3 scale = transform_of(&host, host.child).scale;
    expect_to_be_true(Vector3_compare(scale, (Vector3){{{1.5f, 1.0f, 1.0f}}}, 0.002f));
    // Never flat or turned inside out.
    update(&host, seen(&host, Vector3_sub(pivot, Vector3_sub(handle, pivot))), true, false, false);
    expect_to_be_true(transform_of(&host, host.child).scale.x > 0.0f);
    update(&host, seen(&host, handle), false, false, false);
    expect_to_be_true(yundo_undo(host.editor.edit.journal));
    const TRANSFORM_COMP now = transform_of(&host, host.child);
    expect_should_be(0, memcmp(&now, &before, sizeof(before)));
    host_end(&host);
    return true;
}

// One frame of a quick action.
static void quick(VIEW_HOST* host, Vector2 pointer, b8 is_confirmed, b8 is_cancelled) {
    editor_gizmo_update(&host->editor, &host->view, &(EDITOR_GIZMO_INPUT){.pointer = pointer, .is_confirmed = is_confirmed, .is_cancelled = is_cancelled, .ui_scale = 1.0f});
    scene_tree_update(host->tree);
}

static void type(VIEW_HOST* host, const char* text) {
    for (const char* c = text; *c; ++c) editor_gizmo_quick_type(&host->editor, (u32)*c);
}

static u8 editor_gizmo_quick_moves(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR* editor = &host.editor;
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    const Vector2 start = {{{400.0f, 100.0f}}};
    expect_to_be_false(editor_gizmo_quick_begin(editor, &host.view, EDITOR_TOOL_MOVE, start, false));  // nothing is selected
    edit_selection_set(&editor->edit, host.child);
    gizmo->tool = EDITOR_TOOL_SELECT;
    const TRANSFORM_COMP before = transform_of(&host, host.child);
    const Vector3 pivot = world_position(&host, host.child);
    // It doesn't jump to the pointer, and goes as far as the pointer does.
    expect_to_be_true(editor_gizmo_quick_begin(editor, &host.view, EDITOR_TOOL_MOVE, start, false));
    quick(&host, start, false, false);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), pivot, 0.001f));
    const Vector2 from = seen(&host, pivot), way = {{{60.0f, -40.0f}}};
    const Vector2 there = {{{start.x + way.x, start.y + way.y}}};
    quick(&host, there, false, false);
    Vector2 now = seen(&host, world_position(&host, host.child));
    expect_to_be_true(yabs(now.x - from.x - way.x) < 0.1f && yabs(now.y - from.y - way.y) < 0.1f);
    // Along x, where the pointer is still the same, then its own x, which is the world's -z, then free again.
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_X);
    quick(&host, there, false, false);
    Vector3 moved = Vector3_sub(world_position(&host, host.child), pivot);
    expect_to_be_true(moved.x > 0.1f && yabs(moved.y) < 0.001f && yabs(moved.z) < 0.001f);
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_X);
    type(&host, "1,x.5-");
    quick(&host, there, false, false);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), Vector3_add(pivot, (Vector3){{{0.0f, 0.0f, 1.5f}}}), 0.001f));
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_X);
    expect_should_be(GIZMO_HANDLE_ALL, gizmo->dragged);
    // In the ground's plane, by the pointer again.
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_ZX);
    type(&host, "\b\b\b\b");
    quick(&host, there, false, false);
    moved = Vector3_sub(world_position(&host, host.child), pivot);
    expect_to_be_true(yabs(moved.y) < 0.001f && yabs(moved.x) + yabs(moved.z) > 0.1f);
    now = seen(&host, world_position(&host, host.child));
    expect_to_be_true(yabs(now.x - from.x - way.x) < 0.1f && yabs(now.y - from.y - way.y) < 0.1f);
    // One step, and the tool is what it was.
    quick(&host, there, true, false);
    expect_to_be_true(!gizmo->is_quick && !editor_gizmo_is_dragging(gizmo) && gizmo->tool == EDITOR_TOOL_SELECT && !yundo_is_in_group(editor->edit.journal));
    expect_to_be_true(yundo_undo(editor->edit.journal) && !yundo_undo(editor->edit.journal));
    TRANSFORM_COMP back = transform_of(&host, host.child);
    expect_should_be(0, memcmp(&back, &before, sizeof(before)));
    // Cancelled inside of a step that began before: that one stays.
    scene_tree_update(host.tree);
    expect_to_be_true(yundo_group_begin(editor->edit.journal, "Duplicate"));
    const Vector3 size = {{{3.0f, 3.0f, 3.0f}}};
    scene_undo_property_set(editor->edit.undo, host.child, host.tree->transform, yname_hash("scale"), &size);
    expect_to_be_true(editor_gizmo_quick_begin(editor, &host.view, EDITOR_TOOL_MOVE, start, true));
    quick(&host, there, false, false);
    quick(&host, there, false, true);
    back = transform_of(&host, host.child);
    expect_to_be_true(!yundo_is_in_group(editor->edit.journal) && back.scale.x == 3.0f && Vector3_compare(back.position, before.position, 0.0f));
    expect_to_be_true(strcmp(yundo_undo_label(editor->edit.journal), "Duplicate") == 0 && yundo_undo(editor->edit.journal));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_quick_turns_and_scales(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR* editor = &host.editor;
    edit_selection_set(&editor->edit, host.other);
    const Vector2 center = seen(&host, world_position(&host, host.other));
    const Vector2 right = {{{center.x + 100.0f, center.y}}}, above = {{{center.x, center.y - 100.0f}}}, farther = {{{center.x + 200.0f, center.y}}};
    // A quarter around the pivot. y points up, so it is seen from its tip, and turns the same way.
    expect_to_be_true(editor_gizmo_quick_begin(editor, &host.view, EDITOR_TOOL_ROTATE, right, false));
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_ZX);  // the axis, as there is no plane to turn in
    expect_should_be(GIZMO_HANDLE_Y, editor->gizmo.dragged);
    quick(&host, above, false, false);
    const Quaternion quarter = Quaternion_from_axis_angle(Vector3_up(), Y_HALF_PI, true);
    expect_to_be_true(Quaternion_dot(quarter, transform_of(&host, host.other).rotation) > 0.9999f);
    type(&host, "-90");
    quick(&host, above, false, false);
    expect_to_be_true(yabs(Quaternion_dot(quarter, transform_of(&host, host.other).rotation)) < 0.001f);
    // Another tool takes its place, from the start again.
    expect_to_be_true(editor_gizmo_quick_begin(editor, &host.view, EDITOR_TOOL_SCALE, above, false));
    quick(&host, above, false, false);
    TRANSFORM_COMP now = transform_of(&host, host.other);
    expect_to_be_true(Vector3_compare(now.scale, Vector3_one(), 0.001f) && now.rotation.w == 1.0f);
    quick(&host, farther, false, false);
    expect_to_be_true(Vector3_compare(transform_of(&host, host.other).scale, (Vector3){{{2.0f, 2.0f, 2.0f}}}, 0.001f));
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_ZX);
    quick(&host, farther, false, false);
    expect_to_be_true(Vector3_compare(transform_of(&host, host.other).scale, (Vector3){{{2.0f, 1.0f, 2.0f}}}, 0.001f));
    editor_gizmo_quick_axis(editor, GIZMO_HANDLE_Y);
    type(&host, "0");
    quick(&host, farther, false, false);
    now = transform_of(&host, host.other);
    expect_to_be_true(now.scale.x == 1.0f && now.scale.y > 0.0f && now.scale.y < 0.01f);
    quick(&host, farther, true, false);
    expect_to_be_true(yundo_undo(editor->edit.journal) && !yundo_undo(editor->edit.journal));

    // Back to what a new entity has.
    expect_to_be_true(panel_viewport_reset(editor, EDITOR_TOOL_MOVE));
    expect_to_be_true(Vector3_compare(transform_of(&host, host.other).position, Vector3_zero(), 0.0f) && yundo_undo(editor->edit.journal));
    host_end(&host);
    return true;
}

static u8 editor_viewport_hides_and_shows(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR* editor = &host.editor;
    editor->edit.root = host.parent;
    yworld_add(host.tree->world, host.child, host.tree->mesh_instance, 0);
    // All but the first entity of the scene. The other one isn't in it.
    panel_viewport_select_all(editor);
    expect_to_be_true(editor->edit.selection.count == 1 && edit_selection_contains(&editor->edit, host.child));
    const MESH_INSTANCE_COMP* mesh = yworld_get(host.tree->world, host.child, host.tree->mesh_instance);
    expect_to_be_true(mesh && !mesh->is_hidden && !panel_viewport_show_all(editor));
    // With what is below it, and in one step.
    edit_selection_set(&editor->edit, host.parent);
    expect_to_be_true(panel_viewport_hide_selected(editor) && mesh->is_hidden && !panel_viewport_hide_selected(editor));
    expect_to_be_true(panel_viewport_show_all(editor) && !mesh->is_hidden);
    expect_to_be_true(yundo_undo(editor->edit.journal) && mesh->is_hidden && yundo_undo(editor->edit.journal) && !mesh->is_hidden && !yundo_undo(editor->edit.journal));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_many_at_once(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    edit_selection_set(&host.editor.edit, host.parent);
    edit_selection_add(&host.editor.edit, host.child);
    edit_selection_add(&host.editor.edit, host.other);
    const Vector3 child = world_position(&host, host.child), other = world_position(&host, host.other), step = {{{0.0f, 0.5f, -0.5f}}};
    for (u32 i = 0; i < 3; ++i) {
        expect_to_be_true(editor_gizmo_nudge(&host.editor, step));
        scene_tree_update(host.tree);
    }
    const Vector3 way = Vector3_multiply_scalar(step, 3.0f);
    // The child moves with its parent, not twice as far.
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), Vector3_add(child, way), 0.0001f));
    expect_to_be_true(Vector3_compare(world_position(&host, host.other), Vector3_add(other, way), 0.0001f));
    expect_to_be_true(yundo_undo(host.editor.edit.journal));
    scene_tree_update(host.tree);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), child, 0.0f));
    expect_to_be_false(yundo_undo(host.editor.edit.journal));
    host_end(&host);
    return true;
}

static u8 editor_gizmo_drag_without_allocations(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    edit_selection_set(&host.editor.edit, host.child);
    edit_selection_add(&host.editor.edit, host.other);
    const Vector3 a = world_position(&host, host.child), b = world_position(&host, host.other);
    const Vector3 pivot = Vector3_multiply_scalar(Vector3_add(a, b), 0.5f);
    const Vector3 grabbed = on_handle(&host, pivot, (Vector3){{{1.0f, 0.0f, 0.0f}}});
    update(&host, seen(&host, grabbed), true, true, false);
    expect_should_be(GIZMO_HANDLE_X, host.editor.gizmo.dragged);
    for (u32 i = 1; i < 4; ++i) update(&host, seen(&host, Vector3_add(grabbed, (Vector3){{{0.1f * (f32)i, 0.0f, 0.0f}}})), true, false, false);

    MEMORY_HEAP_STATS before = {0}, after = {0};
    ymemory_heap_stats(&before);
    memory_system_lock(true);
    for (u32 i = 0; i < 50; ++i) {
        debug_lines_clear();
        update(&host, seen(&host, Vector3_add(grabbed, (Vector3){{{0.05f * (f32)i, 0.0f, 0.0f}}})), true, false, false);
        editor_gizmo_draw(&host.editor, &host.view, 1.0f);
    }
    memory_system_lock(false);
    ymemory_heap_stats(&after);
    expect_to_be_true(debug_lines_count() > 10);
    debug_lines_clear();
    expect_to_be_true(after.total_allocations == before.total_allocations);
    editor_gizmo_finish(&host.editor);
    host_end(&host);
    return true;
}

static u8 editor_viewport_camera_and_settings(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    PANEL_VIEWPORT_STATE* state = &host.editor.viewport;
    panel_viewport_init(state, 0, 0);
    edit_selection_set(&host.editor.edit, host.other);
    panel_viewport_focus(&host.editor);
    // The entity is in the middle now, and stays there while the camera goes around it and nearer.
    const Vector3 target = world_position(&host, host.other);
    panel_viewport_orbit(state, 0.7f, -0.2f);
    const f32 far_away = Vector3_distance(state->camera.position, target);
    panel_viewport_zoom(state, 2.0f);
    expect_float_to_be(far_away * 0.5f, Vector3_distance(state->camera.position, target));
    const EDITOR_VIEW view = editor_view_create(&state->camera, (Vector2){{{640.0f, 480.0f}}});
    Vector2 middle;
    expect_to_be_true(editor_view_project(&view, target, &middle));
    expect_to_be_true(yabs(middle.x - 320.0f) < 0.05f && yabs(middle.y - 240.0f) < 0.05f);

    host.editor.gizmo.is_local = true;
    host.editor.gizmo.snap_degrees = 7.5f;
    char text[256];
    panel_viewport_view_write(&host.editor, text);
    const Vector3 position = state->camera.position;
    panel_viewport_init(state, 0, 0);
    editor_gizmo_init(&host.editor.gizmo);
    expect_to_be_true(panel_viewport_view_read(&host.editor, text));
    expect_to_be_true(Vector3_compare(position, state->camera.position, 0.001f));
    expect_to_be_true(host.editor.gizmo.is_local);
    expect_float_to_be(7.5f, host.editor.gizmo.snap_degrees);
    // What is broken changes nothing.
    expect_to_be_false(panel_viewport_view_read(&host.editor, "1 2 3"));
    expect_to_be_false(panel_viewport_view_read(&host.editor, "nan 2 3 0 0 5 6 0 0 0 1 1 1"));
    expect_to_be_true(Vector3_compare(position, state->camera.position, 0.001f));
    host_end(&host);
    return true;
}

static u8 camera_texture_turns(void) {
    b8 is_waiting;
    CAMERA_TEXTURE_TURN turns[3] = {
        {.is_shown = true, .content = 5, .drawn_content = 5, .is_exact = true},
        {.is_shown = true, .content = 6, .drawn_content = 5, .is_exact = true},
        {.is_shown = false, .content = 7, .drawn_content = 0}};
    expect_should_be(1, camera_texture_turn_get(turns, 3, INVALID_ID, &is_waiting));
    expect_to_be_false(is_waiting);
    // Nothing changed, or it isn't shown: nothing is drawn.
    turns[1].drawn_content = 6;
    expect_should_be(INVALID_ID, camera_texture_turn_get(turns, 3, 1, &is_waiting));
    expect_to_be_false(is_waiting);
    // A picture that is only a little late has to wait for those that show something old.
    turns[1].is_exact = false;
    turns[0].content = 8;
    expect_should_be(0, camera_texture_turn_get(turns, 3, 1, &is_waiting));
    expect_to_be_true(is_waiting);
    turns[0].drawn_content = 8;
    expect_should_be(1, camera_texture_turn_get(turns, 3, 0, &is_waiting));
    // If all of them always change, each gets its turn.
    u32 drawn[3] = {0}, last = INVALID_ID;
    for (u32 i = 0; i < 3; ++i) turns[i] = (CAMERA_TEXTURE_TURN){.is_shown = true, .content = 1};
    for (u32 i = 0; i < 30; ++i) {
        last = camera_texture_turn_get(turns, 3, last, &is_waiting);
        ++drawn[last];
    }
    for (u32 i = 0; i < 3; ++i) expect_should_be(10, drawn[i]);
    return true;
}

// Without a backend for physics there are no shapes, and so no lines.
#ifdef YPHYSICS_NONE
#define BOX_LINES 0U
#else
#define BOX_LINES 12U
#endif

static u8 collider_lines_show_what_collides(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    const SCENE_TREE* tree = host.tree;
    COLLIDER_LINES* lines = collider_lines_create();
    const DEBUG_LINE_STYLE style = {.color = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, .width = 1.0f};
    debug_lines_clear();
    collider_lines_begin(lines);
    collider_lines_draw(lines, tree, host.child, &style);
    expect_should_be(0U, debug_lines_count());
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.center = (Vector3){{{0.0f, 1.0f, 0.0f}}};
    expect_to_be_true(yworld_add(tree->world, host.child, tree->collider, &collider));
    expect_to_be_false(collider_lines_is_area(tree, host.child));
    collider_lines_draw(lines, tree, host.child, &style);
    expect_should_be(BOX_LINES, debug_lines_count());
    // It is twice as large as its parent, and its middle is 2 m above.
    const Vector3 middle = world_position(&host, host.child);
    for (u32 i = 0; i < BOX_LINES; ++i) {
        const Vector3 at = Vector3_sub(debug_lines_vertices()[i * 4].from, middle);
        expect_to_be_true(yabs(yabs(at.x) - 1.0f) < 0.001f && yabs(yabs(at.y - 2.0f) - 1.0f) < 0.001f && yabs(yabs(at.z) - 1.0f) < 0.001f);
    }
    // The next frame, as the area of its parent.
    expect_to_be_true(yworld_add(tree->world, host.parent, tree->trigger_area, 0));
    expect_to_be_true(collider_lines_is_area(tree, host.child));
    debug_lines_clear();
    collider_lines_begin(lines);
    collider_lines_draw(lines, tree, host.child, &style);
    expect_should_be(BOX_LINES, debug_lines_count());
    // A character is a capsule on its feet, twice as large as its parent, and its Collider isn't used.
    expect_to_be_true(yworld_add(tree->world, host.child, tree->character_controller, 0));
    debug_lines_clear();
    collider_lines_begin(lines);
    collider_lines_draw(lines, tree, host.child, &style);
    expect_should_be(BOX_LINES != 0U, debug_lines_count() > BOX_LINES);
    f32 lowest = 100.0f, highest = -100.0f, widest = 0.0f;
    for (u32 i = 0; i < debug_lines_count(); ++i) {
        const Vector3 at = Vector3_sub(debug_lines_vertices()[i * 4].from, middle);
        lowest = YMIN(lowest, at.y), highest = YMAX(highest, at.y), widest = YMAX(widest, yabs(at.x));
    }
    if (BOX_LINES) expect_to_be_true(yabs(lowest) < 0.001f && yabs(highest - 3.6f) < 0.001f && yabs(widest - 0.6f) < 0.01f);
    debug_lines_clear();
    collider_lines_destroy(lines);
    host_end(&host);
    return true;
}

static Vector2 in_picture(const PANEL_VIEWPORT_STATE* state, Vector3 point) {
    Camera camera = state->camera;
    const EDITOR_VIEW view = editor_view_create(&camera, (Vector2){{{640.0f, 480.0f}}});
    Vector2 result = {{{-1.0f, -1.0f}}};
    editor_view_project(&view, point, &result);
    return result;
}

static b8 is_near(Vector2 a, Vector2 b, f32 pixels) { return yabs(a.x - b.x) <= pixels && yabs(a.y - b.y) <= pixels; }

static u8 editor_viewport_orthographic(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    PANEL_VIEWPORT_STATE* state = &host.editor.viewport;
    panel_viewport_init(state, 0, 0);
    const VIEWPORT_PLACE place = {.target = {{{3.0f, 1.0f, -2.0f}}}, .yaw = 0.6f, .pitch = -0.4f, .distance = 20.0f};
    panel_viewport_place_set(state, &place);
    const Vector3 beside = Vector3_add(place.target, Vector3_multiply_scalar(camera_right(&state->camera), 4.0f));
    const Vector3 behind = Vector3_add(beside, Vector3_multiply_scalar(camera_forward(&state->camera), 15.0f));
    const Vector2 before = in_picture(state, beside);
    expect_to_be_true(before.x - in_picture(state, behind).x > 20.0f);

    // What is in the middle keeps its size, and what is farther away isn't smaller anymore.
    panel_viewport_orthographic_set(state, true);
    expect_to_be_true(state->is_orthographic && is_near(before, in_picture(state, beside), 0.5f));
    expect_to_be_true(is_near(before, in_picture(state, behind), 3.0f));
    expect_to_be_true(state->camera.near_clip > 0.0f && state->camera.near_clip < state->distance && state->camera.far_clip > state->distance + 1000.0f);
    VIEWPORT_PLACE now = panel_viewport_place_get(state);
    expect_to_be_true(now.is_orthographic && yabs(now.distance - 20.0f) < 0.01f && Vector3_compare(now.target, place.target, 0.01f));

    // Saved and read; what an older editor saved has no word about it.
    char text[256];
    panel_viewport_view_write(&host.editor, text);
    panel_viewport_init(state, 0, 0);
    expect_to_be_true(panel_viewport_view_read(&host.editor, text) && state->is_orthographic && is_near(before, in_picture(state, beside), 0.5f));
    expect_to_be_true(panel_viewport_view_read(&host.editor, "1 2 3 0 0 5 6 0 0 0 1 1 1") && !state->is_orthographic && Vector3_compare(state->camera.position, (Vector3){{{1.0f, 2.0f, 3.0f}}}, 0.001f));

    // From above it is orthographic by itself, and not anymore when it is turned. Chosen by hand it stays.
    panel_viewport_place_set(state, &place);
    panel_viewport_look(state, 0.0f, -Y_HALF_PI);
    expect_to_be_true(state->is_orthographic && state->is_from_axis);
    state->drag = VIEWPORT_DRAG_ORBIT;
    state->ui_scale = 1.0f;
    viewport_camera_drag(state, (Vector2){{{10.0f, 0.0f}}});
    expect_to_be_false(state->is_orthographic);
    panel_viewport_orthographic_set(state, true);
    viewport_camera_drag(state, (Vector2){{{10.0f, 0.0f}}});
    expect_to_be_true(state->is_orthographic);
    panel_viewport_place_set(state, &place);
    state->settings.keeps_perspective = true;
    panel_viewport_look(state, 0.0f, 0.0f);
    expect_to_be_false(state->is_orthographic);
    host_end(&host);
    return true;
}

static u8 editor_viewport_turns_and_zooms(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    PANEL_VIEWPORT_STATE* state = &host.editor.viewport;
    panel_viewport_init(state, 0, 0);
    state->ui_scale = 1.0f;
    for (u32 is_orthographic = 0; is_orthographic < 2; ++is_orthographic) {
        const VIEWPORT_PLACE place = {.target = {{{0.0f, 0.0f, 0.0f}}}, .yaw = 0.3f, .pitch = -0.5f, .distance = 10.0f, .is_orthographic = is_orthographic};
        panel_viewport_place_set(state, &place);
        state->view = editor_view_create(&state->camera, (Vector2){{{640.0f, 480.0f}}});
        // What is under the pointer stays there, near and far.
        const Vector3 point = Vector3_add(Vector3_multiply_scalar(camera_right(&state->camera), 3.0f), Vector3_multiply_scalar(camera_up(&state->camera), 1.5f));
        const Vector2 pointer = in_picture(state, point);
        viewport_camera_zoom_at(state, 2.0f, pointer);
        expect_to_be_true(is_near(pointer, in_picture(state, point), 0.3f) && yabs(panel_viewport_place_get(state).distance - 5.0f) < 0.01f);
        viewport_camera_zoom_at(state, 0.25f, pointer);
        expect_to_be_true(is_near(pointer, in_picture(state, point), 0.3f) && yabs(panel_viewport_place_get(state).distance - 20.0f) < 0.05f);
        // The view turns around the selection, which isn't in the middle.
        state->settings.turns_around = VIEWPORT_TURN_SELECTION;
        edit_selection_set(&host.editor.edit, host.other);
        state->drag = VIEWPORT_DRAG_ORBIT;
        viewport_camera_drag_begin(&host.editor, pointer);
        const Vector2 other = in_picture(state, world_position(&host, host.other));
        viewport_camera_drag(state, (Vector2){{{60.0f, -25.0f}}});
        expect_to_be_true(is_near(other, in_picture(state, world_position(&host, host.other)), 0.3f));
        state->drag = VIEWPORT_DRAG_NONE;
    }

    // After F the speed fits what is looked at. A key less, and it comes to rest.
    edit_selection_set(&host.editor.edit, host.other);
    panel_viewport_focus(&host.editor);
    const f32 distance = panel_viewport_place_get(state).distance;
    expect_to_be_true(yabs(state->fly_speed - distance * 0.55f) < 0.001f);
    viewport_camera_speed_change(state, 2.0f);
    expect_to_be_true(state->speed_shown > 0.0f && yabs(state->fly_speed - distance * 1.1f) < 0.001f);
    state->velocity = (Vector3){{{4.0f, 0.0f, 0.0f}}};
    const f32 start = state->camera.position.x;
    viewport_camera_fly(state, 0.02f);
    expect_to_be_true(state->velocity.x > 1.0f && state->velocity.x < 4.0f && state->camera.position.x > start);
    for (u32 i = 0; i < 100; ++i) viewport_camera_fly(state, 0.02f);
    expect_to_be_true(state->velocity.x == 0.0f && state->camera.position.x - start < 1.0f && state->speed_shown <= 0.0f);
    state->settings.smoothness = 0.0f;
    state->velocity = (Vector3){{{4.0f, 0.0f, 0.0f}}};
    viewport_camera_fly(state, 0.001f);
    expect_to_be_true(state->velocity.x == 0.0f);
    host_end(&host);
    return true;
}

static u8 editor_viewport_scene_cameras(void) {
    VIEW_HOST host;
    expect_to_be_true(host_begin(&host));
    EDITOR* editor = &host.editor;
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    panel_viewport_init(state, 0, 0);
    expect_to_be_false(panel_viewport_look_through(editor, host.other));
    // Below a parent that is turned and twice as large.
    CAMERA_COMP lens = CAMERA_COMP_DEFAULT;
    lens.fov_degrees = 40.0f;
    expect_to_be_true(yworld_add(host.tree->world, host.child, host.tree->camera, &lens));
    edit_selection_set(&editor->edit, host.child);
    expect_to_be_true(entity_handle_equals(panel_viewport_scene_camera_get(editor), host.child));

    const VIEWPORT_PLACE place = {.target = {{{2.0f, 0.5f, -4.0f}}}, .yaw = 2.2f, .pitch = -0.35f, .distance = 9.0f};
    panel_viewport_place_set(state, &place);
    const Vector3 own = state->camera.position;
    const TRANSFORM_COMP before = transform_of(&host, host.child);
    expect_to_be_true(panel_viewport_camera_put(editor, false));
    scene_tree_update(host.tree);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), own, 0.001f));

    // Through it, everything looks the same, but for its own lens.
    panel_viewport_place_set(state, &(VIEWPORT_PLACE){.distance = 3.0f, .is_orthographic = true});
    expect_to_be_true(panel_viewport_look_through(editor, host.child));
    expect_to_be_true(Vector3_compare(state->camera.position, own, 0.001f) && yabs(state->camera.euler_rotation.y - 2.2f) < 0.001f && yabs(state->camera.euler_rotation.x + 0.35f) < 0.001f);
    expect_to_be_true(yabs(state->camera.fov - deg_to_rad(40.0f)) < 0.0001f && !state->is_orthographic);
    viewport_camera_begin(editor, 0.02f);
    viewport_camera_end(editor);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), own, 0.001f));

    // Two parts of one drag are one step to undo, and the picture goes back with it.
    ++state->steer_count;
    for (u32 i = 0; i < 2; ++i) {
        viewport_camera_begin(editor, 0.02f);
        panel_viewport_orbit(state, 0.2f, 0.1f);
        viewport_camera_end(editor);
        scene_tree_update(host.tree);
        expect_to_be_true(Vector3_compare(world_position(&host, host.child), state->camera.position, 0.001f));
    }
    expect_to_be_true(Vector3_distance(state->camera.position, own) > 0.5f);
    expect_to_be_true(edit_undo(&editor->edit));
    scene_tree_update(host.tree);
    expect_to_be_true(Vector3_compare(world_position(&host, host.child), own, 0.001f));
    viewport_camera_begin(editor, 0.02f);
    expect_to_be_true(Vector3_compare(state->camera.position, own, 0.001f));

    // The own view is what is saved, and is there again, also when the camera is gone.
    expect_to_be_true(panel_viewport_place_get(state).is_orthographic);
    expect_to_be_true(edit_undo(&editor->edit));
    scene_tree_update(host.tree);
    const TRANSFORM_COMP back = transform_of(&host, host.child);
    expect_to_be_true(Vector3_compare(before.position, back.position, 0.0001f));
    yworld_remove(host.tree->world, host.child, host.tree->camera);
    viewport_camera_begin(editor, 0.02f);
    expect_to_be_true(!entity_handle_is_valid(state->looked_through) && state->is_orthographic && yabs(panel_viewport_place_get(state).distance - 3.0f) < 0.001f);
    expect_to_be_false(panel_viewport_look_through(editor, ENTITY_HANDLE_INVALID));
    host_end(&host);
    return true;
}

void editor_viewport_register_tests(void) {
    test_manager_register_test(editor_viewport_orthographic, "Editor viewport: an orthographic view shows as much, is saved, and comes with a view from above");
    test_manager_register_test(editor_viewport_turns_and_zooms, "Editor viewport: turns around the selection, zooms to the pointer, and flies smoothly");
    test_manager_register_test(editor_viewport_scene_cameras, "Editor viewport: a camera of the scene is put here, looked through and moved, with undo");
    test_manager_register_test(editor_view_there_and_back, "Editor view converts between the world and the picture");
    test_manager_register_test(editor_gizmo_moves_and_undoes, "Editor gizmo moves below a turned parent, one undo step for a drag");
    test_manager_register_test(editor_points_are_dragged, "Editor: points and ways of components have handles");
    test_manager_register_test(editor_gizmo_cancels_and_snaps, "Editor gizmo snaps, and Escape takes a drag back");
    test_manager_register_test(editor_gizmo_rotates_and_scales, "Editor gizmo rotates and scales");
    test_manager_register_test(editor_gizmo_quick_moves, "Editor quick actions move along the screen, an axis or a plane, and by a number");
    test_manager_register_test(editor_gizmo_quick_turns_and_scales, "Editor quick actions turn and scale");
    test_manager_register_test(editor_viewport_hides_and_shows, "Editor viewport selects all, hides, and shows all");
    test_manager_register_test(editor_gizmo_many_at_once, "Editor gizmo nudges several entities, children only once");
    test_manager_register_test(editor_gizmo_drag_without_allocations, "Editor gizmo allocates nothing while dragging");
    test_manager_register_test(editor_viewport_camera_and_settings, "Editor viewport's camera focuses, orbits, zooms, and is saved");
    test_manager_register_test(collider_lines_show_what_collides, "Editor viewport shows colliders where they collide");
    test_manager_register_test(camera_texture_turns, "Camera textures are drawn in turn, and only when they change");
}
#endif  // YUI_YWMAA
