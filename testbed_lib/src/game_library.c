#include "game_library.h"

#include "mover.h"
#include "player.h"

#include <core/logger.h>
#include <core/plugin_schedule.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>

#define MOUSE_LOOK_SPEED 0.0025f
#define KEY_LOOK_SPEED 1.0f

static PLAYER player;
// The player turns this one. The game's camera follows the Camera of the scene, which follows this one.
static Camera view;
static ENTITY_HANDLE camera_entity;

b8 game_library_types_register(struct YWORLD* world) {
    return mover_type_register(world) && player_type_register(world);
}

//START As the project's game
static GAME game_with_view(const GAME* game) {
    GAME result = *game;
    result.camera = &view;
    return result;
}

static void camera_follow(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    const GAME game = game_with_view(context->frame_user_data);
    const GAME* real = context->frame_user_data;
    player_look(&player, &game);
    const Vector3 position = camera_position_get(&view), angles = camera_rotation_euler_get(&view);
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = position;
    place.rotation = Quaternion_multiply(Quaternion_from_axis_angle(Vector3_up(), angles.y, true), Quaternion_from_axis_angle(Vector3_right(), angles.x, true));
    yworld_add(game.tree->world, camera_entity, game.tree->transform, &place);
    // Without waiting for the next frame.
    if (real->camera) {
        camera_position_set(real->camera, position);
        camera_rotation_euler_set(real->camera, angles);
    }
}

static b8 start(GAME* game) {
    view = camera_create();
    const GAME with_view = game_with_view(game);
    if (!player_start(&player, &with_view)) return true;
    // So that the camera belongs to the game.
    const TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    camera_entity = yworld_spawn(game->tree->world, (COMPONENT_VALUE[]){{game->tree->transform, &place}, {game->tree->world_transform, 0}, {game->tree->camera, 0}}, 3);
    return plugin_schedule_handle_is_valid(plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "camera_follow", .stage = STAGE_PRE_RENDER, .fn = camera_follow, .flags = PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY | PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
}

static f32 keys(E_KEYS less, E_KEYS more) {
    return (f32)input_is_key_pressed(more) - (f32)input_is_key_pressed(less);
}

static void update(GAME* game) {
    if (!player_is_there(&player)) return;
    f32 x = 0, y = 0;
    if (input_is_button_pressed(BUTTON_RIGHT)) input_get_mouse_motion(&x, &y);
    camera_yaw(&view, -x * MOUSE_LOOK_SPEED - keys(KEY_LEFT, KEY_RIGHT) * KEY_LOOK_SPEED * game->delta_time);
    camera_pitch(&view, -y * MOUSE_LOOK_SPEED + keys(KEY_DOWN, KEY_UP) * KEY_LOOK_SPEED * game->delta_time);
    player_input(&player, (Vector2){{{keys(KEY_A, KEY_D), keys(KEY_S, KEY_W)}}}, 0.0f, input_is_key_just_pressed(KEY_SPACE), input_is_key_pressed(KEY_X));
    if (input_is_key_just_pressed(KEY_C)) player_view_change(&player);
    const GAME with_view = game_with_view(game);
    player_turn(&player, &with_view);
}

static void fixed_update(GAME* game) {
    movers_step(game, (f32)(game->step + 1) * game->delta_time);
    if (player_is_there(&player)) player_step(&player, game);
}

static void state_reset(void) {
    player = (PLAYER){0};
    view = (Camera){0};
    camera_entity = ENTITY_HANDLE_INVALID;
}

static void stop(GAME* game) {
    (void)game;
    state_reset();
}

static void unload(void) {
    state_reset();
}

GAME_LIB_EXPORT b8 testbed_lib_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = game_library_types_register, .unload = unload, .start = start, .update = update, .stop = stop, .fixed_update = fixed_update};
    return true;
}
//END As the project's game
