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
    };
    for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) expect_should_be(cases[i].device, xr_hand_device_choose(cases[i].report));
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
    test_manager_register_test(xr_hand_input, "XR hands: reading them, and losing one");
}
