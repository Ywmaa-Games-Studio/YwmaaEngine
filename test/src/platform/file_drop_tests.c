#include "file_drop_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <platform/platform_drag_out.h>
#include <platform/platform_file_drop.h>

#include <string.h>

static void drop_uris(const char* text) {
    platform_files_drop_begin();
    platform_files_drop_add_uris(text, (u32)strlen(text));
    platform_files_drop_finish(1.0f, 2.0f);
}

static b8 file_is(u32 index, const char* path) {
    const char* file = platform_dropped_file_get(index);
    return file && strcmp(file, path) == 0;
}

static u8 test_uri_list(void) {
    drop_uris("# a comment\r\nfile:///home/me/a%20b.png\r\nfile://localhost/tmp/%D9%85%D9%84%D9%81.txt\r\nfile:/plain\r\n");
    expect_should_be(3, platform_dropped_file_count());
    expect_to_be_true(file_is(0, "/home/me/a b.png"));
    expect_to_be_true(file_is(1, "/tmp/\xD9\x85\xD9\x84\xD9\x81.txt"));
    expect_to_be_true(file_is(2, "/plain"));
    expect_to_be_true(platform_dropped_file_get(3) == 0);

    // The last line can end without a line break. A % that isn't an escape stays.
    drop_uris("file:///100%\nfile:///a%2\nfile:///b%zz%41");
    expect_should_be(3, platform_dropped_file_count());
    expect_to_be_true(file_is(0, "/100%"));
    expect_to_be_true(file_is(1, "/a%2"));
    expect_to_be_true(file_is(2, "/b%zzA"));

    // Not files, or not usable: left out.
    drop_uris("https://example.com/a.png\r\nfile:\r\nfile://\r\nfile://host\r\nfile:relative\r\nfile:///a%00b\r\n\r\n");
    expect_should_be(0, platform_dropped_file_count());
    platform_files_drop_add_uris(0, 0);
    expect_should_be(0, platform_dropped_file_count());
    return true;
}

static u8 test_many_files(void) {
    platform_files_drop_begin();
    char path[] = "/files/000";
    for (u32 i = 0; i < 500; ++i) {
        path[7] = (char)('0' + i / 100);
        path[8] = (char)('0' + i / 10 % 10);
        path[9] = (char)('0' + i % 10);
        platform_files_drop_add(path, (u32)strlen(path));
    }
    platform_files_drop_finish(0.0f, 0.0f);
    expect_should_be(500, platform_dropped_file_count());
    expect_to_be_true(file_is(0, "/files/000"));
    expect_to_be_true(file_is(437, "/files/437"));
    return true;
}

static u8 test_dragging(void) {
    f32 x = 0.0f, y = 0.0f;
    expect_to_be_false(platform_file_drag_get(&x, &y));
    platform_files_dragged(10.0f, 20.0f);
    expect_to_be_true(platform_file_drag_get(&x, &y));
    expect_float_to_be(10.0f, x);
    expect_float_to_be(20.0f, y);
    platform_files_drag_ended();
    expect_to_be_false(platform_file_drag_get(0, 0));
    platform_files_dragged(10.0f, 20.0f);
    drop_uris("file:///a");
    expect_to_be_false(platform_file_drag_get(0, 0));
    return true;
}

// What goes out is what comes in: also spaces, letters of other languages and signs that mean something in a URI.
static u8 test_dragged_out(void) {
#ifdef YPLATFORM_WINDOWS
    static const char* const files[] = {"C:\\a folder\\\xD9\x85\xD9\x84\xD9\x81.txt"};
    static const char* const relative[] = {"a.txt"};
#else
    static const char* const files[] = {"/a folder/\xD9\x85\xD9\x84\xD9\x81 1.txt", "/100%/#?&;+%41.png", "/plain"};
    static const char* const relative[] = {"/a.txt", "b.txt"};
#endif
    const u32 count = sizeof(files) / sizeof(files[0]);
    expect_to_be_true(platform_drag_out_keep(&(PLATFORM_DRAG_CONTENT){.files = files, .file_count = count, .text = "Line\n"}));
    expect_should_be(count, platform_drag_out_file_count());
    expect_should_be(0, strcmp(files[count - 1], platform_drag_out_file_get(count - 1)));
    expect_to_be_true(platform_drag_out_file_get(count) == 0);
    u32 length;
    expect_should_be(0, strcmp("Line\n", platform_drag_out_text(&length)));
    expect_should_be(5, length);
#ifndef YPLATFORM_WINDOWS
    const char* uris = platform_drag_out_uris(&length);
    expect_should_be(length, strlen(uris));
    static const char first_two[] = "file:///a%20folder/%D9%85%D9%84%D9%81%201.txt\r\nfile:///100%25/%23%3F%26%3B%2B%2541.png\r\n";
    expect_to_be_true(strncmp(uris, first_two, sizeof(first_two) - 1) == 0);
    drop_uris(uris);
    expect_should_be(count, platform_dropped_file_count());
    for (u32 i = 0; i < count; ++i) expect_to_be_true(file_is(i, files[i]));
#endif
    // What can't be dragged leaves the last one as it is.
    expect_to_be_false(platform_drag_out_keep(&(PLATFORM_DRAG_CONTENT){.files = relative, .file_count = sizeof(relative) / sizeof(relative[0])}));
    expect_to_be_false(platform_drag_out_keep(&(PLATFORM_DRAG_CONTENT){.text = ""}));
    expect_should_be(count, platform_drag_out_file_count());

    expect_to_be_true(platform_drag_out_keep(&(PLATFORM_DRAG_CONTENT){.text = "only text"}));
    expect_should_be(0, platform_drag_out_file_count());
    expect_to_be_true(platform_drag_out_uris(&length) == 0);
    return true;
}

void file_drop_register_tests(void) {
    test_manager_register_test(test_dragged_out, "File drops: what is dragged out, as other programs get it");
    test_manager_register_test(test_uri_list, "File drops: the list of files from Linux desktops");
    test_manager_register_test(test_many_files, "File drops: many files");
    test_manager_register_test(test_dragging, "File drops: dragging over the window");
}
