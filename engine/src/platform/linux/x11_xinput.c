#include "x11_xinput.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include <math.h>

#include "core/logger.h"

static void axis_add(X11_POINTER_DEVICE* device, const X11_AXIS* axis) {
    if (device->axis_count < X11_POINTER_MAX_AXES) device->axes[device->axis_count++] = *axis;
}

static void device_read(X11_XINPUT* xinput, X11_POINTER_DEVICE* device, const XIDeviceInfo* info) {
    device->id = info->deviceid;
    for (int i = 0; i < info->num_classes; ++i) {
        if (info->classes[i]->type == XITouchClass) {
            device->is_touchscreen |= ((const XITouchClassInfo*)info->classes[i])->mode == XIDirectTouch;
            continue;
        }
        if (info->classes[i]->type != XIValuatorClass) continue;
        const XIValuatorClassInfo* valuator = (const XIValuatorClassInfo*)info->classes[i];
        X11_AXIS axis = {.number = valuator->number, .min = valuator->min, .max = valuator->max, .value = valuator->value};
        static const char* const names[] = {[X11_AXIS_PRESSURE] = "Abs Pressure", [X11_AXIS_TILT_X] = "Abs Tilt X", [X11_AXIS_TILT_Y] = "Abs Tilt Y"};
        for (E_X11_AXIS type = X11_AXIS_PRESSURE; type <= X11_AXIS_TILT_Y; ++type) {
            if (valuator->mode != XIModeAbsolute || !valuator->label) continue;
            if (valuator->label != loader_XInternAtom(xinput->display, names[type], False)) continue;
            axis.type = type;
            axis_add(device, &axis);
        }
        for (int k = 0; k < info->num_classes; ++k) {
            const XIScrollClassInfo* scroll = (const XIScrollClassInfo*)info->classes[k];
            if (scroll->type != XIScrollClass || scroll->number != valuator->number) continue;
            axis.type = scroll->scroll_type == XIScrollTypeHorizontal ? X11_AXIS_SCROLL_X : X11_AXIS_SCROLL_Y;
            axis.increment = scroll->increment;
            axis_add(device, &axis);
        }
    }
    x11_pointers_device_name(device, info->name);
}

static void devices_update(X11_XINPUT* xinput) {
    int count = 0;
    XIDeviceInfo* infos = loader_XIQueryDevice(xinput->display, XIAllDevices, &count);
    if (!infos) return;
    // The answer to the query is the last thing that was read.
    const u32 serial = (u32)LastKnownRequestProcessed(xinput->display);
    static X11_POINTER_DEVICE devices[X11_POINTER_MAX_DEVICES];
    u32 used = 0;
    for (int i = 0; i < count && used < X11_POINTER_MAX_DEVICES; ++i) {
        if (infos[i].use != XISlavePointer || !infos[i].enabled) continue;
        devices[used] = (X11_POINTER_DEVICE){0};
        device_read(xinput, &devices[used++], &infos[i]);
    }
    loader_XIFreeDeviceInfo(infos);
    x11_pointers_devices_set(&xinput->pointers, devices, used, serial);
}

// What pens, fingers and mice send. The bits must have room for every event.
static XIEventMask pointer_mask(const X11_XINPUT* xinput, unsigned char* bits) {
    XISetMask(bits, XI_Motion);
    XISetMask(bits, XI_ButtonPress);
    XISetMask(bits, XI_ButtonRelease);
    XISetMask(bits, XI_TouchBegin);
    XISetMask(bits, XI_TouchUpdate);
    XISetMask(bits, XI_TouchEnd);
    if (xinput->has_gestures) {
        XISetMask(bits, XI_GesturePinchBegin);
        XISetMask(bits, XI_GesturePinchUpdate);
        XISetMask(bits, XI_GesturePinchEnd);
    }
    return (XIEventMask){.deviceid = XIAllMasterDevices, .mask_len = XIMaskLen(xinput->has_gestures ? XI_GesturePinchEnd : XI_TouchEnd), .mask = bits};
}

static void window_events_select(const X11_XINPUT* xinput, Window window) {
    unsigned char bits[XIMaskLen(XI_LASTEVENT)] = {0};
    XISetMask(bits, XI_Enter);
    XISetMask(bits, XI_DeviceChanged);
    XIEventMask mask = pointer_mask(xinput, bits);
    loader_XISelectEvents(xinput->display, window, &mask, 1);
}

void x11_xinput_window_add(const X11_XINPUT* xinput, Window window) {
    if (xinput->opcode) window_events_select(xinput, window);
}

void x11_xinput_start(X11_XINPUT* xinput, Display* display, Window root, Window window) {
    if (!loader_XIQueryVersion || !loader_XISelectEvents || !loader_XIQueryDevice || !loader_XIFreeDeviceInfo || !loader_XIGetClientPointer ||
        !loader_XIGrabDevice || !loader_XIUngrabDevice || !loader_XIAllowTouchEvents || !loader_XQueryExtension ||
        !loader_XGetEventData || !loader_XFreeEventData || !loader_XInternAtom) {
        PRINT_INFO("X11: no libXi, so no pens, touch or fine scrolling.");
        return;
    }
    int opcode, first_event, first_error;
    // Tell the server only what this libXi can read: gestures came to both with 2.4.
    int major = 2, minor = loader_XIGrabPinchGestureBegin ? 4 : 2;
    if (!loader_XQueryExtension(display, "XInputExtension", &opcode, &first_event, &first_error) ||
        loader_XIQueryVersion(display, &major, &minor) != Success || major != 2 || minor < 2) {
        PRINT_INFO("X11: the server has no XInput 2.2, so no pens, touch or fine scrolling.");
        return;
    }
    xinput->display = display;
    xinput->opcode = opcode;
    xinput->window = window;
    xinput->has_gestures = minor >= 4;

    window_events_select(xinput, window);
    unsigned char hierarchy_bits[XIMaskLen(XI_HierarchyChanged)] = {0};
    XISetMask(hierarchy_bits, XI_HierarchyChanged);
    XIEventMask hierarchy = {.deviceid = XIAllDevices, .mask_len = sizeof(hierarchy_bits), .mask = hierarchy_bits};
    loader_XISelectEvents(display, root, &hierarchy, 1);
    devices_update(xinput);
}

b8 x11_xinput_grab(X11_XINPUT* xinput, b8 owner_events) {
    int pointer = 0;
    if (!loader_XIGetClientPointer(xinput->display, None, &pointer)) return false;
    unsigned char bits[XIMaskLen(XI_LASTEVENT)] = {0};
    XIEventMask mask = pointer_mask(xinput, bits);
    mask.deviceid = pointer;
    if (loader_XIGrabDevice(xinput->display, pointer, xinput->window, CurrentTime, None, XIGrabModeAsync, XIGrabModeAsync, owner_events ? True : False, &mask) != XIGrabSuccess) return false;
    xinput->grabbed = pointer;
    return true;
}

void x11_xinput_ungrab(X11_XINPUT* xinput) {
    if (xinput->grabbed) loader_XIUngrabDevice(xinput->display, xinput->grabbed, CurrentTime);
    xinput->grabbed = 0;
}

static X11_POINTER_EVENT pointer_event(const XIDeviceEvent* from) {
    return (X11_POINTER_EVENT){
        .device = from->sourceid,
        .serial = (u32)from->serial,
        .is_emulated = (from->flags & XIPointerEmulated) != 0,
        .x = from->event_x,
        .y = from->event_y,
        .timestamp = platform_linux_event_time((u32)from->time),
        .mask = from->valuators.mask,
        .mask_length = (u32)from->valuators.mask_len,
        .values = from->valuators.values,
    };
}

static X11_MOUSE_EVENT device_event(X11_XINPUT* xinput, const XIDeviceEvent* from) {
    X11_POINTERS* pointers = &xinput->pointers;
    if (!platform_x11_window_input_use(from->event)) return (X11_MOUSE_EVENT){0};  // closed since
    const X11_POINTER_EVENT event = pointer_event(from);
    X11_MOUSE_EVENT mouse = {.window = from->event, .serial = event.serial, .x = (i16)floor(event.x), .y = (i16)floor(event.y)};
    switch (from->evtype) {
        case XI_Motion:
            if (x11_pointers_moved(pointers, &event)) mouse.type = X11_MOUSE_MOVED;
            else if (x11_pointers_is_pen(pointers, event.device)) mouse.type = X11_MOUSE_PLACED;
            break;
        case XI_ButtonPress:
        case XI_ButtonRelease:
            mouse.button = (u32)from->detail;
            mouse.pressed = from->evtype == XI_ButtonPress;
            if (x11_pointers_button(pointers, &event, mouse.button, mouse.pressed)) mouse.type = X11_MOUSE_BUTTON;
            break;
        // The detail is the finger's id.
        case XI_TouchBegin:
            // Otherwise the server sends it again when the grab ends.
            if (xinput->grabbed) loader_XIAllowTouchEvents(xinput->display, from->deviceid, (unsigned int)from->detail, from->event, XIAcceptTouch);
            x11_pointers_touch_began(pointers, &event, (u32)from->detail);
            break;
        case XI_TouchUpdate: x11_pointers_touch_moved(pointers, &event, (u32)from->detail); break;
        case XI_TouchEnd: x11_pointers_touch_ended(pointers, (u32)from->detail); break;
    }
    return mouse;
}

X11_MOUSE_EVENT x11_xinput_event(X11_XINPUT* xinput, XEvent* event) {
    X11_MOUSE_EVENT mouse = {0};
    XGenericEventCookie* cookie = &event->xcookie;
    if (!xinput->opcode || event->type != GenericEvent || cookie->extension != xinput->opcode) return mouse;
    if (!loader_XGetEventData(xinput->display, cookie)) return mouse;
    switch (cookie->evtype) {
        case XI_Motion:
        case XI_ButtonPress:
        case XI_ButtonRelease:
        case XI_TouchBegin:
        case XI_TouchUpdate:
        case XI_TouchEnd: mouse = device_event(xinput, cookie->data); break;
        case XI_GesturePinchBegin:
            if (platform_x11_window_input_use(((const XIGesturePinchEvent*)cookie->data)->event)) x11_pointers_pinch_began(&xinput->pointers);
            break;
        case XI_GesturePinchUpdate: {
            const XIGesturePinchEvent* pinch = cookie->data;
            if (!platform_x11_window_input_use(pinch->event)) break;
            x11_pointers_pinch_moved(&xinput->pointers, pinch->delta_x, pinch->delta_y, pinch->scale, pinch->delta_angle);
        } break;
        case XI_GesturePinchEnd:
            if (!platform_x11_window_input_use(((const XIGesturePinchEvent*)cookie->data)->event)) break;
            x11_pointers_pinch_ended(&xinput->pointers, (((const XIGesturePinchEvent*)cookie->data)->flags & XIGesturePinchEventCancelled) != 0);
            break;
        // Another window may have been scrolled since.
        case XI_Enter:
        case XI_HierarchyChanged: devices_update(xinput); break;
        case XI_DeviceChanged:
            // The other reason, another device in use, changes none of them.
            if (((const XIDeviceChangedEvent*)cookie->data)->reason == XIDeviceChange) devices_update(xinput);
            break;
    }
    loader_XFreeEventData(xinput->display, cookie);
    return mouse;
}

#endif
