#include "tablet_tool.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include <linux/input-event-codes.h>

#include "platform/platform_pen.h"

void tablet_tool_type(TABLET_TOOL* tool, u32 type) {
    tool->sample.is_eraser = type == BTN_TOOL_RUBBER;
    tool->is_ignored = type == BTN_TOOL_FINGER || type == BTN_TOOL_MOUSE || type == BTN_TOOL_LENS;
}

void tablet_tool_button(TABLET_TOOL* tool, u32 button, b8 pressed) {
    if (button == BTN_STYLUS) tool->buttons[0] = pressed;
    if (button == BTN_STYLUS2) tool->buttons[1] = pressed;
}

void tablet_tool_frame(TABLET_TOOL* tool, f64 timestamp) {
    if (tool->is_ignored) return;
    if (tool->is_changed && tool->has_position) {
        INPUT_PEN_SAMPLE sample = tool->sample;
        if (!tool->has_pressure) sample.pressure = 1.0f;
        sample.timestamp = timestamp;
        platform_pen_sample(&sample);
    }
    tool->is_changed = false;
    if (tool->is_leaving) {
        tablet_tool_lost(tool);
    } else if (tool->is_near) {
        platform_pen_buttons(tool->buttons[0], tool->buttons[1]);
    }
}

void tablet_tool_lost(TABLET_TOOL* tool) {
    // Another one may be in use.
    if (tool->is_near && !tool->is_ignored) platform_pen_cancelled();
    tool->is_near = tool->is_leaving = tool->is_changed = tool->has_position = false;
    tool->sample.is_down = false;
    tool->buttons[0] = tool->buttons[1] = false;
}

#endif
