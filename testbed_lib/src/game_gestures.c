#include "game_gestures.h"

#ifdef YUI_YWMAA
#include <core/ystring.h>
#include <input/input.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <ui/ui_core.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

static const f32 CANVAS_HEIGHT = 210.0f;
static const f32 SQUARE_SIZE = 80.0f;

static b8 finger_accept(void* user_data, f32 x, f32 y) {
    const GAME_GESTURES_STATE* state = user_data;
    return x >= state->canvas_x && y >= state->canvas_y && x < state->canvas_x + state->canvas_width && y < state->canvas_y + state->canvas_height;
}

static void square_reset(GAME_GESTURES_STATE* state) {
    state->position = (Vector2){{{state->canvas_width * 0.5f, state->canvas_height * 0.5f}}};
    state->scale = 1.0f;
    state->rotation = 0.0f;
    state->glide = (Vector2){0};
}

static void gestures_apply(GAME_GESTURES_STATE* state, f32 delta_time) {
    INPUT_GESTURES* gestures = &state->gestures;
    input_gestures_update(gestures, delta_time, finger_accept, state);

    if (gestures->tap_count) {
        string_format(state->last, "Tap %u, %u finger%s", gestures->tap_count, gestures->most_fingers, gestures->most_fingers == 1 ? "" : "s");
        if (gestures->tap_count == 2) square_reset(state);
        input_haptic(INPUT_HAPTIC_PRESS);
    }
    if (gestures->long_pressed) {
        string_format(state->last, "Long press");
        input_haptic(INPUT_HAPTIC_LONG_PRESS);
    }
    if (gestures->finger_count) state->glide = (Vector2){0};
    if (gestures->active || gestures->ended) {
        Vector2 on_screen = {{{state->canvas_x + state->position.x, state->canvas_y + state->position.y}}};
        input_gestures_apply(gestures, &on_screen, &state->scale, &state->rotation);
        state->position = (Vector2){{{on_screen.x - state->canvas_x, on_screen.y - state->canvas_y}}};
        if (gestures->touchpad) string_format(state->last, "Touchpad pinch%s", gestures->ended ? " ended" : "");
        else string_format(state->last, "%s, %u finger%s", gestures->held ? "Press and drag" : "Drag", gestures->most_fingers, gestures->most_fingers == 1 ? "" : "s");
    }
    if (gestures->ended && !gestures->cancelled && gestures->most_fingers == 1) state->glide = gestures->velocity;

    const f32 slower = 1.0f / (1.0f + delta_time * 5.0f);
    state->position.x += state->glide.x * delta_time;
    state->position.y += state->glide.y * delta_time;
    state->glide = (Vector2){{{state->glide.x * slower, state->glide.y * slower}}};
    if (yabs(state->glide.x) + yabs(state->glide.y) < 5.0f) state->glide = (Vector2){0};
    state->position.x = YCLAMP(state->position.x, 0.0f, state->canvas_width);
    state->position.y = YCLAMP(state->position.y, 0.0f, state->canvas_height);
    state->scale = YCLAMP(state->scale, 0.2f, 6.0f);
}

static void square_paint(UI_PAINT_LIST* paint, const GAME_GESTURES_STATE* state, f32 display_scale) {
    const f32 half = SQUARE_SIZE * 0.5f * state->scale;
    const f32 c = ycos(state->rotation) * half, s = ysin(state->rotation) * half;
    const f32 x = state->position.x / display_scale, y = state->position.y / display_scale;
    const Vector2 corners[4] = {{{{x - c + s, y - s - c}}}, {{{x + c + s, y + s - c}}}, {{{x + c - s, y + s + c}}}, {{{x - c - s, y - s + c}}}};
    const Color edge = {{{0.36f, 0.68f, 1.0f, 1.0f}}};
    const Color top = {{{1.0f, 0.6f, 0.25f, 1.0f}}};
    for (u32 i = 0; i < 4; ++i) {
        const Vector2 to = corners[(i + 1) % 4];
        ui_paint_line(paint, corners[i].x, corners[i].y, to.x, to.y, 4.0f, i == 0 ? top : edge);
    }
    ui_paint_circle(paint, x, y, 5.0f, edge);
}

static void vibration_build(GAME_GESTURES_STATE* state) {
    static const char* const names[] = {"Tick", "Press", "Long press", "Weak", "Strong", "Stop"};
    ui_label("Vibration:");
    ui_row_begin("haptics")->layout.wrap = true;
    for (u32 i = 0; i < 6; ++i) {
        if (i == INPUT_HAPTIC_COUNT) {
            ui_row_end();
            ui_row_begin("vibration")->layout.wrap = true;
        }
        if (!ui_button(names[i])) continue;
        b8 done;
        if (i < INPUT_HAPTIC_COUNT) done = input_haptic((E_INPUT_HAPTIC)i);
        else done = input_vibrate(i == 3 ? 0.25f : 1.0f, i == 5 ? 0.0f : 1.0f);
        string_format(state->last, "%s: %s", names[i], done ? "sent" : "this device can't vibrate");
    }
    ui_row_end();
    b8 answers = ui_system_haptics_enabled();
    if (ui_checkbox("Long presses, drops and steps vibrate", &answers)) ui_system_haptics_enable(answers);
}

void game_gestures_build(GAME_GESTURES_STATE* state, f32 delta_time) {
    if (!state->open) return;
    const f32 display_scale = platform_display_scale_get();
    if (!state->initialized) {
        input_gestures_init(&state->gestures, display_scale);
        state->window_position = (Vector2){{{720.0f, 24.0f}}};
        string_format(state->last, "Drag, pinch, turn, tap");
        state->initialized = true;
    }
    if (state->canvas_width > 0.0f) {
        if (state->scale == 0.0f) square_reset(state);
        gestures_apply(state, delta_time);
    }

    Vector2 size = {{{400.0f, 0.0f}}};
    if (!ui_window_begin("Gestures", &state->window_position, &size, &state->open)) return;
    char text[192];
    string_format(text, "%s. %.2fx, %.0f°", state->last, state->scale, rad_to_deg(state->rotation));
    ui_label(text);

    UI_PAINT_LIST* paint = ui_paint_list_begin(16);
    ui_paint_rect(paint, 0.0f, 0.0f, 2000.0f, CANVAS_HEIGHT, 4.0f, (Color){{{0.05f, 0.06f, 0.08f, 1.0f}}});
    if (state->scale > 0.0f) square_paint(paint, state, display_scale);
    UI_BOX* canvas = ui_custom_canvas("gesture_canvas", "Gesture test area", 0.0f, CANVAS_HEIGHT, paint);
    if (canvas) {
        canvas->flags |= UI_BOX_FLAG_ZOOM;  // or an HTML panel keeps touchpad pinches from it
        state->canvas_x = canvas->rect.x * display_scale;
        state->canvas_y = canvas->rect.y * display_scale;
        state->canvas_width = canvas->rect.w * display_scale;
        state->canvas_height = canvas->rect.h * display_scale;
    }
    vibration_build(state);
    ui_window_end();
}
#endif  // YUI_YWMAA
