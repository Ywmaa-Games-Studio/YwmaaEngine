#include "platform/linux/gamepad_evdev.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include <linux/input.h>

#include "core/ymemory.h"

// The layout follows the kernel's Documentation/input/gamepad.rst, plus what common drivers do
// differently.

static b8 bit_get(const u8* bits, u32 index) {
    return (bits[index / 8] >> (index % 8)) & 1;
}

b8 evdev_gamepad_init(const EVDEV_CAPS* caps, EVDEV_GAMEPAD* out_gamepad) {
    yzero_memory(out_gamepad, sizeof(EVDEV_GAMEPAD));
    if (!bit_get(caps->keys, BTN_GAMEPAD) || !bit_get(caps->axes, ABS_X) || !bit_get(caps->axes, ABS_Y)) return false;
    out_gamepad->swap_north_west = caps->swap_north_west;

    u8* targets = out_gamepad->axis_targets;
    targets[ABS_X] = GAMEPAD_AXIS_LEFT_X + 1;
    targets[ABS_Y] = GAMEPAD_AXIS_LEFT_Y + 1;
    const b8 has_rx = bit_get(caps->axes, ABS_RX) && bit_get(caps->axes, ABS_RY);
    const b8 has_z = bit_get(caps->axes, ABS_Z) && bit_get(caps->axes, ABS_RZ);
    if (has_rx) {
        targets[ABS_RX] = GAMEPAD_AXIS_RIGHT_X + 1;
        targets[ABS_RY] = GAMEPAD_AXIS_RIGHT_Y + 1;
    } else if (has_z) {
        // Xbox pads over Bluetooth, and many generic ones.
        targets[ABS_Z] = GAMEPAD_AXIS_RIGHT_X + 1;
        targets[ABS_RZ] = GAMEPAD_AXIS_RIGHT_Y + 1;
    }

    if (has_rx && has_z) {
        targets[ABS_Z] = GAMEPAD_AXIS_LEFT_TRIGGER + 1;
        targets[ABS_RZ] = GAMEPAD_AXIS_RIGHT_TRIGGER + 1;
    } else if (bit_get(caps->axes, ABS_BRAKE) && bit_get(caps->axes, ABS_GAS)) {
        targets[ABS_BRAKE] = GAMEPAD_AXIS_LEFT_TRIGGER + 1;
        targets[ABS_GAS] = GAMEPAD_AXIS_RIGHT_TRIGGER + 1;
    } else if (bit_get(caps->axes, ABS_HAT2X) && bit_get(caps->axes, ABS_HAT2Y)) {
        targets[ABS_HAT2Y] = GAMEPAD_AXIS_LEFT_TRIGGER + 1;
        targets[ABS_HAT2X] = GAMEPAD_AXIS_RIGHT_TRIGGER + 1;
    } else {
        out_gamepad->digital_triggers = true;
    }

    ycopy_memory(out_gamepad->axis_min, caps->axis_min, sizeof(caps->axis_min));
    ycopy_memory(out_gamepad->axis_max, caps->axis_max, sizeof(caps->axis_max));
    return true;
}

static void button_set(EVDEV_GAMEPAD* gamepad, E_GAMEPAD_BUTTONS button, b8 pressed) {
    const u32 bit = 1u << button;
    gamepad->buttons = pressed ? gamepad->buttons | bit : gamepad->buttons & ~bit;
}

static void key_event(EVDEV_GAMEPAD* gamepad, u16 code, b8 pressed) {
    switch (code) {
        case BTN_SOUTH: button_set(gamepad, GAMEPAD_BUTTON_SOUTH, pressed); break;
        case BTN_EAST: button_set(gamepad, GAMEPAD_BUTTON_EAST, pressed); break;
        case BTN_NORTH: button_set(gamepad, gamepad->swap_north_west ? GAMEPAD_BUTTON_WEST : GAMEPAD_BUTTON_NORTH, pressed); break;
        case BTN_WEST: button_set(gamepad, gamepad->swap_north_west ? GAMEPAD_BUTTON_NORTH : GAMEPAD_BUTTON_WEST, pressed); break;
        case BTN_TL: button_set(gamepad, GAMEPAD_BUTTON_LEFT_SHOULDER, pressed); break;
        case BTN_TR: button_set(gamepad, GAMEPAD_BUTTON_RIGHT_SHOULDER, pressed); break;
        // Pads with analog triggers often send these as well.
        case BTN_TL2: if (gamepad->digital_triggers) gamepad->axes[GAMEPAD_AXIS_LEFT_TRIGGER] = pressed ? 1.0f : 0.0f; break;
        case BTN_TR2: if (gamepad->digital_triggers) gamepad->axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = pressed ? 1.0f : 0.0f; break;
        case BTN_SELECT: button_set(gamepad, GAMEPAD_BUTTON_BACK, pressed); break;
        case BTN_START: button_set(gamepad, GAMEPAD_BUTTON_START, pressed); break;
        case BTN_MODE: button_set(gamepad, GAMEPAD_BUTTON_GUIDE, pressed); break;
        case BTN_THUMBL: button_set(gamepad, GAMEPAD_BUTTON_LEFT_STICK, pressed); break;
        case BTN_THUMBR: button_set(gamepad, GAMEPAD_BUTTON_RIGHT_STICK, pressed); break;
        case BTN_DPAD_UP: button_set(gamepad, GAMEPAD_BUTTON_DPAD_UP, pressed); break;
        case BTN_DPAD_DOWN: button_set(gamepad, GAMEPAD_BUTTON_DPAD_DOWN, pressed); break;
        case BTN_DPAD_LEFT: button_set(gamepad, GAMEPAD_BUTTON_DPAD_LEFT, pressed); break;
        case BTN_DPAD_RIGHT: button_set(gamepad, GAMEPAD_BUTTON_DPAD_RIGHT, pressed); break;
        default: break;
    }
}

static void axis_event(EVDEV_GAMEPAD* gamepad, u16 code, i32 value) {
    if (code >= EVDEV_ABS_COUNT) return;
    if (code == ABS_HAT0X) {
        button_set(gamepad, GAMEPAD_BUTTON_DPAD_LEFT, value < 0);
        button_set(gamepad, GAMEPAD_BUTTON_DPAD_RIGHT, value > 0);
        return;
    }
    if (code == ABS_HAT0Y) {
        button_set(gamepad, GAMEPAD_BUTTON_DPAD_UP, value < 0);
        button_set(gamepad, GAMEPAD_BUTTON_DPAD_DOWN, value > 0);
        return;
    }
    const f32 min = (f32)gamepad->axis_min[code];
    const f32 max = (f32)gamepad->axis_max[code];
    if (gamepad->axis_targets[code] == 0 || max <= min) return;
    const u32 axis = gamepad->axis_targets[code] - 1u;
    f32 result = ((f32)value - min) / (max - min);
    result = result < 0.0f ? 0.0f : (result > 1.0f ? 1.0f : result);
    if (axis < GAMEPAD_AXIS_LEFT_TRIGGER) {
        result = result * 2.0f - 1.0f;
        // The kernel's y points down.
        if (axis == GAMEPAD_AXIS_LEFT_Y || axis == GAMEPAD_AXIS_RIGHT_Y) result = -result;
    }
    gamepad->axes[axis] = result;
}

void evdev_gamepad_event(EVDEV_GAMEPAD* gamepad, u16 type, u16 code, i32 value) {
    if (type == EV_KEY) key_event(gamepad, code, value != 0);
    else if (type == EV_ABS) axis_event(gamepad, code, value);
}

#endif
