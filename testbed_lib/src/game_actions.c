#include "game_actions.h"
#include "game_state.h"

#include <core/ymemory.h>
#include <renderer/camera.h>

enum { ACTION_SET_GAME, ACTION_SET_CONSOLE };

// Units per second.
static const f32 move_speed = 50.0f;
// Radians per second with the stick all the way. The arrow keys turn at half of it.
static const f32 look_speed = 2.0f;
// Radians per pixel the mouse moves.
static const f32 mouse_look_speed = 0.0025f;

void game_actions_setup(APPLICATION* game_instance) {
    GAME_ACTIONS* actions = &((TESTBED_GAME_STATE*)game_instance->state)->actions;
    INPUT_ACTION_MAP* map = &actions->map;
    yzero_memory(actions, sizeof(GAME_ACTIONS));
    input_action_map_init(map);

    actions->move = input_action_add(map, "move", INPUT_ACTION_VECTOR2, ACTION_SET_GAME);
    input_action_bind(map, actions->move, input_binding_key(KEY_W, KEYMAP_MODIFIER_NONE_BIT, 0, 1));
    input_action_bind(map, actions->move, input_binding_key(KEY_S, KEYMAP_MODIFIER_NONE_BIT, 0, -1));
    input_action_bind(map, actions->move, input_binding_key(KEY_A, KEYMAP_MODIFIER_NONE_BIT, -1, 0));
    input_action_bind(map, actions->move, input_binding_key(KEY_D, KEYMAP_MODIFIER_NONE_BIT, 1, 0));
    input_action_bind(map, actions->move, input_binding_gamepad(INPUT_GAMEPAD_LEFT_STICK, 1, 1));

    actions->look = input_action_add(map, "look", INPUT_ACTION_VECTOR2, ACTION_SET_GAME);
    input_action_bind(map, actions->look, input_binding_key(KEY_UP, KEYMAP_MODIFIER_NONE_BIT, 0, 0.5f));
    input_action_bind(map, actions->look, input_binding_key(KEY_DOWN, KEYMAP_MODIFIER_NONE_BIT, 0, -0.5f));
    input_action_bind(map, actions->look, input_binding_key(KEY_LEFT, KEYMAP_MODIFIER_NONE_BIT, -0.5f, 0));
    input_action_bind(map, actions->look, input_binding_key(KEY_RIGHT, KEYMAP_MODIFIER_NONE_BIT, 0.5f, 0));
    input_action_bind(map, actions->look, input_binding_gamepad(INPUT_GAMEPAD_RIGHT_STICK, 1, 1));

    actions->mouse_look = input_action_add(map, "mouse_look", INPUT_ACTION_BUTTON, ACTION_SET_GAME);
    input_action_bind(map, actions->mouse_look, input_binding_mouse_button(BUTTON_RIGHT, 1, 0));
    actions->mouse_turn = input_action_add(map, "mouse_turn", INPUT_ACTION_VECTOR2, ACTION_SET_GAME);
    input_action_bind(map, actions->mouse_turn, input_binding_mouse_move(mouse_look_speed, -mouse_look_speed));

    actions->fly = input_action_add(map, "fly", INPUT_ACTION_AXIS, ACTION_SET_GAME);
    input_action_bind(map, actions->fly, input_binding_key(KEY_SPACE, KEYMAP_MODIFIER_NONE_BIT, 1, 0));
    input_action_bind(map, actions->fly, input_binding_key(KEY_X, KEYMAP_MODIFIER_NONE_BIT, -1, 0));
    actions->view = input_action_add(map, "view", INPUT_ACTION_BUTTON, ACTION_SET_GAME);
    input_action_bind(map, actions->view, input_binding_key(KEY_C, KEYMAP_MODIFIER_NONE_BIT, 1, 0));
    input_action_bind(map, actions->fly, input_binding_gamepad(INPUT_GAMEPAD_RIGHT_TRIGGER, 1, 0));
    input_action_bind(map, actions->fly, input_binding_gamepad(INPUT_GAMEPAD_LEFT_TRIGGER, -1, 0));
}

void game_actions_update(APPLICATION* game_instance, f32 delta_time) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    GAME_ACTIONS* actions = &state->actions;
    Camera* camera = state->world_camera;

    // The camera stays put while the debug console is open.
    b8 console_open = debug_console_visible(&state->debug_console);
    if (console_open != actions->console_open) {
        if (console_open) input_action_set_push(&actions->map, ACTION_SET_CONSOLE, true);
        else input_action_set_pop(&actions->map);
        actions->console_open = console_open;
    }

    input_action_map_update(&actions->map, &actions->snapshot);

    // The first frame after an idle pause or a hitch covers all of it: don't jump that far.
    if (delta_time > 0.1f) delta_time = 0.1f;

    Vector2 move = input_action_vector2(&actions->snapshot, actions->move);
    const b8 is_walking = player_is_there(&state->world.player);
    const f32 fly = input_action_value(&actions->snapshot, actions->fly);
    if (is_walking) player_input(&state->world.player, move, 0.0f, input_action_just_pressed(&actions->snapshot, actions->fly) && fly > 0.0f, fly < -0.5f);
    if (is_walking && input_action_just_pressed(&actions->snapshot, actions->view)) player_view_change(&state->world.player);
    if (is_walking) move = (Vector2){0};
    if (move.y != 0.0f) camera_move_forward(camera, move.y * move_speed * delta_time);
    if (move.x != 0.0f) camera_move_right(camera, move.x * move_speed * delta_time);
    Vector2 look = input_action_vector2(&actions->snapshot, actions->look);
    if (look.x != 0.0f) camera_yaw(camera, -look.x * look_speed * delta_time);
    if (look.y != 0.0f) camera_pitch(camera, look.y * look_speed * delta_time);
    input_mouse_lock(input_action_down(&actions->snapshot, actions->mouse_look));
    if (input_mouse_locked()) {
        Vector2 turn = input_action_vector2(&actions->snapshot, actions->mouse_turn);
        if (turn.x != 0.0f) camera_yaw(camera, -turn.x);
        if (turn.y != 0.0f) camera_pitch(camera, turn.y);
    }
    if (fly != 0.0f && !is_walking) camera_move_up(camera, fly * move_speed * delta_time);
}
