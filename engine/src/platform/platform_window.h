/**
 * @file platform_window.h
 * @brief What all platforms share for windows (START Windows in platform.h): handles, events and limits. Internal to the
 * platform layer.
 *
 * Windows have an index here, below PLATFORM_WINDOWS_MAX. The main one is 0.
 */
#pragma once

#include "input/input.h"
#include "platform.h"

#define PLATFORM_WINDOWS_MAX 16

/** @brief What a platform does for windows. Sizes and positions are as in platform.h, and already checked. */
typedef struct PLATFORM_WINDOW_BACKEND {
    /** @brief False: logged by the backend. It must not send events; they come with the next platform_pump_messages. */
    b8 (*open)(u32 index, const PLATFORM_WINDOW_CONFIG* config);
    /** @brief Never for the main window. Can be called from inside the backend's own event handlers. */
    void (*close)(u32 index);
    void (*title_set)(u32 index, const char* title);
    b8 (*size_set)(u32 index, i32 width, i32 height);
    b8 (*position_set)(u32 index, i32 x, i32 y);
    /** @brief Fills in what the platform isn't told by events. May be 0. */
    void (*info_update)(u32 index, PLATFORM_WINDOW_INFO* info);
} PLATFORM_WINDOW_BACKEND;

/**
 * @brief The main window exists from now on. Before the platform sends events.
 * @param backend 0: there can't be more windows, and the main one can't be changed.
 */
YAPI void platform_windows_start(const PLATFORM_WINDOW_BACKEND* backend);
/** @brief Closes all but the main window, without events. Every handle is stale then. */
YAPI void platform_windows_stop(void);

/**
 * @brief A window has this size now, in framebuffer pixels, and this scale. Sends EVENT_CODE_WINDOW_RESIZED if that is new,
 * and for the main window always EVENT_CODE_RESIZED. 0 x 0: it is minimized.
 */
YAPI void platform_window_resized(u32 index, u32 width, u32 height, f32 scale);
YAPI void platform_window_focus_changed(u32 index, b8 has_focus);
/**
 * @brief Before any input_process_*, platform_touch_*, platform_pen_* and platform_files_* call that isn't for the main window:
 * makes the window's input state current. Go back to 0, the main one, before platform_pump_messages returns.
 * @return False, and nothing changes, if it isn't open. INVALID_ID is allowed.
 */
YAPI b8 platform_window_input_use(u32 index);
/** @brief The window whose input state is current, 0 for states without one. INVALID_ID if it has closed. */
YAPI u32 platform_window_input_index(void);
/** @brief Sends an event to the window whose input state is current: as it is for the main one, else as EVENT_CODE_WINDOW_INPUT. */
YAPI b8 platform_window_input_event(u16 code, EVENT_CONTEXT data);
/**
 * @brief The user wants to close a window. Asks the listeners, and closes it unless they object.
 * @return True if it was the main window and the program should end.
 */
YAPI b8 platform_window_close_requested(u32 index);
