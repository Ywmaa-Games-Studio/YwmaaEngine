#pragma once

#include "core/event.h"
#include "defines.h"

struct INPUT_STATE;

typedef struct PLATFORM_SYSTEM_CONFIG {
    /** @brief application_name The name of the application. */
    const char* application_name;
    /** @brief x The initial x position of the main window. */
    i32 x;
    /** @brief y The initial y position of the main window.*/
    i32 y;
    /** @brief width The initial width of the main window. */
    i32 width;
    /** @brief height The initial height of the main window. */
    i32 height;
} PLATFORM_SYSTEM_CONFIG;

typedef struct DYNAMIC_LIBRARY_FUNCTION {
    const char* name;
    void* pfn;
} DYNAMIC_LIBRARY_FUNCTION;

typedef struct DYNAMIC_LIBRARY {
    const char* name;
    const char* filename;
    u64 internal_data_size;
    void* internal_data;
    u32 watch_id;

    // darray
    DYNAMIC_LIBRARY_FUNCTION* functions;
} DYNAMIC_LIBRARY;

typedef enum E_PLATFORM_ERROR_CODE {
    PLATFORM_ERROR_SUCCESS = 0,
    PLATFORM_ERROR_UNKNOWN = 1,
    PLATFORM_ERROR_FILE_NOT_FOUND = 2,
    PLATFORM_ERROR_FILE_LOCKED = 3,
    PLATFORM_ERROR_FILE_EXISTS = 4,
    PLATFORM_ERROR_UNSUPPORTED = 5,
    PLATFORM_ERROR_LIMIT_REACHED = 6
} E_PLATFORM_ERROR_CODE;

b8 platform_system_startup(u64* memory_requirement, void* state, void* config);

void platform_system_shutdown(void* platform_state);

b8 platform_pump_messages(void);

void* platform_allocate(u64 size, b8 aligned);
void platform_free(void* block, b8 aligned);
void* platform_zero_memory(void* block, u64 size);
void* platform_copy_memory(void* dest, const void* source, u64 size);
void* platform_set_memory(void* dest, i32 value, u64 size);

void platform_console_write(const char* message, u8 color);

f64 platform_get_absolute_time(void);

// Sleep on the thread for the provided ms. This blocks the main thread.
// Should only be used for giving time back to the OS for unused update power.
// Therefore it is not exported.
YAPI void platform_sleep(u64 ms);

/**
 * @brief Obtains the number of logical processor cores.
 *
 * @return The number of logical processor cores.
 */
i32 platform_get_processor_count(void);
/**
 * @brief Obtains the required memory amount for the main window's platform-specific handle data,
 * and optionally obtains a copy of that data. Call twice, once with memory=0
 * to obtain size, then a second time where memory = allocated block.
 *
 * @param out_size A pointer to hold the memory requirement.
 * @param memory Allocated block of memory.
 */
YAPI void platform_get_handle_info(u64* out_size, void* memory);

/**
 * @brief Loads a dynamic library.
 *
 * @param name The name of the library file, *excluding* the extension. Required.
 * @param out_library A pointer to hold the loaded library. Required.
 * @return True on success; otherwise false.
 */
YAPI b8 platform_dynamic_library_load(const char* name, DYNAMIC_LIBRARY* out_library);

/**
 * @brief Loads a library from exactly this file, such as a copy that was made for it, also if one with the same name is
 * loaded already. Its functions stay invisible to others.
 * @param path A full path of the system.
 * @param out_error What the system says if it fails. Can be 0.
 * @return False on the web, and if it can't be loaded, without a message in the log.
 */
YAPI b8 platform_dynamic_library_open(const char* path, DYNAMIC_LIBRARY* out_library, char* out_error, u64 error_size);

/**
 * @brief Unloads the given dynamic library.
 *
 * @param library A pointer to the loaded library. Required.
 * @return True on success; otherwise false.
 */
YAPI b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY* library);

/**
 * @brief Loads an exported function of the given name from the provided loaded library.
 *
 * @param name The function name to be loaded.
 * @param library A pointer to the library to load the function from.
 * @return True on success; otherwise false.
 */
YAPI b8 platform_dynamic_library_load_function(const char* name, DYNAMIC_LIBRARY* library);

/**
 * @brief Returns the file extension for the current platform.
 */
YAPI const char* platform_dynamic_library_extension(void);

/**
 * @brief Returns a file prefix for libraries for the current platform.
 */
YAPI const char* platform_dynamic_library_prefix(void);

/**
 * @brief Copies file at source to destination, optionally overwriting.
 * 
 * @param source The source file path.
 * @param dest The destination file path.
 * @param overwrite_if_exists Indicates if the file should be overwritten if it exists.
 * @return An error code indicating success or failure.
 */
YAPI E_PLATFORM_ERROR_CODE platform_copy_file(const char *source, const char *dest, b8 overwrite_if_exists);

/**
 * @brief Watch a file at the given path.
 *
 * @param file_path The file path. Required.
 * @param out_watch_id A pointer to hold the watch identifier.
 * @return True on success; otherwise false.
 */
YAPI b8 platform_watch_file(const char* file_path, u32* out_watch_id);

/**
 * @brief Stops watching the file with the given watch identifier.
 *
 * @param watch_id The watch identifier
 * @return True on success; otherwise false.
 */
YAPI b8 platform_unwatch_file(u32 watch_id);

/**
 * @brief Puts UTF-8 text on the system clipboard. A copy is also kept in the program, so
 * platforms without a reachable clipboard still paste it back.
 */
YAPI void platform_clipboard_set_text(const char* text, u32 length);

/**
 * @brief Asks for the clipboard's text. It arrives as EVENT_CODE_CLIPBOARD_TEXT, during this
 * call or a few frames later (X11, web). On web, the browser's own paste (Ctrl+V) sends the
 * event too, without a request.
 */
YAPI void platform_clipboard_request_text(void);

typedef enum E_PLATFORM_CURSOR {
    PLATFORM_CURSOR_ARROW = 0,
    PLATFORM_CURSOR_TEXT,
    PLATFORM_CURSOR_HAND,
    PLATFORM_CURSOR_RESIZE_HORIZONTAL,
    PLATFORM_CURSOR_RESIZE_VERTICAL,
    PLATFORM_CURSOR_MOVE,
    PLATFORM_CURSOR_CROSSHAIR,
    PLATFORM_CURSOR_NOT_ALLOWED,
    PLATFORM_CURSOR_RESIZE_NWSE,  // from the top left to the bottom right
    PLATFORM_CURSOR_RESIZE_NESW,
    PLATFORM_CURSOR_COUNT
} E_PLATFORM_CURSOR;

/**
 * @brief Sets the mouse cursor's shape over the window (the one whose input state is current). Cheap to call every frame: nothing happens
 * while the shape stays the same. Does nothing on Android.
 */
YAPI void platform_cursor_set(E_PLATFORM_CURSOR cursor);

/**
 * @brief For the input system, every frame; others use input_mouse_lock. While locked the cursor is
 * hidden, and the platform sends input_process_mouse_motion instead of positions.
 * @return Whether the mouse is locked now, which can come later than asked for, or never.
 */
b8 platform_mouse_lock(b8 lock);

//START Text input
/** @brief What a text field takes, for the on-screen keyboard to show fitting keys. */
typedef enum E_PLATFORM_TEXT_INPUT_TYPE {
    PLATFORM_TEXT_INPUT_TYPE_TEXT = 0,
    PLATFORM_TEXT_INPUT_TYPE_NUMBER,
    PLATFORM_TEXT_INPUT_TYPE_PASSWORD,
    PLATFORM_TEXT_INPUT_TYPE_EMAIL,
    PLATFORM_TEXT_INPUT_TYPE_URL
} E_PLATFORM_TEXT_INPUT_TYPE;

typedef struct PLATFORM_TEXT_INPUT {
    /** @brief The caret in the window, in pixels, for windows that belong next to it. */
    f32 caret_x, caret_y, caret_width, caret_height;
    E_PLATFORM_TEXT_INPUT_TYPE type;
    b8 is_multiline;
} PLATFORM_TEXT_INPUT;

/**
 * @brief Call every frame while a text field has keyboard focus, and with 0 when none has. Cheap
 * when nothing changed. Shows and hides the on-screen keyboard.
 *
 * Typed text arrives as EVENT_CODE_KEY_CHAR, and what is still being composed with
 * EVENT_CODE_TEXT_COMPOSITION. The keyboard also corrects words it typed before: that arrives as
 * presses of the arrow keys and Backspace.
 */
YAPI void platform_text_input_set(const PLATFORM_TEXT_INPUT* request);
/**
 * @brief Call when something other than typing moved the caret, changed the text or moved the focus
 * to another text field. Drops what is being composed: to keep it, insert it into the text first.
 * Also brings back an on-screen keyboard that the user closed.
 */
YAPI void platform_text_input_cancel(void);
/** @brief How much of the window's bottom the on-screen keyboard covers, in pixels. See EVENT_CODE_KEYBOARD_INSET. */
YAPI u32 platform_keyboard_inset_get(void);
//END Text input

//START Windows
// The main window is there from the start; these open more, where the platform can (Linux and Windows so far). Only on the main thread.
// They have one plain color until the program draws into them, with RENDER_PACKET.windows.
//
// Each has an input state of its own (input.h), with its own mouse position, held keys and keymaps. platform_cursor_set,
// platform_text_input_*, platform_clipboard_request_text and platform_file_drag_get are about the window whose state is
// current, too; by default that is the main one. Gamepads, XR and mouse lock belong to the main window.

/** @brief A window. Once it is closed, the functions below return false for it and do nothing. */
typedef struct PLATFORM_WINDOW {
    u32 index;
    u32 generation;  // never 0 for a window
} PLATFORM_WINDOW;

#define PLATFORM_WINDOW_NONE ((PLATFORM_WINDOW){0, 0})

static inline b8 platform_window_equal(PLATFORM_WINDOW a, PLATFORM_WINDOW b) {
    return a.index == b.index && a.generation == b.generation;
}

/** @brief What EVENT_CODE_WINDOW_INPUT carries. */
typedef struct WINDOW_INPUT_EVENT {
    PLATFORM_WINDOW window;
    /** @brief What happened, such as EVENT_CODE_KEY_PRESSED. */
    u16 code;
    /** @brief As described at that code. Positions are in this window's framebuffer pixels. */
    EVENT_CONTEXT data;
} WINDOW_INPUT_EVENT;

typedef struct PLATFORM_WINDOW_CONFIG {
    const char* title;  // UTF-8
    /** @brief In UI units, so it is as big to the eye on every screen. 0: 640 x 480. */
    i32 width, height;
    /** @brief The user can't make it smaller, in UI units. 0: no limit. */
    i32 min_width, min_height;
    /** @brief Whether x and y are used. Only a wish, and Wayland ignores it. */
    b8 has_position;
    i32 x, y;
    /** @brief A window that this one belongs to, such as a dialog to what it asks about: it stays in front of it. PLATFORM_WINDOW_NONE: none. */
    PLATFORM_WINDOW owner;
} PLATFORM_WINDOW_CONFIG;

typedef struct PLATFORM_WINDOW_INFO {
    /** @brief In framebuffer pixels. 0 while minimized, on Windows and macOS. */
    u32 width, height;
    /** @brief Framebuffer pixels per UI unit, for the screen it is on. */
    f32 scale;
    /** @brief Whether x and y are known: on X11 and Windows, never on Wayland. */
    b8 position_known;
    /** @brief Top left of what the program draws, in the desktop's pixels. */
    i32 x, y;
    b8 has_focus;
    /** @brief False where the system doesn't tell, as on Wayland. */
    b8 is_minimized;
    /** @brief Or fullscreen. False where the system doesn't tell, as on X11. */
    b8 is_maximized;
    /**
     * @brief The system draws no title bar and expects the program to: on Wayland where the compositor leaves that to programs,
     * as GNOME's does. Always false for the main window.
     */
    b8 needs_title_bar;
} PLATFORM_WINDOW_INFO;

/** @brief Whether platform_window_open can work: not on the web, on phones, in VR or without a window system. */
YAPI b8 platform_windows_supported(void);
YAPI PLATFORM_WINDOW platform_window_main_get(void);
/**
 * @brief Opens a window. Its size and scale may still change right after, which EVENT_CODE_WINDOW_RESIZED tells.
 * @return PLATFORM_ERROR_UNSUPPORTED, PLATFORM_ERROR_LIMIT_REACHED (16 windows, with the main one), or PLATFORM_ERROR_UNKNOWN
 * if the system refused. out_window is PLATFORM_WINDOW_NONE then.
 */
YAPI E_PLATFORM_ERROR_CODE platform_window_open(const PLATFORM_WINDOW_CONFIG* config, PLATFORM_WINDOW* out_window);
/** @brief Closes it at once and sends EVENT_CODE_WINDOW_CLOSED. Not the main window: send EVENT_CODE_APPLICATION_QUIT. */
YAPI b8 platform_window_close(PLATFORM_WINDOW window);
YAPI b8 platform_window_is_open(PLATFORM_WINDOW window);
/** @brief Asks the system on X11, so rather once per frame than for every widget. */
YAPI b8 platform_window_info_get(PLATFORM_WINDOW window, PLATFORM_WINDOW_INFO* out_info);
/**
 * @brief The window's input, for input_state_set_current. Set 0 when done, for the main window's. The engine updates it, and it
 * can't be destroyed. Don't keep it: it is gone soon after the window closes.
 * @return 0 for a closed window.
 */
YAPI struct INPUT_STATE* platform_window_input_get(PLATFORM_WINDOW window);
YAPI b8 platform_window_title_set(PLATFORM_WINDOW window, const char* title);
/**
 * @brief In UI units, and not below the minimum. EVENT_CODE_WINDOW_RESIZED follows, unless the system refuses.
 * @return False also when it can't be resized now, such as while it is maximized on Wayland.
 */
YAPI b8 platform_window_size_set(PLATFORM_WINDOW window, i32 width, i32 height);
/** @brief In what PLATFORM_WINDOW_INFO gives, to put a window back. False on Wayland. */
YAPI b8 platform_window_position_set(PLATFORM_WINDOW window, i32 x, i32 y);
//START Moving, and dragging between windows
typedef enum E_PLATFORM_WINDOW_EDGE {
    PLATFORM_WINDOW_EDGE_LEFT = 0x01,
    PLATFORM_WINDOW_EDGE_RIGHT = 0x02,
    PLATFORM_WINDOW_EDGE_TOP = 0x04,
    PLATFORM_WINDOW_EDGE_BOTTOM = 0x08
} E_PLATFORM_WINDOW_EDGE;

/**
 * @brief While a button or finger is down in the window: from now on it moves the window. For a title bar that the program
 * draws, see PLATFORM_WINDOW_INFO.needs_title_bar.
 * @return False where the system's own title bar does that, as on X11.
 */
YAPI b8 platform_window_move_begin(PLATFORM_WINDOW window);
/** @brief The same for its size. edges: E_PLATFORM_WINDOW_EDGE, one or two that meet. */
YAPI b8 platform_window_resize_begin(PLATFORM_WINDOW window, u32 edges);

/** @brief What follows the pointer during a drag. */
typedef struct PLATFORM_DRAG_PICTURE {
    u32 width, height;
    const u8* pixels;  // 8-bit RGBA, colors multiplied by alpha, row by row
    i32 x, y;          // of its top left corner, from the pointer
} PLATFORM_DRAG_PICTURE;

typedef enum E_PLATFORM_DRAG_STATE {
    PLATFORM_DRAG_NONE = 0,
    PLATFORM_DRAG_ACTIVE,
    PLATFORM_DRAG_DROPPED,
    PLATFORM_DRAG_CANCELLED
} E_PLATFORM_DRAG_STATE;

typedef struct PLATFORM_WINDOW_DRAG {
    E_PLATFORM_DRAG_STATE state;
    /** @brief The one it is over, PLATFORM_WINDOW_NONE outside of the program's windows. */
    PLATFORM_WINDOW window;
    f32 x, y;  // in its framebuffer pixels
    /** @brief Whether desktop_x and desktop_y, the desktop's pixels, are known: never on Wayland. */
    b8 desktop_known;
    i32 desktop_x, desktop_y;
    /** @brief From platform_drag_out_begin. */
    b8 is_out;
    /**
     * @brief With is_out and PLATFORM_DRAG_DROPPED: another program took a copy. Without it, it was dropped in window, or
     * window is PLATFORM_WINDOW_NONE and the other program never said what it did.
     */
    b8 is_copied;
} PLATFORM_WINDOW_DRAG;

/**
 * @brief While the left button or a finger is down in one of the windows: drags something of the program that only its own
 * windows take, such as a tab. EVENT_CODE_WINDOW_DRAG tells when platform_window_drag_get changes. On Wayland the window it
 * was pressed in loses the press (EVENT_CODE_INPUT_CANCELLED) once the drag begins.
 * @return False if the system can't. It may also refuse later, and then nothing happens and the press goes on.
 */
YAPI b8 platform_window_drag_begin(const PLATFORM_DRAG_PICTURE* picture);
/**
 * @brief Where the drag is, or how it ended, which is only told once. On Wayland, a drag that the user cancels outside of the
 * program's windows can't be told from one that is dropped there.
 */
YAPI PLATFORM_WINDOW_DRAG platform_window_drag_get(void);

/** @brief What other programs get. They choose: a file manager takes the files, a text editor the text. */
typedef struct PLATFORM_DRAG_CONTENT {
    const char* const* files;  // full paths of files or folders, in UTF-8
    u32 file_count;
    const char* text;  // 0: none
    /** @brief The program's own windows get the files as if they came from a file manager (platform_file_drop.h). */
    b8 is_for_own_windows;
} PLATFORM_DRAG_CONTENT;

/**
 * @brief The same as platform_window_drag_begin, but other programs take it, too: they get a copy. The end of the drag comes
 * when the other program is done with it, a moment after the user let go.
 * @return False if the system can't, which is so on web and Android, on Windows with a finger or pen, and while the program
 * that the last one was dropped on hasn't answered.
 */
YAPI b8 platform_drag_out_begin(const PLATFORM_DRAG_CONTENT* content, const PLATFORM_DRAG_PICTURE* picture);
//END Moving, and dragging between windows
/** @brief platform_get_handle_info for any window. For renderers: from then on the window shows only what they draw. */
YAPI b8 platform_window_handle_info_get(PLATFORM_WINDOW window, u64* out_size, void* memory);
//END Windows

//START Display
/**
 * @brief Framebuffer pixels per UI unit, as the user set it for the screen the main window is on: 1 on an
 * ordinary monitor, 2 on a dense one. Cheap. When it changes, EVENT_CODE_RESIZED follows.
 */
YAPI f32 platform_display_scale_get(void);
/**
 * @brief How much of the window's edges a notch, rounded corners or system bars cover, in
 * framebuffer pixels. The window is drawn under them, but keep text and controls out. Cheap.
 */
YAPI void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom);
//END Display

// Linux platform layer
#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)
// Track which platform backend is active
typedef enum E_PLATFORM_BACKEND {
    PLATFORM_BACKEND_NONE,
    PLATFORM_BACKEND_WAYLAND,
    PLATFORM_BACKEND_X11
} E_PLATFORM_BACKEND;

YAPI E_PLATFORM_BACKEND platform_get_linux_active_display_protocol(void);
#endif

// Android platform layer
#if defined(YPLATFORM_ANDROID)
/**
 * @brief Hands the native_app_glue `struct android_app*` to the platform layer.
 * Must be called from android_main before the engine starts. This also changes the
 * working directory to the app's internal storage, where assets are extracted.
 *
 * @param app The `struct android_app*` passed to android_main.
 */
YAPI void platform_android_set_app(void* app);

/**
 * @brief Reads a string extra from the Intent that launched the app,
 * e.g. `adb shell am start ... --es renderer WEBGPU`.
 *
 * @param name The extra's name.
 * @param out_value A buffer to hold the value.
 * @param out_size The size of out_value, in bytes.
 * @return True if the extra exists; otherwise false.
 */
YAPI b8 platform_android_get_launch_extra(const char* name, char* out_value, u32 out_size);
#endif
