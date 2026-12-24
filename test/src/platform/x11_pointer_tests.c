#include "x11_pointer_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <input/input.h>

#if defined(YPLATFORM_LINUX)
#include <platform/linux/x11_pointers.h>

enum { MOUSE = 6, PEN = 7, ERASER = 8, SCREEN = 9 };

static X11_POINTERS pointers;

// Serial 100: everything the tests send later is newer.
static void devices_set(f64 scrolled, u32 serial, b8 has_pen) {
    X11_POINTER_DEVICE devices[4] = {
        {.id = MOUSE, .axis_count = 2, .axes = {{.type = X11_AXIS_SCROLL_X, .number = 2, .increment = 120, .value = 0},
                                                {.type = X11_AXIS_SCROLL_Y, .number = 3, .increment = 120, .value = scrolled}}},
        {.id = SCREEN, .is_touchscreen = true},
        {.id = PEN, .axis_count = 3, .axes = {{.type = X11_AXIS_PRESSURE, .number = 2, .min = 100, .max = 1100},
                                              {.type = X11_AXIS_TILT_X, .number = 3, .min = -64, .max = 63},
                                              {.type = X11_AXIS_TILT_Y, .number = 4, .min = -64, .max = 63}}},
        {.id = ERASER, .axis_count = 1, .axes = {{.type = X11_AXIS_PRESSURE, .number = 2, .max = 1000}}},
    };
    x11_pointers_device_name(&devices[2], "Tablet Pen stylus");
    x11_pointers_device_name(&devices[3], "Tablet Pen eraser");
    x11_pointers_devices_set(&pointers, devices, has_pen ? 4 : 2, serial);
}

static INPUT_STATE* x11_begin(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    pointers = (X11_POINTERS){0};
    devices_set(1000, 100, true);
    return state;
}

static X11_POINTER_EVENT event_at(i32 device, f64 x, f64 y) {
    return (X11_POINTER_EVENT){.device = device, .serial = 100, .x = x, .y = y, .timestamp = 1.0};
}

static u8 test_x11_scrolling(void) {
    INPUT_STATE* state = x11_begin();
    f32 x, y;
    X11_POINTER_EVENT event = event_at(MOUSE, 10, 10);
    const u8 vertical = 1 << 3, both = 1 << 2 | 1 << 3, moved = 1 << 0 | 1 << 3;
    event.mask = &vertical;
    event.mask_length = 1;
    event.values = (const f64[]){1030};
    // A quarter step down, which moves no mouse. The wheel button made from it is left out.
    expect_to_be_false(x11_pointers_moved(&pointers, &event));
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(-0.25f, y);
    event.is_emulated = true;
    expect_to_be_false(x11_pointers_button(&pointers, &event, 5, true));
    event.is_emulated = false;
    // Nor does one count that isn't marked: the server makes values from it, too. Only a device without them needs it.
    expect_to_be_false(x11_pointers_button(&pointers, &event, 5, true));
    event.device = SCREEN;
    expect_to_be_true(x11_pointers_button(&pointers, &event, 5, true));
    event.device = MOUSE;

    event.mask = &both;
    event.values = (const f64[]){60, 1030 - 120};
    x11_pointers_moved(&pointers, &event);
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(0.5f, x);
    expect_float_to_be(0.75f, y);

    // Other windows were scrolled: from there on. What was sent before that is part of it.
    devices_set(5000, 200, true);
    event.mask = &moved;
    event.values = (const f64[]){10, 4000};
    event.serial = 199;
    expect_to_be_true(x11_pointers_moved(&pointers, &event));
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(0.75f, y);
    event.serial = 200;
    event.values = (const f64[]){10, 5120};
    expect_to_be_true(x11_pointers_moved(&pointers, &event));
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(-0.25f, y);

    // A device that nobody knows is a mouse.
    event.device = 77;
    expect_to_be_true(x11_pointers_moved(&pointers, &event));
    expect_to_be_true(x11_pointers_button(&pointers, &event, 1, true));
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(-0.25f, y);
    input_state_destroy(state);
    return true;
}

static u8 test_x11_pen(void) {
    INPUT_STATE* state = x11_begin();
    INPUT_PEN_SAMPLE samples[8];
    const u8 all = 0x1F, pressure = 1 << 2;
    X11_POINTER_EVENT event = event_at(PEN, 10.5, 20.25);
    event.mask = &all;
    event.mask_length = 1;
    event.values = (const f64[]){500, 500, 100, 30, -15};
    expect_to_be_false(x11_pointers_moved(&pointers, &event));
    // Values that didn't change aren't in the event.
    event.mask = &pressure;
    event.values = (const f64[]){600};
    expect_to_be_false(x11_pointers_button(&pointers, &event, 1, true));
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    x11_pointers_button(&pointers, &event, 2, true);
    expect_to_be_true(input_is_button_pressed(BUTTON_RIGHT));
    x11_pointers_button(&pointers, &event, 2, false);
    x11_pointers_button(&pointers, &event, 3, true);
    expect_to_be_false(input_is_button_pressed(BUTTON_RIGHT));
    expect_to_be_true(input_is_button_pressed(BUTTON_MIDDLE));
    x11_pointers_button(&pointers, &event, 3, false);
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_down);
    expect_to_be_true(samples[1].is_down);
    expect_to_be_false(samples[1].is_eraser);
    expect_float_to_be(0.5f, samples[1].pressure);
    expect_float_to_be(10.5f, samples[1].position.x);
    expect_float_to_be(30.0f, samples[1].tilt.x);
    expect_float_to_be(-15.0f, samples[1].tilt.y);

    // Locking the mouse moves the cursor, but not the pen.
    X11_POINTER_EVENT warp = event_at(PEN, 300, 300);
    x11_pointers_warped(&pointers, 101, 300, 300);
    expect_to_be_false(x11_pointers_moved(&pointers, &warp));  // from before it, so really the pen
    expect_should_be(1, input_pen_samples_get(samples, 8));
    warp.serial = 101;
    expect_to_be_true(x11_pointers_moved(&pointers, &warp));
    expect_should_be(0, input_pen_samples_get(samples, 8));
    expect_to_be_false(x11_pointers_moved(&pointers, &warp));  // only once
    expect_should_be(1, input_pen_samples_get(samples, 8));

    // Asking for the devices again doesn't disturb the stroke, unplugging the pen ends it.
    devices_set(0, 100, true);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    expect_should_be(0, input_pen_samples_get(samples, 8));
    devices_set(0, 100, false);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_should_be(1, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_down);

    // The other end.
    devices_set(0, 100, true);
    event.device = ERASER;
    event.values = (const f64[]){250};
    x11_pointers_button(&pointers, &event, 1, true);
    x11_pointers_button(&pointers, &event, 1, false);
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_true(samples[0].is_eraser);
    expect_float_to_be(0.25f, samples[0].pressure);
    expect_to_be_false(samples[1].is_down);
    input_state_destroy(state);
    return true;
}

static u8 test_x11_pen_names(void) {
    static const struct {
        const char* name;
        b8 is_pen, is_eraser;
    } names[] = {
        {"Wacom Intuos Pro M Pen (0x8080a2f3)", true, false}, {"Wacom Intuos Pro M Eraser (0x8080a2f3)", true, true},
        {"Wacom Bamboo Pen & Touch Pen eraser", true, true},  {"Wacom Bamboo Pen & Touch Pen cursor", false, false},
        {"Wacom Bamboo Pen & Touch Pad pad", false, false},   {"xwayland-tablet stylus:14", true, false},
        {"xwayland-tablet eraser:14", true, true},            {"xwayland-tablet cursor:14", false, false},
        {"Eraser Tools Pen", true, false},                    {"", true, false},
    };
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        X11_POINTER_DEVICE device = {.axis_count = 1, .axes = {{.type = X11_AXIS_PRESSURE}}};
        x11_pointers_device_name(&device, names[i].name);
        expect_should_be(names[i].is_pen, device.is_pen);
        expect_should_be(names[i].is_eraser, device.tool.sample.is_eraser);
    }
    // Without pressure it is something else, and some touchscreens have it.
    X11_POINTER_DEVICE mouse = {.axis_count = 1, .axes = {{.type = X11_AXIS_SCROLL_Y}}};
    x11_pointers_device_name(&mouse, "Pen");
    expect_to_be_false(mouse.is_pen);
    X11_POINTER_DEVICE screen = {.is_touchscreen = true, .axis_count = 1, .axes = {{.type = X11_AXIS_PRESSURE}}};
    x11_pointers_device_name(&screen, "Pen");
    expect_to_be_false(screen.is_pen);
    return true;
}

static u8 test_x11_touch(void) {
    INPUT_STATE* state = x11_begin();
    INPUT_TOUCH touch;
    X11_POINTER_EVENT event = event_at(SCREEN, 10.7, 20.2);
    x11_pointers_touch_began(&pointers, &event, 5000);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    // The server's own mouse events for it change nothing.
    event.is_emulated = true;
    expect_to_be_false(x11_pointers_moved(&pointers, &event));
    expect_to_be_false(x11_pointers_button(&pointers, &event, 1, true));
    event.is_emulated = false;
    for (u32 i = 1; i < 12; ++i) x11_pointers_touch_began(&pointers, &event, 5000 + i);
    expect_should_be(INPUT_MAX_TOUCHES, input_get_touch_count());
    event.x = 50;
    x11_pointers_touch_moved(&pointers, &event, 5000);
    x11_pointers_touch_moved(&pointers, &event, 5011);  // one too many
    expect_to_be_true(input_get_touch(0, &touch));
    expect_should_be(0, touch.id);
    expect_should_be(50, touch.x);
    expect_should_be(20, touch.y);
    for (u32 i = 0; i < 12; ++i) x11_pointers_touch_ended(&pointers, 5000 + i);
    expect_should_be(0, input_get_touch_count());
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    // A touchpad's fingers aren't on the screen.
    event.device = MOUSE;
    x11_pointers_touch_began(&pointers, &event, 6000);
    x11_pointers_touch_ended(&pointers, 6000);
    expect_should_be(0, input_get_touch_count());
    input_state_destroy(state);
    return true;
}

static u8 test_x11_pinch(void) {
    INPUT_STATE* state = x11_begin();
    INPUT_TOUCHPAD_PINCH pinch;
    x11_pointers_pinch_began(&pointers);
    x11_pointers_pinch_moved(&pointers, 3, 4, 1.5, 90);
    x11_pointers_pinch_moved(&pointers, 1, 0, 3.0, 0);
    expect_to_be_true(input_get_touchpad_pinch(&pinch));
    expect_to_be_true(pinch.active);
    expect_float_to_be(3.0f, pinch.scale);
    expect_float_to_be(4.0f, pinch.pan.x);
    expect_float_to_be(1.5707963f, pinch.rotation);
    x11_pointers_pinch_ended(&pointers, true);
    expect_to_be_true(input_get_touchpad_pinch(&pinch));
    expect_to_be_true(pinch.ended && pinch.cancelled);
    // The next one starts at 1 again.
    input_update(0);
    x11_pointers_pinch_began(&pointers);
    x11_pointers_pinch_moved(&pointers, 0, 0, 0.5, 0);
    expect_to_be_true(input_get_touchpad_pinch(&pinch));
    expect_float_to_be(0.5f, pinch.scale);
    input_state_destroy(state);
    return true;
}
#endif

void x11_pointer_register_tests(void) {
#if defined(YPLATFORM_LINUX)
    test_manager_register_test(test_x11_scrolling, "X11: fine scrolling, without the wheel's buttons and what other windows got");
    test_manager_register_test(test_x11_pen, "X11: a pen's values become samples, also when it is unplugged");
    test_manager_register_test(test_x11_pen_names, "X11: pens and erasers by their names");
    test_manager_register_test(test_x11_touch, "X11: fingers, without the mouse events made from the first one");
    test_manager_register_test(test_x11_pinch, "X11: touchpad pinches");
#endif
}
