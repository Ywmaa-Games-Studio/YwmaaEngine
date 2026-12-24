#include "platform/platform_touch.h"

#include "input/input.h"

// The finger that moves the mouse.
static u32 mouse_touch_id = INVALID_ID;
static b8 mouse_taken = false;  // by a pen

static b8 touch_find(u32 id, INPUT_TOUCH* out_touch) {
    for (u32 i = 0; input_get_touch(i, out_touch); ++i) {
        if (out_touch->id == id) return true;
    }
    return false;
}

void platform_touch_pressed(u32 id, i16 x, i16 y) {
    const b8 first = input_get_touch_count() == 0;
    input_process_touch_pressed(id, x, y);
    // A locked mouse belongs to the real one.
    if (!first || mouse_taken || input_mouse_locked()) return;
    mouse_touch_id = id;
    input_process_mouse_move(x, y);
    input_process_button(BUTTON_LEFT, true);
}

void platform_touch_moved(u32 id, i16 x, i16 y) {
    input_process_touch_moved(id, x, y);
    if (id == mouse_touch_id) input_process_mouse_move(x, y);
}

void platform_touch_released(u32 id) {
    INPUT_TOUCH touch;
    if (touch_find(id, &touch)) input_process_touch_released(id, touch.x, touch.y);
    if (id != mouse_touch_id) return;
    mouse_touch_id = INVALID_ID;
    input_process_button(BUTTON_LEFT, false);
}

void platform_touch_cancelled(u32 id) {
    INPUT_TOUCH touch;
    if (!touch_find(id, &touch)) return;
    // Tells listeners to drop their presses, before the releases below.
    input_process_cancelled();
    platform_touch_released(id);
}

void platform_touch_mouse_take(b8 taken) {
    mouse_taken = taken;
    if (!taken || mouse_touch_id == INVALID_ID) return;
    mouse_touch_id = INVALID_ID;
    // What the finger pressed wasn't meant.
    input_process_cancelled();
    input_process_button(BUTTON_LEFT, false);
}

b8 platform_touch_mouse_is_taken(void) {
    return mouse_taken;
}
