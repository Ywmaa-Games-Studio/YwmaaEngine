#pragma once
// One mouse or finger, for the UI tests: shorter to write than a UI_INPUT.
#include <ui/ui_core.h>

typedef struct TEST_POINTER {
    Vector2 pointer;
    b8 pointer_present;
    b8 pointer_down;
    b8 right_down;
    b8 middle_down;
    b8 pointer_is_touch;
    b8 pointer_is_hand;  // in XR
    Vector2 scroll;
    f32 zoom;
    f32 delta_time;
} TEST_POINTER;

static inline void test_pointer_set(const TEST_POINTER* test) {
    UI_INPUT input = {.delta_time = test->delta_time, .pointer_count = test->pointer_present ? 1 : 0};
    UI_POINTER* pointer = &input.pointers[0];
    pointer->type = test->pointer_is_touch ? UI_POINTER_TYPE_TOUCH : (test->pointer_is_hand ? UI_POINTER_TYPE_HAND : UI_POINTER_TYPE_MOUSE);
    pointer->position = test->pointer;
    pointer->scroll = test->scroll;
    pointer->zoom = test->zoom;
    if (test->pointer_down) pointer->buttons |= UI_POINTER_BUTTON_LEFT;
    if (test->right_down) pointer->buttons |= UI_POINTER_BUTTON_RIGHT;
    if (test->middle_down) pointer->buttons |= UI_POINTER_BUTTON_MIDDLE;
    ui_input_set(&input);
}
