#include "panel_viewport_camera.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <data_structures/darray.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <renderer/camera_texture.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOOK_SPEED 0.0035f   // radians per pixel
#define ORBIT_SPEED 0.0075f
#define DISTANCE_MIN 0.05f
#define DISTANCE_MAX 10000.0f
#define FLY_SPEED_MIN 0.05f
#define FLY_SPEED_MAX 2000.0f
#define FAST 4.0f
#define SLOW 0.25f
#define WAY_SECONDS 0.2f
#define SPEED_SECONDS 1.2f
#define FOV_DEGREES 60.0f
#define NEAR_CLIP 0.05f
#define FAR_CLIP 4000.0f
// Of a view whose parallel lines stay parallel, for the eye: over the whole picture they come together by this much.
#define LONG_FOV_DEGREES 2.0f
#define SETTINGS_KEY "camera"
#define KEPT_KEY "views"
#define KEPT_TEXT_MAX 16384

static f32 clamp(f32 value, f32 min, f32 max) { return YMAX(YMIN(value, max), min); }
static b8 shift_is_held(void) { return input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT); }
static b8 alt_is_held(void) { return input_is_key_pressed(KEY_LALT) || input_is_key_pressed(KEY_RALT); }

//START Lens and place
Camera* viewport_camera_get(PANEL_VIEWPORT_STATE* state) {
    return state->game_camera ? state->game_camera : &state->camera;
}

static f32 fov_get(const PANEL_VIEWPORT_STATE* state) {
    return deg_to_rad(state->settings.fov_degrees > 0.0f ? state->settings.fov_degrees : FOV_DEGREES);
}

// How much farther away a long lens is that sees as much.
static f32 long_factor(const PANEL_VIEWPORT_STATE* state) {
    return ytan(fov_get(state) * 0.5f) / ytan(deg_to_rad(LONG_FOV_DEGREES) * 0.5f);
}

static b8 is_looking_through(const PANEL_VIEWPORT_STATE* state) { return state->looked_through.generation != 0 && entity_handle_is_valid(state->looked_through); }

static f32 distance_get(const PANEL_VIEWPORT_STATE* state) {
    return state->is_orthographic ? state->distance / long_factor(state) : state->distance;
}

static void distance_set(PANEL_VIEWPORT_STATE* state, f32 distance) {
    distance = clamp(distance, DISTANCE_MIN, DISTANCE_MAX);
    state->distance = state->is_orthographic ? distance * long_factor(state) : distance;
}

static void lens_update(PANEL_VIEWPORT_STATE* state) {
    if (state->game_camera || is_looking_through(state)) return;
    const VIEWPORT_CAMERA_SETTINGS* settings = &state->settings;
    if (!state->is_orthographic) {
        camera_lens_set(&state->camera, fov_get(state), settings->near_clip, settings->far_clip);
        state->camera.shadow_start = 0.0f;
        return;
    }
    // As far behind the middle as in front of it, but not up to the lens: depth would have too few steps.
    camera_lens_set(&state->camera, deg_to_rad(LONG_FOV_DEGREES), YMAX(state->distance - settings->far_clip, state->distance * 0.02f), state->distance + settings->far_clip);
    state->camera.shadow_start = state->distance - distance_get(state);
}

static void camera_go(PANEL_VIEWPORT_STATE* state, Vector3 position) {
    camera_position_set(viewport_camera_get(state), position);
    state->has_view = true;
}

static Vector3 target_get(const PANEL_VIEWPORT_STATE* state) {
    Camera camera = state->game_camera ? *state->game_camera : state->camera;
    return Vector3_add(camera.position, Vector3_multiply_scalar(camera_forward(&camera), state->distance));
}

static void target_set(PANEL_VIEWPORT_STATE* state, Vector3 target) {
    camera_go(state, Vector3_sub(target, Vector3_multiply_scalar(camera_forward(viewport_camera_get(state)), state->distance)));
}

static VIEWPORT_PLACE place_now(const PANEL_VIEWPORT_STATE* state) {
    const Camera* camera = state->game_camera ? state->game_camera : &state->camera;
    return (VIEWPORT_PLACE){target_get(state), camera->euler_rotation.y, camera->euler_rotation.x, distance_get(state), state->is_orthographic};
}

static void place_apply(PANEL_VIEWPORT_STATE* state, const VIEWPORT_PLACE* place) {
    state->is_orthographic = place->is_orthographic && !state->game_camera;
    distance_set(state, place->distance);
    camera_rotation_euler_set(viewport_camera_get(state), (Vector3){{{place->pitch, place->yaw, 0.0f}}});
    target_set(state, place->target);
    lens_update(state);
}

VIEWPORT_PLACE panel_viewport_place_get(const PANEL_VIEWPORT_STATE* state) {
    return is_looking_through(state) ? state->own_place : state->way.is_on ? state->way.to : place_now(state);
}

void panel_viewport_place_set(PANEL_VIEWPORT_STATE* state, const VIEWPORT_PLACE* place) {
    state->way.is_on = false;
    state->looked_through = ENTITY_HANDLE_INVALID;
    state->is_from_axis = false;
    place_apply(state, place);
}

Camera panel_viewport_place_camera(const PANEL_VIEWPORT_STATE* state, const VIEWPORT_PLACE* place) {
    Camera camera = camera_create();
    camera_lens_set(&camera, fov_get(state), state->settings.near_clip, state->settings.far_clip);
    camera_rotation_euler_set(&camera, (Vector3){{{place->pitch, place->yaw, 0.0f}}});
    camera_position_set(&camera, Vector3_sub(place->target, Vector3_multiply_scalar(camera_forward(&camera), place->distance)));
    return camera;
}

void viewport_camera_reset(PANEL_VIEWPORT_STATE* state) {
    if (state->settings.fov_degrees <= 0.0f) state->settings = (VIEWPORT_CAMERA_SETTINGS){.fov_degrees = FOV_DEGREES, .near_clip = NEAR_CLIP, .far_clip = FAR_CLIP, .smoothness = 0.12f};
    state->camera = camera_create();
    state->is_orthographic = state->is_from_axis = false;
    camera_position_set(&state->camera, (Vector3){{{6.0f, 4.5f, 8.0f}}});
    camera_rotation_euler_set(&state->camera, (Vector3){{{deg_to_rad(-24.0f), deg_to_rad(37.0f), 0.0f}}});
    state->distance = 11.0f;
    state->fly_speed = 6.0f;
    state->has_view = false;
    state->looked_through = ENTITY_HANDLE_INVALID;
    lens_update(state);
}

void viewport_camera_stop(PANEL_VIEWPORT_STATE* state) {
    if (is_looking_through(state)) {
        const b8 is_from_axis = state->own_is_from_axis;
        panel_viewport_place_set(state, &state->own_place);
        state->is_from_axis = is_from_axis;
    }
    if (state->way.is_on) place_apply(state, &state->way.to);
    state->way.is_on = state->has_pivot = false;
    state->velocity = Vector3_zero();
    state->speed_shown = 0.0f;
}
//END Lens and place

//START Going to another view
static void place_go(PANEL_VIEWPORT_STATE* state, VIEWPORT_PLACE to) {
    state->velocity = Vector3_zero();
    state->has_view = state->drag_ended = true;
    // Nothing shows the way there without a picture, and a game goes on with its own camera.
    if (state->settings.jumps || !state->render_scene || state->game_camera || ui_motion_is_reduced()) {
        state->way.is_on = false;
        place_apply(state, &to);
        engine_request_redraw();
        return;
    }
    state->way.from = place_now(state);
    state->way.to = to;
    state->way.time = 0.0f;
    state->way.is_on = true;
    engine_request_redraw();
}

// Where it is or goes to.
static VIEWPORT_PLACE place_next(const PANEL_VIEWPORT_STATE* state) { return state->way.is_on ? state->way.to : place_now(state); }

static f32 mix(f32 from, f32 to, f32 t) { return from + (to - from) * t; }

static void way_update(PANEL_VIEWPORT_STATE* state, f32 seconds) {
    if (!state->way.is_on) return;
    engine_request_redraw();
    state->way.time += seconds;
    const VIEWPORT_PLACE *from = &state->way.from, *to = &state->way.to;
    const f32 t = state->way.time / WAY_SECONDS;
    if (t >= 1.0f) {
        state->way.is_on = false;
        state->drag_ended = true;
        place_apply(state, to);
        return;
    }
    const f32 s = t * t * (3.0f - 2.0f * t);
    f32 turn = fmodf(to->yaw - from->yaw, Y_2PI);
    if (turn > Y_PI) turn -= Y_2PI;
    if (turn < -Y_PI) turn += Y_2PI;
    // A normal lens on the way: it is orthographic when it is there.
    const VIEWPORT_PLACE now = {.yaw = from->yaw + turn * s, .pitch = mix(from->pitch, to->pitch, s), .distance = from->distance * powf(to->distance / from->distance, s),
                                .target = Vector3_add(from->target, Vector3_multiply_scalar(Vector3_sub(to->target, from->target), s)), .is_orthographic = from->is_orthographic && to->is_orthographic};
    place_apply(state, &now);
}

void panel_viewport_look(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch) {
    VIEWPORT_PLACE place = place_next(state);
    place.yaw = yaw;
    place.pitch = pitch;
    if (!state->settings.keeps_perspective && !place.is_orthographic && !is_looking_through(state) && !state->game_camera) place.is_orthographic = state->is_from_axis = true;
    place_go(state, place);
}

void panel_viewport_orthographic_set(PANEL_VIEWPORT_STATE* state, b8 is_orthographic) {
    if (state->game_camera || is_looking_through(state)) return;
    VIEWPORT_PLACE place = place_next(state);
    state->way.is_on = false;
    state->is_from_axis = false;
    place.is_orthographic = is_orthographic;
    place_apply(state, &place);
    state->drag_ended = true;
    engine_request_redraw();
}

void viewport_camera_goal_set(PANEL_VIEWPORT_STATE* state, Vector3 center, f32 radius) {
    const f32 fov = state->game_camera ? state->game_camera->fov : is_looking_through(state) ? state->camera.fov : fov_get(state);
    VIEWPORT_PLACE place = place_next(state);
    place.target = center;
    place.distance = clamp(radius * 1.15f / ysin(fov * 0.5f), DISTANCE_MIN, DISTANCE_MAX);
    // So that flying isn't too fast for a cup and too slow for a town.
    state->fly_speed = clamp(place.distance * 0.55f, FLY_SPEED_MIN, FLY_SPEED_MAX);
    place_go(state, place);
}
//END Going to another view

//START Turning, zooming and flying
// What came with a view from the front isn't one anymore.
static void axis_leave(PANEL_VIEWPORT_STATE* state) {
    if (state->is_from_axis && state->is_orthographic) panel_viewport_orthographic_set(state, false);
    state->is_from_axis = false;
}

static void turn_around(PANEL_VIEWPORT_STATE* state, Vector3 pivot, f32 yaw, f32 pitch) {
    Camera* camera = viewport_camera_get(state);
    const Vector3 way = Vector3_sub(camera->position, pivot);
    const f32 right = Vector3_dot(way, camera_right(camera)), up = Vector3_dot(way, camera_up(camera)), ahead = Vector3_dot(way, camera_forward(camera));
    camera_yaw(camera, yaw);
    camera_pitch(camera, pitch);
    const Vector3 sideways = Vector3_add(Vector3_multiply_scalar(camera_right(camera), right), Vector3_multiply_scalar(camera_up(camera), up));
    camera_go(state, Vector3_add(pivot, Vector3_add(sideways, Vector3_multiply_scalar(camera_forward(camera), ahead))));
}

void panel_viewport_orbit(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch) {
    state->way.is_on = false;
    turn_around(state, target_get(state), yaw, pitch);
}

void panel_viewport_zoom(PANEL_VIEWPORT_STATE* state, f32 factor) {
    if (factor <= 0.0f) return;
    state->way.is_on = false;
    const Vector3 target = target_get(state);
    distance_set(state, distance_get(state) / factor);
    target_set(state, target);
    lens_update(state);
}

void viewport_camera_zoom_at(PANEL_VIEWPORT_STATE* state, f32 factor, Vector2 pointer) {
    if (factor <= 0.0f || factor == 1.0f) return;
    if (state->settings.zooms_to_middle || state->view.size.y <= 0.0f) {
        panel_viewport_zoom(state, factor);
        return;
    }
    state->way.is_on = false;
    // The point under the pointer, as far away as the middle, stays there.
    const EDITOR_VIEW view = editor_view_create(viewport_camera_get(state), state->view.size);
    const Vector3 ray = editor_view_ray(&view, pointer), target = target_get(state);
    const Vector3 point = Vector3_add(view.position, Vector3_multiply_scalar(ray, state->distance / Vector3_dot(ray, view.forward)));
    const f32 before = distance_get(state);
    distance_set(state, before / factor);
    target_set(state, Vector3_add(point, Vector3_multiply_scalar(Vector3_sub(target, point), distance_get(state) / before)));
    lens_update(state);
}

static b8 selection_middle_get(const EDITOR* editor, Vector3* out_middle) {
    const SCENE_TREE* tree = editor->edit.tree;
    Vector3 sum = Vector3_zero();
    u32 count = 0;
    for (u32 i = 0; tree && i < editor->edit.selection.count; ++i) {
        const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, editor->edit.selection.entities[i], tree->world_transform);
        if (!world) continue;
        sum = Vector3_add(sum, (Vector3){{{world->matrix.data[12], world->matrix.data[13], world->matrix.data[14]}}});
        ++count;
    }
    if (count) *out_middle = Vector3_multiply_scalar(sum, 1.0f / (f32)count);
    return count > 0;
}

void viewport_camera_drag_begin(EDITOR* editor, Vector2 pointer) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    state->way.is_on = state->has_pivot = false;
    state->velocity = Vector3_zero();
    ++state->steer_count;
    if (state->drag == VIEWPORT_DRAG_FLY && state->is_orthographic) panel_viewport_orthographic_set(state, false);  // turning on the spot needs to be somewhere
    if (state->drag != VIEWPORT_DRAG_ORBIT) return;
    if (state->settings.turns_around == VIEWPORT_TURN_POINTER) {
        const EDITOR_PLACE place = editor_place_find(editor, &state->view, pointer, false);
        editor_place_models_free(editor);
        state->has_pivot = entity_handle_is_valid(place.entity);
        state->pivot = place.position;
    } else if (state->settings.turns_around == VIEWPORT_TURN_SELECTION) {
        state->has_pivot = selection_middle_get(editor, &state->pivot);
    }
}

void viewport_camera_drag(PANEL_VIEWPORT_STATE* state, Vector2 moved) {
    if (moved.x == 0.0f && moved.y == 0.0f) return;
    const f32 x = moved.x / state->ui_scale, y = moved.y / state->ui_scale;
    if (state->drag == VIEWPORT_DRAG_ORBIT) {
        axis_leave(state);
        turn_around(state, state->has_pivot ? state->pivot : target_get(state), -x * ORBIT_SPEED, -y * ORBIT_SPEED);
    } else if (state->drag == VIEWPORT_DRAG_PAN) {
        const f32 unit = state->distance * 2.0f * state->view.half_height / state->view.size.y;
        const Vector3 sideways = Vector3_multiply_scalar(state->view.right, -moved.x * unit), upwards = Vector3_multiply_scalar(state->view.up, moved.y * unit);
        camera_go(state, Vector3_add(state->camera.position, Vector3_add(sideways, upwards)));
    } else {
        camera_yaw(&state->camera, -x * LOOK_SPEED);
        camera_pitch(&state->camera, -y * LOOK_SPEED);
        state->has_view = true;
    }
}

static f32 key_get(E_KEYS key) { return input_is_key_pressed(key) ? 1.0f : 0.0f; }

void viewport_camera_fly(PANEL_VIEWPORT_STATE* state, f32 seconds) {
    if (state->speed_shown > 0.0f) {
        state->speed_shown -= seconds;
        engine_request_redraw();
    }
    Vector3 wanted = Vector3_zero();
    if (state->drag == VIEWPORT_DRAG_FLY) {
        const f32 speed = state->fly_speed * (shift_is_held() ? FAST : 1.0f) * (alt_is_held() ? SLOW : 1.0f);
        wanted = Vector3_add(Vector3_multiply_scalar(camera_forward(&state->camera), key_get(KEY_W) - key_get(KEY_S)), Vector3_multiply_scalar(camera_right(&state->camera), key_get(KEY_D) - key_get(KEY_A)));
        wanted.y += key_get(KEY_E) - key_get(KEY_Q);
        wanted = Vector3_multiply_scalar(wanted, speed);
    }
    // The same way whatever the frame rate.
    const f32 smoothness = state->settings.smoothness, part = smoothness > 0.001f && !ui_motion_is_reduced() ? 1.0f - expf(-seconds * 2.3f / smoothness) : 1.0f;
    state->velocity = Vector3_add(state->velocity, Vector3_multiply_scalar(Vector3_sub(wanted, state->velocity), part));
    if (Vector3_length_squared(state->velocity) < 1e-6f * state->fly_speed * state->fly_speed) {
        if (state->velocity.x != 0.0f || state->velocity.y != 0.0f || state->velocity.z != 0.0f) state->drag_ended = true;
        state->velocity = Vector3_zero();
        return;
    }
    camera_go(state, Vector3_add(state->camera.position, Vector3_multiply_scalar(state->velocity, seconds)));
    engine_request_redraw();  // a held key makes no events
}
//END Turning, zooming and flying

//START Cameras of the scene
ENTITY_HANDLE panel_viewport_scene_camera_get(const EDITOR* editor) {
    const SCENE_TREE* tree = editor->edit.tree;
    if (!tree) return ENTITY_HANDLE_INVALID;
    const ENTITY_HANDLE primary = editor->edit.selection.primary;
    if (entity_handle_is_valid(primary) && yworld_has(tree->world, primary, tree->camera)) return primary;
    ENTITY_HANDLE found = ENTITY_HANDLE_INVALID;
    const ENTITY_HANDLE root = editor->edit.root;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const CAMERA_COMP* camera = yworld_get(tree->world, entity, tree->camera);
        if (camera && (camera->is_active || !entity_handle_is_valid(found))) found = entity;
        if (camera && camera->is_active) break;
    }
    return found;
}

static b8 scene_camera_read(const EDITOR* editor, ENTITY_HANDLE entity, Camera* camera) {
    const SCENE_TREE* tree = editor->edit.tree;
    if (!tree || !entity_handle_is_valid(entity) || !yworld_is_alive(tree->world, entity)) return false;
    const CAMERA_COMP* lens = yworld_get(tree->world, entity, tree->camera);
    const WORLD_TRANSFORM_COMP* world = yworld_get(tree->world, entity, tree->world_transform);
    if (!lens || !world) return false;
    const f32* m = world->matrix.data;
    const Vector3 forward = Vector3_normalized((Vector3){{{-m[8], -m[9], -m[10]}}});
    const f32 level = ysqrt(forward.x * forward.x + forward.z * forward.z);
    // Straight up or down, its upper side says where it is turned to.
    const f32 yaw = level > 0.001f ? yatan2(-forward.x, -forward.z) : forward.y < 0.0f ? yatan2(-m[4], -m[6]) : yatan2(m[4], m[6]);
    camera_position_set(camera, (Vector3){{{m[12], m[13], m[14]}}});
    camera_rotation_euler_set(camera, (Vector3){{{yatan2(forward.y, level), yaw, 0.0f}}});
    camera_lens_set(camera, deg_to_rad(clamp(lens->fov_degrees, 1.0f, 179.0f)), lens->near_clip, lens->far_clip);
    camera->shadow_start = 0.0f;
    return true;
}

static Quaternion axes_to_quaternion(const Matrice4* m) {
    Vector3 a[3];
    for (u32 i = 0; i < 3; ++i) a[i] = Vector3_normalized((Vector3){{{m->data[i * 4], m->data[i * 4 + 1], m->data[i * 4 + 2]}}});
    const f32 trace = a[0].x + a[1].y + a[2].z;
    Quaternion q;
    if (trace > 0.0f) {
        const f32 s = ysqrt(trace + 1.0f) * 2.0f;
        q = (Quaternion){{{(a[1].z - a[2].y) / s, (a[2].x - a[0].z) / s, (a[0].y - a[1].x) / s, 0.25f * s}}};
    } else if (a[0].x > a[1].y && a[0].x > a[2].z) {
        const f32 s = ysqrt(1.0f + a[0].x - a[1].y - a[2].z) * 2.0f;
        q = (Quaternion){{{0.25f * s, (a[1].x + a[0].y) / s, (a[2].x + a[0].z) / s, (a[1].z - a[2].y) / s}}};
    } else if (a[1].y > a[2].z) {
        const f32 s = ysqrt(1.0f + a[1].y - a[0].x - a[2].z) * 2.0f;
        q = (Quaternion){{{(a[1].x + a[0].y) / s, 0.25f * s, (a[2].y + a[1].z) / s, (a[2].x - a[0].z) / s}}};
    } else {
        const f32 s = ysqrt(1.0f + a[2].z - a[0].x - a[1].y) * 2.0f;
        q = (Quaternion){{{(a[2].x + a[0].z) / s, (a[2].y + a[1].z) / s, 0.25f * s, (a[0].y - a[1].x) / s}}};
    }
    return Quaternion_normalize(q);
}

// In a group of the journal.
static b8 scene_camera_write(EDITOR* editor, ENTITY_HANDLE entity, const Camera* camera) {
    const SCENE_TREE* tree = editor->edit.tree;
    if (!yworld_has(tree->world, entity, tree->transform)) return false;
    Vector3 position = camera->position;
    Quaternion rotation = editor_euler_deg_to_quat((Vector3){{{rad_to_deg(camera->euler_rotation.x), rad_to_deg(camera->euler_rotation.y), 0.0f}}});
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    const WORLD_TRANSFORM_COMP* parent = links && entity_handle_is_valid(links->parent) ? yworld_get(tree->world, links->parent, tree->world_transform) : 0;
    if (parent) {
        position = Vector3_transform(position, Matrice4_inverse(parent->matrix));
        rotation = Quaternion_normalize(Quaternion_multiply(Quaternion_conjugate(axes_to_quaternion(&parent->matrix)), rotation));
    }
    b8 is_done = scene_undo_property_set(editor->edit.undo, entity, tree->transform, yname_hash("position"), &position);
    is_done |= scene_undo_property_set(editor->edit.undo, entity, tree->transform, yname_hash("rotation"), &rotation);
    return is_done;
}

b8 panel_viewport_look_through(EDITOR* editor, ENTITY_HANDLE entity) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (state->game_camera) return false;
    if (!entity_handle_is_valid(entity)) {
        const b8 was = is_looking_through(state);
        if (was) viewport_camera_stop(state);
        engine_request_redraw();
        return was;
    }
    Camera camera = state->camera;
    if (!scene_camera_read(editor, entity, &camera)) return false;
    if (!is_looking_through(state)) {
        state->own_place = place_next(state);
        state->own_is_from_axis = state->is_from_axis;
    }
    const f32 distance = state->own_place.distance;
    state->way.is_on = state->is_orthographic = state->is_from_axis = false;
    state->velocity = Vector3_zero();
    state->distance = distance;
    state->camera = camera;
    state->looked_through = entity;
    state->looked_position = camera.position;
    state->looked_rotation = camera.euler_rotation;
    ++state->steer_count;
    engine_request_redraw();
    return true;
}

b8 panel_viewport_camera_put(EDITOR* editor, b8 is_new) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!editor->edit.undo || state->game_camera || is_looking_through(state)) return false;
    const VIEWPORT_PLACE place = panel_viewport_place_get(state);
    const Camera camera = panel_viewport_place_camera(state, &place);
    ENTITY_HANDLE entity = is_new ? ENTITY_HANDLE_INVALID : panel_viewport_scene_camera_get(editor);
    if (!is_new && !entity_handle_is_valid(entity)) return false;
    editor_edits_finish(editor);
    if (!yundo_group_begin(editor->edit.journal, is_new ? "Create Camera" : "Put the Camera Here")) return false;
    if (is_new) entity = edit_create_at(&editor->edit, EDIT_PRESET_CAMERA, editor->edit.root, &camera.position);
    const b8 is_done = entity_handle_is_valid(entity) && scene_camera_write(editor, entity, &camera);
    if (is_done && is_new) {
        // It sees what this view shows.
        const f32 fov = state->settings.fov_degrees;
        scene_undo_property_set(editor->edit.undo, entity, editor->edit.tree->camera, yname_hash("fov_degrees"), &fov);
        editor->assets.is_active = false;
    }
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return is_done;
}

void viewport_camera_begin(EDITOR* editor, f32 seconds) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (is_looking_through(state)) {
        Camera camera = state->camera;
        // It is gone, or undo and the Inspector have put it somewhere else.
        if (!scene_camera_read(editor, state->looked_through, &camera)) {
            viewport_camera_stop(state);
        } else if (!state->way.is_on) {
            const Vector3 way = Vector3_sub(camera.position, state->looked_position);
            const f32 turned = yabs(camera.euler_rotation.x - state->looked_rotation.x) + yabs(ysin((camera.euler_rotation.y - state->looked_rotation.y) * 0.5f));
            if (Vector3_length_squared(way) > 1e-8f * YMAX(Vector3_length_squared(camera.position), 1.0f) || turned > 1e-3f) {
                state->camera = camera;
                state->looked_position = camera.position;
                state->looked_rotation = camera.euler_rotation;
            } else {
                camera_lens_set(&state->camera, camera.fov, camera.near_clip, camera.far_clip);
            }
        }
    }
    way_update(state, seconds);
}

static void settings_write(const VIEWPORT_CAMERA_SETTINGS* s, char out[128]) {
    snprintf(out, 128, "%g %g %g %g %u %u %u %u %u", (f64)s->fov_degrees, (f64)s->near_clip, (f64)s->far_clip, (f64)s->smoothness, (u32)s->turns_around, (u32)s->zooms_to_middle, (u32)s->jumps,
             (u32)s->keeps_perspective, (u32)s->hides_camera_picture);
}

void viewport_camera_end(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    lens_update(state);
    if (is_looking_through(state)) {
        const Vector3 p = state->camera.position, r = state->camera.euler_rotation;
        if (memcmp(&p, &state->looked_position, sizeof(f32) * 3) != 0 || memcmp(&r, &state->looked_rotation, sizeof(f32) * 3) != 0) {
            // As many steps as there were drags.
            const u64 key = 0x53544545ull ^ edit_entity_pack(state->looked_through) * 0x9E3779B97F4A7C15ull ^ (u64)state->steer_count << 32;
            if (editor->edit.undo && yundo_group_begin_joined(editor->edit.journal, "Move Camera", key)) {
                scene_camera_write(editor, state->looked_through, &state->camera);
                yundo_group_end(editor->edit.journal);
            }
            state->looked_position = p;
            state->looked_rotation = r;
        }
    }
    if (!editor->has_project || !state->settings_project || input_is_button_pressed(BUTTON_LEFT)) return;
    char text[128];
    settings_write(&state->settings, text);
    if (strings_equal(text, state->settings_saved)) return;
    memcpy(state->settings_saved, text, sizeof(text));
    editor_local_save(&editor->project, SETTINGS_KEY, text);
}
//END Cameras of the scene

//START Kept views
static u64 text_hash(const char* text) {
    u64 hash = 0xCBF29CE484222325ull;
    for (; *text; ++text) hash = (hash ^ (u8)*text) * 0x100000001B3ull;
    return hash ? hash : 1;
}

static u64 scene_hash(const EDITOR* editor) { return text_hash(editor->scene_io.path); }

static VIEWPORT_KEPT* kept_find(const EDITOR* editor, u32 number) {
    VIEWPORT_KEPT* kept = editor->viewport.kept;
    const u64 scene = scene_hash(editor);
    for (u32 i = 0; kept && i < darray_length(kept); ++i) if (kept[i].scene == scene && kept[i].number == number) return &kept[i];
    return 0;
}

static b8 place_is_valid(const VIEWPORT_PLACE* p) {
    return isfinite(p->target.x) && isfinite(p->target.y) && isfinite(p->target.z) && isfinite(p->yaw) && isfinite(p->pitch) && isfinite(p->distance) && p->distance > 0.0f;
}

static void kept_save(const EDITOR* editor) {
    static char text[KEPT_TEXT_MAX];
    text[0] = 0;
    u64 length = 0;
    VIEWPORT_KEPT* kept = editor->viewport.kept;
    for (u32 i = 0; kept && i < darray_length(kept) && length + 160 < sizeof(text); ++i) {
        const VIEWPORT_PLACE* p = &kept[i].place;
        length += (u64)snprintf(text + length, sizeof(text) - length, "%s%llx %u %g %g %g %g %g %g %u", length ? "\n" : "", (unsigned long long)kept[i].scene, kept[i].number, (f64)p->target.x, (f64)p->target.y,
                                (f64)p->target.z, (f64)p->yaw, (f64)p->pitch, (f64)p->distance, (u32)p->is_orthographic);
    }
    editor_local_save(&editor->project, KEPT_KEY, text);
}

void panel_viewport_view_keep(EDITOR* editor, u32 number) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!number || number > VIEWPORT_KEPT_COUNT || !editor->edit.tree) return;
    if (!editor->scene_io.path[0]) {
        ui_toast(UI_TOAST_INFO, "Save the scene first: its views are kept with its file.", 0.0f);
        return;
    }
    // The one that is seen, also of a scene's camera.
    const VIEWPORT_PLACE place = place_next(state);
    VIEWPORT_KEPT* found = kept_find(editor, number);
    if (found) {
        found->place = place;
    } else {
        if (!state->kept) state->kept = darray_create(VIEWPORT_KEPT);
        const VIEWPORT_KEPT added = {.scene = scene_hash(editor), .number = number, .place = place};
        darray_push(state->kept, added);
    }
    if (editor->has_project) kept_save(editor);
    char text[64];
    snprintf(text, sizeof(text), "View %u is kept. Alt+%u goes back to it.", number, number);
    ui_toast(UI_TOAST_INFO, text, 0.0f);
}

b8 panel_viewport_view_go(EDITOR* editor, u32 number) {
    const VIEWPORT_KEPT* found = kept_find(editor, number);
    if (!found) return false;
    const VIEWPORT_PLACE place = found->place;
    panel_viewport_look_through(editor, ENTITY_HANDLE_INVALID);
    editor->viewport.is_from_axis = false;
    place_go(&editor->viewport, place);
    return true;
}

void viewport_camera_settings_load(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (!editor->has_project) return;
    const u64 project = text_hash(editor->project.folder);
    if (state->settings_project == project) return;
    state->settings_project = project;
    if (state->kept) darray_clear(state->kept);
    static char text[KEPT_TEXT_MAX];
    VIEWPORT_CAMERA_SETTINGS read = {0};
    u32 b[5];
    if (editor_local_load(&editor->project, SETTINGS_KEY, text, sizeof(text)) &&
        sscanf(text, "%f %f %f %f %u %u %u %u %u", &read.fov_degrees, &read.near_clip, &read.far_clip, &read.smoothness, &b[0], &b[1], &b[2], &b[3], &b[4]) == 9 && read.fov_degrees >= 5.0f &&
        read.fov_degrees <= 150.0f && read.near_clip > 0.0f && read.far_clip > read.near_clip && isfinite(read.far_clip) && read.smoothness >= 0.0f && read.smoothness <= 2.0f && b[0] < VIEWPORT_TURN_COUNT) {
        read.turns_around = (E_VIEWPORT_TURN)b[0];
        read.zooms_to_middle = b[1] != 0;
        read.jumps = b[2] != 0;
        read.keeps_perspective = b[3] != 0;
        read.hides_camera_picture = b[4] != 0;
        // What is seen stays as large with another lens.
        const VIEWPORT_PLACE place = place_now(state);
        state->settings = read;
        if (!is_looking_through(state)) place_apply(state, &place);
    }
    settings_write(&state->settings, state->settings_saved);
    if (!editor_local_load(&editor->project, KEPT_KEY, text, sizeof(text))) return;
    if (!state->kept) state->kept = darray_create(VIEWPORT_KEPT);
    for (char* line = text; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : 0) {
        VIEWPORT_KEPT kept = {0};
        unsigned long long scene;
        u32 is_orthographic;
        VIEWPORT_PLACE* p = &kept.place;
        if (sscanf(line, "%llx %u %f %f %f %f %f %f %u", &scene, &kept.number, &p->target.x, &p->target.y, &p->target.z, &p->yaw, &p->pitch, &p->distance, &is_orthographic) != 9) continue;
        kept.scene = scene;
        p->is_orthographic = is_orthographic != 0;
        if (!place_is_valid(p) || !kept.number || kept.number > VIEWPORT_KEPT_COUNT) continue;
        darray_push(state->kept, kept);
    }
}
//END Kept views

//START Keys
static void look_through_toggle(EDITOR* editor) {
    const ENTITY_HANDLE camera = panel_viewport_scene_camera_get(editor);
    if (is_looking_through(&editor->viewport)) panel_viewport_look_through(editor, ENTITY_HANDLE_INVALID);
    else if (!panel_viewport_look_through(editor, camera)) ui_toast(UI_TOAST_INFO, "The scene has no camera to look through.", 0.0f);
}

b8 viewport_camera_keys(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const b8 control = editor->key_control, alt = editor->key_alt;
    if (input_is_key_just_pressed(KEY_NUMPAD0)) {
        if (control && alt) {
            if (!panel_viewport_camera_put(editor, false)) ui_toast(UI_TOAST_INFO, is_looking_through(state) ? "The camera is already at this view." : "The scene has no camera to put here.", 0.0f);
        } else if (!control && !alt) {
            look_through_toggle(editor);
        } else return false;
        return true;
    }
    for (u32 i = 1; i <= VIEWPORT_KEPT_COUNT; ++i) {
        if (control == alt || editor->key_shift || !input_is_key_just_pressed((E_KEYS)(KEY_0 + i))) continue;
        if (control) panel_viewport_view_keep(editor, i);
        else panel_viewport_view_go(editor, i);
        return true;
    }
    if (alt) return false;
    // From the front, the right and above. With Ctrl from the other side.
    const f32 other = control ? 1.0f : 0.0f;
    if (input_is_key_just_pressed(KEY_NUMPAD1)) panel_viewport_look(state, Y_PI * other, 0.0f);
    else if (input_is_key_just_pressed(KEY_NUMPAD3)) panel_viewport_look(state, Y_HALF_PI * (1.0f - 2.0f * other), 0.0f);
    else if (input_is_key_just_pressed(KEY_NUMPAD7)) panel_viewport_look(state, 0.0f, Y_HALF_PI * (2.0f * other - 1.0f));
    else if (!control && input_is_key_just_pressed(KEY_NUMPAD5)) panel_viewport_orthographic_set(state, !place_next(state).is_orthographic);
    else if (!control) {
        const f32 turn = deg_to_rad(15.0f);
        const f32 yaw = (f32)input_is_key_just_pressed(KEY_NUMPAD6) - (f32)input_is_key_just_pressed(KEY_NUMPAD4);
        const f32 pitch = (f32)input_is_key_just_pressed(KEY_NUMPAD2) - (f32)input_is_key_just_pressed(KEY_NUMPAD8);
        if (yaw == 0.0f && pitch == 0.0f) return false;
        VIEWPORT_PLACE place = place_next(state);
        if (state->is_from_axis) place.is_orthographic = state->is_from_axis = false;
        place.yaw += yaw * turn;
        place.pitch = clamp(place.pitch + pitch * turn, -Y_HALF_PI, Y_HALF_PI);
        place_go(state, place);
    } else return false;
    ++state->steer_count;
    return true;
}
//END Keys

//START Menu
static void menu_name(const char* text, const char* tip) {
    ui_label(text);
    ui_tooltip(tip);
}

static void menu_number(const char* key, const char* name, const char* tip, f32* value, f32 min, f32 max, f32 step) {
    menu_name(name, tip);
    ui_number_input(key, value, min, max, step);
    ui_accessible_name(name);
    ui_box_make(0, 0);
}

static void speed_text(f32 speed, char out[32]) {
    snprintf(out, 32, speed < 1.0f ? "%.2f m/s" : speed < 10.0f ? "%.1f m/s" : "%.0f m/s", (f64)speed);
}

// Fine for slow ones, too.
static b8 speed_slider(PANEL_VIEWPORT_STATE* state) {
    f32 power = log10f(clamp(state->fly_speed, FLY_SPEED_MIN, FLY_SPEED_MAX));
    if (!ui_slider("##speed", &power, log10f(FLY_SPEED_MIN), log10f(FLY_SPEED_MAX))) return false;
    state->fly_speed = powf(10.0f, power);
    return true;
}

static void menu_fields_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    VIEWPORT_CAMERA_SETTINGS* settings = &state->settings;
    editor_form_begin("##camera_form");
    menu_name("Speed", "Of flying with the right button and W A S D. The wheel changes it, too");
    if (speed_slider(state)) state->drag_ended = true;
    ui_accessible_name("Speed");
    char text[32];
    speed_text(state->fly_speed, text);
    UI_BOX* value = editor_muted(ui_label(text));
    value->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 5.0f);
    menu_number("##smoothness", "Smoothness", "Seconds until flying has most of its speed, and until it stands still again. 0: at once", &settings->smoothness, 0.0f, 2.0f, 0.02f);
    const VIEWPORT_PLACE place = place_now(state);
    const f32 before = settings->fov_degrees;
    menu_number("##fov", "Field of View", "From the bottom to the top of the picture, in degrees", &settings->fov_degrees, 5.0f, 150.0f, 1.0f);
    // An orthographic view shows as much as before.
    if (before != settings->fov_degrees && state->is_orthographic) place_apply(state, &place);
    menu_number("##near", "Near", "What is nearer isn't drawn", &settings->near_clip, 0.001f, 100.0f, 0.01f);
    menu_number("##far", "Far", "What is farther away isn't drawn", &settings->far_clip, 1.0f, 100000.0f, 10.0f);
    settings->far_clip = YMAX(settings->far_clip, settings->near_clip * 2.0f);
    ui_grid_end();
}

static void menu_switch(const char* name, b8* value, b8 is_inverted) {
    if (ui_menu_item_ex(name, &(UI_MENU_ITEM_CONFIG){.is_checked = *value != is_inverted, .keeps_open = true})) *value = !*value;
}

void viewport_camera_menu_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (editor_icon_button("tool_camera", UI_ICON_VIDEO, "Camera: speed, lens, how it turns, kept views, and the scene's cameras")) {
        const UI_BOX* box = ui_last_box();
        state->menu_anchor = (Vector2){{{box->rect.x, box->rect.y + box->rect.h + 2.0f}}};
        ui_popup_open(ui_id_from_label("##camera_menu"));
    }
    if (!ui_menu_begin("##camera_menu", state->menu_anchor)) return;
    VIEWPORT_CAMERA_SETTINGS* settings = &state->settings;
    menu_fields_build(editor);
    ui_separator(0);
    const b8 is_through = is_looking_through(state), is_orthographic = place_next(state).is_orthographic;
    if (ui_menu_item_ex("Orthographic", &(UI_MENU_ITEM_CONFIG){.is_checked = is_orthographic, .is_disabled = is_through, .shortcut = "Num 5"})) panel_viewport_orthographic_set(state, !is_orthographic);
    if (ui_submenu_begin("Look from")) {
        static const struct { const char *name, *keys; f32 yaw, pitch; } sides[] = {
            {"Front", "Num 1", 0.0f, 0.0f}, {"Back", "Ctrl+Num 1", Y_PI, 0.0f}, {"Right", "Num 3", Y_HALF_PI, 0.0f}, {"Left", "Ctrl+Num 3", -Y_HALF_PI, 0.0f},
            {"Above", "Num 7", 0.0f, -Y_HALF_PI}, {"Below", "Ctrl+Num 7", 0.0f, Y_HALF_PI}};
        for (u32 i = 0; i < sizeof(sides) / sizeof(sides[0]); ++i) if (ui_menu_item_ex(sides[i].name, &(UI_MENU_ITEM_CONFIG){.shortcut = sides[i].keys})) panel_viewport_look(state, sides[i].yaw, sides[i].pitch);
        ui_submenu_end();
    }
    if (ui_submenu_begin("Turn around")) {
        static const char* const names[VIEWPORT_TURN_COUNT] = {"What is under the pointer", "The selection", "The middle of the view"};
        for (u32 i = 0; i < VIEWPORT_TURN_COUNT; ++i) if (ui_menu_item_ex(names[i], &(UI_MENU_ITEM_CONFIG){.is_checked = settings->turns_around == (E_VIEWPORT_TURN)i})) settings->turns_around = (E_VIEWPORT_TURN)i;
        ui_submenu_end();
    }
    menu_switch("Zoom to the pointer", &settings->zooms_to_middle, true);
    menu_switch("Move smoothly to another view", &settings->jumps, true);
    menu_switch("Front, right and above are orthographic", &settings->keeps_perspective, true);
    ui_separator(0);
    for (u32 i = 1; i <= VIEWPORT_KEPT_COUNT; ++i) {
        if (!kept_find(editor, i)) continue;
        char name[32], keys[16];
        snprintf(name, sizeof(name), "Go to View %u", i);
        snprintf(keys, sizeof(keys), "Alt+%u", i);
        if (ui_menu_item_ex(name, &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_BOOKMARK, .shortcut = keys})) panel_viewport_view_go(editor, i);
    }
    if (ui_submenu_begin("Keep this view as")) {
        for (u32 i = 1; i <= VIEWPORT_KEPT_COUNT; ++i) {
            char name[32], keys[16];
            snprintf(name, sizeof(name), "View %u", i);
            snprintf(keys, sizeof(keys), "Ctrl+%u", i);
            if (ui_menu_item_ex(name, &(UI_MENU_ITEM_CONFIG){.is_checked = kept_find(editor, i) != 0, .shortcut = keys})) panel_viewport_view_keep(editor, i);
        }
        ui_submenu_end();
    }
    ui_separator(0);
    const b8 has_camera = entity_handle_is_valid(panel_viewport_scene_camera_get(editor)), can_change = editor->edit.undo != 0;
    if (ui_menu_item_ex("Look through the scene's camera", &(UI_MENU_ITEM_CONFIG){.is_checked = is_through, .is_disabled = !has_camera, .shortcut = "Num 0"})) look_through_toggle(editor);
    if (ui_menu_item_ex("Put the scene's camera here", &(UI_MENU_ITEM_CONFIG){.is_disabled = !has_camera || is_through || !can_change, .shortcut = "Ctrl+Alt+Num 0"})) panel_viewport_camera_put(editor, false);
    if (ui_menu_item_ex("New camera here", &(UI_MENU_ITEM_CONFIG){.is_disabled = is_through || !can_change})) panel_viewport_camera_put(editor, true);
    menu_switch("Picture of the selected camera", &settings->hides_camera_picture, true);
    ui_menu_end();
}
//END Menu

//START Over the picture
#define BALL_AXES 6
static f32 ball_size(void) { return editor_sizes()->control_height >= 44.0f ? 128.0f : 84.0f; }
static f32 ball_reach(void) { return ball_size() * 0.5f - 11.0f; }

// Half of them point away: -X, -Y, -Z.
static Vector3 ball_axis(u32 i) {
    Vector3 axis = Vector3_zero();
    axis.elements[i % 3] = i < 3 ? 1.0f : -1.0f;
    return axis;
}

static void ball_look(PANEL_VIEWPORT_STATE* state, u32 i) {
    static const f32 yaws[BALL_AXES] = {Y_HALF_PI, 0.0f, 0.0f, -Y_HALF_PI, 0.0f, Y_PI}, pitches[BALL_AXES] = {0.0f, -Y_HALF_PI, 0.0f, 0.0f, Y_HALF_PI, 0.0f};
    // Again: from the other side.
    const VIEWPORT_PLACE place = place_next(state);
    if (yabs(place.pitch - pitches[i]) < 0.001f && yabs(ysin((place.yaw - yaws[i]) * 0.5f)) < 0.001f) i = (i + 3) % BALL_AXES;
    ++state->steer_count;
    panel_viewport_look(state, yaws[i], pitches[i]);
}

static void ball_build(PANEL_VIEWPORT_STATE* state, const UI_BOX* picture) {
    static const Color colors[3] = {{{{0.93f, 0.24f, 0.33f, 1.0f}}}, {{{0.47f, 0.76f, 0.10f, 1.0f}}}, {{{0.20f, 0.53f, 0.95f, 1.0f}}}};
    static const char* const letters[3] = {"X", "Y", "Z"};
    const f32 size = ball_size(), reach = ball_reach(), middle = size * 0.5f;
    if (picture->rect.w < size * 2.5f || picture->rect.h < size * 1.8f) return;
    UI_BOX* box = ui_box_make("##axis_ball", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (!box) return;
    box->role = UI_ROLE_CUSTOM;
    box->aria_label = "Axes";
    box->layout.float_offset = (Vector2){{{picture->rect.w - size - 8.0f, 8.0f}}};
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(size);
    const UI_SIGNAL signal = ui_box_signal(box);

    Camera camera = state->camera;
    const Vector3 right = camera_right(&camera), up = camera_up(&camera), forward = camera_forward(&camera);
    struct { Vector2 at; f32 depth; u32 axis; } ends[BALL_AXES];
    for (u32 i = 0; i < BALL_AXES; ++i) {
        const Vector3 axis = ball_axis(i);
        ends[i].at = (Vector2){{{middle + Vector3_dot(axis, right) * reach, middle - Vector3_dot(axis, up) * reach}}};
        ends[i].depth = Vector3_dot(axis, forward);
        ends[i].axis = i;
    }
    // The farthest first.
    for (u32 i = 1; i < BALL_AXES; ++i) for (u32 k = i; k > 0 && ends[k].depth > ends[k - 1].depth; --k) {
        const __typeof__(ends[0]) other = ends[k];
        ends[k] = ends[k - 1];
        ends[k - 1] = other;
    }
    const Vector2 pointer = ui_box_local_pointer(box);
    const f32 large = size * 0.105f, small = size * 0.085f;
    i32 pointed = -1;
    for (u32 i = 0; i < BALL_AXES && signal.hovered; ++i) {
        const f32 x = pointer.x - ends[i].at.x, y = pointer.y - ends[i].at.y, hit = large * 1.3f;
        if (x * x + y * y <= hit * hit) pointed = (i32)i;  // the nearest one is the last
    }

    Vector2 moved;
    const u32 drag = ui_box_drag(box, 0, &moved);
    if (drag & UI_DRAG_STARTED) {
        state->press_point = (Vector2){0};
        state->way.is_on = false;
        ++state->steer_count;
    }
    if (drag & UI_DRAG_HELD) {
        const f32 x = moved.x - state->press_point.x, y = moved.y - state->press_point.y;
        // A click isn't quite still.
        if (state->press_point.x != 0.0f || state->press_point.y != 0.0f || x * x + y * y > 9.0f) {
            state->press_point = moved;
            axis_leave(state);
            turn_around(state, target_get(state), -x * ORBIT_SPEED * 1.5f, -y * ORBIT_SPEED * 1.5f);
            engine_request_redraw();
        }
    }
    if (drag & UI_DRAG_RELEASED) state->drag_ended = true;
    if (signal.clicked && state->press_point.x == 0.0f && state->press_point.y == 0.0f && pointed >= 0) ball_look(state, ends[pointed].axis);

    UI_PAINT_LIST* paint = ui_paint_list_begin(BALL_AXES * 5 + 2);
    if (!paint) return;
    if (signal.hovered || drag) ui_paint_circle(paint, middle, middle, middle, (Color){{{0.5f, 0.5f, 0.5f, 0.25f}}});
    for (u32 i = 0; i < BALL_AXES; ++i) {
        const u32 axis = ends[i].axis % 3;
        const b8 is_positive = ends[i].axis < 3;
        // Darker behind.
        const f32 light = 0.75f - 0.25f * ends[i].depth;
        Color color = colors[axis];
        for (u32 k = 0; k < 3; ++k) color.elements[k] *= light;
        const Vector2 at = ends[i].at;
        if (is_positive) {
            ui_paint_line(paint, middle, middle, at.x, at.y, 2.0f, color);
            ui_paint_circle(paint, at.x, at.y, large, color);
        } else {
            Color inside = color;
            for (u32 k = 0; k < 3; ++k) inside.elements[k] *= 0.45f;
            ui_paint_circle(paint, at.x, at.y, small, color);
            ui_paint_circle(paint, at.x, at.y, small - 1.5f, inside);
        }
        const f32 font = large * 1.35f;
        const b8 is_pointed = (i32)i == pointed && !(drag & UI_DRAG_HELD);
        if (is_pointed && !is_positive) ui_paint_text(paint, at.x - font * 0.32f, at.y - font * 0.72f, font, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}}, letters[axis]);
        if (is_positive) ui_paint_text(paint, at.x - font * 0.32f, at.y - font * 0.72f, font, is_pointed ? (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}} : (Color){{{0.0f, 0.0f, 0.0f, 1.0f}}}, letters[axis]);
    }
    box->paint = paint;
}

static UI_BOX* note_begin(const char* key, f32 x, f32 y) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_box_begin(key, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
    box->layout.axis = UI_AXIS_X;
    box->layout.cross_align = UI_ALIGN_CENTER;
    box->layout.gap = sizes->gap_small;
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->layout.padding = (UI_EDGES){8.0f, 3.0f, 8.0f, 3.0f};
    box->style.background = (Color){{{0.05f, 0.06f, 0.08f, 0.72f}}};
    box->style.corner_radius = ui_theme_get()->corner_radius;
    return box;
}

static void note_text(const char* text) {
    UI_BOX* label = ui_label(text);
    if (label) label->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
}

// "" for a view from anywhere.
static const char* side_name(f32 yaw, f32 pitch) {
    if (pitch < -Y_HALF_PI + 0.001f) return yabs(ysin(yaw * 0.5f)) < 0.001f ? "Above" : "";
    if (pitch > Y_HALF_PI - 0.001f) return yabs(ysin(yaw * 0.5f)) < 0.001f ? "Below" : "";
    if (yabs(pitch) > 0.001f) return "";
    static const char* const names[4] = {"Front", "Right", "Back", "Left"};
    for (u32 i = 0; i < 4; ++i) if (yabs(ysin((yaw - Y_HALF_PI * (f32)i) * 0.5f)) < 0.001f) return names[i];
    return "";
}

static void title_build(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (is_looking_through(state)) {
        char name[96], text[160];
        edit_entity_name(editor->edit.tree, state->looked_through, name, sizeof(name));
        snprintf(text, sizeof(text), "Looking through %s", name);
        UI_BOX* note = note_begin("##through", 8.0f, 8.0f);
        note->flags &= ~(u32)UI_BOX_FLAG_PASS_THROUGH;
        note_text(text);
        if (editor_row_button("##through_end", UI_ICON_X, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}})) panel_viewport_look_through(editor, ENTITY_HANDLE_INVALID);
        ui_tooltip("Back to the own view (Numpad 0)");
        ui_accessible_name("Back to the own view");
        ui_box_end();
        return;
    }
    const VIEWPORT_PLACE place = place_now(state);
    const char* side = side_name(place.yaw, place.pitch);
    if (!side[0] && !place.is_orthographic) return;
    char text[64];
    snprintf(text, sizeof(text), "%s%s%s", side, side[0] && place.is_orthographic ? ", " : "", place.is_orthographic ? side[0] ? "orthographic" : "Orthographic" : "");
    note_begin("##side", 8.0f, 8.0f);
    note_text(text);
    ui_box_end();
}

// The camera that is selected, in a corner.
static void small_picture_build(EDITOR* editor, const UI_BOX* picture) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    const ENTITY_HANDLE primary = editor->edit.selection.primary;
    const f32 width = clamp(floorf(picture->rect.w * 0.28f), 160.0f, 360.0f), height = floorf(width * 9.0f / 16.0f), edge = 8.0f;
    if (state->settings.hides_camera_picture || is_looking_through(state) || !entity_handle_is_valid(primary) || editor->edit.selection.count != 1 || picture->rect.w < width * 1.6f ||
        picture->rect.h < height * 1.8f || !scene_camera_read(editor, primary, &state->small_camera)) return;
    if (!state->small_texture) state->small_texture = camera_texture_create(&(CAMERA_TEXTURE_CONFIG){.scene = state->render_scene, .camera = &state->small_camera});
    if (!state->small_texture) return;
    camera_texture_size_set(state->small_texture, (u32)(width * state->ui_scale + 0.5f), (u32)(height * state->ui_scale + 0.5f));
    UI_BOX* frame = ui_box_begin("##camera_picture", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE);
    frame->layout.axis = UI_AXIS_Y;
    frame->layout.float_offset = (Vector2){{{picture->rect.w - width - edge, picture->rect.h - height - edge}}};
    frame->size[UI_AXIS_X] = UI_FIXED(width);
    frame->size[UI_AXIS_Y] = UI_FIXED(height);
    frame->aria_label = "What the selected camera sees. Double click: look through it";
    frame->layout.padding = (UI_EDGES){1.0f, 1.0f, 1.0f, 1.0f};
    frame->style.background = (Color){{{1.0f, 0.62f, 0.15f, 1.0f}}};  // seen as a line around it
    ui_viewport("##camera_picture_view", camera_texture_ui_get(state->small_texture), width - 2.0f, height - 2.0f);
    UI_BOX* view = ui_last_box();
    view->flags = (view->flags & ~(u32)UI_BOX_FLAG_ZOOM) | UI_BOX_FLAG_PASS_THROUGH;
    view->style.border_width = 0.0f;
    ui_last_box_set(frame);
    ui_tooltip("What the selected camera sees. Double click: look through it (Numpad 0)");
    if (ui_box_signal(frame).double_clicked) panel_viewport_look_through(editor, primary);
    ui_box_end();
}

void viewport_camera_overlay_build(EDITOR* editor, const UI_BOX* picture) {
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    if (editor->gizmo.is_quick) return;
    small_picture_build(editor, picture);
    title_build(editor);
    ball_build(state, picture);
    if (state->speed_shown > 0.0f) {
        char speed[32], text[64];
        speed_text(state->fly_speed, speed);
        snprintf(text, sizeof(text), "Speed %s", speed);
        note_begin("##speed_note", picture->rect.w * 0.5f - editor_sizes()->font_size * 4.5f, picture->rect.h - editor_sizes()->font_size * 4.0f);
        note_text(text);
        ui_box_end();
    }
}

void viewport_camera_speed_change(PANEL_VIEWPORT_STATE* state, f32 factor) {
    state->fly_speed = clamp(state->fly_speed * factor, FLY_SPEED_MIN, FLY_SPEED_MAX);
    state->speed_shown = SPEED_SECONDS;
}
//END Over the picture
#endif  // YUI_YWMAA
