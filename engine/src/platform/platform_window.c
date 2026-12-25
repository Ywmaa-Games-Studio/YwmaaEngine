#include "platform_window.h"
#include "platform_shell.h"

#include <stdint.h>
#include <string.h>

#include "core/event.h"
#include "core/logger.h"
#include "input/input.h"
#include "platform/platform_drag_out.h"
#include "platform/platform_file_drop.h"
#include "platform/xr/platform_xr.h"

// In UI units; more than any screen, and few enough pixels for X11 at every scale.
#define WINDOW_SIZE_MAX 8192

typedef struct WINDOW_SLOT {
    b8 is_open;
    b8 is_closing;       // closed, but the system's window waits for platform_windows_hold(false)
    b8 is_frame_pending; // a picture was presented and not shown yet
    b8 is_hidden;
    u32 generation;  // of the handle to it, or of the last one
    u32 lost_count;
    i32 min_width, min_height;
    PLATFORM_WINDOW_INFO info;
    INPUT_STATE* input;  // 0 for the main window, which has the engine's own
} WINDOW_SLOT;

static WINDOW_SLOT slots[PLATFORM_WINDOWS_MAX];
static const PLATFORM_WINDOW_BACKEND* backend = 0;
static void (*release_callback)(PLATFORM_WINDOW window) = 0;
static b8 is_held = false;
static u32 shown_count = 0;
static PLATFORM_WINDOW_DRAG drag;
static b8 drag_is_out, drag_is_for_own_windows;
static b8 is_opening = false;
static void (*frame_callback)(void) = 0;
static b8 in_frame = false;

static PLATFORM_WINDOW handle_of(u32 index) {
    return (PLATFORM_WINDOW){index, slots[index].generation};
}

static WINDOW_SLOT* slot_get(PLATFORM_WINDOW window) {
    if (!window.generation || window.index >= PLATFORM_WINDOWS_MAX) return 0;
    WINDOW_SLOT* slot = &slots[window.index];
    return slot->is_open && slot->generation == window.generation ? slot : 0;
}

static void slot_take(WINDOW_SLOT* slot, const PLATFORM_WINDOW_INFO* info) {
    slot->is_open = true;
    slot->is_frame_pending = slot->is_hidden = false;
    if (++slot->generation == 0) slot->generation = 1;
    slot->min_width = slot->min_height = 0;
    slot->info = *info;
}

static b8 window_event(u16 code, PLATFORM_WINDOW window, const PLATFORM_WINDOW_INFO* info) {
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = window.index;
    context.data.u32[1] = window.generation;
    if (info) {
        context.data.u16[4] = (u16)info->width;
        context.data.u16[5] = (u16)info->height;
        context.data.f32[3] = info->scale;
    }
    return event_fire(code, 0, context);
}

// The renderer's part of it goes first.
static void system_window_close(u32 index) {
    slots[index].is_closing = false;
    if (release_callback) release_callback(handle_of(index));
    backend->close(index);
}

static i32 size_limit(i32 size, i32 min) {
    if (size < min) size = min;
    if (size < 1) size = 1;
    return size < WINDOW_SIZE_MAX ? size : WINDOW_SIZE_MAX;
}

//START For the platforms
void platform_windows_start(const PLATFORM_WINDOW_BACKEND* new_backend) {
    platform_windows_stop();
    backend = new_backend;
    slot_take(&slots[0], &(PLATFORM_WINDOW_INFO){.scale = 1.0f});
}

void platform_windows_stop(void) {
    platform_shell_stop();  // dialogs belong to windows
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        if ((slots[i].is_open || slots[i].is_closing) && i > 0) system_window_close(i);
        slots[i].is_open = false;
        input_state_window_close(slots[i].input);
        slots[i].input = 0;
    }
    backend = 0;
    is_held = false;
    drag = (PLATFORM_WINDOW_DRAG){0};
}

void platform_window_resized(u32 index, u32 width, u32 height, f32 scale) {
    WINDOW_SLOT* slot = &slots[index];
    if (!slot->is_open) return;
    PLATFORM_WINDOW_INFO* info = &slot->info;
    const b8 is_new = info->width != width || info->height != height || info->scale != scale;
    info->width = width;
    info->height = height;
    info->scale = scale;
    info->is_minimized = width == 0 || height == 0;
    if (index == 0) {
        EVENT_CONTEXT context = {0};
        context.data.u16[0] = (u16)width;
        context.data.u16[1] = (u16)height;
        event_fire(EVENT_CODE_RESIZED, 0, context);
    }
    if (is_new) window_event(EVENT_CODE_WINDOW_RESIZED, handle_of(index), info);
}

b8 platform_window_scale_changed(u32 index, f32 scale, u32* out_width, u32* out_height) {
    const PLATFORM_WINDOW_INFO info = slots[index].info;
    if (!slots[index].is_open || !info.width || !info.height || info.scale <= 0.0f || scale <= 0.0f) return false;
    const f32 change = scale / info.scale;
    *out_width = (u32)YMIN((f32)info.width * change + 0.5f, 32767.0f);  // the most that X11 takes
    *out_height = (u32)YMIN((f32)info.height * change + 0.5f, 32767.0f);
    platform_window_resized(index, info.width, info.height, scale);
    return true;
}

void platform_window_focus_changed(u32 index, b8 has_focus) {
    slots[index].info.has_focus = has_focus;
}

void platform_window_frame_changed(u32 index, b8 needs_title_bar, b8 is_maximized) {
    WINDOW_SLOT* slot = &slots[index];
    if (!slot->is_open || (slot->info.needs_title_bar == needs_title_bar && slot->info.is_maximized == is_maximized)) return;
    slot->info.needs_title_bar = needs_title_bar;
    slot->info.is_maximized = is_maximized;
    if (!is_opening) window_event(EVENT_CODE_WINDOW_RESIZED, handle_of(index), &slot->info);  // there is less or more room for the rest
}

//START Dragging between windows
static void drag_set(PLATFORM_WINDOW_DRAG now) {
    if (memcmp(&now, &drag, sizeof(now)) == 0) return;
    drag = now;
    event_fire(EVENT_CODE_WINDOW_DRAG, 0, (EVENT_CONTEXT){0});
}

// The program's own files, over one of its windows: as from another program.
static void own_files_moved(const PLATFORM_WINDOW_DRAG* now) {
    if (!drag_is_out || !drag_is_for_own_windows) return;
    INPUT_STATE* before = input_state_get_current();
    if (!platform_window_equal(now->window, drag.window) && slot_get(drag.window) && platform_window_input_use(drag.window.index)) platform_files_drag_ended();
    if (slot_get(now->window) && platform_window_input_use(now->window.index)) platform_files_dragged(now->x, now->y);
    input_state_set_current(before);
}

static void own_files_ended(b8 is_dropped) {
    if (!drag_is_out || !drag_is_for_own_windows || !slot_get(drag.window)) return;
    INPUT_STATE* before = input_state_get_current();
    if (!platform_window_input_use(drag.window.index)) return;
    if (is_dropped) {
        platform_files_drop_begin();
        for (u32 i = 0; i < platform_drag_out_file_count(); ++i) {
            const char* path = platform_drag_out_file_get(i);
            platform_files_drop_add(path, (u32)strlen(path));
        }
        platform_files_drop_finish(drag.x, drag.y);
    } else {
        platform_files_drag_ended();
    }
    input_state_set_current(before);
}

static void drag_move(u32 index, PLATFORM_WINDOW_DRAG now) {
    now.state = PLATFORM_DRAG_ACTIVE;
    now.is_out = drag_is_out;
    if (index < PLATFORM_WINDOWS_MAX && slots[index].is_open) {
        now.window = handle_of(index);
    } else {
        now.x = now.y = 0.0f;
    }
    own_files_moved(&now);
    drag_set(now);
}

void platform_window_drag_moved(u32 index, f32 x, f32 y) {
    PLATFORM_WINDOW_DRAG now;
    memset(&now, 0, sizeof(now));  // also what is between its members, to compare it
    now.x = x;
    now.y = y;
    drag_move(index, now);
}

void platform_window_drag_moved_at(u32 index, f32 x, f32 y, i32 desktop_x, i32 desktop_y) {
    PLATFORM_WINDOW_DRAG now;
    memset(&now, 0, sizeof(now));
    now.x = x;
    now.y = y;
    now.desktop_known = true;
    now.desktop_x = desktop_x;
    now.desktop_y = desktop_y;
    drag_move(index, now);
}

void platform_window_drag_ended(b8 is_dropped) {
    if (drag.state != PLATFORM_DRAG_ACTIVE) return;
    own_files_ended(is_dropped);
    PLATFORM_WINDOW_DRAG now = drag;
    now.state = is_dropped ? PLATFORM_DRAG_DROPPED : PLATFORM_DRAG_CANCELLED;
    drag_set(now);
}

void platform_window_drag_copied(void) {
    if (drag.state != PLATFORM_DRAG_ACTIVE) return;
    PLATFORM_WINDOW_DRAG now = drag;
    now.state = PLATFORM_DRAG_DROPPED;
    now.is_copied = true;
    drag_set(now);
}

b8 platform_window_drag_is_active(void) {
    return drag.state == PLATFORM_DRAG_ACTIVE;
}
//END Dragging between windows

//START Loops of the system
void platform_windows_frame_set(void (*frame)(void)) {
    frame_callback = frame;
}

void platform_windows_frame_run(void) {
    if (!frame_callback || in_frame) return;
    in_frame = true;
    frame_callback();
    input_state_set_current(0);
    in_frame = false;
}
//END Loops of the system

void platform_window_place(i32* x, i32* y, i32 width, i32 title_height, i32 left, i32 top, i32 right, i32 bottom) {
    // Enough of the title bar to grab it, or all of a small one.
    const i32 grab = width < 96 ? width : 96;
    if (*x + width < left + grab) *x = left + grab - width;
    if (*x > right - grab) *x = right - grab;
    if (*y > bottom - title_height) *y = bottom - title_height;
    if (*y < top) *y = top;
}

b8 platform_window_input_use(u32 index) {
    if (index >= PLATFORM_WINDOWS_MAX || (index > 0 && !slots[index].is_open)) return false;
    input_state_set_current(slots[index].input);
    return true;
}

u32 platform_window_input_index(void) {
    const PLATFORM_WINDOW window = input_state_window_get();
    return !window.generation ? 0 : slot_get(window) ? window.index : INVALID_ID;
}

b8 platform_window_input_event(u16 code, EVENT_CONTEXT data) {
    const PLATFORM_WINDOW window = input_state_window_get();
    if (!window.generation) return event_fire(code, 0, data);
    if (!slot_get(window)) return false;
    const WINDOW_INPUT_EVENT event = {window, code, data};
    EVENT_CONTEXT context = {0};
    context.data.u64[0] = (u64)(uintptr_t)&event;
    return event_fire(EVENT_CODE_WINDOW_INPUT, 0, context);
}

b8 platform_window_close_requested(u32 index) {
    if (!slots[index].is_open) return false;
    const PLATFORM_WINDOW window = handle_of(index);
    if (window_event(EVENT_CODE_WINDOW_CLOSE_REQUESTED, window, 0)) return false;
    if (index == 0) return true;
    // Does nothing if a listener has closed it already, even when another window has its place now.
    platform_window_close(window);
    return false;
}

void platform_window_frame_shown(u32 index) {
    slots[index].is_frame_pending = false;
    shown_count++;
}

void platform_window_hidden_set(u32 index, b8 is_hidden) {
    slots[index].is_hidden = is_hidden;
}

void platform_window_picture_lost(u32 index) {
    slots[index].lost_count++;
}
//END For the platforms

//START For the renderer
b8 platform_window_can_draw(PLATFORM_WINDOW window) {
    const WINDOW_SLOT* slot = slot_get(window);
    if (!slot) return false;
    if (window.index == 0 && platform_windows_open_count() == 1) return true;
    return !slot->is_frame_pending && !slot->is_hidden && slot->info.width > 0 && slot->info.height > 0;
}

void platform_window_present_begin(PLATFORM_WINDOW window) {
    WINDOW_SLOT* slot = slot_get(window);
    if (!slot || !backend || !backend->frame_request) return;
    // Nobody asks then.
    if (window.index == 0 && platform_windows_open_count() == 1) return;
    slot->is_frame_pending = backend->frame_request(window.index);
}

void platform_window_present_failed(PLATFORM_WINDOW window) {
    WINDOW_SLOT* slot = slot_get(window);
    if (!slot || !slot->is_frame_pending) return;
    slot->is_frame_pending = false;
    backend->frame_cancel(window.index);
}

u32 platform_window_lost_count(u32 index) {
    return slots[index].lost_count;
}

u32 platform_windows_shown_count(void) {
    return shown_count;
}

u32 platform_windows_open_count(void) {
    u32 count = 0;
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) count += slots[i].is_open;
    return count;
}

b8 platform_window_size_get(PLATFORM_WINDOW window, u32* out_width, u32* out_height) {
    const WINDOW_SLOT* slot = slot_get(window);
    *out_width = slot ? slot->info.width : 0;
    *out_height = slot ? slot->info.height : 0;
    return slot != 0;
}

b8 platform_window_handle_info_get(PLATFORM_WINDOW window, u64* out_size, void* memory) {
    *out_size = 0;
    if (!slot_get(window)) return false;
    if (window.index == 0) platform_get_handle_info(out_size, memory);
    else if (backend && backend->handle_info_get) backend->handle_info_get(window.index, out_size, memory);
    return *out_size > 0;
}

void platform_windows_release_set(void (*release)(PLATFORM_WINDOW window)) {
    release_callback = release;
}

void platform_windows_hold(b8 hold) {
    is_held = hold;
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX && !is_held; ++i) {
        if (slots[i].is_closing) system_window_close(i);
    }
}
//END For the renderer

b8 platform_windows_supported(void) {
    return backend != 0 && !platform_xr_requested();
}

PLATFORM_WINDOW platform_window_main_get(void) {
    return slots[0].is_open ? handle_of(0) : PLATFORM_WINDOW_NONE;
}

E_PLATFORM_ERROR_CODE platform_window_open(const PLATFORM_WINDOW_CONFIG* config, PLATFORM_WINDOW* out_window) {
    *out_window = PLATFORM_WINDOW_NONE;
    if (!platform_windows_supported()) return PLATFORM_ERROR_UNSUPPORTED;
    u32 index = 1;
    while (index < PLATFORM_WINDOWS_MAX && (slots[index].is_open || slots[index].is_closing)) ++index;
    if (index == PLATFORM_WINDOWS_MAX) {
        PRINT_WARNING("No more than %u windows can be open.", PLATFORM_WINDOWS_MAX);
        return PLATFORM_ERROR_LIMIT_REACHED;
    }

    PLATFORM_WINDOW_CONFIG checked = *config;
    if (!checked.title) checked.title = "";
    if (!slot_get(checked.owner)) checked.owner = PLATFORM_WINDOW_NONE;
    if (checked.min_width < 0) checked.min_width = 0;
    if (checked.min_height < 0) checked.min_height = 0;
    checked.width = size_limit(checked.width > 0 ? checked.width : 640, checked.min_width);
    checked.height = size_limit(checked.height > 0 ? checked.height : 480, checked.min_height);

    // Until the system says otherwise, it is on the main window's screen.
    const f32 scale = slots[0].info.scale;
    WINDOW_SLOT* slot = &slots[index];
    slot_take(slot, &(PLATFORM_WINDOW_INFO){
        .width = (u32)((f32)checked.width * scale + 0.5f),
        .height = (u32)((f32)checked.height * scale + 0.5f),
        .scale = scale,
    });
    slot->min_width = checked.min_width;
    slot->min_height = checked.min_height;
    slot->input = input_state_window_create(handle_of(index));
    is_opening = true;
    const b8 is_opened = backend->open(index, &checked);
    is_opening = false;
    if (!is_opened) {
        slot->is_open = false;
        input_state_window_close(slot->input);
        slot->input = 0;
        return PLATFORM_ERROR_UNKNOWN;
    }
    *out_window = handle_of(index);
    return PLATFORM_ERROR_SUCCESS;
}

b8 platform_window_close(PLATFORM_WINDOW window) {
    WINDOW_SLOT* slot = slot_get(window);
    if (!slot) return false;
    if (window.index == 0) {
        PRINT_WARNING("platform_window_close: the main window closes with the program (EVENT_CODE_APPLICATION_QUIT).");
        return false;
    }
    platform_shell_window_closing(window);
    if (!slot_get(window)) return true;  // that sends an event, and a listener closed it already
    slot->is_open = false;
    if (is_held) slot->is_closing = true;
    else system_window_close(window.index);
    // Kept until the next frame: this can be called from one of the window's own input events.
    input_state_window_close(slot->input);
    slot->input = 0;
    window_event(EVENT_CODE_WINDOW_CLOSED, window, 0);
    return true;
}

b8 platform_window_is_open(PLATFORM_WINDOW window) {
    return slot_get(window) != 0;
}

b8 platform_window_info_get(PLATFORM_WINDOW window, PLATFORM_WINDOW_INFO* out_info) {
    WINDOW_SLOT* slot = slot_get(window);
    *out_info = (PLATFORM_WINDOW_INFO){0};
    if (!slot) return false;
    if (backend && backend->info_update) backend->info_update(window.index, &slot->info);
    *out_info = slot->info;
    return true;
}

INPUT_STATE* platform_window_input_get(PLATFORM_WINDOW window) {
    const WINDOW_SLOT* slot = slot_get(window);
    if (!slot) return 0;
    return window.index == 0 ? input_state_engine_get() : slot->input;
}

b8 platform_window_title_set(PLATFORM_WINDOW window, const char* title) {
    if (!slot_get(window) || !backend) return false;
    backend->title_set(window.index, title ? title : "");
    return true;
}

b8 platform_window_size_set(PLATFORM_WINDOW window, i32 width, i32 height) {
    const WINDOW_SLOT* slot = slot_get(window);
    if (!slot || !backend || width <= 0 || height <= 0) return false;
    return backend->size_set(window.index, size_limit(width, slot->min_width), size_limit(height, slot->min_height));
}

b8 platform_window_position_set(PLATFORM_WINDOW window, i32 x, i32 y) {
    return slot_get(window) && backend && backend->position_set(window.index, x, y);
}

b8 platform_window_move_begin(PLATFORM_WINDOW window) {
    return slot_get(window) && backend && backend->move_begin && backend->move_begin(window.index);
}

b8 platform_window_resize_begin(PLATFORM_WINDOW window, u32 edges) {
    // Opposite edges at once make no sense.
    const u32 x = edges & (PLATFORM_WINDOW_EDGE_LEFT | PLATFORM_WINDOW_EDGE_RIGHT), y = edges & (PLATFORM_WINDOW_EDGE_TOP | PLATFORM_WINDOW_EDGE_BOTTOM);
    if (!(x | y) || x == (PLATFORM_WINDOW_EDGE_LEFT | PLATFORM_WINDOW_EDGE_RIGHT) || y == (PLATFORM_WINDOW_EDGE_TOP | PLATFORM_WINDOW_EDGE_BOTTOM)) return false;
    return slot_get(window) && backend && backend->resize_begin && backend->resize_begin(window.index, x | y);
}

b8 platform_window_drag_begin(const PLATFORM_DRAG_PICTURE* picture) {
    if (!platform_windows_supported() || !backend->drag_begin || drag.state == PLATFORM_DRAG_ACTIVE) return false;
    drag_is_out = false;
    return backend->drag_begin(picture);
}

b8 platform_drag_out_begin(const PLATFORM_DRAG_CONTENT* content, const PLATFORM_DRAG_PICTURE* picture) {
    if (!platform_windows_supported() || !backend->drag_out_begin || drag.state == PLATFORM_DRAG_ACTIVE || !platform_drag_out_keep(content)) return false;
    drag_is_out = true;
    drag_is_for_own_windows = content->is_for_own_windows && content->file_count;
    return backend->drag_out_begin(picture);
}

PLATFORM_WINDOW_DRAG platform_window_drag_get(void) {
    const PLATFORM_WINDOW_DRAG now = drag;
    if (drag.state == PLATFORM_DRAG_DROPPED || drag.state == PLATFORM_DRAG_CANCELLED) memset(&drag, 0, sizeof(drag));
    return now;
}
