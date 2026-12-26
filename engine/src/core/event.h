#pragma once

#include "defines.h"

typedef struct EVENT_CONTEXT {
    // 128 bytes
    union {
        i64 i64[2];
        u64 u64[2];
        f64 f64[2];

        i32 i32[4];
        u32 u32[4];
        f32 f32[4];

        i16 i16[8];
        u16 u16[8];

        i8 i8[16];
        u8 u8[16];

        char c[16];
    } data;
} EVENT_CONTEXT;

// Should return true if handled.
typedef b8 (*PFN_on_event)(u16 code, void* sender, void* listener_instance, EVENT_CONTEXT data);

b8 event_system_init(u64* memory_requirement, void* state, void* config);
void event_system_shutdown(void* state);

/**
 * Register to listen for when events are sent with the provided code. Events with duplicate
 * listener/callback combos will not be registered again and will cause this to return false.
 * @param code The event code to listen for.
 * @param listener A pointer to a listener instance. Can be 0/NULL.
 * @param on_event The callback function pointer to be invoked when the event code is fired.
 * @returns true if the event is successfully registered; otherwise false.
 */
YAPI b8 event_register(u16 code, void* listener, PFN_on_event on_event);

/**
 * Unregister from listening for when events are sent with the provided code. If no matching
 * registration is found, this function returns false.
 * @param code The event code to stop listening for.
 * @param listener A pointer to a listener instance. Can be 0/NULL.
 * @param on_event The callback function pointer to be unregistered.
 * @returns true if the event is successfully unregistered; otherwise false.
 */
YAPI b8 event_unregister(u16 code, void* listener, PFN_on_event on_event);

/**
 * Fires an event to listeners of the given code. If an event handler returns 
 * true, the event is considered handled and is not passed on to any more listeners.
 * @param code The event code to fire.
 * @param sender A pointer to the sender. Can be 0/NULL.
 * @param data The event data.
 * @returns true if handled, otherwise false.
 */
YAPI b8 event_fire(u16 code, void* sender, EVENT_CONTEXT context);

// System internal event codes. Application should use codes beyond 255.
typedef enum E_SYSTEM_EVENT_CODE {
    // Shuts the application down on the next frame.
    EVENT_CODE_APPLICATION_QUIT = 0x01,

    // Keyboard key pressed.
    /* Context usage:
     * u16 key_code = data.data.u16[0];
     */
    EVENT_CODE_KEY_PRESSED = 0x02,

    // Keyboard key released.
    /* Context usage:
     * u16 key_code = data.data.u16[0];
     */
    EVENT_CODE_KEY_RELEASED = 0x03,

    // Mouse button pressed.
    /* Context usage:
     * u16 button = data.data.u16[0];
     */
    EVENT_CODE_BUTTON_PRESSED = 0x04,

    // Mouse button released.
    /* Context usage:
     * u16 button = data.data.u16[0];
     */
    EVENT_CODE_BUTTON_RELEASED = 0x05,

    // Mouse moved.
    /* Context usage:
     * u16 x = data.data.i16[0];
     * u16 y = data.data.i16[1];
     */
    EVENT_CODE_MOUSE_MOVED = 0x06,

    // Mouse wheel or touchpad scrolled. 1 is one step of a normal wheel.
    /* Context usage:
     * i8 steps = data.data.i8[0]; whole vertical steps, up is positive; 0 when they aren't complete yet
     * f32 x = data.data.f32[1]; fractions included, right is positive
     * f32 y = data.data.f32[2]; up is positive
     */
    EVENT_CODE_MOUSE_WHEEL = 0x07,

    // Resized/resolution changed from the OS. Only the main window; see EVENT_CODE_WINDOW_RESIZED.
    /* Context usage:
     * u16 width = data.data.u16[0];
     * u16 height = data.data.u16[1];
     */
    EVENT_CODE_RESIZED = 0x08,

    // Change the render mode for debugging purposes.
    /* Context usage:
     * i32 mode = context.data.i32[0];
     */
    EVENT_CODE_SET_RENDER_MODE = 0x0A,

    EVENT_CODE_DEBUG0 = 0x10,
    EVENT_CODE_DEBUG1 = 0x11,
    EVENT_CODE_DEBUG2 = 0x12,
    EVENT_CODE_DEBUG3 = 0x13,
    EVENT_CODE_DEBUG4 = 0x14,

    /** @brief The hovered-over object id, if there is one.
     * Context usage:
     * i32 id = context.data.u32[0]; - will be INVALID ID if nothing is hovered over.
     */
    EVENT_CODE_OBJECT_HOVER_ID_CHANGED = 0x15,

    /** 
     * @brief An event fired by the renderer backend to indicate when any render targets
     * associated with the default window resources need to be refreshed (i.e. a window resize)
     */
    EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED = 0x16,

    /**
     * @brief An event fired by the yvar system when a yvar has been updated.
     */
    EVENT_CODE_YVAR_CHANGED = 0x17,

    /**
     * @brief An event fired when a watched file has been written to.
     * Context usage:
     * u32 watch_id = context.data.u32[0];
     */
    EVENT_CODE_WATCHED_FILE_WRITTEN = 0X18,

    /**
     * @brief An event fired when a watched file has been removed.
     * Context usage:
     * u32 watch_id = context.data.u32[0];
     */
    EVENT_CODE_WATCHED_FILE_DELETED = 0x19,

    /**
     * @brief A finger touched the screen.
     * Context usage:
     * i16 x = context.data.i16[0];
     * i16 y = context.data.i16[1];
     * u32 touch_id = context.data.u32[1];
     */
    EVENT_CODE_TOUCH_PRESSED = 0x1A,

    /**
     * @brief A finger moved on the screen.
     * Context usage: same as EVENT_CODE_TOUCH_PRESSED.
     */
    EVENT_CODE_TOUCH_MOVED = 0x1B,

    /**
     * @brief A finger left the screen (or the touch was cancelled).
     * Context usage: same as EVENT_CODE_TOUCH_PRESSED.
     */
    EVENT_CODE_TOUCH_RELEASED = 0x1C,

    /**
     * @brief Text typed: one Unicode codepoint, after the keyboard layout (and IME, where the
     * platform has one). Control characters are not sent. Repeats while the key is held.
     * Context usage:
     * u32 codepoint = data.data.u32[0];
     */
    EVENT_CODE_KEY_CHAR = 0x1D,

    /**
     * @brief A held key repeats (after the repeat delay, at the repeat rate). Sent for every
     * key but modifiers; keymaps ignore it unless input_key_repeats_enable(true).
     * Context usage:
     * u16 key_code = data.data.u16[0];
     */
    EVENT_CODE_KEY_REPEATED = 0x1E,

    /**
     * @brief Text from the system clipboard, after platform_clipboard_request_text (or a paste
     * the platform started itself, as on web).
     * Context usage:
     * const char* utf8 = (const char*)data.data.u64[0]; valid only during the event
     * u32 length = data.data.u32[2]; bytes
     */
    EVENT_CODE_CLIPBOARD_TEXT = 0x1F,

    /**
     * @brief Everything held is about to be released by the engine, not by the user: the window
     * lost focus, or a replay started or ended. The RELEASED events follow right after, so drop
     * presses in progress here instead of finishing them (no click, no drop).
     * No context.
     */
    EVENT_CODE_INPUT_CANCELLED = 0x20,

    /**
     * @brief A gamepad was plugged in or removed. See input_gamepad_info.
     * Context usage:
     * u32 index = context.data.u32[0];
     */
    EVENT_CODE_GAMEPAD_CONNECTED = 0x21,
    EVENT_CODE_GAMEPAD_DISCONNECTED = 0x22,

    /**
     * @brief A gamepad button was pressed or released.
     * Context usage:
     * u16 button = context.data.u16[0]; (E_GAMEPAD_BUTTONS)
     * u16 index = context.data.u16[1];
     */
    EVENT_CODE_GAMEPAD_BUTTON_PRESSED = 0x23,
    EVENT_CODE_GAMEPAD_BUTTON_RELEASED = 0x24,

    /**
     * @brief The text being composed changed, or ended (it is empty then). It isn't typed yet: show it
     * at the caret, and read it with input_get_composition. When it is accepted, it ends first and
     * then arrives as EVENT_CODE_KEY_CHAR.
     * No context.
     */
    EVENT_CODE_TEXT_COMPOSITION = 0x25,

    /**
     * @brief The on-screen keyboard now covers another part of the window. See platform_keyboard_inset_get.
     * No context.
     */
    EVENT_CODE_KEYBOARD_INSET = 0x26,

    /**
     * @brief Files are being dragged over the window, or left it: platform_file_drag_get says which.
     * Context usage:
     * f32 x = context.data.f32[0];
     * f32 y = context.data.f32[1];
     */
    EVENT_CODE_FILES_DRAGGED = 0x28,

    /**
     * @brief Files were dropped on the window. Read them with platform_dropped_file_get.
     * Context usage:
     * f32 x = context.data.f32[0];
     * f32 y = context.data.f32[1];
     * u32 count = context.data.u32[2];
     */
    EVENT_CODE_FILES_DROPPED = 0x29,

    /**
     * @brief Two fingers pinch or turn on a touchpad: it began, changed or ended. See input_get_touchpad_pinch.
     * Context usage, what changed since the last one:
     * f32 pan_x = context.data.f32[0];
     * f32 pan_y = context.data.f32[1];
     * f32 scale = context.data.f32[2];
     * f32 rotation = context.data.f32[3];
     */
    EVENT_CODE_TOUCHPAD_PINCH = 0x2A,

    /**
     * @brief The user wants to close a window. Return true to keep it open, for example to ask about unsaved changes first.
     * Otherwise it closes, and with the main window the program ends.
     * Context usage, for this and the next two:
     * PLATFORM_WINDOW window = {context.data.u32[0], context.data.u32[1]};
     */
    EVENT_CODE_WINDOW_CLOSE_REQUESTED = 0x2B,

    /**
     * @brief A window was closed, by the user or the program, and its handle is stale: only compare it. Not sent for the main
     * window, or when the program ends.
     */
    EVENT_CODE_WINDOW_CLOSED = 0x2C,

    /**
     * @brief A window's size or scale changed. The main window also sends EVENT_CODE_RESIZED.
     * Context usage, after the window:
     * u16 width = context.data.u16[4]; framebuffer pixels
     * u16 height = context.data.u16[5];
     * f32 scale = context.data.f32[3]; framebuffer pixels per UI unit
     */
    EVENT_CODE_WINDOW_RESIZED = 0x2D,

    /**
     * @brief Input in a window other than the main one: any event about keys, text, the mouse, touches, pinches, files or the
     * clipboard. Those codes themselves are only sent for the main window. While it is sent, the window's input state is
     * current, so input_* functions answer for that window.
     * Context usage:
     * const WINDOW_INPUT_EVENT* event = (const WINDOW_INPUT_EVENT*)data.data.u64[0]; valid only during the event (platform.h)
     */
    EVENT_CODE_WINDOW_INPUT = 0x2E,

    /** @brief What platform_window_drag_get gives has changed. No context. */
    EVENT_CODE_WINDOW_DRAG = 0x2F,

    /**
     * @brief The user is done with a file dialog (platform_shell.h). The paths are in platform_file_dialog_path_get, only
     * during this event.
     * Context usage:
     * u32 request = context.data.u32[0]; as platform_file_dialog_open gave
     * u32 result = context.data.u32[1]; (E_PLATFORM_FILE_DIALOG_RESULT)
     * u32 count = context.data.u32[2];
     * u32 purpose = context.data.u32[3]; as in PLATFORM_FILE_DIALOG_CONFIG
     */
    EVENT_CODE_FILE_DIALOG = 0x30,

    /**
     * @brief A notification was clicked, or is gone.
     * Context usage:
     * u32 id = context.data.u32[0]; as platform_notification_show gave
     * u32 what = context.data.u32[1]; (E_PLATFORM_NOTIFICATION_EVENT)
     */
    EVENT_CODE_NOTIFICATION = 0x31,

    /**
     * @brief The program's icon in the tray was clicked, or an item of its menu.
     * Context usage:
     * u32 item = context.data.u32[0]; PLATFORM_TRAY_ITEM.id, 0 for the icon itself
     */
    EVENT_CODE_TRAY = 0x32,

    /** @brief What platform_shell_support_get gives has changed. No context. */
    EVENT_CODE_SHELL_SUPPORT = 0x33,

    /** @brief What platform_appearance_get gives has changed. No context. */
    EVENT_CODE_APPEARANCE = 0x34,

    /**
     * @brief A file the user chose was saved, or couldn't be (filesystem.h). filesystem_saved_path_get gives which one.
     * Context usage:
     * u32 result = context.data.u32[0]; (E_FILE_SAVE_RESULT)
     */
    EVENT_CODE_FILE_SAVED = 0x35,

    /**
     * @brief filesystem_read_async is done.
     * Context usage:
     * u32 request = context.data.u32[0];
     * b8 is_read = context.data.u32[1]; false: the file isn't there, or can't be read
     * u64 bytes = context.data.u64[1]; how many were read
     */
    EVENT_CODE_FILE_READ = 0x36,

    /**
     * @brief A file of file_watch_add (io/file_watch.h) was written, made or removed.
     * Context usage:
     * u32 watch = context.data.u32[0];
     */
    EVENT_CODE_FILE_CHANGED = 0x37,

    MAX_EVENT_CODE = 0xFF
} E_SYSTEM_EVENT_CODE;
