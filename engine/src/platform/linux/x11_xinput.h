/**
 * @file x11_xinput.h
 * @brief XInput 2 on X11: reads its devices and events with Xlib and hands them to x11_pointers.h. Internal to the platform
 * layer.
 *
 * It replaces only the mouse's events. The keyboard's stay as they are, as input methods need them.
 */
#pragma once

#include "defines.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include "../../../thirdparty/x11_loader/X11_loader.h"
#include "x11_pointers.h"

typedef struct X11_XINPUT {
    Display* display;
    Window window;
    int opcode;  // 0: no XInput 2, the window gets the older events
    b8 has_gestures;
    int grabbed;  // the master pointer, 0: none
    X11_POINTERS pointers;
} X11_XINPUT;

/** @brief What is left to do for an event. */
typedef struct X11_MOUSE_EVENT {
    enum {
        X11_MOUSE_NONE,
        X11_MOUSE_MOVED,
        X11_MOUSE_BUTTON,
        X11_MOUSE_PLACED,  // by a pen: only the cursor's position has changed
    } type;
    u32 serial;
    i16 x, y;
    u32 button;
    b8 pressed;
} X11_MOUSE_EVENT;

/**
 * @brief The engine's time (platform_get_absolute_time) of an event from X11 or Wayland, in platform_linux.c.
 * @param milliseconds Of another clock, cut to 32 bits: only how long ago it was counts.
 */
f64 platform_linux_event_time(u32 milliseconds);

/** @brief Does nothing without libXi, or with a server that is too old. */
void x11_xinput_start(X11_XINPUT* xinput, Display* display, Window root, Window window);
/** @brief For every event that no input method took. */
X11_MOUSE_EVENT x11_xinput_event(X11_XINPUT* xinput, XEvent* event);
/**
 * @brief Keeps the pointer's events coming outside of the window, too. Only with an opcode: the server refuses the older
 * way while a button that XInput 2 reported is held. False while another program has the pointer.
 */
b8 x11_xinput_grab(X11_XINPUT* xinput);
void x11_xinput_ungrab(X11_XINPUT* xinput);

#endif
