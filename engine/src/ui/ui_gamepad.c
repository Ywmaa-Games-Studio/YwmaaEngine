#include "ui_gamepad.h"

#include "input/input.h"
#include "math/ymath.h"

#define REPEAT_DELAY 0.4f     // seconds
#define REPEAT_INTERVAL 0.1f
// Pressed further than released, so that it doesn't flicker in between.
#define AXIS_DOWN 0.55f
#define AXIS_UP 0.35f
#define SCROLL_DEAD_ZONE 0.2f

typedef enum E_CONTROL {
    CONTROL_UP,
    CONTROL_DOWN,
    CONTROL_LEFT,
    CONTROL_RIGHT,
    CONTROL_LEFT_TRIGGER,
    CONTROL_RIGHT_TRIGGER,
    CONTROL_REPEATING_COUNT,  // the ones above repeat
    CONTROL_LEFT_SHOULDER = CONTROL_REPEATING_COUNT,
    CONTROL_RIGHT_SHOULDER,
    CONTROL_SOUTH,
    CONTROL_EAST,
    CONTROL_NORTH,
    CONTROL_COUNT
} E_CONTROL;

_Static_assert(CONTROL_COUNT <= UI_GAMEPAD_MAX_EVENTS, "Every control can give an event in one frame");

static const E_UI_NAV_ACTION actions[CONTROL_COUNT] = {
    [CONTROL_UP] = UI_NAV_UP,
    [CONTROL_DOWN] = UI_NAV_DOWN,
    [CONTROL_LEFT] = UI_NAV_LEFT,
    [CONTROL_RIGHT] = UI_NAV_RIGHT,
    [CONTROL_LEFT_TRIGGER] = UI_NAV_DECREASE,
    [CONTROL_RIGHT_TRIGGER] = UI_NAV_INCREASE,
    [CONTROL_LEFT_SHOULDER] = UI_NAV_TAB_PREV,
    [CONTROL_RIGHT_SHOULDER] = UI_NAV_TAB_NEXT,
    [CONTROL_SOUTH] = UI_NAV_ACTIVATE,
    [CONTROL_EAST] = UI_NAV_CANCEL,
    [CONTROL_NORTH] = UI_NAV_MENU,
};

static const struct { E_GAMEPAD_BUTTONS button; E_CONTROL control; } buttons[] = {
    {GAMEPAD_BUTTON_DPAD_UP, CONTROL_UP}, {GAMEPAD_BUTTON_DPAD_DOWN, CONTROL_DOWN},
    {GAMEPAD_BUTTON_DPAD_LEFT, CONTROL_LEFT}, {GAMEPAD_BUTTON_DPAD_RIGHT, CONTROL_RIGHT},
    {GAMEPAD_BUTTON_LEFT_SHOULDER, CONTROL_LEFT_SHOULDER}, {GAMEPAD_BUTTON_RIGHT_SHOULDER, CONTROL_RIGHT_SHOULDER},
    {GAMEPAD_BUTTON_SOUTH, CONTROL_SOUTH}, {GAMEPAD_BUTTON_EAST, CONTROL_EAST}, {GAMEPAD_BUTTON_NORTH, CONTROL_NORTH}};

static f32 scroll_from(f32 value) {
    f32 amount = (yabs(value) - SCROLL_DEAD_ZONE) / (1.0f - SCROLL_DEAD_ZONE);
    if (amount <= 0.0f) return 0.0f;
    return value < 0.0f ? -amount : amount;
}

u32 ui_gamepad_update(UI_GAMEPAD* gamepad, f32 delta_time, UI_FRAME_EVENT out_events[UI_GAMEPAD_MAX_EVENTS], Vector2* out_scroll) {
    u32 held = 0, pressed = 0;
    *out_scroll = (Vector2){0};
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!input_gamepad_connected(i)) continue;
        for (u32 b = 0; b < sizeof(buttons) / sizeof(buttons[0]); ++b) {
            const u32 bit = 1u << buttons[b].control;
            if (input_is_gamepad_button_pressed(i, buttons[b].button)) held |= bit;
            if (input_is_gamepad_button_just_pressed(i, buttons[b].button)) pressed |= bit;
        }
        // The stick goes one way at a time: the one it is pushed furthest.
        const f32 x = input_get_gamepad_axis(i, GAMEPAD_AXIS_LEFT_X), y = input_get_gamepad_axis(i, GAMEPAD_AXIS_LEFT_Y);
        const b8 is_sideways = yabs(x) > yabs(y);
        const struct { E_CONTROL control; f32 value; } axes[] = {
            {CONTROL_UP, is_sideways ? 0.0f : y}, {CONTROL_DOWN, is_sideways ? 0.0f : -y},
            {CONTROL_LEFT, is_sideways ? -x : 0.0f}, {CONTROL_RIGHT, is_sideways ? x : 0.0f},
            {CONTROL_LEFT_TRIGGER, input_get_gamepad_axis(i, GAMEPAD_AXIS_LEFT_TRIGGER)},
            {CONTROL_RIGHT_TRIGGER, input_get_gamepad_axis(i, GAMEPAD_AXIS_RIGHT_TRIGGER)}};
        for (u32 a = 0; a < sizeof(axes) / sizeof(axes[0]); ++a) {
            const u32 bit = 1u << axes[a].control;
            if (axes[a].value > (gamepad->held & bit ? AXIS_UP : AXIS_DOWN)) held |= bit;
        }
        const Vector2 scroll = {{{scroll_from(input_get_gamepad_axis(i, GAMEPAD_AXIS_RIGHT_X)), scroll_from(input_get_gamepad_axis(i, GAMEPAD_AXIS_RIGHT_Y))}}};
        if (Vector2_length(scroll) > Vector2_length(*out_scroll)) *out_scroll = scroll;
    }
    pressed |= held & ~gamepad->held;
    gamepad->held = held;

    u32 count = 0;
    for (u32 c = 0; c < CONTROL_COUNT; ++c) {
        if (!((pressed >> c) & 1)) continue;
        out_events[count++] = (UI_FRAME_EVENT){.type = UI_FRAME_EVENT_NAV, .nav = actions[c]};
        if (c >= CONTROL_REPEATING_COUNT) continue;
        gamepad->repeating = actions[c];
        gamepad->repeat_left = REPEAT_DELAY;
    }
    if (pressed) return count;

    b8 is_held = false;
    for (u32 c = 0; c < CONTROL_REPEATING_COUNT; ++c) is_held |= actions[c] == gamepad->repeating && ((held >> c) & 1);
    if (!is_held) {
        gamepad->repeating = UI_NAV_NONE;
        return 0;
    }
    gamepad->repeat_left -= delta_time;
    if (gamepad->repeat_left > 0.0f) return 0;
    gamepad->repeat_left = REPEAT_INTERVAL;  // at most one per frame, also after a long one
    out_events[0] = (UI_FRAME_EVENT){.type = UI_FRAME_EVENT_NAV, .nav = gamepad->repeating, .repeat = true};
    return 1;
}
