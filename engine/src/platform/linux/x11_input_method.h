/**
 * @file x11_input_method.h
 * @brief Input methods and dead keys on X11, through XIM. Internal to the platform layer.
 *
 * XIM's calls wait for the input method's answers in Xlib's own event queue, so events must be read with XNextEvent:
 * while xcb owns the queue (XSetEventQueueOwner), XOpenIM never returns.
 */
#pragma once

#include "defines.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include "../../../thirdparty/x11_loader/X11_loader.h"
#include "platform/platform.h"
#include "x11_preedit.h"

typedef struct X11_INPUT_METHOD {
    Display* display;
    Window window;
    XIM im;  // 0: none
    XIC ic;
    XIMStyle style;
    b8 opened;      // tried to; happens at the first text field
    b8 is_waiting;  // for the user's input method to start
    b8 reopen;      // it started or stopped: open again after the events
    b8 window_focused;
    b8 wanted;   // a text field has focus
    b8 focused;  // the input method was told so, and gets the keys
    PLATFORM_TEXT_INPUT field;
    XPoint spot;
    X11_PREEDIT preedit;
} X11_INPUT_METHOD;

void x11_input_method_start(X11_INPUT_METHOD* method, Display* display, Window window);
void x11_input_method_stop(X11_INPUT_METHOD* method);
/** @brief For every event. True if the input method took it. */
b8 x11_input_method_filter(X11_INPUT_METHOD* method, XEvent* event);
/** @brief Types what a key press without a key (key code 0) carries: accepted text. */
void x11_input_method_type(X11_INPUT_METHOD* method, XKeyEvent* event);
/** @brief After the events: follows an input method that started or stopped. */
void x11_input_method_update(X11_INPUT_METHOD* method);
/** @brief Works for another window from now on. Before the old one is closed. */
void x11_input_method_window_set(X11_INPUT_METHOD* method, Window window);
void x11_input_method_window_focus(X11_INPUT_METHOD* method, b8 focused);
void x11_input_method_set(X11_INPUT_METHOD* method, const PLATFORM_TEXT_INPUT* request);
void x11_input_method_cancel(X11_INPUT_METHOD* method);

#endif
