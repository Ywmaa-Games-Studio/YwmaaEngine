#pragma once

#include <input/input_action.h>

struct APPLICATION;

/** @brief The camera's actions, from keys and gamepads. */
typedef struct GAME_ACTIONS {
    INPUT_ACTION_MAP map;
    INPUT_ACTION_SNAPSHOT snapshot;
    INPUT_ACTION move;  // x: right, y: forward
    INPUT_ACTION look;  // x: right, y: up
    INPUT_ACTION fly;   // up
    INPUT_ACTION view;  // from behind the character of the course, or through its eyes
    INPUT_ACTION mouse_look;  // held: the mouse is locked and turns the camera
    INPUT_ACTION mouse_turn;  // radians, x: right, y: up
    b8 console_open;    // the console's set is on top
} GAME_ACTIONS;

void game_actions_setup(struct APPLICATION* game_instance);
void game_actions_update(struct APPLICATION* game_instance, f32 delta_time);
