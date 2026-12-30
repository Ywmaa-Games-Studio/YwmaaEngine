#include "platform/platform.h"
#include "math/ysim_math.h"
#include "platform/platform_window.h"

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
#include <stdio.h>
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
#include "platform/win32_drag_out.h"
#include "platform/win32_input_method.h"
#include "platform/win32_shell.h"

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

#define WINDOW_CLASS L"YWMAA_window_class"
#define WINDOW_STYLE (WS_OVERLAPPED | WS_SYSMENU | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_THICKFRAME)
#define WINDOW_STYLE_EX WS_EX_APPWINDOW
// What windows look like until something is drawn into them.
#define WINDOW_EMPTY_COLOR RGB(0x26, 0x28, 0x2C)
#define FRAME_TIMER 1  // see platform_windows_frame_set

typedef struct WIN32_WINDOW {
    HWND handle;  // 0: closed
    f32 scale;    // framebuffer pixels per UI unit
    i32 min_width, min_height;  // in UI units, 0: any
    E_PLATFORM_CURSOR cursor;   // as last asked for
    b8 waits;        // shown by the next platform_pump_messages
    b8 is_drawn;     // by the renderer from now on
    b8 has_capture;  // it gets the mouse outside of it, too, because a button is held
    u8 keys_held_before[256 / 8];  // since before it had the focus
} WIN32_WINDOW;
static WIN32_WINDOW windows[PLATFORM_WINDOWS_MAX] = {{.scale = 1.0f}};  // the main one is 0
static u32 opening_window = INVALID_ID;  // Windows sends messages before it says which window it made
static u32 focus_window = 0;             // the last one with the focus

// A tab or the like that is dragged between the program's windows.
static struct {
    b8 is_active;
    u32 from;      // the window it was pressed in
    HWND picture;  // follows the pointer, 0: none
    POINT offset;  // of the picture from the pointer
    b8 is_out;        // other programs take it, too: Windows has the mouse, in a loop of its own
    b8 waits;         // for the next platform_pump_messages, which that loop begins in
    b8 is_cancelled;
} tab_drag;

// Clock
static f64 clock_frequency;
static LARGE_INTEGER start_time;

static void platform_update_watches(void);
static void watches_free(void);

LRESULT CALLBACK win32_process_message(HWND hwnd, u32 msg, WPARAM w_param, LPARAM l_param);

//START Display
f32 platform_display_scale_get(void) {
    return windows[0].scale;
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

// How far a window's title bar and borders reach out of what is drawn into it: left and top are negative.
static RECT window_frame_get(f32 scale) {
    typedef BOOL(WINAPI * PFN_ADJUST)(LPRECT, DWORD, BOOL, DWORD, UINT);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    PFN_ADJUST adjust = user32 ? (PFN_ADJUST)(void*)GetProcAddress(user32, "AdjustWindowRectExForDpi") : 0;
    RECT frame = {0, 0, 0, 0};
    if (!adjust || !adjust(&frame, WINDOW_STYLE, FALSE, WINDOW_STYLE_EX, (UINT)(scale * 96.0f + 0.5f))) AdjustWindowRectEx(&frame, WINDOW_STYLE, FALSE, WINDOW_STYLE_EX);
    return frame;
}
//END Display

// The caller frees it. 0 if there is no memory or it isn't UTF-8.
static wchar_t* wide_from_utf8(const char* text) {
    const int units = MultiByteToWideChar(CP_UTF8, 0, text, -1, 0, 0);  // with the 0 at the end
    wchar_t* wide = units > 0 ? malloc((size_t)units * sizeof(wchar_t)) : 0;
    if (wide && !MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, units)) wide[0] = 0;
    return wide;
}

void clock_setup(void) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    clock_frequency = 1.0 / (f64)frequency.QuadPart;
    QueryPerformanceCounter(&start_time);
}

static u32 window_find(HWND handle) {
    for (u32 i = 0; handle && i < PLATFORM_WINDOWS_MAX; ++i) {
        if (windows[i].handle == handle) return i;
    }
    return INVALID_ID;
}

static void window_size_send(u32 index) {
    RECT client;
    if (!GetClientRect(windows[index].handle, &client)) return;
    platform_window_resized(index, (u32)(client.right - client.left), (u32)(client.bottom - client.top), windows[index].scale);
    // A minimized one goes back to what it was.
    if (!IsIconic(windows[index].handle)) platform_window_frame_changed(index, false, IsZoomed(windows[index].handle) != 0);
}

//START Drags between the program's windows
static void tab_drag_end(b8 is_dropped) {
    if (!tab_drag.is_active) return;
    if (tab_drag.is_out && !tab_drag.waits) {
        tab_drag.is_cancelled = true;  // drag_out_run does the rest
        return;
    }
    tab_drag.is_active = tab_drag.waits = false;
    if (tab_drag.picture) DestroyWindow(tab_drag.picture);
    tab_drag.picture = 0;
    platform_window_drag_ended(is_dropped);
}

// The window that is current loses the mouse or finger, without the user letting go.
static void tab_drag_interrupted(u32 index) {
    if (tab_drag.is_active && !tab_drag.is_out && tab_drag.from == index && input_is_button_pressed(BUTTON_LEFT)) tab_drag_end(false);
}

// The pointer must not find the picture, but what is below it.
static LRESULT CALLBACK drag_picture_message(HWND handle, UINT message, WPARAM w_param, LPARAM l_param) {
    return message == WM_NCHITTEST ? HTTRANSPARENT : DefWindowProcW(handle, message, w_param, l_param);
}

static HWND drag_picture_open(const PLATFORM_DRAG_PICTURE* picture, POINT position) {
    if (!picture || !picture->width || !picture->height || picture->width > 4096 || picture->height > 4096) return 0;
    static b8 is_registered = false;
    if (!is_registered) {
        const WNDCLASSW wc = {.lpfnWndProc = drag_picture_message, .hInstance = state_ptr->handle.h_instance, .lpszClassName = L"YWMAA_drag_class"};
        is_registered = RegisterClassW(&wc) != 0;
        if (!is_registered) return 0;
    }
    const BITMAPINFO info = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = (LONG)picture->width, .biHeight = -(LONG)picture->height,
                                           .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB}};
    void* memory = 0;
    HBITMAP bitmap = CreateDIBSection(0, &info, DIB_RGB_COLORS, &memory, 0, 0);
    if (!bitmap) return 0;
    u32* pixels = memory;
    for (u32 i = 0; i < picture->width * picture->height; ++i) {
        const u8* from = picture->pixels + (size_t)i * 4;
        pixels[i] = (u32)from[3] << 24 | (u32)from[0] << 16 | (u32)from[1] << 8 | from[2];
    }
    HWND window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"YWMAA_drag_class", L"", WS_POPUP,
                                  position.x, position.y, (int)picture->width, (int)picture->height, 0, 0, state_ptr->handle.h_instance, 0);
    HDC context = window ? CreateCompatibleDC(0) : 0;
    if (context) {
        HGDIOBJ before = SelectObject(context, bitmap);
        SIZE size = {(LONG)picture->width, (LONG)picture->height};
        POINT start = {0, 0};
        BLENDFUNCTION blend = {.BlendOp = AC_SRC_OVER, .SourceConstantAlpha = 255, .AlphaFormat = AC_SRC_ALPHA};
        UpdateLayeredWindow(window, 0, &position, &size, context, &start, 0, &blend, ULW_ALPHA);
        SelectObject(context, before);
        DeleteDC(context);
        ShowWindow(window, SW_SHOWNOACTIVATE);
    }
    DeleteObject(bitmap);  // the window has a copy
    return window;
}

// The program's window there, INVALID_ID if it is none or only its title bar or border.
static u32 window_inside_at(POINT point) {
    const u32 index = window_find(WindowFromPoint(point));
    RECT client;
    if (index == INVALID_ID || !GetClientRect(windows[index].handle, &client)) return INVALID_ID;
    MapWindowPoints(windows[index].handle, 0, (POINT*)&client, 2);
    return PtInRect(&client, point) ? index : INVALID_ID;
}

static u32 tab_drag_place(POINT desktop) {
    if (tab_drag.picture) {
        SetWindowPos(tab_drag.picture, HWND_TOPMOST, desktop.x + tab_drag.offset.x, desktop.y + tab_drag.offset.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
    const u32 index = window_inside_at(desktop);
    POINT inside = desktop;
    if (index != INVALID_ID) ScreenToClient(windows[index].handle, &inside);
    platform_window_drag_moved_at(index, (f32)inside.x, (f32)inside.y, desktop.x, desktop.y);
    return index;
}

static b8 drag_out_follow(void) {
    POINT desktop;
    return GetCursorPos(&desktop) && tab_drag_place(desktop) != INVALID_ID;
}

static b8 drag_out_is_cancelled(void) {
    return tab_drag.is_cancelled;
}

// OLE's loop takes the keys and drops them. They go to the window as always, only Escape is OLE's.
static LRESULT CALLBACK drag_out_message(int code, WPARAM removed, LPARAM l_param) {
    const MSG* message = (const MSG*)l_param;
    if (code == HC_ACTION && removed == PM_REMOVE && message->message >= WM_KEYDOWN && message->message <= WM_SYSKEYUP && message->wParam != VK_ESCAPE) {
        for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
            if (windows[i].handle && windows[i].handle == message->hwnd) SendMessageW(message->hwnd, message->message, message->wParam, message->lParam);
        }
    }
    return CallNextHookEx(0, code, removed, l_param);
}

static void drag_out_run(void) {
    if (!tab_drag.waits) return;
    tab_drag.waits = false;
    // Windows takes the mouse, and the button's release with it.
    if (platform_window_input_use(tab_drag.from)) {
        input_process_cancelled();
        for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) input_process_button((E_BUTTONS)button, false);
        input_state_set_current(0);
    }
    windows[tab_drag.from].has_capture = false;
    ReleaseCapture();
    // Frames go on, as while a title bar is held.
    HWND timed = windows[0].handle;
    SetTimer(timed, FRAME_TIMER, USER_TIMER_MINIMUM, 0);
    const HHOOK keys = SetWindowsHookExW(WH_GETMESSAGE, drag_out_message, 0, GetCurrentThreadId());
    const E_WIN32_DRAG_END end = win32_drag_out_run(drag_out_follow, drag_out_is_cancelled);
    if (keys) UnhookWindowsHookEx(keys);
    KillTimer(timed, FRAME_TIMER);
    if (tab_drag.picture) DestroyWindow(tab_drag.picture);
    tab_drag.picture = 0;
    tab_drag.is_active = false;
    if (end == WIN32_DRAG_COPIED) platform_window_drag_copied();
    else platform_window_drag_ended(end == WIN32_DRAG_DROPPED_HERE);
}

// Follows the mouse of the window it was pressed in, which keeps it until it is let go. A finger or pen moves that one, too.
static void tab_drag_update(void) {
    if (!tab_drag.is_active || tab_drag.is_out || !platform_window_input_use(tab_drag.from)) return;
    if (!input_is_button_pressed(BUTTON_LEFT)) {
        input_state_set_current(0);
        tab_drag_end(true);
        return;
    }
    i32 x, y;
    input_get_mouse_position(&x, &y);
    input_state_set_current(0);
    POINT desktop = {x, y};
    ClientToScreen(windows[tab_drag.from].handle, &desktop);
    tab_drag_place(desktop);
}

static b8 drag_begin(const PLATFORM_DRAG_PICTURE* picture, b8 is_out) {
    INPUT_STATE* before = input_state_get_current();
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX && !tab_drag.is_active; ++i) {
        if (!windows[i].handle || !platform_window_input_use(i) || !input_is_button_pressed(BUTTON_LEFT)) continue;
        i32 x, y;
        input_get_mouse_position(&x, &y);
        POINT position = {x, y};
        ClientToScreen(windows[i].handle, &position);
        tab_drag.is_active = true;
        tab_drag.is_out = tab_drag.waits = is_out;
        tab_drag.is_cancelled = false;
        tab_drag.from = i;
        if (is_out) platform_window_drag_moved_at(i, (f32)x, (f32)y, position.x, position.y);
        if (picture) {
            tab_drag.offset = (POINT){picture->x, picture->y};
            tab_drag.picture = drag_picture_open(picture, (POINT){position.x + picture->x, position.y + picture->y});
        }
    }
    tab_drag_update();
    input_state_set_current(before);
    return tab_drag.is_active;
}

static b8 window_drag_begin(const PLATFORM_DRAG_PICTURE* picture) {
    return drag_begin(picture, false);
}

static b8 window_drag_out_begin(const PLATFORM_DRAG_PICTURE* picture) {
    // Windows only follows the mouse. A finger or a pen isn't one here: see WM_POINTERDOWN.
    return GetKeyState(VK_LBUTTON) < 0 && drag_begin(picture, true);
}
//END Drags between the program's windows

//START Windows
// Neither minimized nor maximized: then it has a size and a position of its own.
static b8 window_is_normal(u32 index) {
    return !IsIconic(windows[index].handle) && !IsZoomed(windows[index].handle);
}

// position: of what is drawn into it, 0: where it is. width and height in UI units, 0: as big as it is.
static b8 window_place(u32 index, const POINT* position, i32 width, i32 height) {
    const WIN32_WINDOW* window = &windows[index];
    const RECT frame = window_frame_get(window->scale);
    RECT now;
    if (!GetWindowRect(window->handle, &now)) return false;
    i32 full_width = now.right - now.left, full_height = now.bottom - now.top;
    if (width && height) {
        full_width = (i32)((f32)width * window->scale + 0.5f) + frame.right - frame.left;
        full_height = (i32)((f32)height * window->scale + 0.5f) + frame.bottom - frame.top;
    }
    i32 x = now.left, y = now.top;
    if (position) {
        x = position->x + frame.left;
        y = position->y + frame.top;
        // Windows also puts it where no screen is any more.
        const RECT title = {x, y, x + full_width, y - frame.top};
        MONITORINFO screen = {.cbSize = sizeof(screen)};
        if (GetMonitorInfoW(MonitorFromRect(&title, MONITOR_DEFAULTTONEAREST), &screen)) {
            const RECT* area = &screen.rcWork;
            platform_window_place(&x, &y, full_width, -frame.top, area->left, area->top, area->right, area->bottom);
        }
    }
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (position ? 0 : SWP_NOMOVE) | (width && height ? 0 : SWP_NOSIZE);
    return SetWindowPos(window->handle, 0, x, y, full_width, full_height, flags) != 0;
}

static b8 window_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) {
    WIN32_WINDOW* window = &windows[index];
    *window = (WIN32_WINDOW){.scale = windows[0].scale, .min_width = config->min_width, .min_height = config->min_height, .waits = true};
    wchar_t* title = wide_from_utf8(config->title);
    opening_window = index;
    HWND owner = config->owner.generation ? windows[config->owner.index].handle : 0;
    HWND handle = CreateWindowExW(WINDOW_STYLE_EX, WINDOW_CLASS, title ? title : L"", WINDOW_STYLE, config->has_position ? config->x : CW_USEDEFAULT,
                                  config->has_position ? config->y : CW_USEDEFAULT, 640, 480, owner, 0, state_ptr->handle.h_instance, 0);
    opening_window = INVALID_ID;
    free(title);
    window->handle = handle;
    if (!handle) {
        PRINT_ERROR("Windows: no window (error %lu).", GetLastError());
        return false;
    }
    window->scale = window_scale_get(handle);  // of the screen it is on
    POINT position = {config->x, config->y};
    RECT area;
    const b8 is_centered = !config->has_position && owner && !IsIconic(owner) && GetClientRect(owner, &area);
    if (is_centered) {
        position = (POINT){(area.right - (i32)((f32)config->width * window->scale)) / 2, (area.bottom - (i32)((f32)config->height * window->scale)) / 2};
        ClientToScreen(owner, &position);
    }
    window_place(index, config->has_position || is_centered ? &position : 0, config->width, config->height);
    DragAcceptFiles(handle, TRUE);
    win32_input_method_window_opened(index, handle);
    return true;
}

// Not in window_open: showing it sends its size and moves the focus, at once.
static void windows_show(void) {
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX; ++i) {
        if (!windows[i].handle || !windows[i].waits) continue;
        windows[i].waits = false;
        window_size_send(i);
        if (windows[i].handle) ShowWindow(windows[i].handle, SW_SHOW);
    }
}

static void window_close(u32 index) {
    if (tab_drag.from == index) tab_drag_end(false);
    win32_input_method_window_closed(index);
    // First, so that what Windows still sends isn't for it, or for one that takes its place.
    HWND handle = windows[index].handle;
    windows[index] = (WIN32_WINDOW){.scale = 1.0f};
    // Windows would destroy those that belong to it as well.
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX; ++i) {
        if (windows[i].handle && GetWindow(windows[i].handle, GW_OWNER) == handle) SetWindowLongPtrW(windows[i].handle, GWLP_HWNDPARENT, 0);
    }
    DestroyWindow(handle);
}

static void window_title_set(u32 index, const char* title) {
    wchar_t* wide = wide_from_utf8(title);
    if (wide) SetWindowTextW(windows[index].handle, wide);
    free(wide);
}

static b8 window_size_set(u32 index, i32 width, i32 height) {
    return window_is_normal(index) && window_place(index, 0, width, height);
}

static b8 window_position_set(u32 index, i32 x, i32 y) {
    const POINT position = {x, y};
    return window_is_normal(index) && window_place(index, &position, 0, 0);
}

static void window_info_update(u32 index, PLATFORM_WINDOW_INFO* info) {
    HWND handle = windows[index].handle;
    info->is_minimized = IsIconic(handle) != 0;
    if (info->is_minimized) return;  // it is far away then: the last position is where it comes back
    info->is_maximized = IsZoomed(handle) != 0;
    POINT origin = {0, 0};
    info->position_known = ClientToScreen(handle, &origin) != 0;
    info->x = origin.x;
    info->y = origin.y;
}

static void window_handle_info_get(u32 index, u64* out_size, void* memory) {
    *out_size = sizeof(WIN32_HANDLE_INFO);
    if (!memory) return;
    *(WIN32_HANDLE_INFO*)memory = (WIN32_HANDLE_INFO){.h_instance = state_ptr->handle.h_instance, .hwnd = windows[index].handle};
    windows[index].is_drawn = true;
}

// Windows doesn't tell when a picture was shown, and draws all title bars.
static const PLATFORM_WINDOW_BACKEND window_backend = {
    .open = window_open,
    .close = window_close,
    .title_set = window_title_set,
    .size_set = window_size_set,
    .position_set = window_position_set,
    .info_update = window_info_update,
    .handle_info_get = window_handle_info_get,
    .drag_begin = window_drag_begin,
    .drag_out_begin = window_drag_out_begin,
};
//END Windows

b8 platform_system_startup(u64 *memory_requirement, void *state, void *config) {
    PLATFORM_SYSTEM_CONFIG* typed_config = (PLATFORM_SYSTEM_CONFIG*)config;
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }
    platform_windows_start(&window_backend);
    state_ptr = state;
    state_ptr->handle.h_instance = GetModuleHandleA(0);

    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &state_ptr->std_output_csbi);
    GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &state_ptr->err_output_csbi);

    dpi_awareness_set();
    windows[0] = (WIN32_WINDOW){.scale = window_scale_get(0)};
    const f32 display_scale = windows[0].scale;

    // Setup and register window class.
    HICON icon = LoadIcon(state_ptr->handle.h_instance, IDI_APPLICATION);
    // A Unicode window, so WM_CHAR carries UTF-16 rather than the system code page.
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    // Without CS_DBLCLKS: the second press would come as another message. The engine times double clicks itself.
    wc.lpfnWndProc = win32_process_message;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = state_ptr->handle.h_instance;
    wc.hIcon = icon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);  // over the client area, WM_SETCURSOR sets it
    wc.hbrBackground = NULL;                   // Transparent
    wc.lpszClassName = WINDOW_CLASS;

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

    // Obtain the size of the border.
    const RECT border_rect = window_frame_get(display_scale);

    // In this case, the border rectangle is negative.
    window_x += border_rect.left;
    window_y += border_rect.top;

    // Grow by the size of the OS border.
    window_width += border_rect.right - border_rect.left;
    window_height += border_rect.bottom - border_rect.top;

    wchar_t* window_title = wide_from_utf8(typed_config->application_name ? typed_config->application_name : "");
    opening_window = 0;
    HWND handle = CreateWindowExW(
        WINDOW_STYLE_EX, WINDOW_CLASS, window_title ? window_title : L"",
        WINDOW_STYLE, window_x, window_y, window_width, window_height,
        0, 0, state_ptr->handle.h_instance, 0);
    opening_window = INVALID_ID;
    free(window_title);

    if (handle == 0) {
        MessageBoxA(NULL, "Window creation failed!", "Error!", MB_ICONEXCLAMATION | MB_OK);

        PRINT_ERROR("Window creation failed!");
        return false;
    } else {
        state_ptr->handle.hwnd = handle;
        windows[0].handle = handle;
        windows[0].scale = window_scale_get(handle);  // it may be on another screen than the main one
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
    platform_windows_stop();
    if (state_ptr) watches_free();
    if (state_ptr && state_ptr->handle.hwnd) {
        platform_access_shutdown();
        win32_input_method_stop();
        DestroyWindow(state_ptr->handle.hwnd);
        state_ptr->handle.hwnd = 0;
        windows[0].handle = 0;
    }
}

b8 platform_pump_messages(void) {
    if (state_ptr) {
        windows_show();
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    tab_drag_update();
    drag_out_run();
    platform_pinch_update();
    platform_update_watches();
    return true;
}

void *platform_allocate(u64 size, b8 aligned) {
    // return malloc(size);
    return (void *)HeapAlloc(GetProcessHeap(), 0, size);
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
    OutputDebugStringA(message);
    u64 length = strlen(message);
    DWORD mode = 0;
    if (!GetConsoleMode(console_handle, &mode)) {
        // A file or another program, which WriteConsole can't write to.
        DWORD written = 0;
        if (console_handle && console_handle != INVALID_HANDLE_VALUE) WriteFile(console_handle, message, (DWORD)length, &written, 0);
        return;
    }
    SetConsoleTextAttribute(console_handle, levels[color]);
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
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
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

b8 ythread_join(YTHREAD *thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    DWORD result = WaitForSingleObject((HANDLE)thread->internal_data, INFINITE);
    CloseHandle((HANDLE)thread->internal_data);
    thread->internal_data = 0;
    thread->thread_id = 0;
    if (result != WAIT_OBJECT_0) {
        PRINT_ERROR("Failed to join thread. result=%lu", (unsigned long)result);
        return false;
    }
    return true;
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

b8 platform_dynamic_library_open(const char* path, DYNAMIC_LIBRARY* out_library, char* out_error, u64 error_size) {
    *out_library = (DYNAMIC_LIBRARY){0};
    wchar_t* wide = wide_from_utf8(path);
    // A broken file is an answer here, not a window with a message.
    const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    HMODULE library = wide ? LoadLibraryExW(wide, 0, LOAD_WITH_ALTERED_SEARCH_PATH) : 0;
    const DWORD error = GetLastError();
    SetErrorMode(mode);
    free(wide);
    if (!library) {
        if (out_error) snprintf(out_error, error_size, "error %lu of Windows", error);
        return false;
    }
    out_library->name = string_duplicate(path);
    out_library->filename = string_duplicate(path);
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

static HANDLE file_find(const char* path, WIN32_FIND_DATAW* out_data) {
    wchar_t* wide = wide_from_utf8(path);
    HANDLE file = wide ? FindFirstFileW(wide, out_data) : INVALID_HANDLE_VALUE;
    free(wide);
    return file;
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

    WIN32_FIND_DATAW data;
    HANDLE file_handle = file_find(file_path, &data);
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

static void watches_free(void) {
    if (!state_ptr->watches) return;
    const u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        if (state_ptr->watches[i].file_path) yfree((void*)state_ptr->watches[i].file_path);
    }
    darray_destroy(state_ptr->watches);
    state_ptr->watches = 0;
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
            WIN32_FIND_DATAW data;
            HANDLE file_handle = file_find(f->file_path, &data);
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

static void cursor_apply(u32 index) {
    if (index == 0 && state_ptr && state_ptr->mouse_locked) {
        SetCursor(NULL);
        return;
    }
    // System cursors are shared: loading one again is cheap, and they aren't freed.
    LPCTSTR names[PLATFORM_CURSOR_COUNT] = {IDC_ARROW, IDC_IBEAM, IDC_HAND, IDC_SIZEWE, IDC_SIZENS, IDC_SIZEALL, IDC_CROSS, IDC_NO, IDC_SIZENWSE, IDC_SIZENESW};
    SetCursor(LoadCursor(NULL, names[windows[index].cursor]));
}

// The window that the mouse belongs to now, INVALID_ID for other programs, title bars and borders.
static u32 pointer_window_get(void) {
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        if (windows[i].has_capture) return i;
    }
    POINT point;
    return GetCursorPos(&point) ? window_inside_at(point) : INVALID_ID;
}

void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    const u32 index = platform_window_input_index();
    if (index == INVALID_ID || (u32)cursor >= PLATFORM_CURSOR_COUNT || cursor == windows[index].cursor) return;
    windows[index].cursor = cursor;
    // Now, if the pointer is over the window; otherwise WM_SETCURSOR does it when it gets there.
    if (pointer_window_get() == index) cursor_apply(index);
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
            cursor_apply(0);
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

static void window_focused(u32 index) {
    WIN32_WINDOW* window = &windows[index];
    yzero_memory(window->keys_held_before, sizeof(window->keys_held_before));
    BYTE keys[256] = {0};
    GetKeyboardState(keys);
    for (u32 key = 1; key < 255; ++key) {
        if (keys[key] & 0x80) window->keys_held_before[key / 8] |= (u8)(1u << (key % 8));
    }
    focus_window = index;
    win32_input_method_window_focused(index, window->handle);
    platform_window_focus_changed(index, true);
    input_process_focus_gained();
}

// Something else has the mouse now, though a button is still down.
static void window_capture_lost(u32 index) {
    windows[index].has_capture = false;
    b8 is_pressed = false;
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) is_pressed |= input_is_button_pressed((E_BUTTONS)button);
    if (!is_pressed) return;
    tab_drag_interrupted(index);
    input_process_cancelled();
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) input_process_button((E_BUTTONS)button, false);
}

// The window's input state is current. False: Windows does with it what it always does.
static b8 window_message(u32 index, u32 msg, WPARAM w_param, LPARAM l_param, LRESULT* out_result) {
    WIN32_WINDOW* window = &windows[index];
    HWND hwnd = window->handle;
    *out_result = 0;
    if (win32_input_method_message(hwnd, msg, w_param, l_param, out_result)) return true;
    switch (msg) {
        case WM_INPUT:
            if (state_ptr && state_ptr->mouse_locked) raw_mouse_moved((HRAWINPUT)l_param);
            break;  // the default handler cleans up
        case WM_DEVICECHANGE:
            if (index == 0) platform_gamepads_devices_changed();  // every window is told
            break;
        case WM_ERASEBKGND:
            // Notify the OS that erasing will be handled by the application to prevent flicker.
            if (index > 0 && !window->is_drawn) {
                RECT client;
                GetClientRect(hwnd, &client);
                SetDCBrushColor((HDC)w_param, WINDOW_EMPTY_COLOR);
                FillRect((HDC)w_param, &client, (HBRUSH)GetStockObject(DC_BRUSH));
            }
            *out_result = 1;
            return true;
        case WM_PAINT:
            platform_window_picture_lost(index);
            break;  // the default handler tells Windows that it is done
        case WM_SETCURSOR:
            if (LOWORD(l_param) != HTCLIENT) break;  // borders keep their own
            cursor_apply(index);
            *out_result = TRUE;
            return true;
        case WM_CLOSE:
            if (platform_window_close_requested(index)) event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
            return true;
        case WM_DESTROY:
            if (index == 0) PostQuitMessage(0);
            return true;
        //START Loops of Windows
        // It moves and resizes a window, or shows its menu, without returning until that is done. Frames go on with a timer.
        case WM_ENTERSIZEMOVE:
        case WM_ENTERMENULOOP:
            SetTimer(hwnd, FRAME_TIMER, USER_TIMER_MINIMUM, 0);
            break;
        case WM_EXITSIZEMOVE:
        case WM_EXITMENULOOP:
            KillTimer(hwnd, FRAME_TIMER);
            break;
        case WM_TIMER:
            if (w_param != FRAME_TIMER) break;
            platform_windows_frame_run();
            return true;
        case WM_NCLBUTTONDOWN:
            // Windows waits for half a second whether the mouse moves, before it begins that loop: so it does. As SDL does it.
            if (w_param == HTCAPTION) {
                POINT point = {GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param)};
                ScreenToClient(hwnd, &point);
                PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(point.x, point.y));
            }
            break;
        //END Loops of Windows
        case WM_GETMINMAXINFO: {
            if (!window->min_width && !window->min_height) break;
            const RECT frame = window_frame_get(window->scale);
            POINT* min = &((MINMAXINFO*)l_param)->ptMinTrackSize;
            const LONG width = (LONG)((f32)window->min_width * window->scale + 0.5f) + frame.right - frame.left;
            const LONG height = (LONG)((f32)window->min_height * window->scale + 0.5f) + frame.bottom - frame.top;
            // A title bar needs some room, too.
            if (width > min->x) min->x = width;
            if (height > min->y) min->y = height;
            return true;
        }
        case 0x02E0: {  // WM_DPICHANGED: moved to another screen, or the setting changed
            window->scale = (f32)HIWORD(w_param) / 96.0f;
            const RECT* suggested = (const RECT*)l_param;
            SetWindowPos(hwnd, 0, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            // It can have the same size as before, and then there is no WM_SIZE.
            if (!window->waits) window_size_send(index);
            return true;
        }
        case WM_SHOWWINDOW:
            if (!window->waits) platform_window_hidden_set(index, !w_param);
            break;
        case WM_SIZE:
            // The application layer should pick this up, but not handle it, as it should be visible to other parts of the application.
            if (!window->waits) window_size_send(index);
            break;
        case WM_CHAR: {
            // UTF-16 code units; a character outside the BMP comes as a surrogate pair.
            // Bit 30: the key was already down, an OS repeat. The engine times repeats itself.
            static u16 high_surrogate = 0;
            if (l_param & (1 << 30)) return true;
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
            return true;
        }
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

            // Pressed in another window, such as the one that closed the window above this. Bit 30: an OS repeat.
            u8* held_before = &window->keys_held_before[(key & 0xFF) / 8];
            const u8 held_bit = (u8)(1u << (key % 8));
            if (pressed && (l_param & (1 << 30)) && (*held_before & held_bit)) return true;
            *held_before &= (u8)~held_bit;

            if (pressed && key == KEY_ESCAPE && tab_drag.is_active) {
                tab_drag_end(false);
                return true;  // it does nothing else
            }

            // Pass to the input subsystem for processing.
            input_process_key(key, pressed);

            // Handled, to prevent default window behaviour for some keypresses, such as alt. Alt+F4 closes the window.
            return !(msg == WM_SYSKEYDOWN && w_param == VK_F4);
        }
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
                if (msg == WM_POINTERLEAVE || msg == WM_POINTERCAPTURECHANGED) {
                    tab_drag_interrupted(index);
                    platform_pen_cancelled();  // nothing, if it lifted before
                } else if (!pen_moved(hwnd, id)) {
                    break;  // then it is a mouse
                }
                return true;
            }
            if (type != PT_TOUCH || msg == WM_POINTERLEAVE) break;
            if (msg == WM_POINTERCAPTURECHANGED || (msg == WM_POINTERUP && IS_POINTER_CANCELED_WPARAM(w_param))) {
                tab_drag_interrupted(index);
                platform_touch_cancelled(id);
                return true;
            }
            POINT point = {GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param)};
            ScreenToClient(hwnd, &point);
            if (msg == WM_POINTERDOWN) platform_touch_pressed(id, (i16)point.x, (i16)point.y);
            else platform_touch_moved(id, (i16)point.x, (i16)point.y);
            if (msg == WM_POINTERUP) platform_touch_released(id);
            return true;
        }
        case WM_SETTINGCHANGE:
            win32_shell_setting_changed();
            break;
        case WM_DROPFILES:
            files_dropped((HDROP)w_param);
            return true;
        case WM_GETOBJECT: {
            i64 result;
            if (index > 0 || !platform_access_wm_getobject(w_param, l_param, &result)) break;
            *out_result = (LRESULT)result;
            return true;
        }
        case WM_SETFOCUS:
            window_focused(index);
            return true;
        case WM_KILLFOCUS:
            tab_drag_interrupted(index);
            platform_window_focus_changed(index, false);
            input_process_focus_lost();
            return true;
        case WM_CAPTURECHANGED:
            if (window->has_capture && (HWND)l_param != hwnd) window_capture_lost(index);
            break;
        case WM_MOUSEMOVE: {
            if (index == 0 && state_ptr && state_ptr->mouse_locked) break;  // WM_INPUT has it
            // Mouse move
            i32 x_position = GET_X_LPARAM(l_param);
            i32 y_position = GET_Y_LPARAM(l_param);

            // Pass over to the input subsystem.
            input_process_mouse_move(x_position, y_position);
        } break;
        case WM_MOUSEWHEEL:  // finer wheels and touchpads send parts of a step
        case WM_MOUSEHWHEEL: {
            const f32 steps = (f32)GET_WHEEL_DELTA_WPARAM(w_param) / WHEEL_DELTA;
            // Touchpad pinches come as a wheel with Ctrl, though the key isn't down. The window with the focus knows that.
            platform_window_input_use(focus_window);
            const b8 is_pinch = msg == WM_MOUSEWHEEL && platform_pinch_is_wheel((GET_KEYSTATE_WPARAM(w_param) & MK_CONTROL) != 0);
            platform_window_input_use(index);
            // Windows can send it to the window with the focus, but it is for the one below the pointer.
            const u32 below = pointer_window_get();
            if (below != INVALID_ID) platform_window_input_use(below);
            if (is_pinch) platform_pinch_zoomed(expf(steps * 0.25f));
            else if (msg == WM_MOUSEWHEEL) input_process_mouse_wheel(0.0f, steps);
            else input_process_mouse_wheel(steps, 0.0f);
            // Not to the default handler: it is no child's, and it was for this program.
            return true;
        }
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

            // While a button is held, the window gets the mouse also outside of it.
            if (pressed && !window->has_capture) {
                SetCapture(hwnd);
                window->has_capture = true;
            }

            // Pass over to the input subsystem.
            if (mouse_button != BUTTON_MAX_BUTTONS) {
                input_process_button(mouse_button, pressed);
            }

            // It may have closed by that.
            if (window->handle == hwnd && window->has_capture && !(w_param & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) {
                window->has_capture = false;
                ReleaseCapture();
            }
        } break;
    }
    return false;
}

LRESULT CALLBACK win32_process_message(HWND hwnd, u32 msg, WPARAM w_param, LPARAM l_param) {
    u32 index = window_find(hwnd);
    if (index == INVALID_ID && opening_window != INVALID_ID) {
        index = opening_window;
        windows[index].handle = hwnd;
    }
    if (index == INVALID_ID) return DefWindowProcW(hwnd, msg, w_param, l_param);
    // Many of these come from inside a call, such as SetWindowPos, while the engine or a program has a window's state current.
    INPUT_STATE* before = input_state_get_current();
    LRESULT result = 0;
    // One that closes in the middle of a frame is still there, but gets no input. It must not be destroyed twice.
    const b8 is_done = platform_window_input_use(index) ? window_message(index, msg, w_param, l_param, &result) : msg == WM_CLOSE;
    if (!is_done) {
        input_state_set_current(0);  // Windows may send others from there, and run frames
        result = DefWindowProcW(hwnd, msg, w_param, l_param);
    }
    input_state_set_current(before);
    return result;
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
