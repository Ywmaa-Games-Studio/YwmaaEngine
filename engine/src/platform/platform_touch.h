/**
 * @file platform_touch.h
 * @brief For platforms with a touch screen: feeds fingers to the input system. The first finger
 * also acts as the left mouse button, so what is made for a mouse works by touch.
 */
#pragma once

#include "defines.h"

YAPI void platform_touch_pressed(u32 id, i16 x, i16 y);
YAPI void platform_touch_moved(u32 id, i16 x, i16 y);
/** @brief The finger left, where it was last. */
YAPI void platform_touch_released(u32 id);
/** @brief The system took the touch over, for a gesture of its own. Not a click. */
void platform_touch_cancelled(u32 id);
/** @brief A pen touches the screen: fingers, or the palm, don't move the mouse until it lifts. */
void platform_touch_mouse_take(b8 taken);
b8 platform_touch_mouse_is_taken(void);
/**
 * @brief Whether people mostly use this device with their fingers: phones and tablets, browsers on them, and headsets, whose
 * controllers point less exactly than a mouse. Not a PC that has a touch screen, too. It never changes while the program runs.
 */
YAPI b8 platform_touch_is_main(void);
