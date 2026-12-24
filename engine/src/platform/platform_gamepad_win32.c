#include "platform/platform_gamepad.h"

#if YPLATFORM_WINDOWS

#include "core/logger.h"
#include "input/input.h"
#include "platform/gamepad_xinput.h"
#include "platform/platform.h"
#include "platform/win32_gamepad_raw.h"

#include <stdio.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>

// XInput: Xbox gamepads and those that act like one, four at most. Loaded while running, so
// Windows without it only doesn't have those. Others come from win32_gamepad_raw.c.

// Asking for a gamepad that isn't there can take long, so at most one missing slot is asked per
// frame, and rarely: a wireless receiver doesn't always tell when a gamepad joins it.
#define SEARCH_INTERVAL 1.0
// After Windows reported a change. The gamepad is ready only some time later.
#define SEARCH_INTERVAL_CHANGED 0.1
#define SEARCH_CHANGED_SECONDS 3.0

// XInputGetCapabilitiesEx's answer, which no header has.
typedef struct CAPABILITIES_EX {
    XINPUT_CAPABILITIES capabilities;
    WORD vendor;
    WORD product;
    WORD version;
    WORD unused;
    DWORD unused_too;
} CAPABILITIES_EX;

typedef DWORD(WINAPI* PFN_GET_STATE)(DWORD index, XINPUT_STATE* out_state);
typedef DWORD(WINAPI* PFN_SET_STATE)(DWORD index, XINPUT_VIBRATION* vibration);
typedef DWORD(WINAPI* PFN_GET_CAPABILITIES_EX)(DWORD one, DWORD index, DWORD flags, CAPABILITIES_EX* out_capabilities);

typedef struct GAMEPAD_DEVICE {
    b8 connected;
    u32 slot;        // which of the engine's gamepads, INPUT_MAX_GAMEPADS while there are too many
    f64 rumble_end;  // 0: not rumbling
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];
    INPUT_GAMEPAD_INFO info;
} GAMEPAD_DEVICE;

static struct {
    b8 started;
    HMODULE library;
    PFN_GET_STATE get_state;
    PFN_SET_STATE set_state;
    PFN_GET_CAPABILITIES_EX get_capabilities_ex;  // may be missing
    GAMEPAD_DEVICE devices[INPUT_MAX_GAMEPADS];
    u32 search_slot;
    f64 search_next;
    f64 search_changed_end;
    b8 slots_taken[INPUT_MAX_GAMEPADS];
} state;

//START Slots
u32 win32_gamepad_slot_take(u32 preferred) {
    u32 slot = preferred;
    if (slot >= INPUT_MAX_GAMEPADS || state.slots_taken[slot]) {
        for (slot = 0; slot < INPUT_MAX_GAMEPADS && state.slots_taken[slot]; ++slot) {}
    }
    if (slot < INPUT_MAX_GAMEPADS) state.slots_taken[slot] = true;
    return slot;
}

void win32_gamepad_slot_free(u32 slot) {
    if (slot < INPUT_MAX_GAMEPADS) state.slots_taken[slot] = false;
}
//END Slots

static b8 library_load(void) {
    const char* names[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    for (u32 i = 0; i < 3; ++i) {
        HMODULE library = LoadLibraryA(names[i]);
        if (!library) continue;
        // Functions without a name: 100 is XInputGetStateEx, which has the logo button as well.
        state.get_state = (PFN_GET_STATE)(void*)GetProcAddress(library, (LPCSTR)100);
        if (!state.get_state) state.get_state = (PFN_GET_STATE)(void*)GetProcAddress(library, "XInputGetState");
        state.set_state = (PFN_SET_STATE)(void*)GetProcAddress(library, "XInputSetState");
        state.get_capabilities_ex = (PFN_GET_CAPABILITIES_EX)(void*)GetProcAddress(library, (LPCSTR)108);
        if (state.get_state && state.set_state) {
            state.library = library;
            PRINT_INFO("Gamepads: using %s.", names[i]);
            return true;
        }
        FreeLibrary(library);
    }
    PRINT_WARNING("XInput isn't available: no Xbox gamepads.");
    return false;
}

//START Rumble
static b8 motors_set(u32 index, f32 low, f32 high) {
    XINPUT_VIBRATION vibration = {.wLeftMotorSpeed = xinput_motor_speed(low), .wRightMotorSpeed = xinput_motor_speed(high)};
    return state.set_state(index, &vibration) == ERROR_SUCCESS;
}

// XInput rumbles until told otherwise.
static void rumbles_update(f64 now) {
    if (!state.library) return;
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        GAMEPAD_DEVICE* device = &state.devices[i];
        if (device->rumble_end == 0.0 || now < device->rumble_end) continue;
        device->rumble_end = 0.0;
        motors_set(i, 0.0f, 0.0f);
    }
}

// No frames run while the user moves or resizes the window, but timers do.
static void CALLBACK rumble_timer(HWND window, UINT message, UINT_PTR timer, DWORD time) {
    (void)window; (void)message; (void)time;
    KillTimer(0, timer);
    rumbles_update(platform_get_absolute_time());
}
//END Rumble

static void device_connect(u32 index) {
    GAMEPAD_DEVICE* device = &state.devices[index];
    *device = (GAMEPAD_DEVICE){.connected = true};
    CAPABILITIES_EX capabilities = {0};
    if (state.get_capabilities_ex && state.get_capabilities_ex(1, index, 0, &capabilities) == ERROR_SUCCESS) {
        device->info.vendor = capabilities.vendor;
        device->info.product = capabilities.product;
    }
    snprintf(device->info.name, sizeof(device->info.name), "XInput gamepad");  // it doesn't tell the real name
    device->slot = INPUT_MAX_GAMEPADS;
}

static void device_slot_take(u32 index) {
    GAMEPAD_DEVICE* device = &state.devices[index];
    device->slot = win32_gamepad_slot_take(index);
    if (device->slot == INPUT_MAX_GAMEPADS) return;
    PRINT_INFO("Gamepad %u connected: %s (%04x:%04x).", device->slot, device->info.name, device->info.vendor, device->info.product);
}

// False if there is none.
static b8 device_read(u32 index) {
    XINPUT_STATE now = {0};
    if (state.get_state(index, &now) != ERROR_SUCCESS) return false;
    const XINPUT_PAD_STATE pad = {
        .buttons = now.Gamepad.wButtons,
        .left_trigger = now.Gamepad.bLeftTrigger,
        .right_trigger = now.Gamepad.bRightTrigger,
        .left_x = now.Gamepad.sThumbLX,
        .left_y = now.Gamepad.sThumbLY,
        .right_x = now.Gamepad.sThumbRX,
        .right_y = now.Gamepad.sThumbRY,
    };
    if (!state.devices[index].connected) {
        device_connect(index);
        device_slot_take(index);
    }
    xinput_gamepad_translate(&pad, &state.devices[index].buttons, state.devices[index].axes);
    return true;
}

static void missing_search(f64 now) {
    if (now < state.search_next) return;
    state.search_next = now + (now < state.search_changed_end ? SEARCH_INTERVAL_CHANGED : SEARCH_INTERVAL);
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        const u32 slot = (state.search_slot + i) % INPUT_MAX_GAMEPADS;
        if (state.devices[slot].connected) continue;
        state.search_slot = slot + 1;
        device_read(slot);
        return;
    }
}

void platform_gamepads_devices_changed(void) {
    if (!state.library) return;
    state.search_next = 0.0;
    state.search_changed_end = platform_get_absolute_time() + SEARCH_CHANGED_SECONDS;
}

void platform_gamepads_update(void) {
    if (!state.started) {
        state.started = true;
        if (library_load()) {
            for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) device_read(i);
        }
        win32_gamepad_raw_start();
    }
    const f64 now = platform_get_absolute_time();
    if (state.library) {
        rumbles_update(now);
        for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
            GAMEPAD_DEVICE* device = &state.devices[i];
            if (!device->connected || device_read(i)) continue;
            if (device->slot < INPUT_MAX_GAMEPADS) {
                PRINT_INFO("Gamepad %u disconnected.", device->slot);
                input_process_gamepad_disconnected(device->slot);
                win32_gamepad_slot_free(device->slot);
            }
            *device = (GAMEPAD_DEVICE){0};
        }
        missing_search(now);
    }
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        GAMEPAD_DEVICE* device = &state.devices[i];
        if (!device->connected) continue;
        if (device->slot == INPUT_MAX_GAMEPADS) device_slot_take(i);
        if (device->slot == INPUT_MAX_GAMEPADS) continue;
        // Every frame, for input that missed the changes (a replay, no focus).
        input_process_gamepad_connected(device->slot, &device->info);
        input_process_gamepad(device->slot, device->buttons, device->axes);
    }
    win32_gamepad_raw_update(now);
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!state.slots_taken[i]) input_process_gamepad_disconnected(i);
    }
}

void platform_gamepads_shutdown(void) {
    win32_gamepad_raw_stop();
    if (state.library) {
        for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
            if (state.devices[i].rumble_end != 0.0) motors_set(i, 0.0f, 0.0f);
        }
        FreeLibrary(state.library);
    }
    ZeroMemory(&state, sizeof(state));
}

b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    u32 device = 0;
    while (device < INPUT_MAX_GAMEPADS && !(state.devices[device].connected && state.devices[device].slot == index)) ++device;
    if (index >= INPUT_MAX_GAMEPADS) return false;
    if (device == INPUT_MAX_GAMEPADS) return win32_gamepad_raw_rumble(index, low, high, seconds);
    const b8 on = (low > 0.0f || high > 0.0f) && seconds > 0.0f;
    if (!motors_set(device, on ? low : 0.0f, on ? high : 0.0f)) return false;
    state.devices[device].rumble_end = on ? platform_get_absolute_time() + seconds : 0.0;
    if (on) SetTimer(0, 0, (UINT)(seconds * 1000.0f) + 1, rumble_timer);
    return true;
}

#endif
