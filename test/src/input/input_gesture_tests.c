#include "input_gesture_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <input/input.h>
#include <input/input_gesture.h>
#include <input/input_record.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <platform/platform_pinch.h>
#include <platform/platform_touch.h>

static INPUT_STATE* state;
static INPUT_GESTURES gestures;

static void gestures_begin(void) {
    state = input_state_create();
    input_state_set_current(state);
    input_gestures_init(&gestures, 1.0f);
}

static void gestures_end(void) {
    input_state_destroy(state);
    state = 0;
}

// One tick of 1/64 s, which adds up exactly.
static void tick(void) {
    input_gestures_update(&gestures, 0.015625f, 0, 0);
    input_update(0);
}

static void ticks(u32 count) {
    for (u32 i = 0; i < count; ++i) tick();
}

static b8 near(f32 expected, f32 actual) {
    return yabs(expected - actual) < 0.01f;
}

static u8 test_taps(void) {
    gestures_begin();
    input_process_touch_pressed(1, 100, 100);
    ticks(4);
    expect_should_be(0, gestures.tap_count);
    input_process_touch_moved(1, 104, 100);  // not far enough to count
    input_process_touch_released(1, 104, 100);
    tick();
    expect_should_be(1, gestures.tap_count);
    expect_should_be(1, gestures.most_fingers);
    expect_float_to_be(100.0f, gestures.position.x);
    expect_to_be_false(gestures.active);
    tick();
    expect_should_be(0, gestures.tap_count);

    // Landed and lifted within one tick, soon after: a double tap.
    ticks(5);
    input_process_touch_pressed(2, 110, 100);
    input_process_touch_released(2, 110, 100);
    tick();
    expect_should_be(2, gestures.tap_count);
    // Too late, or too far away.
    ticks(30);
    input_process_touch_pressed(3, 110, 100);
    input_process_touch_released(3, 110, 100);
    tick();
    expect_should_be(1, gestures.tap_count);
    input_process_touch_pressed(4, 300, 100);
    input_process_touch_released(4, 300, 100);
    tick();
    expect_should_be(1, gestures.tap_count);

    // Two fingers.
    ticks(30);
    input_process_touch_pressed(5, 100, 100);
    tick();
    input_process_touch_pressed(6, 200, 100);
    tick();
    input_process_touch_released(5, 100, 100);
    tick();
    expect_should_be(0, gestures.tap_count);
    input_process_touch_released(6, 200, 100);
    tick();
    expect_should_be(1, gestures.tap_count);
    expect_should_be(2, gestures.most_fingers);
    expect_float_to_be(150.0f, gestures.position.x);

    // The system took the finger over.
    platform_touch_pressed(7, 100, 100);
    tick();
    platform_touch_cancelled(7);
    tick();
    expect_should_be(0, gestures.tap_count);
    expect_should_be(0, gestures.finger_count);
    gestures_end();
    return true;
}

static u8 test_long_press(void) {
    gestures_begin();
    input_process_touch_pressed(1, 100, 100);
    u32 pressed = 0;
    for (u32 i = 0; i < 60; ++i) {
        tick();
        if (gestures.long_pressed) pressed++;
        if (i == 30) expect_should_be(0, pressed);
    }
    expect_should_be(1, pressed);
    expect_to_be_true(gestures.held);
    // Press and drag.
    input_process_touch_moved(1, 130, 100);
    tick();
    expect_to_be_true(gestures.began && gestures.active && gestures.held);
    input_process_touch_released(1, 130, 100);
    tick();
    expect_to_be_true(gestures.ended && gestures.held);
    expect_should_be(0, gestures.tap_count);
    tick();
    expect_to_be_false(gestures.held);

    // Held without moving: no tap. And one slow frame doesn't make a long press.
    input_process_touch_pressed(2, 100, 100);
    ticks(60);
    input_process_touch_released(2, 100, 100);
    tick();
    expect_should_be(0, gestures.tap_count);
    input_process_touch_pressed(3, 100, 100);
    tick();
    input_process_touch_released(3, 100, 100);
    input_gestures_update(&gestures, 3.0f, 0, 0);
    input_update(0);
    expect_should_be(1, gestures.tap_count);
    gestures_end();
    return true;
}

static u8 test_drag(void) {
    gestures_begin();
    input_process_touch_pressed(1, 100, 100);
    tick();
    input_process_touch_moved(1, 108, 100);
    tick();
    expect_to_be_false(gestures.active);
    input_process_touch_moved(1, 112, 100);
    tick();
    expect_to_be_true(gestures.began);
    expect_float_to_be(4.0f, gestures.pan.x);
    f32 x = 112.0f;
    for (u32 i = 0; i < 20; ++i) {
        x += 5.0f;
        input_process_touch_moved(1, (i16)x, 100);
        tick();
        expect_float_to_be(5.0f, gestures.pan.x);
        expect_to_be_false(gestures.began);
    }
    // 5 pixels in 1/64 s. Lifting doesn't slow it down.
    expect_to_be_true(yabs(gestures.velocity.x - 320.0f) < 10.0f);
    input_process_touch_released(1, (i16)x, 100);
    tick();
    expect_to_be_true(gestures.ended);
    expect_to_be_false(gestures.active || gestures.cancelled);
    expect_to_be_true(yabs(gestures.velocity.x - 320.0f) < 10.0f);
    tick();
    expect_to_be_false(gestures.ended);
    expect_float_to_be(0.0f, gestures.velocity.x);

    // Resting before lifting: no speed left. Cancelled: says so.
    input_process_touch_pressed(2, 0, 0);
    tick();
    input_process_touch_moved(2, 100, 0);
    ticks(30);
    expect_to_be_true(yabs(gestures.velocity.x) < 1.0f);
    platform_touch_cancelled(2);
    tick();
    expect_to_be_true(gestures.ended && gestures.cancelled);

    // The whole drag between two ticks.
    input_process_touch_pressed(3, 0, 0);
    input_process_touch_moved(3, 50, 0);
    input_process_touch_released(3, 50, 0);
    tick();
    expect_to_be_true(gestures.ended && gestures.began);
    expect_should_be(0, gestures.tap_count);
    expect_float_to_be(50.0f, gestures.pan.x);
    gestures_end();
    return true;
}

static u8 test_pinch_and_turn(void) {
    gestures_begin();
    // Something whose origin is under the first finger.
    Vector2 position = {{{100.0f, 100.0f}}};
    f32 scale = 1.0f, rotation = 0.0f;
    gestures.settings.move_distance = 0.0f;
    gestures.settings.turn_angle = 0.0f;
    input_process_touch_pressed(1, 100, 100);
    input_process_touch_pressed(2, 200, 100);
    tick();
    // The second finger goes twice as far away, and a quarter turn clockwise.
    for (i16 i = 1; i <= 10; ++i) {
        input_process_touch_moved(2, (i16)(200 + i * 10), 100);
        input_gestures_update(&gestures, 0.015625f, 0, 0);
        input_gestures_apply(&gestures, &position, &scale, &rotation);
        input_update(0);
    }
    expect_to_be_true(near(2.0f, scale));
    expect_to_be_true(near(0.0f, rotation));
    for (i16 i = 1; i <= 10; ++i) {
        input_process_touch_moved(2, (i16)(300 - i * 20), (i16)(100 + i * 20));
        input_gestures_update(&gestures, 0.015625f, 0, 0);
        input_gestures_apply(&gestures, &position, &scale, &rotation);
        input_update(0);
    }
    expect_to_be_true(near(2.0f, scale));
    expect_to_be_true(near(Y_HALF_PI, rotation));
    // It stayed under the first finger.
    expect_to_be_true(yabs(position.x - 100.0f) < 0.1f && yabs(position.y - 100.0f) < 0.1f);

    // Fingers that come and go don't make it jump.
    input_process_touch_pressed(3, 700, 700);
    tick();
    expect_to_be_true(near(0.0f, gestures.pan.x) && near(1.0f, gestures.scale) && near(0.0f, gestures.rotation));
    input_process_touch_released(1, 100, 100);
    tick();
    expect_to_be_true(near(0.0f, gestures.pan.x) && near(1.0f, gestures.scale) && near(0.0f, gestures.rotation));
    expect_to_be_true(gestures.active);
    expect_should_be(3, gestures.most_fingers);
    input_process_touch_released(2, 100, 300);
    input_process_touch_released(3, 700, 700);
    tick();
    expect_to_be_true(gestures.ended);

    // A small turn is left out until it is enough.
    gestures.settings.turn_angle = 0.14f;
    input_process_touch_pressed(4, 100, 100);
    input_process_touch_pressed(5, 200, 100);
    tick();
    input_process_touch_moved(5, 200, 105);
    tick();
    expect_float_to_be(0.0f, gestures.rotation);
    input_process_touch_moved(5, 200, 120);
    tick();
    input_process_touch_moved(5, 200, 130);
    tick();
    expect_to_be_true(gestures.rotation > 0.05f);

    // Fingers in the same place don't divide by zero.
    input_process_touch_moved(5, 100, 100);
    tick();
    expect_to_be_true(gestures.scale > 0.0f && gestures.scale < 2.0f);
    tick();
    expect_float_to_be(1.0f, gestures.scale);
    gestures_end();
    return true;
}

static b8 left_half(void* user_data, f32 x, f32 y) {
    (void)y;
    return x < *(const f32*)user_data;
}

static u8 test_own_fingers(void) {
    gestures_begin();
    f32 middle = 500.0f;
    input_process_touch_pressed(1, 600, 100);
    input_process_touch_pressed(2, 100, 100);
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    input_update(0);
    expect_should_be(1, gestures.finger_count);
    // Whose it is was settled when it landed.
    input_process_touch_moved(1, 100, 300);
    input_process_touch_moved(2, 700, 100);
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    input_update(0);
    expect_should_be(1, gestures.finger_count);
    expect_float_to_be(700.0f, gestures.position.x);

    // It lifted while nobody looked, such as in a closed window.
    input_process_touch_released(2, 700, 100);
    input_update(0);
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    expect_should_be(0, gestures.finger_count);
    expect_to_be_true(gestures.ended && gestures.cancelled);

    // More than fit in one frame: nothing gets stuck.
    for (u32 i = 0; i < 100; ++i) {
        input_process_touch_pressed(10, 10, 10);
        input_process_touch_released(10, 10, 10);
    }
    INPUT_TOUCH_CHANGE change;
    expect_to_be_true(input_get_touch_change(INPUT_MAX_TOUCH_CHANGES - 1, &change));
    expect_to_be_false(input_get_touch_change(INPUT_MAX_TOUCH_CHANGES, &change));
    ticks(2);
    expect_should_be(0, gestures.finger_count);
    expect_to_be_false(input_get_touch_change(0, &change));
    gestures_end();
    return true;
}

// What a run of gestures came to.
typedef struct GESTURE_SUM {
    u32 taps, long_presses, ends, cancels;
    Vector2 position;
    f32 scale, rotation;
} GESTURE_SUM;

static void sum_tick(GESTURE_SUM* sum) {
    input_gestures_update(&gestures, 0.015625f, 0, 0);
    input_gestures_apply(&gestures, &sum->position, &sum->scale, &sum->rotation);
    sum->taps += gestures.tap_count;
    sum->long_presses += gestures.long_pressed;
    sum->ends += gestures.ended;
    sum->cancels += gestures.ended && gestures.cancelled;
    input_update(0);
}

static u8 test_replay(void) {
    gestures_begin();
    GESTURE_SUM first = {.scale = 1.0f}, second = {.scale = 1.0f};
    expect_to_be_true(input_record_start());
    input_update(0);
    input_process_touch_pressed(1, 10, 10);
    input_process_touch_released(1, 10, 10);
    sum_tick(&first);
    input_process_touch_pressed(2, 10, 10);
    for (u32 i = 0; i < 40; ++i) sum_tick(&first);
    input_process_touch_released(2, 10, 10);
    sum_tick(&first);
    input_process_touch_pressed(3, 100, 100);
    input_process_touch_pressed(4, 200, 100);
    sum_tick(&first);
    for (i16 i = 1; i <= 10; ++i) {
        input_process_touch_moved(3, (i16)(100 - i * 4), (i16)(100 + i * 7));
        input_process_touch_moved(4, (i16)(200 + i * 9), (i16)(100 - i * 5));
        sum_tick(&first);
    }
    input_process_cancelled();
    input_process_touch_released(3, 60, 170);
    input_process_touch_released(4, 290, 50);
    sum_tick(&first);
    INPUT_RECORDING recording;
    expect_to_be_true(input_record_stop(&recording));
    expect_should_be(1, first.taps);
    expect_should_be(1, first.long_presses);
    expect_should_be(1, first.ends);
    expect_should_be(1, first.cancels);
    expect_to_be_true(first.scale > 1.5f && first.rotation < -0.3f);

    input_gestures_init(&gestures, 1.0f);
    expect_to_be_true(input_replay_start(&recording));
    while (input_replay_active()) {
        input_frame_begin(0);
        if (input_replay_active()) sum_tick(&second);
    }
    expect_should_be(first.taps, second.taps);
    expect_should_be(first.long_presses, second.long_presses);
    expect_should_be(first.ends, second.ends);
    expect_should_be(first.cancels, second.cancels);
    expect_to_be_true(first.scale == second.scale && first.rotation == second.rotation);
    expect_to_be_true(first.position.x == second.position.x && first.position.y == second.position.y);
    input_recording_destroy(&recording);
    gestures_end();
    return true;
}

static u8 test_touchpad(void) {
    gestures_begin();
    Vector2 position = {{{100.0f, 100.0f}}};
    f32 scale = 1.0f, rotation = 0.0f;
    // Nothing without a beginning.
    input_process_touchpad_pinch_moved(5.0f, 5.0f, 2.0f, 1.0f);
    tick();
    expect_to_be_false(gestures.active);

    input_process_mouse_move(200, 100);
    input_process_touchpad_pinch_began();
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 1.25f, 0.0f);
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 1.6f, 0.0f);
    input_gestures_update(&gestures, 0.015625f, 0, 0);
    expect_to_be_true(gestures.touchpad && gestures.active && gestures.began);
    expect_should_be(0, gestures.finger_count);
    expect_should_be(2, gestures.most_fingers);
    input_gestures_apply(&gestures, &position, &scale, &rotation);
    // What is under the mouse stays there.
    expect_to_be_true(near(2.0f, scale) && near(0.0f, position.x) && near(100.0f, position.y));
    input_update(0);

    // Held still.
    tick();
    expect_to_be_true(gestures.active && !gestures.began && gestures.scale == 1.0f && gestures.pan.x == 0.0f);

    // A small turn doesn't count yet, and movement does. A finger on the screen changes nothing.
    input_process_touch_pressed(1, 50, 50);
    input_process_touchpad_pinch_moved(6.0f, 0.0f, 1.0f, 0.1f);
    tick();
    expect_to_be_true(near(6.0f, gestures.pan.x) && gestures.rotation == 0.0f && gestures.finger_count == 0);
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 1.0f, 0.1f);
    tick();
    expect_to_be_true(near(0.2f - gestures.settings.turn_angle, gestures.rotation));
    input_process_touch_released(1, 50, 50);

    input_process_touchpad_pinch_moved(0.0f, 0.0f, 0.5f, 0.0f);
    input_process_touchpad_pinch_ended(false);
    tick();
    expect_to_be_true(gestures.ended && !gestures.active && !gestures.cancelled && gestures.touchpad && near(0.5f, gestures.scale));
    expect_should_be(0, gestures.tap_count);
    tick();
    expect_to_be_true(!gestures.ended && !gestures.touchpad && gestures.scale == 1.0f);

    // Shorter than a tick.
    input_process_touchpad_pinch_began();
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 1.5f, 0.0f);
    input_process_touchpad_pinch_ended(false);
    tick();
    expect_to_be_true(gestures.began && gestures.ended && near(1.5f, gestures.scale));

    // Losing focus cancels it, and what still comes doesn't count.
    input_process_touchpad_pinch_began();
    tick();
    input_process_focus_lost();
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 3.0f, 0.0f);
    tick();
    expect_to_be_true(gestures.ended && gestures.cancelled && gestures.scale == 1.0f);

    // Broken values, as from a damaged recording.
    INPUT_TOUCHPAD_PINCH pinch;
    input_process_touchpad_pinch_began();
    const f32 zero = 0.0f;
    input_process_touchpad_pinch_moved(zero / zero, 1.0f / zero, zero / zero, -1.0f / zero);
    input_process_touchpad_pinch_moved(0.0f, 0.0f, -1.0f, 0.0f);
    for (u32 i = 0; i < 100; ++i) input_process_touchpad_pinch_moved(0.0f, 0.0f, 1.0f / zero, 0.0f);
    expect_to_be_true(input_get_touchpad_pinch(&pinch));
    expect_to_be_true(pinch.pan.x == 0.0f && pinch.scale == 100.0f && pinch.rotation >= -10000.0f);
    gestures_end();
    return true;
}

// Only the view under the mouse gets it, also when the mouse moves out meanwhile.
static u8 test_touchpad_own(void) {
    gestures_begin();
    f32 middle = 100.0f;
    input_process_mouse_move(150, 50);
    input_process_touchpad_pinch_began();
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    input_update(0);
    input_process_mouse_move(50, 50);
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 2.0f, 0.0f);
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    input_update(0);
    expect_to_be_false(gestures.active);
    input_process_touchpad_pinch_ended(false);
    input_process_touchpad_pinch_began();
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    input_update(0);
    expect_to_be_true(gestures.active);
    input_process_mouse_move(150, 50);
    input_process_touchpad_pinch_moved(0.0f, 0.0f, 2.0f, 0.0f);
    input_gestures_update(&gestures, 0.015625f, left_half, &middle);
    expect_to_be_true(gestures.active && gestures.scale == 2.0f);
    gestures_end();
    return true;
}

static u8 test_touchpad_replay(void) {
    gestures_begin();
    GESTURE_SUM first = {.scale = 1.0f}, second = {.scale = 1.0f};
    expect_to_be_true(input_record_start());
    input_update(0);
    for (u32 run = 0; run < 2; ++run) {
        input_process_mouse_move((i16)(100 + run * 50), 80);
        input_process_touchpad_pinch_began();
        for (u32 i = 0; i < 10; ++i) {
            input_process_touchpad_pinch_moved(1.5f, -0.5f, 1.07f, 0.05f);
            sum_tick(&first);
        }
        input_process_touchpad_pinch_ended(run == 1);
        sum_tick(&first);
    }
    INPUT_RECORDING recording;
    expect_to_be_true(input_record_stop(&recording));
    expect_should_be(2, first.ends);
    expect_should_be(1, first.cancels);
    expect_to_be_true(first.scale > 3.0f && first.rotation > 0.5f);

    input_gestures_init(&gestures, 1.0f);
    expect_to_be_true(input_replay_start(&recording));
    while (input_replay_active()) {
        input_frame_begin(0);
        // The user's own touchpad doesn't disturb it.
        input_process_touchpad_pinch_moved(0.0f, 0.0f, 2.0f, 0.0f);
        if (input_replay_active()) sum_tick(&second);
    }
    expect_should_be(first.ends, second.ends);
    expect_should_be(first.cancels, second.cancels);
    expect_to_be_true(first.scale == second.scale && first.rotation == second.rotation);
    expect_to_be_true(first.position.x == second.position.x && first.position.y == second.position.y);
    input_recording_destroy(&recording);
    gestures_end();
    return true;
}

// Browsers and Windows never say that it ended.
static u8 test_touchpad_steps(void) {
    gestures_begin();
    platform_pinch_zoomed(1.5f);
    platform_pinch_update();
    tick();
    expect_to_be_true(gestures.active && near(1.5f, gestures.scale));
    platform_sleep((u64)(PLATFORM_PINCH_END_SECONDS * 1000.0) + 20);
    platform_pinch_update();
    tick();
    expect_to_be_true(gestures.ended && !gestures.cancelled);
    platform_pinch_zoomed(0.5f);
    tick();
    expect_to_be_true(gestures.began && near(0.5f, gestures.scale));
    // With the key down it is zooming with the wheel.
    expect_to_be_true(platform_pinch_is_wheel(true));
    expect_to_be_false(platform_pinch_is_wheel(false));
    input_process_key(KEY_LCONTROL, true);
    expect_to_be_false(platform_pinch_is_wheel(true));
    gestures_end();
    return true;
}

void input_gesture_register_tests(void) {
    test_manager_register_test(test_taps, "Gestures: taps, double taps and taps with two fingers");
    test_manager_register_test(test_long_press, "Gestures: long press, and press and drag");
    test_manager_register_test(test_drag, "Gestures: drags, their speed and cancelling");
    test_manager_register_test(test_pinch_and_turn, "Gestures: pinch and turn");
    test_manager_register_test(test_own_fingers, "Gestures: take only their own fingers");
    test_manager_register_test(test_replay, "Gestures: a replay gives the same ones");
    test_manager_register_test(test_touchpad, "Gestures: pinch and turn on a touchpad");
    test_manager_register_test(test_touchpad_own, "Gestures: a touchpad pinch is for the view under the mouse");
    test_manager_register_test(test_touchpad_replay, "Gestures: a replay gives the same touchpad pinches");
    test_manager_register_test(test_touchpad_steps, "Gestures: a touchpad pinch without an end");
}
