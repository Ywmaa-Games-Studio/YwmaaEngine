#pragma once

/**
 * What the OpenXR layer works out about tracked hands, apart from OpenXR, so tests can run it. The runtime gives the
 * joints; where a hand points and which fingers pinch come from it too, or from here if it can't say.
 */

#include "input/input.h"

typedef enum E_XR_HAND_DEVICE {
    XR_HAND_DEVICE_NONE = 0,
    XR_HAND_DEVICE_CONTROLLER,
    XR_HAND_DEVICE_TRACKED  // the hand itself
} E_XR_HAND_DEVICE;

typedef struct XR_HAND_REPORT {
    b8 controller_active;      // it has a pose
    b8 controller_is_generic;  // it uses the simple profile or none: runtimes without anything better show hands like that
    b8 hand_active;
    b8 hand_is_seen;           // by cameras, for sure: not made up from how a controller is held
} XR_HAND_REPORT;

/** @brief Which one the player uses. Only its input goes on; the other counts as let go. */
YAPI E_XR_HAND_DEVICE xr_hand_device_choose(XR_HAND_REPORT report);

/** @brief Fills pinch and pinching from the joints. was_pinching: of the last update, as releasing takes a bit more. */
YAPI void xr_hand_pinch_from_joints(INPUT_XR_HAND* hand, const b8 was_pinching[XR_FINGER_COUNT]);

/**
 * @brief Fills the aim pose from the joints and the head: from about the shoulder through the knuckle of the index finger,
 * which stays steady while the fingers pinch.
 */
YAPI void xr_hand_aim_from_joints(E_XR_HAND side, INPUT_XR_HAND* hand, b8 head_tracked, Vector3 head_position, Quaternion head_orientation);
