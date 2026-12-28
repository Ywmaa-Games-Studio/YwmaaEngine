#include "platform/platform_touch.h"

#include "input/input.h"
#include "platform/platform_window.h"

#ifdef YPLATFORM_WEB
#include <emscripten.h>

// Of the main pointer: a laptop with a touch screen still says "fine".
EM_JS(int, web_pointer_is_coarse, (void), {
    return window.matchMedia && window.matchMedia("(pointer: coarse)").matches ? 1 : 0;
})
#endif

// The finger that moves the mouse, for each window: its id + 1, 0 for none.
static u64 mouse_touches[PLATFORM_WINDOWS_MAX];
static b8 mouse_taken = false;  // by a pen

static u64* mouse_touch(void) {
    const u32 index = platform_window_input_index();
    static u64 of_closed;
    return index < PLATFORM_WINDOWS_MAX ? &mouse_touches[index] : &of_closed;
}

static b8 touch_find(u32 id, INPUT_TOUCH* out_touch) {
    for (u32 i = 0; input_get_touch(i, out_touch); ++i) {
        if (out_touch->id == id) return true;
    }
    return false;
}

void platform_touch_pressed(u32 id, i16 x, i16 y) {
    const b8 first = input_get_touch_count() == 0;
    input_process_touch_pressed(id, x, y);
    if (first) *mouse_touch() = 0;  // one from before, in a window that has closed since
    // A locked mouse belongs to the real one.
    if (!first || mouse_taken || input_mouse_locked()) return;
    *mouse_touch() = (u64)id + 1;
    input_process_mouse_move(x, y);
    input_process_button(BUTTON_LEFT, true);
}

void platform_touch_moved(u32 id, i16 x, i16 y) {
    input_process_touch_moved(id, x, y);
    if (*mouse_touch() == (u64)id + 1) input_process_mouse_move(x, y);
}

void platform_touch_released(u32 id) {
    INPUT_TOUCH touch;
    if (touch_find(id, &touch)) input_process_touch_released(id, touch.x, touch.y);
    if (*mouse_touch() != (u64)id + 1) return;
    *mouse_touch() = 0;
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
    if (!taken || !*mouse_touch()) return;
    *mouse_touch() = 0;
    // What the finger pressed wasn't meant.
    input_process_cancelled();
    input_process_button(BUTTON_LEFT, false);
}

b8 platform_touch_mouse_is_taken(void) {
    return mouse_taken;
}

b8 platform_touch_is_main(void) {
#if defined(YPLATFORM_ANDROID) || defined(YPLATFORM_IOS)
    return true;
#elif defined(YPLATFORM_WEB)
    static i32 is_coarse = -1;  // a mouse can be connected later
    if (is_coarse < 0) is_coarse = web_pointer_is_coarse();
    return is_coarse != 0;
#else
    return false;
#endif
}
