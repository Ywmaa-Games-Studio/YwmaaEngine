#include "platform/platform_pen.h"

#include <math.h>

#include "platform/platform_touch.h"

static INPUT_PEN_SAMPLE last_sample;
static b8 has_button;  // the left mouse button is down because of the pen

void platform_pen_sample(const INPUT_PEN_SAMPLE* sample) {
    INPUT_PEN_SAMPLE pen = *sample;
    if (!pen.is_down || !(pen.pressure > 0.0f)) pen.pressure = 0.0f;
    if (pen.pressure > 1.0f) pen.pressure = 1.0f;
    pen.is_pen = true;
    const b8 was_down = last_sample.is_down;
    last_sample = pen;
    if (pen.is_down != was_down) platform_touch_mouse_take(pen.is_down);

    // Before the mouse, which makes samples of its own otherwise.
    input_process_pen_sample(&pen);
    // A locked mouse belongs to the real one.
    if (!input_mouse_locked()) input_process_mouse_move((i16)pen.position.x, (i16)pen.position.y);
    if (pen.is_down && !was_down && !input_mouse_locked()) {
        has_button = true;
        input_process_button(BUTTON_LEFT, true);
    } else if (!pen.is_down && has_button) {
        has_button = false;
        input_process_button(BUTTON_LEFT, false);
    }
}

void platform_pen_buttons(b8 first, b8 second) {
    static b8 held[2];
    if (first != held[0]) input_process_button(BUTTON_RIGHT, first);
    if (second != held[1]) input_process_button(BUTTON_MIDDLE, second);
    held[0] = first;
    held[1] = second;
}

void platform_pen_cancelled(void) {
    if (last_sample.is_down) {
        // Tells listeners to drop their presses, before the release below.
        input_process_cancelled();
        INPUT_PEN_SAMPLE sample = last_sample;
        sample.is_down = false;
        platform_pen_sample(&sample);
    }
    platform_pen_buttons(false, false);
}

Vector2 platform_pen_tilt(f32 tilt, f32 direction) {
    const f32 sideways = sinf(tilt), upright = cosf(tilt);
    const f32 to_degrees = 57.29577951f;
    // The other end leans away from where the tip points.
    return (Vector2){{{atan2f(-sinf(direction) * sideways, upright) * to_degrees, atan2f(cosf(direction) * sideways, upright) * to_degrees}}};
}
