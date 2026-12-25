#include "platform/platform_file_drop.h"

#include "core/event.h"
#include "input/input.h"
#include "platform/platform_window.h"

#include <stdlib.h>
#include <string.h>

static b8 dragging;
static f32 drag_x, drag_y;
// The windows the drag is over, and that the last drop was on. Both 0 for the main one.
static PLATFORM_WINDOW drag_window, drop_window;
// The paths one after another, each with its 0.
static char* paths;
static u32 paths_length, paths_capacity;
static u32 path_count;

static EVENT_CONTEXT position_context(f32 x, f32 y) {
    EVENT_CONTEXT context = {0};
    context.data.f32[0] = x;
    context.data.f32[1] = y;
    return context;
}

b8 platform_file_drag_get(f32* out_x, f32* out_y) {
    if (out_x) *out_x = drag_x;
    if (out_y) *out_y = drag_y;
    return dragging && platform_window_equal(drag_window, input_state_window_get());
}

u32 platform_dropped_file_count(void) {
    return platform_window_equal(drop_window, input_state_window_get()) ? path_count : 0;
}

const char* platform_dropped_file_get(u32 index) {
    if (index >= platform_dropped_file_count()) return 0;
    const char* path = paths;
    while (index--) path += strlen(path) + 1;
    return path;
}

void platform_files_dragged(f32 x, f32 y) {
    const PLATFORM_WINDOW window = input_state_window_get();
    if (dragging && drag_x == x && drag_y == y && platform_window_equal(window, drag_window)) return;
    dragging = true;
    drag_window = window;
    drag_x = x;
    drag_y = y;
    platform_window_input_event(EVENT_CODE_FILES_DRAGGED, position_context(x, y));
}

void platform_files_drag_ended(void) {
    if (!dragging) return;
    dragging = false;
    // Otherwise that window has closed.
    if (platform_window_equal(drag_window, input_state_window_get())) platform_window_input_event(EVENT_CODE_FILES_DRAGGED, position_context(drag_x, drag_y));
}

void platform_files_drop_begin(void) {
    drop_window = input_state_window_get();
    path_count = 0;
    paths_length = 0;
}

void platform_files_drop_add(const char* path, u32 length) {
    if (!path || !length || memchr(path, 0, length)) return;
    if (paths_length + length + 1 > paths_capacity) {
        const u32 capacity = (paths_length + length + 1) * 2;
        char* grown = realloc(paths, capacity);
        if (!grown) return;
        paths = grown;
        paths_capacity = capacity;
    }
    memcpy(paths + paths_length, path, length);
    paths[paths_length + length] = 0;
    paths_length += length + 1;
    path_count++;
}

static i32 hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "file:///home/me/a%20b.png", also with a host name or as "file:/home/...".
u32 platform_file_uri_decode(const char* uri, u32 length, char* out_path) {
    if (length < 6 || memcmp(uri, "file:", 5) != 0) return 0;
    uri += 5;
    length -= 5;
    if (length >= 2 && uri[0] == '/' && uri[1] == '/') {
        const char* path = memchr(uri + 2, '/', length - 2);
        if (!path) return 0;
        length -= (u32)(path - uri);
        uri = path;
    }
    if (uri[0] != '/') return 0;
    u32 path_length = 0;
    for (u32 i = 0; i < length; ++i) {
        const i32 high = uri[i] == '%' && i + 2 < length ? hex_value(uri[i + 1]) : -1;
        const i32 low = high >= 0 ? hex_value(uri[i + 2]) : -1;
        if (low >= 0) i += 2;
        out_path[path_length++] = low >= 0 ? (char)(high * 16 + low) : uri[i];
    }
    return path_length;
}

static void uri_add(const char* uri, u32 length) {
    char* path = length ? malloc(length) : 0;
    if (path) platform_files_drop_add(path, platform_file_uri_decode(uri, length, path));
    free(path);
}

void platform_files_drop_add_uris(const char* text, u32 length) {
    if (!text) return;
    for (u32 start = 0; start < length;) {
        u32 end = start;
        while (end < length && text[end] != '\r' && text[end] != '\n' && text[end] != 0) end++;
        uri_add(text + start, end - start);
        start = end + 1;
    }
}

void platform_files_drop_finish(f32 x, f32 y) {
    platform_files_drag_ended();
    if (!path_count) return;
    EVENT_CONTEXT context = position_context(x, y);
    context.data.u32[2] = path_count;
    platform_window_input_event(EVENT_CODE_FILES_DROPPED, context);
}
