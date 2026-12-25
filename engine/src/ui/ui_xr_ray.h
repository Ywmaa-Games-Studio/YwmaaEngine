#pragma once
// When an XR hand's ray is there, and when it presses. A controller and the hand itself take turns on one pointer, so a
// press must not go over from one to the other. Engine-free.

#include "ui_plugin.h"

typedef enum E_UI_XR_RAY_SOURCE {
    UI_XR_RAY_NONE = 0,  // nothing points
    UI_XR_RAY_CONTROLLER,
    UI_XR_RAY_HAND
} E_UI_XR_RAY_SOURCE;

typedef struct UI_XR_RAY {
    E_UI_XR_RAY_SOURCE source;  // last frame
    b8 is_down;
    b8 is_waiting;  // for a release, before a press counts
    b8 was_hand;    // the last one that pointed
} UI_XR_RAY;

// Once per frame. is_pressed: the trigger is pulled, or the hand pinches. Returns whether the ray is there this frame;
// ray->is_down whether it presses. The ray is away for a frame when the source changes, which lets go of what it held
// without a click. A hand that comes into view pinching presses nothing until it has opened.
YAPI b8 ui_xr_ray_update(UI_XR_RAY* ray, E_UI_XR_RAY_SOURCE source, b8 is_pressed);
