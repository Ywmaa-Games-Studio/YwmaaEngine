/**
 * @file pen_pointer.h
 * @brief Makes pen samples from Windows' pointer input. Apart from Windows, so tests can run it.
 * Internal to the platform layer.
 */
#pragma once

#include "defines.h"

/** @brief One state of a pen, with the flags and units of POINTER_PEN_INFO. */
typedef struct PEN_POINTER {
    f32 x, y;  // in the window, in pixels
    u32 pointer_flags;
    u32 pen_flags;
    u32 pen_mask;  // what the pen can tell
    u32 pressure;  // 0..1024
    i32 tilt_x, tilt_y;
    f64 timestamp;  // seconds
} PEN_POINTER;

/** @brief Feeds what one message stands for to the input system. @param pointers The newest first, as Windows gives them. */
YAPI void pen_pointer_process(const PEN_POINTER* pointers, u32 count);
