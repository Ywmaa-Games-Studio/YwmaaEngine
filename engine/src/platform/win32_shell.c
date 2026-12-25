/**
 * @file win32_shell.c
 * @brief platform_shell.h on Windows. Each file dialog has a thread, because it only returns when it is closed. Notifications
 * and the tray share another one: Explorer can take seconds to answer, and an open menu keeps its thread, too.
 */
#include "defines.h"

#if YPLATFORM_WINDOWS

#include "core/logger.h"
#include "platform/platform_shell.h"
#include "platform/win32_shell.h"

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// Written out, so that no library with all of Windows' names is needed.
static const GUID CLASS_OPEN = {0xdc1c5a9c, 0xe88a, 0x4dde, {0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7}};
static const GUID CLASS_SAVE = {0xc0b4e2f3, 0xba21, 0x4773, {0x8d, 0xba, 0x33, 0x5e, 0xc9, 0x46, 0xeb, 0x8b}};
static const GUID INTERFACE_DIALOG = {0x42f85136, 0xdb7e, 0x439c, {0x85, 0xf1, 0xe4, 0x07, 0x5d, 0x13, 0x5f, 0xc8}};
static const GUID INTERFACE_OPEN = {0xd57c7288, 0xd4ad, 0x4768, {0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60}};
static const GUID INTERFACE_ITEM = {0x43826d1e, 0xe718, 0x42ee, {0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe}};

#define DIALOGS_MAX 16
#define STOP_MILLISECONDS 2000
#define MESSAGE_CANCEL (WM_APP + 1)
#define MESSAGE_COMMANDS (WM_APP + 2)
#define MESSAGE_ICON (WM_APP + 3)

// The caller frees it. 0 if text is 0.
static wchar_t* wide_copy(const char* text) {
    const int units = text ? MultiByteToWideChar(CP_UTF8, 0, text, -1, 0, 0) : 0;  // with the 0 at the end
    wchar_t* wide = units > 0 ? malloc((size_t)units * sizeof(wchar_t)) : 0;
    if (wide && !MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, units)) wide[0] = 0;
    return wide;
}

// Cut where it has to be, but not within a character.
static void wide_fill(wchar_t* out, u32 size, const char* text) {
    wchar_t* wide = wide_copy(text);
    u32 length = 0;
    for (; wide && wide[length] && length + 1 < size; ++length) out[length] = wide[length];
    if (wide && wide[length] && length && IS_HIGH_SURROGATE(out[length - 1])) length--;
    out[length] = 0;
    free(wide);
}

// For a thread that ends soon. It may send messages to windows of this one meanwhile, and waits for their answer.
static b8 thread_wait(HANDLE thread, DWORD milliseconds) {
    const DWORD start = GetTickCount();
    for (;;) {
        const DWORD passed = GetTickCount() - start;
        const DWORD result = MsgWaitForMultipleObjects(1, &thread, FALSE, passed < milliseconds ? milliseconds - passed : 0, QS_SENDMESSAGE);
        if (result != WAIT_OBJECT_0 + 1) return result == WAIT_OBJECT_0;
        MSG message;
        PeekMessageW(&message, 0, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16));
    }
}

//START File dialogs
typedef struct DIALOG {
    u32 request;
    HANDLE thread;
    HWND owner;
    E_PLATFORM_FILE_DIALOG kind;
    b8 is_multiple;
    wchar_t *title, *folder, *file_name;
    COMDLG_FILTERSPEC filters[PLATFORM_FILE_FILTERS_MAX];
    u32 filter_count;
    volatile LONG is_cancelled;
    void* volatile helper;  // a window of the thread that takes MESSAGE_CANCEL
    // The answer, once the thread has ended.
    E_PLATFORM_FILE_DIALOG_RESULT result;
    char* paths;
    u32 length, count;
} DIALOG;

static DIALOG* dialogs[DIALOGS_MAX];

static void dialog_free(DIALOG* dialog) {
    if (dialog->thread) CloseHandle(dialog->thread);
    for (u32 i = 0; i < dialog->filter_count; ++i) {
        free((void*)dialog->filters[i].pszName);
        free((void*)dialog->filters[i].pszSpec);
    }
    free(dialog->title);
    free(dialog->folder);
    free(dialog->file_name);
    free(dialog->paths);
    free(dialog);
}

// The dialog, or a question in front of it, such as whether to replace a file.
static BOOL CALLBACK dialog_window_close(HWND window, LPARAM unused) {
    wchar_t name[16];
    if (!IsWindowVisible(window) || !IsWindowEnabled(window) || !GetClassNameW(window, name, 16) || wcscmp(name, L"#32770") != 0) return TRUE;
    if (GetDlgItem(window, IDNO) && !GetDlgItem(window, IDCANCEL)) PostMessageW(window, WM_COMMAND, IDNO, 0);
    else PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

static LRESULT CALLBACK helper_process(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == MESSAGE_CANCEL) {
        SetTimer(window, 1, 30, 0);  // again and again: it may not be there yet
        return 0;
    }
    if (message == WM_TIMER) {
        EnumThreadWindows(GetCurrentThreadId(), dialog_window_close, 0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

static void path_add(DIALOG* dialog, IShellItem* item) {
    wchar_t* wide = 0;
    if (FAILED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &wide)) || !wide) return;
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, 0, 0, 0, 0);
    char* grown = size > 1 ? realloc(dialog->paths, dialog->length + (u32)size) : 0;
    if (grown) {
        dialog->paths = grown;
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, grown + dialog->length, size, 0, 0);
        dialog->length += (u32)size;
        dialog->count++;
    }
    CoTaskMemFree(wide);
}

static void paths_read(DIALOG* dialog, IFileDialog* window) {
    IShellItem* item = 0;
    if (!dialog->is_multiple) {
        if (FAILED(IFileDialog_GetResult(window, &item))) return;
        path_add(dialog, item);
        IShellItem_Release(item);
        return;
    }
    IFileOpenDialog* open = 0;
    IShellItemArray* items = 0;
    if (FAILED(IFileDialog_QueryInterface(window, &INTERFACE_OPEN, (void**)&open))) return;
    DWORD count = 0;
    if (SUCCEEDED(IFileOpenDialog_GetResults(open, &items))) {
        IShellItemArray_GetCount(items, &count);
        for (DWORD i = 0; i < count; ++i) {
            if (FAILED(IShellItemArray_GetItemAt(items, i, &item))) continue;
            path_add(dialog, item);
            IShellItem_Release(item);
        }
        IShellItemArray_Release(items);
    }
    IFileOpenDialog_Release(open);
}

static void dialog_set_up(const DIALOG* dialog, IFileDialog* window) {
    DWORD options = 0;
    IFileDialog_GetOptions(window, &options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (dialog->kind == PLATFORM_FILE_DIALOG_FOLDER) options |= FOS_PICKFOLDERS;
    if (dialog->kind == PLATFORM_FILE_DIALOG_OPEN) options |= FOS_FILEMUSTEXIST;
    if (dialog->kind == PLATFORM_FILE_DIALOG_SAVE) options |= FOS_OVERWRITEPROMPT;
    if (dialog->is_multiple) options |= FOS_ALLOWMULTISELECT;
    IFileDialog_SetOptions(window, options);
    if (dialog->title) IFileDialog_SetTitle(window, dialog->title);
    if (dialog->file_name && dialog->kind == PLATFORM_FILE_DIALOG_SAVE) IFileDialog_SetFileName(window, dialog->file_name);
    if (dialog->filter_count && dialog->kind != PLATFORM_FILE_DIALOG_FOLDER) {
        IFileDialog_SetFileTypes(window, dialog->filter_count, dialog->filters);
        // Once there is one, the dialog adds the extension of the chosen filter by itself.
        wchar_t extension[32];
        const wchar_t* pattern = dialog->filters[0].pszSpec;
        const size_t length = wcsncmp(pattern, L"*.", 2) == 0 ? wcscspn(pattern + 2, L";*") : 0;
        if (dialog->kind == PLATFORM_FILE_DIALOG_SAVE && length && length < 32) {
            wmemcpy(extension, pattern + 2, length);
            extension[length] = 0;
            IFileDialog_SetDefaultExtension(window, extension);
        }
    }
    IShellItem* folder = 0;
    if (dialog->folder && SUCCEEDED(SHCreateItemFromParsingName(dialog->folder, 0, &INTERFACE_ITEM, (void**)&folder))) {
        IFileDialog_SetFolder(window, folder);
        IShellItem_Release(folder);
    }
}

static DWORD WINAPI dialog_run(void* argument) {
    DIALOG* dialog = argument;
    dialog->result = PLATFORM_FILE_DIALOG_FAILED;
    if (FAILED(CoInitializeEx(0, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 0;
    const WNDCLASSW helper_class = {.lpfnWndProc = helper_process, .hInstance = GetModuleHandleW(0), .lpszClassName = L"YWMAA_dialog_helper"};
    RegisterClassW(&helper_class);  // fails if there is one already, which is as good
    HWND helper = CreateWindowExW(0, helper_class.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, 0, helper_class.hInstance, 0);
    InterlockedExchangePointer(&dialog->helper, helper);
    IFileDialog* window = 0;
    if (SUCCEEDED(CoCreateInstance(dialog->kind == PLATFORM_FILE_DIALOG_SAVE ? &CLASS_SAVE : &CLASS_OPEN, 0, CLSCTX_INPROC_SERVER, &INTERFACE_DIALOG, (void**)&window))) {
        dialog_set_up(dialog, window);
        if (InterlockedCompareExchange(&dialog->is_cancelled, 0, 0)) {
            dialog->result = PLATFORM_FILE_DIALOG_CANCELLED;
        } else {
            const HRESULT result = IFileDialog_Show(window, dialog->owner);
            if (SUCCEEDED(result)) {
                paths_read(dialog, window);
                dialog->result = PLATFORM_FILE_DIALOG_CHOSEN;
            } else if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
                dialog->result = PLATFORM_FILE_DIALOG_CANCELLED;
            }
        }
        IFileDialog_Release(window);
    }
    InterlockedExchangePointer(&dialog->helper, 0);
    if (helper) DestroyWindow(helper);
    CoUninitialize();
    return 0;
}

static b8 win32_dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    u32 slot = 0;
    while (slot < DIALOGS_MAX && dialogs[slot]) slot++;
    DIALOG* dialog = slot < DIALOGS_MAX ? calloc(1, sizeof(DIALOG)) : 0;
    if (!dialog) return false;
    dialog->request = request;
    dialog->kind = config->kind;
    dialog->is_multiple = config->is_multiple;
    dialog->title = wide_copy(config->title);
    dialog->folder = wide_copy(config->folder);
    dialog->file_name = wide_copy(config->file_name);
    for (wchar_t* c = dialog->folder; c && *c; ++c) {
        if (*c == L'/') *c = L'\\';
    }
    for (u32 i = 0; i < config->filter_count; ++i) {
        const COMDLG_FILTERSPEC filter = {wide_copy(config->filters[i].name ? config->filters[i].name : ""),
                                          wide_copy(config->filters[i].patterns ? config->filters[i].patterns : "*")};
        dialog->filters[dialog->filter_count++] = filter;
        if (!filter.pszName || !filter.pszSpec) {
            dialog_free(dialog);
            return false;
        }
    }
    struct {
        HINSTANCE instance;
        HWND window;
    } handle = {0};
    u64 size = 0;
    platform_window_handle_info_get(config->window, &size, 0);
    if (size == sizeof(handle)) platform_window_handle_info_get(config->window, &size, &handle);
    dialog->owner = handle.window;
    dialog->thread = CreateThread(0, 0, dialog_run, dialog, 0, 0);
    if (!dialog->thread) {
        dialog_free(dialog);
        return false;
    }
    dialogs[slot] = dialog;
    return true;
}

static void dialog_cancel(DIALOG* dialog) {
    InterlockedExchange(&dialog->is_cancelled, 1);
    HWND helper = InterlockedCompareExchangePointer(&dialog->helper, 0, 0);
    if (helper) PostMessageW(helper, MESSAGE_CANCEL, 0, 0);
}

static void win32_dialog_cancel(u32 request) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (dialogs[i] && dialogs[i]->request == request) dialog_cancel(dialogs[i]);
    }
}

// Its window would be destroyed from another thread with the owner, and the owner stay disabled.
static void win32_window_closing(u32 request) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (dialogs[i] && dialogs[i]->request == request) thread_wait(dialogs[i]->thread, STOP_MILLISECONDS);
    }
}

static void dialogs_update(void) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        DIALOG* dialog = dialogs[i];
        if (!dialog || WaitForSingleObject(dialog->thread, 0) != WAIT_OBJECT_0) continue;
        dialogs[i] = 0;
        if (dialog->result == PLATFORM_FILE_DIALOG_FAILED) platform_shell_dialog_unavailable(dialog->request);
        else platform_shell_dialog_answered(dialog->request, dialog->result, dialog->paths, dialog->count);
        dialog_free(dialog);
    }
}

static void dialogs_stop(void) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (dialogs[i]) dialog_cancel(dialogs[i]);
    }
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (!dialogs[i]) continue;
        // One that hangs keeps its memory, and ends with the program.
        if (thread_wait(dialogs[i]->thread, STOP_MILLISECONDS)) dialog_free(dialogs[i]);
        dialogs[i] = 0;
    }
}
//END File dialogs

//START Notifications and tray
typedef enum E_COMMAND { COMMAND_NOTE_SHOW, COMMAND_NOTE_REMOVE, COMMAND_TRAY_SET, COMMAND_TRAY_REMOVE } E_COMMAND;

typedef struct COMMAND {
    struct COMMAND* next;
    E_COMMAND kind;
    u32 id;
    PLATFORM_TRAY_CONFIG* tray;
    wchar_t title[64], text[256];
} COMMAND;

typedef struct ANSWER {
    struct ANSWER* next;
    b8 is_tray;
    u32 id;
    E_PLATFORM_NOTIFICATION_EVENT event;
} ANSWER;

// Shared with the thread, and never freed if that hangs.
typedef struct LINK {
    CRITICAL_SECTION section;
    HANDLE thread;
    HWND window;  // 0: not made yet, or there is none
    COMMAND *commands, **commands_end;
    ANSWER *answers, **answers_end;
    b8 stops;
    char name[128];
    // Only the thread uses these.
    PLATFORM_TRAY_CONFIG* tray;
    HICON icon;
    b8 is_shown;
    u32 note;  // the one that is shown, 0: none
    UINT taskbar_created;
} LINK;

static LINK* link_state;

static void answer_send(LINK* link, b8 is_tray, u32 id, E_PLATFORM_NOTIFICATION_EVENT event) {
    ANSWER* answer = malloc(sizeof(ANSWER));
    if (!answer) return;
    *answer = (ANSWER){0, is_tray, id, event};
    EnterCriticalSection(&link->section);
    *link->answers_end = answer;
    link->answers_end = &answer->next;
    LeaveCriticalSection(&link->section);
}

static HICON icon_make(const PLATFORM_TRAY_CONFIG* tray) {
    if (!tray || !tray->icon) return 0;
    const u32 width = tray->icon_width, height = tray->icon_height;
    BITMAPV5HEADER header = {.bV5Size = sizeof(header), .bV5Width = (LONG)width, .bV5Height = -(LONG)height, .bV5Planes = 1, .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS,
                             .bV5RedMask = 0x00FF0000, .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF, .bV5AlphaMask = 0xFF000000};
    void* memory = 0;
    HDC screen = GetDC(0);
    HBITMAP color = CreateDIBSection(screen, (BITMAPINFO*)&header, DIB_RGB_COLORS, &memory, 0, 0);
    ReleaseDC(0, screen);
    HBITMAP mask = CreateBitmap((int)width, (int)height, 1, 1, 0);
    HICON icon = 0;
    if (color && mask) {
        u8* pixels = memory;
        for (u32 i = 0; i < width * height; ++i) {
            pixels[i * 4 + 0] = tray->icon[i * 4 + 2];
            pixels[i * 4 + 1] = tray->icon[i * 4 + 1];
            pixels[i * 4 + 2] = tray->icon[i * 4 + 0];
            pixels[i * 4 + 3] = tray->icon[i * 4 + 3];
        }
        icon = CreateIconIndirect(&(ICONINFO){.fIcon = TRUE, .hbmMask = mask, .hbmColor = color});
    }
    if (color) DeleteObject(color);
    if (mask) DeleteObject(mask);
    return icon;
}

static BOOL icon_send(LINK* link, DWORD what, NOTIFYICONDATAW* data) {
    data->cbSize = sizeof(*data);
    data->hWnd = link->window;
    data->uID = 1;
    return Shell_NotifyIconW(what, data);
}

// The one icon is also there while a notification needs it.
static b8 icon_update(LINK* link) {
    NOTIFYICONDATAW data = {0};
    if (!link->tray && !link->note) {
        if (link->is_shown) icon_send(link, NIM_DELETE, &data);
        link->is_shown = false;
        return true;
    }
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = MESSAGE_ICON;
    data.hIcon = link->icon;
    if (!data.hIcon) data.hIcon = LoadIconW(0, (LPCWSTR)IDI_APPLICATION);
    wide_fill(data.szTip, ARRAYSIZE(data.szTip), link->tray && link->tray->tooltip ? link->tray->tooltip : link->name);
    // It may be there although Windows said that the taskbar is new: that also comes when the screen's scale changes.
    if (icon_send(link, NIM_MODIFY, &data)) {
        link->is_shown = true;
        return true;
    }
    link->is_shown = icon_send(link, NIM_ADD, &data) != 0;
    data.uVersion = NOTIFYICON_VERSION_4;
    if (link->is_shown) icon_send(link, NIM_SETVERSION, &data);
    return link->is_shown;
}

static void note_end(LINK* link, E_PLATFORM_NOTIFICATION_EVENT event) {
    if (!link->note) return;
    KillTimer(link->window, 1);
    answer_send(link, false, link->note, event);
    link->note = 0;
}

static void note_show(LINK* link, const COMMAND* command) {
    if (link->note != command->id) note_end(link, PLATFORM_NOTIFICATION_CLOSED);  // Windows shows one at a time
    link->note = command->id;
    NOTIFYICONDATAW data = {.uFlags = NIF_INFO, .dwInfoFlags = NIIF_NONE};
    // One without text wouldn't be shown.
    wmemcpy(data.szInfo, command->text[0] ? command->text : command->title, command->text[0] ? 256 : 64);
    if (command->text[0]) wmemcpy(data.szInfoTitle, command->title, 64);
    if (!data.szInfo[0]) data.szInfo[0] = L' ';
    if (!icon_update(link) || !icon_send(link, NIM_MODIFY, &data)) {
        note_end(link, PLATFORM_NOTIFICATION_FAILED);
        icon_update(link);
        return;
    }
    SetTimer(link->window, 1, 60000, 0);  // Windows doesn't tell if the user has turned notifications off
}

static void note_remove(LINK* link) {
    NOTIFYICONDATAW data = {.uFlags = NIF_INFO};
    KillTimer(link->window, 1);
    link->note = 0;
    icon_send(link, NIM_MODIFY, &data);
    icon_update(link);
}

static b8 is_right_to_left(const wchar_t* text) {
    for (; *text; ++text) {
        if ((*text >= 0x0590 && *text <= 0x08FF) || (*text >= 0xFB1D && *text <= 0xFDFF) || (*text >= 0xFE70 && *text <= 0xFEFC)) return true;
    }
    return false;
}

static void menu_show(LINK* link, int x, int y) {
    HMENU menu = link->tray && link->tray->item_count ? CreatePopupMenu() : 0;
    if (!menu) return;
    u32 ids[PLATFORM_TRAY_ITEMS_MAX];  // it may change while it is open
    b8 is_mirrored = false;
    for (u32 i = 0; i < link->tray->item_count; ++i) {
        const PLATFORM_TRAY_ITEM* item = &link->tray->items[i];
        ids[i] = item->id;
        wchar_t text[256], escaped[512];
        wide_fill(text, ARRAYSIZE(text), item->text);
        u32 length = 0;
        for (const wchar_t* c = text; *c; ++c) {
            if (*c == L'&') escaped[length++] = L'&';  // a single one marks the key to press
            escaped[length++] = *c == L'\t' ? L' ' : *c;
        }
        escaped[length] = 0;
        is_mirrored |= is_right_to_left(text);
        if (!length) AppendMenuW(menu, MF_SEPARATOR, 0, 0);
        else AppendMenuW(menu, MF_STRING | (item->is_checked ? MF_CHECKED : 0u) | (item->is_disabled ? MF_GRAYED : 0u), i + 1, escaped);
    }
    SetForegroundWindow(link->window);  // or a click elsewhere wouldn't close it
    const UINT flags = TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | (is_mirrored ? TPM_LAYOUTRTL : 0u) | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : 0u);
    const int chosen = (int)TrackPopupMenuEx(menu, flags, x, y, link->window, 0);
    PostMessageW(link->window, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (chosen > 0 && ids[chosen - 1]) answer_send(link, true, ids[chosen - 1], 0);
}

static void tray_set(LINK* link, PLATFORM_TRAY_CONFIG* tray) {
    free(link->tray);
    link->tray = tray;
    HICON before = link->icon;
    link->icon = icon_make(tray);
    icon_update(link);  // if there is no taskbar now, it comes with that
    if (before) DestroyIcon(before);
}

static COMMAND* commands_take(LINK* link, b8* out_stops) {
    EnterCriticalSection(&link->section);
    COMMAND* commands = link->commands;
    link->commands = 0;
    link->commands_end = &link->commands;
    *out_stops = link->stops;
    LeaveCriticalSection(&link->section);
    return commands;
}

static void commands_run(LINK* link) {
    b8 stops;
    for (COMMAND *command = commands_take(link, &stops), *next; command; command = next) {
        next = command->next;
        if (command->kind == COMMAND_NOTE_SHOW) note_show(link, command);
        else if (command->kind == COMMAND_NOTE_REMOVE && command->id == link->note) note_remove(link);
        else if (command->kind == COMMAND_TRAY_SET) tray_set(link, command->tray);
        else if (command->kind == COMMAND_TRAY_REMOVE) tray_set(link, 0);
        free(command);
    }
    if (!stops) return;
    EndMenu();
    DestroyWindow(link->window);
}

static LRESULT CALLBACK shell_process(HWND window, UINT message, WPARAM w, LPARAM l) {
    LINK* link = (LINK*)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (!link) return DefWindowProcW(window, message, w, l);
    if (message == link->taskbar_created) {
        note_end(link, PLATFORM_NOTIFICATION_CLOSED);
        icon_update(link);
        return 0;
    }
    switch (message) {
        case MESSAGE_COMMANDS:
            commands_run(link);
            return 0;
        case MESSAGE_ICON:
            switch (LOWORD(l)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    if (link->tray) answer_send(link, true, 0, 0);
                    break;
                case WM_CONTEXTMENU:
                    menu_show(link, GET_X_LPARAM(w), GET_Y_LPARAM(w));
                    break;
                case NIN_BALLOONUSERCLICK:
                    if (link->note) answer_send(link, false, link->note, PLATFORM_NOTIFICATION_CLICKED);
                    note_end(link, PLATFORM_NOTIFICATION_CLOSED);
                    icon_update(link);
                    break;
                case NIN_BALLOONTIMEOUT:
                case NIN_BALLOONHIDE:
                    note_end(link, PLATFORM_NOTIFICATION_CLOSED);
                    icon_update(link);
                    break;
                default:
                    break;
            }
            return 0;
        case WM_TIMER:
            note_end(link, PLATFORM_NOTIFICATION_CLOSED);
            icon_update(link);
            return 0;
        case WM_DESTROY:
            link->note = 0;
            free(link->tray);
            link->tray = 0;
            icon_update(link);
            if (link->icon) DestroyIcon(link->icon);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, w, l);
    }
}

static DWORD WINAPI shell_run(void* argument) {
    LINK* link = argument;
    const WNDCLASSW shell_class = {.lpfnWndProc = shell_process, .hInstance = GetModuleHandleW(0), .lpszClassName = L"YWMAA_shell"};
    RegisterClassW(&shell_class);
    link->taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    // Not a message-only window: those aren't told about TaskbarCreated.
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, shell_class.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, 0, 0, shell_class.hInstance, 0);
    if (!window) return 0;
    SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)link);
    EnterCriticalSection(&link->section);
    link->window = window;
    LeaveCriticalSection(&link->section);
    PostMessageW(window, MESSAGE_COMMANDS, 0, 0);
    MSG message;
    while (GetMessageW(&message, 0, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}

static void link_free(LINK* link) {
    for (COMMAND *command = link->commands, *next; command; command = next) {
        next = command->next;
        free(command->tray);
        free(command);
    }
    for (ANSWER *answer = link->answers, *next; answer; answer = next) {
        next = answer->next;
        free(answer);
    }
    if (link->thread) CloseHandle(link->thread);
    DeleteCriticalSection(&link->section);
    free(link);
}

static b8 link_start(void) {
    if (link_state) return true;
    LINK* link = calloc(1, sizeof(LINK));
    if (!link) return false;
    InitializeCriticalSection(&link->section);
    link->commands_end = &link->commands;
    link->answers_end = &link->answers;
    strncpy(link->name, platform_shell_name_get(), sizeof(link->name) - 1);
    link->thread = CreateThread(0, 0, shell_run, link, 0, 0);
    if (!link->thread) {
        link_free(link);
        return false;
    }
    link_state = link;
    return true;
}

static b8 command_send(COMMAND command) {
    COMMAND* copy = link_start() ? malloc(sizeof(COMMAND)) : 0;
    if (!copy) return false;
    *copy = command;
    EnterCriticalSection(&link_state->section);
    *link_state->commands_end = copy;
    link_state->commands_end = &copy->next;
    const HWND window = link_state->window;
    LeaveCriticalSection(&link_state->section);
    if (window) PostMessageW(window, MESSAGE_COMMANDS, 0, 0);
    return true;
}

static b8 win32_notification_show(u32 id, const PLATFORM_NOTIFICATION* notification) {
    COMMAND command = {.kind = COMMAND_NOTE_SHOW, .id = id};
    wide_fill(command.title, ARRAYSIZE(command.title), notification->title);
    wide_fill(command.text, ARRAYSIZE(command.text), notification->text);
    return command_send(command);
}

static void win32_notification_remove(u32 id) {
    if (link_state) command_send((COMMAND){.kind = COMMAND_NOTE_REMOVE, .id = id});
}

static b8 win32_tray_set(const PLATFORM_TRAY_CONFIG* config) {
    PLATFORM_TRAY_CONFIG* copy = platform_shell_tray_copy(config);
    if (!copy) return false;
    if (command_send((COMMAND){.kind = COMMAND_TRAY_SET, .tray = copy})) return true;
    free(copy);
    return false;
}

static void win32_tray_remove(void) {
    if (link_state) command_send((COMMAND){.kind = COMMAND_TRAY_REMOVE});
}

static void answers_update(void) {
    while (link_state) {
        EnterCriticalSection(&link_state->section);
        ANSWER* answer = link_state->answers;
        if (answer) link_state->answers = answer->next;
        if (!link_state->answers) link_state->answers_end = &link_state->answers;
        LeaveCriticalSection(&link_state->section);
        if (!answer) return;
        if (answer->is_tray) platform_shell_tray_event(answer->id);
        else platform_shell_notification_event(answer->id, answer->event);
        free(answer);
    }
}

static void link_stop(void) {
    LINK* link = link_state;
    link_state = 0;
    if (!link) return;
    EnterCriticalSection(&link->section);
    link->stops = true;
    const HWND window = link->window;
    LeaveCriticalSection(&link->section);
    if (window) PostMessageW(window, MESSAGE_COMMANDS, 0, 0);
    if (thread_wait(link->thread, STOP_MILLISECONDS)) link_free(link);
    else PRINT_WARNING("The taskbar doesn't answer. Going on without it.");
}
//END Notifications and tray

//START Appearance
static struct {
    b8 is_asked;    // by the program
    b8 is_changed;  // perhaps
    PLATFORM_APPEARANCE last;
} appearance;

static PLATFORM_APPEARANCE appearance_read(void) {
    PLATFORM_APPEARANCE now = {0};
    DWORD is_light = 0, size = sizeof(is_light);
    // Since Windows 10 1809.
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, 0, &is_light, &size) == ERROR_SUCCESS) {
        now.colors = is_light ? PLATFORM_COLORS_LIGHT : PLATFORM_COLORS_DARK;
    }
    BOOL is_animated = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &is_animated, 0)) now.motion = is_animated ? PLATFORM_MOTION_FULL : PLATFORM_MOTION_REDUCED;
    return now;
}

static PLATFORM_APPEARANCE win32_appearance_get(void) {
    if (!appearance.is_asked) appearance.last = appearance_read();
    appearance.is_asked = true;
    return appearance.last;
}

void win32_shell_setting_changed(void) {
    appearance.is_changed = true;
}

static void appearance_update(void) {
    if (!appearance.is_changed) return;
    appearance.is_changed = false;
    if (!appearance.is_asked) return;
    const PLATFORM_APPEARANCE now = appearance_read();
    if (now.colors == appearance.last.colors && now.motion == appearance.last.motion) return;
    appearance.last = now;
    platform_shell_appearance_changed();
}
//END Appearance

static E_PLATFORM_SHELL_SUPPORT win32_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    return PLATFORM_SHELL_SUPPORTED;
}

static void win32_update(void) {
    dialogs_update();
    answers_update();
    appearance_update();
}

static void win32_stop(void) {
    dialogs_stop();
    link_stop();
    appearance.is_asked = false;
}

static const PLATFORM_SHELL_BACKEND win32_backend = {
    .support_get = win32_support_get,
    .dialog_open = win32_dialog_open,
    .dialog_cancel = win32_dialog_cancel,
    .window_closing = win32_window_closing,
    .notification_show = win32_notification_show,
    .notification_remove = win32_notification_remove,
    .tray_set = win32_tray_set,
    .tray_remove = win32_tray_remove,
    .update = win32_update,
    .stop = win32_stop,
    .appearance_get = win32_appearance_get,
};

const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void) {
    return &win32_backend;
}

#endif  // YPLATFORM_WINDOWS
