#include "player.h"

#include <assets/asset_types.h>
#include <core/logger.h>
#include <core/yreflect.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_physics.h>

#define CROUCH_SPEED 0.5f  // of its speed
#define STANDING_HEIGHT 1.8f
#define CROUCHING_HEIGHT 1.0f
#define EYES_BELOW_TOP 0.12f
#define CAMERA_DISTANCE 4.5f
#define DEEPEST_FALL 10.0f
// How fast the ground goes by under the figure's feet, in m/s, so that they don't slide. For the Rogue at 0.8 of its size.
#define WALK_PACE (0.92f * 0.8f)
#define RUN_PACE (4.5f * 0.8f)
#define COYOTE_SECONDS 0.1f  // A jump still works that long after walking over an edge.

#define PLAYER_COMP_DEFAULT ((PLAYER_COMP){.speed = 4.0f, .jump_speed = 5.0f})
YPROPERTY_STRUCT(PLAYER_COMP, PLAYER_COMP_DEFAULT,
    YPROPERTY_ENTITY_HANDLE(PLAYER_COMP, figure, YPROP_ALL, .tooltip = "What is seen of the character: a model with an Animator, below this entity. It needs the animations of the Rogue"),
    YPROPERTY_ASSET_ID(PLAYER_COMP, jump_sound, YPROP_ALL, .asset_type = ASSET_TYPE_AUDIO),
    YPROPERTY_F32(PLAYER_COMP, speed, YPROP_ALL, .min = 0.0, .max = 20.0, .tooltip = "In meters per second"),
    YPROPERTY_F32(PLAYER_COMP, jump_speed, YPROP_ALL, .min = 0.0, .max = 20.0, .tooltip = "How fast it goes up at the beginning of a jump, in meters per second"));

static COMPONENT_ID player_component;

static Vector3 vec(f32 x, f32 y, f32 z) {
    return (Vector3){{{x, y, z}}};
}

//START Starting
b8 player_type_register(struct YWORLD* world) {
    player_component = yworld_component_register(world, &(COMPONENT_DESC){.name = "Player", .size = sizeof(PLAYER_COMP), .alignment = _Alignof(PLAYER_COMP), .properties = YSTRUCT_OF(PLAYER_COMP),
        .description = "Lets the player move an entity with a CharacterController, with a camera behind it."});
    return player_component != COMPONENT_ID_INVALID;
}

b8 player_start(PLAYER* player, const GAME* game) {
    *player = (PLAYER){.hero = ENTITY_HANDLE_INVALID};
    const SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {player_component, tree->character_controller, tree->transform}});
    if (yquery_next(&query)) {
        const PLAYER_COMP* settings = yquery_column(&query, player_component);
        const TRANSFORM_COMP* places = yquery_column(&query, tree->transform);
        player->hero = query.entities[0];
        player->settings = settings[0];
        player->start = places[0].position;
        yquery_end(&query);
    }
    if (!player_is_there(player)) return false;
    // The model looks along Z.
    player->figure_yaw = Y_PI;
    player->camera_distance = CAMERA_DISTANCE;
    player->eye_height = STANDING_HEIGHT - EYES_BELOW_TOP;
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, player->hero, tree->world_transform);
    if (place) {
        const f32* m = place->matrix.data;
        player->camera_yaw = yatan2(m[8], m[10]);  // Of its Z axis.
        camera_position_set(game->camera, vec(m[12], m[13] + player->eye_height, m[14]));
    }
    camera_rotation_euler_set(game->camera, vec(input_xr_active() ? 0.0f : deg_to_rad(-14.0f), player->camera_yaw, 0));
    PRINT_INFO("Walk: WASD, look: right mouse button, jump: Space, crouch: X, cheer: G, from behind or through its eyes: C. In VR: the sticks, jump and crouch with the right one.");
    return true;
}
//END Starting

//START Playing
void player_input(PLAYER* player, Vector2 move, f32 yaw, b8 jump, b8 crouch) {
    player->move.x += move.x * ycos(yaw) - move.y * ysin(yaw);
    player->move.y += move.y * ycos(yaw) + move.x * ysin(yaw);
    player->wants_jump |= jump;
    player->wants_crouch |= crouch;
}

static f32 angle_between(f32 from, f32 to) {
    f32 angle = to - from;
    while (angle > Y_PI) angle -= 2.0f * Y_PI;
    while (angle < -Y_PI) angle += 2.0f * Y_PI;
    return angle;
}

// The character turns by as much as the camera did, and not to where it looks: a turning platform turns both.
void player_turn(PLAYER* player, const GAME* game) {
    SCENE_TREE* tree = game->tree;
    const f32 turn = angle_between(player->camera_yaw, camera_rotation_euler_get(game->camera).y);
    TRANSFORM_COMP* place = yworld_get(tree->world, player->hero, tree->transform);
    if (!place || turn == 0.0f) return;
    place->rotation = Quaternion_normalize(Quaternion_multiply(Quaternion_from_axis_angle(vec(0, 1, 0), turn, true), place->rotation));
    player->figure_yaw -= turn;  // The camera goes around it.
    yworld_add(tree->world, player->hero, tree->dirty, 0);
}

void player_step(PLAYER* player, const GAME* game) {
    SCENE_TREE* tree = game->tree;
    SCENE_PHYSICS* physics = game->physics;
    TRANSFORM_COMP* place = yworld_get(tree->world, player->hero, tree->transform);
    CHARACTER_CONTROLLER_COMP* hero = yworld_get(tree->world, player->hero, tree->character_controller);
    if (!place || !hero) return;
    if (place->position.y < player->start.y - DEEPEST_FALL) {
        place->position = player->start;
        yworld_add(tree->world, player->hero, tree->dirty, 0);
        return;
    }
    hero->height = player->wants_crouch ? CROUCHING_HEIGHT : STANDING_HEIGHT;
    const b8 is_low = scene_physics_character_height(physics, player->hero) < STANDING_HEIGHT - 0.1f;
    const Vector2 move = player->move;
    const f32 length = ysqrt(move.x * move.x + move.y * move.y);
    const f32 speed = player->settings.speed * (is_low ? CROUCH_SPEED : 1.0f) / YMAX(length, 1.0f);
    const Vector3 along = Vector3_transform(vec(move.x * speed, 0, -move.y * speed), Quaternion_to_Matrice4(place->rotation));
    // Not at once, which is easier on the eyes. In the air it is harder to turn.
    const f32 change = (hero->is_on_ground ? 40.0f : 12.0f) * scene_physics_step_time(physics);
    Vector3 difference = vec(along.x - hero->velocity.x, 0, along.z - hero->velocity.z);
    const f32 distance = Vector3_length(difference);
    if (distance > change) difference = Vector3_multiply_scalar(difference, change / distance);
    hero->velocity.x += difference.x;
    hero->velocity.z += difference.z;

    if (hero->is_on_ground) player->had_jump = false;
    if (player->wants_jump && !player->had_jump && (hero->is_on_ground || hero->air_time < COYOTE_SECONDS)) {
        hero->velocity.y = player->settings.jump_speed;
        player->had_jump = true;
        AUDIO_SOURCE_COMP sound = AUDIO_SOURCE_COMP_DEFAULT;
        sound.sound = player->settings.jump_sound;
        sound.is_3d = false;
        sound.volume = 0.5f;
        if (asset_id_is_valid(sound.sound)) scene_audio_play_once(game->audio, &sound, place->position);
    }
    player->wants_jump = false;
}

void player_view_change(PLAYER* player) {
    player->is_first_person = !player->is_first_person;
}

// Which animation fits to what the character does.
static void figure_update(PLAYER* player, const GAME* game, b8 is_hidden, f32 hero_yaw) {
    SCENE_TREE* tree = game->tree;
    SCENE_ANIMATION* animation = game->animation;
    const CHARACTER_CONTROLLER_COMP* hero = yworld_get(tree->world, player->hero, tree->character_controller);
    MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, player->settings.figure, tree->mesh_instance);
    ANIMATOR_COMP* animator = yworld_get(tree->world, player->settings.figure, tree->animator);
    TRANSFORM_COMP* place = yworld_get(tree->world, player->settings.figure, tree->transform);
    if (!hero || !mesh || !animator || !place) return;
    if (mesh->is_hidden != is_hidden) {
        mesh->is_hidden = is_hidden;
        yworld_add(tree->world, player->settings.figure, tree->dirty, 0);
    }

    const f32 speed = ysqrt(hero->velocity.x * hero->velocity.x + hero->velocity.z * hero->velocity.z);
    const b8 is_in_air = !hero->is_on_ground && (player->had_jump || hero->air_time > 0.15f);  // Not on each step of the stairs.
    animator->speed = 1.0f;
    if (scene_animation_graph_get(animation, player->settings.figure)) {
        scene_animation_float_set(animation, player->settings.figure, "speed", speed);
        scene_animation_bool_set(animation, player->settings.figure, "in_air", is_in_air);
        if (is_in_air && !player->was_in_air && player->had_jump) {
            scene_animation_trigger_set(animation, player->settings.figure, "jump");
        }
        if (input_is_key_just_pressed(KEY_G)) {
            scene_animation_slot_play(animation, player->settings.figure, "UpperBody", "Cheer", -1.0f, -1.0f, 1.0f);
        }
    } else if (is_in_air) {
        if (!player->was_in_air && player->had_jump) scene_animation_play(animation, player->settings.figure, "Jump_Start", false, 0.05f);
        else if (!player->had_jump || scene_animation_has_ended(animation, player->settings.figure)) scene_animation_play(animation, player->settings.figure, "Jump_Idle", true, 0.15f);
    } else if (speed > player->settings.speed * 0.6f) {
        scene_animation_play(animation, player->settings.figure, "Running_A", true, 0.15f);
        animator->speed = speed / RUN_PACE;
    } else if (speed > 0.3f) {
        scene_animation_play(animation, player->settings.figure, "Walking_A", true, 0.15f);
        animator->speed = speed / WALK_PACE;
    } else if (player->was_in_air) {
        scene_animation_play(animation, player->settings.figure, "Jump_Land", false, 0.05f);
    } else if (!scene_animation_is_playing(animation, player->settings.figure, "Jump_Land")) {
        scene_animation_play(animation, player->settings.figure, "Idle", true, 0.2f);
    }
    player->was_in_air = is_in_air;

    // It looks where it goes, by the shorter way.
    if (speed > 0.3f) player->figure_yaw += angle_between(player->figure_yaw, yatan2(hero->velocity.x, hero->velocity.z) - hero_yaw) * YMIN(game->delta_time * 12.0f, 1.0f);
    place->rotation = Quaternion_from_axis_angle(vec(0, 1, 0), player->figure_yaw, true);
    yworld_add(tree->world, player->settings.figure, tree->dirty, 0);
}

// Nearer if there is a wall between them.
static Vector3 behind_get(PLAYER* player, const GAME* game, Vector3 eyes) {
    const Vector3 back = camera_backward(game->camera);
    const YPHYS_QUERY_FILTER filter = {.skip_moving = true};
    PHYSICS_RAY_HIT hit;
    const f32 room = scene_physics_ray_cast(game->physics, eyes, back, CAMERA_DISTANCE + 0.3f, &filter, &hit) ? YMAX(hit.distance - 0.3f, 0.3f) : CAMERA_DISTANCE;
    player->camera_distance = YMIN(room, player->camera_distance + game->delta_time * 6.0f);
    return Vector3_add(eyes, Vector3_multiply_scalar(back, player->camera_distance));
}

void player_look(PLAYER* player, const GAME* game) {
    const SCENE_TREE* tree = game->tree;
    player->move = (Vector2){0};
    player->wants_crouch = false;
    const WORLD_TRANSFORM_COMP* drawn = yworld_get(tree->world, player->hero, tree->world_transform);
    if (!drawn) return;
    const f32 height = scene_physics_character_height(game->physics, player->hero);
    const f32 wanted = (height > 0.0f ? height : STANDING_HEIGHT) - EYES_BELOW_TOP;
    player->eye_height += (wanted - player->eye_height) * YMIN(game->delta_time * 12.0f, 1.0f);
    const f32* m = drawn->matrix.data;
    Vector3 look = camera_rotation_euler_get(game->camera);
    look.y = player->camera_yaw = yatan2(m[8], m[10]);  // Of its Z axis.
    camera_rotation_euler_set(game->camera, look);
    const Vector3 eyes = vec(m[12], m[13] + player->eye_height, m[14]);
    // In VR, the view must never move by itself.
    const b8 is_first_person = player->is_first_person || input_xr_active();
    figure_update(player, game, is_first_person, player->camera_yaw);
    camera_position_set(game->camera, is_first_person ? eyes : behind_get(player, game, eyes));
}

//END Playing
