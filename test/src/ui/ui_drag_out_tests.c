#ifdef YUI_YWMAA
#include "ui_drag_out_tests.h"
#include "../expect.h"
#include "../test_manager.h"
#include "ui_test_pointer.h"

#include <core/ymemory.h>
#include <string.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

// ui_drag_out with two windows, which are only contexts here, and a system that says what the test tells it.

#define ITEM_TYPE 7
#define SECOND_WINDOW 5

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    return (Vector2){{{(f32)text->length * 8.0f, 16.0f}}};
}

static struct {
    b8 refuses;
    u32 begun;
    b8 is_dragging;
    UI_HOST_DRAG drag;
    u32 file_count;
    b8 has_text, is_for_own_windows;
} system_fake;

static b8 fake_drag_begin(void* user_data, void (*build)(void* build_data), void* build_data, const UI_HOST_DRAG_CONTENT* content) {
    system_fake.begun++;
    if (system_fake.refuses) return false;
    system_fake.file_count = content->file_count;
    system_fake.has_text = content->text != 0;
    system_fake.is_for_own_windows = content->is_for_own_windows;
    return true;
}
static const UI_HOST_DRAG* fake_drag_get(void* user_data) {
    system_fake.drag.is_here = system_fake.drag.window == *(const u64*)user_data;
    return system_fake.is_dragging ? &system_fake.drag : 0;
}

typedef struct FAKE_WINDOW {
    u64 key;
    UI_WINDOWS windows;
    UI_CONTEXT context;
    // What the last frame said.
    u32 result;
    b8 is_over;
    u64 dropped;
    b8 is_active;
    char label[64];
} FAKE_WINDOW;
static FAKE_WINDOW both[2];
static UI_DRAG_OUT_CONTENT content;

static void begin(b8 has_system) {
    static const char* const files[] = {"/tmp/a very long name that goes on and on, and then some \xD9\x85\xD9\x84\xD9\x81.txt", "/tmp/b.txt"};
    yzero_memory(&system_fake, sizeof(system_fake));
    yzero_memory(both, sizeof(both));
    content = (UI_DRAG_OUT_CONTENT){.files = files, .file_count = 2, .text = "text", .payload_type = ITEM_TYPE, .item_id = 33};
    for (u32 i = 0; i < 2; ++i) {
        both[i].key = i ? SECOND_WINDOW : UI_HOST_WINDOW_MAIN;
        both[i].windows = (UI_WINDOWS){.drag_begin = fake_drag_begin, .drag_get = fake_drag_get, .user_data = &both[i].key};
        ui_context_create(&(UI_CONFIG){.max_boxes = 128, .measure_text = measure_text, .drag_windows = has_system ? &both[i].windows : 0}, &both[i].context);
    }
}

static void end(void) {
    for (u32 i = 0; i < 2; ++i) ui_context_destroy(&both[i].context);
}

// The first window has the source at 0..100, the target below it is in both.
static void frame(f32 x, f32 y, b8 is_down) {
    for (u32 i = 0; i < 2; ++i) {
        FAKE_WINDOW* window = &both[i];
        ui_context_set_current(&window->context);
        test_pointer_set(&(TEST_POINTER){.pointer = {{{x, y}}}, .pointer_present = i == 0, .pointer_down = is_down && i == 0});
        ui_begin_frame(400.0f, 300.0f);
        UI_BOX* column = ui_box_begin("column", 0);
        column->layout.axis = UI_AXIS_Y;
        if (i == 0) {
            UI_BOX* source = ui_box_begin("source", UI_BOX_FLAG_CLICKABLE);
            source->size[UI_AXIS_X] = source->size[UI_AXIS_Y] = UI_FIXED(100.0f);
            window->result = ui_drag_out(source, &content);
            ui_box_end();
        }
        UI_BOX* target = ui_box_begin("target", 0);
        target->size[UI_AXIS_X] = target->size[UI_AXIS_Y] = UI_FIXED(100.0f);
        window->is_over = ui_drop_target_is_over(target, ITEM_TYPE);
        window->dropped = 0;
        ui_drop_target(target, ITEM_TYPE, &window->dropped);
        ui_box_end();
        ui_box_end();
        const UI_DRAG_PAYLOAD* payload = ui_drag_active();
        window->is_active = payload != 0;
        if (payload) memcpy(window->label, payload->preview, sizeof(window->label));
        ui_end_frame();
    }
    ui_context_set_current(&both[0].context);
}

static void pick_up(void) {
    frame(50.0f, 50.0f, false);
    frame(50.0f, 50.0f, true);
    frame(70.0f, 60.0f, true);
}

static void system_says(E_UI_HOST_DRAG_STATE state, u64 window, f32 x, f32 y, b8 is_copied) {
    system_fake.is_dragging = true;
    system_fake.drag = (UI_HOST_DRAG){.state = state, .window = window, .position = {{{x, y}}}, .is_out = true, .is_copied = is_copied};
    frame(70.0f, 60.0f, false);
}

static u32 result_after(void) {
    system_fake.is_dragging = false;
    frame(70.0f, 60.0f, false);
    return both[0].result;
}

static u8 test_other_program(void) {
    begin(true);
    pick_up();
    expect_should_be(1, system_fake.begun);
    expect_should_be(2, system_fake.file_count);
    expect_to_be_true(system_fake.has_text);
    expect_to_be_false(system_fake.is_for_own_windows);  // they get the item
    expect_should_be(UI_DRAG_OUT_ACTIVE, both[0].result);
    system_says(UI_HOST_DRAG_ACTIVE, UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f, false);
    expect_to_be_true(both[1].is_active);
    system_says(UI_HOST_DRAG_DROPPED, UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f, true);
    expect_should_be(UI_DRAG_OUT_ACTIVE, both[0].result);
    ui_context_set_current(&both[0].context);
    expect_float_to_be(0.0f, ui_next_frame_delay());  // so that the program is told
    expect_should_be(UI_DRAG_OUT_COPIED, result_after());
    expect_should_be(0, result_after());
    expect_to_be_false(both[1].is_active);

    // Without an item, the own windows get files.
    content.payload_type = 0;
    pick_up();
    expect_to_be_true(system_fake.is_for_own_windows);
    system_says(UI_HOST_DRAG_ACTIVE, UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f, false);
    system_says(UI_HOST_DRAG_CANCELLED, UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f, false);
    expect_should_be(UI_DRAG_OUT_CANCELLED, result_after());
    // The other program never answered.
    pick_up();
    system_says(UI_HOST_DRAG_DROPPED, UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f, false);
    expect_should_be(UI_DRAG_OUT_DROPPED, result_after());
    end();
    return true;
}

static u8 test_other_window(void) {
    begin(true);
    pick_up();
    system_says(UI_HOST_DRAG_ACTIVE, SECOND_WINDOW, 50.0f, 50.0f, false);
    expect_to_be_true(both[1].is_over);
    expect_to_be_false(both[0].is_over);
    system_says(UI_HOST_DRAG_DROPPED, SECOND_WINDOW, 50.0f, 50.0f, false);
    expect_should_be(33, both[1].dropped);
    expect_should_be(0, both[0].dropped);
    expect_should_be(UI_DRAG_OUT_DROPPED, result_after());
    expect_should_be(0, both[1].dropped);

    // In the first window, below the source.
    pick_up();
    system_says(UI_HOST_DRAG_DROPPED, UI_HOST_WINDOW_MAIN, 50.0f, 150.0f, false);
    expect_should_be(33, both[0].dropped);
    expect_should_be(0, both[1].dropped);
    expect_should_be(UI_DRAG_OUT_DROPPED, result_after());

    // Beside everything that takes it.
    pick_up();
    system_says(UI_HOST_DRAG_DROPPED, SECOND_WINDOW, 350.0f, 250.0f, false);
    expect_should_be(0, both[1].dropped);
    expect_should_be(UI_DRAG_OUT_CANCELLED, result_after());
    end();
    return true;
}

static void inside(void) {
    pick_up();
    frame(50.0f, 150.0f, true);
}

// Where the system can't, or refuses: then it is an ordinary drag inside the window.
static u8 test_only_inside(void) {
    for (u32 i = 0; i < 2; ++i) {
        begin(i == 1);
        system_fake.refuses = true;
        inside();
        expect_should_be(i, system_fake.begun);
        expect_should_be(UI_DRAG_OUT_ACTIVE, both[0].result);
        expect_to_be_true(both[0].is_over);
        expect_to_be_false(both[1].is_active);
        frame(50.0f, 150.0f, false);
        expect_should_be(33, both[0].dropped);
        frame(50.0f, 150.0f, false);
        expect_should_be(UI_DRAG_OUT_DROPPED, both[0].result);
        frame(50.0f, 150.0f, false);
        expect_should_be(0, both[0].result);

        inside();
        frame(350.0f, 250.0f, false);
        frame(350.0f, 250.0f, false);
        expect_should_be(UI_DRAG_OUT_CANCELLED, both[0].result);
        inside();
        ui_pointer_cancel();
        frame(50.0f, 150.0f, true);
        frame(50.0f, 150.0f, false);
        expect_should_be(UI_DRAG_OUT_CANCELLED, both[0].result);
        end();
    }
    return true;
}

// It says yes and then never begins, as a Wayland compositor may.
static u8 test_never_begun(void) {
    begin(true);
    pick_up();
    frame(90.0f, 60.0f, true);
    expect_should_be(UI_DRAG_OUT_ACTIVE, both[0].result);
    expect_should_be(1, system_fake.begun);
    frame(90.0f, 60.0f, false);
    expect_should_be(UI_DRAG_OUT_CANCELLED, both[0].result);
    // The next one works.
    pick_up();
    expect_should_be(2, system_fake.begun);
    end();
    return true;
}

static u8 test_label(void) {
    begin(true);
    pick_up();
    system_says(UI_HOST_DRAG_ACTIVE, UI_HOST_WINDOW_MAIN, 0.0f, 0.0f, false);
    // Cut between two letters, never inside of one.
    const char* label = both[0].label;
    const u32 length = (u32)strlen(label);
    expect_to_be_true(strncmp(label, "a very long name", 16) == 0);
    expect_to_be_true(length < 64 && length > 55);
    expect_should_be(0, strcmp("\xE2\x80\xA6 +1", label + length - 6));
    expect_to_be_true(((u8)label[length - 7] & 0xC0) != 0xC0);
    end();
    return true;
}

void ui_drag_out_register_tests(void) {
    test_manager_register_test(test_other_program, "UI dragging out: to another program, and how it ended");
    test_manager_register_test(test_other_window, "UI dragging out: the program's own windows get the item");
    test_manager_register_test(test_only_inside, "UI dragging out: inside the window where the system can't do it");
    test_manager_register_test(test_never_begun, "UI dragging out: a drag that the system never begins");
    test_manager_register_test(test_label, "UI dragging out: long names are cut between letters");
}
#endif
