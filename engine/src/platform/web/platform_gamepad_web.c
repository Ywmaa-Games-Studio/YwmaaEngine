#include "platform/platform_gamepad.h"

#if defined(YPLATFORM_WEB)

#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdio.h>
#include <string.h>

#include "core/logger.h"
#include "input/input.h"

// The Gamepad API. Browsers show a gamepad only after one of its buttons was pressed on the page.

static b8 connected[INPUT_MAX_GAMEPADS];
static b8 warned[INPUT_MAX_GAMEPADS];

EM_JS(int, web_gamepad_rumble, (u32 index, f64 low, f64 high, f64 milliseconds), {
    const gamepad = navigator.getGamepads ? navigator.getGamepads()[index] : null;
    const actuator = gamepad && gamepad.vibrationActuator;
    if (!actuator || !actuator.playEffect) return 0;
    actuator.playEffect("dual-rumble", { duration: milliseconds, strongMagnitude: low, weakMagnitude: high }).catch(() => {});
    return 1;
})

// "Name (STANDARD GAMEPAD Vendor: 045e Product: 028e)" in Chrome, "045e-028e-Name" in Firefox.
static void info_from_id(const char* id, INPUT_GAMEPAD_INFO* out_info) {
    unsigned int vendor = 0, product = 0;
    const char* at = strstr(id, "Vendor: ");
    if (!at || sscanf(at, "Vendor: %4x Product: %4x", &vendor, &product) != 2) {
        if (sscanf(id, "%4x-%4x-", &vendor, &product) != 2) vendor = product = 0;
    }
    out_info->vendor = (u16)vendor;
    out_info->product = (u16)product;
    snprintf(out_info->name, sizeof(out_info->name), "%s", id);
}

void platform_gamepads_update(void) {
    const b8 available = emscripten_sample_gamepad_data() == EMSCRIPTEN_RESULT_SUCCESS;
    const int count = available ? emscripten_get_num_gamepads() : 0;
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        EmscriptenGamepadEvent event;
        b8 usable = (int)i < count && emscripten_get_gamepad_status((int)i, &event) == EMSCRIPTEN_RESULT_SUCCESS && event.connected;
        if (usable && strcmp(event.mapping, "standard") != 0) {
            // The browser doesn't know its layout, so the buttons could be anything.
            if (!warned[i]) PRINT_WARNING("Gamepad '%s' has no standard layout in this browser and is ignored.", event.id);
            warned[i] = true;
            usable = false;
        }
        if (!usable) {
            connected[i] = false;
            input_process_gamepad_disconnected(i);
            continue;
        }
        if (!connected[i]) PRINT_INFO("Gamepad %u connected: %s.", i, event.id);
        connected[i] = true;
        INPUT_GAMEPAD_INFO info = {0};
        info_from_id(event.id, &info);
        input_process_gamepad_connected(i, &info);

        // https://w3c.github.io/gamepad/#remapping
        static const i8 standard_buttons[17] = {
            GAMEPAD_BUTTON_SOUTH, GAMEPAD_BUTTON_EAST, GAMEPAD_BUTTON_WEST, GAMEPAD_BUTTON_NORTH,
            GAMEPAD_BUTTON_LEFT_SHOULDER, GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,  // 6 and 7: the triggers
            GAMEPAD_BUTTON_BACK, GAMEPAD_BUTTON_START, GAMEPAD_BUTTON_LEFT_STICK, GAMEPAD_BUTTON_RIGHT_STICK,
            GAMEPAD_BUTTON_DPAD_UP, GAMEPAD_BUTTON_DPAD_DOWN, GAMEPAD_BUTTON_DPAD_LEFT, GAMEPAD_BUTTON_DPAD_RIGHT,
            GAMEPAD_BUTTON_GUIDE,
        };
        u32 buttons = 0;
        for (int b = 0; b < 17 && b < event.numButtons; ++b) {
            if (standard_buttons[b] >= 0 && event.digitalButton[b]) buttons |= 1u << standard_buttons[b];
        }
        f32 axes[GAMEPAD_AXIS_COUNT] = {0};
        if (event.numAxes >= 4) {
            axes[GAMEPAD_AXIS_LEFT_X] = (f32)event.axis[0];
            axes[GAMEPAD_AXIS_LEFT_Y] = (f32)-event.axis[1];  // down is positive there
            axes[GAMEPAD_AXIS_RIGHT_X] = (f32)event.axis[2];
            axes[GAMEPAD_AXIS_RIGHT_Y] = (f32)-event.axis[3];
        }
        if (event.numButtons >= 8) {
            axes[GAMEPAD_AXIS_LEFT_TRIGGER] = (f32)event.analogButton[6];
            axes[GAMEPAD_AXIS_RIGHT_TRIGGER] = (f32)event.analogButton[7];
        }
        input_process_gamepad(i, buttons, axes);
    }
}

void platform_gamepads_shutdown(void) {}

b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    return web_gamepad_rumble(index, low, high, seconds * 1000.0) != 0;
}

#endif
