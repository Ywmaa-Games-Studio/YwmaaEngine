#include "xr_hands.h"

#include "math/ymath.h"

// Meters between the middle of the thumb's tip and the finger's. The tips themselves are about 0.015 apart when they touch.
#define PINCH_BEGIN 0.02f
#define PINCH_END 0.035f
#define PINCH_FAR 0.07f  // strength 0

// The shoulder, from the head.
#define SHOULDER_SIDE 0.17f
#define SHOULDER_DOWN 0.22f

E_XR_HAND_DEVICE xr_hand_device_choose(XR_HAND_REPORT report) {
    const b8 holds_controller = report.controller_active && !report.controller_is_generic && (report.is_simultaneous || !report.hand_is_seen);
    if (report.hand_active && !holds_controller) return XR_HAND_DEVICE_TRACKED;
    // The Quest goes on with a generic controller for a hand that it lost.
    const b8 is_stand_in = report.controller_is_generic && report.is_simultaneous;
    return report.controller_active && !is_stand_in ? XR_HAND_DEVICE_CONTROLLER : XR_HAND_DEVICE_NONE;
}

E_XR_HAND_DEVICE xr_hand_keep(XR_HAND_KEEPER* keeper, XR_HAND_REPORT report, f32 seconds, INPUT_XR_HAND* hand) {
    const E_XR_HAND_DEVICE reported = xr_hand_device_choose(report);
    E_XR_HAND_DEVICE device = reported;
    const b8 can_keep = keeper->device == XR_HAND_DEVICE_TRACKED || (keeper->device == XR_HAND_DEVICE_CONTROLLER && report.controller_active);
    const b8 is_other = device != keeper->device && can_keep;
    keeper->device_seconds = is_other ? keeper->device_seconds + seconds : 0.0f;
    if (is_other && keeper->device_seconds < XR_HAND_KEEP_SECONDS) device = keeper->device;

    if (device != XR_HAND_DEVICE_TRACKED) {
        *hand = (INPUT_XR_HAND){0};
    } else if (!report.hand_active) {
        *hand = keeper->hand;
    } else {
        const b8 lost_aim = !hand->aim_active && keeper->hand.aim_active && !report.hand_is_gesturing;
        keeper->aim_seconds = lost_aim ? keeper->aim_seconds + seconds : 0.0f;
        if (lost_aim && keeper->aim_seconds < XR_HAND_KEEP_SECONDS) {
            hand->aim_active = true;
            hand->aim_position = keeper->hand.aim_position;
            hand->aim_orientation = keeper->hand.aim_orientation;
        }
        // Fingers that close around a controller press nothing.
        for (u32 finger = 0; finger < XR_FINGER_COUNT && reported != XR_HAND_DEVICE_TRACKED; ++finger) {
            hand->pinching[finger] = hand->pinching[finger] && keeper->hand.pinching[finger];
        }
    }
    if (device != keeper->device) keeper->device_seconds = 0.0f;
    keeper->device = device;
    keeper->hand = *hand;
    return device;
}

void xr_hand_pinch_from_joints(INPUT_XR_HAND* hand, const b8 was_pinching[XR_FINGER_COUNT]) {
    static const E_XR_JOINT tips[XR_FINGER_COUNT] = {XR_JOINT_INDEX_TIP, XR_JOINT_MIDDLE_TIP, XR_JOINT_RING_TIP, XR_JOINT_LITTLE_TIP};
    for (u32 finger = 0; finger < XR_FINGER_COUNT; ++finger) {
        const f32 distance = Vector3_distance(hand->joints[XR_JOINT_THUMB_TIP].position, hand->joints[tips[finger]].position);
        const f32 strength = (PINCH_FAR - distance) / (PINCH_FAR - PINCH_BEGIN);
        hand->pinch[finger] = strength < 0.0f ? 0.0f : (strength > 1.0f ? 1.0f : strength);
        hand->pinching[finger] = distance < (was_pinching[finger] ? PINCH_END : PINCH_BEGIN);
    }
}

void xr_hand_aim_from_joints(E_XR_HAND side, INPUT_XR_HAND* hand, b8 head_tracked, Vector3 head_position, Quaternion q) {
    const Vector3 knuckle = hand->joints[XR_JOINT_INDEX_PROXIMAL].position;
    Vector3 from = hand->joints[XR_JOINT_WRIST].position;
    if (head_tracked) {
        // Turned with the head, but not tilted with it: x to its right, on the floor's plane.
        Vector3 right = {{{1.0f - 2.0f * (q.y * q.y + q.z * q.z), 0.0f, 2.0f * (q.x * q.z - q.w * q.y)}}};
        if (Vector3_length_squared(right) > 1.0e-4f) {
            const f32 aside = side == XR_HAND_LEFT ? -SHOULDER_SIDE : SHOULDER_SIDE;
            from = Vector3_add(head_position, Vector3_multiply_scalar(Vector3_normalized(right), aside));
            from.y -= SHOULDER_DOWN;
        }
    }
    const Vector3 direction = Vector3_sub(knuckle, from);
    const f32 flat = ysqrt(direction.x * direction.x + direction.z * direction.z);
    hand->aim_active = flat > 1.0e-4f || yabs(direction.y) > 1.0e-4f;
    if (!hand->aim_active) return;
    // Up and down, then around: -Z ends up along the direction, without a roll.
    const f32 yaw = flat > 1.0e-4f ? yatan2(-direction.x, -direction.z) * 0.5f : 0.0f, pitch = yatan2(direction.y, flat) * 0.5f;
    const f32 cy = ycos(yaw), sy = ysin(yaw), cp = ycos(pitch), sp = ysin(pitch);
    hand->aim_position = knuckle;
    hand->aim_orientation = (Quaternion){{{cy * sp, sy * cp, -sy * sp, cy * cp}}};
}
