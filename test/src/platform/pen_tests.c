#include "pen_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <input/input.h>
#include <platform/pen_pointer.h>
#include <platform/platform_pen.h>
#include <platform/platform_touch.h>
#include <ui/ui_pointers.h>

static INPUT_PEN_SAMPLE pen_at(f32 x, f32 y, f32 pressure, b8 is_down) {
    return (INPUT_PEN_SAMPLE){.position = {{{x, y}}}, .pressure = pressure, .is_down = is_down};
}

static void pen_send(f32 x, f32 y, f32 pressure, b8 is_down) {
    INPUT_PEN_SAMPLE sample = pen_at(x, y, pressure, is_down);
    platform_pen_sample(&sample);
}

static INPUT_STATE* pen_begin(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    return state;
}

static u8 test_stroke(void) {
    INPUT_STATE* state = pen_begin();
    INPUT_PEN_SAMPLE samples[8];
    i32 x, y;

    // Above the screen it only moves the mouse.
    pen_send(10.5f, 20.25f, 0.7f, false);
    input_get_mouse_position(&x, &y);
    expect_should_be(10, x);
    expect_should_be(20, y);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    pen_send(11, 20, 0.3f, true);
    pen_send(12, 20, 1.5f, true);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    expect_should_be(0, input_get_touch_count());
    pen_send(12, 20, 0.5f, false);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));

    // No samples from the mouse in between, and pressure only on the screen.
    expect_should_be(4, input_pen_samples_get(samples, 8));
    const f32 pressures[4] = {0.0f, 0.3f, 1.0f, 0.0f};
    for (u32 i = 0; i < 4; ++i) {
        expect_to_be_true(samples[i].is_pen);
        expect_float_to_be(pressures[i], samples[i].pressure);
        expect_to_be_true(samples[i].is_down == (i == 1 || i == 2));
    }
    expect_float_to_be(10.5f, samples[0].position.x);

    platform_pen_buttons(true, false);
    expect_to_be_true(input_is_button_pressed(BUTTON_RIGHT));
    platform_pen_buttons(false, true);
    expect_to_be_false(input_is_button_pressed(BUTTON_RIGHT));
    expect_to_be_true(input_is_button_pressed(BUTTON_MIDDLE));

    // Taken over by the system in the middle of a stroke.
    pen_send(5, 5, 0.5f, true);
    platform_pen_cancelled();
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_false(input_is_button_pressed(BUTTON_MIDDLE));
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[1].is_down);
    platform_pen_cancelled();
    expect_should_be(0, input_pen_samples_get(samples, 8));
    input_state_destroy(state);
    return true;
}

static u8 test_pen_and_palm(void) {
    INPUT_STATE* state = pen_begin();
    i32 x, y;
    // The palm lands first, then the pen takes the mouse.
    platform_touch_pressed(1, 100, 100);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    pen_send(50, 50, 0.5f, true);
    platform_touch_moved(1, 110, 110);
    input_get_mouse_position(&x, &y);
    expect_should_be(50, x);
    platform_touch_released(1);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    // Neither does a finger that lands during the stroke, also when it stays longer.
    platform_touch_pressed(2, 100, 100);
    pen_send(51, 51, 0.5f, false);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_moved(2, 120, 120);
    input_get_mouse_position(&x, &y);
    expect_should_be(51, x);
    platform_touch_released(2);
    // Afterwards fingers are the mouse again.
    platform_touch_pressed(3, 70, 70);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_released(3);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    input_state_destroy(state);
    return true;
}

// What a UI sees in the next frame: the only pointer, or an ID that none has.
static UI_POINTER ui_pointer_next(UI_POINTERS* pointers) {
    const b8 latched[BUTTON_MAX_BUTTONS] = {0};
    UI_POINTER out[UI_POINTERS_MAX];
    const u32 count = ui_pointers_collect(pointers, (Vector2){0}, 0.0f, latched, out);
    return count == 1 ? out[0] : (UI_POINTER){.id = INVALID_ID, .buttons = count};
}

static u8 test_ui_pointers(void) {
    INPUT_STATE* state = pen_begin();
    UI_POINTERS pointers = {0};
    // Nothing has moved the mouse yet.
    expect_should_be(INVALID_ID, ui_pointer_next(&pointers).id);

    // A pen hovers and presses like a mouse.
    pen_send(10, 10, 0, false);
    UI_POINTER pointer = ui_pointer_next(&pointers);
    expect_should_be(UI_POINTER_ID_MOUSE, pointer.id);
    expect_should_be(0, pointer.buttons);
    pen_send(10, 10, 0.5f, true);
    expect_should_be(UI_POINTER_BUTTON_LEFT, ui_pointer_next(&pointers).buttons);
    // The palm doesn't end the stroke, nor press anything when it stays longer.
    platform_touch_pressed(1, 100, 100);
    pointer = ui_pointer_next(&pointers);
    expect_should_be(UI_POINTER_ID_MOUSE, pointer.id);
    expect_should_be(UI_POINTER_BUTTON_LEFT, pointer.buttons);
    pen_send(10, 10, 0, false);
    pointer = ui_pointer_next(&pointers);
    expect_should_be(UI_POINTER_ID_MOUSE, pointer.id);
    expect_should_be(0, pointer.buttons);
    platform_touch_released(1);

    // A finger is a pointer of its own, and leaves no mouse behind.
    platform_touch_pressed(2, 30, 30);
    pointer = ui_pointer_next(&pointers);
    expect_should_be(UI_POINTER_ID_TOUCH_FIRST + 2, pointer.id);
    expect_should_be(UI_POINTER_BUTTON_LEFT, pointer.buttons);
    platform_touch_released(2);
    expect_should_be(0, ui_pointer_next(&pointers).buttons);
    pointer = ui_pointer_next(&pointers);
    expect_should_be(INVALID_ID, pointer.id);
    expect_should_be(0, pointer.buttons);

    // The palm first: its press ends before the pen's begins.
    platform_touch_pressed(3, 100, 100);
    expect_should_be(UI_POINTER_ID_TOUCH_FIRST + 3, ui_pointer_next(&pointers).id);
    pen_send(20, 20, 0.5f, true);
    pointer = ui_pointer_next(&pointers);
    expect_should_be(UI_POINTER_ID_MOUSE, pointer.id);
    expect_should_be(0, pointer.buttons);
    expect_should_be(UI_POINTER_BUTTON_LEFT, ui_pointer_next(&pointers).buttons);
    pen_send(20, 20, 0, false);
    platform_touch_released(3);

    // A touchpad pinch is the mouse's, also where a finger was last.
    const b8 latched[BUTTON_MAX_BUTTONS] = {0};
    UI_POINTER zoomed[UI_POINTERS_MAX];
    pointers = (UI_POINTERS){.finger_mouse = {20, 20}};
    expect_should_be(0, ui_pointers_collect(&pointers, (Vector2){0}, 0.0f, latched, zoomed));
    expect_should_be(1, ui_pointers_collect(&pointers, (Vector2){0}, 1.5f, latched, zoomed));
    expect_should_be(UI_POINTER_ID_MOUSE, zoomed[0].id);
    expect_float_to_be(1.5f, zoomed[0].zoom);
    input_state_destroy(state);
    return true;
}

static u8 test_tilt(void) {
    const f32 half_turn = 3.14159265f;
    Vector2 tilt = platform_pen_tilt(0.0f, 1.0f);
    expect_float_to_be(0.0f, tilt.x);
    expect_float_to_be(0.0f, tilt.y);
    // The tip points up, so the pen leans towards the user.
    tilt = platform_pen_tilt(half_turn / 6.0f, 0.0f);
    expect_float_to_be(0.0f, tilt.x);
    expect_float_to_be(30.0f, tilt.y);
    // The tip points left, as in a right hand.
    tilt = platform_pen_tilt(half_turn / 4.0f, -half_turn / 2.0f);
    expect_float_to_be(45.0f, tilt.x);
    expect_float_to_be(0.0f, tilt.y);
    return true;
}

static u8 test_full_queue(void) {
    INPUT_STATE* state = pen_begin();
    static INPUT_PEN_SAMPLE samples[INPUT_MAX_PEN_SAMPLES];
    for (u32 i = 0; i < INPUT_MAX_PEN_SAMPLES + 9; ++i) pen_send((f32)i, 0, 0.5f, true);
    pen_send(1000, 0, 0, false);
    // The oldest make room, so the end of the stroke isn't lost.
    expect_should_be(INPUT_MAX_PEN_SAMPLES, input_pen_samples_get(samples, INPUT_MAX_PEN_SAMPLES));
    expect_float_to_be(10.0f, samples[0].position.x);
    expect_to_be_false(samples[INPUT_MAX_PEN_SAMPLES - 1].is_down);
    expect_should_be(0, input_pen_samples_get(samples, INPUT_MAX_PEN_SAMPLES));
    input_state_destroy(state);
    return true;
}

static u8 test_pen_pointer(void) {
    INPUT_STATE* state = pen_begin();
    INPUT_PEN_SAMPLE samples[8];
    enum { NEAR = 0x2, DOWN = 0x6, CANCELED = 0x8000, ALL = 0x1 | 0x4 | 0x8, BARREL = 0x1, INVERTED = 0x2, ERASER = 0x4 };

    // One message with three samples, the newest first: above the screen, then a stroke.
    const PEN_POINTER stroke[] = {
        {.x = 12.0f, .y = 7.0f, .pointer_flags = DOWN, .pen_mask = ALL, .pressure = 1024, .tilt_x = 30, .tilt_y = -15, .timestamp = 3.0},
        {.x = 11.5f, .y = 6.0f, .pointer_flags = DOWN, .pen_mask = ALL, .pressure = 256, .timestamp = 2.0},
        {.x = 10.25f, .y = 5.0f, .pointer_flags = NEAR, .pen_mask = ALL, .timestamp = 1.0},
    };
    pen_pointer_process(stroke, 3);
    expect_should_be(3, input_pen_samples_get(samples, 8));
    expect_float_to_be(10.25f, samples[0].position.x);
    expect_to_be_false(samples[0].is_down);
    expect_to_be_true(samples[1].is_down);
    expect_float_to_be(0.25f, samples[1].pressure);
    expect_float_to_be(1.0f, samples[2].pressure);
    expect_float_to_be(30.0f, samples[2].tilt.x);
    expect_float_to_be(-15.0f, samples[2].tilt.y);
    expect_to_be_true(samples[2].timestamp == 3.0);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    const PEN_POINTER up = {.x = 12.0f, .y = 7.0f, .pointer_flags = NEAR, .pen_flags = BARREL, .pen_mask = ALL};
    pen_pointer_process(&up, 1);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_true(input_is_button_pressed(BUTTON_RIGHT));
    input_pen_samples_get(samples, 8);

    // The eraser's end above the screen and on it, on a pen that can't tell pressure or tilt.
    const PEN_POINTER eraser[] = {
        {.pointer_flags = DOWN, .pen_flags = ERASER, .pressure = 5, .tilt_x = 5},
        {.pointer_flags = NEAR, .pen_flags = INVERTED},
    };
    pen_pointer_process(eraser, 2);
    expect_to_be_false(input_is_button_pressed(BUTTON_RIGHT));
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_true(samples[0].is_eraser);
    expect_to_be_true(samples[1].is_eraser);
    expect_float_to_be(1.0f, samples[1].pressure);
    expect_float_to_be(0.0f, samples[1].tilt.x);

    // Taken over by the system.
    const PEN_POINTER canceled = {.pointer_flags = CANCELED | NEAR};
    pen_pointer_process(&canceled, 1);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_should_be(1, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_down);
    input_state_destroy(state);
    return true;
}

#if defined(YPLATFORM_LINUX)
#include <linux/input-event-codes.h>
#include <platform/linux/tablet_tool.h>

static void tool_move(TABLET_TOOL* tool, f32 x, f32 y) {
    tool->sample.position = (Vector2){{{x, y}}};
    tool->has_position = tool->is_changed = true;
}

static u8 test_tablet_tool(void) {
    INPUT_STATE* state = pen_begin();
    INPUT_PEN_SAMPLE samples[8];
    TABLET_TOOL tool = {.has_pressure = true};
    tablet_tool_type(&tool, BTN_TOOL_PEN);

    // It comes near without a place, which would move the mouse to the corner.
    tool.is_near = tool.is_changed = true;
    tablet_tool_frame(&tool, 1.0);
    expect_should_be(0, input_pen_samples_get(samples, 8));

    // Events of one frame make one sample, and only the buttons change without one.
    tool_move(&tool, 10.5f, 20.0f);
    tool.sample.tilt = (Vector2){{{30.0f, -15.0f}}};
    tablet_tool_frame(&tool, 2.0);
    tool.sample.is_down = tool.is_changed = true;
    tool.sample.pressure = 0.5f;
    tablet_tool_frame(&tool, 3.0);
    tablet_tool_button(&tool, BTN_STYLUS, true);
    tablet_tool_button(&tool, BTN_LEFT, true);
    tablet_tool_frame(&tool, 4.0);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_true(input_is_button_pressed(BUTTON_RIGHT));
    expect_to_be_false(input_is_button_pressed(BUTTON_MIDDLE));
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_down);
    expect_to_be_true(samples[1].is_down);
    expect_float_to_be(10.5f, samples[1].position.x);
    expect_float_to_be(0.5f, samples[1].pressure);
    expect_float_to_be(-15.0f, samples[1].tilt.y);
    expect_to_be_true(samples[1].timestamp == 3.0);

    // Unplugged in the middle of the stroke.
    tablet_tool_lost(&tool);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_false(input_is_button_pressed(BUTTON_RIGHT));
    expect_should_be(1, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_down);

    // An eraser without a pressure sensor, which lifts and leaves in the same frame.
    TABLET_TOOL eraser = {.is_near = true};
    tablet_tool_type(&eraser, BTN_TOOL_RUBBER);
    tool_move(&eraser, 5, 5);
    eraser.sample.is_down = true;
    tablet_tool_frame(&eraser, 5.0);
    // The other one going away doesn't end its stroke.
    tablet_tool_lost(&tool);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    eraser.sample.is_down = false;
    eraser.is_changed = eraser.is_leaving = true;
    tablet_tool_frame(&eraser, 6.0);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_false(eraser.is_near);
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_true(samples[0].is_eraser);
    expect_float_to_be(1.0f, samples[0].pressure);
    expect_to_be_false(samples[1].is_down);

    // A tablet's mouse is no pen.
    TABLET_TOOL mouse = {.is_near = true};
    tablet_tool_type(&mouse, BTN_TOOL_MOUSE);
    tool_move(&mouse, 50, 50);
    tablet_tool_frame(&mouse, 7.0);
    expect_should_be(0, input_pen_samples_get(samples, 8));
    input_state_destroy(state);
    return true;
}
#endif

void pen_register_tests(void) {
#if defined(YPLATFORM_LINUX)
    test_manager_register_test(test_tablet_tool, "Pen: Wayland's events become samples, also when it is unplugged");
#endif
    test_manager_register_test(test_pen_pointer, "Pen: Windows' pointer input becomes samples, the oldest first");
    test_manager_register_test(test_stroke, "Pen: a stroke moves and presses the mouse, with pressure, buttons and cancelling");
    test_manager_register_test(test_pen_and_palm, "Pen: takes the mouse from a finger until it lifts");
    test_manager_register_test(test_ui_pointers, "Pen: UIs see it as the mouse, and no palm");
    test_manager_register_test(test_tilt, "Pen: tilt from an angle and a direction");
    test_manager_register_test(test_full_queue, "Pen: a full queue drops the oldest samples");
}
