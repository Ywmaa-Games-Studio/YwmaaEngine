#pragma once
// Turns gamepads into the actions that move around in a UI (E_UI_NAV_ACTION). All gamepads count as one.
//
//     directional pad, left stick   move the focus; repeat while held
//     south                         activate
//     east                          go back
//     north                         context menu
//     triggers                      change the value, or the tab; repeat while held
//     shoulders                     change the tab
//     right stick                   scroll

#include "ui_plugin.h"

#define UI_GAMEPAD_MAX_EVENTS 16

typedef struct UI_GAMEPAD {
    u32 held;             // controls held last time, as bits of their own
    E_UI_NAV_ACTION repeating;  // the last one pressed that repeats, or UI_NAV_NONE
    f32 repeat_left;      // seconds until it does
} UI_GAMEPAD;

// Reads the current input state (input/input.h), once per frame. Fills out_events with UI_FRAME_EVENT_NAVs and returns how
// many. out_scroll is what UI_FRAME_INPUT.nav_scroll wants.
YAPI u32 ui_gamepad_update(UI_GAMEPAD* gamepad, f32 delta_time, UI_FRAME_EVENT out_events[UI_GAMEPAD_MAX_EVENTS], Vector2* out_scroll);
