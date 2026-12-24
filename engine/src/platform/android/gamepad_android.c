#include "platform/android/gamepad_android.h"

// Also built for desktop Linux, for the tests.
#if defined(YPLATFORM_LINUX)

#include "core/ymemory.h"

// Android's numbers for keys (AKEYCODE_*) and axes (AMOTION_EVENT_AXIS_*). They never change.
enum {
    CODE_BACK = 4,
    CODE_DPAD_UP = 19, CODE_DPAD_DOWN, CODE_DPAD_LEFT, CODE_DPAD_RIGHT,
    CODE_BUTTON_A = 96, CODE_BUTTON_B, CODE_BUTTON_C, CODE_BUTTON_X, CODE_BUTTON_Y, CODE_BUTTON_Z,
    CODE_BUTTON_L1, CODE_BUTTON_R1, CODE_BUTTON_L2, CODE_BUTTON_R2, CODE_BUTTON_THUMBL, CODE_BUTTON_THUMBR,
    CODE_BUTTON_START, CODE_BUTTON_SELECT, CODE_BUTTON_MODE
};
enum {
    AXIS_X = 0, AXIS_Y = 1,
    AXIS_Z = 11, AXIS_RX = 12, AXIS_RY = 13, AXIS_RZ = 14,
    AXIS_HAT_X = 15, AXIS_HAT_Y = 16,
    AXIS_LTRIGGER = 17, AXIS_RTRIGGER = 18, AXIS_GAS = 22, AXIS_BRAKE = 23
};

// Android names the buttons by position: A is the lower one, also on PlayStation and Nintendo gamepads.
// -1 if it isn't a button; the triggers are none.
static i32 button_from_key(i32 key_code) {
    switch (key_code) {
        case CODE_BUTTON_A: return GAMEPAD_BUTTON_SOUTH;
        case CODE_BUTTON_B: return GAMEPAD_BUTTON_EAST;
        case CODE_BUTTON_X: return GAMEPAD_BUTTON_WEST;
        case CODE_BUTTON_Y: return GAMEPAD_BUTTON_NORTH;
        case CODE_BUTTON_L1: return GAMEPAD_BUTTON_LEFT_SHOULDER;
        case CODE_BUTTON_R1: return GAMEPAD_BUTTON_RIGHT_SHOULDER;
        case CODE_BACK:  // some gamepads made for Android
        case CODE_BUTTON_SELECT: return GAMEPAD_BUTTON_BACK;
        case CODE_BUTTON_START: return GAMEPAD_BUTTON_START;
        case CODE_BUTTON_MODE: return GAMEPAD_BUTTON_GUIDE;
        case CODE_BUTTON_THUMBL: return GAMEPAD_BUTTON_LEFT_STICK;
        case CODE_BUTTON_THUMBR: return GAMEPAD_BUTTON_RIGHT_STICK;
        case CODE_DPAD_UP: return GAMEPAD_BUTTON_DPAD_UP;
        case CODE_DPAD_DOWN: return GAMEPAD_BUTTON_DPAD_DOWN;
        case CODE_DPAD_LEFT: return GAMEPAD_BUTTON_DPAD_LEFT;
        case CODE_DPAD_RIGHT: return GAMEPAD_BUTTON_DPAD_RIGHT;
        default: return -1;
    }
}

static b8 has_axes(const ANDROID_GAMEPAD* gamepad, u32 a, u32 b) {
    return ((gamepad->device_axes >> a) & (gamepad->device_axes >> b) & 1u) != 0;
}

static f32 clamped(f32 value, f32 min, f32 max) {
    return value < min ? min : (value > max ? max : value);
}

static f32 larger(f32 a, f32 b) {
    return a > b ? a : b;
}

// What the engine sees, from what the device sent.
static void result_update(ANDROID_GAMEPAD* gamepad) {
    gamepad->buttons = gamepad->key_buttons | gamepad->hat_buttons;
    const b8 analog = has_axes(gamepad, AXIS_LTRIGGER, AXIS_RTRIGGER) || has_axes(gamepad, AXIS_BRAKE, AXIS_GAS) ||
                      (has_axes(gamepad, AXIS_Z, AXIS_RZ) && has_axes(gamepad, AXIS_RX, AXIS_RY));
    for (u32 i = 0; i < 2; ++i) {
        // Gamepads with analog triggers often send these keys as well.
        gamepad->axes[GAMEPAD_AXIS_LEFT_TRIGGER + i] = analog ? gamepad->axis_triggers[i] : (gamepad->key_triggers[i] ? 1.0f : 0.0f);
    }
}

void android_gamepad_init(u32 device_axes, ANDROID_GAMEPAD* out_gamepad) {
    yzero_memory(out_gamepad, sizeof(ANDROID_GAMEPAD));
    out_gamepad->device_axes = device_axes;
}

b8 android_gamepad_has_key(i32 key_code) {
    return key_code == CODE_BUTTON_L2 || key_code == CODE_BUTTON_R2 || button_from_key(key_code) >= 0;
}

b8 android_gamepad_only_key(i32 key_code) {
    return key_code >= CODE_BUTTON_A && key_code <= CODE_BUTTON_MODE;
}

void android_gamepad_key(ANDROID_GAMEPAD* gamepad, i32 key_code, b8 pressed) {
    if (key_code == CODE_BUTTON_L2) gamepad->key_triggers[0] = pressed;
    if (key_code == CODE_BUTTON_R2) gamepad->key_triggers[1] = pressed;
    const i32 button = button_from_key(key_code);
    if (button >= 0) {
        const u32 bit = 1u << button;
        gamepad->key_buttons = pressed ? gamepad->key_buttons | bit : gamepad->key_buttons & ~bit;
    }
    result_update(gamepad);
}

void android_gamepad_motion(ANDROID_GAMEPAD* gamepad, const f32* values) {
    const b8 has_z = has_axes(gamepad, AXIS_Z, AXIS_RZ);
    const b8 has_rx = has_axes(gamepad, AXIS_RX, AXIS_RY);
    const b8 has_triggers = has_axes(gamepad, AXIS_LTRIGGER, AXIS_RTRIGGER);
    const b8 has_pedals = has_axes(gamepad, AXIS_BRAKE, AXIS_GAS);
    // Android doesn't know this gamepad: the axes are as the kernel names them.
    const b8 z_triggers = has_z && has_rx && !has_triggers && !has_pedals;

    // Android's y points down.
    f32* axes = gamepad->axes;
    axes[GAMEPAD_AXIS_LEFT_X] = clamped(values[AXIS_X], -1.0f, 1.0f);
    axes[GAMEPAD_AXIS_LEFT_Y] = clamped(-values[AXIS_Y], -1.0f, 1.0f);
    if (has_z || has_rx) {
        const b8 use_z = has_z && !z_triggers;
        axes[GAMEPAD_AXIS_RIGHT_X] = clamped(values[use_z ? AXIS_Z : AXIS_RX], -1.0f, 1.0f);
        axes[GAMEPAD_AXIS_RIGHT_Y] = clamped(-values[use_z ? AXIS_RZ : AXIS_RY], -1.0f, 1.0f);
    }

    f32 left = 0.0f, right = 0.0f;
    if (z_triggers) {
        // Android takes these for sticks: at rest they are at -1.
        left = values[AXIS_Z] * 0.5f + 0.5f;
        right = values[AXIS_RZ] * 0.5f + 0.5f;
    }
    if (has_triggers) {
        left = values[AXIS_LTRIGGER];
        right = values[AXIS_RTRIGGER];
    }
    if (has_pedals) {  // some send both
        left = larger(left, values[AXIS_BRAKE]);
        right = larger(right, values[AXIS_GAS]);
    }
    gamepad->axis_triggers[0] = clamped(left, 0.0f, 1.0f);
    gamepad->axis_triggers[1] = clamped(right, 0.0f, 1.0f);

    u32 hat = 0;
    if (values[AXIS_HAT_X] < -0.5f) hat |= 1u << GAMEPAD_BUTTON_DPAD_LEFT;
    if (values[AXIS_HAT_X] > 0.5f) hat |= 1u << GAMEPAD_BUTTON_DPAD_RIGHT;
    if (values[AXIS_HAT_Y] < -0.5f) hat |= 1u << GAMEPAD_BUTTON_DPAD_UP;
    if (values[AXIS_HAT_Y] > 0.5f) hat |= 1u << GAMEPAD_BUTTON_DPAD_DOWN;
    gamepad->hat_buttons = hat;
    result_update(gamepad);
}

#endif
