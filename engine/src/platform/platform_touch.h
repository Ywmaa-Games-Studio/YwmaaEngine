/**
 * @file platform_touch.h
 * @brief For platforms with a touch screen: feeds fingers to the input system. The first finger
 * also acts as the left mouse button, so what is made for a mouse works by touch.
 */
#pragma once

#include "defines.h"

void platform_touch_pressed(u32 id, i16 x, i16 y);
void platform_touch_moved(u32 id, i16 x, i16 y);
/** @brief The finger left, where it was last. */
void platform_touch_released(u32 id);
/** @brief The system took the touch over, for a gesture of its own. Not a click. */
void platform_touch_cancelled(u32 id);
