#include "platform/win32_gamepad_raw.h"

#if YPLATFORM_WINDOWS

#include "core/logger.h"
#include "input/input.h"
#include "platform/gamepad_hid.h"
#include "platform/platform.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <hidsdi.h>

// Raw input goes to an invisible window of its own, so it can't get in the way of the real one's
// messages. Mouse lock uses raw input as well, but for mice, which Windows keeps apart.

// More than the engine has, so others can take the place of one that is unplugged.
#define MAX_DEVICES 16
#define WINDOW_CLASS L"YWMAA_raw_input_class"
// Without frames, while the user drags the window: how soon to look whether the last report is sent.
#define WRITE_RETRY_MILLISECONDS 10
#define STOP_ATTEMPTS 5
// When the program ends, to stop the motors.
#define SHUTDOWN_WAIT_MILLISECONDS 100

typedef struct HID_FUNCTIONS {
    HMODULE library;
    BOOLEAN(WINAPI* get_product_string)(HANDLE file, PVOID buffer, ULONG size);
    NTSTATUS(WINAPI* get_caps)(PHIDP_PREPARSED_DATA description, PHIDP_CAPS out_caps);
    NTSTATUS(WINAPI* get_button_caps)(HIDP_REPORT_TYPE type, PHIDP_BUTTON_CAPS out_caps, PUSHORT count, PHIDP_PREPARSED_DATA description);
    NTSTATUS(WINAPI* get_value_caps)(HIDP_REPORT_TYPE type, PHIDP_VALUE_CAPS out_caps, PUSHORT count, PHIDP_PREPARSED_DATA description);
    NTSTATUS(WINAPI* get_usages)(HIDP_REPORT_TYPE type, USAGE page, USHORT collection, PUSAGE out_usages, PULONG count, PHIDP_PREPARSED_DATA description, PCHAR report, ULONG size);
    NTSTATUS(WINAPI* get_usage_value)(HIDP_REPORT_TYPE type, USAGE page, USHORT collection, USAGE usage, PULONG out_value, PHIDP_PREPARSED_DATA description, PCHAR report, ULONG size);
} HID_FUNCTIONS;

typedef struct RUMBLE {
    HANDLE file;  // 0: it can't
    u32 report_size;
    u8* report;
    OVERLAPPED write;
    b8 is_writing;
    b8 is_awake;  // over Bluetooth, the first report only switches it to rumbling
    b8 changed;   // to send
    f32 low, high;
    f64 end;      // 0: not rumbling
    u32 failures;
} RUMBLE;

typedef struct RAW_DEVICE {
    HANDLE handle;  // 0: none
    u32 slot;       // INPUT_MAX_GAMEPADS while there are too many gamepads
    INPUT_GAMEPAD_INFO info;
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];

    b8 is_playstation;
    PLAYSTATION_GAMEPAD playstation;
    RUMBLE rumble;

    // Others.
    PHIDP_PREPARSED_DATA description;
    HID_GAMEPAD hid;
    u32 hid_buttons;
    i32 hid_values[HID_AXIS_COUNT];
    u8 axis_bits[HID_AXIS_COUNT];
} RAW_DEVICE;

static struct {
    HID_FUNCTIONS hid;
    HWND window;
    RAW_DEVICE devices[MAX_DEVICES];
} state;

static b8 library_load(void) {
    HID_FUNCTIONS* hid = &state.hid;
    hid->library = LoadLibraryA("hid.dll");
    if (!hid->library) return false;
    *(FARPROC*)&hid->get_product_string = GetProcAddress(hid->library, "HidD_GetProductString");
    *(FARPROC*)&hid->get_caps = GetProcAddress(hid->library, "HidP_GetCaps");
    *(FARPROC*)&hid->get_button_caps = GetProcAddress(hid->library, "HidP_GetButtonCaps");
    *(FARPROC*)&hid->get_value_caps = GetProcAddress(hid->library, "HidP_GetValueCaps");
    *(FARPROC*)&hid->get_usages = GetProcAddress(hid->library, "HidP_GetUsages");
    *(FARPROC*)&hid->get_usage_value = GetProcAddress(hid->library, "HidP_GetUsageValue");
    if (hid->get_product_string && hid->get_caps && hid->get_button_caps && hid->get_value_caps && hid->get_usages && hid->get_usage_value) return true;
    FreeLibrary(hid->library);
    memset(hid, 0, sizeof(*hid));
    return false;
}

//START Rumble
static void CALLBACK rumble_timer(HWND window, UINT message, UINT_PTR timer, DWORD time);

static void rumble_open(RAW_DEVICE* device, const wchar_t* path, u32 report_size) {
    RUMBLE* rumble = &device->rumble;
    if (report_size == 0) return;
    // Fails while another program has it for itself. Then there is only no rumble.
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
    if (file == INVALID_HANDLE_VALUE) return;
    rumble->report_size = report_size > PLAYSTATION_RUMBLE_SIZE ? report_size : PLAYSTATION_RUMBLE_SIZE;
    rumble->report = malloc(rumble->report_size);
    rumble->write.hEvent = CreateEventW(0, TRUE, FALSE, 0);
    if (!rumble->report || !rumble->write.hEvent) {
        free(rumble->report);
        if (rumble->write.hEvent) CloseHandle(rumble->write.hEvent);
        CloseHandle(file);
        memset(rumble, 0, sizeof(*rumble));
        return;
    }
    rumble->report_size = report_size;
    rumble->file = file;
}

static void rumble_close(RUMBLE* rumble) {
    if (!rumble->file) return;
    if (rumble->is_writing) {
        // Windows writes from our memory until it says so.
        DWORD written;
        CancelIoEx(rumble->file, &rumble->write);
        GetOverlappedResult(rumble->file, &rumble->write, &written, TRUE);
    }
    CloseHandle(rumble->file);
    CloseHandle(rumble->write.hEvent);
    free(rumble->report);
    memset(rumble, 0, sizeof(*rumble));
}

static void rumble_failed(RUMBLE* rumble) {
    // Motors that keep running are worse than ones that don't start: only stopping is tried again.
    rumble->changed = rumble->end == 0.0 && ++rumble->failures < STOP_ATTEMPTS;
}

// Never waits: what is to be sent stays noted until the report before it is through.
static void rumble_update(RAW_DEVICE* device, f64 now) {
    RUMBLE* rumble = &device->rumble;
    if (!rumble->file) return;
    if (rumble->end != 0.0 && now >= rumble->end) {
        rumble->end = 0.0;
        rumble->low = rumble->high = 0.0f;
        rumble->changed = true;
        rumble->failures = 0;
    }
    if (rumble->is_writing) {
        DWORD written;
        if (!GetOverlappedResult(rumble->file, &rumble->write, &written, FALSE)) {
            if (GetLastError() == ERROR_IO_INCOMPLETE) return;
            rumble_failed(rumble);
        }
        rumble->is_writing = false;
    }
    if (!rumble->changed) return;

    u8 report[PLAYSTATION_RUMBLE_SIZE];
    u32 size;
    if (device->playstation.bluetooth && !rumble->is_awake) {
        size = playstation_gamepad_wake(&device->playstation, report);
        rumble->is_awake = true;
    } else {
        size = playstation_gamepad_rumble(&device->playstation, rumble->low, rumble->high, report);
        rumble->changed = false;
    }
    // Windows takes only the full length, whatever the report needs.
    memset(rumble->report, 0, rumble->report_size);
    memcpy(rumble->report, report, size < rumble->report_size ? size : rumble->report_size);
    ResetEvent(rumble->write.hEvent);
    rumble->is_writing = WriteFile(rumble->file, rumble->report, rumble->report_size, 0, &rumble->write) || GetLastError() == ERROR_IO_PENDING;
    if (!rumble->is_writing) rumble_failed(rumble);
}

static void rumbles_update(f64 now) {
    b8 is_waiting = false;
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        if (!state.devices[i].handle) continue;
        rumble_update(&state.devices[i], now);
        if (state.devices[i].rumble.changed) is_waiting = true;
    }
    if (is_waiting && state.window) SetTimer(state.window, 1, WRITE_RETRY_MILLISECONDS, rumble_timer);
}

// No frames run while the user moves or resizes the window, but timers do.
static void CALLBACK rumble_timer(HWND window, UINT message, UINT_PTR timer, DWORD time) {
    (void)message; (void)time;
    const f64 now = platform_get_absolute_time();
    KillTimer(window, timer);
    rumbles_update(now);
    // Should a timer be early.
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        const f64 end = state.devices[i].rumble.end;
        if (state.devices[i].handle && end != 0.0) SetTimer(window, 2 + i, (UINT)((end - now) * 1000.0) + 1, rumble_timer);
    }
}

static void rumbles_stop(void) {
    b8 is_rumbling = false;
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        RUMBLE* rumble = &state.devices[i].rumble;
        if (!rumble->file) continue;
        if (rumble->end != 0.0) {
            rumble->end = 0.0;
            rumble->low = rumble->high = 0.0f;
            rumble->changed = true;
            rumble->failures = 0;
        }
        if (rumble->changed || rumble->is_writing) is_rumbling = true;
    }
    for (u32 waited = 0; is_rumbling && waited < SHUTDOWN_WAIT_MILLISECONDS; waited += 5) {
        is_rumbling = false;
        for (u32 i = 0; i < MAX_DEVICES; ++i) {
            RUMBLE* rumble = &state.devices[i].rumble;
            rumble_update(&state.devices[i], platform_get_absolute_time());
            if (rumble->changed || rumble->is_writing) is_rumbling = true;
        }
        if (is_rumbling) Sleep(5);
    }
}

b8 win32_gamepad_raw_rumble(u32 slot, f32 low, f32 high, f32 seconds) {
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        RAW_DEVICE* device = &state.devices[i];
        RUMBLE* rumble = &device->rumble;
        if (!device->handle || device->slot != slot) continue;
        if (!rumble->file) return false;
        const f64 now = platform_get_absolute_time();
        const b8 on = (low > 0.0f || high > 0.0f) && seconds > 0.0f;
        rumble->low = on ? low : 0.0f;
        rumble->high = on ? high : 0.0f;
        rumble->end = on ? now + seconds : 0.0;
        rumble->changed = true;
        rumble->failures = 0;
        rumbles_update(now);
        // One timer for each gamepad, apart from the one above.
        if (on) SetTimer(state.window, 2 + i, (UINT)(seconds * 1000.0f) + 1, rumble_timer);
        return true;
    }
    return false;
}
//END Rumble

//START Devices
static void hid_axis_add(HID_GAMEPAD_CAPS* caps, u8* axis_bits, USAGE page, USAGE usage, const HIDP_VALUE_CAPS* value) {
    const i32 axis = hid_axis_from_usage(page, usage);
    const b8 is_new = axis >= 0 && !((caps->axes >> axis) & 1);
    hid_gamepad_caps_axis(caps, page, usage, value->BitSize, value->LogicalMin, value->LogicalMax);
    if (is_new) axis_bits[axis] = value->BitSize < 32 ? (u8)value->BitSize : 32;
}

// By what the device says about itself. False if it isn't a gamepad with a layout we know.
static b8 hid_describe(RAW_DEVICE* device, const HIDP_CAPS* caps, b8 is_joystick) {
    HID_GAMEPAD_CAPS found = {.vendor = device->info.vendor, .is_joystick = is_joystick};
    USHORT count = caps->NumberInputButtonCaps;
    HIDP_BUTTON_CAPS* buttons = calloc(count ? count : 1, sizeof(HIDP_BUTTON_CAPS));
    if (buttons && count && state.hid.get_button_caps(HidP_Input, buttons, &count, device->description) == HIDP_STATUS_SUCCESS) {
        for (USHORT i = 0; i < count; ++i) {
            if (buttons[i].UsagePage != HID_USAGE_PAGE_BUTTON) continue;
            const u32 last = buttons[i].IsRange ? buttons[i].Range.UsageMax : buttons[i].NotRange.Usage;
            if (last > found.button_count) found.button_count = last;
        }
    }
    free(buttons);
    count = caps->NumberInputValueCaps;
    HIDP_VALUE_CAPS* values = calloc(count ? count : 1, sizeof(HIDP_VALUE_CAPS));
    if (values && count && state.hid.get_value_caps(HidP_Input, values, &count, device->description) == HIDP_STATUS_SUCCESS) {
        for (USHORT i = 0; i < count; ++i) {
            const u32 first = values[i].IsRange ? values[i].Range.UsageMin : values[i].NotRange.Usage;
            const u32 last = values[i].IsRange ? values[i].Range.UsageMax : first;
            for (u32 usage = first; usage <= last; ++usage) hid_axis_add(&found, device->axis_bits, values[i].UsagePage, (USAGE)usage, &values[i]);
        }
    }
    free(values);
    if (!hid_gamepad_init(&found, &device->hid)) return false;
    // Until the first report: sticks in the middle, the rest untouched.
    for (u32 i = 0; i < HID_AXIS_COUNT; ++i) {
        const i64 min = found.axis_min[i], max = found.axis_max[i];
        if (i == HID_AXIS_HAT) device->hid_values[i] = (i32)(min > INT32_MIN ? min - 1 : max);
        else device->hid_values[i] = (i32)(device->hid.axis_targets[i] > GAMEPAD_AXIS_LEFT_TRIGGER ? min : (min + max) / 2);
    }
    return true;
}

static void product_name_get(const wchar_t* path, INPUT_GAMEPAD_INFO* info) {
    wchar_t wide[128] = {0};
    HANDLE file = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (file != INVALID_HANDLE_VALUE) {
        if (!state.hid.get_product_string(file, wide, sizeof(wide) - sizeof(wchar_t))) wide[0] = 0;
        CloseHandle(file);
    }
    char name[sizeof(wide) / sizeof(wchar_t) * 3 + 1] = {0};
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name) - 1, 0, 0);
    size_t length = strlen(name);
    if (length >= sizeof(info->name)) {
        length = sizeof(info->name) - 1;
        while (length > 0 && ((u8)name[length] & 0xC0) == 0x80) --length;  // not in the middle of a letter
    }
    memcpy(info->name, name, length);
    info->name[length] = 0;
    if (!info->name[0]) snprintf(info->name, sizeof(info->name), "Gamepad");
}

static void slot_take(RAW_DEVICE* device) {
    device->slot = win32_gamepad_slot_take(INPUT_MAX_GAMEPADS);
    if (device->slot == INPUT_MAX_GAMEPADS) return;
    PRINT_INFO("Gamepad %u connected: %s (%04x:%04x, raw input%s).", device->slot, device->info.name, device->info.vendor, device->info.product,
               device->is_playstation && device->playstation.bluetooth ? ", Bluetooth" : "");
}

static void device_forget(RAW_DEVICE* device) {
    rumble_close(&device->rumble);
    free(device->description);
    memset(device, 0, sizeof(*device));
}

static void device_add(HANDLE handle) {
    RAW_DEVICE* device = 0;
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        if (state.devices[i].handle == handle) return;
        if (!device && !state.devices[i].handle) device = &state.devices[i];
    }
    RID_DEVICE_INFO info = {.cbSize = sizeof(info)};
    UINT size = sizeof(info);
    if (!device || GetRawInputDeviceInfoW(handle, RIDI_DEVICEINFO, &info, &size) == (UINT)-1 || info.dwType != RIM_TYPEHID) return;
    if (info.hid.usUsagePage != HID_USAGE_PAGE_GENERIC || (info.hid.usUsage != HID_USAGE_GENERIC_GAMEPAD && info.hid.usUsage != HID_USAGE_GENERIC_JOYSTICK)) return;

    wchar_t path[512] = {0};
    size = sizeof(path) / sizeof(wchar_t) - 1;
    if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, path, &size) == (UINT)-1) return;
    char name[sizeof(path) / sizeof(wchar_t)];
    for (u32 i = 0; i < sizeof(name); ++i) name[i] = path[i] < 128 ? (char)path[i] : '?';
    if (hid_name_is_xinput(name)) return;

    size = 0;
    if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, 0, &size) == (UINT)-1 || size == 0) return;
    RAW_DEVICE added = {.handle = handle, .slot = INPUT_MAX_GAMEPADS};
    added.info.vendor = (u16)info.hid.dwVendorId;
    added.info.product = (u16)info.hid.dwProductId;
    added.description = malloc(size);
    HIDP_CAPS caps;
    if (!added.description || GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, added.description, &size) == (UINT)-1 ||
        state.hid.get_caps(added.description, &caps) != HIDP_STATUS_SUCCESS) {
        free(added.description);
        return;
    }
    added.is_playstation = playstation_gamepad_init(added.info.vendor, added.info.product, caps.InputReportByteLength, &added.playstation);
    if (added.is_playstation) {
        snprintf(added.info.name, sizeof(added.info.name), "%s", playstation_gamepad_name(&added.playstation));
        rumble_open(&added, path, caps.OutputReportByteLength);
    } else if (hid_describe(&added, &caps, info.hid.usUsage == HID_USAGE_GENERIC_JOYSTICK)) {
        product_name_get(path, &added.info);
    } else {
        PRINT_INFO("Gamepads: %04x:%04x has no layout we know, ignored.", added.info.vendor, added.info.product);
        free(added.description);
        return;
    }
    *device = added;
    slot_take(device);
}

static void device_remove(HANDLE handle) {
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        RAW_DEVICE* device = &state.devices[i];
        if (device->handle != handle) continue;
        if (device->slot < INPUT_MAX_GAMEPADS) {
            PRINT_INFO("Gamepad %u disconnected: %s.", device->slot, device->info.name);
            // Now, or another one that comes before the next frame would look like the same.
            input_process_gamepad_disconnected(device->slot);
            win32_gamepad_slot_free(device->slot);
        }
        device_forget(device);
        return;
    }
}

static void devices_find(void) {
    UINT count = 0;
    if (GetRawInputDeviceList(0, &count, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1 || count == 0) return;
    count += 8;  // some may come meanwhile
    RAWINPUTDEVICELIST* list = malloc(count * sizeof(RAWINPUTDEVICELIST));
    if (!list) return;
    const UINT found = GetRawInputDeviceList(list, &count, sizeof(RAWINPUTDEVICELIST));
    for (UINT i = 0; found != (UINT)-1 && i < found; ++i) {
        if (list[i].dwType == RIM_TYPEHID) device_add(list[i].hDevice);
    }
    free(list);
}
//END Devices

//START Reports
// False if there was nothing for a gamepad in it.
static b8 hid_report_read(RAW_DEVICE* device, u8* report, u32 size) {
    b8 is_known = false;
    USAGE usages[128];
    ULONG count = sizeof(usages) / sizeof(usages[0]);
    if (state.hid.get_usages(HidP_Input, HID_USAGE_PAGE_BUTTON, 0, usages, &count, device->description, (PCHAR)report, size) == HIDP_STATUS_SUCCESS) {
        is_known = true;
        device->hid_buttons = 0;
        for (ULONG i = 0; i < count; ++i) {
            if (usages[i] >= 1 && usages[i] <= 32) device->hid_buttons |= 1u << (usages[i] - 1);
        }
    }
    static const struct { USAGE page, usage; } axis_usages[HID_AXIS_COUNT] = {
        [HID_AXIS_X] = {0x01, 0x30}, [HID_AXIS_Y] = {0x01, 0x31}, [HID_AXIS_Z] = {0x01, 0x32},
        [HID_AXIS_RX] = {0x01, 0x33}, [HID_AXIS_RY] = {0x01, 0x34}, [HID_AXIS_RZ] = {0x01, 0x35},
        [HID_AXIS_HAT] = {0x01, 0x39}, [HID_AXIS_BRAKE] = {0x02, 0xC5}, [HID_AXIS_ACCELERATOR] = {0x02, 0xC4},
    };
    for (u32 i = 0; i < HID_AXIS_COUNT; ++i) {
        ULONG raw;
        if (!((device->hid.caps.axes >> i) & 1)) continue;
        if (state.hid.get_usage_value(HidP_Input, axis_usages[i].page, 0, axis_usages[i].usage, &raw, device->description, (PCHAR)report, size) != HIDP_STATUS_SUCCESS) continue;
        is_known = true;
        device->hid_values[i] = hid_axis_value(&device->hid, (E_HID_AXIS)i, raw, device->axis_bits[i]);
    }
    if (is_known) hid_gamepad_translate(&device->hid, device->hid_buttons, device->hid_values, &device->buttons, device->axes);
    return is_known;
}

static void reports_read(HRAWINPUT handle) {
    // Few reports are longer than 547 bytes, those of a DualShock 4 over Bluetooth.
    static _Alignas(8) u8 buffer[8192];
    UINT size = sizeof(buffer);
    const UINT length = GetRawInputData(handle, RID_INPUT, buffer, &size, sizeof(RAWINPUTHEADER));
    if (length == (UINT)-1 || length < sizeof(RAWINPUTHEADER)) return;
    RAWINPUT* input = (RAWINPUT*)buffer;
    if (input->header.dwType != RIM_TYPEHID) return;
    RAW_DEVICE* device = 0;
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        if (state.devices[i].handle && state.devices[i].handle == input->header.hDevice) device = &state.devices[i];
    }
    if (!device) return;
    const size_t start = (size_t)(input->data.hid.bRawData - buffer);
    const u32 report_size = input->data.hid.dwSizeHid;
    if (report_size == 0 || start > length) return;
    for (u32 i = 0; i < input->data.hid.dwCount && report_size <= (length - start) / (i + 1); ++i) {
        u8* report = buffer + start + (size_t)report_size * i;
        const b8 is_known = device->is_playstation ? playstation_gamepad_translate(&device->playstation, report, report_size, &device->buttons, device->axes)
                                                   : hid_report_read(device, report, report_size);
        if (!is_known || device->slot == INPUT_MAX_GAMEPADS) continue;
        // Each report on its own, so a tap within one frame isn't lost.
        input_process_gamepad_connected(device->slot, &device->info);
        input_process_gamepad(device->slot, device->buttons, device->axes);
    }
}

static LRESULT CALLBACK raw_message(HWND window, UINT message, WPARAM w_param, LPARAM l_param) {
    if (message == WM_INPUT) {
        reports_read((HRAWINPUT)l_param);  // the default handler cleans up
    } else if (message == WM_INPUT_DEVICE_CHANGE) {
        if (w_param == GIDC_ARRIVAL) device_add((HANDLE)l_param);
        else if (w_param == GIDC_REMOVAL) device_remove((HANDLE)l_param);
        return 0;
    }
    return DefWindowProcW(window, message, w_param, l_param);
}
//END Reports

void win32_gamepad_raw_start(void) {
    if (!library_load()) {
        PRINT_WARNING("hid.dll isn't available: only XInput's gamepads work.");
        return;
    }
    HINSTANCE instance = GetModuleHandleW(0);
    const WNDCLASSW window_class = {.lpfnWndProc = raw_message, .hInstance = instance, .lpszClassName = WINDOW_CLASS};
    RegisterClassW(&window_class);
    state.window = CreateWindowExW(0, WINDOW_CLASS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, 0, instance, 0);
    // Also without focus. Many gamepads report only changes, so a stick let go meanwhile would stay
    // pushed. The input system ignores them until the focus is back.
    const DWORD flags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    const RAWINPUTDEVICE kinds[] = {
        {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_GAMEPAD, flags, state.window},
        {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_JOYSTICK, flags, state.window},
    };
    if (!state.window || !RegisterRawInputDevices(kinds, 2, sizeof(kinds[0]))) {
        PRINT_WARNING("Raw input isn't available: only XInput's gamepads work.");
        win32_gamepad_raw_stop();
        return;
    }
    devices_find();
}

void win32_gamepad_raw_stop(void) {
    if (state.window) {
        const RAWINPUTDEVICE kinds[] = {
            {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_GAMEPAD, RIDEV_REMOVE, 0},
            {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_JOYSTICK, RIDEV_REMOVE, 0},
        };
        RegisterRawInputDevices(kinds, 2, sizeof(kinds[0]));
        rumbles_stop();
        for (u32 i = 0; i < MAX_DEVICES; ++i) {
            if (state.devices[i].handle) device_forget(&state.devices[i]);
        }
        DestroyWindow(state.window);
    }
    if (state.hid.library) {
        UnregisterClassW(WINDOW_CLASS, GetModuleHandleW(0));
        FreeLibrary(state.hid.library);
    }
    memset(&state, 0, sizeof(state));
}

void win32_gamepad_raw_update(f64 now) {
    if (!state.window) return;
    rumbles_update(now);
    for (u32 i = 0; i < MAX_DEVICES; ++i) {
        RAW_DEVICE* device = &state.devices[i];
        if (!device->handle) continue;
        if (device->slot == INPUT_MAX_GAMEPADS) slot_take(device);
        if (device->slot == INPUT_MAX_GAMEPADS) continue;
        // Every frame, for input that missed the changes (a replay, no focus).
        input_process_gamepad_connected(device->slot, &device->info);
        input_process_gamepad(device->slot, device->buttons, device->axes);
    }
}

#endif
