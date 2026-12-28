#include "gem_run.h"

#include "math/ymath.h"
#include "scene/scene_animation.h"
#include "scene/scene_physics.h"

#define EYE_HEIGHT 1.4f
#define RUN_PACE 3.6f         // how fast the ground goes by under the feet of the animation, in m/s
#define EDGE_SECONDS 0.1f     // a jump still works that long after walking over an edge
#define SAFE_SECONDS 1.5f
#define PUSHED_SECONDS 0.35f

static f32 angle_between(f32 from, f32 to) {
    f32 angle = to - from;
    while (angle > Y_PI) angle -= Y_2PI;
    while (angle < -Y_PI) angle += Y_2PI;
    return angle;
}

static Quaternion turned_by(f32 x, f32 y) {
    const Quaternion up = Quaternion_from_axis_angle((Vector3){{{1.0f, 0.0f, 0.0f}}}, x, true);
    return Quaternion_multiply(Quaternion_from_axis_angle(Vector3_up(), y, true), up);
}

void player_begin(GAME* game) {
    GEM_RUN* run = game->state;
    run->player = entity_with(game, components.player);
    run->come_back = place_get(game, run->player);
    run->yaw = 0.0f;
    run->pitch = deg_to_rad(-18.0f);
    run->figure_yaw = Y_PI;  // The model looks along Z, and the way goes along -Z.
    run->camera_distance = 1.0f;
    run->safe_seconds = run->pushed_seconds = 0.0f;
    run->wants_jump = run->has_jumped = run->was_in_air = false;
}

void player_walk(GAME* game) {
    GEM_RUN* run = game->state;
    const PLAYER* player = yworld_get(game->tree->world, run->player, components.player);
    CHARACTER_CONTROLLER_COMP* character = yworld_get(game->tree->world, run->player, game->tree->character_controller);
    if (!player || !character) return;
    run->safe_seconds = YMAX(run->safe_seconds - game->delta_time, 0.0f);
    run->pushed_seconds = YMAX(run->pushed_seconds - game->delta_time, 0.0f);

    Vector2 keys = run->screen == SCREEN_PLAY ? input_action_vector2(&run->controls, run->move) : (Vector2){0};
    const f32 length = ysqrt(keys.x * keys.x + keys.y * keys.y);
    const f32 speed = player->speed / YMAX(length, 1.0f);
    // Forward is where the camera looks.
    const Vector3 wanted = {{{(keys.x * ycos(run->yaw) - keys.y * ysin(run->yaw)) * speed, 0.0f, (-keys.y * ycos(run->yaw) - keys.x * ysin(run->yaw)) * speed}}};
    if (run->pushed_seconds <= 0.0f) {
        // Not at once, and in the air it is harder to turn.
        const f32 most = (character->is_on_ground ? 45.0f : 18.0f) * game->delta_time;
        Vector3 change = {{{wanted.x - character->velocity.x, 0.0f, wanted.z - character->velocity.z}}};
        const f32 size = Vector3_length(change);
        if (size > most) change = Vector3_multiply_scalar(change, most / size);
        character->velocity.x += change.x;
        character->velocity.z += change.z;
    }

    if (character->is_on_ground) run->has_jumped = false;
    if (run->wants_jump && !run->has_jumped && (character->is_on_ground || character->air_time < EDGE_SECONDS)) {
        character->velocity.y = player->jump_speed;
        run->has_jumped = true;
        sound_play(game, "Jump");
    }
    run->wants_jump = false;
}

void player_hit(GAME* game, ENTITY_HANDLE hazard) {
    GEM_RUN* run = game->state;
    const HAZARD* found = yworld_get(game->tree->world, hazard, components.hazard);
    CHARACTER_CONTROLLER_COMP* character = yworld_get(game->tree->world, run->player, game->tree->character_controller);
    if (!found || !character || run->safe_seconds > 0.0f) return;
    --run->lives;
    Vector3 away = Vector3_sub(place_get(game, run->player), place_get(game, hazard));
    away.y = 0.0f;
    const f32 length = Vector3_length(away);
    away = length > 0.01f ? Vector3_multiply_scalar(away, found->push / length) : (Vector3){{{0.0f, 0.0f, found->push}}};
    character->velocity = (Vector3){{{away.x, 3.0f, away.z}}};
    run->safe_seconds = SAFE_SECONDS;
    run->pushed_seconds = PUSHED_SECONDS;
    sound_play(game, "Hurt");
}

void player_come_back(GAME* game) {
    GEM_RUN* run = game->state;
    TRANSFORM_COMP* transform = yworld_get(game->tree->world, run->player, game->tree->transform);
    CHARACTER_CONTROLLER_COMP* character = yworld_get(game->tree->world, run->player, game->tree->character_controller);
    if (!transform || !character) return;
    transform->position = run->come_back;
    character->velocity = (Vector3){0};
    run->safe_seconds = SAFE_SECONDS;
    run->pushed_seconds = 0.0f;
    yworld_add(game->tree->world, run->player, game->tree->dirty, 0);
}

// Which animation fits to what the character does.
static void figure_show(GAME* game, ENTITY_HANDLE figure) {
    GEM_RUN* run = game->state;
    const SCENE_TREE* tree = game->tree;
    const CHARACTER_CONTROLLER_COMP* character = yworld_get(tree->world, run->player, tree->character_controller);
    TRANSFORM_COMP* transform = yworld_get(tree->world, figure, tree->transform);
    MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, figure, tree->mesh_instance);
    ANIMATOR_COMP* animator = yworld_get(tree->world, figure, tree->animator);
    if (!character || !transform || !mesh || !animator) return;

    const f32 speed = ysqrt(character->velocity.x * character->velocity.x + character->velocity.z * character->velocity.z);
    const b8 is_in_air = !character->is_on_ground && (run->has_jumped || character->air_time > 0.15f);
    animator->speed = 1.0f;
    if (run->screen == SCREEN_WON) {
        scene_animation_play(game->animation, figure, "Cheer", true, 0.2f);
    } else if (is_in_air) {
        if (!run->was_in_air && run->has_jumped) scene_animation_play(game->animation, figure, "Jump_Start", false, 0.05f);
        else if (!run->has_jumped || scene_animation_has_ended(game->animation, figure)) scene_animation_play(game->animation, figure, "Jump_Idle", true, 0.15f);
    } else if (speed > 0.4f) {
        scene_animation_play(game->animation, figure, "Running_A", true, 0.15f);
        animator->speed = YMAX(speed / RUN_PACE, 0.5f);
    } else if (run->was_in_air) {
        scene_animation_play(game->animation, figure, "Jump_Land", false, 0.05f);
    } else if (!scene_animation_is_playing(game->animation, figure, "Jump_Land")) {
        scene_animation_play(game->animation, figure, "Idle", true, 0.2f);
    }
    run->was_in_air = is_in_air;

    // It looks where it goes, but not while it is thrown away.
    if (speed > 0.4f && run->pushed_seconds <= 0.0f) run->figure_yaw += angle_between(run->figure_yaw, yatan2(character->velocity.x, character->velocity.z)) * YMIN(game->delta_time * 12.0f, 1.0f);
    transform->rotation = turned_by(0.0f, run->figure_yaw);
    // It blinks while nothing can happen to it.
    mesh->is_hidden = run->screen == SCREEN_PLAY && ysin(run->safe_seconds * 30.0f) > 0.3f;
    yworld_add(tree->world, figure, tree->dirty, 0);
}

void player_show(GAME* game) {
    GEM_RUN* run = game->state;
    const SCENE_TREE* tree = game->tree;
    const PLAYER* found = yworld_get(tree->world, run->player, components.player);
    if (!found) return;
    const PLAYER player = *found;  // The pointer is wrong as soon as a component is added.
    if (run->screen != SCREEN_PAUSE) figure_show(game, player.figure);

    if (run->screen == SCREEN_PLAY) {
        // The mouse says how far, a stick how fast.
        const Vector2 by = input_action_vector2(&run->controls, run->look_by), stick = input_action_vector2(&run->controls, run->look);
        run->yaw -= by.x * 0.003f + stick.x * 2.5f * game->delta_time;
        run->pitch -= by.y * 0.003f - stick.y * 1.8f * game->delta_time;
        run->pitch = YCLAMP(run->pitch, deg_to_rad(-70.0f), deg_to_rad(35.0f));
    } else if (run->screen != SCREEN_PAUSE) {
        run->yaw += 0.25f * game->delta_time;
    }

    TRANSFORM_COMP* camera = yworld_get(tree->world, player.camera, tree->transform);
    if (!camera) return;
    camera->rotation = turned_by(run->pitch, run->yaw);
    const Vector3 back = Vector3_transform((Vector3){{{0.0f, 0.0f, 1.0f}}}, Quaternion_to_Matrice4(camera->rotation));
    // Nearer if there is a wall between them. It goes away again slowly.
    const Vector3 eyes = Vector3_add(place_get(game, run->player), (Vector3){{{0.0f, EYE_HEIGHT, 0.0f}}});
    const YPHYS_QUERY_FILTER filter = {.skip_moving = true};
    PHYSICS_RAY_HIT hit;
    const b8 is_hit = scene_physics_ray_cast(game->physics, eyes, back, player.camera_distance + 0.3f, &filter, &hit);
    const f32 room = is_hit ? YMAX(hit.distance - 0.3f, 0.5f) : player.camera_distance;
    run->camera_distance = YMIN(room, run->camera_distance + game->delta_time * 6.0f);
    // It is below the player in the scene, so it follows in the same frame.
    camera->position = Vector3_add((Vector3){{{0.0f, EYE_HEIGHT, 0.0f}}}, Vector3_multiply_scalar(back, run->camera_distance));
    yworld_add(tree->world, player.camera, tree->dirty, 0);
}
