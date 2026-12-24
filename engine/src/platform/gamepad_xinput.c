#include "platform/gamepad_xinput.h"

// By XInput's bit. Bit 10 is the logo button, which only the undocumented XInputGetStateEx reports.
static const i8 button_targets[16] = {
    GAMEPAD_BUTTON_DPAD_UP, GAMEPAD_BUTTON_DPAD_DOWN, GAMEPAD_BUTTON_DPAD_LEFT, GAMEPAD_BUTTON_DPAD_RIGHT,
    GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
    GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, GAMEPAD_BUTTON_GUIDE, -1,
    GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_NORTH,
};

static f32 stick(i16 value) {
    // One step more to the left and down than to the right and up.
    return value <= -32767 ? -1.0f : (f32)value / 32767.0f;
}

void xinput_gamepad_translate(const XINPUT_PAD_STATE* pad, u32* out_buttons, f32* out_axes) {
    u32 buttons = 0;
    for (u32 i = 0; i < 16; ++i) {
        if (((pad->buttons >> i) & 1) && button_targets[i] >= 0) buttons |= 1u << button_targets[i];
    }
    *out_buttons = buttons;
    out_axes[GAMEPAD_AXIS_LEFT_X] = stick(pad->left_x);
    out_axes[GAMEPAD_AXIS_LEFT_Y] = stick(pad->left_y);  // up is positive there, too
    out_axes[GAMEPAD_AXIS_RIGHT_X] = stick(pad->right_x);
    out_axes[GAMEPAD_AXIS_RIGHT_Y] = stick(pad->right_y);
    out_axes[GAMEPAD_AXIS_LEFT_TRIGGER] = (f32)pad->left_trigger / 255.0f;
    out_axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = (f32)pad->right_trigger / 255.0f;
}

u16 xinput_motor_speed(f32 strength) {
    if (!(strength > 0.0f)) return 0;
    return strength >= 1.0f ? 65535 : (u16)(strength * 65535.0f);
}
