#include "platform_pinch.h"

#include "input/input.h"
#include "platform.h"

static b8 pinching;
static f64 last_step_time;

void platform_pinch_zoomed(f32 scale) {
    pinching = true;
    last_step_time = platform_get_absolute_time();
    // Does nothing if one is going on.
    input_process_touchpad_pinch_began();
    input_process_touchpad_pinch_moved(0.0f, 0.0f, scale, 0.0f);
}

void platform_pinch_update(void) {
    if (!pinching || platform_get_absolute_time() - last_step_time < PLATFORM_PINCH_END_SECONDS) return;
    pinching = false;
    input_process_touchpad_pinch_ended(false);
}

b8 platform_pinch_is_wheel(b8 control) {
    return control && !input_is_key_pressed(KEY_CONTROL) && !input_is_key_pressed(KEY_LCONTROL) && !input_is_key_pressed(KEY_RCONTROL);
}
