#pragma once
// Turns the mouse, a pen and fingers into a frame's pointers.
//
// Fingers are pointers of their own. The mouse, which a pen also moves, is one while no finger is on the screen.
// While a pen touches the screen, only it counts: fingers that were there in the meantime, or the palm, do nothing
// until they lift.

#include "input/input.h"
#include "ui_plugin.h"

#define UI_POINTER_ID_MOUSE 0
#define UI_POINTER_ID_TOUCH_FIRST 1  // + the touch's own ID
#define UI_POINTERS_MAX (INPUT_MAX_TOUCHES + 1)

// A finger, from landing until the frame that shows it lifted.
typedef struct UI_POINTERS_TOUCH {
    u32 id;
    Vector2 position;
    b8 is_down;     // on the screen now
    b8 shown;       // some frame has shown it down
    b8 is_ignored;  // was there during a pen's stroke
} UI_POINTERS_TOUCH;

typedef struct UI_POINTERS {
    UI_POINTERS_TOUCH touches[INPUT_MAX_TOUCHES];
    u32 touch_count;
    b8 fingers_shown;   // in the last frame
    b8 has_mouse;       // something else than a finger moved the mouse last
    i32 finger_mouse[2];  // where a finger left it
} UI_POINTERS;

/** @brief Call when a finger lands, so that one that lifts before the next frame isn't missed. */
YAPI void ui_pointers_touch_pressed(UI_POINTERS* pointers, u32 id, Vector2 position);

/**
 * @brief Reads the current input state (input/input.h), once per frame.
 * @param wheel steps since the last frame, right and up positive.
 * @param zoom what touchpad pinches zoomed since the last frame, 0 for no pinch.
 * @param buttons_latched mouse buttons pressed since the last frame, so a press and release inside one frame still clicks.
 * @return how many of out_pointers were filled in.
 */
YAPI u32 ui_pointers_collect(UI_POINTERS* pointers, Vector2 wheel, f32 zoom, const b8 buttons_latched[BUTTON_MAX_BUTTONS], UI_POINTER out_pointers[UI_POINTERS_MAX]);
