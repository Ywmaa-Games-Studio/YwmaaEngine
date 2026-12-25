#include "game_windows.h"
#include "game_state.h"

#include <string.h>

#include <core/console.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <input/input.h>
#include <platform/platform.h>
#include <renderer/renderer_types.inl>
#include <ui/ui_host.h>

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

//START What the second window shows
// Only boxes, made by hand and without a UI plugin: a frame at the window's edges, buttons that can be switched on and off,
// and a dot at the mouse.
#define BUTTON_COUNT 3
#define BOX_COUNT (3 + BUTTON_COUNT)

static struct {
    UI_VERTEX vertices[BOX_COUNT * 4], last_vertices[BOX_COUNT * 4];
    u32 box_count;
    UI_DRAW_COMMAND command;
    UI_DRAW_DATA drawing;
    UI_DRAW_LAYERS layers;
    RENDER_WINDOW_PACKET packet;
    b8 is_on[BUTTON_COUNT];
} content;

static void box_add(UI_RECT rect, f32 radius, f32 border, Vector4 color, Vector4 border_color) {
    const Vector2 half = {{{rect.w * 0.5f, rect.h * 0.5f}}};
    // The order of ui_quad_indices.
    static const Vector2 corners[4] = {{{{-1.0f, -1.0f}}}, {{{1.0f, 1.0f}}}, {{{-1.0f, 1.0f}}}, {{{1.0f, -1.0f}}}};
    UI_VERTEX* vertex = &content.vertices[content.box_count++ * 4];
    for (u32 i = 0; i < 4; ++i) {
        const Vector2 from_centre = {{{corners[i].x * half.x, corners[i].y * half.y}}};
        vertex[i] = (UI_VERTEX){
            .position = {{{rect.x + half.x + from_centre.x, rect.y + half.y + from_centre.y}}},
            .color = color,
            .rect = {{{from_centre.x, from_centre.y, half.x, half.y}}},
            .params = {{{radius, border, UI_VERTEX_MODE_BOX, 0.0f}}},
            .border_color = border_color,
        };
    }
}

static UI_RECT button_rect(const PLATFORM_WINDOW_INFO* info, u32 button) {
    const f32 gap = 24.0f * info->scale;
    const f32 width = ((f32)info->width - gap * (f32)(BUTTON_COUNT + 1)) / (f32)BUTTON_COUNT;
    return (UI_RECT){gap + (width + gap) * (f32)button, (f32)info->height * 0.35f, width, (f32)info->height * 0.3f};
}

static b8 rect_contains(UI_RECT rect, i32 x, i32 y) {
    return (f32)x >= rect.x && (f32)y >= rect.y && (f32)x < rect.x + rect.w && (f32)y < rect.y + rect.h;
}

void game_windows_draw(APPLICATION* game_instance, RENDER_PACKET* packet) {
    const TESTBED_GAME_STATE* state = (const TESTBED_GAME_STATE*)game_instance->state;
    PLATFORM_WINDOW_INFO info;
    if (!platform_window_info_get(state->second_window, &info)) return;
    INPUT_STATE* before = input_state_get_current();
    input_state_set_current(platform_window_input_get(state->second_window));
    i32 x, y;
    input_get_mouse_position(&x, &y);
    const b8 is_down = input_is_button_pressed(BUTTON_LEFT);
    input_state_set_current(before);

    const Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}}, line = {{{0.35f, 0.65f, 1.0f, 1.0f}}};
    content.box_count = 0;
    box_add((UI_RECT){0.0f, 0.0f, (f32)info.width, (f32)info.height}, 0.0f, 4.0f * info.scale, none, line);
    box_add((UI_RECT){24.0f * info.scale, 24.0f * info.scale, (f32)info.width * 0.5f, 12.0f * info.scale}, 6.0f * info.scale, 0.0f, line, none);
    for (u32 i = 0; i < BUTTON_COUNT; ++i) {
        const UI_RECT rect = button_rect(&info, i);
        const f32 light = !rect_contains(rect, x, y) ? 0.0f : is_down ? 0.3f : 0.12f;
        const Vector4 color = content.is_on[i] ? (Vector4){{{0.15f + light, 0.55f + light, 0.3f + light, 1.0f}}}
                                               : (Vector4){{{0.2f + light, 0.22f + light, 0.27f + light, 1.0f}}};
        box_add(rect, 10.0f * info.scale, 2.0f * info.scale, color, line);
    }
    const f32 dot = 12.0f * info.scale;
    box_add((UI_RECT){(f32)x - dot * 0.5f, (f32)y - dot * 0.5f, dot, dot}, dot * 0.5f, 0.0f, (Vector4){{{1.0f, 0.75f, 0.2f, 1.0f}}}, none);

    content.command = (UI_DRAW_COMMAND){.scissor = {0.0f, 0.0f, (f32)info.width, (f32)info.height}, .index_count = content.box_count * 6};
    content.drawing = (UI_DRAW_DATA){.format = UI_VERTEX_FORMAT_BOX, .vertices = content.vertices, .vertex_count = content.box_count * 4,
                                     .index_count = content.box_count * 6, .commands = &content.command, .command_count = 1};
    content.layers = (UI_DRAW_LAYERS){.layers = {&content.drawing}, .count = 1};
    content.packet = (RENDER_WINDOW_PACKET){
        .window = state->second_window,
        .ui_layers = &content.layers,
        .clear_color = {{{0.07f, 0.08f, 0.1f, 1.0f}}},
        .is_changed = memcmp(content.vertices, content.last_vertices, sizeof(content.vertices)) != 0,
    };
    ycopy_memory(content.last_vertices, content.vertices, sizeof(content.vertices));
    packet->windows = &content.packet;
    packet->window_count = 1;
}

static void buttons_click(PLATFORM_WINDOW window, i32 x, i32 y) {
    PLATFORM_WINDOW_INFO info;
    if (!platform_window_info_get(window, &info)) return;
    for (u32 i = 0; i < BUTTON_COUNT; ++i) {
        if (rect_contains(button_rect(&info, i), x, y)) content.is_on[i] = !content.is_on[i];
    }
}
//END What the second window shows

static b8 on_window_input(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    const WINDOW_INPUT_EVENT* event = (const WINDOW_INPUT_EVENT*)context.data.u64[0];
    const TESTBED_GAME_STATE* state = state_get();
    if (!state || !platform_window_equal(event->window, state->second_window)) return false;
    i32 x, y;
    input_get_mouse_position(&x, &y);
    if (event->code == EVENT_CODE_KEY_PRESSED) PRINT_INFO("Second window: key %s.", input_keycode_str(event->data.data.u16[0]));
    if (event->code == EVENT_CODE_BUTTON_PRESSED && event->data.data.u16[0] == BUTTON_LEFT) buttons_click(event->window, x, y);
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
