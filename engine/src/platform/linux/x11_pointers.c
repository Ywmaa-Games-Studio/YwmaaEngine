#include "x11_pointers.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include <linux/input-event-codes.h>
#include <math.h>
#include <string.h>
#include <strings.h>

#include "math/ymath.h"
#include "platform/platform_touch.h"
#include "input/input.h"
#include "platform/platform_window.h"

static X11_POINTER_DEVICE* device_find(X11_POINTERS* pointers, i32 id) {
    for (u32 i = 0; i < pointers->device_count; ++i) {
        if (pointers->devices[i].id == id) return &pointers->devices[i];
    }
    return 0;
}

static b8 axis_is_scroll(const X11_AXIS* axis) {
    return axis->type == X11_AXIS_SCROLL_X || axis->type == X11_AXIS_SCROLL_Y;
}

static b8 event_value(const X11_POINTER_EVENT* event, i32 number, f64* out_value) {
    u32 index = 0;
    for (i32 i = 0; i <= number && (u32)i / 8 < event->mask_length; ++i) {
        if (!(event->mask[i / 8] & (1 << (i % 8)))) continue;
        if (i == number) {
            *out_value = event->values[index];
            return true;
        }
        ++index;
    }
    return false;
}

//START Devices
void x11_pointers_device_name(X11_POINTER_DEVICE* device, const char* name) {
    b8 has_pressure = false;
    for (u32 i = 0; i < device->axis_count; ++i) has_pressure |= device->axes[i].type == X11_AXIS_PRESSURE;
    if (!has_pressure || device->is_touchscreen) return;

    // The last word says what it is: "Intuos Pro Pen (0x1234)", "Intuos Pen & Touch eraser", "xwayland-tablet eraser:12".
    const char* end = strrchr(name, '(');
    if (!end || end == name) end = name + strlen(name);
    while (end > name && end[-1] == ' ') --end;
    const char* word = end;
    while (word > name && word[-1] != ' ') --word;
    static const char* const others[] = {"cursor", "mouse", "lens", "pad", "touch", "finger"};
    for (u32 i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
        if (!strncasecmp(word, others[i], strlen(others[i]))) return;
    }
    device->is_pen = true;
    device->tool.has_pressure = true;
    tablet_tool_type(&device->tool, strncasecmp(word, "eraser", 6) ? BTN_TOOL_PEN : BTN_TOOL_RUBBER);
}

void x11_pointers_devices_set(X11_POINTERS* pointers, const X11_POINTER_DEVICE* devices, u32 count, u32 serial) {
    static X11_POINTER_DEVICE next[X11_POINTER_MAX_DEVICES];
    if (count > X11_POINTER_MAX_DEVICES) count = X11_POINTER_MAX_DEVICES;
    for (u32 i = 0; i < count; ++i) {
        next[i] = devices[i];
        X11_POINTER_DEVICE* old = device_find(pointers, devices[i].id);
        if (!old || !old->is_pen || !next[i].is_pen) continue;
        next[i].tool = old->tool;
        old->is_pen = false;  // not gone
    }
    for (u32 i = 0; i < pointers->device_count; ++i) {
        if (pointers->devices[i].is_pen) tablet_tool_lost(&pointers->devices[i].tool);
    }
    memcpy(pointers->devices, next, count * sizeof(next[0]));
    pointers->device_count = count;
    pointers->scroll_serial = serial;
}

b8 x11_pointers_is_pen(const X11_POINTERS* pointers, i32 device) {
    const X11_POINTER_DEVICE* found = device_find((X11_POINTERS*)pointers, device);
    return found && found->is_pen;
}
//END Devices

//START Pens and scrolling
// Takes over what the event says of the pen, except for its buttons.
static void pen_update(X11_POINTERS* pointers, X11_POINTER_DEVICE* device, const X11_POINTER_EVENT* event) {
    // XInput 2 doesn't tell when a pen leaves: the other end has, once this one is there.
    for (u32 i = 0; i < pointers->device_count; ++i) {
        X11_POINTER_DEVICE* other = &pointers->devices[i];
        if (other != device && other->is_pen && other->tool.is_near) tablet_tool_lost(&other->tool);
    }
    TABLET_TOOL* tool = &device->tool;
    tool->is_near = tool->has_position = true;
    tool->sample.position = (Vector2){{{(f32)event->x, (f32)event->y}}};
    for (u32 i = 0; i < device->axis_count; ++i) {
        X11_AXIS* axis = &device->axes[i];
        if (axis_is_scroll(axis)) continue;
        event_value(event, axis->number, &axis->value);
        if (axis->type == X11_AXIS_PRESSURE) {
            tool->sample.pressure = axis->max > axis->min ? (f32)((axis->value - axis->min) / (axis->max - axis->min)) : 1.0f;
        } else if (axis->type == X11_AXIS_TILT_X) {
            tool->sample.tilt.x = (f32)axis->value;
        } else {
            tool->sample.tilt.y = (f32)axis->value;
        }
    }
}

// How many of the event's values are scrolling.
static u32 scroll(const X11_POINTERS* pointers, X11_POINTER_DEVICE* device, const X11_POINTER_EVENT* event) {
    f32 right = 0.0f, down = 0.0f;
    u32 count = 0;
    for (u32 i = 0; i < device->axis_count; ++i) {
        X11_AXIS* axis = &device->axes[i];
        f64 value;
        if (!axis_is_scroll(axis) || !event_value(event, axis->number, &value)) continue;
        ++count;
        if ((i32)(event->serial - pointers->scroll_serial) < 0) continue;
        if (axis->increment != 0.0) *(axis->type == X11_AXIS_SCROLL_X ? &right : &down) += (f32)((value - axis->value) / axis->increment);
        axis->value = value;
    }
    if (right != 0.0f || down != 0.0f) input_process_mouse_wheel(right, -down);
    return count;
}

void x11_pointers_warped(X11_POINTERS* pointers, u32 serial, i16 x, i16 y) {
    pointers->warp_pending = true;
    pointers->warp_serial = serial;
    pointers->warp_x = x;
    pointers->warp_y = y;
}

// Whether the event is from the engine's own warp: the first one after it, if it is at the same place.
static b8 warp_is(X11_POINTERS* pointers, const X11_POINTER_EVENT* event) {
    if (!pointers->warp_pending || (i32)(event->serial - pointers->warp_serial) < 0) return false;
    pointers->warp_pending = false;
    return floor(event->x) == pointers->warp_x && floor(event->y) == pointers->warp_y;
}

b8 x11_pointers_moved(X11_POINTERS* pointers, const X11_POINTER_EVENT* event) {
    X11_POINTER_DEVICE* device = device_find(pointers, event->device);
    if (warp_is(pointers, event) || !device) return true;
    const u32 scrolled = scroll(pointers, device, event);
    u32 changed = 0;
    for (u32 i = 0; i < event->mask_length * 8; ++i) changed += (event->mask[i / 8] >> (i % 8)) & 1;
    if (scrolled && scrolled == changed) return false;
    if (device->is_pen) {
        pen_update(pointers, device, event);
        device->tool.is_changed = true;
        tablet_tool_frame(&device->tool, event->timestamp);
        return false;
    }
    return !(device->is_touchscreen && event->is_emulated);
}

b8 x11_pointers_button(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 button, b8 pressed) {
    // From scrolling, or a finger as a mouse.
    if (event->is_emulated) return false;
    X11_POINTER_DEVICE* device = device_find(pointers, event->device);
    // A wheel that has only buttons gets fine steps too, from the server. Those of its buttons don't say so.
    if (device && button >= 4 && button <= 7) {
        const E_X11_AXIS direction = button <= 5 ? X11_AXIS_SCROLL_Y : X11_AXIS_SCROLL_X;
        for (u32 i = 0; i < device->axis_count; ++i) {
            if (device->axes[i].type == direction) return false;
        }
    }
    if (!device || !device->is_pen || button > 3) return true;
    pen_update(pointers, device, event);
    if (button == 1) {
        device->tool.sample.is_down = pressed;
        device->tool.is_changed = true;
    } else {
        tablet_tool_button(&device->tool, button == 2 ? BTN_STYLUS : BTN_STYLUS2, pressed);
    }
    tablet_tool_frame(&device->tool, event->timestamp);
    return false;
}
//END Pens and scrolling

//START Fingers
// INPUT_MAX_TOUCHES for none.
static u32 finger_find(const X11_POINTERS* pointers, u32 finger) {
    u32 i = 0;
    while (i < INPUT_MAX_TOUCHES && !(pointers->finger_used[i] && pointers->fingers[i] == finger)) ++i;
    return i;
}

void x11_pointers_touch_began(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 finger) {
    // Some touchpads report their fingers, too.
    const X11_POINTER_DEVICE* device = device_find(pointers, event->device);
    if (!device || !device->is_touchscreen) return;
    for (u32 i = 0; i < INPUT_MAX_TOUCHES; ++i) {
        if (pointers->finger_used[i]) continue;
        pointers->finger_used[i] = true;
        pointers->fingers[i] = finger;
        pointers->finger_windows[i] = platform_window_input_index();
        platform_touch_pressed(i, (i16)floor(event->x), (i16)floor(event->y));
        return;
    }
}

void x11_pointers_touch_moved(X11_POINTERS* pointers, const X11_POINTER_EVENT* event, u32 finger) {
    const u32 i = finger_find(pointers, finger);
    if (i < INPUT_MAX_TOUCHES) platform_touch_moved(i, (i16)floor(event->x), (i16)floor(event->y));
}

void x11_pointers_touch_ended(X11_POINTERS* pointers, u32 finger) {
    const u32 i = finger_find(pointers, finger);
    if (i == INPUT_MAX_TOUCHES) return;
    pointers->finger_used[i] = false;
    platform_touch_released(i);
}

void x11_pointers_window_closed(X11_POINTERS* pointers, u32 window) {
    for (u32 i = 0; i < INPUT_MAX_TOUCHES; ++i) {
        if (pointers->finger_windows[i] == window) pointers->finger_used[i] = false;
    }
}
//END Fingers

//START Touchpad pinch
void x11_pointers_pinch_began(X11_POINTERS* pointers) {
    pointers->pinch_scale = 1.0;
    input_process_touchpad_pinch_began();
}

void x11_pointers_pinch_moved(X11_POINTERS* pointers, f64 x, f64 y, f64 scale, f64 degrees) {
    if (!(scale > 0.0)) scale = pointers->pinch_scale;
    const f64 before = pointers->pinch_scale > 0.0 ? pointers->pinch_scale : scale;
    input_process_touchpad_pinch_moved((f32)x, (f32)y, (f32)(scale / before), deg_to_rad((f32)degrees));
    pointers->pinch_scale = scale;
}

void x11_pointers_pinch_ended(X11_POINTERS* pointers, b8 cancelled) {
    input_process_touchpad_pinch_ended(cancelled);
}
//END Touchpad pinch

#endif
