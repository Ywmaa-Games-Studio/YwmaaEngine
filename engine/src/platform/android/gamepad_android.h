/**
 * @file gamepad_android.h
 * @brief Turns Android's key and joystick events into the engine's gamepad layout. Uses nothing of
 * Android itself, so tests can run it elsewhere.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/** @brief Axes are numbered like Android's AMOTION_EVENT_AXIS_*, below this. */
#define ANDROID_GAMEPAD_AXIS_COUNT 24
/** @brief One bit for each axis that is used. */
#define ANDROID_GAMEPAD_AXES 0x00C7F803u

typedef struct ANDROID_GAMEPAD {
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];

    /** @brief One bit per axis the device has. */
    u32 device_axes;
    // The directional pad comes as keys from some gamepads and as axes from others.
    u32 key_buttons;
    u32 hat_buttons;
    b8 key_triggers[2];
    f32 axis_triggers[2];
} ANDROID_GAMEPAD;

/** @brief At rest. */
void android_gamepad_init(u32 device_axes, ANDROID_GAMEPAD* out_gamepad);
/** @brief Whether android_gamepad_key takes this AKEYCODE_*. */
b8 android_gamepad_has_key(i32 key_code);
/** @brief Whether only gamepads have this AKEYCODE_*, unlike the arrows. */
b8 android_gamepad_only_key(i32 key_code);
void android_gamepad_key(ANDROID_GAMEPAD* gamepad, i32 key_code, b8 pressed);
/** @param values ANDROID_GAMEPAD_AXIS_COUNT of them. */
void android_gamepad_motion(ANDROID_GAMEPAD* gamepad, const f32* values);
