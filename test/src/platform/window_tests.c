#include "window_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/ymemory.h>
#include <input/input.h>
#include <input/keymap.h>
#include <platform/platform_file_drop.h>
#include <string.h>
#include <platform/platform_pen.h>
#include <platform/platform_pinch.h>
#include <platform/platform_touch.h>
#include <platform/platform_window.h>

//START A window system that only counts
static struct {
    u32 open_count;
    b8 refuses;
    PLATFORM_WINDOW_CONFIG config;
    i32 width, height;
    u32 frame_requests, frame_cancels;
    b8 is_silent;  // doesn't tell when a picture was shown
    u32 last_closed;
    u32 moved, edges, drags;
} fake;

static b8 fake_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) {
    if (fake.refuses) return false;
    fake.config = *config;
    fake.open_count++;
    return true;
}
static void fake_close(u32 index) {
    fake.open_count--;
    fake.last_closed = index;
}
static void fake_title_set(u32 index, const char* title) {}
static b8 fake_size_set(u32 index, i32 width, i32 height) {
    fake.width = width;
    fake.height = height;
    return true;
}
static b8 fake_position_set(u32 index, i32 x, i32 y) {
    return false;
}
static void fake_handle_info_get(u32 index, u64* out_size, void* memory) {
    *out_size = sizeof(u32);
    if (memory) *(u32*)memory = 100 + index;
}
static b8 fake_frame_request(u32 index) {
    fake.frame_requests++;
    return !fake.is_silent;
}
static void fake_frame_cancel(u32 index) {
    fake.frame_cancels++;
}
static b8 fake_move_begin(u32 index) {
    fake.moved = index;
    return true;
}
static b8 fake_resize_begin(u32 index, u32 edges) {
    fake.edges = edges;
    return true;
}
static b8 fake_drag_begin(const PLATFORM_DRAG_PICTURE* picture) {
    fake.drags++;
    return true;
}
static const PLATFORM_WINDOW_BACKEND fake_backend = {fake_open, fake_close, fake_title_set, fake_size_set, fake_position_set, 0,
                                                     fake_handle_info_get, fake_frame_request, fake_frame_cancel, fake_move_begin, fake_resize_begin, fake_drag_begin, fake_drag_begin};
//END A window system that only counts

static struct {
    u32 requested, closed, resized, main_resized, dragged;
    PLATFORM_WINDOW window;
    u16 width, height;
    f32 scale;
    b8 was_open;
    enum { LET_CLOSE, KEEP_OPEN, CLOSE_IT, REPLACE_IT } on_request;
    PLATFORM_WINDOW replacement;
} seen;

static b8 on_window(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    if (code == EVENT_CODE_RESIZED) {
        seen.main_resized++;
        return false;
    }
    if (code == EVENT_CODE_WINDOW_DRAG) {
        seen.dragged++;
        return false;
    }
    seen.window = (PLATFORM_WINDOW){context.data.u32[0], context.data.u32[1]};
    seen.was_open = platform_window_is_open(seen.window);
    if (code == EVENT_CODE_WINDOW_CLOSED) seen.closed++;
    if (code == EVENT_CODE_WINDOW_RESIZED) {
        seen.resized++;
        seen.width = context.data.u16[4];
        seen.height = context.data.u16[5];
        seen.scale = context.data.f32[3];
    }
    if (code != EVENT_CODE_WINDOW_CLOSE_REQUESTED) return false;
    seen.requested++;
    if (seen.on_request == CLOSE_IT || seen.on_request == REPLACE_IT) platform_window_close(seen.window);
    if (seen.on_request == REPLACE_IT) platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &seen.replacement);
    return seen.on_request == KEEP_OPEN;
}

static const u16 codes[] = {EVENT_CODE_RESIZED, EVENT_CODE_WINDOW_CLOSE_REQUESTED, EVENT_CODE_WINDOW_CLOSED, EVENT_CODE_WINDOW_RESIZED, EVENT_CODE_WINDOW_DRAG};
static void* events;
static u64 events_size;

static void windows_begin(const PLATFORM_WINDOW_BACKEND* backend) {
    yzero_memory(&fake, sizeof(fake));
    yzero_memory(&seen, sizeof(seen));
    event_system_init(&events_size, 0, 0);
    events = yallocate_aligned(events_size, 16, MEMORY_TAG_ENGINE);
    yzero_memory(events, events_size);
    event_system_init(&events_size, events, 0);
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_register(codes[i], 0, on_window);
    platform_windows_start(backend);
}

static void windows_end(void) {
    platform_windows_stop();
    event_system_shutdown(events);
    yfree(events);
}

static u8 test_handles(void) {
    windows_begin(&fake_backend);
    const PLATFORM_WINDOW_CONFIG config = {.title = "A", .width = 300, .height = 200};
    PLATFORM_WINDOW first, second;
    PLATFORM_WINDOW_INFO info;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_window_open(&config, &first));
    expect_to_be_true(platform_window_is_open(first));
    expect_to_be_false(platform_window_equal(first, platform_window_main_get()));

    expect_to_be_true(platform_window_close(first));
    expect_should_be(1, seen.closed);
    expect_to_be_true(platform_window_equal(seen.window, first));
    expect_to_be_false(seen.was_open);
    expect_should_be(0, fake.open_count);

    // Its place goes to another one, which the old handle must not reach.
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_window_open(&config, &second));
    expect_should_be(first.index, second.index);
    expect_to_be_false(platform_window_is_open(first));
    expect_to_be_false(platform_window_close(first));
    expect_to_be_false(platform_window_info_get(first, &info));
    expect_should_be(0, info.width);
    expect_to_be_false(platform_window_title_set(first, "B"));
    expect_to_be_false(platform_window_size_set(first, 10, 10));
    expect_to_be_false(platform_window_position_set(first, 0, 0));
    expect_to_be_true(platform_window_is_open(second));
    expect_should_be(1, fake.open_count);

    expect_to_be_false(platform_window_is_open(PLATFORM_WINDOW_NONE));
    expect_to_be_false(platform_window_is_open((PLATFORM_WINDOW){PLATFORM_WINDOWS_MAX, 1}));

    // The program ends: closed without events. Handles stay stale when it starts again.
    const PLATFORM_WINDOW main_window = platform_window_main_get();
    platform_windows_stop();
    expect_should_be(0, fake.open_count);
    expect_should_be(1, seen.closed);
    expect_to_be_false(platform_window_is_open(second));
    expect_to_be_true(platform_window_equal(platform_window_main_get(), PLATFORM_WINDOW_NONE));
    platform_windows_start(&fake_backend);
    expect_to_be_false(platform_window_is_open(main_window));
    windows_end();
    return true;
}

static u8 test_failures(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW windows[PLATFORM_WINDOWS_MAX];
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX; ++i) {
        expect_should_be(PLATFORM_ERROR_SUCCESS, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &windows[i]));
    }
    expect_should_be(PLATFORM_ERROR_LIMIT_REACHED, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &windows[0]));
    expect_to_be_true(platform_window_equal(windows[0], PLATFORM_WINDOW_NONE));
    expect_to_be_true(platform_window_close(windows[7]));
    fake.refuses = true;
    expect_should_be(PLATFORM_ERROR_UNKNOWN, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &windows[7]));
    expect_to_be_true(platform_window_equal(windows[7], PLATFORM_WINDOW_NONE));
    fake.refuses = false;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &windows[7]));
    windows_end();
    expect_should_be(0, fake.open_count);

    // A platform with one window.
    windows_begin(0);
    PLATFORM_WINDOW window;
    PLATFORM_WINDOW_INFO info;
    expect_to_be_false(platform_windows_supported());
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window));
    const PLATFORM_WINDOW main_window = platform_window_main_get();
    platform_window_resized(0, 800, 600, 2.0f);
    expect_to_be_true(platform_window_info_get(main_window, &info));
    expect_should_be(800, info.width);
    expect_float_to_be(2.0f, info.scale);
    expect_to_be_false(platform_window_title_set(main_window, "A"));
    expect_to_be_false(platform_window_size_set(main_window, 100, 100));
    windows_end();

    // Without a window system.
    expect_to_be_false(platform_windows_supported());
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window));
    expect_to_be_true(platform_window_equal(platform_window_main_get(), PLATFORM_WINDOW_NONE));
    return true;
}

static u8 test_closing(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window);

    seen.on_request = KEEP_OPEN;
    expect_to_be_false(platform_window_close_requested(window.index));
    expect_should_be(1, seen.requested);
    expect_to_be_true(platform_window_is_open(window));
    expect_to_be_false(platform_window_close_requested(0));
    expect_to_be_true(platform_window_equal(seen.window, platform_window_main_get()));

    seen.on_request = LET_CLOSE;
    expect_to_be_false(platform_window_close_requested(window.index));
    expect_to_be_false(platform_window_is_open(window));
    expect_should_be(1, seen.closed);
    expect_to_be_true(platform_window_close_requested(0));  // the program ends
    expect_to_be_true(platform_window_is_open(platform_window_main_get()));

    // A listener that closes it itself doesn't close it twice, or the one that took its place.
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window);
    seen.on_request = CLOSE_IT;
    expect_to_be_false(platform_window_close_requested(window.index));
    expect_should_be(2, seen.closed);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window);
    seen.on_request = REPLACE_IT;
    expect_to_be_false(platform_window_close_requested(window.index));
    expect_should_be(3, seen.closed);
    expect_should_be(window.index, seen.replacement.index);
    expect_to_be_true(platform_window_is_open(seen.replacement));

    expect_to_be_false(platform_window_close(platform_window_main_get()));
    expect_should_be(3, seen.closed);
    windows_end();
    return true;
}

static u8 test_sizes(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    PLATFORM_WINDOW_INFO info;
    platform_window_resized(0, 1200, 900, 1.5f);
    expect_should_be(1, seen.main_resized);
    expect_should_be(1, seen.resized);
    // The renderers count on this one also when nothing changed.
    platform_window_resized(0, 1200, 900, 1.5f);
    expect_should_be(2, seen.main_resized);
    expect_should_be(1, seen.resized);

    // It starts with the main window's scale.
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200, .min_width = 400}, &window);
    expect_should_be(400, fake.config.width);
    expect_to_be_true(platform_window_info_get(window, &info));
    expect_should_be(600, info.width);
    expect_should_be(300, info.height);
    expect_float_to_be(1.5f, info.scale);
    platform_window_resized(window.index, 600, 300, 1.5f);
    expect_should_be(1, seen.resized);

    // Moved to another screen.
    platform_window_resized(window.index, 400, 200, 1.0f);
    expect_should_be(2, seen.resized);
    expect_should_be(2, seen.main_resized);
    expect_to_be_true(platform_window_equal(seen.window, window));
    expect_should_be(400, seen.width);
    expect_should_be(200, seen.height);
    expect_float_to_be(1.0f, seen.scale);
    platform_window_info_get(platform_window_main_get(), &info);
    expect_float_to_be(1.5f, info.scale);

    expect_to_be_true(platform_window_size_set(window, 100, 250));
    expect_should_be(400, fake.width);
    expect_should_be(250, fake.height);
    expect_to_be_false(platform_window_size_set(window, 0, 250));

    platform_window_focus_changed(window.index, true);
    platform_window_info_get(window, &info);
    expect_to_be_true(info.has_focus);
    windows_end();
    return true;
}

//START Input
static struct {
    u32 main_events;
    PLATFORM_WINDOW window;
    u32 presses, releases, chars, cancels, drops, mouse_moves;
    b8 right_state;
    b8 closes;  // the window, from inside its own event
} heard;

static b8 on_main_input(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    heard.main_events++;
    return false;
}

static b8 on_window_input(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    const WINDOW_INPUT_EVENT* event = (const WINDOW_INPUT_EVENT*)context.data.u64[0];
    heard.window = event->window;
    heard.right_state = input_state_get_current() == platform_window_input_get(event->window);
    if (event->code == EVENT_CODE_KEY_PRESSED || event->code == EVENT_CODE_BUTTON_PRESSED) heard.presses++;
    if (event->code == EVENT_CODE_KEY_RELEASED || event->code == EVENT_CODE_BUTTON_RELEASED) heard.releases++;
    if (event->code == EVENT_CODE_KEY_CHAR) heard.chars++;
    if (event->code == EVENT_CODE_INPUT_CANCELLED) heard.cancels++;
    if (event->code == EVENT_CODE_MOUSE_MOVED) heard.mouse_moves++;
    if (event->code == EVENT_CODE_FILES_DROPPED) heard.drops += event->data.data.u32[2];
    if (heard.closes && event->code == EVENT_CODE_KEY_PRESSED) platform_window_close(event->window);
    return false;
}

static void* input_memory;

static void input_windows_begin(PLATFORM_WINDOW* first, PLATFORM_WINDOW* second) {
    u64 size = 0;
    yzero_memory(&heard, sizeof(heard));
    input_system_init(&size, 0, 0);
    input_memory = yallocate_aligned(size, 16, MEMORY_TAG_ENGINE);
    input_system_init(&size, input_memory, 0);
    windows_begin(&fake_backend);
    static const u16 input_codes[] = {EVENT_CODE_KEY_PRESSED, EVENT_CODE_KEY_RELEASED, EVENT_CODE_KEY_CHAR, EVENT_CODE_BUTTON_PRESSED,
                                      EVENT_CODE_BUTTON_RELEASED, EVENT_CODE_MOUSE_MOVED, EVENT_CODE_INPUT_CANCELLED, EVENT_CODE_FILES_DROPPED,
                                      EVENT_CODE_FILES_DRAGGED, EVENT_CODE_TOUCH_PRESSED, EVENT_CODE_TOUCH_RELEASED};
    for (u32 i = 0; i < sizeof(input_codes) / sizeof(input_codes[0]); ++i) event_register(input_codes[i], 0, on_main_input);
    event_register(EVENT_CODE_WINDOW_INPUT, 0, on_window_input);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, first);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, second);
}

static void input_windows_end(void) {
    input_state_set_current(0);
    windows_end();
    input_system_shutdown(input_memory);
    yfree(input_memory);
}

static u8 test_input_apart(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    expect_to_be_true(platform_window_input_use(a.index));
    expect_to_be_false(input_has_focus());
    input_process_focus_gained();
    input_process_key(KEY_W, true);
    input_process_char('w');
    input_process_mouse_move(30, 40);
    input_process_button(BUTTON_LEFT, true);
    expect_should_be(0, heard.main_events);
    expect_should_be(2, heard.presses);
    expect_should_be(1, heard.chars);
    expect_to_be_true(platform_window_equal(heard.window, a));
    expect_to_be_true(heard.right_state);

    i32 x, y;
    input_get_mouse_position(&x, &y);
    expect_should_be(30, x);
    // Neither the main window nor the other one knows of it.
    input_state_set_current(0);
    expect_to_be_true(input_state_get_current() == platform_window_input_get(platform_window_main_get()));
    expect_to_be_false(input_is_key_pressed(KEY_W));
    input_get_mouse_position(&x, &y);
    expect_should_be(0, x);
    input_state_set_current(platform_window_input_get(b));
    expect_to_be_false(input_is_key_pressed(KEY_W));

    // All are updated together with the main one.
    input_state_set_current(platform_window_input_get(a));
    expect_to_be_true(input_is_key_just_pressed(KEY_W));
    input_state_set_current(0);
    input_update(0);
    input_state_set_current(platform_window_input_get(a));
    expect_to_be_false(input_is_key_just_pressed(KEY_W));
    expect_to_be_true(input_is_key_pressed(KEY_W));

    // The focus moves on while both are held.
    input_process_focus_lost();
    expect_should_be(1, heard.cancels);
    expect_should_be(2, heard.releases);
    expect_to_be_false(input_is_key_pressed(KEY_W));
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));

    // The main window's own events stay as they are.
    input_state_set_current(0);
    const u32 presses = heard.presses;
    input_process_key(KEY_W, true);
    expect_should_be(1, heard.main_events);
    expect_should_be(presses, heard.presses);
    input_windows_end();
    return true;
}

static u8 test_mouse_back(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    input_process_mouse_move(30, 40);
    input_process_mouse_move(30, 40);
    expect_should_be(1, heard.main_events);
    platform_window_input_use(a.index);
    input_process_mouse_move(5, 6);
    expect_should_be(1, heard.mouse_moves);
    // Back to where it left the main window: that is news, too.
    input_state_set_current(0);
    input_process_mouse_move(30, 40);
    input_process_mouse_move(30, 40);
    expect_should_be(2, heard.main_events);
    platform_window_input_use(a.index);
    input_process_mouse_move(5, 6);
    expect_should_be(2, heard.mouse_moves);
    input_windows_end();
    return true;
}

static u8 test_input_closing(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    // A window that closes from its own key, as with Escape: the state is still in use then.
    heard.closes = true;
    platform_window_input_use(a.index);
    INPUT_STATE* state = input_state_get_current();
    input_process_key(KEY_ESCAPE, true);
    input_process_char('x');
    input_process_key(KEY_ESCAPE, false);
    expect_to_be_false(platform_window_is_open(a));
    expect_should_be(0, heard.chars);
    expect_should_be(0, heard.releases);
    expect_should_be(0, heard.main_events);
    expect_should_be(INVALID_ID, platform_window_input_index());
    expect_to_be_true(platform_window_input_get(a) == 0);
    expect_to_be_false(platform_window_input_use(a.index));
    expect_to_be_false(platform_window_input_use(INVALID_ID));

    // A new one in its place starts afresh, before and after the old state is freed.
    PLATFORM_WINDOW c;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &c);
    expect_should_be(a.index, c.index);
    expect_to_be_false(platform_window_input_get(c) == state);
    input_state_set_current(0);
    input_frame_begin(0);
    input_state_set_current(platform_window_input_get(c));
    expect_to_be_false(input_is_key_pressed(KEY_ESCAPE));
    expect_should_be(c.index, platform_window_input_index());

    // Nobody else may free it.
    input_state_destroy(platform_window_input_get(c));
    input_process_mouse_move(5, 6);
    expect_should_be(1, heard.mouse_moves);
    input_windows_end();
    return true;
}

static u8 test_input_pinch(void) {
    // Where the system never says that a pinch ended: it does in the window where it was.
    PLATFORM_WINDOW a, b;
    INPUT_TOUCHPAD_PINCH pinch;
    input_windows_begin(&a, &b);
    platform_window_input_use(a.index);
    platform_pinch_zoomed(1.5f);
    expect_to_be_true(input_get_touchpad_pinch(&pinch));
    platform_window_input_use(b.index);
    expect_to_be_false(input_get_touchpad_pinch(&pinch));
    platform_pinch_zoomed(1.5f);
    expect_to_be_true(platform_window_input_index() == b.index);
    expect_to_be_true(input_get_touchpad_pinch(&pinch) && pinch.active);
    platform_window_input_use(a.index);
    input_get_touchpad_pinch(&pinch);
    expect_to_be_false(pinch.active);
    input_state_set_current(0);
    platform_sleep((u64)(PLATFORM_PINCH_END_SECONDS * 1000.0) + 20);
    platform_pinch_update();
    expect_should_be(0, platform_window_input_index());
    platform_window_input_use(b.index);
    input_get_touchpad_pinch(&pinch);
    expect_to_be_false(pinch.active);
    // A window that closes takes it along.
    platform_pinch_zoomed(1.5f);
    platform_window_close(b);
    platform_window_input_use(a.index);
    platform_pinch_zoomed(1.5f);
    expect_to_be_true(platform_window_input_index() == a.index);
    input_get_touchpad_pinch(&pinch);
    expect_to_be_true(pinch.active);
    platform_window_close(a);
    input_state_set_current(0);
    platform_sleep((u64)(PLATFORM_PINCH_END_SECONDS * 1000.0) + 20);
    platform_pinch_update();
    expect_should_be(0, platform_window_input_index());
    expect_should_be(0, heard.main_events);
    input_windows_end();
    return true;
}

static u32 shared_runs, main_runs, own_runs, hold_runs;
static void on_binding(E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type, KEYMAP_MODIFIER modifiers, void* user_data) {
    ++*(u32*)user_data;
}

static u8 test_input_shortcuts(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    shared_runs = main_runs = own_runs = hold_runs = 0;
    KEYMAP main_map = keymap_create(), shared = keymap_create(), modal = keymap_create(), own = keymap_create();
    keymap_binding_add(&main_map, KEY_W, KEYMAP_BIND_TYPE_PRESS, 0, &main_runs, on_binding);
    shared.in_all_windows = true;
    keymap_binding_add(&shared, KEY_S, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_CONTROL_BIT, &shared_runs, on_binding);
    keymap_binding_add(&shared, KEY_H, KEYMAP_BIND_TYPE_HOLD, 0, &hold_runs, on_binding);
    modal.overrides_all = true;
    keymap_binding_add(&own, KEY_S, KEYMAP_BIND_TYPE_UNSET, 0, 0, 0);
    keymap_binding_add(&own, KEY_X, KEYMAP_BIND_TYPE_PRESS, 0, &own_runs, on_binding);
    input_keymap_push(&main_map);
    input_keymap_push(&shared);
    input_keymap_push(&modal);  // open in the main window only

    platform_window_input_use(a.index);
    input_process_key(KEY_W, true);
    expect_should_be(0, main_runs);
    input_process_key(KEY_S, true);
    expect_should_be(0, shared_runs);
    input_process_key(KEY_S, false);
    input_process_key(KEY_LCONTROL, true);
    input_process_key(KEY_S, true);
    expect_should_be(1, shared_runs);
    input_process_key(KEY_S, false);

    // Held, it needs frames, though nothing arrives.
    input_process_key(KEY_LCONTROL, false);
    input_process_key(KEY_H, true);
    input_state_set_current(0);
    input_update(0);
    expect_should_be(0, hold_runs);
    expect_to_be_true(input_needs_frame());
    input_update(0);
    expect_should_be(1, hold_runs);
    expect_to_be_true(input_state_get_current() == platform_window_input_get(platform_window_main_get()));

    // Its own come first, and nobody else has them.
    platform_window_input_use(a.index);
    input_process_key(KEY_H, false);
    input_keymap_push(&own);
    input_process_key(KEY_LCONTROL, true);
    input_process_key(KEY_S, true);
    expect_should_be(1, shared_runs);
    input_process_key(KEY_X, true);
    expect_should_be(1, own_runs);
    platform_window_input_use(b.index);
    input_process_key(KEY_X, true);
    expect_should_be(1, own_runs);
    // Typing in this window suspends the shared ones, too.
    input_process_key(KEY_LCONTROL, true);
    input_keymaps_suspend(true);
    input_process_key(KEY_S, true);
    expect_should_be(1, shared_runs);

    // The main window has the modal one on top.
    input_state_set_current(0);
    input_process_key(KEY_W, true);
    expect_should_be(0, main_runs);
    input_windows_end();
    keymap_clear(&main_map);
    keymap_clear(&shared);
    keymap_clear(&own);
    return true;
}

static u8 test_input_pointers(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    // A finger in each: each is the mouse of its own window.
    platform_window_input_use(a.index);
    platform_touch_pressed(1, 10, 10);
    platform_window_input_use(b.index);
    platform_touch_pressed(2, 20, 20);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_window_input_use(a.index);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_released(1);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    platform_window_input_use(b.index);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_cancelled(2);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));

    // A pen that is lost ends its stroke where it was, whatever is current.
    const INPUT_PEN_SAMPLE down = {.position = {{{5.0f, 5.0f}}}, .pressure = 1.0f, .is_down = true};
    platform_window_input_use(a.index);
    platform_pen_sample(&down);
    input_state_set_current(0);
    platform_pen_cancelled();
    expect_to_be_true(platform_window_input_index() == 0);
    platform_window_input_use(a.index);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    // And one whose window closed doesn't block the next.
    platform_pen_sample(&down);
    platform_window_close(a);
    input_state_set_current(0);
    platform_pen_cancelled();
    expect_to_be_false(platform_touch_mouse_is_taken());
    expect_should_be(0, heard.main_events);
    platform_window_input_use(b.index);
    platform_touch_pressed(3, 1, 1);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_released(3);

    // Files belong to the window they are dropped on.
    platform_files_dragged(7.0f, 8.0f);
    f32 x = 0.0f;
    expect_to_be_true(platform_file_drag_get(&x, 0));
    input_state_set_current(0);
    expect_to_be_false(platform_file_drag_get(0, 0));
    platform_window_input_use(b.index);
    platform_files_drop_begin();
    platform_files_drop_add("/a", 2);
    platform_files_drop_finish(7.0f, 8.0f);
    expect_should_be(1, heard.drops);
    expect_should_be(1, platform_dropped_file_count());
    input_state_set_current(0);
    expect_should_be(0, platform_dropped_file_count());
    expect_should_be(0, heard.main_events);
    platform_files_drop_begin();
    input_windows_end();
    return true;
}
//END Input

//START Drawing
static u8 test_drawing_waits(void) {
    windows_begin(&fake_backend);
    const PLATFORM_WINDOW main_window = platform_window_main_get();
    platform_window_resized(0, 800, 600, 1.0f);
    expect_should_be(1, platform_windows_open_count());
    // Alone, the main window is always drawn, and the system isn't asked.
    platform_window_present_begin(main_window);
    platform_window_hidden_set(0, true);
    expect_should_be(0, fake.frame_requests);
    expect_to_be_true(platform_window_can_draw(main_window));

    PLATFORM_WINDOW other;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &other);
    expect_should_be(2, platform_windows_open_count());
    expect_to_be_false(platform_window_can_draw(main_window));
    platform_window_hidden_set(0, false);
    expect_to_be_true(platform_window_can_draw(main_window));

    // Until the system has shown a picture, it wants no other one.
    expect_to_be_true(platform_window_can_draw(other));
    platform_window_present_begin(other);
    expect_to_be_false(platform_window_can_draw(other));
    expect_to_be_true(platform_window_can_draw(main_window));
    const u32 shown = platform_windows_shown_count();
    platform_window_frame_shown(other.index);
    expect_to_be_true(platform_windows_shown_count() != shown);
    expect_to_be_true(platform_window_can_draw(other));

    // One that never got there isn't waited for.
    platform_window_present_begin(other);
    platform_window_present_failed(other);
    expect_should_be(1, fake.frame_cancels);
    expect_to_be_true(platform_window_can_draw(other));
    fake.is_silent = true;
    platform_window_present_begin(other);
    expect_to_be_true(platform_window_can_draw(other));

    const u32 lost = platform_window_lost_count(other.index), main_lost = platform_window_lost_count(0);
    platform_window_picture_lost(other.index);
    expect_to_be_true(platform_window_lost_count(other.index) != lost);
    expect_should_be(main_lost, platform_window_lost_count(0));
    platform_window_resized(other.index, 0, 0, 1.0f);
    expect_to_be_false(platform_window_can_draw(other));
    platform_window_resized(other.index, 300, 200, 1.0f);
    expect_to_be_true(platform_window_can_draw(other));
    platform_window_close(other);
    expect_to_be_false(platform_window_can_draw(other));
    platform_window_hidden_set(0, true);
    expect_to_be_true(platform_window_can_draw(main_window));
    windows_end();
    return true;
}

static u8 test_drawing_new_window(void) {
    // Whoever gets the place of a window doesn't inherit that it waited.
    windows_begin(&fake_backend);
    PLATFORM_WINDOW first, second;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &first);
    platform_window_present_begin(first);
    platform_window_hidden_set(first.index, true);
    platform_window_close(first);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &second);
    expect_should_be(first.index, second.index);
    expect_to_be_true(platform_window_can_draw(second));

    u32 width = 1, height = 1, handle = 0;
    u64 size = 0;
    expect_to_be_true(platform_window_size_get(second, &width, &height));
    expect_should_be(300, width);
    expect_should_be(200, height);
    expect_to_be_false(platform_window_size_get(first, &width, &height));
    expect_should_be(0, width);
    expect_to_be_true(platform_window_handle_info_get(second, &size, 0));
    expect_should_be(sizeof(u32), size);
    expect_to_be_true(platform_window_handle_info_get(second, &size, &handle));
    expect_should_be(100 + second.index, handle);
    expect_to_be_false(platform_window_handle_info_get(first, &size, 0));
    expect_should_be(0, size);
    windows_end();
    return true;
}

static struct {
    u32 count;
    u32 open_count;  // of the system's windows then
    PLATFORM_WINDOW window;
} released;

static void on_release(PLATFORM_WINDOW window) {
    released.count++;
    released.open_count = fake.open_count;
    released.window = window;
}

static u8 test_drawing_released(void) {
    windows_begin(&fake_backend);
    yzero_memory(&released, sizeof(released));
    platform_windows_release_set(on_release);
    PLATFORM_WINDOW first, second, third;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &first);
    platform_window_close(first);
    expect_should_be(1, released.count);
    expect_should_be(1, released.open_count);  // before the system's window went away
    expect_should_be(0, fake.open_count);
    expect_to_be_true(platform_window_equal(released.window, first));

    // In the middle of a frame the system's window stays, and nobody else gets its place.
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &first);
    platform_windows_hold(true);
    expect_to_be_true(platform_window_close(first));
    expect_should_be(2, seen.closed);
    expect_to_be_false(platform_window_is_open(first));
    expect_to_be_false(platform_window_close(first));
    expect_should_be(1, released.count);
    expect_should_be(1, fake.open_count);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &second);
    expect_to_be_true(second.index != first.index);
    platform_windows_hold(false);
    expect_should_be(2, released.count);
    expect_to_be_true(platform_window_equal(released.window, first));
    expect_should_be(first.index, fake.last_closed);
    expect_should_be(1, fake.open_count);
    platform_windows_hold(true);
    platform_windows_hold(false);
    expect_should_be(2, released.count);
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &third);
    expect_should_be(first.index, third.index);

    // The program ends in the middle of one.
    platform_windows_hold(true);
    platform_window_close(third);
    platform_windows_stop();
    expect_should_be(4, released.count);
    expect_should_be(0, fake.open_count);
    platform_windows_release_set(0);
    windows_end();
    return true;
}
//END Drawing

static struct {
    u32 runs;
    PLATFORM_WINDOW other;
    b8 was_main;
} looped;

static void on_frame(void) {
    looped.runs++;
    looped.was_main = platform_window_input_index() == 0;
    platform_windows_frame_run();  // not a frame in a frame
    platform_window_input_use(looped.other.index);
}

static u8 test_system_loop(void) {
    PLATFORM_WINDOW a, b;
    input_windows_begin(&a, &b);
    yzero_memory(&looped, sizeof(looped));
    looped.other = b;
    platform_windows_frame_run();  // nobody draws yet
    platform_windows_frame_set(on_frame);
    platform_windows_frame_run();
    platform_windows_frame_run();
    expect_should_be(2, looped.runs);
    expect_to_be_true(looped.was_main);
    expect_should_be(0, platform_window_input_index());
    platform_windows_frame_set(0);
    platform_windows_frame_run();
    expect_should_be(2, looped.runs);
    input_windows_end();
    return true;
}

static u8 placed_at(i32 x, i32 y, i32 width, i32 expected_x, i32 expected_y) {
    // A second screen to the right of the first, with a bar of the system at its top.
    platform_window_place(&x, &y, width, 30, 1920, 40, 3840, 1080);
    expect_should_be(expected_x, x);
    expect_should_be(expected_y, y);
    return true;
}

static u8 test_placing(void) {
    return placed_at(2000, 100, 600, 2000, 100) == true &&
           placed_at(1900, 100, 600, 1900, 100) == true &&   // partly beside it
           placed_at(3700, 1040, 600, 3700, 1040) == true && // mostly below it
           placed_at(-900, 100, 600, 1416, 100) == true &&   // a screen that is gone
           placed_at(9000, 2000, 600, 3744, 1050) == true &&
           placed_at(2000, 5, 600, 2000, 40) == true &&      // the title bar under the system's
           placed_at(100, 100, 50, 1920, 100) == true;       // one that is smaller than what is needed to grab it
}

//START Title bars and dragging
static u8 test_moving(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    PLATFORM_WINDOW_INFO info;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &window);
    expect_to_be_true(platform_window_move_begin(window));
    expect_should_be(window.index, fake.moved);
    expect_to_be_true(platform_window_resize_begin(window, PLATFORM_WINDOW_EDGE_TOP | PLATFORM_WINDOW_EDGE_LEFT));
    expect_should_be(PLATFORM_WINDOW_EDGE_TOP | PLATFORM_WINDOW_EDGE_LEFT, fake.edges);
    expect_to_be_false(platform_window_resize_begin(window, 0));
    expect_to_be_false(platform_window_resize_begin(window, PLATFORM_WINDOW_EDGE_LEFT | PLATFORM_WINDOW_EDGE_RIGHT));

    // The system stops drawing a title bar: that is told once, like a new size.
    const u32 resized = seen.resized;
    platform_window_frame_changed(window.index, true, false);
    platform_window_frame_changed(window.index, true, false);
    expect_should_be(resized + 1, seen.resized);
    platform_window_info_get(window, &info);
    expect_to_be_true(info.needs_title_bar);
    expect_to_be_false(info.is_maximized);

    platform_window_close(window);
    expect_to_be_false(platform_window_move_begin(window));
    expect_to_be_false(platform_window_resize_begin(window, PLATFORM_WINDOW_EDGE_TOP));
    windows_end();
    return true;
}

static u8 test_dragging(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &window);
    expect_should_be(PLATFORM_DRAG_NONE, platform_window_drag_get().state);
    platform_window_drag_ended(true);  // of nothing
    expect_should_be(0, seen.dragged);

    expect_to_be_true(platform_window_drag_begin(0));
    platform_window_drag_moved(window.index, 20.0f, 30.0f);
    platform_window_drag_moved(window.index, 20.0f, 30.0f);  // the same place: nothing new
    expect_should_be(1, seen.dragged);
    expect_to_be_true(platform_window_drag_is_active());
    expect_to_be_false(platform_window_drag_begin(0));  // one at a time
    expect_should_be(1, fake.drags);
    PLATFORM_WINDOW_DRAG drag = platform_window_drag_get();
    expect_to_be_true(platform_window_equal(window, drag.window));
    expect_float_to_be(30.0f, drag.y);
    expect_to_be_false(drag.desktop_known);

    // Outside, and let go there. That is said once.
    platform_window_drag_moved_at(INVALID_ID, 5.0f, 5.0f, 900, 40);
    platform_window_drag_ended(true);
    expect_to_be_false(platform_window_drag_is_active());
    drag = platform_window_drag_get();
    expect_should_be(PLATFORM_DRAG_DROPPED, drag.state);
    expect_should_be(0, drag.window.generation);
    expect_should_be(900, drag.desktop_x);
    expect_should_be(PLATFORM_DRAG_NONE, platform_window_drag_get().state);

    platform_window_drag_moved(0, 1.0f, 1.0f);
    platform_window_drag_ended(false);
    expect_should_be(PLATFORM_DRAG_CANCELLED, platform_window_drag_get().state);
    windows_end();
    windows_begin(0);
    expect_to_be_false(platform_window_drag_begin(0));
    windows_end();
    return true;
}

// The desktop's scale changes while windows are open, as on X11.
static u8 test_scale_changes(void) {
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    u32 width, height;
    PLATFORM_WINDOW_INFO info;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &window);
    platform_window_resized(window.index, 300, 200, 1.0f);
    expect_to_be_true(platform_window_scale_changed(window.index, 1.25f, &width, &height));
    expect_should_be(375, width);
    expect_should_be(250, height);
    // Until the window manager gives it that size, or if it never does, it has the old one.
    platform_window_info_get(window, &info);
    expect_should_be(300, info.width);
    expect_float_to_be(1.25f, info.scale);
    platform_window_resized(window.index, width, height, 1.25f);
    expect_to_be_true(platform_window_scale_changed(window.index, 1.0f, &width, &height));
    expect_should_be(300, width);
    expect_should_be(200, height);
    platform_window_resized(window.index, 0, 0, 1.0f);
    expect_to_be_false(platform_window_scale_changed(window.index, 2.0f, &width, &height));
    platform_window_close(window);
    expect_to_be_false(platform_window_scale_changed(window.index, 2.0f, &width, &height));
    windows_end();
    return true;
}

static u8 test_dragging_out(void) {
    static const char* const files[] = {"/a b.txt", "/c.txt"};
#ifdef YPLATFORM_WINDOWS
    return true;  // the paths look different there
#endif
    windows_begin(&fake_backend);
    PLATFORM_WINDOW window;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){.width = 300, .height = 200}, &window);
    INPUT_STATE* main_input = input_state_get_current();
    PLATFORM_DRAG_CONTENT content = {.files = files, .file_count = 2, .is_for_own_windows = true};
    expect_to_be_false(platform_drag_out_begin(&(PLATFORM_DRAG_CONTENT){0}, 0));  // nothing in it
    expect_to_be_true(platform_drag_out_begin(&content, 0));
    // Over the program's own window it is like files from another program.
    platform_window_drag_moved(window.index, 20.0f, 30.0f);
    expect_to_be_true(platform_window_drag_get().is_out);
    expect_to_be_false(platform_drag_out_begin(&content, 0));  // one at a time
    f32 x = 0.0f;
    expect_to_be_false(platform_file_drag_get(0, 0));
    platform_window_input_use(window.index);
    expect_to_be_true(platform_file_drag_get(&x, 0));
    expect_float_to_be(20.0f, x);
    platform_window_drag_moved(INVALID_ID, 0.0f, 0.0f);
    expect_to_be_false(platform_file_drag_get(0, 0));
    platform_window_drag_moved(window.index, 21.0f, 30.0f);
    platform_window_drag_ended(true);
    expect_should_be(2, platform_dropped_file_count());
    expect_should_be(0, strcmp("/a b.txt", platform_dropped_file_get(0)));
    PLATFORM_WINDOW_DRAG drag = platform_window_drag_get();
    expect_should_be(PLATFORM_DRAG_DROPPED, drag.state);
    expect_to_be_false(drag.is_copied);

    // Another program takes it. What isn't for the own windows doesn't reach them as files.
    content.is_for_own_windows = false;
    platform_drag_out_begin(&content, 0);
    platform_window_drag_moved(window.index, 1.0f, 1.0f);
    expect_to_be_false(platform_file_drag_get(0, 0));
    platform_window_drag_moved(INVALID_ID, 0.0f, 0.0f);
    platform_window_drag_copied();
    drag = platform_window_drag_get();
    expect_should_be(PLATFORM_DRAG_DROPPED, drag.state);
    expect_to_be_true(drag.is_copied && drag.is_out);
    expect_should_be(0, drag.window.generation);

    // The next one is a tab again.
    platform_window_drag_begin(0);
    platform_window_drag_moved(window.index, 1.0f, 1.0f);
    expect_to_be_false(platform_window_drag_get().is_out);
    platform_window_drag_ended(false);
    platform_window_drag_get();
    input_state_set_current(main_input);
    windows_end();
    return true;
}
//END Title bars and dragging

void window_register_tests(void) {
    test_manager_register_test(test_dragging_out, "Windows: dragging out, into the program's own windows and into other programs");
    test_manager_register_test(test_handles, "Windows: handles go stale when a window closes, also when another takes its place");
    test_manager_register_test(test_failures, "Windows: opening fails at the limit, when the system refuses, and where there can be only one");
    test_manager_register_test(test_closing, "Windows: a close request can be refused, and the main window ends the program");
    test_manager_register_test(test_scale_changes, "Windows: they stay as big to the eye when the desktop's scale changes");
    test_manager_register_test(test_sizes, "Windows: each has its own size and scale");
    test_manager_register_test(test_input_apart, "Windows: input reaches only its own window, and is released when the focus moves");
    test_manager_register_test(test_input_closing, "Windows: one that closes from its own key press leaves nothing behind");
    test_manager_register_test(test_mouse_back, "Windows: the mouse comes back to where it left one");
    test_manager_register_test(test_input_shortcuts, "Windows: keymaps work in all windows only if they say so");
    test_manager_register_test(test_input_pointers, "Windows: fingers, a pen and dropped files belong to one");
    test_manager_register_test(test_input_pinch, "Windows: a touchpad pinch without an end ends in the window where it was");
    test_manager_register_test(test_system_loop, "Windows: frames run inside a loop of the system, one at a time");
    test_manager_register_test(test_placing, "Windows: one that opens where no screen is comes back, with its title bar in reach");
    test_manager_register_test(test_moving, "Windows: moving, resizing, and a title bar that the system stops drawing");
    test_manager_register_test(test_dragging, "Windows: a drag is over one of them or outside, and ends once");
    test_manager_register_test(test_drawing_waits, "Windows: only those that the system wants pictures of are drawn");
    test_manager_register_test(test_drawing_new_window, "Windows: a new one doesn't wait for the pictures of the one before");
    test_manager_register_test(test_drawing_released, "Windows: the renderer lets go of one before it closes, and not during a frame");
}
