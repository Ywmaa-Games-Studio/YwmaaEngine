#include "platform/platform.h"

// Windows Platform Layer.
#if YPLATFORM_WINDOWS

#include "core/logger.h"
#include "input/input.h"
#include "core/event.h"
#include "core/ythread.h"
#include "core/ymutex.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <stdlib.h>
#include <math.h>
#include "platform/platform_access.h"
#include "platform/platform_clipboard.h"
#include "platform/platform_file_drop.h"
#include "platform/platform_gamepad.h"
#include "platform/pen_pointer.h"
#include "platform/platform_pen.h"
#include "platform/platform_pinch.h"
#include "platform/platform_touch.h"
#include "platform/win32_input_method.h"

typedef struct WIN32_HANDLE_INFO {
    HINSTANCE h_instance;
    HWND hwnd;
} WIN32_HANDLE_INFO;

typedef struct WIN32_FILE_WATCH {
    u32 id;
    const char *file_path;
    FILETIME last_write_time;
} WIN32_FILE_WATCH;
typedef struct PLATFORM_STATE {
    WIN32_HANDLE_INFO handle;
    CONSOLE_SCREEN_BUFFER_INFO std_output_csbi;
    CONSOLE_SCREEN_BUFFER_INFO err_output_csbi;
    // darray
    WIN32_FILE_WATCH *watches;
    b8 mouse_locked;
    POINT mouse_lock_point;    // on the screen
    POINT mouse_raw_absolute;  // the last one, from devices that send positions
    b8 mouse_raw_absolute_known;
} PLATFORM_STATE;

static PLATFORM_STATE *state_ptr;
static f32 display_scale = 1.0f;
static E_PLATFORM_CURSOR cursor_shape = PLATFORM_CURSOR_ARROW;  // as last asked for

// Clock
static f64 clock_frequency;
static LARGE_INTEGER start_time;

static void platform_update_watches(void);

LRESULT CALLBACK win32_process_message(HWND hwnd, u32 msg, WPARAM w_param, LPARAM l_param);

//START Display
f32 platform_display_scale_get(void) {
    return display_scale;
}

void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom) {
    *out_left = *out_top = *out_right = *out_bottom = 0.0f;
}

// Asks Windows for real pixels, instead of having it enlarge the picture on a dense screen. Call before
// making a window. Loaded by hand: Windows before 10 (1703) doesn't have it.
static void dpi_awareness_set(void) {
    typedef BOOL(WINAPI * PFN_AWARENESS_SET)(HANDLE);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    PFN_AWARENESS_SET awareness_set = user32 ? (PFN_AWARENESS_SET)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext") : 0;
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    if (!awareness_set || !awareness_set((HANDLE)(LONG_PTR)-4)) SetProcessDPIAware();
}

static f32 window_scale_get(HWND window) {
    typedef UINT(WINAPI * PFN_WINDOW_DPI)(HWND);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    PFN_WINDOW_DPI window_dpi = user32 ? (PFN_WINDOW_DPI)(void*)GetProcAddress(user32, "GetDpiForWindow") : 0;
    UINT dpi = window && window_dpi ? window_dpi(window) : 0;
    if (!dpi) {
        HDC screen = GetDC(0);
        dpi = screen ? (UINT)GetDeviceCaps(screen, LOGPIXELSX) : 96;
        if (screen) ReleaseDC(0, screen);
    }
    return dpi ? (f32)dpi / 96.0f : 1.0f;
}
//END Display

void clock_setup(void) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    clock_frequency = 1.0 / (f64)frequency.QuadPart;
    QueryPerformanceCounter(&start_time);
}

b8 platform_system_startup(u64 *memory_requirement, void *state, void *config) {
    PLATFORM_SYSTEM_CONFIG* typed_config = (PLATFORM_SYSTEM_CONFIG*)config;
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }
    state_ptr = state;
    state_ptr->handle.h_instance = GetModuleHandleA(0);

    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &state_ptr->std_output_csbi);
    GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &state_ptr->err_output_csbi);

    dpi_awareness_set();
    display_scale = window_scale_get(0);

    // Setup and register window class.
    HICON icon = LoadIcon(state_ptr->handle.h_instance, IDI_APPLICATION);
    // A Unicode window, so WM_CHAR carries UTF-16 rather than the system code page.
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_DBLCLKS;  // Get double-clicks
    wc.lpfnWndProc = win32_process_message;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = state_ptr->handle.h_instance;
    wc.hIcon = icon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);  // over the client area, WM_SETCURSOR sets it
    wc.hbrBackground = NULL;                   // Transparent
    wc.lpszClassName = L"YWMAA_window_class";

    if (!RegisterClassW(&wc)) {
        MessageBoxA(0, "Window registration failed", "Error", MB_ICONEXCLAMATION | MB_OK);
        return false;
    }

    // Create window
    u32 client_x = typed_config->x;
    u32 client_y = typed_config->y;
    // As big to the eye as on an ordinary screen.
    u32 client_width = (u32)((f32)typed_config->width * display_scale + 0.5f);
    u32 client_height = (u32)((f32)typed_config->height * display_scale + 0.5f);

    u32 window_x = client_x;
    u32 window_y = client_y;
    u32 window_width = client_width;
    u32 window_height = client_height;

    u32 window_style = WS_OVERLAPPED | WS_SYSMENU | WS_CAPTION;
    u32 window_ex_style = WS_EX_APPWINDOW;

    window_style |= WS_MAXIMIZEBOX;
    window_style |= WS_MINIMIZEBOX;
    window_style |= WS_THICKFRAME;

    // Obtain the size of the border.
    RECT border_rect = {0, 0, 0, 0};
    AdjustWindowRectEx(&border_rect, window_style, 0, window_ex_style);

    // In this case, the border rectangle is negative.
    window_x += border_rect.left;
    window_y += border_rect.top;

    // Grow by the size of the OS border.
    window_width += border_rect.right - border_rect.left;
    window_height += border_rect.bottom - border_rect.top;

    wchar_t window_title[256];
    if (!MultiByteToWideChar(CP_UTF8, 0, typed_config->application_name ? typed_config->application_name : "", -1, window_title, 256)) {
        window_title[0] = 0;
    }
    HWND handle = CreateWindowExW(
        window_ex_style, L"YWMAA_window_class", window_title,
        window_style, window_x, window_y, window_width, window_height,
        0, 0, state_ptr->handle.h_instance, 0);

    if (handle == 0) {
        MessageBoxA(NULL, "Window creation failed!", "Error!", MB_ICONEXCLAMATION | MB_OK);

        PRINT_ERROR("Window creation failed!");
        return false;
    } else {
        state_ptr->handle.hwnd = handle;
        display_scale = window_scale_get(handle);  // it may be on another screen than the main one
        DragAcceptFiles(handle, TRUE);
        win32_input_method_start(handle);
    }

    platform_access_startup(state_ptr->handle.hwnd);  // screen readers ask as soon as it is shown

    // Show the window
    b32 should_activate = 1;  // TODO: if the window should not accept input, this should be false.
    i32 show_window_command_flags = should_activate ? SW_SHOW : SW_SHOWNOACTIVATE;
    // If initially minimized, use SW_MINIMIZE : SW_SHOWMINNOACTIVE;
    // If initially maximized, use SW_SHOWMAXIMIZED : SW_MAXIMIZE
    ShowWindow(state_ptr->handle.hwnd, show_window_command_flags);

    // Clock setup
    clock_setup();

    return true;
}


void platform_system_shutdown(void *plat_state) {
    if (state_ptr && state_ptr->handle.hwnd) {
        platform_access_shutdown();
        win32_input_method_stop();
        DestroyWindow(state_ptr->handle.hwnd);
        state_ptr->handle.hwnd = 0;
    }
}

b8 platform_pump_messages(void) {
    if (state_ptr) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    platform_pinch_update();
    platform_update_watches();
    return true;
}

void *platform_allocate(u64 size, b8 aligned) {
    // return malloc(size);
    return (void *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
}

void platform_free(void *block, b8 aligned) {
    // free(block);
    HeapFree(GetProcessHeap(), 0, block);
}

void *platform_zero_memory(void *block, u64 size) {
    return memset(block, 0, size);
}

void *platform_copy_memory(void *dest, const void *source, u64 size) {
    return memcpy(dest, source, size);
}

void *platform_set_memory(void *dest, i32 value, u64 size) {
    return memset(dest, value, size);
}

void platform_console_write(const char *message, u8 color) {
    HANDLE console_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    // ERROR,WARN,INFO,DEBUG,TRACE
    static u8 levels[5] = {4, 6, 2, 1, 8};
    SetConsoleTextAttribute(console_handle, levels[color]);
    OutputDebugStringA(message);
    u64 length = strlen(message);
    LPDWORD number_written = 0;
    WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), message, (DWORD)length, (LPDWORD)number_written, 0);

    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (state_ptr) {
        csbi = state_ptr->std_output_csbi;
    } else {
        GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    }
    SetConsoleTextAttribute(console_handle, csbi.wAttributes);
}

f64 platform_get_absolute_time(void) {
    if (!clock_frequency) {
        clock_setup();
    }

    LARGE_INTEGER now_time;
    QueryPerformanceCounter(&now_time);
    return (f64)now_time.QuadPart * clock_frequency;
}

void platform_sleep(u64 ms) {
    Sleep(ms);
}

i32 platform_get_processor_count(void) {
    SYSTEM_INFO sysinfo;
    GetSystemInfo(&sysinfo);
    PRINT_INFO("%i processor cores detected.", sysinfo.dwNumberOfProcessors);
    return sysinfo.dwNumberOfProcessors;
}

void platform_get_handle_info(u64 *out_size, void *memory) {
    *out_size = sizeof(WIN32_HANDLE_INFO);
    if (!memory) {
        return;
    }

    ycopy_memory(memory, &state_ptr->handle, *out_size);
}

// NOTE: Begin threads
b8 ythread_create(PFN_THREAD_START start_function_ptr, void *params, b8 auto_detach, YTHREAD *out_thread) {
    if (!start_function_ptr) {
        return false;
    }

    out_thread->internal_data = CreateThread(
        0,
        0,                                           // Default stack size
        (LPTHREAD_START_ROUTINE)start_function_ptr,  // function ptr
        params,                                      // param to pass to thread
        0,
        (DWORD *)&out_thread->thread_id);
    PRINT_DEBUG("Starting process on thread id: %#x", out_thread->thread_id);
    if (!out_thread->internal_data) {
        return false;
    }
    if (auto_detach) {
        CloseHandle(out_thread->internal_data);
    }
    return true;
}

void ythread_destroy(YTHREAD *thread) {
    if (thread && thread->internal_data) {
        DWORD exit_code;
        GetExitCodeThread(thread->internal_data, &exit_code);
        // if (exit_code == STILL_ACTIVE) {
        //     TerminateThread(thread->internal_data, 0);  // 0 = failure
        // }
        CloseHandle((HANDLE)thread->internal_data);
        thread->internal_data = 0;
        thread->thread_id = 0;
    }
}

void ythread_detach(YTHREAD *thread) {
    if (thread && thread->internal_data) {
        CloseHandle(thread->internal_data);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD *thread) {
    if (thread && thread->internal_data) {
        TerminateThread(thread->internal_data, 0);
        thread->internal_data = 0;
    }
}

b8 ythread_is_active(YTHREAD *thread) {
    if (thread && thread->internal_data) {
        DWORD exit_code = WaitForSingleObject(thread->internal_data, 0);
        if (exit_code == WAIT_TIMEOUT) {
            return true;
        }
    }
    return false;
}

void ythread_sleep(YTHREAD *thread, u64 ms) {
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)GetCurrentThreadId();
}

// NOTE: End threads.

// NOTE: Begin mutexes
b8 ymutex_create(YMUTEX *out_mutex) {
    if (!out_mutex) {
        return false;
    }

    out_mutex->internal_data = CreateMutex(0, 0, 0);
    if (!out_mutex->internal_data) {
        PRINT_ERROR("Unable to create mutex.");
        return false;
    }
    // KTRACE("Created mutex.");
    return true;
}

void ymutex_destroy(YMUTEX *mutex) {
    if (mutex && mutex->internal_data) {
        CloseHandle(mutex->internal_data);
        // KTRACE("Destroyed mutex.");
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX *mutex) {
    if (!mutex) {
        return false;
    }

    DWORD result = WaitForSingleObject(mutex->internal_data, INFINITE);
    switch (result) {
        // The thread got ownership of the mutex
        case WAIT_OBJECT_0:
            // KTRACE("Mutex locked.");
            return true;

            // The thread got ownership of an abandoned mutex.
        case WAIT_ABANDONED:
            PRINT_ERROR("Mutex lock failed.");
            return false;
    }
    // KTRACE("Mutex locked.");
    return true;
}

b8 ymutex_unlock(YMUTEX *mutex) {
    if (!mutex || !mutex->internal_data) {
        return false;
    }
    i32 result = ReleaseMutex(mutex->internal_data);
    // KTRACE("Mutex unlocked.");
    return result != 0;  // 0 is a failure
}

// NOTE: End mutexes.

b8 platform_dynamic_library_load(const char *name, DYNAMIC_LIBRARY *out_library) {
    if (!out_library) {
        return false;
    }
    yzero_memory(out_library, sizeof(DYNAMIC_LIBRARY));
    if (!name) {
        return false;
    }

    char filename[MAX_PATH];
    yzero_memory(filename, sizeof(char) * MAX_PATH);
    string_format(filename, "%s.dll", name);

    HMODULE library = LoadLibraryA(filename);
    // try ../lib/ path
    //if (!library) {
    //    yzero_memory(filename, sizeof(char) * MAX_PATH);
    //    string_format(filename, "../lib/%s.dll", name);
    //    library = LoadLibraryA(filename);
    //}
    if (!library) {
        return false;
    }

    out_library->name = string_duplicate(name);
    out_library->filename = string_duplicate(filename);

    out_library->internal_data_size = sizeof(HMODULE);
    out_library->internal_data = library;

    out_library->functions = darray_create(DYNAMIC_LIBRARY_FUNCTION);

    return true;
}

b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY *library) {
    if (!library) {
        return false;
    }

    HMODULE internal_module = (HMODULE)library->internal_data;
    if (!internal_module) {
        return false;
    }


    if (library->name) {
        yfree((void *)library->name);
    }

    if (library->filename) {
        yfree((void *)library->filename);
    }

    if (library->functions) {
        u32 count = darray_length(library->functions);
        for (u32 i = 0; i < count; ++i) {
            DYNAMIC_LIBRARY_FUNCTION *f = &library->functions[i];
            if (f->name) {
                yfree((void *)f->name);
            }
        }

        darray_destroy(library->functions);
        library->functions = 0;
    }

    BOOL result = FreeLibrary(internal_module);
    if (result == 0) {
        return false;
    }

    yzero_memory(library, sizeof(DYNAMIC_LIBRARY));

    return true;
}

b8 platform_dynamic_library_load_function(const char *name, DYNAMIC_LIBRARY *library) {
    if (!name || !library) {
        return false;
    }

    if (!library->internal_data) {
        return false;
    }

    FARPROC f_addr = GetProcAddress((HMODULE)library->internal_data, name);
    if (!f_addr) {
        return false;
    }

    DYNAMIC_LIBRARY_FUNCTION f = {0};
    f.pfn = (void *)(intptr_t)f_addr;
    f.name = string_duplicate(name);
    darray_push(library->functions, f);

    return true;
}

const char *platform_dynamic_library_extension(void) {
    return ".dll";
}

const char *platform_dynamic_library_prefix(void) {
    return "";
}

E_PLATFORM_ERROR_CODE platform_copy_file(const char *source, const char *dest, b8 overwrite_if_exists) {
    BOOL result = CopyFileA(source, dest, !overwrite_if_exists);
    if (!result) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return PLATFORM_ERROR_FILE_NOT_FOUND;
        } else if (err == ERROR_SHARING_VIOLATION) {
            return PLATFORM_ERROR_FILE_LOCKED;
        } else {
            return PLATFORM_ERROR_UNKNOWN;
        }
    }
    return PLATFORM_ERROR_SUCCESS;
}

static b8 register_watch(const char *file_path, u32 *out_watch_id) {
    if (!state_ptr || !file_path || !out_watch_id) {
        if (out_watch_id) {
            *out_watch_id = INVALID_ID;
        }
        return false;
    }
    *out_watch_id = INVALID_ID;

    if (!state_ptr->watches) {
        state_ptr->watches = darray_create(WIN32_FILE_WATCH);
    }

    WIN32_FIND_DATAA data;
    HANDLE file_handle = FindFirstFileA(file_path, &data);
    if (file_handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    BOOL result = FindClose(file_handle);
    if (result == 0) {
        return false;
    }

    u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        WIN32_FILE_WATCH *w = &state_ptr->watches[i];
        if (w->id == INVALID_ID) {
            // Found a free slot to use.
            w->id = i;
            w->file_path = string_duplicate(file_path);
            w->last_write_time = data.ftLastWriteTime;
            *out_watch_id = i;
            return true;
        }
    }

    // If no empty slot is available, create and push a new entry.
    WIN32_FILE_WATCH w = {0};
    w.id = count;
    w.file_path = string_duplicate(file_path);
    w.last_write_time = data.ftLastWriteTime;
    *out_watch_id = count;
    darray_push(state_ptr->watches, w);

    return true;
}

static b8 unregister_watch(u32 watch_id) {
    if (!state_ptr || !state_ptr->watches) {
        return false;
    }

    u32 count = darray_length(state_ptr->watches);
    if (count == 0 || watch_id > (count - 1)) {
        return false;
    }

    WIN32_FILE_WATCH *w = &state_ptr->watches[watch_id];
    w->id = INVALID_ID;
    yfree((void *)w->file_path);
    w->file_path = 0;
    yzero_memory(&w->last_write_time, sizeof(FILETIME));

    return true;
}

b8 platform_watch_file(const char *file_path, u32 *out_watch_id) {
    return register_watch(file_path, out_watch_id);
}

b8 platform_unwatch_file(u32 watch_id) {
    return unregister_watch(watch_id);
}

static void platform_update_watches(void) {
    if (!state_ptr || !state_ptr->watches) {
        return;
    }

    u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        WIN32_FILE_WATCH *f = &state_ptr->watches[i];
        if (f->id != INVALID_ID) {
            WIN32_FIND_DATAA data;
            HANDLE file_handle = FindFirstFileA(f->file_path, &data);
            if (file_handle == INVALID_HANDLE_VALUE) {
                // This means the file has been deleted, remove from watch.
                EVENT_CONTEXT context = {0};
                context.data.u32[0] = f->id;
                event_fire(EVENT_CODE_WATCHED_FILE_DELETED, 0, context);
                PRINT_INFO("File watch id %d has been removed.", f->id);
                unregister_watch(f->id);
                continue;
            }
            BOOL result = FindClose(file_handle);
            if (result == 0) {
                continue;
            }

            // Check the file time to see if it has been changed and update/notify if so.
            if (CompareFileTime(&data.ftLastWriteTime, &f->last_write_time) != 0) {
                f->last_write_time = data.ftLastWriteTime;
                // Notify listeners.
                EVENT_CONTEXT context = {0};
                context.data.u32[0] = f->id;
                event_fire(EVENT_CODE_WATCHED_FILE_WRITTEN, 0, context);
            }
        }
    }
}

static void cursor_apply(void) {
    if (state_ptr && state_ptr->mouse_locked) {
        SetCursor(NULL);
        return;
    }
    // System cursors are shared: loading one again is cheap, and they aren't freed.
    LPCTSTR names[PLATFORM_CURSOR_COUNT] = {IDC_ARROW, IDC_IBEAM, IDC_HAND, IDC_SIZEWE, IDC_SIZENS, IDC_SIZEALL, IDC_CROSS, IDC_NO, IDC_SIZENWSE, IDC_SIZENESW};
    SetCursor(LoadCursor(NULL, names[cursor_shape]));
}

void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    if (cursor == cursor_shape || (u32)cursor >= PLATFORM_CURSOR_COUNT) return;
    cursor_shape = cursor;
    // Now, if the pointer is over the window; otherwise WM_SETCURSOR does it when it gets there.
    POINT point;
    if (state_ptr && GetCursorPos(&point) && WindowFromPoint(point) == state_ptr->handle.hwnd) cursor_apply();
}

//START Mouse lock
b8 platform_mouse_lock(b8 lock) {
    if (!state_ptr || !state_ptr->handle.hwnd) return false;
    HWND hwnd = state_ptr->handle.hwnd;
    lock = lock && GetFocus() == hwnd;
    if (lock != state_ptr->mouse_locked) {
        // Generic desktop, mouse. Buttons and the wheel still come as normal messages.
        RAWINPUTDEVICE device = {0x01, 0x02, lock ? 0 : RIDEV_REMOVE, lock ? hwnd : NULL};
        if (!RegisterRawInputDevices(&device, 1, sizeof(device)) && lock) return false;
        state_ptr->mouse_locked = lock;
        state_ptr->mouse_raw_absolute_known = false;
        if (lock) {
            RECT client;
            GetClientRect(hwnd, &client);
            MapWindowPoints(hwnd, NULL, (POINT*)&client, 2);
            POINT* point = &state_ptr->mouse_lock_point;
            GetCursorPos(point);
            if (!PtInRect(&client, *point)) {
                point->x = (client.left + client.right) / 2;
                point->y = (client.top + client.bottom) / 2;
            }
            SetCursorPos(point->x, point->y);
            SetCursor(NULL);
        } else {
            ClipCursor(NULL);
            cursor_apply();
        }
    }
    if (lock) {
        // Every time: other programs and window changes undo it. Clicks still land in the window.
        POINT point = state_ptr->mouse_lock_point;
        RECT clip = {point.x, point.y, point.x + 1, point.y + 1};
        ClipCursor(&clip);
    }
    return lock;
}

static void raw_mouse_moved(HRAWINPUT handle) {
    RAWINPUT input;
    UINT size = sizeof(input);
    if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1 || input.header.dwType != RIM_TYPEMOUSE) return;
    const RAWMOUSE* mouse = &input.data.mouse;
    if (!(mouse->usFlags & MOUSE_MOVE_ABSOLUTE)) {
        input_process_mouse_motion((f32)mouse->lLastX, (f32)mouse->lLastY);
        return;
    }
    // Remote desktops and virtual machines send positions, 0 to 65535 across the screen.
    b8 all_screens = (mouse->usFlags & MOUSE_VIRTUAL_DESKTOP) != 0;
    POINT now = {
        MulDiv(mouse->lLastX, GetSystemMetrics(all_screens ? SM_CXVIRTUALSCREEN : SM_CXSCREEN), 65535),
        MulDiv(mouse->lLastY, GetSystemMetrics(all_screens ? SM_CYVIRTUALSCREEN : SM_CYSCREEN), 65535),
    };
    if (state_ptr->mouse_raw_absolute_known) {
        input_process_mouse_motion((f32)(now.x - state_ptr->mouse_raw_absolute.x), (f32)(now.y - state_ptr->mouse_raw_absolute.y));
    }
    state_ptr->mouse_raw_absolute = now;
    state_ptr->mouse_raw_absolute_known = true;
}
//END Mouse lock

//START Pen
// Everything since the last message, which are several samples when the pen is faster than the frames.
static b8 pen_moved(HWND hwnd, u32 id) {
    // Loaded by hand: Wine doesn't have it.
    typedef BOOL(WINAPI * PFN_PEN_HISTORY)(UINT32, UINT32*, POINTER_PEN_INFO*);
    static PFN_PEN_HISTORY pen_history;
    static b8 is_loaded;
    if (!is_loaded) {
        HMODULE user32 = GetModuleHandleA("user32.dll");
        pen_history = user32 ? (PFN_PEN_HISTORY)(void*)GetProcAddress(user32, "GetPointerPenInfoHistory") : 0;
        is_loaded = true;
    }
    static POINTER_PEN_INFO infos[INPUT_MAX_PEN_SAMPLES];
    static PEN_POINTER pointers[INPUT_MAX_PEN_SAMPLES];
    UINT32 count = INPUT_MAX_PEN_SAMPLES;
    if (!pen_history || !pen_history(id, &count, infos) || !count) return false;
    if (count > INPUT_MAX_PEN_SAMPLES) count = INPUT_MAX_PEN_SAMPLES;  // it says how many there were

    // Pens are finer than pixels: their own units, spread over the screen they belong to.
    RECT device = {0}, screen = {0};
    const b8 has_fine = GetPointerDeviceRects(infos[0].pointerInfo.sourceDevice, &device, &screen) && device.right > device.left && device.bottom > device.top;
    POINT origin = {0, 0};
    ClientToScreen(hwnd, &origin);
    for (UINT32 i = 0; i < count; ++i) {
        const POINTER_INFO* info = &infos[i].pointerInfo;
        f64 x = info->ptPixelLocationRaw.x, y = info->ptPixelLocationRaw.y;
        if (has_fine) {
            x = screen.left + (f64)(info->ptHimetricLocationRaw.x - device.left) * (screen.right - screen.left) / (device.right - device.left);
            y = screen.top + (f64)(info->ptHimetricLocationRaw.y - device.top) * (screen.bottom - screen.top) / (device.bottom - device.top);
        }
        pointers[i] = (PEN_POINTER){
            .x = (f32)(x - origin.x),
            .y = (f32)(y - origin.y),
            .pointer_flags = info->pointerFlags,
            .pen_flags = infos[i].penFlags,
            .pen_mask = infos[i].penMask,
            .pressure = infos[i].pressure,
            .tilt_x = infos[i].tiltX,
            .tilt_y = infos[i].tiltY,
            .timestamp = info->PerformanceCount ? (f64)info->PerformanceCount * clock_frequency : platform_get_absolute_time(),
        };
    }
    pen_pointer_process(pointers, count);
    return true;
}
//END Pen

static void files_dropped(HDROP drop) {
    POINT point = {0};
    DragQueryPoint(drop, &point);
    platform_files_drop_begin();
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, 0, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(drop, i, 0, 0);
        wchar_t* wide = malloc(((size_t)length + 1) * sizeof(wchar_t));
        char* path = malloc((size_t)length * 3 + 1);
        if (wide && path && DragQueryFileW(drop, i, wide, length + 1)) {
            const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, (int)length, path, (int)(length * 3), 0, 0);
            platform_files_drop_add(path, (u32)bytes);
        }
        free(path);
        free(wide);
    }
    DragFinish(drop);
    platform_files_drop_finish((f32)point.x, (f32)point.y);
}

LRESULT CALLBACK win32_process_message(HWND hwnd, u32 msg, WPARAM w_param, LPARAM l_param) {
    LRESULT input_method_result;
    if (win32_input_method_message(hwnd, msg, w_param, l_param, &input_method_result)) return input_method_result;
    switch (msg) {
        case WM_INPUT:
            if (state_ptr && state_ptr->mouse_locked) raw_mouse_moved((HRAWINPUT)l_param);
            break;  // the default handler cleans up
        case WM_DEVICECHANGE:
            platform_gamepads_devices_changed();
            break;
        case WM_ERASEBKGND:
            // Notify the OS that erasing will be handled by the application to prevent flicker.
            return 1;
        case WM_SETCURSOR:
            if (LOWORD(l_param) != HTCLIENT) break;  // borders keep their own
            cursor_apply();
            return TRUE;
        case WM_CLOSE:
            // TODO: Fire an event for the application to quit.
            {
                EVENT_CONTEXT data = {0};
                event_fire(EVENT_CODE_APPLICATION_QUIT, 0, data);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case 0x02E0: {  // WM_DPICHANGED: moved to another screen, or the setting changed
            display_scale = (f32)HIWORD(w_param) / 96.0f;
            const RECT* suggested = (const RECT*)l_param;
            SetWindowPos(hwnd, 0, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
            return 0;
        case WM_SIZE: {
            // Get the updated size.
            RECT r;
            GetClientRect(hwnd, &r);
            u32 width = r.right - r.left;
            u32 height = r.bottom - r.top;

            // Fire the event. The application layer should pick this up, but not handle it
            // as it shouldn be visible to other parts of the application.
            EVENT_CONTEXT context;
            context.data.u16[0] = (u16)width;
            context.data.u16[1] = (u16)height;
            event_fire(EVENT_CODE_RESIZED, 0, context);
        } break;
        case WM_CHAR: {
            // UTF-16 code units; a character outside the BMP comes as a surrogate pair.
            // Bit 30: the key was already down, an OS repeat. The engine times repeats itself.
            static u16 high_surrogate = 0;
            if (l_param & (1 << 30)) return 0;
            u16 unit = (u16)w_param;
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                high_surrogate = unit;
            } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
                if (high_surrogate) input_process_char(0x10000 + (((u32)high_surrogate - 0xD800) << 10) + ((u32)unit - 0xDC00));
                high_surrogate = 0;
            } else {
                high_surrogate = 0;
                input_process_char(unit);
            }
            return 0;
        } break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            // Key pressed/released
            b8 pressed = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
            E_KEYS key = (u16)w_param;

            // Left or right modifier: the message names only the pair. Shift's side is in the scan
            // code; the right Alt and Ctrl are extended keys.
            b8 extended = (HIWORD(l_param) & KF_EXTENDED) != 0;
            if (w_param == VK_MENU) {
                key = extended ? KEY_RALT : KEY_LALT;
            } else if (w_param == VK_SHIFT) {
                u32 scan_code = LOBYTE(HIWORD(l_param));
                key = MapVirtualKeyW(scan_code, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT ? KEY_RSHIFT : KEY_LSHIFT;
            } else if (w_param == VK_CONTROL) {
                key = extended ? KEY_RCONTROL : KEY_LCONTROL;
            }

            // Pass to the input subsystem for processing.
            input_process_key(key, pressed);

            // Return 0 to prevent default window behaviour for some keypresses, such as alt.
            return 0;

        } break;
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERLEAVE:
        case WM_POINTERCAPTURECHANGED: {
            // Touch and pens. Handled here, Windows makes no mouse messages from them; mice go on as before.
            const u32 id = GET_POINTERID_WPARAM(w_param);
            POINTER_INPUT_TYPE type;
            if (!GetPointerType(id, &type)) break;
            if (type == PT_PEN) {
                if (msg == WM_POINTERLEAVE || msg == WM_POINTERCAPTURECHANGED) platform_pen_cancelled();  // nothing, if it lifted before
                else if (!pen_moved(hwnd, id)) break;  // then it is a mouse
                return 0;
            }
            if (type != PT_TOUCH || msg == WM_POINTERLEAVE) break;
            if (msg == WM_POINTERCAPTURECHANGED || (msg == WM_POINTERUP && IS_POINTER_CANCELED_WPARAM(w_param))) {
                platform_touch_cancelled(id);
                return 0;
            }
            POINT point = {GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param)};
            ScreenToClient(hwnd, &point);
            if (msg == WM_POINTERDOWN) platform_touch_pressed(id, (i16)point.x, (i16)point.y);
            else platform_touch_moved(id, (i16)point.x, (i16)point.y);
            if (msg == WM_POINTERUP) platform_touch_released(id);
            return 0;
        }
        case WM_DROPFILES:
            files_dropped((HDROP)w_param);
            return 0;
        case WM_GETOBJECT: {
            i64 result;
            if (platform_access_wm_getobject(w_param, l_param, &result)) return (LRESULT)result;
        } break;
        case WM_SETFOCUS:
            input_process_focus_gained();
            return 0;
        case WM_KILLFOCUS:
            input_process_focus_lost();
            return 0;
        case WM_MOUSEMOVE: {
            if (state_ptr && state_ptr->mouse_locked) break;  // WM_INPUT has it
            // Mouse move
            i32 x_position = GET_X_LPARAM(l_param);
            i32 y_position = GET_Y_LPARAM(l_param);

            // Pass over to the input subsystem.
            input_process_mouse_move(x_position, y_position);
        } break;
        case WM_MOUSEWHEEL:  // finer wheels and touchpads send parts of a step
            // Touchpad pinches come as a wheel with Ctrl, though the key isn't down.
            if (platform_pinch_is_wheel((GET_KEYSTATE_WPARAM(w_param) & MK_CONTROL) != 0)) {
                platform_pinch_zoomed(expf((f32)GET_WHEEL_DELTA_WPARAM(w_param) / WHEEL_DELTA * 0.25f));
                break;
            }
            input_process_mouse_wheel(0.0f, (f32)GET_WHEEL_DELTA_WPARAM(w_param) / WHEEL_DELTA);
            break;
        case WM_MOUSEHWHEEL:
            input_process_mouse_wheel((f32)GET_WHEEL_DELTA_WPARAM(w_param) / WHEEL_DELTA, 0.0f);
            break;
        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            b8 pressed = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN;
            E_BUTTONS mouse_button = BUTTON_MAX_BUTTONS;
            switch (msg) {
                case WM_LBUTTONDOWN:
                case WM_LBUTTONUP:
                    mouse_button = BUTTON_LEFT;
                    break;
                case WM_MBUTTONDOWN:
                case WM_MBUTTONUP:
                    mouse_button = BUTTON_MIDDLE;
                    break;
                case WM_RBUTTONDOWN:
                case WM_RBUTTONUP:
                    mouse_button = BUTTON_RIGHT;
                    break;
            }

            // Pass over to the input subsystem.
            if (mouse_button != BUTTON_MAX_BUTTONS) {
                input_process_button(mouse_button, pressed);
            }
        } break;
    }

    return DefWindowProcW(hwnd, msg, w_param, l_param);
}


//START Clipboard
void platform_clipboard_set_text(const char* text, u32 length) {
    clipboard_own_set(text, length);
    if (!state_ptr || !OpenClipboard(state_ptr->handle.hwnd)) return;
    EmptyClipboard();
    i32 units = MultiByteToWideChar(CP_UTF8, 0, text, (i32)length, 0, 0);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, ((SIZE_T)units + 1) * sizeof(wchar_t));
    if (memory) {
        wchar_t* wide = GlobalLock(memory);
        MultiByteToWideChar(CP_UTF8, 0, text, (i32)length, wide, units);
        wide[units] = 0;
        GlobalUnlock(memory);
        if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);  // owned by the system on success
    }
    CloseClipboard();
}

void platform_clipboard_request_text(void) {
    if (!state_ptr || !OpenClipboard(state_ptr->handle.hwnd)) {
        clipboard_deliver_own();
        return;
    }
    HANDLE memory = GetClipboardData(CF_UNICODETEXT);
    const wchar_t* wide = memory ? GlobalLock(memory) : 0;
    if (!wide) {
        CloseClipboard();
        clipboard_deliver("", 0);
        return;
    }
    i32 bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, 0, 0, 0, 0);  // includes the terminator
    char* utf8 = bytes > 0 ? malloc((size_t)bytes) : 0;
    if (utf8) WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, bytes, 0, 0);
    GlobalUnlock(memory);
    CloseClipboard();
    clipboard_deliver(utf8 ? utf8 : "", utf8 ? (u32)(bytes - 1) : 0);
    free(utf8);
}
//END Clipboard

#endif // YPLATFORM_WINDOWS
