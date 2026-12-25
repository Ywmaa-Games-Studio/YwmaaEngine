/**
 * @file platform_window.h
 * @brief What all platforms share for windows (START Windows in platform.h): handles, events and limits. Internal to the
 * platform layer.
 *
 * Windows have an index here, below PLATFORM_WINDOWS_MAX. The main one is 0.
 */
#pragma once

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
    /** @brief As platform_get_handle_info, for the other windows. The renderer draws into it from now on. */
    void (*handle_info_get)(u32 index, u64* out_size, void* memory);
    /**
     * @brief A picture is about to be presented: ask the system to tell when it wants the next one, with
     * platform_window_frame_shown. False: it doesn't tell. May be 0, together with frame_cancel.
     */
    b8 (*frame_request)(u32 index);
    void (*frame_cancel)(u32 index);
    /** @brief As in platform.h. Each may be 0: not possible. */
    b8 (*move_begin)(u32 index);
    b8 (*resize_begin)(u32 index, u32 edges);
    b8 (*drag_begin)(const PLATFORM_DRAG_PICTURE* picture);
    /** @brief For what platform_drag_out.h keeps. */
    b8 (*drag_out_begin)(const PLATFORM_DRAG_PICTURE* picture);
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
// The same for a scale that changed alone. Gives the size in pixels with which the window is as big to the eye as before.
// False if it isn't open or has no size.
YAPI b8 platform_window_scale_changed(u32 index, f32 scale, u32* out_width, u32* out_height);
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

//START Loops of the system
// Windows moves and resizes a window in a loop of its own, which only returns when the user lets go. So platform_pump_messages
// doesn't return either, and frames have to run inside that loop.
/** @brief What runs a frame: the engine's, while its loop runs. 0: nothing. */
YAPI void platform_windows_frame_set(void (*frame)(void));
/**
 * @brief For the backends: runs a frame now, from inside platform_pump_messages. Does nothing inside a frame. The main
 * window's input state is current afterwards.
 */
YAPI void platform_windows_frame_run(void);
//END Loops of the system

/**
 * @brief Where to put a window so that the user can reach its title bar: unchanged if that is possible, else moved into the
 * area. For systems that open windows also where no screen is. All in the desktop's pixels, with the title bar at y.
 * @param width Of the window, with its frame. @param title_height How much of it has to be inside, from the top.
 * @param left The area of the screen that is next to it, without bars of the system. As top, right and bottom.
 */
YAPI void platform_window_place(i32* x, i32* y, i32 width, i32 title_height, i32 left, i32 top, i32 right, i32 bottom);

/** @brief What the system said about how the window looks. Backends may call it while they open the window. */
YAPI void platform_window_frame_changed(u32 index, b8 needs_title_bar, b8 is_maximized);

//START Dragging between windows
/** @brief The drag is at x, y of this window, in its framebuffer pixels. INVALID_ID: outside of the program's windows. */
YAPI void platform_window_drag_moved(u32 index, f32 x, f32 y);
/** @brief The same with a place on the desktop, where that is known. */
YAPI void platform_window_drag_moved_at(u32 index, f32 x, f32 y, i32 desktop_x, i32 desktop_y);
/** @brief Where platform_window_drag_moved said last. Nothing happens if there was no drag. */
YAPI void platform_window_drag_ended(b8 is_dropped);
YAPI b8 platform_window_drag_is_active(void);
/** @brief Another program took a copy of what is dragged out of this one. */
YAPI void platform_window_drag_copied(void);
//END Dragging between windows

//START When to draw
// A hidden window may never get its next image, and waiting for one would stop all the others. So with several windows
// open, only those that can be drawn are, and each at the rate of its own screen.
/** @brief The system showed the last picture, or is about to, and wants another one. */
YAPI void platform_window_frame_shown(u32 index);
/** @brief The user can't see any of it: it is minimized, or on another workspace. */
YAPI void platform_window_hidden_set(u32 index, b8 is_hidden);
/** @brief The system lost what the window showed, as X11 does with what was covered or minimized. */
YAPI void platform_window_picture_lost(u32 index);
/** @brief Counts platform_window_picture_lost for a window: if it changed, the same has to be drawn again. */
YAPI u32 platform_window_lost_count(u32 index);
/** @brief Whether the system wants a picture of it now. Always true for the main window while it is the only one. */
YAPI b8 platform_window_can_draw(PLATFORM_WINDOW window);
/** @brief Right before a renderer presents a picture. */
YAPI void platform_window_present_begin(PLATFORM_WINDOW window);
/** @brief Presenting failed, so the system won't tell when the picture was shown. */
YAPI void platform_window_present_failed(PLATFORM_WINDOW window);
/** @brief Changes with every platform_window_frame_shown. */
YAPI u32 platform_windows_shown_count(void);
/** @brief With the main one. */
YAPI u32 platform_windows_open_count(void);
/** @brief In framebuffer pixels, without asking the system. False if it is closed. */
YAPI b8 platform_window_size_get(PLATFORM_WINDOW window, u32* out_width, u32* out_height);
//END When to draw

//START For the renderer
/** @brief Called before the system's window goes away, to destroy what draws into it. 0: nobody. */
YAPI void platform_windows_release_set(void (*release)(PLATFORM_WINDOW window));
/**
 * @brief While a frame is being recorded. A window that closes meanwhile is closed for everyone else at once, but the
 * system's stays until this is set to false.
 */
YAPI void platform_windows_hold(b8 is_held);
//END For the renderer
