#include "shell_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/ymemory.h>
#include <platform/platform_file_drop.h>
#include <platform/platform_shell.h>
#include <platform/platform_window.h>

#include <stdlib.h>
#include <string.h>

//START A desktop that only takes notes
static struct {
    E_PLATFORM_SHELL_SUPPORT support;
    b8 refuses;
    u32 opened, cancelled, closings, shown, removed, trays, updates, stops;
    u32 last_id;
    const PLATFORM_FILE_DIALOG_CONFIG* config;  // the last one, as the platform keeps it
} fake;

static E_PLATFORM_SHELL_SUPPORT fake_support_get(E_PLATFORM_SHELL_FEATURE feature) { return fake.support; }
static b8 fake_dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    if (fake.refuses) return false;
    fake.opened++;
    fake.last_id = request;
    fake.config = config;
    return true;
}
static void fake_dialog_cancel(u32 request) { fake.cancelled++; }
static void fake_window_closing(u32 request) { fake.closings++; }
static b8 fake_notification_show(u32 id, const PLATFORM_NOTIFICATION* notification) {
    fake.shown++;
    fake.last_id = id;
    return notification->title != 0 && notification->text != 0;
}
static void fake_notification_remove(u32 id) { fake.removed++; }
static b8 fake_tray_set(const PLATFORM_TRAY_CONFIG* config) {
    fake.trays++;
    return true;
}
static void fake_tray_remove(void) { fake.trays--; }
static void fake_update(void) { fake.updates++; }
static void fake_stop(void) { fake.stops++; }

static const PLATFORM_SHELL_BACKEND fake_shell = {fake_support_get, fake_dialog_open, fake_dialog_cancel, fake_window_closing, fake_notification_show,
                                                  fake_notification_remove, fake_tray_set, fake_tray_remove, fake_update, fake_stop};

static b8 fake_window_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) { return true; }
static void fake_window_close(u32 index) {}
static const PLATFORM_WINDOW_BACKEND fake_windows = {.open = fake_window_open, .close = fake_window_close};
//END A desktop that only takes notes

static struct {
    u32 answers, request, result, count;
    char paths[4][64];
    u32 opens_another;  // from inside the answer
    E_PLATFORM_ERROR_CODE another;
    u32 others;
} seen;

static b8 on_shell(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    if (code != EVENT_CODE_FILE_DIALOG) {
        seen.others++;
        return false;
    }
    seen.answers++;
    seen.request = context.data.u32[0];
    seen.result = context.data.u32[1];
    seen.count = context.data.u32[2];
    for (u32 i = 0; i < seen.count && i < 4; ++i) strncpy(seen.paths[i], platform_file_dialog_path_get(i), 63);
    if (seen.opens_another) {
        seen.opens_another--;
        seen.another = platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, 0);
    }
    return false;
}

static const u16 codes[] = {EVENT_CODE_FILE_DIALOG, EVENT_CODE_NOTIFICATION, EVENT_CODE_TRAY, EVENT_CODE_SHELL_SUPPORT};
static void* events;
static u64 events_size;

static void shell_begin(const PLATFORM_SHELL_BACKEND* backend) {
    yzero_memory(&fake, sizeof(fake));
    yzero_memory(&seen, sizeof(seen));
    fake.support = PLATFORM_SHELL_SUPPORTED;
    event_system_init(&events_size, 0, 0);
    events = yallocate_aligned(events_size, 16, MEMORY_TAG_ENGINE);
    yzero_memory(events, events_size);
    event_system_init(&events_size, events, 0);
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_register(codes[i], 0, on_shell);
    platform_windows_start(&fake_windows);
    platform_shell_backend_set(backend);
}

static void shell_end(void) {
    platform_windows_stop();
    event_system_shutdown(events);
    yfree(events);
}

static u8 test_answers(void) {
    shell_begin(&fake_shell);
    char title[] = "Open", patterns[] = "*.png", folder[] = "/home/me/صور جديدة";
    const PLATFORM_FILE_FILTER filter = {"Pictures", patterns};
    PLATFORM_FILE_DIALOG_CONFIG config = {.title = title, .folder = folder, .filters = &filter, .filter_count = 1, .is_multiple = true};
    u32 request = 0;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&config, &request));
    expect_should_not_be(0, request);
    // The platform's copy doesn't change with the caller's.
    title[0] = patterns[2] = folder[1] = '?';
    expect_should_be(0, strcmp(fake.config->title, "Open"));
    expect_should_be(0, strcmp(fake.config->filters[0].patterns, "*.png"));
    expect_should_be(0, strcmp(fake.config->folder, "/home/me/صور جديدة"));
    expect_to_be_true(platform_window_equal(fake.config->window, platform_window_main_get()));

    static const char paths[] = "/a b/صورة.png\0/c.png";
    platform_shell_dialog_answered(request, PLATFORM_FILE_DIALOG_CHOSEN, paths, 2);
    expect_should_be(1, seen.answers);
    expect_should_be(request, seen.request);
    expect_should_be(PLATFORM_FILE_DIALOG_CHOSEN, seen.result);
    expect_should_be(2, seen.count);
    expect_should_be(0, strcmp(seen.paths[0], "/a b/صورة.png"));
    expect_should_be(0, strcmp(seen.paths[1], "/c.png"));
    expect_to_be_true(platform_file_dialog_path_get(0) == 0);  // only during the event

    // A second answer to the same request, and one that nobody asked for.
    platform_shell_dialog_answered(request, PLATFORM_FILE_DIALOG_CHOSEN, paths, 2);
    platform_shell_dialog_answered(12345, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
    platform_shell_dialog_answered(0, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
    expect_should_be(1, seen.answers);

    // Several files are only for opening. Nothing chosen is as good as cancelled.
    config.kind = PLATFORM_FILE_DIALOG_SAVE;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&config, &request));
    expect_to_be_false(fake.config->is_multiple);
    platform_shell_dialog_answered(request, PLATFORM_FILE_DIALOG_CHOSEN, 0, 0);
    expect_should_be(PLATFORM_FILE_DIALOG_CANCELLED, seen.result);

    platform_file_dialog_open(&config, &request);
    platform_shell_dialog_unavailable(request);
    expect_should_be(PLATFORM_FILE_DIALOG_FAILED, seen.result);

    // The next one from inside the answer.
    platform_file_dialog_open(&config, &request);
    seen.opens_another = 1;
    platform_shell_dialog_answered(request, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
    expect_should_be(PLATFORM_ERROR_SUCCESS, seen.another);
    shell_end();
    expect_should_be(1, fake.stops);
    return true;
}

static u8 test_several(void) {
    shell_begin(&fake_shell);
    PLATFORM_WINDOW window;
    platform_window_open(&(PLATFORM_WINDOW_CONFIG){0}, &window);
    u32 first, second, third;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &first));
    expect_should_be(PLATFORM_ERROR_LIMIT_REACHED, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &third));
    expect_should_be(0, third);
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){.window = window}, &second));
    expect_should_not_be(first, second);

    // The program knows at once. The system may still take a moment, and its late answer goes nowhere.
    platform_file_dialog_cancel(first);
    expect_should_be(1, seen.answers);
    expect_should_be(first, seen.request);
    expect_should_be(PLATFORM_FILE_DIALOG_CANCELLED, seen.result);
    platform_file_dialog_cancel(first);
    expect_should_be(1, fake.cancelled);
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &third));
    platform_shell_dialog_answered(first, PLATFORM_FILE_DIALOG_CHOSEN, "/late", 1);
    expect_should_be(1, seen.answers);

    // The window closes: only its own dialog goes with it.
    platform_window_close(window);
    expect_should_be(2, seen.answers);
    expect_should_be(second, seen.request);
    expect_should_be(PLATFORM_FILE_DIALOG_CANCELLED, seen.result);
    expect_should_be(1, fake.closings);

    // The program ends with one open: no event, and nothing leaks (the memory checks of the tests).
    shell_end();
    expect_should_be(2, seen.answers);
    expect_should_be(1, fake.stops);
    platform_file_dialog_cancel(third);
    return true;
}

static u8 test_unsupported(void) {
    u32 id = 5;
    const PLATFORM_NOTIFICATION notification = {.title = "A"};
    shell_begin(0);
    expect_should_be(PLATFORM_SHELL_UNSUPPORTED, platform_shell_support_get(PLATFORM_SHELL_TRAY));
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &id));
    expect_should_be(0, id);
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_notification_show(&notification, &id));
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_tray_set(&(PLATFORM_TRAY_CONFIG){0}));
    platform_tray_remove();
    platform_notification_remove(3);
    platform_shell_update();
    shell_end();

    // Not used: the platform's part is never called, and not stopped either.
    shell_begin(&fake_shell);
    platform_shell_update();
    platform_tray_remove();
    platform_notification_remove(3);
    shell_end();
    expect_should_be(0, fake.updates + fake.removed + fake.stops);

    shell_begin(&fake_shell);
    fake.support = PLATFORM_SHELL_UNSUPPORTED;
    expect_should_be(PLATFORM_ERROR_UNSUPPORTED, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &id));
    // Nobody knows yet: requests are taken.
    fake.support = PLATFORM_SHELL_CHECKING;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &id));
    platform_shell_dialog_answered(id, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
    fake.refuses = true;
    expect_should_be(PLATFORM_ERROR_UNKNOWN, platform_file_dialog_open(&(PLATFORM_FILE_DIALOG_CONFIG){0}, &id));
    expect_should_be(1, seen.answers);
    shell_end();
    return true;
}

static u8 test_notifications_and_tray(void) {
    shell_begin(&fake_shell);
    u32 first, second;
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_notification_show(&(PLATFORM_NOTIFICATION){.title = "A"}, &first));
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_notification_show(&(PLATFORM_NOTIFICATION){.title = "B", .replaces = first}, &second));
    expect_should_be(first, second);
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_notification_show(&(PLATFORM_NOTIFICATION){0}, &second));
    expect_should_not_be(first, second);

    static const u8 icon[4 * 4] = {1, 2, 3, 4};
    PLATFORM_TRAY_ITEM items[] = {{"One", 1, .is_checked = true}, {0}, {"اثنان", 2, .is_disabled = true}};
    PLATFORM_TRAY_CONFIG config = {"Tip", icon, 2, 2, items, 3};
    expect_should_be(PLATFORM_ERROR_SUCCESS, platform_tray_set(&config));
    PLATFORM_TRAY_CONFIG* copy = platform_shell_tray_copy(&config);
    items[2].text = "?";
    expect_should_be(0, strcmp(copy->items[2].text, "اثنان"));
    expect_should_be(0, strcmp(copy->tooltip, "Tip"));
    expect_to_be_true(copy->items[0].is_checked && copy->items[2].is_disabled && copy->items[1].text == 0);
    expect_should_be(0, memcmp(copy->icon, icon, sizeof(icon)));
    expect_to_be_true(copy->icon != icon);
    free(copy);

    config.icon_width = PLATFORM_TRAY_ICON_MAX + 1;
    expect_should_be(PLATFORM_ERROR_LIMIT_REACHED, platform_tray_set(&config));
    config.icon_width = 0;
    expect_should_be(PLATFORM_ERROR_LIMIT_REACHED, platform_tray_set(&config));
    config = (PLATFORM_TRAY_CONFIG){.items = items, .item_count = PLATFORM_TRAY_ITEMS_MAX + 1};
    expect_should_be(PLATFORM_ERROR_LIMIT_REACHED, platform_tray_set(&config));
    platform_tray_remove();
    expect_should_be(0, fake.trays);
    platform_shell_tray_event(2);
    platform_shell_notification_event(first, PLATFORM_NOTIFICATION_CLICKED);
    expect_should_be(2, seen.others);
    shell_end();
    return true;
}

static u8 test_names(void) {
    expect_to_be_true(platform_file_filter_matches("*.png;*.jpg", "صورة جديدة.JPG"));
    expect_to_be_true(platform_file_filter_matches("*.tar.gz", "a.tar.tar.gz"));
    expect_to_be_true(platform_file_filter_matches("*", ".hidden"));
    expect_to_be_true(platform_file_filter_matches("", "a"));
    expect_to_be_true(platform_file_filter_matches(0, "a"));
    expect_to_be_true(platform_file_filter_matches("read*.t*t", "README.txt"));
    expect_to_be_false(platform_file_filter_matches("*.png;*.jpg", "a.png.txt"));
    expect_to_be_false(platform_file_filter_matches("*.png", "png"));
    expect_to_be_false(platform_file_filter_matches(";;", "a"));

    char path[64];
    static const char uri[] = "file:///home/me/a%20b/%D8%A3.png";
    const u32 length = platform_file_uri_decode(uri, sizeof(uri) - 1, path);
    path[length] = 0;
    expect_should_be(0, strcmp(path, "/home/me/a b/أ.png"));
    expect_should_be(0, platform_file_uri_decode("https://a/b", 11, path));
    expect_should_be(0, platform_file_uri_decode("", 0, path));
    return true;
}

void shell_register_tests(void) {
    test_manager_register_test(test_answers, "Shell: a file dialog is answered once, with paths that contain spaces and Arabic");
    test_manager_register_test(test_several, "Shell: one file dialog per window, cancelled by the program, its window, or the end");
    test_manager_register_test(test_unsupported, "Shell: a desktop without it says so, and unused it does nothing");
    test_manager_register_test(test_notifications_and_tray, "Shell: notifications, and a tray icon that is copied for another thread");
    test_manager_register_test(test_names, "Shell: file name filters and file:// addresses");
}
