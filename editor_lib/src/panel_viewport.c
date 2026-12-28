#include "panel_viewport.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <renderer/camera_texture.h>
#include <renderer/debug_lines.h>
#include <renderer/render_scene.h>
#include <renderer/views/render_view_pick.h>
#include <scene/collider_lines.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <systems/performance_overlay.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <math.h>
#include <stdio.h>

#define LOOK_SPEED 0.0035f   // radians per pixel
#define ORBIT_SPEED 0.0075f
#define CLICK_DISTANCE 4.0f  // UI units: farther is a drag

#define SIGNS_MAX 256
#define DISTANCE_MIN 0.05f
#define DISTANCE_MAX 10000.0f

static const Vector4 selected_color = {{{1.0f, 0.62f, 0.15f, 1.0f}}};

static void view_reset(PANEL_VIEWPORT_STATE* state) {
    state->camera = camera_create();
    camera_lens_set(&state->camera, deg_to_rad(60.0f), 0.05f, 4000.0f);
    camera_position_set(&state->camera, (Vector3){{{6.0f, 4.5f, 8.0f}}});
    camera_rotation_euler_set(&state->camera, (Vector3){{{deg_to_rad(-24.0f), deg_to_rad(37.0f), 0.0f}}});
    state->distance = 11.0f;
    state->fly_speed = 6.0f;
    state->has_view = false;
}

void panel_viewport_init(PANEL_VIEWPORT_STATE* state, struct RENDER_SCENE* render_scene, Camera* game_camera) {
    *state = (PANEL_VIEWPORT_STATE){.render_scene = render_scene, .game_camera = game_camera};
    view_reset(state);
}

void panel_viewport_destroy(PANEL_VIEWPORT_STATE* state) {
    camera_texture_destroy(state->texture);
    state->texture = 0;
    collider_lines_destroy(state->collider_lines);
    state->collider_lines = 0;
}

static void drag_end(PANEL_VIEWPORT_STATE* state) {
    if (state->drag) {
        input_mouse_lock(false);
        state->drag_ended = true;
    }
    state->drag = VIEWPORT_DRAG_NONE;
}

void panel_viewport_scene_close(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    editor_gizmo_finish(editor);
    editor->gizmo.hovered = GIZMO_HANDLE_NONE;
    drag_end(state);
    state->pick_request = 0;
    if (!editor->is_embedded) view_reset(state);
}

//START Camera
static Camera* camera_get(PANEL_VIEWPORT_STATE* state) {
    return state->game_camera ? state->game_camera : &state->camera;
}

static void camera_go(PANEL_VIEWPORT_STATE* state, Vector3 position) {
    camera_position_set(camera_get(state), position);
    state->has_view = true;
}

static Vector3 target_get(PANEL_VIEWPORT_STATE* state) {
    Camera* camera = camera_get(state);
    return Vector3_add(camera->position, Vector3_multiply_scalar(camera_forward(camera), state->distance));
}

static void target_set(PANEL_VIEWPORT_STATE* state, Vector3 target) {
    camera_go(state, Vector3_sub(target, Vector3_multiply_scalar(camera_forward(camera_get(state)), state->distance)));
}

void panel_viewport_orbit(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch) {
    const Vector3 target = target_get(state);
    camera_yaw(camera_get(state), yaw);
    camera_pitch(camera_get(state), pitch);
    target_set(state, target);
}

void panel_viewport_look(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch) {
    const Vector3 target = target_get(state);
    camera_rotation_euler_set(camera_get(state), (Vector3){{{pitch, yaw, 0.0f}}});
    target_set(state, target);
    engine_request_redraw();
}

void panel_viewport_zoom(PANEL_VIEWPORT_STATE* state, f32 factor) {
    if (factor <= 0.0f) return;
    const Vector3 target = target_get(state);
    const f32 distance = state->distance / factor;
    state->distance = YCLAMP(distance, DISTANCE_MIN, DISTANCE_MAX);
    target_set(state, target);
}

static Vector3 matrix_position(const Matrice4* m) {
    return (Vector3){{{m->data[12], m->data[13], m->data[14]}}};
}

static Vector3 matrix_axis(const Matrice4* m, u32 row) {
    return Vector3_normalized((Vector3){{{m->data[row * 4], m->data[row * 4 + 1], m->data[row * 4 + 2]}}});
}

static b8 mesh_box_get(const EDITOR* editor, ENTITY_HANDLE entity, Extents3D* out_box, Matrice4* out_transform) {
    if (!editor->viewport.render_scene || !yworld_has(editor->edit.tree->world, entity, editor->edit.tree->mesh_instance)) return false;
    const RENDER_INSTANCE_HANDLE instance = scene_tree_render_instance_get(editor->edit.tree, entity);
    return render_scene_instance_box_get(editor->viewport.render_scene, instance, out_box, out_transform);
}

static void extents_add(Extents3D* extents, b8* has_any, Vector3 point) {
    if (!*has_any) *extents = (Extents3D){.min = point, .max = point};
    *has_any = true;
    for (u32 i = 0; i < 3; ++i) {
        extents->min.elements[i] = YMIN(extents->min.elements[i], point.elements[i]);
        extents->max.elements[i] = YMAX(extents->max.elements[i], point.elements[i]);
    }
}

// An entity and everything below it. What has no mesh counts as a point.
static void extents_add_entity(const EDITOR* editor, ENTITY_HANDLE root, b8 only_meshes, Extents3D* extents, b8* has_any) {
    const SCENE_TREE* tree = editor->edit.tree;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        Extents3D box;
        Matrice4 transform;
        if (mesh_box_get(editor, entity, &box, &transform)) {
            for (u32 i = 0; i < 8; ++i) {
                const Vector3 corner = {{{i & 1u ? box.max.x : box.min.x, i & 2u ? box.max.y : box.min.y, i & 4u ? box.max.z : box.min.z}}};
                extents_add(extents, has_any, Vector3_transform(corner, transform));
            }
            continue;
        }
        const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, entity, tree->world_transform);
        if (world && !only_meshes) extents_add(extents, has_any, matrix_position(&world->matrix));
    }
}

void panel_viewport_focus(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!editor->edit.tree) return;
    Extents3D extents;
    b8 has_any = false;
    for (u32 i = 0; i < editor->edit.selection.count; ++i) extents_add_entity(editor, editor->edit.selection.entities[i], false, &extents, &has_any);
    if (!has_any && entity_handle_is_valid(editor->edit.root)) extents_add_entity(editor, editor->edit.root, true, &extents, &has_any);
    if (!has_any) return;
    const Vector3 center = Vector3_multiply_scalar(Vector3_add(extents.min, extents.max), 0.5f);
    f32 radius = Vector3_length(Vector3_sub(extents.max, extents.min)) * 0.5f;
    if (radius < 0.01f) radius = 1.0f;
    const f32 distance = radius * 1.15f / ysin(camera_get(state)->fov * 0.5f);
    state->distance = YCLAMP(distance, DISTANCE_MIN, DISTANCE_MAX);
    target_set(state, center);
    if (state->game_camera && state->view.size.x > 0.0f) {
        // In the middle of what the editor's panel leaves free.
        const EDITOR_VIEW view = editor_view_create(state->game_camera, state->view.size);
        const f32 aside = editor_view_length(&view, center, editor_game_panel_width(editor) * 0.5f * state->ui_scale);
        camera_go(state, Vector3_sub(view.position, Vector3_multiply_scalar(view.right, aside)));
    }
    engine_request_redraw();
}

// Where the scene's own camera is, if it has one.
static void view_choose(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (state->has_view || !editor->edit.tree) return;
    state->has_view = true;
    const SCENE_TREE* tree = editor->edit.tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->camera, tree->world_transform}});
    while (yquery_next(&query)) {
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        const Vector3 forward = Vector3_multiply_scalar(matrix_axis(&places[0].matrix, 2), -1.0f);
        camera_position_set(&state->camera, matrix_position(&places[0].matrix));
        camera_rotation_euler_set(&state->camera, (Vector3){{{asinf(YMAX(-0.999f, YMIN(forward.y, 0.999f))), yatan2(-forward.x, -forward.z), 0.0f}}});
        yquery_end(&query);
        break;
    }
}

void panel_viewport_view_write(const EDITOR* editor, char out_text[256]) {
    const PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const EDITOR_GIZMO* gizmo = &editor->gizmo;
    const Vector3 p = state->camera.position, r = state->camera.euler_rotation;
    snprintf(out_text, 256, "%g %g %g %g %g %g %g %d %d %d %g %g %g", (f64)p.x, (f64)p.y, (f64)p.z, (f64)r.x, (f64)r.y, (f64)state->distance, (f64)state->fly_speed,
             state->hides_grid, gizmo->is_local, gizmo->is_snapping, (f64)gizmo->snap_move, (f64)gizmo->snap_degrees, (f64)gizmo->snap_scale);
}

b8 panel_viewport_view_read(EDITOR* editor, const char* text) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    f32 v[10];
    i32 b[3];
    if (sscanf(text, "%f %f %f %f %f %f %f %d %d %d %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &b[0], &b[1], &b[2], &v[7], &v[8], &v[9]) != 13) return false;
    for (u32 i = 0; i < 10; ++i) if (!isfinite(v[i]) || (i >= 5 && v[i] <= 0.0f)) return false;
    camera_position_set(&state->camera, (Vector3){{{v[0], v[1], v[2]}}});
    camera_rotation_euler_set(&state->camera, (Vector3){{{v[3], v[4], 0.0f}}});
    state->distance = YCLAMP(v[5], DISTANCE_MIN, DISTANCE_MAX);
    state->fly_speed = v[6];
    state->hides_grid = b[0] != 0;
    gizmo->is_local = b[1] != 0;
    gizmo->is_snapping = b[2] != 0;
    gizmo->snap_move = v[7];
    gizmo->snap_degrees = v[8];
    gizmo->snap_scale = v[9];
    state->has_view = true;
    return true;
}

static b8 is_held(E_KEYS key) {
    return input_is_key_pressed(key);
}

static b8 shift_is_held(void) { return is_held(KEY_LSHIFT) || is_held(KEY_RSHIFT); }
static b8 control_is_held(void) { return is_held(KEY_LCONTROL) || is_held(KEY_RCONTROL); }
static b8 alt_is_held(void) { return is_held(KEY_LALT) || is_held(KEY_RALT); }

static void camera_drag(PANEL_VIEWPORT_STATE* state, f32 seconds) {
    f32 x, y;
    input_get_mouse_motion(&x, &y);
    if (state->drag == VIEWPORT_DRAG_ORBIT) {
        if (x != 0.0f || y != 0.0f) panel_viewport_orbit(state, -x * ORBIT_SPEED / state->ui_scale, -y * ORBIT_SPEED / state->ui_scale);
    } else if (state->drag == VIEWPORT_DRAG_PAN) {
        const f32 unit = state->distance * 2.0f * state->view.half_height / state->view.size.y;
        if (x == 0.0f && y == 0.0f) return;
        const Vector3 sideways = Vector3_multiply_scalar(state->view.right, -x * unit), upwards = Vector3_multiply_scalar(state->view.up, y * unit);
        camera_go(state, Vector3_add(state->camera.position, Vector3_add(sideways, upwards)));
    } else {
        if (x != 0.0f || y != 0.0f) {
            camera_yaw(&state->camera, -x * LOOK_SPEED / state->ui_scale);
            camera_pitch(&state->camera, -y * LOOK_SPEED / state->ui_scale);
            state->has_view = true;
        }
        const f32 ahead = (f32)is_held(KEY_W) - (f32)is_held(KEY_S), right = (f32)is_held(KEY_D) - (f32)is_held(KEY_A), up = (f32)is_held(KEY_E) - (f32)is_held(KEY_Q);
        if (ahead == 0.0f && right == 0.0f && up == 0.0f) return;
        const f32 way = state->fly_speed * seconds * (shift_is_held() ? 4.0f : 1.0f);
        Vector3 to = Vector3_add(Vector3_multiply_scalar(camera_forward(&state->camera), ahead), Vector3_multiply_scalar(camera_right(&state->camera), right));
        to.y += up;
        camera_go(state, Vector3_add(state->camera.position, Vector3_multiply_scalar(to, way)));
        engine_request_redraw();  // a held key makes no events
    }
}
//END Camera

//START Signs
typedef enum E_SIGN { SIGN_NONE = 0, SIGN_SUN, SIGN_LAMP, SIGN_CAMERA, SIGN_SOUND, SIGN_COUNT } E_SIGN;

// Which one an entity has, because nothing else shows where it is.
static E_SIGN sign_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    if (yworld_has(tree->world, entity, tree->directional_light)) return SIGN_SUN;
    if (yworld_has(tree->world, entity, tree->point_light)) return SIGN_LAMP;
    if (yworld_has(tree->world, entity, tree->camera)) return SIGN_CAMERA;
    // A model that makes a sound can be seen.
    return yworld_has(tree->world, entity, tree->audio_source) && !yworld_has(tree->world, entity, tree->mesh_instance) ? SIGN_SOUND : SIGN_NONE;
}

typedef struct SIGN_PLACE {
    ENTITY_HANDLE entity;
    E_SIGN sign;
    Vector2 point;
    f32 depth;
    Color color;
} SIGN_PLACE;

static u32 signs_find(const EDITOR* editor, SIGN_PLACE out_signs[SIGNS_MAX]) {
    const SCENE_TREE* tree = editor->edit.tree;
    const EDITOR_VIEW* view = &editor->viewport.view;
    const COMPONENT_ID types[SIGN_COUNT - 1] = {tree->directional_light, tree->point_light, tree->camera, tree->audio_source};
    u32 count = 0;
    for (u32 type = 0; type < SIGN_COUNT - 1; ++type) {
        YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {types[type], tree->world_transform}});
        while (yquery_next(&query)) {
            const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
            for (u32 i = 0; i < query.count && count < SIGNS_MAX; ++i) {
                const E_SIGN sign = sign_get(tree, query.entities[i]);
                const Vector3 position = matrix_position(&places[i].matrix);
                Vector2 point;
                // An entity with several of them has only its first one.
                if (sign != (E_SIGN)(type + 1) || !editor_view_project(view, position, &point)) continue;
                if (point.x < 0.0f || point.y < 0.0f || point.x > view->size.x || point.y > view->size.y) continue;
                out_signs[count++] = (SIGN_PLACE){query.entities[i], sign, point, Vector3_dot(Vector3_sub(position, view->position), view->forward), {{{1, 1, 1, 1}}}};
            }
        }
    }
    for (u32 i = 0; i < count; ++i) {
        const void* light = yworld_get(tree->world, out_signs[i].entity, types[out_signs[i].sign - 1]);
        if (out_signs[i].sign == SIGN_SUN) out_signs[i].color = ((const DIRECTIONAL_LIGHT_COMP*)light)->color;
        else if (out_signs[i].sign == SIGN_LAMP) out_signs[i].color = ((const POINT_LIGHT_COMP*)light)->color;
    }
    return count;
}

// Of the icon of a light, a camera or a sound, in UI units.
static f32 sign_size(void) { return editor_sizes()->icon_size * 1.25f; }

// Over the picture, whose corner is at x and y in the parent.
static void signs_build(const EDITOR* editor, const SIGN_PLACE* signs, u32 count, f32 x, f32 y) {
    static const char* const icons[SIGN_COUNT] = {"", UI_ICON_SUN, UI_ICON_LIGHTBULB, UI_ICON_VIDEO, UI_ICON_VOLUME_2};
    const PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const EDITOR_GIZMO* gizmo = &editor->gizmo;
    const f32 scale = state->ui_scale;
    UI_BOX* box = ui_box_make("##signs", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH | UI_BOX_FLAG_CLIP);
    if (!box) return;
    box->role = UI_ROLE_CUSTOM;
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->size[UI_AXIS_X] = UI_FIXED(state->view.size.x / scale);
    box->size[UI_AXIS_Y] = UI_FIXED(state->view.size.y / scale);
    if (!count && !gizmo->text[0]) return;
    UI_PAINT_LIST* paint = ui_paint_list_begin(count * 2 + 4);
    if (!paint) return;
    const UI_THEME* sizes = editor_sizes();
    const f32 sign = sign_size(), hint_height = sizes->font_size * 2.0f;
    for (u32 i = 0; i < count; ++i) {
        const f32 px = signs[i].point.x / scale, py = signs[i].point.y / scale;
        // Bright, whatever the light's strength.
        Color color = signs[i].color;
        const f32 brightest = YMAX(YMAX(color.r, color.g), YMAX(color.b, 0.001f));
        color = (Color){{{0.35f + 0.65f * color.r / brightest, 0.35f + 0.65f * color.g / brightest, 0.35f + 0.65f * color.b / brightest, 1.0f}}};
        if (edit_selection_contains(&editor->edit, signs[i].entity)) color = (Color){{{selected_color.x, selected_color.y, selected_color.z, 1.0f}}};
        ui_paint_circle(paint, px, py, sign * 0.72f, (Color){{{0.05f, 0.06f, 0.08f, 0.6f}}});
        ui_paint_text(paint, px - sign * 0.5f, py - sign * 0.6f, sign, color, icons[signs[i].sign]);
    }
    Vector2 center;
    if (gizmo->text[0] && editor_view_project(&state->view, gizmo->pivot_now, &center)) {
        // Above the line with the keys.
        const f32 font_size = sizes->font_size + 1.0f;
        const f32 px = center.x / scale + 18.0f, lowest = gizmo->is_quick ? state->view.size.y / scale - hint_height * 2.0f : center.y / scale + 22.0f;
        const f32 py = YMIN(center.y / scale + 22.0f, lowest);
        ui_paint_rect(paint, px - 7.0f, py - 4.0f, (f32)string_length(gizmo->text) * font_size * 0.543f + 14.0f, font_size * 1.72f, 5.0f, (Color){{{0.05f, 0.06f, 0.08f, 0.8f}}});
        ui_paint_text(paint, px, py, font_size, (Color){{{1, 1, 1, 1}}}, gizmo->text);
    }
    if (gizmo->is_quick) {
        static const char* const hint = "Click: keep    Esc: back    X Y Z: axis    Shift+X Y Z: plane    0-9: exact    Ctrl: steps    Shift: slow";
        const f32 top = state->view.size.y / scale - hint_height;
        ui_paint_rect(paint, 0.0f, top, state->view.size.x / scale, hint_height, 0.0f, (Color){{{0.05f, 0.06f, 0.08f, 0.8f}}});
        ui_paint_text(paint, 10.0f, top + sizes->font_size * 0.38f, sizes->font_size, (Color){{{1, 1, 1, 1}}}, hint);
    }
    box->paint = paint;
}
//END Signs

//START Picking
static void selection_pick(EDITOR* editor, ENTITY_HANDLE entity, b8 adds) {
    if (!entity_handle_is_valid(entity)) {
        if (!adds) edit_selection_clear(&editor->edit);
    } else if (adds) {
        edit_selection_toggle(&editor->edit, entity);
    } else {
        edit_selection_set(&editor->edit, entity);
    }
    engine_request_redraw();
}

static void pick_begin(EDITOR* editor, const SIGN_PLACE* signs, u32 sign_count, Vector2 point, b8 adds) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    // A new click is what the user wants now.
    state->pick_request = 0;
    editor_gizmo_point_leave(&editor->gizmo);
    const SIGN_PLACE* found = 0;
    // As large as other things that are pressed, also if the sign looks smaller.
    const f32 reach = YMAX(sign_size() * 0.72f, editor_sizes()->control_height * 0.5f) * state->ui_scale;
    for (u32 i = 0; i < sign_count; ++i) {
        const f32 x = signs[i].point.x - point.x, y = signs[i].point.y - point.y;
        if (x * x + y * y <= reach * reach && (!found || signs[i].depth < found->depth)) found = &signs[i];
    }
    if (found) {
        selection_pick(editor, found->entity, adds);
        return;
    }
    if (!state->render_scene) return;
    state->pick_adds = adds;
    const Vector4 viewport = {{{0.0f, 0.0f, state->view.size.x, state->view.size.y}}};
    state->pick_request = render_view_pick_request(state->render_scene, camera_get(state), viewport, (i32)point.x, (i32)point.y);
}

static void pick_finish(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    u32 id;
    if (!state->pick_request || !render_view_pick_answer_get(state->pick_request, &id)) return;
    state->pick_request = 0;
    const RENDER_INSTANCE_HANDLE instance = render_scene_instance_from_pick(state->render_scene, id);
    selection_pick(editor, scene_tree_entity_from_instance(editor->edit.tree, instance), state->pick_adds);
}
//END Picking

//START Input
typedef struct VIEW_POINTER {
    Vector2 point;  // pixels of the picture
    b8 is_over, is_pressed, is_down;
} VIEW_POINTER;

// Moves along the ground as the camera sees it, or up and down.
static void nudge_update(EDITOR* editor) {
    const f32 right = (f32)input_is_key_just_pressed(KEY_RIGHT) - (f32)input_is_key_just_pressed(KEY_LEFT);
    const f32 ahead = (f32)input_is_key_just_pressed(KEY_UP) - (f32)input_is_key_just_pressed(KEY_DOWN);
    const f32 up = (f32)input_is_key_just_pressed(KEY_PAGEUP) - (f32)input_is_key_just_pressed(KEY_PAGEDOWN);
    if (right == 0.0f && ahead == 0.0f && up == 0.0f) return;
    const EDITOR_VIEW* view = &editor->viewport.view;
    const f32 step = editor->gizmo.snap_move * (shift_is_held() ? 10.0f : 1.0f);
    // The axis that is nearest to the camera's right, and the other one of the ground.
    const Vector3 r = view->right;
    const Vector3 side = yabs(r.x) >= yabs(r.z) ? (Vector3){{{r.x < 0.0f ? -1.0f : 1.0f, 0, 0}}} : (Vector3){{{0, 0, r.z < 0.0f ? -1.0f : 1.0f}}};
    const Vector3 front = Vector3_cross(Vector3_up(), side);
    Vector3 distance = Vector3_add(Vector3_multiply_scalar(side, right * step), Vector3_multiply_scalar(front, ahead * step));
    distance.y += up * step;
    editor_gizmo_nudge(editor, distance);
}

void panel_viewport_select_all(EDITOR* editor) {
    const SCENE_TREE* tree = editor->edit.tree;
    if (!tree || !entity_handle_is_valid(editor->edit.root)) return;
    edit_selection_set(&editor->edit, ENTITY_HANDLE_INVALID);
    for (ENTITY_HANDLE entity = scene_tree_next(tree, editor->edit.root, editor->edit.root); entity_handle_is_valid(entity); entity = scene_tree_next(tree, editor->edit.root, entity)) {
        edit_selection_add(&editor->edit, entity);
    }
    engine_request_redraw();
}

static b8 hidden_set(EDITOR* editor, ENTITY_HANDLE root, b8 is_hidden) {
    const SCENE_TREE* tree = editor->edit.tree;
    b8 has_any = false;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, entity, tree->mesh_instance);
        if (!mesh || mesh->is_hidden == is_hidden) continue;
        has_any |= scene_undo_property_set(editor->edit.undo, entity, tree->mesh_instance, yname_hash("is_hidden"), &is_hidden);
    }
    return has_any;
}

b8 panel_viewport_hide_selected(EDITOR* editor) {
    if (!editor->edit.undo || !editor->edit.selection.count) return false;
    editor_edits_finish(editor);
    if (!yundo_group_begin(editor->edit.journal, "Hide")) return false;
    b8 has_any = false;
    for (u32 i = 0; i < editor->edit.selection.count; ++i) has_any |= hidden_set(editor, editor->edit.selection.entities[i], true);
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return has_any;
}

b8 panel_viewport_show_all(EDITOR* editor) {
    if (!editor->edit.undo || !entity_handle_is_valid(editor->edit.root)) return false;
    editor_edits_finish(editor);
    if (!yundo_group_begin(editor->edit.journal, "Show All")) return false;
    const b8 has_any = hidden_set(editor, editor->edit.root, false);
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return has_any;
}

b8 panel_viewport_reset(EDITOR* editor, E_EDITOR_TOOL tool) {
    static const char* const labels[EDITOR_TOOL_COUNT] = {"", "Reset Position", "Reset Rotation", "Reset Scale"};
    static const char* const names[EDITOR_TOOL_COUNT] = {"", "position", "rotation", "scale"};
    const SCENE_TREE* tree = editor->edit.tree;
    if (!editor->edit.undo || !editor->edit.selection.count || tool == EDITOR_TOOL_SELECT) return false;
    editor_edits_finish(editor);
    const TRANSFORM_COMP none = TRANSFORM_COMP_DEFAULT;
    const void* const values[EDITOR_TOOL_COUNT] = {0, &none.position, &none.rotation, &none.scale};
    if (!yundo_group_begin(editor->edit.journal, labels[tool])) return false;
    b8 has_any = false;
    for (u32 i = 0; i < editor->edit.selection.count; ++i) {
        if (!yworld_has(tree->world, editor->edit.selection.entities[i], tree->transform)) continue;
        has_any |= scene_undo_property_set(editor->edit.undo, editor->edit.selection.entities[i], tree->transform, yname_hash(names[tool]), values[tool]);
    }
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return has_any;
}

static void quick_begin(EDITOR* editor, u64 focus, E_EDITOR_TOOL tool, Vector2 pointer, b8 is_in_step) {
    if (!editor_gizmo_quick_begin(editor, &editor->viewport.view, tool, pointer, is_in_step)) return;
    // Typed numbers come only to something with the focus, and Enter isn't for a button elsewhere.
    ui_focus_set(focus);
}

//START Add menu
ENTITY_HANDLE panel_viewport_create(EDITOR* editor, E_EDIT_PRESET preset, const EDITOR_PLACE* place) {
    editor_edits_finish(editor);
    Vector3 position = place->position;
    Extents3D box;
    // A box stands on the surface. Lights and the like would be half in it, and light nothing.
    if (preset == EDIT_PRESET_MESH && editor_place_box_get(editor, SCENE_BOX_MESH, &box)) position = editor_place_stand(place, &box);
    else if (preset != EDIT_PRESET_EMPTY && preset != EDIT_PRESET_MESH) position = Vector3_add(position, Vector3_multiply_scalar(place->normal, YMIN(1.0f, place->room * 0.5f)));
    const ENTITY_HANDLE entity = edit_create_at(&editor->edit, preset, editor->edit.root, &position);
    if (entity_handle_is_valid(entity)) editor->assets.is_active = false;  // the Inspector shows it, not a file
    engine_request_redraw();
    return entity;
}

static void add_menu_open(EDITOR* editor, Vector2 pointer) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    state->add_place = editor_place_find(editor, &state->view, pointer, editor->gizmo.is_snapping);
    editor_place_models_free(editor);
    ui_popup_open(ui_id_from_label("##viewport_add"));
}

static void add_menu_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!ui_menu_begin("##viewport_add", state->add_anchor)) return;
    E_EDIT_PRESET preset;
    const char* path = 0;
    const b8 is_chosen = panel_scene_tree_presets_build(0, &preset);
    if (editor->has_project && ui_submenu_begin("Scene or Model")) {
        if (!editor->dialog) editor->dialog_entity = editor->edit.root;
        path = editor_scene_items_build(editor, EDITOR_DIALOG_SCENE_ADD);
        ui_submenu_end();
    }
    ui_menu_end();
    if (is_chosen) panel_viewport_create(editor, preset, &state->add_place);
    if (path) {
        ASSET_INFO info;
        ASSET_REGISTRY* registry = resource_system_registry();
        f32 way = 0.0f;
        Vector3 position = state->add_place.position;
        if (registry && asset_registry_find(registry, path, "", &info)) position = editor_assets_place_next(editor, &info, &state->add_place, Vector3_zero(), &way);
        editor_scene_add_at(editor, path, editor->edit.root, ENTITY_HANDLE_INVALID, &position);
        editor_place_models_free(editor);
    }
}
//END Add menu

static const E_KEYS quick_keys[EDITOR_TOOL_COUNT] = {(E_KEYS)0, KEY_G, KEY_R, KEY_S};

// As in Blender, for the editor's own viewport: in a game, letters move its camera.
static void blender_keys_update(EDITOR* editor, u64 focus, Vector2 pointer) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    // From the front, the right and above. With Ctrl from the other side.
    const f32 other = editor->key_control ? 1.0f : 0.0f, top = deg_to_rad(89.0f), turn = deg_to_rad(15.0f);
    if (input_is_key_just_pressed(KEY_NUMPAD1)) panel_viewport_look(state, Y_PI * other, 0.0f);
    if (input_is_key_just_pressed(KEY_NUMPAD3)) panel_viewport_look(state, Y_HALF_PI * (1.0f - 2.0f * other), 0.0f);
    if (input_is_key_just_pressed(KEY_NUMPAD7)) panel_viewport_look(state, 0.0f, top * (2.0f * other - 1.0f));
    if (editor->key_control) return;
    const f32 yaw = (f32)input_is_key_just_pressed(KEY_NUMPAD6) - (f32)input_is_key_just_pressed(KEY_NUMPAD4);
    const f32 pitch = (f32)input_is_key_just_pressed(KEY_NUMPAD2) - (f32)input_is_key_just_pressed(KEY_NUMPAD8);
    if (yaw != 0.0f || pitch != 0.0f) panel_viewport_orbit(state, yaw * turn, pitch * turn);

    const b8 is_alt = editor->key_alt, is_shift = editor->key_shift;
    for (u32 i = EDITOR_TOOL_MOVE; i < EDITOR_TOOL_COUNT; ++i) {
        if (!input_is_key_just_pressed(quick_keys[i])) continue;
        if (is_alt) panel_viewport_reset(editor, (E_EDITOR_TOOL)i);
        else if (!is_shift) quick_begin(editor, focus, (E_EDITOR_TOOL)i, pointer, false);
        else if (i == EDITOR_TOOL_MOVE) state->hides_grid = !state->hides_grid;
        return;
    }
    // Moving is above: it has the numbers and axes of a quick action.
    const E_PANE_KEY key = editor_pane_key_pressed(editor);
    if (key == PANE_KEY_FOCUS) panel_viewport_focus(editor);
    else if (key == PANE_KEY_SELECT_ALL) panel_viewport_select_all(editor);
    else if (key == PANE_KEY_SELECT_NONE) edit_selection_set(&editor->edit, ENTITY_HANDLE_INVALID);
    else if (key == PANE_KEY_HIDE) panel_viewport_hide_selected(editor);
    else if (key == PANE_KEY_SHOW_ALL) panel_viewport_show_all(editor);
    else if (key == PANE_KEY_ADD && editor->edit.undo) add_menu_open(editor, pointer);
    else if (key == PANE_KEY_DELETE && editor->edit.selection.count) edit_selection_delete(&editor->edit);
    if (key == PANE_KEY_DUPLICATE && editor->edit.journal && editor->edit.selection.count) {
        // The copy and its move are one step. If the move is taken back, the copy stays where the first one is.
        editor_edits_finish(editor);
        if (!yundo_group_begin(editor->edit.journal, "Duplicate")) return;
        editor->assets.is_active = false;  // the entities, not a file that was clicked last
        if (!editor_duplicate(editor)) {
            yundo_group_end(editor->edit.journal);
            return;
        }
        if (editor->edit.is_document) scene_tree_update(editor->edit.tree);  // the copies have no place in the world yet
        quick_begin(editor, focus, EDITOR_TOOL_MOVE, pointer, true);
    }
}

// While one runs.
static void quick_keys_update(EDITOR* editor) {
    static const E_KEYS axes[3] = {KEY_X, KEY_Y, KEY_Z};
    for (u32 i = EDITOR_TOOL_MOVE; i < EDITOR_TOOL_COUNT; ++i) {
        if (input_is_key_just_pressed(quick_keys[i])) editor_gizmo_quick_begin(editor, &editor->viewport.view, (E_EDITOR_TOOL)i, editor->gizmo.quick_last, false);
    }
    for (u32 i = 0; i < 3; ++i) {
        if (input_is_key_just_pressed(axes[i])) editor_gizmo_quick_axis(editor, (E_GIZMO_HANDLE)((editor->key_shift ? GIZMO_HANDLE_YZ : GIZMO_HANDLE_X) + i));
    }
    u32 count = 0;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].type == UI_KEY_EVENT_CHAR) editor_gizmo_quick_type(editor, events[i].codepoint);
        else if (events[i].type == UI_KEY_EVENT_KEY && events[i].key == UI_KEY_BACKSPACE) editor_gizmo_quick_type(editor, '\b');
    }
}

static b8 enter_is_pressed(void) {
    u32 count = 0;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count; ++i) if (events[i].type == UI_KEY_EVENT_KEY && events[i].key == UI_KEY_ENTER) return true;
    return false;
}

static void keys_update(EDITOR* editor, u64 focus, Vector2 pointer) {
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    if (editor_is_typing() || editor_gizmo_is_dragging(gizmo)) return;
    if (!editor->is_embedded) blender_keys_update(editor, focus, pointer);
    if (editor->key_control || editor->key_alt || editor_gizmo_is_dragging(gizmo)) return;
    // In a game, letters can still move its camera.
    static const E_KEYS letters[] = {KEY_Q, KEY_W, KEY_E};
    for (u32 i = 0; i < EDITOR_TOOL_COUNT; ++i) {
        if ((!editor->is_embedded && i < 3 && input_is_key_just_pressed(letters[i])) || (i && input_is_key_just_pressed((E_KEYS)(KEY_0 + i)))) gizmo->tool = (E_EDITOR_TOOL)i;
    }
    if (input_is_key_just_pressed(KEY_T)) gizmo->is_local = !gizmo->is_local;
    if (input_is_key_just_pressed(KEY_Y)) gizmo->is_snapping = !gizmo->is_snapping;
    if (editor->is_embedded && input_is_key_just_pressed(KEY_F)) panel_viewport_focus(editor);
    if (!editor->is_embedded && !ui_list_is_focused()) nudge_update(editor);  // a game turns its camera with the arrows
}

// Gizmo and picking. The pointer is the gizmo's first.
static void pointer_update(EDITOR* editor, const VIEW_POINTER* pointer, const SIGN_PLACE* signs, u32 sign_count) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const b8 is_quick = editor->gizmo.is_quick;
    const EDITOR_GIZMO_INPUT input = {
        .pointer = pointer->point,
        .is_over = pointer->is_over && !state->drag,
        .is_pressed = pointer->is_pressed && !state->drag,
        .is_down = pointer->is_down,
        .is_cancelled = input_is_key_just_pressed(KEY_ESCAPE) || !input_has_focus() || (is_quick && input_is_button_just_pressed(BUTTON_RIGHT)),
        .is_confirmed = is_quick && (input_is_button_just_pressed(BUTTON_LEFT) || enter_is_pressed()),
        .is_slow = shift_is_held(),
        .inverts_snap = control_is_held(),
        .ui_scale = state->ui_scale};
    const b8 is_taken = editor_gizmo_update(editor, &state->view, &input);
    if (is_taken || state->drag) {
        state->can_click = false;
        return;
    }
    if (pointer->is_pressed && pointer->is_over) {
        state->can_click = true;
        state->press_point = pointer->point;
    }
    if (!state->can_click) return;
    const f32 x = pointer->point.x - state->press_point.x, y = pointer->point.y - state->press_point.y, reach = CLICK_DISTANCE * state->ui_scale;
    if (x * x + y * y > reach * reach) state->can_click = false;
    if (pointer->is_down || !state->can_click) return;
    state->can_click = false;
    pick_begin(editor, signs, sign_count, state->press_point, shift_is_held());
}
//END Input

//START Dropping
// Assets that are dragged over the picture. Shows where they would be, and puts them there.
static void drop_update(EDITOR* editor, const UI_BOX* box, Vector2 point) {
    EDITOR_ASSETS* assets = &editor->assets;
    u64 dropped;
    const b8 is_over = ui_drop_target_is_over(box, EDITOR_DRAG_ASSET) && editor_assets_dragged_fits_scene(editor);
    const b8 is_dropped = ui_drop_target(box, EDITOR_DRAG_ASSET, &dropped);
    if (!is_over && !is_dropped) return;
    const EDITOR_VIEW* view = &editor->viewport.view;
    ASSET_INFO info;
    // A material needs what is really there.
    const b8 is_material = editor_assets_dragged_find(editor, ASSET_TYPE_MATERIAL, &info);
    const b8 snaps = editor->gizmo.is_snapping != control_is_held() && !is_material;
    EDITOR_PLACE place = editor_place_find(editor, view, point, snaps);
    place.slot = shift_is_held() ? YNAME_NONE : editor_place_slot(editor, &place);
    Vector3 sideways = {{{view->right.x, 0.0f, view->right.z}}};
    sideways = Vector3_length_squared(sideways) > 1e-6f ? Vector3_normalized(sideways) : (Vector3){{{1.0f, 0.0f, 0.0f}}};
    if (is_dropped) {
        editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &place, sideways);
        editor_place_models_free(editor);
        return;
    }
    if (is_material) editor_preview_material(editor, place.entity, place.slot, info.id);
    ASSET_INFO other;
    assets->has_place = !is_material || editor_assets_dragged_find(editor, ASSET_TYPE_MODEL, &other) || editor_assets_dragged_find(editor, ASSET_TYPE_SCENE, &other);
    assets->place = place;
    assets->sideways = sideways;
}

// Which way the surface looks. What is dragged stands there already (editor_preview.h).
static void place_draw(const EDITOR* editor) {
    const EDITOR_PLACE* place = &editor->assets.place;
    const PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!editor->assets.has_place) return;
    const DEBUG_LINE_STYLE style = {.color = selected_color, .width = 2.0f * state->ui_scale, .overlay = true};
    const f32 size = editor_view_length(&state->view, place->position, 14.0f * state->ui_scale);
    debug_circle(place->position, place->normal, size, &style);
    debug_line(place->position, Vector3_add(place->position, Vector3_multiply_scalar(place->normal, size * 1.6f)), &style);
}

void panel_viewport_game_drop_update(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!state->is_shown || !editor->edit.tree) return;
    const f32 left = editor_game_panel_width(editor);
    const UI_RECT window = ui_box_root()->rect;
    // Only its place counts.
    UI_BOX area = {0};
    area.rect = (UI_RECT){left, 0.0f, window.w - left, window.h};
    const Vector2 local = ui_box_local_pointer(&area);
    drop_update(editor, &area, (Vector2){{{(local.x + left) * state->ui_scale, local.y * state->ui_scale}}});
}
//END Dropping

//START Building
static b8 tool_button(const char* key, const char* icon, const char* tip, b8 is_on) {
    const b8 is_clicked = editor_icon_button(key, icon, tip);
    UI_BOX* box = ui_last_box();
    if (box && is_on) {
        box->style.background = ui_selected_background();
        box->style.border_color = box->style.border_width > 0.0f ? ui_theme_get()->accent : box->style.border_color;
        box->style.text_color = ui_theme_get()->button_text;
    }
    return is_clicked;
}

void panel_viewport_tools_build(EDITOR* editor) {
    static const char* const icons[EDITOR_TOOL_COUNT] = {UI_ICON_MOUSE_POINTER_2, UI_ICON_MOVE_3D, UI_ICON_ROTATE_3D, UI_ICON_SCALE_3D};
    static const char* const tips[EDITOR_TOOL_COUNT] = {"Select (Q)", "Move (W or 1), or right away with G", "Rotate (E or 2), or right away with R", "Scale (3), or right away with S"};
    static const char* const game_tips[EDITOR_TOOL_COUNT] = {"Select", "Move (1)", "Rotate (2)", "Scale (3)"};
    static const char* const keys[EDITOR_TOOL_COUNT] = {"tool_select", "tool_move", "tool_rotate", "tool_scale"};
    EDITOR_GIZMO* gizmo = &editor->gizmo;
    UI_BOX* row = ui_row_begin("viewport_tools");
    if (row) {
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.gap = editor_sizes()->gap_small;
        row->layout.cross_align = UI_ALIGN_CENTER;
        row->layout.wrap = 1;
    }
    editor_tools_begin("tools_gizmo");
    for (u32 i = 0; i < EDITOR_TOOL_COUNT; ++i) {
        if (!tool_button(keys[i], icons[i], editor->is_embedded ? game_tips[i] : tips[i], gizmo->tool == i)) continue;
        editor_gizmo_finish(editor);
        gizmo->tool = (E_EDITOR_TOOL)i;
    }
    editor_tools_end();
    if (ui_button_key("tool_space", gizmo->is_local ? UI_ICON_BOX " Local" : UI_ICON_GLOBE " World")) gizmo->is_local = !gizmo->is_local;
    editor_tool_style(ui_last_box());
    ui_tooltip("Along the entity's own axes or the world's (T)");
    if (tool_button("tool_snap", UI_ICON_MAGNET, "In steps (Y). Ctrl turns it around while dragging", gizmo->is_snapping)) gizmo->is_snapping = !gizmo->is_snapping;
    // The step of the tool that is chosen.
    f32* step = gizmo->tool == EDITOR_TOOL_ROTATE ? &gizmo->snap_degrees : gizmo->tool == EDITOR_TOOL_SCALE ? &gizmo->snap_scale : &gizmo->snap_move;
    static const char* const step_keys[EDITOR_TOOL_COUNT] = {"step_move", "step_move", "step_rotate", "step_scale"};
    ui_number_input(step_keys[gizmo->tool], step, 0.001f, gizmo->tool == EDITOR_TOOL_ROTATE ? 180.0f : 1000.0f, gizmo->tool == EDITOR_TOOL_ROTATE ? 1.0f : 0.05f);
    UI_BOX* field = ui_last_box();
    if (field) field->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 6.0f);
    ui_tooltip(gizmo->tool == EDITOR_TOOL_ROTATE ? "Step in degrees" : "Step");
    editor_tools_begin("tools_view");
    if (!editor->is_embedded && tool_button("tool_grid", UI_ICON_GRID_3X3, "Grid (Shift+G)", !editor->viewport.hides_grid)) editor->viewport.hides_grid = !editor->viewport.hides_grid;
    if (!editor->is_embedded && tool_button("tool_performance", UI_ICON_GAUGE, "How fast it runs (F3): frame rate, detailed, hidden. While it is shown, the editor draws all the time", performance_overlay_get() != PERFORMANCE_OVERLAY_HIDDEN)) performance_overlay_next();
    if (tool_button("tool_focus", UI_ICON_FOCUS, "Look at the selection (F)", false)) panel_viewport_focus(editor);
    editor_tools_end();
    ui_row_end();
}

static f32 seconds_get(PANEL_VIEWPORT_STATE* state) {
    if (state->clock.start_time != 0.0) clock_update(&state->clock);
    const f32 seconds = (f32)state->clock.elapsed;
    clock_start(&state->clock);
    return YMIN(seconds, 0.1f);  // it may have been idle
}

static void camera_input_update(PANEL_VIEWPORT_STATE* state, const UI_BOX* box, b8 is_over, b8* is_left_taken) {
    const f32 seconds = seconds_get(state);
    if (!state->drag && is_over) {
        if (input_is_button_just_pressed(BUTTON_RIGHT)) state->drag = VIEWPORT_DRAG_FLY;
        else if (input_is_button_just_pressed(BUTTON_MIDDLE)) state->drag = shift_is_held() ? VIEWPORT_DRAG_PAN : VIEWPORT_DRAG_ORBIT;
        else if (alt_is_held() && input_is_button_just_pressed(BUTTON_LEFT)) state->drag = VIEWPORT_DRAG_ORBIT;
        if (state->drag) {
            input_mouse_lock(true);
            ui_focus_set(box->id);  // what was typed elsewhere is done
        }
    }
    if (state->drag) {
        const b8 is_held_down = state->drag == VIEWPORT_DRAG_FLY ? input_is_button_pressed(BUTTON_RIGHT) : input_is_button_pressed(BUTTON_MIDDLE) || input_is_button_pressed(BUTTON_LEFT);
        if (!is_held_down || !input_has_focus()) drag_end(state);
        else camera_drag(state, seconds);
    }
    *is_left_taken = state->drag != VIEWPORT_DRAG_NONE;
    UI_ZOOM zoom;
    if (!ui_box_zoom(box, &zoom)) return;
    if (state->drag == VIEWPORT_DRAG_FLY) {
        const f32 speed = state->fly_speed * zoom.factor;
        state->fly_speed = YCLAMP(speed, 0.05f, 2000.0f);
    } else {
        panel_viewport_zoom(state, zoom.factor);
        if (zoom.pan.x != 0.0f || zoom.pan.y != 0.0f) panel_viewport_orbit(state, -zoom.pan.x * ORBIT_SPEED, -zoom.pan.y * ORBIT_SPEED);
    }
}

void panel_viewport_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    editor_scene_tabs_build(editor);
    if (!editor->edit.tree) {
        ui_paragraph("No scene is open.");
        return;
    }
    if (!state->render_scene) {
        panel_viewport_tools_build(editor);
        ui_paragraph("There is no picture of the scene here.");
        return;
    }
    if (!state->texture) {
        state->texture = camera_texture_create(&(CAMERA_TEXTURE_CONFIG){.scene = state->render_scene, .camera = &state->camera, .shows_debug_lines = true});
        if (!state->texture) return;
    }
    view_choose(editor);
    pick_finish(editor);
    panel_viewport_tools_build(editor);

    UI_BOX* area = ui_column_begin("viewport_area");
    if (!area) return;
    area->size[UI_AXIS_X] = area->size[UI_AXIS_Y] = UI_GROW(1);
    area->flags |= UI_BOX_FLAG_CLIP;
    const f32 scale = state->ui_scale = ui_system_scale_get();
    const UI_RECT rect = ui_viewport("viewport", camera_texture_ui_get(state->texture), 0.0f, 0.0f);
    UI_BOX* box = ui_last_box();
    box->flags |= UI_BOX_FLAG_CLICKABLE;
    box->aria_label = "Scene";
    const u32 width = (u32)(rect.w * scale + 0.5f), height = (u32)(rect.h * scale + 0.5f);
    if (width && height) {
        camera_texture_size_set(state->texture, width, height);
        state->view = editor_view_create(&state->camera, (Vector2){{{(f32)width, (f32)height}}});
        const UI_SIGNAL signal = ui_box_signal(box);
        if (signal.press_started) ui_focus_set(box->id);
        // The arrows were for a list until the pointer came here.
        else if (signal.hovered && !editor->is_embedded && ui_context_get_current()->pointer_has_moved && ui_list_is_focused()) ui_focus_set(UI_ID_NONE);
        b8 is_left_taken;
        camera_input_update(state, box, signal.hovered, &is_left_taken);
        // The keys belong to the viewport while the pointer is over it, or after it was clicked.
        const Vector2 at = ui_box_local_pointer(box);
        if (editor->gizmo.is_quick) quick_keys_update(editor);
        else if ((signal.hovered || (signal.focused && !editor_pane_key_is_elsewhere(editor))) && !state->drag && ui_popup_top() == UI_ID_NONE) {
            state->add_anchor = (Vector2){{{rect.x + at.x, rect.y + at.y}}};
            keys_update(editor, box->id, (Vector2){{{at.x * scale, at.y * scale}}});
        }
        add_menu_build(editor);
        // With where the camera is now.
        state->view = editor_view_create(&state->camera, state->view.size);
        state->is_shown = true;

        static SIGN_PLACE signs[SIGNS_MAX];
        const u32 sign_count = signs_find(editor, signs);
        const Vector2 local = ui_box_local_pointer(box);
        // A quick click can start and end in one frame.
        const b8 is_pressed = signal.press_started || (signal.clicked && !signal.activated && !state->was_down);
        state->was_down = signal.pressed;
        const VIEW_POINTER pointer = {
            .point = {{{local.x * scale, local.y * scale}}},
            .is_over = signal.hovered && !is_left_taken,
            .is_pressed = is_pressed && !is_left_taken,
            .is_down = signal.pressed};
        pointer_update(editor, &pointer, signs, sign_count);
        signs_build(editor, signs, sign_count, 0.0f, 0.0f);
        drop_update(editor, box, pointer.point);
        performance_overlay_build();
    } else {
        engine_request_redraw();  // its place is known after the first frame
    }
    ui_column_end();
}

void panel_viewport_quick_cover_build(EDITOR* editor) {
    if (!editor->gizmo.is_quick) return;
    UI_BOX* cover = ui_panel_begin("quick_cover", 0);
    if (!cover) return;
    cover->flags |= UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE;
    cover->size[UI_AXIS_X] = cover->size[UI_AXIS_Y] = UI_GROW(1);
    cover->style.background = cover->style.border_color = (Color){0};
    cover->style.corner_radius = cover->style.border_width = 0.0f;
    ui_panel_end();
}

void panel_viewport_game_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    PLATFORM_WINDOW_INFO window;
    if (!editor->edit.tree || !state->game_camera || !state->render_scene || !platform_window_info_get(platform_window_main_get(), &window) || !window.width || !window.height) return;
    pick_finish(editor);
    state->ui_scale = ui_system_scale_get();
    state->view = editor_view_create(state->game_camera, (Vector2){{{(f32)window.width, (f32)window.height}}});
    state->is_shown = true;
    static SIGN_PLACE signs[SIGNS_MAX];
    const u32 sign_count = signs_find(editor, signs);
    i32 x, y;
    input_get_mouse_position(&x, &y);
    const b8 is_over = !ui_wants_pointer() && !input_mouse_locked();
    if (is_over) keys_update(editor, 0, (Vector2){0});
    const VIEW_POINTER pointer = {
        .point = {{{(f32)x, (f32)y}}},
        .is_over = is_over,
        .is_pressed = is_over && input_is_button_just_pressed(BUTTON_LEFT),
        .is_down = input_is_button_pressed(BUTTON_LEFT)};
    pointer_update(editor, &pointer, signs, sign_count);
    signs_build(editor, signs, sign_count, 0.0f, 0.0f);
}
//END Building

//START Lines
static f32 fade_get(Vector2 way, f32 reach) {
    const f32 t = 1.0f - ysqrt(way.x * way.x + way.y * way.y) / reach;
    return t > 0.0f ? t * t : 0.0f;
}

// Squares of 1, 10, 100... units around the camera, that fade out before their edge can be seen. Farther up, larger ones appear.
static void grid_draw(const PANEL_VIEWPORT_STATE* state) {
    enum { CELLS = 40, PARTS = 10 };
    const Vector3 eye = state->view.position;
    const f32 height = YMAX(yabs(eye.y), 1.0f);
    const f32 level = log10f(height / 4.0f), whole = floorf(YMAX(level, 0.0f));
    const f32 cell = powf(10.0f, whole), blend = level > 0.0f ? level - whole : 0.0f;
    for (u32 size_index = 0; size_index < 2; ++size_index) {
        const f32 size = size_index ? cell * 10.0f : cell, reach = size * CELLS;
        const f32 strength = size_index ? 0.65f : 0.45f * (1.0f - blend);
        const f32 center_x = floorf(eye.x / size + 0.5f), center_z = floorf(eye.z / size + 0.5f);
        for (i32 i = -CELLS; i <= CELLS; ++i) {
            for (u32 direction = 0; direction < 2; ++direction) {
                const f32 number = (direction ? center_x : center_z) + (f32)i;
                // The larger squares have these lines.
                if (!size_index && fmodf(number, 10.0f) == 0.0f) continue;
                const b8 is_axis = number == 0.0f;
                for (i32 part = -PARTS; part < PARTS; ++part) {
                    const f32 fixed = number * size, step = reach / PARTS;
                    const f32 start = (direction ? center_z : center_x) * size + (f32)part * step;
                    const f32 middle = start + step * 0.5f;
                    const f32 fade = fade_get(direction ? (Vector2){{{fixed - eye.x, middle - eye.z}}} : (Vector2){{{middle - eye.x, fixed - eye.z}}}, reach);
                    const f32 alpha = (is_axis ? 0.8f : strength) * fade;
                    if (alpha < 0.01f) continue;
                    // z is left to right as seen along x.
                    Vector4 color = {{{0.52f, 0.54f, 0.58f, alpha}}};
                    if (is_axis) color = direction ? (Vector4){{{0.25f, 0.5f, 0.95f, alpha}}} : (Vector4){{{0.9f, 0.3f, 0.35f, alpha}}};
                    const DEBUG_LINE_STYLE style = {.color = color, .width = (is_axis ? 2.0f : 1.0f) * state->ui_scale};
                    if (direction) debug_line((Vector3){{{fixed, 0, start}}}, (Vector3){{{fixed, 0, start + step}}}, &style);
                    else debug_line((Vector3){{{start, 0, fixed}}}, (Vector3){{{start + step, 0, fixed}}}, &style);
                }
            }
        }
    }
}

static void camera_lines_draw(const Matrice4* m, const CAMERA_COMP* camera, const DEBUG_LINE_STYLE* style) {
    const Vector3 eye = matrix_position(m), right = matrix_axis(m, 0), up = matrix_axis(m, 1), back = matrix_axis(m, 2);
    // Not to the far end, which can be kilometres away.
    const f32 depth = YMIN(camera->far_clip, 2.0f), half = ytan(deg_to_rad(camera->fov_degrees) * 0.5f) * depth, half_width = half * 16.0f / 9.0f;
    Vector3 corners[4];
    for (u32 i = 0; i < 4; ++i) {
        const f32 x = i == 0 || i == 3 ? -half_width : half_width, y = i < 2 ? -half : half;
        corners[i] = Vector3_add(Vector3_sub(eye, Vector3_multiply_scalar(back, depth)), Vector3_add(Vector3_multiply_scalar(right, x), Vector3_multiply_scalar(up, y)));
    }
    for (u32 i = 0; i < 4; ++i) {
        debug_line(eye, corners[i], style);
        debug_line(corners[i], corners[(i + 1) % 4], style);
    }
    // Which side is up.
    const Vector3 top = Vector3_multiply_scalar(Vector3_add(corners[2], corners[3]), 0.5f), tip = Vector3_add(top, Vector3_multiply_scalar(up, half * 0.4f));
    debug_line(Vector3_add(top, Vector3_multiply_scalar(right, half * 0.3f)), tip, style);
    debug_line(Vector3_sub(top, Vector3_multiply_scalar(right, half * 0.3f)), tip, style);
}

static void selected_draw(const EDITOR* editor, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = editor->edit.tree;
    const PANEL_VIEWPORT_STATE* state = &editor->viewport;
    // Bright where it can be seen, faint behind other things.
    Vector4 faint = selected_color;
    faint.w = 0.25f;
    const DEBUG_LINE_STYLE styles[2] = {{.color = faint, .width = 1.5f * state->ui_scale, .overlay = true}, {.color = selected_color, .width = 2.0f * state->ui_scale}};
    Extents3D box;
    Matrice4 transform;
    if (mesh_box_get(editor, entity, &box, &transform)) for (u32 i = 0; i < 2; ++i) debug_box(box, &transform, &styles[i]);

    const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, entity, tree->world_transform);
    if (!world) return;
    const Vector3 position = matrix_position(&world->matrix), forward = Vector3_multiply_scalar(matrix_axis(&world->matrix, 2), -1.0f);
    const POINT_LIGHT_COMP* lamp = yworld_get(tree->world, entity, tree->point_light);
    if (lamp && lamp->range > 0.0f) for (u32 i = 0; i < 2; ++i) debug_sphere(position, lamp->range, &styles[i]);
    if (yworld_has(tree->world, entity, tree->directional_light)) {
        const f32 size = editor_view_length(&state->view, position, 26.0f * state->ui_scale);
        debug_circle(position, forward, size, &styles[1]);
        debug_arrow(position, Vector3_add(position, Vector3_multiply_scalar(forward, size * 4.5f)), &styles[1]);
    }
    const CAMERA_COMP* camera = yworld_get(tree->world, entity, tree->camera);
    if (camera) camera_lines_draw(&world->matrix, camera, &styles[1]);
    // Where it has its full volume, and from where on it isn't heard.
    const AUDIO_SOURCE_COMP* source = yworld_get(tree->world, entity, tree->audio_source);
    if (source && source->is_3d) for (u32 i = 0; i < 2; ++i) {
        if (source->min_distance > 0.0f) debug_sphere(position, source->min_distance, &styles[i]);
        if (source->max_distance > source->min_distance) debug_sphere(position, source->max_distance, &styles[i]);
    }
}

// What the selection and everything below it collides with: green, and areas violet.
static void colliders_draw(EDITOR* editor) {
    const SCENE_TREE* tree = editor->edit.tree;
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (state->collider_lines) collider_lines_begin(state->collider_lines);
    u32 left = 500;
    for (u32 i = 0; i < editor->edit.selection.count && left; ++i) {
        const ENTITY_HANDLE root = editor->edit.selection.entities[i];
        for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity) && left; entity = scene_tree_next(tree, root, entity)) {
            if (!yworld_has(tree->world, entity, tree->collider) && !yworld_has(tree->world, entity, tree->character_controller)) continue;
            if (!state->collider_lines) state->collider_lines = collider_lines_create();
            if (!state->collider_lines) return;
            --left;
            Vector4 color = collider_lines_is_area(tree, entity) ? (Vector4){{{0.85f, 0.4f, 1.0f, 1.0f}}} : (Vector4){{{0.3f, 0.95f, 0.4f, 1.0f}}};
            const DEBUG_LINE_STYLE front = {.color = color, .width = 1.5f * state->ui_scale};
            color.w = 0.3f;
            const DEBUG_LINE_STYLE behind = {.color = color, .width = 1.5f * state->ui_scale, .overlay = true};
            collider_lines_draw(state->collider_lines, tree, entity, &behind);
            collider_lines_draw(state->collider_lines, tree, entity, &front);
        }
    }
}

void panel_viewport_draw(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const b8 is_shown = state->is_shown;
    state->is_shown = false;  // until it is built again
    if (!is_shown && editor->gizmo.is_quick) editor_gizmo_finish(editor);  // nothing would go on with it
    if (!is_shown || !editor->edit.tree) return;
    if (!editor->is_embedded && !state->hides_grid) grid_draw(state);
    // More would only be a tangle, and debug lines have a limit.
    for (u32 i = 0; i < editor->edit.selection.count && i < 200; ++i) selected_draw(editor, editor->edit.selection.entities[i]);
    colliders_draw(editor);
    editor_gizmo_draw(editor, &state->view, state->ui_scale);
    place_draw(editor);
}
//END Lines
#endif  // YUI_YWMAA
