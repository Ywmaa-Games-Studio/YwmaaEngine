/**
 * @file x11_pointers.h
 * @brief Pens, fingers, scrolling and touchpad pinches from XInput 2's values, apart from Xlib, so tests can run it.
 * Internal to the platform layer.
 */
#pragma once

#include "defines.h"
#include "input/input.h"
#include "tablet_tool.h"

#define X11_POINTER_MAX_DEVICES 64
#define X11_POINTER_MAX_AXES 8

typedef enum E_X11_AXIS {
    X11_AXIS_SCROLL_X,  // right is positive
    X11_AXIS_SCROLL_Y,  // down is positive
    X11_AXIS_PRESSURE,
    X11_AXIS_TILT_X,  // degrees
    X11_AXIS_TILT_Y,
} E_X11_AXIS;

/** @brief One of a device's values that matter here. The position isn't one: events have it in the window's pixels. */
typedef struct X11_AXIS {
    E_X11_AXIS type;
    i32 number;  // of the valuator
    f64 min, max;
    f64 increment;  // one step of scrolling; negative when the direction is turned around
    f64 value;
} X11_AXIS;

/** @brief A mouse, touchpad, touchscreen, or one end of a pen. */
typedef struct X11_POINTER_DEVICE {
    i32 id;
    b8 is_pen;
    b8 is_touchscreen;
    u32 axis_count;
    X11_AXIS axes[X11_POINTER_MAX_AXES];
    TABLET_TOOL tool;
} X11_POINTER_DEVICE;

typedef struct X11_POINTERS {
    u32 device_count;
    X11_POINTER_DEVICE devices[X11_POINTER_MAX_DEVICES];
    u32 scroll_serial;  // events from before this request are part of the axes' values already
    b8 warp_pending;    // its event is still to come
    u32 warp_serial;
    i16 warp_x, warp_y;
    b8 finger_used[INPUT_MAX_TOUCHES];
    u32 fingers[INPUT_MAX_TOUCHES];  // the server's ids, which only grow
    u32 finger_windows[INPUT_MAX_TOUCHES];
    f64 pinch_scale;                 // since it began
} X11_POINTERS;

typedef struct X11_POINTER_EVENT {
    i32 device;  // the real one, not the master
    u32 serial;
    b8 is_emulated;  // made by the server from another event, for older programs
    f64 x, y;        // in the window
    f64 timestamp;   // seconds, the engine's clock
    // The values that changed: one bit for each valuator, and the values of those that are set.
    const u8* mask;
    u32 mask_length;  // bytes
    const f64* values;
} X11_POINTER_EVENT;

/** @brief Finds out from a device's name whether it is a pen, and which end. Call once its axes are known. */
YAPI void x11_pointers_device_name(X11_POINTER_DEVICE* device, const char* name);
/**
 * @brief The devices as they are now. Also call when the pointer comes back to the window: other windows may have been
 * scrolled. A pen that is gone ends its stroke.
 * @param serial Of the request that asked for them.
 */
YAPI void x11_pointers_devices_set(X11_POINTERS* pointers, const X11_POINTER_DEVICE* devices, u32 count, u32 serial);
/**
 * @brief The engine moves the cursor, to lock the mouse. The server says that the last device did, even if that is a pen.
 * @param serial Of the request.
 */
YAPI void x11_pointers_warped(X11_POINTERS* pointers, u32 serial, i16 x, i16 y);
/** @brief Scrolls, and moves a pen. True if the mouse has moved: the caller does that. */
YAPI b8 x11_pointers_moved(X11_POINTERS* pointers, const X11_POINTER_EVENT* event);
/** @brief Presses a pen. True if it is a mouse button, or a wheel without fine steps: the caller does that. */
YAPI b8 x11_pointers_button(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 button, b8 pressed);
YAPI b8 x11_pointers_is_pen(const X11_POINTERS* pointers, i32 device);

/** @param finger The server's id. */
YAPI void x11_pointers_touch_began(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 finger);
YAPI void x11_pointers_touch_moved(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 finger);
YAPI void x11_pointers_touch_ended(X11_POINTERS* pointers, u32 finger);
/** @brief The fingers on it won't end. @param window Its index. */
YAPI void x11_pointers_window_closed(X11_POINTERS* pointers, u32 window);

YAPI void x11_pointers_pinch_began(X11_POINTERS* pointers);
/** @param scale Since it began. @param degrees Since the last event, clockwise. */
YAPI void x11_pointers_pinch_moved(X11_POINTERS* pointers, f64 x, f64 y, f64 scale, f64 degrees);
YAPI void x11_pointers_pinch_ended(X11_POINTERS* pointers, b8 cancelled);
