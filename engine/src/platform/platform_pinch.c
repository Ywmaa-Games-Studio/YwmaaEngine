#include "platform_pinch.h"

#include "input/input.h"
#include "platform.h"
#include "platform_window.h"

static b8 pinching;
static f64 last_step_time;
static PLATFORM_WINDOW pinch_window;  // where, none for the main one

static void pinch_end(void) {
    INPUT_STATE* before = input_state_get_current();
    pinching = false;
    if (pinch_window.generation) {
        if (!platform_window_is_open(pinch_window)) return;
        platform_window_input_use(pinch_window.index);
    } else if (input_state_window_get().generation) {
        input_state_set_current(0);  // else it is the main one, or one made by the program
    }
    input_process_touchpad_pinch_ended(false);
    input_state_set_current(before);
}

void platform_pinch_zoomed(f32 scale) {
    const PLATFORM_WINDOW window = input_state_window_get();
    if (pinching && !platform_window_equal(window, pinch_window)) pinch_end();
    pinch_window = window;
    pinching = true;
    last_step_time = platform_get_absolute_time();
    // Does nothing if one is going on.
    input_process_touchpad_pinch_began();
    input_process_touchpad_pinch_moved(0.0f, 0.0f, scale, 0.0f);
}

void platform_pinch_update(void) {
    if (!pinching || platform_get_absolute_time() - last_step_time < PLATFORM_PINCH_END_SECONDS) return;
    pinch_end();
}

b8 platform_pinch_is_wheel(b8 control) {
    return control && !input_is_key_pressed(KEY_CONTROL) && !input_is_key_pressed(KEY_LCONTROL) && !input_is_key_pressed(KEY_RCONTROL);
}
