#include "character_course.h"

#include "game_state.h"

#include <core/logger.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>

#define WALK_SPEED 4.0f
#define CROUCH_SPEED 2.0f
#define JUMP_SPEED 5.0f
#define STANDING_HEIGHT 1.8f
#define CROUCHING_HEIGHT 1.0f
#define EYES_BELOW_TOP 0.12f
#define CAMERA_DISTANCE 4.5f
#define FIGURE_SCALE 0.8f
// How fast the ground goes by under the feet, in m/s, so that they don't slide.
#define WALK_PACE (0.92f * FIGURE_SCALE)
#define RUN_PACE (4.5f * FIGURE_SCALE)
#define COYOTE_SECONDS 0.1f  // A jump still works that long after walking over an edge.

static const Vector3 start_position = {{{0.0f, 0.1f, 9.0f}}};

static Vector3 vec(f32 x, f32 y, f32 z) {
    return (Vector3){{{x, y, z}}};
}

//START Building

static ENTITY_HANDLE block_add(GAME_WORLD* world, const char* name, const char* material, Vector3 middle, Vector3 size, Quaternion turn) {
    SCENE_TREE* tree = world->tree;
    const TRANSFORM_COMP place = {middle, turn, size};
    const ENTITY_HANDLE block = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
        {tree->name, &(NAME_COMP){yname_create(name)}},
        {tree->transform, &place},
        {tree->world_transform, 0},
        {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = SCENE_BOX_MESH}},
        {tree->collider, 0}}, 5);
    game_world_material_set(world, block, material);
    return block;
}

static Quaternion turn_around_y(f32 degrees) {
    return Quaternion_from_axis_angle(vec(0, 1, 0), deg_to_rad(degrees), true);
}

// It goes up in the direction of -Z. `foot` is the middle of its lower edge.
static void ramp_add(GAME_WORLD* world, const char* material, Vector3 foot, f32 width, f32 height, f32 degrees) {
    const f32 angle = deg_to_rad(degrees), length = height / ysin(angle), thickness = 0.4f;
    const Vector3 along = vec(0, ysin(angle), -ycos(angle)), normal = vec(0, ycos(angle), ysin(angle));
    const Vector3 middle = Vector3_add(foot, Vector3_sub(Vector3_multiply_scalar(along, length * 0.5f), Vector3_multiply_scalar(normal, thickness * 0.5f)));
    block_add(world, "ramp", material, middle, vec(width, thickness, length), Quaternion_from_axis_angle(vec(1, 0, 0), angle, true));
}

static TRANSFORM_COMP platform_place(u32 platform, f32 time) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    switch (platform) {
        case 0:  // To and fro.
            place.position = vec(ysin(time * 0.5f) * 4.0f, 0.1f, -14.0f);
            place.scale = vec(3, 0.2f, 3);
            break;
        case 1:  // Turns.
            place.position = vec(-9.0f, 0.1f, -14.0f);
            place.rotation = Quaternion_from_axis_angle(vec(0, 1, 0), time * 0.6f, true);
            place.scale = vec(4, 0.2f, 4);
            break;
        default:  // Up to a balcony. It waits at both ends.
            place.position = vec(9.0f, 0.1f + 3.0f * YMIN(YMAX(0.5f + 0.8f * ysin(time * 0.6f), 0.0f), 1.0f), -14.0f);
            place.scale = vec(3, 0.2f, 3);
            break;
    }
    return place;
}

b8 character_course_build(TESTBED_GAME_STATE* state) {
    GAME_WORLD* world = &state->world;
    SCENE_TREE* tree = world->tree;
    CHARACTER_COURSE* course = &world->course;
    const Quaternion straight = Quaternion_identity();
    block_add(world, "floor", "look_floor", vec(0, -0.5f, -4), vec(34, 1, 34), straight);

    // Stairs of 20 cm, and a slope behind them.
    for (u32 i = 0; i < 8; ++i) block_add(world, "step", "paving", vec(-9, 0.1f + (f32)i * 0.1f, 4.0f - (f32)i * 0.3f), vec(3, 0.2f + (f32)i * 0.2f, 0.3f), straight);
    block_add(world, "landing", "paving", vec(-9, 0.8f, 0.55f), vec(3, 1.6f, 2.5f), straight);
    const f32 angle = deg_to_rad(25.0f), length = 1.6f / ysin(angle);
    const Vector3 middle = vec(-9, 0.8f - 0.2f * ycos(angle), -0.7f - length * ycos(angle) * 0.5f + 0.2f * ysin(angle));
    block_add(world, "ramp", "cobblestone", middle, vec(3, 0.4f, length), Quaternion_from_axis_angle(vec(1, 0, 0), -angle, true));

    // Slopes of 20 and 40 degrees, and one of 55, which is too steep.
    ramp_add(world, "cobblestone", vec(-3.2f, 0, 3), 2, 1.5f, 20);
    ramp_add(world, "cobblestone", vec(-1.0f, 0, 3), 2, 1.5f, 40);
    ramp_add(world, "look_unlit", vec(1.2f, 0, 3), 2, 1.5f, 55);

    // Crooked walls to slide along, and a beam to crouch under.
    for (u32 i = 0; i < 4; ++i) {
        block_add(world, "wall", "paving2", vec(5.2f, 1.25f, 4.5f - (f32)i * 2.5f), vec(0.3f, 2.5f, 2.8f), turn_around_y(i % 2 ? 20.0f : -20.0f));
        block_add(world, "wall", "paving2", vec(7.6f, 1.25f, 4.5f - (f32)i * 2.5f), vec(0.3f, 2.5f, 2.8f), turn_around_y(i % 2 ? 20.0f : -20.0f));
    }
    block_add(world, "beam", "look_unlit", vec(6.4f, 1.85f, -5.6f), vec(3.4f, 1.3f, 1.5f), straight);

    // The balcony at the lift, with stairs down that are as high as it still can walk.
    block_add(world, "balcony", "paving", vec(12.6f, 1.6f, -14), vec(4, 3.2f, 3), straight);
    for (u32 i = 0; i < 10; ++i) {
        const f32 height = 3.2f * (f32)(10 - i) / 11.0f;
        block_add(world, "step", "paving", vec(12.6f, height * 0.5f, -12.275f + (f32)i * 0.45f), vec(4, height, 0.45f), straight);
    }

    for (u32 i = 0; i < 6; ++i) {
        const ENTITY_HANDLE box = block_add(world, "box", "look_pbr", vec(-1.0f + (f32)(i % 3) * 0.75f, 0.35f + (f32)(i / 3) * 0.72f, -6), vec(0.7f, 0.7f, 0.7f), straight);
        RIGID_BODY_COMP body = RIGID_BODY_COMP_DEFAULT;
        body.mass = 15.0f;
        yworld_add(tree->world, box, tree->rigid_body, &body);
    }
    for (u32 i = 0; i < COURSE_PLATFORMS; ++i) {
        const TRANSFORM_COMP place = platform_place(i, 0.0f);
        course->platforms[i] = block_add(world, "platform", "look_toon", place.position, place.scale, place.rotation);
        RIGID_BODY_COMP body = RIGID_BODY_COMP_DEFAULT;
        body.type = RIGID_BODY_KINEMATIC;
        yworld_add(tree->world, course->platforms[i], tree->rigid_body, &body);
        // Each with a tone of its own, to hear where they are.
        AUDIO_SOURCE_COMP hum = AUDIO_SOURCE_COMP_DEFAULT;
        hum.sound = game_world_sound_find("hum");
        hum.pitch = 1.0f + (f32)i * 0.25f;
        hum.volume = 0.6f;
        hum.is_looping = hum.plays_at_start = true;
        hum.min_distance = 1.5f;
        hum.max_distance = 25.0f;
        yworld_add(tree->world, course->platforms[i], tree->audio_source, &hum);
    }
    course->jump_sound = AUDIO_SOURCE_COMP_DEFAULT;
    course->jump_sound.sound = game_world_sound_find("jump");
    course->jump_sound.is_3d = false;
    course->jump_sound.volume = 0.5f;

    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = start_position;
    course->hero = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("hero")}}, {tree->transform, &place}, {tree->world_transform, 0}, {tree->character_controller, 0}}, 4);
    // The figure only shows what the character does. The model looks along Z.
    course->figure_yaw = Y_PI;
    TRANSFORM_COMP figure_place = TRANSFORM_COMP_DEFAULT;
    figure_place.rotation = turn_around_y(180.0f);
    figure_place.scale = vec(FIGURE_SCALE, FIGURE_SCALE, FIGURE_SCALE);
    ANIMATOR_COMP animator = ANIMATOR_COMP_DEFAULT;
    animator.clip = yname_create("Idle");
    // How the steps are heard, which are events of its animations (assets/models/Rogue.glb.import).
    AUDIO_SOURCE_COMP steps = AUDIO_SOURCE_COMP_DEFAULT;
    steps.volume = 0.7f;
    steps.min_distance = 4.0f;
    course->figure = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("figure")}}, {tree->transform, &figure_place}, {tree->world_transform, 0},
        {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = game_world_model_find("Rogue")}}, {tree->animator, &animator}, {tree->audio_source, &steps}}, 6);
    scene_tree_parent_set(tree, course->figure, course->hero);
    course->camera_distance = CAMERA_DISTANCE;
    course->eye_height = STANDING_HEIGHT - EYES_BELOW_TOP;
    course->camera_yaw = 0.0f;
    camera_position_set(state->world_camera, vec(start_position.x, start_position.y + course->eye_height, start_position.z));
    camera_rotation_euler_set(state->world_camera, vec(input_xr_active() ? 0.0f : deg_to_rad(-14.0f), 0, 0));
    PRINT_INFO("Course for characters. Walk: WASD, look: right mouse button, jump: Space, crouch: X, from behind or through its eyes: C. In VR: the sticks, jump and crouch with the right one.");
    return entity_handle_is_valid(course->hero);
}

//END Building

//START Playing

b8 character_course_is_active(const TESTBED_GAME_STATE* state) {
    return state->world.tree && entity_handle_is_valid(state->world.course.hero);
}

void character_course_input(TESTBED_GAME_STATE* state, Vector2 move, f32 yaw, b8 jump, b8 crouch) {
    CHARACTER_COURSE* course = &state->world.course;
    course->move.x += move.x * ycos(yaw) - move.y * ysin(yaw);
    course->move.y += move.y * ycos(yaw) + move.x * ysin(yaw);
    course->wants_jump |= jump;
    course->wants_crouch |= crouch;
}

static f32 angle_between(f32 from, f32 to) {
    f32 angle = to - from;
    while (angle > Y_PI) angle -= 2.0f * Y_PI;
    while (angle < -Y_PI) angle += 2.0f * Y_PI;
    return angle;
}

// The character turns by as much as the camera did, and not to where it looks: a turning platform turns both.
void character_course_turn(TESTBED_GAME_STATE* state) {
    CHARACTER_COURSE* course = &state->world.course;
    SCENE_TREE* tree = state->world.tree;
    const f32 turn = angle_between(course->camera_yaw, camera_rotation_euler_get(state->world_camera).y);
    TRANSFORM_COMP* place = yworld_get(tree->world, course->hero, tree->transform);
    if (!place || turn == 0.0f) return;
    place->rotation = Quaternion_normalize(Quaternion_multiply(Quaternion_from_axis_angle(vec(0, 1, 0), turn, true), place->rotation));
    course->figure_yaw -= turn;  // The camera goes around it.
    yworld_add(tree->world, course->hero, tree->dirty, 0);
}

void character_course_step(SCENE_PHYSICS* physics, void* user_data) {
    TESTBED_GAME_STATE* state = user_data;
    if (!character_course_is_active(state)) return;
    CHARACTER_COURSE* course = &state->world.course;
    SCENE_TREE* tree = state->world.tree;
    const f32 time = (f32)(scene_physics_step_count(physics) + 1) * scene_physics_step_time(physics);
    for (u32 i = 0; i < COURSE_PLATFORMS; ++i) {
        const TRANSFORM_COMP place = platform_place(i, time);
        yworld_add(tree->world, course->platforms[i], tree->transform, &place);
    }

    TRANSFORM_COMP* place = yworld_get(tree->world, course->hero, tree->transform);
    CHARACTER_CONTROLLER_COMP* hero = yworld_get(tree->world, course->hero, tree->character_controller);
    if (!place || !hero) return;
    if (place->position.y < -10.0f) {
        place->position = start_position;
        yworld_add(tree->world, course->hero, tree->dirty, 0);
        return;
    }
    hero->height = course->wants_crouch ? CROUCHING_HEIGHT : STANDING_HEIGHT;
    const b8 is_low = scene_physics_character_height(physics, course->hero) < STANDING_HEIGHT - 0.1f;
    const Vector2 move = course->move;
    const f32 length = ysqrt(move.x * move.x + move.y * move.y);
    const f32 speed = (is_low ? CROUCH_SPEED : WALK_SPEED) / YMAX(length, 1.0f);
    const Vector3 along = Vector3_transform(vec(move.x * speed, 0, -move.y * speed), Quaternion_to_Matrice4(place->rotation));
    // Not at once, which is easier on the eyes. In the air it is harder to turn.
    const f32 change = (hero->is_on_ground ? 40.0f : 12.0f) * scene_physics_step_time(physics);
    Vector3 difference = vec(along.x - hero->velocity.x, 0, along.z - hero->velocity.z);
    const f32 distance = Vector3_length(difference);
    if (distance > change) difference = Vector3_multiply_scalar(difference, change / distance);
    hero->velocity.x += difference.x;
    hero->velocity.z += difference.z;

    if (hero->is_on_ground) course->had_jump = false;
    if (course->wants_jump && !course->had_jump && (hero->is_on_ground || hero->air_time < COYOTE_SECONDS)) {
        hero->velocity.y = JUMP_SPEED;
        course->had_jump = true;
        scene_audio_play_once(state->world.audio, &course->jump_sound, place->position);
    }
    course->wants_jump = false;
}

void character_course_view_change(TESTBED_GAME_STATE* state) {
    state->world.course.is_first_person = !state->world.course.is_first_person;
}

// Which animation fits to what the character does.
static void figure_update(TESTBED_GAME_STATE* state, b8 is_hidden, f32 hero_yaw, f32 delta_time) {
    CHARACTER_COURSE* course = &state->world.course;
    SCENE_TREE* tree = state->world.tree;
    SCENE_ANIMATION* animation = state->world.animation;
    const CHARACTER_CONTROLLER_COMP* hero = yworld_get(tree->world, course->hero, tree->character_controller);
    MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, course->figure, tree->mesh_instance);
    ANIMATOR_COMP* animator = yworld_get(tree->world, course->figure, tree->animator);
    TRANSFORM_COMP* place = yworld_get(tree->world, course->figure, tree->transform);
    if (!hero || !mesh || !animator || !place) return;
    if (mesh->is_hidden != is_hidden) {
        mesh->is_hidden = is_hidden;
        yworld_add(tree->world, course->figure, tree->dirty, 0);
    }

    const f32 speed = ysqrt(hero->velocity.x * hero->velocity.x + hero->velocity.z * hero->velocity.z);
    const b8 is_in_air = !hero->is_on_ground && (course->had_jump || hero->air_time > 0.15f);  // Not on each step of the stairs.
    animator->speed = 1.0f;
    if (is_in_air) {
        if (!course->was_in_air && course->had_jump) scene_animation_play(animation, course->figure, "Jump_Start", false, 0.05f);
        else if (!course->had_jump || scene_animation_has_ended(animation, course->figure)) scene_animation_play(animation, course->figure, "Jump_Idle", true, 0.15f);
    } else if (speed > WALK_SPEED * 0.6f) {
        scene_animation_play(animation, course->figure, "Running_A", true, 0.15f);
        animator->speed = speed / RUN_PACE;
    } else if (speed > 0.3f) {
        scene_animation_play(animation, course->figure, "Walking_A", true, 0.15f);
        animator->speed = speed / WALK_PACE;
    } else if (course->was_in_air) {
        scene_animation_play(animation, course->figure, "Jump_Land", false, 0.05f);
    } else if (!scene_animation_is_playing(animation, course->figure, "Jump_Land")) {
        scene_animation_play(animation, course->figure, "Idle", true, 0.2f);
    }
    course->was_in_air = is_in_air;

    // It looks where it goes, by the shorter way.
    if (speed > 0.3f) course->figure_yaw += angle_between(course->figure_yaw, yatan2(hero->velocity.x, hero->velocity.z) - hero_yaw) * YMIN(delta_time * 12.0f, 1.0f);
    place->rotation = Quaternion_from_axis_angle(vec(0, 1, 0), course->figure_yaw, true);
    yworld_add(tree->world, course->figure, tree->dirty, 0);
}

// Nearer if there is a wall between them.
static Vector3 behind_get(TESTBED_GAME_STATE* state, Vector3 eyes, f32 delta_time) {
    CHARACTER_COURSE* course = &state->world.course;
    const Vector3 back = camera_backward(state->world_camera);
    const YPHYS_QUERY_FILTER filter = {.skip_moving = true};
    PHYSICS_RAY_HIT hit;
    const f32 room = scene_physics_ray_cast(state->world.physics, eyes, back, CAMERA_DISTANCE + 0.3f, &filter, &hit) ? YMAX(hit.distance - 0.3f, 0.3f) : CAMERA_DISTANCE;
    course->camera_distance = YMIN(room, course->camera_distance + delta_time * 6.0f);
    return Vector3_add(eyes, Vector3_multiply_scalar(back, course->camera_distance));
}

void character_course_look(TESTBED_GAME_STATE* state, f32 delta_time) {
    CHARACTER_COURSE* course = &state->world.course;
    const SCENE_TREE* tree = state->world.tree;
    course->move = (Vector2){0};
    course->wants_crouch = false;
    const WORLD_TRANSFORM_COMP* drawn = yworld_get(tree->world, course->hero, tree->world_transform);
    if (!drawn) return;
    const f32 height = scene_physics_character_height(state->world.physics, course->hero);
    const f32 wanted = (height > 0.0f ? height : STANDING_HEIGHT) - EYES_BELOW_TOP;
    course->eye_height += (wanted - course->eye_height) * YMIN(delta_time * 12.0f, 1.0f);
    const f32* m = drawn->matrix.data;
    Vector3 look = camera_rotation_euler_get(state->world_camera);
    look.y = course->camera_yaw = yatan2(m[8], m[10]);  // Of its Z axis.
    camera_rotation_euler_set(state->world_camera, look);
    const Vector3 eyes = vec(m[12], m[13] + course->eye_height, m[14]);
    // In VR, the view must never move by itself.
    const b8 is_first_person = course->is_first_person || input_xr_active();
    figure_update(state, is_first_person, course->camera_yaw, delta_time);
    camera_position_set(state->world_camera, is_first_person ? eyes : behind_get(state, eyes, delta_time));
}

//END Playing
