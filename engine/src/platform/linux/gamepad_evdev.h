/**
 * @file gamepad_evdev.h
 * @brief Turns a Linux input device's events into the engine's gamepad layout. Reads no devices
 * itself, so tests can run it on made-up ones.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

#define EVDEV_KEY_COUNT 0x300
#define EVDEV_ABS_COUNT 0x40

/** @brief What a device says about itself. */
typedef struct EVDEV_CAPS {
    /** @brief One bit per key code and per axis code, lowest bit first. */
    u8 keys[EVDEV_KEY_COUNT / 8];
    u8 axes[EVDEV_ABS_COUNT / 8];
    i32 axis_min[EVDEV_ABS_COUNT];
    i32 axis_max[EVDEV_ABS_COUNT];
    /**
     * @brief Some drivers (xpad, Steam) report the left face button as BTN_NORTH and the top one
     * as BTN_WEST: they go by the X and Y printed on Xbox pads, not by position.
     */
    b8 swap_north_west;
} EVDEV_CAPS;

typedef struct EVDEV_GAMEPAD {
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];

    b8 swap_north_west;
    b8 digital_triggers;
    /** @brief The gamepad axis + 1 for each device axis, or 0. */
    u8 axis_targets[EVDEV_ABS_COUNT];
    i32 axis_min[EVDEV_ABS_COUNT];
    i32 axis_max[EVDEV_ABS_COUNT];
} EVDEV_GAMEPAD;

/** @brief False if the device isn't a gamepad. */
b8 evdev_gamepad_init(const EVDEV_CAPS* caps, EVDEV_GAMEPAD* out_gamepad);
/** @brief Applies one event (type, code and value as in struct input_event). */
void evdev_gamepad_event(EVDEV_GAMEPAD* gamepad, u16 type, u16 code, i32 value);
