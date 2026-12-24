#include "platform/gamepad_hid.h"

#include <string.h>

b8 hid_name_is_xinput(const char* device_name) {
    for (const char* at = device_name; at[0] && at[1] && at[2]; ++at) {
        if ((at[0] == 'I' || at[0] == 'i') && (at[1] == 'G' || at[1] == 'g') && at[2] == '_') return true;
    }
    return false;
}

static u32 dpad_bits(b8 up, b8 right, b8 down, b8 left) {
    return ((u32)up << GAMEPAD_BUTTON_DPAD_UP) | ((u32)right << GAMEPAD_BUTTON_DPAD_RIGHT) |
           ((u32)down << GAMEPAD_BUTTON_DPAD_DOWN) | ((u32)left << GAMEPAD_BUTTON_DPAD_LEFT);
}

// From 0, up, clockwise in eighths. Others are the middle.
static u32 hat_bits(u32 direction) {
    if (direction > 7) return 0;
    return dpad_bits(direction == 7 || direction <= 1, direction >= 1 && direction <= 3, direction >= 3 && direction <= 5, direction >= 5);
}

//START PlayStation
#define USB_REPORT_SIZE 64
#define BLUETOOTH_REPORT_SIZE 78
#define INPUT_CHECKSUM_SEED 0xA1
#define OUTPUT_CHECKSUM_SEED 0xA2

// CRC-32 over a byte that isn't in the report, and the report without its last four bytes.
static u32 checksum(u8 seed, const u8* data, u32 size) {
    u32 crc = 0xFFFFFFFFu;
    for (u32 i = 0; i <= size; ++i) {
        crc ^= i == 0 ? seed : data[i - 1];
        for (u32 bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

b8 playstation_gamepad_init(u16 vendor, u16 product, u32 input_report_size, PLAYSTATION_GAMEPAD* out_gamepad) {
    if (vendor != INPUT_VENDOR_SONY || input_report_size < USB_REPORT_SIZE) return false;
    PLAYSTATION_GAMEPAD gamepad = {.bluetooth = input_report_size >= BLUETOOTH_REPORT_SIZE};
    switch (product) {
        case 0x05C4:  // the first one
        case 0x09CC:  // from 2016 on
        case 0x0BA0:  // Sony's wireless USB adapter
            gamepad.type = PLAYSTATION_DUALSHOCK4;
            break;
        case 0x0CE6: gamepad.type = PLAYSTATION_DUALSENSE; break;
        case 0x0DF2: gamepad.type = PLAYSTATION_DUALSENSE_EDGE; break;
        default: return false;
    }
    *out_gamepad = gamepad;
    return true;
}

const char* playstation_gamepad_name(const PLAYSTATION_GAMEPAD* gamepad) {
    switch (gamepad->type) {
        case PLAYSTATION_DUALSHOCK4: return "DualShock 4";
        case PLAYSTATION_DUALSENSE: return "DualSense";
        default: return "DualSense Edge";
    }
}

static f32 byte_stick(u8 value) {
    return (f32)value / 255.0f * 2.0f - 1.0f;
}

// Some gamepads that act like Sony's have only a button there.
static f32 byte_trigger(u8 value, b8 pressed) {
    return value == 0 && pressed ? 1.0f : (f32)value / 255.0f;
}

b8 playstation_gamepad_translate(const PLAYSTATION_GAMEPAD* gamepad, const u8* report, u32 size, u32* out_buttons, f32* out_axes) {
    if (size < 1) return false;
    const b8 is_dualshock = gamepad->type == PLAYSTATION_DUALSHOCK4;
    const u8* sticks;  // four bytes in every format
    b8 buttons_first = true;  // three bytes of buttons and then the triggers, or a counter in between
    if (report[0] == 0x01 && gamepad->bluetooth) {
        // The short report, until something is sent to the gamepad.
        if (size < 10) return false;
        sticks = report + 1;
    } else if (report[0] == 0x01) {
        if (size < USB_REPORT_SIZE) return false;
        sticks = report + 1;
        buttons_first = is_dualshock;
        // Sony's adapter without its gamepad.
        if (is_dualshock && (report[31] & 0x04)) return false;
    } else if (gamepad->bluetooth && report[0] == (is_dualshock ? 0x11 : 0x31)) {
        if (size < BLUETOOTH_REPORT_SIZE) return false;
        const u8* end = report + BLUETOOTH_REPORT_SIZE - 4;
        const u32 sent = (u32)end[0] | (u32)end[1] << 8 | (u32)end[2] << 16 | (u32)end[3] << 24;
        if (checksum(INPUT_CHECKSUM_SEED, report, BLUETOOTH_REPORT_SIZE - 4) != sent) return false;
        if (is_dualshock && !(report[1] & 0x80)) return false;  // only sound
        sticks = report + (is_dualshock ? 3 : 2);
        buttons_first = is_dualshock;
    } else {
        return false;
    }

    const u8* buttons = sticks + (buttons_first ? 4 : 7);
    const u8* triggers = sticks + (buttons_first ? 7 : 4);
    u32 result = hat_bits(buttons[0] & 0x0F);
    static const i8 first_targets[4] = {GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_NORTH};
    for (u32 i = 0; i < 4; ++i) result |= (u32)((buttons[0] >> (4 + i)) & 1) << first_targets[i];
    static const i8 second_targets[8] = {
        GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,  // the triggers
        GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
    };
    for (u32 i = 0; i < 8; ++i) {
        if (second_targets[i] >= 0) result |= (u32)((buttons[1] >> i) & 1) << second_targets[i];
    }
    result |= (u32)(buttons[2] & 1) << GAMEPAD_BUTTON_GUIDE;
    *out_buttons = result;

    // Down is positive there.
    out_axes[GAMEPAD_AXIS_LEFT_X] = byte_stick(sticks[0]);
    out_axes[GAMEPAD_AXIS_LEFT_Y] = -byte_stick(sticks[1]);
    out_axes[GAMEPAD_AXIS_RIGHT_X] = byte_stick(sticks[2]);
    out_axes[GAMEPAD_AXIS_RIGHT_Y] = -byte_stick(sticks[3]);
    out_axes[GAMEPAD_AXIS_LEFT_TRIGGER] = byte_trigger(triggers[0], (buttons[1] >> 2) & 1);
    out_axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = byte_trigger(triggers[1], (buttons[1] >> 3) & 1);
    return true;
}

static u8 motor_byte(f32 strength) {
    if (!(strength > 0.0f)) return 0;
    return strength >= 1.0f ? 255 : (u8)(strength * 255.0f + 0.5f);
}

static u32 output_report(PLAYSTATION_GAMEPAD* gamepad, b8 has_rumble, f32 low, f32 high, u8* out_report) {
    memset(out_report, 0, PLAYSTATION_RUMBLE_SIZE);
    u32 size;
    if (gamepad->type == PLAYSTATION_DUALSHOCK4) {
        u8* content;
        if (gamepad->bluetooth) {
            out_report[0] = 0x11;
            out_report[1] = 0xC0;  // has a checksum, and is no sound
            content = out_report + 3;
            size = BLUETOOTH_REPORT_SIZE;
        } else {
            out_report[0] = 0x05;
            content = out_report + 1;
            size = 32;
        }
        if (has_rumble) {
            content[0] = 0x01;  // only the motors: the light keeps its color
            content[3] = motor_byte(high);
            content[4] = motor_byte(low);
        }
    } else {
        u8* content;
        if (gamepad->bluetooth) {
            out_report[0] = 0x31;
            out_report[1] = (u8)(gamepad->sequence << 4);
            out_report[2] = 0x10;
            gamepad->sequence = (gamepad->sequence + 1) & 0x0F;
            content = out_report + 3;
            size = BLUETOOTH_REPORT_SIZE;
        } else {
            out_report[0] = 0x02;
            content = out_report + 1;
            size = 48;
        }
        if (has_rumble) {
            // The motors play sound; this makes them act like a DualShock's. Newer firmware has a better
            // way, but which one a DualSense has would have to be asked. The Edge always has it.
            content[0] = 0x02;
            if (gamepad->type == PLAYSTATION_DUALSENSE_EDGE) content[38] = 0x04;
            else content[0] |= 0x01;
            content[2] = motor_byte(high);
            content[3] = motor_byte(low);
        }
    }
    if (gamepad->bluetooth) {
        const u32 crc = checksum(OUTPUT_CHECKSUM_SEED, out_report, size - 4);
        for (u32 i = 0; i < 4; ++i) out_report[size - 4 + i] = (u8)(crc >> (8 * i));
    }
    return size;
}

u32 playstation_gamepad_rumble(PLAYSTATION_GAMEPAD* gamepad, f32 low, f32 high, u8 out_report[PLAYSTATION_RUMBLE_SIZE]) {
    return output_report(gamepad, true, low, high, out_report);
}

u32 playstation_gamepad_wake(PLAYSTATION_GAMEPAD* gamepad, u8 out_report[PLAYSTATION_RUMBLE_SIZE]) {
    return output_report(gamepad, false, 0.0f, 0.0f, out_report);
}
//END PlayStation

//START Others
// HID doesn't say what a button is for. These two orders are the usual ones, as SDL's list of
// gamepads (gamecontrollerdb.txt) shows for Windows.

// PlayStation's, and that of most gamepads for PCs: up to 14 buttons.
static const i8 common_targets[] = {
    GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_NORTH,
    GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,
    GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
    GAMEPAD_BUTTON_GUIDE,
};
// The one Android and Linux expect, with places for a C and a Z button: 15 or more.
static const i8 android_targets[] = {
    GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, -1, GAMEPAD_BUTTON_WEST,
    GAMEPAD_BUTTON_NORTH, -1, GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER,
    -1, -1, GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_START,
    GAMEPAD_BUTTON_GUIDE, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
};

i32 hid_axis_from_usage(u16 usage_page, u16 usage) {
    if (usage_page == 0x01) {  // generic desktop
        if (usage >= 0x30 && usage <= 0x35) return HID_AXIS_X + (usage - 0x30);
        if (usage == 0x39) return HID_AXIS_HAT;
    } else if (usage_page == 0x02) {  // simulation
        if (usage == 0xC4) return HID_AXIS_ACCELERATOR;
        if (usage == 0xC5) return HID_AXIS_BRAKE;
    }
    return -1;
}

void hid_gamepad_caps_axis(HID_GAMEPAD_CAPS* caps, u16 usage_page, u16 usage, u32 bits, i32 min, i32 max) {
    const i32 axis = hid_axis_from_usage(usage_page, usage);
    if (axis < 0) {
        // Generic desktop's slider, dial and wheel, and simulation's rudder, throttle and so on. Makers' own
        // pages say nothing about the layout.
        if ((usage_page == 0x01 && usage >= 0x36 && usage <= 0x38) || usage_page == 0x02) caps->has_other_axes = true;
        return;
    }
    if (max <= min && min >= 0 && bits > 0 && bits < 32) max = (i32)((1u << bits) - 1u);
    if (max <= min || (caps->axes & (1u << axis))) return;
    caps->axes |= 1u << axis;
    caps->axis_min[axis] = min;
    caps->axis_max[axis] = max;
}

static b8 has_axes(const HID_GAMEPAD_CAPS* caps, E_HID_AXIS a, E_HID_AXIS b) {
    return (caps->axes >> a) & (caps->axes >> b) & 1;
}

static b8 same_range(const HID_GAMEPAD_CAPS* caps, E_HID_AXIS a, E_HID_AXIS b) {
    return caps->axis_min[a] == caps->axis_min[b] && caps->axis_max[a] == caps->axis_max[b];
}

b8 hid_gamepad_init(const HID_GAMEPAD_CAPS* caps, HID_GAMEPAD* out_gamepad) {
    memset(out_gamepad, 0, sizeof(HID_GAMEPAD));
    // They have an order of their own, and by cable they send nothing before they are asked to.
    if (caps->vendor == INPUT_VENDOR_NINTENDO) return false;
    if (!has_axes(caps, HID_AXIS_X, HID_AXIS_Y) || !((caps->axes >> HID_AXIS_HAT) & 1) || caps->button_count < 10) return false;
    // The right stick. With all six axes, the other two are the triggers, as on PlayStation gamepads.
    const b8 has_z = has_axes(caps, HID_AXIS_Z, HID_AXIS_RZ);
    const b8 has_rx = has_axes(caps, HID_AXIS_RX, HID_AXIS_RY);
    if (!has_z && !has_rx) return false;
    const E_HID_AXIS right_x = has_z ? HID_AXIS_Z : HID_AXIS_RX;
    const E_HID_AXIS right_y = has_z ? HID_AXIS_RZ : HID_AXIS_RY;
    // Two sticks are alike. The axes of wheels and flight sticks often aren't.
    if (!same_range(caps, HID_AXIS_X, HID_AXIS_Y) || !same_range(caps, HID_AXIS_X, right_x) || !same_range(caps, HID_AXIS_X, right_y)) return false;
    if (caps->is_joystick && (caps->has_other_axes || caps->button_count > 14)) return false;

    out_gamepad->caps = *caps;
    out_gamepad->axis_targets[HID_AXIS_X] = GAMEPAD_AXIS_LEFT_X + 1;
    out_gamepad->axis_targets[HID_AXIS_Y] = GAMEPAD_AXIS_LEFT_Y + 1;
    out_gamepad->axis_targets[right_x] = GAMEPAD_AXIS_RIGHT_X + 1;
    out_gamepad->axis_targets[right_y] = GAMEPAD_AXIS_RIGHT_Y + 1;
    if (has_z && has_rx) {
        out_gamepad->axis_targets[HID_AXIS_RX] = GAMEPAD_AXIS_LEFT_TRIGGER + 1;
        out_gamepad->axis_targets[HID_AXIS_RY] = GAMEPAD_AXIS_RIGHT_TRIGGER + 1;
    } else if (has_axes(caps, HID_AXIS_BRAKE, HID_AXIS_ACCELERATOR)) {
        out_gamepad->axis_targets[HID_AXIS_BRAKE] = GAMEPAD_AXIS_LEFT_TRIGGER + 1;
        out_gamepad->axis_targets[HID_AXIS_ACCELERATOR] = GAMEPAD_AXIS_RIGHT_TRIGGER + 1;
    } else {
        out_gamepad->digital_triggers = true;
    }
    const b8 is_android = caps->button_count >= 15;
    out_gamepad->button_targets = is_android ? android_targets : common_targets;
    out_gamepad->button_target_count = is_android ? sizeof(android_targets) : sizeof(common_targets);
    out_gamepad->trigger_buttons[0] = is_android ? 8 : 6;
    out_gamepad->trigger_buttons[1] = is_android ? 9 : 7;
    return true;
}

i32 hid_axis_value(const HID_GAMEPAD* gamepad, E_HID_AXIS axis, u32 raw, u32 bits) {
    // Negative numbers come without their upper bits.
    if (gamepad->caps.axis_min[axis] < 0 && bits > 0 && bits < 32 && ((raw >> (bits - 1)) & 1)) raw |= ~0u << bits;
    return (i32)raw;
}

void hid_gamepad_translate(const HID_GAMEPAD* gamepad, u32 buttons, const i32* values, u32* out_buttons, f32* out_axes) {
    u32 result = 0;
    for (u32 i = 0; i < gamepad->button_target_count; ++i) {
        if (((buttons >> i) & 1) && gamepad->button_targets[i] >= 0) result |= 1u << gamepad->button_targets[i];
    }
    memset(out_axes, 0, sizeof(f32) * GAMEPAD_AXIS_COUNT);
    if (gamepad->digital_triggers) {
        out_axes[GAMEPAD_AXIS_LEFT_TRIGGER] = (f32)((buttons >> gamepad->trigger_buttons[0]) & 1);
        out_axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = (f32)((buttons >> gamepad->trigger_buttons[1]) & 1);
    }
    for (u32 i = 0; i < HID_AXIS_COUNT; ++i) {
        if (!((gamepad->caps.axes >> i) & 1)) continue;
        const i64 min = gamepad->caps.axis_min[i];
        const i64 max = gamepad->caps.axis_max[i];
        const i64 value = values[i];
        if (i == HID_AXIS_HAT) {
            // Outside of its range is the middle. Some know only four directions.
            if (value >= min && value <= max) result |= hat_bits((u32)((value - min) * (max - min == 3 ? 2 : 1)));
            continue;
        }
        if (gamepad->axis_targets[i] == 0) continue;
        const u32 axis = gamepad->axis_targets[i] - 1u;
        const i64 inside = value < min ? min : (value > max ? max : value);
        f32 position = (f32)((f64)(inside - min) / (f64)(max - min));
        if (axis < GAMEPAD_AXIS_LEFT_TRIGGER) {
            position = position * 2.0f - 1.0f;
            // Down is positive there.
            if (axis == GAMEPAD_AXIS_LEFT_Y || axis == GAMEPAD_AXIS_RIGHT_Y) position = -position;
        }
        out_axes[axis] = position;
    }
    *out_buttons = result;
}
//END Others
