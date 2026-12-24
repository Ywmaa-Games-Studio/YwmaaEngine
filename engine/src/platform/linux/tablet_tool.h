/**
 * @file tablet_tool.h
 * @brief A pen's events from Wayland or X11 collected into samples, apart from both, so tests can run it. Internal to the
 * platform layer.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/** @brief A pen, or its eraser. The events up to the end of a frame change the fields, then tablet_tool_frame sends them. */
typedef struct TABLET_TOOL {
    INPUT_PEN_SAMPLE sample;
    b8 is_changed;    // the sample, since the last frame
    b8 is_ignored;    // no pen, but a tablet's mouse
    b8 has_pressure;  // otherwise it is always 1
    b8 has_position;
    b8 is_near;     // over the window
    b8 is_leaving;  // no longer, at the end of this frame
    b8 buttons[2];
} TABLET_TOOL;

/** @brief Its kind, by the protocol's numbers, which are those of the kernel's BTN_TOOL_PEN and the others. */
YAPI void tablet_tool_type(TABLET_TOOL* tool, u32 type);
/** @param button The kernel's number, such as BTN_STYLUS. Others than the pen's do nothing. */
YAPI void tablet_tool_button(TABLET_TOOL* tool, u32 button, b8 pressed);
/** @brief The end of events that belong together. @param timestamp Seconds. */
YAPI void tablet_tool_frame(TABLET_TOOL* tool, f64 timestamp);
/** @brief It is gone, perhaps in the middle of a stroke, which ends and is no click. */
YAPI void tablet_tool_lost(TABLET_TOOL* tool);
