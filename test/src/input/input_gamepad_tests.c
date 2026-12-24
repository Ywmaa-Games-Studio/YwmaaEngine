#include "input_gamepad_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <input/input.h>
#include <input/input_action.h>

static void state_begin(void) {
    INPUT_STATE* old = input_state_get_current();
    if (old) input_state_destroy(old);
    input_state_set_current(input_state_create());
}

static void state_end(void) {
    input_state_destroy(input_state_get_current());
}

static const INPUT_GAMEPAD_INFO pad_info = {.name = "Test pad", .vendor = INPUT_VENDOR_SONY, .product = 1};
static const f32 at_rest[GAMEPAD_AXIS_COUNT] = {0};
#define BIT(button) (1u << (button))

static u8 test_gamepad_state(void) {
    state_begin();
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_SOUTH), at_rest);  // not connected
    expect_to_be_false(input_is_gamepad_button_pressed(0, GAMEPAD_BUTTON_SOUTH));
    input_process_gamepad_connected(0, &pad_info);
    input_process_gamepad_connected(INPUT_MAX_GAMEPADS, &pad_info);
    INPUT_GAMEPAD_INFO info;
    expect_to_be_true(input_gamepad_info(0, &info));
    expect_should_be(INPUT_VENDOR_SONY, info.vendor);
    expect_to_be_false(input_gamepad_info(1, &info));

    // A tap within the frame.
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_SOUTH), at_rest);
    input_process_gamepad(0, 0, at_rest);
    expect_to_be_false(input_is_gamepad_button_pressed(0, GAMEPAD_BUTTON_SOUTH));
    expect_to_be_true(input_is_gamepad_button_just_pressed(0, GAMEPAD_BUTTON_SOUTH));
    expect_to_be_true(input_is_gamepad_button_just_released(0, GAMEPAD_BUTTON_SOUTH));
    input_update(0);
    expect_to_be_false(input_is_gamepad_button_just_pressed(0, GAMEPAD_BUTTON_SOUTH));
    expect_to_be_false(input_needs_frame());

    // A held stick keeps frames coming; a worn one that doesn't rest at 0 doesn't.
    f32 axes[GAMEPAD_AXIS_COUNT] = {0.03f};
    input_process_gamepad(0, 0, axes);
    expect_to_be_false(input_needs_frame());
    axes[0] = 0.8f;
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_EAST), axes);
    input_update(0);
    expect_to_be_true(input_needs_frame());

    // Unplugging lets go of everything.
    input_process_gamepad_disconnected(0);
    expect_to_be_true(input_is_gamepad_button_just_released(0, GAMEPAD_BUTTON_EAST));
    expect_float_to_be(0.0f, input_get_gamepad_axis(0, GAMEPAD_AXIS_LEFT_X));
    expect_to_be_false(input_gamepad_connected(0));
    state_end();
    return true;
}

static u8 test_gamepad_focus(void) {
    state_begin();
    input_process_gamepad_connected(0, &pad_info);
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_SOUTH), at_rest);
    input_process_focus_lost();
    expect_to_be_false(input_is_gamepad_button_pressed(0, GAMEPAD_BUTTON_SOUTH));
    input_update(0);
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_SOUTH), at_rest);  // the window isn't focused
    expect_to_be_false(input_is_gamepad_button_just_pressed(0, GAMEPAD_BUTTON_SOUTH));
    input_process_focus_gained();
    input_process_gamepad(0, BIT(GAMEPAD_BUTTON_EAST), at_rest);
    expect_to_be_true(input_is_gamepad_button_pressed(0, GAMEPAD_BUTTON_EAST));
    state_end();
    return true;
}

static u8 test_gamepad_actions(void) {
    state_begin();
    static INPUT_ACTION_MAP map;
    INPUT_ACTION_SNAPSHOT snapshot = {0};
    input_action_map_init(&map);
    INPUT_ACTION jump = input_action_add(&map, "jump", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION move = input_action_add(&map, "move", INPUT_ACTION_VECTOR2, 0);
    INPUT_ACTION gas = input_action_add(&map, "gas", INPUT_ACTION_AXIS, 0);
    input_action_bind(&map, jump, input_binding_gamepad(GAMEPAD_BUTTON_SOUTH, 1, 0));
    input_action_bind(&map, move, input_binding_gamepad(INPUT_GAMEPAD_LEFT_STICK, 1, 1));
    input_action_bind(&map, gas, input_binding_gamepad(INPUT_GAMEPAD_RIGHT_TRIGGER, 1, 0));
    input_process_gamepad_connected(0, &pad_info);
    input_process_gamepad_connected(1, &pad_info);
    input_action_map_update(&map, &snapshot);
    input_update(0);

    // Either gamepad works, and the stick pushed further counts.
    f32 axes[GAMEPAD_AXIS_COUNT] = {0.1f, 0.0f};
    input_process_gamepad(0, 0, axes);
    axes[GAMEPAD_AXIS_LEFT_X] = 0.0f;
    axes[GAMEPAD_AXIS_LEFT_Y] = -1.0f;
    axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = 1.0f;
    input_process_gamepad(1, BIT(GAMEPAD_BUTTON_SOUTH), axes);
    input_action_map_update(&map, &snapshot);
    expect_to_be_true(input_action_just_pressed(&snapshot, jump));
    expect_float_to_be(0.0f, input_action_vector2(&snapshot, move).x);
    expect_float_to_be(-1.0f, input_action_vector2(&snapshot, move).y);
    expect_float_to_be(1.0f, input_action_value(&snapshot, gas));

    INPUT_BINDING captured;
    expect_to_be_true(input_binding_capture(&captured));
    expect_should_be(INPUT_SOURCE_GAMEPAD, captured.source);
    expect_should_be(GAMEPAD_BUTTON_SOUTH, captured.code);
    input_update(0);

    // A map for player one only.
    map.gamepads = BIT(0);
    input_action_map_update(&map, &snapshot);
    expect_should_be(0, snapshot.down);
    state_end();
    return true;
}

#if defined(YPLATFORM_LINUX)
#include <linux/input.h>
#include <platform/gamepad_xinput.h>
#include <platform/linux/gamepad_evdev.h>

static void caps_key(EVDEV_CAPS* caps, u32 code) {
    caps->keys[code / 8] |= (u8)(1u << (code % 8));
}

static void caps_axis(EVDEV_CAPS* caps, u32 code, i32 min, i32 max) {
    caps->axes[code / 8] |= (u8)(1u << (code % 8));
    caps->axis_min[code] = min;
    caps->axis_max[code] = max;
}

static u8 test_evdev_layouts(void) {
    EVDEV_GAMEPAD pad;

    // A mouse isn't a gamepad.
    EVDEV_CAPS mouse = {0};
    caps_key(&mouse, BTN_LEFT);
    expect_to_be_false(evdev_gamepad_init(&mouse, &pad));

    // Xbox pad, xpad driver: 16-bit sticks, triggers on Z and RZ, X and Y by their labels.
    EVDEV_CAPS xbox = {.swap_north_west = true};
    caps_key(&xbox, BTN_GAMEPAD);
    caps_axis(&xbox, ABS_X, -32768, 32767);
    caps_axis(&xbox, ABS_Y, -32768, 32767);
    caps_axis(&xbox, ABS_RX, -32768, 32767);
    caps_axis(&xbox, ABS_RY, -32768, 32767);
    caps_axis(&xbox, ABS_Z, 0, 255);
    caps_axis(&xbox, ABS_RZ, 0, 255);
    caps_axis(&xbox, ABS_HAT0X, -1, 1);
    caps_axis(&xbox, ABS_HAT0Y, -1, 1);
    expect_to_be_true(evdev_gamepad_init(&xbox, &pad));
    evdev_gamepad_event(&pad, EV_KEY, BTN_X, 1);
    expect_should_be(BIT(GAMEPAD_BUTTON_WEST), pad.buttons);
    evdev_gamepad_event(&pad, EV_KEY, BTN_X, 0);
    evdev_gamepad_event(&pad, EV_KEY, BTN_Y, 1);
    expect_should_be(BIT(GAMEPAD_BUTTON_NORTH), pad.buttons);
    evdev_gamepad_event(&pad, EV_KEY, BTN_Y, 0);
    evdev_gamepad_event(&pad, EV_ABS, ABS_Y, -32768);
    evdev_gamepad_event(&pad, EV_ABS, ABS_RX, 32767);
    evdev_gamepad_event(&pad, EV_ABS, ABS_RZ, 255);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_LEFT_Y]);  // up is positive
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    evdev_gamepad_event(&pad, EV_ABS, ABS_HAT0X, -1);
    evdev_gamepad_event(&pad, EV_ABS, ABS_HAT0Y, 1);
    expect_should_be((BIT(GAMEPAD_BUTTON_DPAD_LEFT) | BIT(GAMEPAD_BUTTON_DPAD_DOWN)), pad.buttons);
    evdev_gamepad_event(&pad, EV_ABS, ABS_HAT0X, 0);
    evdev_gamepad_event(&pad, EV_ABS, ABS_HAT0Y, 0);
    expect_should_be(0, pad.buttons);

    // PlayStation pad, playstation driver: 8-bit sticks, also sends its triggers as buttons.
    EVDEV_CAPS playstation = {0};
    caps_key(&playstation, BTN_GAMEPAD);
    const u32 axes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ};
    for (u32 i = 0; i < 6; ++i) caps_axis(&playstation, axes[i], 0, 255);
    expect_to_be_true(evdev_gamepad_init(&playstation, &pad));
    evdev_gamepad_event(&pad, EV_KEY, BTN_NORTH, 1);
    expect_should_be(BIT(GAMEPAD_BUTTON_NORTH), pad.buttons);
    evdev_gamepad_event(&pad, EV_ABS, ABS_Z, 51);
    evdev_gamepad_event(&pad, EV_KEY, BTN_TL2, 1);
    expect_float_to_be(0.2f, pad.axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    evdev_gamepad_event(&pad, EV_ABS, ABS_X, 0);
    expect_float_to_be(-1.0f, pad.axes[GAMEPAD_AXIS_LEFT_X]);

    // Xbox pad over Bluetooth: right stick on Z and RZ, triggers on BRAKE and GAS.
    EVDEV_CAPS bluetooth = {.swap_north_west = true};
    caps_key(&bluetooth, BTN_GAMEPAD);
    const u32 sticks[] = {ABS_X, ABS_Y, ABS_Z, ABS_RZ};
    for (u32 i = 0; i < 4; ++i) caps_axis(&bluetooth, sticks[i], 0, 65535);
    caps_axis(&bluetooth, ABS_BRAKE, 0, 1023);
    caps_axis(&bluetooth, ABS_GAS, 0, 1023);
    expect_to_be_true(evdev_gamepad_init(&bluetooth, &pad));
    evdev_gamepad_event(&pad, EV_ABS, ABS_RZ, 65535);
    evdev_gamepad_event(&pad, EV_ABS, ABS_GAS, 1023);
    expect_float_to_be(-1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_Y]);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);

    // Switch Pro: no analog triggers, so the trigger buttons stand in.
    EVDEV_CAPS nintendo = {0};
    caps_key(&nintendo, BTN_GAMEPAD);
    const u32 four[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};
    for (u32 i = 0; i < 4; ++i) caps_axis(&nintendo, four[i], -32767, 32767);
    expect_to_be_true(evdev_gamepad_init(&nintendo, &pad));
    evdev_gamepad_event(&pad, EV_KEY, BTN_TR2, 1);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);

    // Codes outside the tables are ignored.
    evdev_gamepad_event(&pad, EV_ABS, 0xFFFF, 1);
    evdev_gamepad_event(&pad, EV_KEY, 0xFFFF, 1);
    return true;
}

#include <platform/android/gamepad_android.h>

// Numbers from <android/keycodes.h> and <android/input.h>, which aren't there on a desktop.
static u8 test_android_layouts(void) {
    ANDROID_GAMEPAD pad;
    enum { X = 0, Y = 1, Z = 11, RX = 12, RY = 13, RZ = 14, HAT_X = 15, HAT_Y = 16, LTRIGGER = 17, RTRIGGER = 18, GAS = 22, BRAKE = 23 };
    const i32 key_a = 96, key_x = 99, key_l2 = 104, key_up = 19, key_back = 4, key_volume_up = 24;
    const u32 sticks = BIT(X) | BIT(Y) | BIT(Z) | BIT(RZ) | BIT(HAT_X) | BIT(HAT_Y);

    // The arrows and Back are also on keyboards.
    expect_to_be_true(android_gamepad_only_key(key_a));
    expect_to_be_false(android_gamepad_only_key(key_up));
    expect_to_be_true(android_gamepad_has_key(key_up));
    expect_to_be_true(android_gamepad_has_key(key_back));
    expect_to_be_false(android_gamepad_has_key(key_volume_up));

    // One Android knows: named triggers, right stick on Z and RZ.
    f32 values[ANDROID_GAMEPAD_AXIS_COUNT] = {0};
    android_gamepad_init(sticks | BIT(LTRIGGER) | BIT(RTRIGGER), &pad);
    android_gamepad_key(&pad, key_x, true);
    expect_should_be(BIT(GAMEPAD_BUTTON_WEST), pad.buttons);
    values[Y] = -1.0f;
    values[Z] = 0.5f;
    values[RZ] = 1.0f;
    values[LTRIGGER] = 0.25f;
    values[HAT_X] = 1.0f;
    android_gamepad_motion(&pad, values);
    android_gamepad_key(&pad, key_l2, true);  // the analog value counts
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_LEFT_Y]);  // up is positive
    expect_float_to_be(0.5f, pad.axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(-1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_Y]);
    expect_float_to_be(0.25f, pad.axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_should_be((BIT(GAMEPAD_BUTTON_WEST) | BIT(GAMEPAD_BUTTON_DPAD_RIGHT)), pad.buttons);
    // Letting go of one leaves the other.
    values[HAT_X] = 0.0f;
    android_gamepad_motion(&pad, values);
    expect_should_be(BIT(GAMEPAD_BUTTON_WEST), pad.buttons);

    // Xbox pad over Bluetooth: triggers on BRAKE and GAS.
    android_gamepad_init(sticks | BIT(BRAKE) | BIT(GAS), &pad);
    f32 pedals[ANDROID_GAMEPAD_AXIS_COUNT] = {0};
    pedals[GAS] = 1.0f;
    android_gamepad_motion(&pad, pedals);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    expect_float_to_be(0.0f, pad.axes[GAMEPAD_AXIS_LEFT_TRIGGER]);

    // One it doesn't know: triggers on Z and RZ, taken for sticks and so at -1 when at rest.
    android_gamepad_init(sticks | BIT(RX) | BIT(RY), &pad);
    f32 unknown[ANDROID_GAMEPAD_AXIS_COUNT] = {0};
    unknown[RX] = 1.0f;
    unknown[Z] = -1.0f;
    unknown[RZ] = 1.0f;
    android_gamepad_motion(&pad, unknown);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(0.0f, pad.axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);

    // Switch Pro: no analog triggers, so their keys stand in, also after the sticks move.
    android_gamepad_init(sticks, &pad);
    android_gamepad_key(&pad, key_l2, true);
    f32 rest[ANDROID_GAMEPAD_AXIS_COUNT] = {0};
    android_gamepad_motion(&pad, rest);
    expect_float_to_be(1.0f, pad.axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    android_gamepad_key(&pad, key_up, true);
    android_gamepad_motion(&pad, rest);
    expect_should_be(BIT(GAMEPAD_BUTTON_DPAD_UP), pad.buttons);
    return true;
}

static u8 test_xinput_layout(void) {
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];
    // By XInput's bit. Bit 11 has no meaning.
    const i32 expected[16] = {
        GAMEPAD_BUTTON_DPAD_UP, GAMEPAD_BUTTON_DPAD_DOWN, GAMEPAD_BUTTON_DPAD_LEFT, GAMEPAD_BUTTON_DPAD_RIGHT,
        GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
        GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, GAMEPAD_BUTTON_GUIDE, -1,
        GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_NORTH,
    };
    for (u32 i = 0; i < 16; ++i) {
        const XINPUT_PAD_STATE pad = {.buttons = (u16)BIT(i)};
        xinput_gamepad_translate(&pad, &buttons, axes);
        expect_should_be((expected[i] < 0 ? 0u : BIT(expected[i])), buttons);
    }
    const XINPUT_PAD_STATE pad = {.left_trigger = 255, .right_trigger = 51, .left_x = -32768, .left_y = 32767, .right_x = -32767, .right_y = 0};
    xinput_gamepad_translate(&pad, &buttons, axes);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);  // up is positive
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(0.0f, axes[GAMEPAD_AXIS_RIGHT_Y]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    expect_should_be(0, xinput_motor_speed(0.0f));
    expect_should_be(32767, xinput_motor_speed(0.5f));
    expect_should_be(65535, xinput_motor_speed(1.0f));
    return true;
}

#include <platform/gamepad_hid.h>

static void checksum_set(u8* report, u32 crc) {
    for (u32 i = 0; i < 4; ++i) report[74 + i] = (u8)(crc >> (8 * i));
}

static u32 checksum_get(const u8* report) {
    return (u32)report[74] | (u32)report[75] << 8 | (u32)report[76] << 16 | (u32)report[77] << 24;
}

static u8 test_playstation_reports(void) {
    PLAYSTATION_GAMEPAD pad;
    u32 buttons = 0;
    f32 axes[GAMEPAD_AXIS_COUNT];
    // Only Sony's, and only when they send their own reports.
    expect_to_be_false(playstation_gamepad_init(INPUT_VENDOR_MICROSOFT, 0x05C4, 64, &pad));
    expect_to_be_false(playstation_gamepad_init(INPUT_VENDOR_SONY, 0x0268, 64, &pad));  // DualShock 3
    expect_to_be_false(playstation_gamepad_init(INPUT_VENDOR_SONY, 0x05C4, 20, &pad));

    // DualShock 4 by cable: each button.
    expect_to_be_true(playstation_gamepad_init(INPUT_VENDOR_SONY, 0x09CC, 64, &pad));
    expect_to_be_false(pad.bluetooth);
    const i32 targets[3][8] = {
        {-1, -1, -1, -1, GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_NORTH},
        {GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1, GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK},
        {GAMEPAD_BUTTON_GUIDE, -1, -1, -1, -1, -1, -1, -1},  // the rest: touchpad and a counter
    };
    for (u32 byte = 0; byte < 3; ++byte) {
        for (u32 bit = byte == 0 ? 4 : 0; bit < 8; ++bit) {
            u8 report[64] = {0x01, 128, 128, 128, 128, 0x08};
            report[5 + byte] |= (u8)BIT(bit);
            expect_to_be_true(playstation_gamepad_translate(&pad, report, sizeof(report), &buttons, axes));
            expect_should_be((targets[byte][bit] < 0 ? 0u : BIT(targets[byte][bit])), buttons);
        }
    }
    const u32 up = BIT(GAMEPAD_BUTTON_DPAD_UP), down = BIT(GAMEPAD_BUTTON_DPAD_DOWN);
    const u32 left = BIT(GAMEPAD_BUTTON_DPAD_LEFT), right = BIT(GAMEPAD_BUTTON_DPAD_RIGHT);
    const u32 hats[10] = {up, up | right, right, right | down, down, down | left, left, left | up, 0, 0};
    for (u32 i = 0; i < 10; ++i) {
        const u8 report[64] = {0x01, 0, 0, 255, 255, (u8)i, 0, 0, 51, 255};
        expect_to_be_true(playstation_gamepad_translate(&pad, report, sizeof(report), &buttons, axes));
        expect_should_be(hats[i], buttons);
    }
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);  // up is positive
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_RIGHT_Y]);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);

    // Unknown, cut off, or from the adapter without its gamepad: nothing changes.
    u8 other[64] = {0x02};
    buttons = 0x1234;
    axes[0] = 5.0f;
    expect_to_be_false(playstation_gamepad_translate(&pad, other, sizeof(other), &buttons, axes));
    expect_to_be_false(playstation_gamepad_translate(&pad, other, 0, &buttons, axes));
    other[0] = 0x11;  // a Bluetooth report by cable
    expect_to_be_false(playstation_gamepad_translate(&pad, other, sizeof(other), &buttons, axes));
    other[0] = 0x01;
    expect_to_be_false(playstation_gamepad_translate(&pad, other, 63, &buttons, axes));
    other[31] = 0x04;
    expect_to_be_false(playstation_gamepad_translate(&pad, other, sizeof(other), &buttons, axes));
    expect_should_be(0x1234, buttons);
    expect_float_to_be(5.0f, axes[0]);

    // DualSense by cable: the triggers come before the buttons.
    expect_to_be_true(playstation_gamepad_init(INPUT_VENDOR_SONY, 0x0CE6, 64, &pad));
    const u8 sense[64] = {0x01, 255, 0, 0, 255, 51, 255, 99, 0x28, 0x01, 0x01};
    expect_to_be_true(playstation_gamepad_translate(&pad, sense, sizeof(sense), &buttons, axes));
    expect_should_be((BIT(GAMEPAD_BUTTON_SOUTH) | BIT(GAMEPAD_BUTTON_LEFT_SHOULDER) | BIT(GAMEPAD_BUTTON_GUIDE)), buttons);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    return true;
}

// The checksums are from zlib's crc32.
static u8 test_playstation_bluetooth(void) {
    PLAYSTATION_GAMEPAD pad;
    u32 buttons = 0;
    f32 axes[GAMEPAD_AXIS_COUNT];
    // DualShock 4. Windows makes its reports 547 bytes long, whatever was sent.
    expect_to_be_true(playstation_gamepad_init(INPUT_VENDOR_SONY, 0x05C4, 547, &pad));
    expect_to_be_true(pad.bluetooth);
    u8 full[547] = {0x11, 0xC0, 0, 255, 0, 128, 128, 0x28, 0x01, 0, 51, 255};
    checksum_set(full, 0xD0F2A741u);
    expect_to_be_true(playstation_gamepad_translate(&pad, full, sizeof(full), &buttons, axes));
    expect_should_be((BIT(GAMEPAD_BUTTON_SOUTH) | BIT(GAMEPAD_BUTTON_LEFT_SHOULDER)), buttons);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    expect_to_be_true(playstation_gamepad_translate(&pad, full, 78, &buttons, axes));
    expect_to_be_false(playstation_gamepad_translate(&pad, full, 77, &buttons, axes));
    full[8] ^= 0x02;  // damaged on the way
    expect_to_be_false(playstation_gamepad_translate(&pad, full, sizeof(full), &buttons, axes));

    // The short report, before anything is sent to it. The same for both.
    const u8 brief[10] = {0x01, 0, 128, 128, 128, 0x18, 0x20, 0x01, 255, 51};
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(playstation_gamepad_init(INPUT_VENDOR_SONY, i == 0 ? 0x05C4 : 0x0CE6, i == 0 ? 547 : 78, &pad));
        expect_to_be_true(playstation_gamepad_translate(&pad, brief, sizeof(brief), &buttons, axes));
        expect_should_be((BIT(GAMEPAD_BUTTON_WEST) | BIT(GAMEPAD_BUTTON_START) | BIT(GAMEPAD_BUTTON_GUIDE)), buttons);
        expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
        expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
        expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
        expect_to_be_false(playstation_gamepad_translate(&pad, brief, 9, &buttons, axes));
    }

    // DualSense.
    u8 sense[78] = {0x31, 0x11, 0, 255, 128, 128, 51, 0, 0, 0x83, 0x20, 0x01};
    checksum_set(sense, 0x1B98BD05u);
    expect_to_be_true(playstation_gamepad_translate(&pad, sense, sizeof(sense), &buttons, axes));
    expect_should_be((BIT(GAMEPAD_BUTTON_NORTH) | BIT(GAMEPAD_BUTTON_DPAD_RIGHT) | BIT(GAMEPAD_BUTTON_DPAD_DOWN) | BIT(GAMEPAD_BUTTON_START) | BIT(GAMEPAD_BUTTON_GUIDE)), buttons);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_to_be_false(playstation_gamepad_translate(&pad, sense, 77, &buttons, axes));
    sense[77] ^= 1;
    expect_to_be_false(playstation_gamepad_translate(&pad, sense, sizeof(sense), &buttons, axes));
    return true;
}

static u8 test_playstation_rumble(void) {
    PLAYSTATION_GAMEPAD pad;
    u8 report[PLAYSTATION_RUMBLE_SIZE];
    playstation_gamepad_init(INPUT_VENDOR_SONY, 0x05C4, 64, &pad);
    expect_should_be(32, playstation_gamepad_rumble(&pad, 1.0f, 0.5f, report));
    expect_should_be(0x05, report[0]);
    expect_should_be(0x01, report[1]);  // only the motors, not the light
    expect_should_be(128, report[4]);   // the light motor is on the right
    expect_should_be(255, report[5]);
    playstation_gamepad_init(INPUT_VENDOR_SONY, 0x05C4, 547, &pad);
    expect_should_be(78, playstation_gamepad_rumble(&pad, 1.0f, 0.5f, report));
    expect_should_be(0x11, report[0]);
    expect_should_be(128, report[6]);
    expect_should_be(255, report[7]);
    expect_should_be(0x53C5C2A3u, checksum_get(report));

    playstation_gamepad_init(INPUT_VENDOR_SONY, 0x0CE6, 64, &pad);
    expect_should_be(48, playstation_gamepad_rumble(&pad, 1.0f, 0.5f, report));
    expect_should_be(0x02, report[0]);
    expect_should_be(0x03, report[1]);
    expect_should_be(128, report[3]);
    expect_should_be(255, report[4]);
    playstation_gamepad_init(INPUT_VENDOR_SONY, 0x0CE6, 78, &pad);
    expect_should_be(78, playstation_gamepad_wake(&pad, report));
    expect_should_be(0, report[1]);
    expect_should_be(0, report[3]);  // changes nothing
    playstation_gamepad_rumble(&pad, 1.0f, 0.5f, report);
    expect_should_be(0x10, report[1]);  // counts
    expect_should_be(0x3677759Du, checksum_get(report));
    playstation_gamepad_init(INPUT_VENDOR_SONY, 0x0DF2, 64, &pad);
    playstation_gamepad_rumble(&pad, 0.0f, 0.0f, report);
    expect_should_be(0x02, report[1]);
    expect_should_be(0x04, report[39]);
    expect_should_be(0, report[4]);
    return true;
}

static u8 test_hid_layouts(void) {
    expect_to_be_true(hid_name_is_xinput("\\\\?\\HID#VID_045E&PID_028E&IG_00#7&1"));
    expect_to_be_false(hid_name_is_xinput("\\\\?\\HID#VID_054C&PID_09CC&MI_03#8&1"));
    expect_to_be_false(hid_name_is_xinput("IG"));

    HID_GAMEPAD pad;
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];

    // One for PCs: calls itself a joystick, twelve buttons, no analog triggers.
    HID_GAMEPAD_CAPS common = {.vendor = 0x046D, .is_joystick = true, .button_count = 12};
    const u16 sticks[4] = {0x30, 0x31, 0x32, 0x35};
    for (u32 i = 0; i < 4; ++i) hid_gamepad_caps_axis(&common, 0x01, sticks[i], 8, 0, 255);
    expect_to_be_false(hid_gamepad_init(&common, &pad));  // no directional pad
    hid_gamepad_caps_axis(&common, 0x01, 0x39, 4, 0, 7);
    expect_to_be_true(hid_gamepad_init(&common, &pad));
    i32 values[HID_AXIS_COUNT] = {[HID_AXIS_Z] = 255, [HID_AXIS_HAT] = 8};  // up, right, the middle
    hid_gamepad_translate(&pad, BIT(1) | BIT(6) | BIT(9), values, &buttons, axes);
    expect_should_be((BIT(GAMEPAD_BUTTON_SOUTH) | BIT(GAMEPAD_BUTTON_START)), buttons);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_Y]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(0.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    values[HID_AXIS_HAT] = 3;
    hid_gamepad_translate(&pad, 0, values, &buttons, axes);
    expect_should_be((BIT(GAMEPAD_BUTTON_DPAD_RIGHT) | BIT(GAMEPAD_BUTTON_DPAD_DOWN)), buttons);

    // Like a flight stick: a throttle, more buttons, or axes that differ.
    HID_GAMEPAD_CAPS flight = common;
    hid_gamepad_caps_axis(&flight, 0x01, 0x36, 8, 0, 255);
    expect_to_be_false(hid_gamepad_init(&flight, &pad));
    flight = common;
    flight.button_count = 16;
    expect_to_be_false(hid_gamepad_init(&flight, &pad));
    flight = common;
    flight.axis_max[HID_AXIS_X] = 16383;
    expect_to_be_false(hid_gamepad_init(&flight, &pad));
    // Nintendo's have a protocol of their own.
    HID_GAMEPAD_CAPS nintendo = common;
    nintendo.vendor = INPUT_VENDOR_NINTENDO;
    expect_to_be_false(hid_gamepad_init(&nintendo, &pad));

    // With all six axes, two are the triggers.
    HID_GAMEPAD_CAPS six = common;
    hid_gamepad_caps_axis(&six, 0x01, 0x33, 8, 0, 255);
    hid_gamepad_caps_axis(&six, 0x01, 0x34, 8, 0, 255);
    expect_to_be_true(hid_gamepad_init(&six, &pad));
    values[HID_AXIS_RX] = 51;
    hid_gamepad_translate(&pad, BIT(7), values, &buttons, axes);
    expect_float_to_be(0.2f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);
    expect_float_to_be(0.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);

    // Android's order: 15 buttons, pedals as triggers, 16 bits of which Windows makes -1, directions from 1.
    HID_GAMEPAD_CAPS android = {.vendor = 0x2DC8, .button_count = 15};
    for (u32 i = 0; i < 4; ++i) hid_gamepad_caps_axis(&android, 0x01, sticks[i], 16, 0, -1);
    hid_gamepad_caps_axis(&android, 0x01, 0x39, 4, 1, 8);
    hid_gamepad_caps_axis(&android, 0x02, 0xC4, 8, 0, 255);
    hid_gamepad_caps_axis(&android, 0x02, 0xC5, 8, 0, 255);
    expect_to_be_true(hid_gamepad_init(&android, &pad));
    const i32 wide[HID_AXIS_COUNT] = {[HID_AXIS_X] = 65535, [HID_AXIS_RZ] = 65535, [HID_AXIS_HAT] = 1, [HID_AXIS_ACCELERATOR] = 255};
    hid_gamepad_translate(&pad, BIT(0) | BIT(2) | BIT(3) | BIT(14), wide, &buttons, axes);
    expect_should_be((BIT(GAMEPAD_BUTTON_SOUTH) | BIT(GAMEPAD_BUTTON_WEST) | BIT(GAMEPAD_BUTTON_RIGHT_STICK) | BIT(GAMEPAD_BUTTON_DPAD_UP)), buttons);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_RIGHT_Y]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_TRIGGER]);
    expect_float_to_be(0.0f, axes[GAMEPAD_AXIS_LEFT_TRIGGER]);

    // Negative numbers, right stick on Rx and Ry, four directions, values outside of the range.
    HID_GAMEPAD_CAPS negative = {.button_count = 10};
    const u16 others[4] = {0x30, 0x31, 0x33, 0x34};
    for (u32 i = 0; i < 4; ++i) hid_gamepad_caps_axis(&negative, 0x01, others[i], 8, -127, 127);
    hid_gamepad_caps_axis(&negative, 0x01, 0x39, 4, 0, 3);
    expect_to_be_true(hid_gamepad_init(&negative, &pad));
    expect_should_be(-127, hid_axis_value(&pad, HID_AXIS_X, 0x81, 8));
    expect_should_be(127, hid_axis_value(&pad, HID_AXIS_X, 0x7F, 8));
    const i32 signed_values[HID_AXIS_COUNT] = {[HID_AXIS_X] = -128, [HID_AXIS_RX] = 127, [HID_AXIS_HAT] = 1};
    hid_gamepad_translate(&pad, 0xFFFF0000u, signed_values, &buttons, axes);
    expect_should_be(BIT(GAMEPAD_BUTTON_DPAD_RIGHT), buttons);
    expect_float_to_be(-1.0f, axes[GAMEPAD_AXIS_LEFT_X]);
    expect_float_to_be(1.0f, axes[GAMEPAD_AXIS_RIGHT_X]);
    expect_float_to_be(0.0f, axes[GAMEPAD_AXIS_LEFT_Y]);
    return true;
}
#endif

void input_gamepad_register_tests(void) {
    test_manager_register_test(test_gamepad_state, "Gamepad: connecting, taps, sticks and unplugging");
    test_manager_register_test(test_gamepad_focus, "Gamepad: at rest while the window has no focus");
    test_manager_register_test(test_gamepad_actions, "Gamepad: actions, capture and one player's pad");
#if defined(YPLATFORM_LINUX)
    test_manager_register_test(test_evdev_layouts, "Gamepad: Xbox, PlayStation and Nintendo layouts on Linux");
    test_manager_register_test(test_android_layouts, "Gamepad: layouts on Android");
    test_manager_register_test(test_xinput_layout, "Gamepad: XInput's layout and motor speeds");
    test_manager_register_test(test_playstation_reports, "Gamepad: PlayStation reports by cable, unknown and cut off ones");
    test_manager_register_test(test_playstation_bluetooth, "Gamepad: PlayStation reports over Bluetooth, with their checksum");
    test_manager_register_test(test_playstation_rumble, "Gamepad: PlayStation rumble reports");
    test_manager_register_test(test_hid_layouts, "Gamepad: layouts from HID descriptions");
#endif
}
