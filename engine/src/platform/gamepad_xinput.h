/**
 * @file gamepad_xinput.h
 * @brief Turns XInput's gamepad state into the engine's layout. Knows nothing of Windows, so tests
 * can run it anywhere.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/** @brief Laid out as XINPUT_GAMEPAD. */
typedef struct XINPUT_PAD_STATE {
    u16 buttons;
    u8 left_trigger;
    u8 right_trigger;
    i16 left_x;
    i16 left_y;
    i16 right_x;
    i16 right_y;
} XINPUT_PAD_STATE;

/**
 * @param out_buttons One bit per E_GAMEPAD_BUTTONS.
 * @param out_axes GAMEPAD_AXIS_COUNT values.
 */
void xinput_gamepad_translate(const XINPUT_PAD_STATE* pad, u32* out_buttons, f32* out_axes);
/** @brief A motor's speed for a strength of 0..1. */
u16 xinput_motor_speed(f32 strength);
