/**
 * @file input_gesture.h
 * @brief Taps, long presses, drags, pinches and turns, made from the fingers on the screen, and
 * pinches and turns on a touchpad.
 *
 * INPUT_GESTURES is plain data. Keep one for each thing that is touched, such as a viewport or a
 * canvas, and say which fingers are its own. It reads the current input state, so it works the
 * same in a replay.
 */
#pragma once

#include "defines.h"
#include "input/input.h"
#include "math/math_types.h"

typedef struct INPUT_GESTURE_SETTINGS {
    /** @brief How far a finger moves before it counts as moving, in pixels. */
    f32 move_distance;
    /** @brief How far two fingers turn before it counts as turning, so a pinch stays straight. Radians, 0 for always. */
    f32 turn_angle;
    f32 long_press_seconds;
    /** @brief From one tap's end to the next one's start, and how far apart they can be, in pixels. */
    f32 double_tap_seconds;
    f32 double_tap_distance;
} INPUT_GESTURE_SETTINGS;

typedef struct INPUT_GESTURE_FINGER {
    u32 id;
    Vector2 start;
    Vector2 position;
    Vector2 previous;
} INPUT_GESTURE_FINGER;

typedef struct INPUT_GESTURES {
    /** @brief input_gestures_init fills them in; change them as you like. */
    INPUT_GESTURE_SETTINGS settings;

    // Read these after input_gestures_update.

    /** @brief 0 when nothing was tapped this tick, 1 for a tap, 2 for the second of a double tap, and so on. */
    u32 tap_count;
    /** @brief True in the one tick where a single finger has rested long enough. */
    b8 long_pressed;
    /** @brief From the long press until all fingers are up. Dragging while held is "press and drag". */
    b8 held;

    /** @brief The fingers are moving: true from the first movement until all are up. */
    b8 active;
    /** @brief The tick where that starts, and the tick where it ends. */
    b8 began;
    b8 ended;
    /** @brief With ended: the system took the fingers over. Undo the gesture, if you can. */
    b8 cancelled;

    /** @brief It is on a touchpad: finger_count is 0, most_fingers 2, and position the mouse pointer. */
    b8 touchpad;

    /** @brief The middle of the fingers, in pixels. Of a tap: where it was. */
    Vector2 position;
    /** @brief On the screen now. */
    u32 finger_count;
    /** @brief The most there were since the first one landed. Tells a tap with two fingers from one with one. */
    u32 most_fingers;

    /** @brief This tick's movement, in pixels. */
    Vector2 pan;
    /** @brief This tick's zoom: 1 for none, above 1 when the fingers spread. */
    f32 scale;
    /** @brief This tick's turn in radians, clockwise on the screen. */
    f32 rotation;
    /** @brief How fast pan is going, in pixels per second. When it ended: the speed to glide on with. */
    Vector2 velocity;

    // For input_gestures_update.
    INPUT_GESTURE_FINGER fingers[INPUT_MAX_TOUCHES];
    Vector2 landed_sum;  // where all fingers landed, for the middle of a tap
    u32 landed_count;
    f32 press_seconds;
    f32 turned;  // not yet enough to count
    b8 turning;
    u32 last_tap_count;
    u32 last_tap_fingers;
    Vector2 last_tap_position;
    f32 last_tap_seconds;  // since then
} INPUT_GESTURES;

/** @brief Whether a finger that landed here, or a touchpad pinch with the mouse here, is for these gestures. In pixels. */
typedef b8 (*PFN_input_gesture_accept)(void* user_data, f32 x, f32 y);

/** @param display_scale What platform_display_scale_get returns: distances are the same on every screen. */
YAPI void input_gestures_init(INPUT_GESTURES* gestures, f32 display_scale);
/**
 * @brief Call once every tick, before input_update.
 *
 * @param delta_time The tick's length in seconds.
 * @param accept Asked once for each finger, when it lands, and for a touchpad pinch with where the
 * mouse is. 0 takes them all. Leave out the fingers on the UI with ui_host_contains_point.
 */
YAPI void input_gestures_update(INPUT_GESTURES* gestures, f32 delta_time, PFN_input_gesture_accept accept, void* user_data);
/**
 * @brief Moves, zooms and turns something so that it stays under the fingers.
 *
 * @param position Where its origin is on the screen, in pixels.
 * @param scale Its size. Can be 0.
 * @param rotation Its angle in radians, clockwise. Can be 0, then it doesn't turn.
 */
YAPI void input_gestures_apply(const INPUT_GESTURES* gestures, Vector2* position, f32* scale, f32* rotation);
