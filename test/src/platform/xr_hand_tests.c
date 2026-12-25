#include "xr_hand_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <input/input.h>
#include <math/ymath.h>
#include <platform/xr/xr_hands.h>

// A flat hand at a place, fingers along -Z, with the tips of thumb and index finger this far apart.
static INPUT_XR_HAND hand_make(Vector3 at, f32 gap) {
    INPUT_XR_HAND hand = {.active = true};
    for (u32 i = 0; i < XR_JOINT_COUNT; ++i) {
        hand.joints[i] = (INPUT_XR_JOINT){.position = at, .orientation = {{{0.0f, 0.0f, 0.0f, 1.0f}}}, .radius = 0.008f};
    }
    static const E_XR_JOINT tips[4] = {XR_JOINT_INDEX_TIP, XR_JOINT_MIDDLE_TIP, XR_JOINT_RING_TIP, XR_JOINT_LITTLE_TIP};
    for (u32 i = 0; i < 4; ++i) {
        hand.joints[tips[i]].position = (Vector3){{{at.x + 0.05f + 0.02f * (f32)i, at.y, at.z - 0.18f}}};
        hand.joints[tips[i] - 3].position = (Vector3){{{at.x, at.y, at.z - 0.1f}}};  // the knuckle
    }
    hand.joints[XR_JOINT_THUMB_TIP].position = hand.joints[XR_JOINT_INDEX_TIP].position;
    hand.joints[XR_JOINT_THUMB_TIP].position.x -= gap;
    return hand;
}

static u8 xr_hand_pinches(void) {
    const Vector3 at = {{{0.2f, -0.2f, -0.4f}}};
    static const f32 gaps[7] = {0.1f, 0.03f, 0.015f, 0.03f, 0.04f, 0.03f, 0.0f};
    static const b8 pinching[7] = {false, false, true, true, false, false, true};  // 0.03 stays what it was
    b8 before[XR_FINGER_COUNT] = {0};
    for (u32 i = 0; i < 7; ++i) {
        INPUT_XR_HAND hand = hand_make(at, gaps[i]);
        xr_hand_pinch_from_joints(&hand, before);
        expect_should_be(pinching[i], hand.pinching[XR_FINGER_INDEX]);
        expect_to_be_false(hand.pinching[XR_FINGER_LITTLE]);
        expect_to_be_true(hand.pinch[XR_FINGER_INDEX] >= 0.0f && hand.pinch[XR_FINGER_INDEX] <= 1.0f);
        expect_to_be_true(hand.pinch[XR_FINGER_INDEX] >= hand.pinch[XR_FINGER_MIDDLE]);
        if (!i) expect_float_to_be(0.0f, hand.pinch[XR_FINGER_INDEX]);
        for (u32 finger = 0; finger < XR_FINGER_COUNT; ++finger) before[finger] = hand.pinching[finger];
    }
    return true;
}

// Where the aim's -Z goes.
static Vector3 forward_of(Quaternion q) {
    return (Vector3){{{-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x), -(1.0f - 2.0f * (q.x * q.x + q.y * q.y))}}};
}

static u8 xr_hand_aims(void) {
    // The head at 1.6 high looks four ways and down; the hand is before the shoulder, 0.1 above it.
    for (u32 turn = 0; turn < 4; ++turn) {
        for (u32 side = 0; side < XR_HAND_COUNT; ++side) {
            const f32 yaw = (f32)turn * 1.5707963f, c = ycos(yaw), s = ysin(yaw), aside = side ? 0.17f : -0.17f;
            const Vector3 head = {{{1.0f, 1.6f, 2.0f}}};
            // Yaw, then looking down by 0.6 rad.
            const f32 cy = ycos(yaw * 0.5f), sy = ysin(yaw * 0.5f), cp = ycos(-0.3f), sp = ysin(-0.3f);
            const Quaternion look = {{{cy * sp, sy * cp, -sy * sp, cy * cp}}};
            const Vector3 forward = {{{-s, 0.0f, -c}}}, right = {{{c, 0.0f, -s}}};
            INPUT_XR_HAND hand = hand_make((Vector3){0}, 0.1f);
            const Vector3 knuckle = {{{head.x + right.x * aside + forward.x * 0.5f, head.y - 0.22f + 0.1f, head.z + right.z * aside + forward.z * 0.5f}}};
            hand.joints[XR_JOINT_INDEX_PROXIMAL].position = knuckle;
            xr_hand_aim_from_joints((E_XR_HAND)side, &hand, true, head, look);
            expect_to_be_true(hand.aim_active);
            const Vector3 aim = forward_of(hand.aim_orientation);
            const Vector3 wanted = Vector3_normalized((Vector3){{{forward.x * 0.5f, 0.1f, forward.z * 0.5f}}});
            expect_to_be_true(Vector3_distance(aim, wanted) < 1.0e-3f);
            expect_to_be_true(Vector3_distance(hand.aim_position, knuckle) < 1.0e-6f);
        }
    }
    // Without the head, from the wrist; straight up works, and with all joints in one place there is no aim.
    INPUT_XR_HAND hand = hand_make((Vector3){0}, 0.1f);
    xr_hand_aim_from_joints(XR_HAND_LEFT, &hand, false, (Vector3){0}, (Quaternion){0});
    expect_to_be_true(hand.aim_active && Vector3_distance(forward_of(hand.aim_orientation), (Vector3){{{0.0f, 0.0f, -1.0f}}}) < 1.0e-3f);
    hand.joints[XR_JOINT_INDEX_PROXIMAL].position = (Vector3){{{0.0f, 0.1f, 0.0f}}};
    xr_hand_aim_from_joints(XR_HAND_LEFT, &hand, false, (Vector3){0}, (Quaternion){0});
    expect_to_be_true(hand.aim_active && Vector3_distance(forward_of(hand.aim_orientation), (Vector3){{{0.0f, 1.0f, 0.0f}}}) < 1.0e-3f);
    hand.joints[XR_JOINT_INDEX_PROXIMAL].position = (Vector3){0};
    xr_hand_aim_from_joints(XR_HAND_LEFT, &hand, false, (Vector3){0}, (Quaternion){0});
    expect_to_be_false(hand.aim_active);
    return true;
}

static u8 xr_hand_devices(void) {
    const struct { XR_HAND_REPORT report; E_XR_HAND_DEVICE device; } cases[] = {
        {{0}, XR_HAND_DEVICE_NONE},
        {{.controller_active = true}, XR_HAND_DEVICE_CONTROLLER},
        {{.controller_active = true, .controller_is_generic = true}, XR_HAND_DEVICE_CONTROLLER},  // no hand tracking
        {{.hand_active = true}, XR_HAND_DEVICE_TRACKED},
        {{.controller_active = true, .hand_active = true}, XR_HAND_DEVICE_CONTROLLER},  // a hand made up from it
        {{.controller_active = true, .controller_is_generic = true, .hand_active = true}, XR_HAND_DEVICE_TRACKED},
        {{.controller_active = true, .hand_active = true, .hand_is_seen = true}, XR_HAND_DEVICE_TRACKED},
        {{.controller_active = true, .hand_is_seen = true}, XR_HAND_DEVICE_CONTROLLER},
        // Both at once: a hand is seen, too, while it holds a controller. One that was put down has no profile.
        {{.controller_active = true, .hand_active = true, .hand_is_seen = true, .is_simultaneous = true}, XR_HAND_DEVICE_CONTROLLER},
        {{.controller_active = true, .controller_is_generic = true, .hand_active = true, .hand_is_seen = true, .is_simultaneous = true}, XR_HAND_DEVICE_TRACKED},
        {{.hand_active = true, .hand_is_seen = true, .is_simultaneous = true}, XR_HAND_DEVICE_TRACKED},
        {{.controller_active = true, .is_simultaneous = true}, XR_HAND_DEVICE_CONTROLLER},
        {{.controller_active = true, .controller_is_generic = true, .is_simultaneous = true}, XR_HAND_DEVICE_NONE},  // a lost hand
    };
    for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) expect_should_be(cases[i].device, xr_hand_device_choose(cases[i].report));
    return true;
}

// One update at 72 Hz with a hand that aims and pinches, or without one.
#define FRAME (1.0f / 72.0f)
static E_XR_HAND_DEVICE keep(XR_HAND_KEEPER* keeper, XR_HAND_REPORT report, f32 x, b8 pinching, INPUT_XR_HAND* hand) {
    *hand = report.hand_active ? hand_make((Vector3){{{x, 0.0f, 0.0f}}}, 0.1f) : (INPUT_XR_HAND){0};
    hand->aim_active = report.hand_active;
    hand->aim_position.x = x;
    hand->pinching[XR_FINGER_INDEX] = report.hand_active && pinching;
    return xr_hand_keep(keeper, report, FRAME, hand);
}

static u8 xr_hand_gaps(void) {
    const XR_HAND_REPORT seen = {.hand_active = true, .hand_is_seen = true}, none = {0}, held = {.controller_active = true};
    INPUT_XR_HAND hand;
    // What a Quest does while a hand pinches: for some frames there is only a controller, or nothing.
    for (u32 i = 0; i < 2; ++i) {
        const XR_HAND_REPORT gap = i ? held : none;
        XR_HAND_KEEPER keeper = {0};
        expect_should_be(XR_HAND_DEVICE_TRACKED, keep(&keeper, seen, 0.1f, true, &hand));
        for (u32 round = 0; round < 20; ++round) {
            for (u32 frame = 0; frame < 10; ++frame) {
                expect_should_be(XR_HAND_DEVICE_TRACKED, keep(&keeper, gap, 0.0f, false, &hand));
                expect_to_be_true(hand.active && hand.aim_active && hand.pinching[XR_FINGER_INDEX]);
                expect_float_to_be(0.1f, hand.aim_position.x);
            }
            expect_should_be(XR_HAND_DEVICE_TRACKED, keep(&keeper, seen, 0.1f, true, &hand));
        }
        // Really gone: it lets go, once, after a quarter of a second.
        u32 frames = 0;
        while (keep(&keeper, gap, 0.0f, false, &hand) == XR_HAND_DEVICE_TRACKED && frames < 100) ++frames;
        expect_to_be_true(frames >= 16 && frames <= 18);
        expect_to_be_false(hand.active || hand.pinching[XR_FINGER_INDEX]);
        expect_should_be(xr_hand_device_choose(gap), keep(&keeper, gap, 0.0f, false, &hand));
        // The clock may stand still between two updates.
        keeper = (XR_HAND_KEEPER){0};
        keep(&keeper, seen, 0.1f, true, &hand);
        hand = (INPUT_XR_HAND){0};
        expect_should_be(XR_HAND_DEVICE_TRACKED, xr_hand_keep(&keeper, gap, 0.0f, &hand));
    }
    return true;
}

static u8 xr_hand_gaps_of_aim(void) {
    XR_HAND_REPORT report = {.hand_active = true, .hand_is_seen = true};
    XR_HAND_KEEPER keeper = {0};
    INPUT_XR_HAND hand;
    keep(&keeper, report, 0.1f, true, &hand);
    // Without an aim it points where it did, but its fingers are the new ones.
    for (u32 frame = 0; frame < 30; ++frame) {
        hand = hand_make((Vector3){{{0.2f, 0.0f, 0.0f}}}, 0.1f);
        expect_should_be(XR_HAND_DEVICE_TRACKED, xr_hand_keep(&keeper, report, FRAME, &hand));
        if (frame < 16) expect_to_be_true(hand.aim_active && hand.aim_position.x == 0.1f);
        if (frame > 18) expect_to_be_false(hand.aim_active);
        expect_to_be_false(hand.pinching[XR_FINGER_INDEX]);
        expect_float_to_be(0.2f, hand.joints[XR_JOINT_PALM].position.x);
    }
    // The headset's gesture takes the aim away at once.
    keep(&keeper, report, 0.1f, true, &hand);
    report.hand_is_gesturing = true;
    hand.aim_active = false;
    xr_hand_keep(&keeper, report, FRAME, &hand);
    expect_to_be_false(hand.aim_active);
    return true;
}

static u8 xr_hand_picks_up(void) {
    // A controller is put down and picked up; a runtime that is wrong about it for a moment changes nothing.
    const XR_HAND_REPORT held = {.controller_active = true, .hand_active = true, .hand_is_seen = true, .is_simultaneous = true};
    XR_HAND_REPORT unsure = held, away = held;
    unsure.controller_is_generic = true;
    away.controller_active = false;
    XR_HAND_KEEPER keeper = {0};
    INPUT_XR_HAND hand;
    expect_should_be(XR_HAND_DEVICE_CONTROLLER, keep(&keeper, held, 0.1f, false, &hand));
    expect_to_be_false(hand.active);
    for (u32 frame = 0; frame < 10; ++frame) expect_should_be(XR_HAND_DEVICE_CONTROLLER, keep(&keeper, unsure, 0.1f, false, &hand));
    expect_should_be(XR_HAND_DEVICE_CONTROLLER, keep(&keeper, held, 0.1f, false, &hand));
    // Without a pose there is nothing to keep.
    expect_should_be(XR_HAND_DEVICE_TRACKED, keep(&keeper, away, 0.1f, false, &hand));
    // Until the change, the hand is the new one, not a frozen one, but closing around the controller is no pinch.
    for (u32 frame = 0; frame < 10; ++frame) {
        expect_should_be(XR_HAND_DEVICE_TRACKED, keep(&keeper, held, 0.3f, true, &hand));
        expect_float_to_be(0.3f, hand.aim_position.x);
        expect_to_be_false(hand.pinching[XR_FINGER_INDEX]);
    }
    for (u32 frame = 0; frame < 10; ++frame) keep(&keeper, held, 0.3f, false, &hand);
    expect_should_be(XR_HAND_DEVICE_CONTROLLER, keeper.device);
    return true;
}

static u8 xr_hand_input(void) {
    INPUT_STATE* old = input_state_get_current();
    if (old) input_state_destroy(old);
    input_state_set_current(input_state_create());
    INPUT_XR_HAND hand = hand_make((Vector3){{{0.1f, 0.2f, 0.3f}}}, 0.0f), read;
    expect_to_be_false(input_get_xr_hand(XR_HAND_RIGHT, &read));
    hand.pinching[XR_FINGER_INDEX] = true;
    input_process_xr_active(true);
    input_process_xr_hand(XR_HAND_RIGHT, &hand);
    expect_to_be_true(input_get_xr_hand(XR_HAND_RIGHT, &read));
    expect_to_be_true(read.pinching[XR_FINGER_INDEX]);
    expect_float_to_be(0.1f, read.joints[XR_JOINT_PALM].position.x);
    expect_to_be_false(input_get_xr_hand(XR_HAND_LEFT, &read));
    expect_to_be_false(input_get_xr_hand(XR_HAND_COUNT, &read));
    expect_to_be_false(input_get_previous_xr_hand(XR_HAND_RIGHT, &read));
    // Lost: nothing of it stays, whatever else is in there.
    hand.active = false;
    input_process_xr_hand(XR_HAND_RIGHT, &hand);
    expect_to_be_false(input_get_xr_hand(XR_HAND_RIGHT, &read));
    expect_to_be_false(read.pinching[XR_FINGER_INDEX]);
    expect_float_to_be(0.0f, read.joints[XR_JOINT_PALM].position.x);
    // The session ends.
    hand.active = true;
    input_process_xr_hand(XR_HAND_LEFT, &hand);
    input_process_xr_active(false);
    expect_to_be_false(input_get_xr_hand(XR_HAND_LEFT, &read));
    input_state_destroy(input_state_get_current());
    return true;
}

void xr_hand_register_tests(void) {
    test_manager_register_test(xr_hand_pinches, "XR hands: pinching from the joints");
    test_manager_register_test(xr_hand_aims, "XR hands: pointing from the shoulder");
    test_manager_register_test(xr_hand_devices, "XR hands: controller or hand");
    test_manager_register_test(xr_hand_gaps, "XR hands: missing for a moment");
    test_manager_register_test(xr_hand_gaps_of_aim, "XR hands: no aim for a moment");
    test_manager_register_test(xr_hand_picks_up, "XR hands: putting a controller down and picking it up");
    test_manager_register_test(xr_hand_input, "XR hands: reading them, and losing one");
}
