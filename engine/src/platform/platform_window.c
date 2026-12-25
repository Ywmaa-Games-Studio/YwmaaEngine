#include "platform_window.h"

#include <stdint.h>

#include "core/event.h"
#include "core/logger.h"
#include "platform/xr/platform_xr.h"

// In UI units; more than any screen, and few enough pixels for X11 at every scale.
#define WINDOW_SIZE_MAX 8192

typedef struct WINDOW_SLOT {
    b8 is_open;
    u32 generation;  // of the handle to it, or of the last one
    i32 min_width, min_height;
    PLATFORM_WINDOW_INFO info;
    INPUT_STATE* input;  // 0 for the main window, which has the engine's own
} WINDOW_SLOT;

static WINDOW_SLOT slots[PLATFORM_WINDOWS_MAX];
static const PLATFORM_WINDOW_BACKEND* backend = 0;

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
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        if (slots[i].is_open && i > 0) backend->close(i);
        slots[i].is_open = false;
        input_state_window_close(slots[i].input);
        slots[i].input = 0;
    }
    backend = 0;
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

void platform_window_focus_changed(u32 index, b8 has_focus) {
    slots[index].info.has_focus = has_focus;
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
//END For the platforms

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
    while (index < PLATFORM_WINDOWS_MAX && slots[index].is_open) ++index;
    if (index == PLATFORM_WINDOWS_MAX) {
        PRINT_WARNING("No more than %u windows can be open.", PLATFORM_WINDOWS_MAX);
        return PLATFORM_ERROR_LIMIT_REACHED;
    }

    PLATFORM_WINDOW_CONFIG checked = *config;
    if (!checked.title) checked.title = "";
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
    if (!backend->open(index, &checked)) {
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
    slot->is_open = false;
    backend->close(window.index);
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
