#include "game_windows.h"
#include "game_state.h"

#include <core/console.h>
#include <core/event.h>
#include <core/logger.h>
#include <input/input.h>
#include <platform/platform.h>

static APPLICATION* application = 0;

static TESTBED_GAME_STATE* state_get(void) {
    return application ? (TESTBED_GAME_STATE*)application->state : 0;
}

static void second_window_open(CONSOLE_COMMAND_CONTEXT context) {
    TESTBED_GAME_STATE* state = state_get();
    if (!state || platform_window_is_open(state->second_window)) return;
    const PLATFORM_WINDOW_CONFIG config = {.title = "Testbed: second window", .width = 480, .height = 320, .min_width = 160, .min_height = 120};
    const E_PLATFORM_ERROR_CODE error = platform_window_open(&config, &state->second_window);
    if (error == PLATFORM_ERROR_UNSUPPORTED) {
        PRINT_WARNING("A second window isn't possible here.");
    } else if (error != PLATFORM_ERROR_SUCCESS) {
        PRINT_ERROR("The second window didn't open (error %d).", error);
    }
}

static void second_window_close(CONSOLE_COMMAND_CONTEXT context) {
    TESTBED_GAME_STATE* state = state_get();
    if (state) platform_window_close(state->second_window);
}

static b8 on_window_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    const PLATFORM_WINDOW window = {context.data.u32[0], context.data.u32[1]};
    const TESTBED_GAME_STATE* state = state_get();
    if (!state || !platform_window_equal(window, state->second_window)) return false;
    if (code == EVENT_CODE_WINDOW_CLOSED) PRINT_INFO("Second window closed.");
    if (code == EVENT_CODE_WINDOW_RESIZED) {
        PRINT_INFO("Second window: %u x %u pixels, scale %.2f.", context.data.u16[4], context.data.u16[5], context.data.f32[3]);
    }
    return false;
}

// Nothing is drawn there yet, so the log shows what arrives.
static b8 on_window_input(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    const WINDOW_INPUT_EVENT* event = (const WINDOW_INPUT_EVENT*)context.data.u64[0];
    const TESTBED_GAME_STATE* state = state_get();
    if (!state || !platform_window_equal(event->window, state->second_window)) return false;
    i32 x, y;
    input_get_mouse_position(&x, &y);
    if (event->code == EVENT_CODE_KEY_PRESSED) PRINT_INFO("Second window: key %s.", input_keycode_str(event->data.data.u16[0]));
    if (event->code == EVENT_CODE_BUTTON_PRESSED) PRINT_INFO("Second window: mouse button %u pressed at %d, %d.", event->data.data.u16[0], x, y);
    if (event->code == EVENT_CODE_BUTTON_RELEASED) PRINT_INFO("Second window: mouse button %u released at %d, %d.", event->data.data.u16[0], x, y);
    if (event->code == EVENT_CODE_FILES_DROPPED) PRINT_INFO("Second window: %u files dropped.", event->data.data.u32[2]);
    return false;
}

void game_windows_toggle(APPLICATION* game_instance) {
    const TESTBED_GAME_STATE* state = (const TESTBED_GAME_STATE*)game_instance->state;
    if (platform_window_is_open(state->second_window)) second_window_close((CONSOLE_COMMAND_CONTEXT){0});
    else second_window_open((CONSOLE_COMMAND_CONTEXT){0});
}

void game_windows_setup(APPLICATION* game_instance) {
    application = game_instance;
    console_command_register("window_open", 0, second_window_open);
    console_command_register("window_close", 0, second_window_close);
    event_register(EVENT_CODE_WINDOW_CLOSED, 0, on_window_event);
    event_register(EVENT_CODE_WINDOW_RESIZED, 0, on_window_event);
    event_register(EVENT_CODE_WINDOW_INPUT, 0, on_window_input);
}

void game_windows_remove(APPLICATION* game_instance) {
    console_command_unregister("window_open");
    console_command_unregister("window_close");
    event_unregister(EVENT_CODE_WINDOW_CLOSED, 0, on_window_event);
    event_unregister(EVENT_CODE_WINDOW_RESIZED, 0, on_window_event);
    event_unregister(EVENT_CODE_WINDOW_INPUT, 0, on_window_input);
}
