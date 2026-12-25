#include "window_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/ymemory.h>
#include <platform/platform_window.h>

//START A window system that only counts
static struct {
    u32 open_count;
    b8 refuses;
    PLATFORM_WINDOW_CONFIG config;
    i32 width, height;
} fake;

static b8 fake_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) {
    if (fake.refuses) return false;
    fake.config = *config;
    fake.open_count++;
    return true;
}
static void fake_close(u32 index) {
    fake.open_count--;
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
static const PLATFORM_WINDOW_BACKEND fake_backend = {fake_open, fake_close, fake_title_set, fake_size_set, fake_position_set, 0};
//END A window system that only counts

static struct {
    u32 requested, closed, resized, main_resized;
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

static const u16 codes[] = {EVENT_CODE_RESIZED, EVENT_CODE_WINDOW_CLOSE_REQUESTED, EVENT_CODE_WINDOW_CLOSED, EVENT_CODE_WINDOW_RESIZED};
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

void window_register_tests(void) {
    test_manager_register_test(test_handles, "Windows: handles go stale when a window closes, also when another takes its place");
    test_manager_register_test(test_failures, "Windows: opening fails at the limit, when the system refuses, and where there can be only one");
    test_manager_register_test(test_closing, "Windows: a close request can be refused, and the main window ends the program");
    test_manager_register_test(test_sizes, "Windows: each has its own size and scale");
}
