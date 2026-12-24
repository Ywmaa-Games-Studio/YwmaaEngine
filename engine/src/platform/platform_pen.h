/**
 * @file platform_pen.h
 * @brief For platforms with pens: feeds one to the input system. It also acts as the mouse, so what is made for a mouse
 * works with a pen, but it is no finger: no gestures and no on-screen controls.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/**
 * @brief Call for every sample, oldest first, touching the screen or above it. Pressure over 1 is cut off, and 0 above
 * the screen.
 */
YAPI void platform_pen_sample(const INPUT_PEN_SAMPLE* sample);
/** @brief The buttons on the pen's side, held or not: they are the right and the middle mouse button. */
YAPI void platform_pen_buttons(b8 first, b8 second);
/** @brief The system took the pen over, or it was unplugged. Ends the stroke, which is no click. */
YAPI void platform_pen_cancelled(void);
/**
 * @brief For platforms that give the angle and direction instead of the two tilts.
 * @param tilt Radians, 0 is upright.
 * @param direction Where the tip points, in radians clockwise from the top of the screen.
 * @return Degrees to the right and towards the user, as in browsers.
 */
YAPI Vector2 platform_pen_tilt(f32 tilt, f32 direction);
