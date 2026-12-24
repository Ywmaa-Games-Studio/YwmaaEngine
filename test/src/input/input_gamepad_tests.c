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
#endif

void input_gamepad_register_tests(void) {
    test_manager_register_test(test_gamepad_state, "Gamepad: connecting, taps, sticks and unplugging");
    test_manager_register_test(test_gamepad_focus, "Gamepad: at rest while the window has no focus");
    test_manager_register_test(test_gamepad_actions, "Gamepad: actions, capture and one player's pad");
#if defined(YPLATFORM_LINUX)
    test_manager_register_test(test_evdev_layouts, "Gamepad: Xbox, PlayStation and Nintendo layouts on Linux");
    test_manager_register_test(test_android_layouts, "Gamepad: layouts on Android");
    test_manager_register_test(test_xinput_layout, "Gamepad: XInput's layout and motor speeds");
#endif
}
