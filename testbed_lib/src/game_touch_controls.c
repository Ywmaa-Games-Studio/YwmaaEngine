#include "game_touch_controls.h"
#include "game_state.h"

#include <core/event.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <ui/ui_host.h>

// Units per second at full stick, same as the WASD keys.
static const f32 move_speed = 50.0f;

static TOUCH_CONTROLS_STATE* touch_state_get(APPLICATION* game_instance) {
    return &((TESTBED_GAME_STATE*)game_instance->state)->touch_controls;
}

// Touches are assigned a role when they land, so quick taps aren't missed between frames.
static b8 game_touch_controls_on_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    APPLICATION* game_instance = (APPLICATION*)listener_inst;
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    TOUCH_CONTROLS_STATE* touch = &state->touch_controls;
    i16 x = context.data.i16[0];
    i16 y = context.data.i16[1];
    u32 id = context.data.u32[1];

    if (code == EVENT_CODE_TOUCH_PRESSED) {
        touch->visible = true;
        // ui_host_wants_pointer() only knows about last frame, and this finger just landed.
        if (ui_host_contains_point(x, y)) {
            return false;
        }

        if (x < state->width / 2 && touch->move_touch_id == INVALID_ID) {
            touch->move_touch_id = id;
            touch->move_origin_x = x;
            touch->move_origin_y = y;
        } else if (x >= state->width / 2 && touch->look_touch_id == INVALID_ID) {
            touch->look_touch_id = id;
        }
    } else if (code == EVENT_CODE_TOUCH_RELEASED) {
        if (id == touch->move_touch_id) {
            touch->move_touch_id = INVALID_ID;
        } else if (id == touch->look_touch_id) {
            touch->look_touch_id = INVALID_ID;
        }
    }

    // Let other listeners see touches too.
    return false;
}

void game_touch_controls_create(APPLICATION* game_instance) {
    TOUCH_CONTROLS_STATE* touch = touch_state_get(game_instance);
    touch->move_touch_id = INVALID_ID;
    touch->look_touch_id = INVALID_ID;
#if defined(YPLATFORM_ANDROID)
    touch->visible = true;
#endif
}

void game_touch_controls_register_events(APPLICATION* game_instance) {
    event_register(EVENT_CODE_TOUCH_PRESSED, game_instance, game_touch_controls_on_event);
    event_register(EVENT_CODE_TOUCH_RELEASED, game_instance, game_touch_controls_on_event);
}

void game_touch_controls_unregister_events(APPLICATION* game_instance) {
    event_unregister(EVENT_CODE_TOUCH_PRESSED, game_instance, game_touch_controls_on_event);
    event_unregister(EVENT_CODE_TOUCH_RELEASED, game_instance, game_touch_controls_on_event);
}

void game_touch_controls_update(APPLICATION* game_instance, f32 delta_time) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    TOUCH_CONTROLS_STATE* touch = &state->touch_controls;

    if (state->height == 0) {
        return;
    }

    u32 count = input_get_touch_count();
    for (u32 i = 0; i < count; ++i) {
        INPUT_TOUCH current;
        input_get_touch(i, &current);

        if (current.id == touch->move_touch_id) {
            // Virtual stick: the offset from where the finger landed, full speed at 15% of the screen height.
            f32 stick_radius = state->height * 0.15f;
            f32 stick_x = (current.x - touch->move_origin_x) / stick_radius;
            f32 stick_y = (current.y - touch->move_origin_y) / stick_radius;
            f32 length = ysqrt(stick_x * stick_x + stick_y * stick_y);
            if (length > 1.0f) {
                stick_x /= length;
                stick_y /= length;
            }
            if (player_is_there(&state->world.player)) {
                player_input(&state->world.player, (Vector2){{{stick_x, -stick_y}}}, 0.0f, false, false);
            } else {
                camera_move_forward(state->world_camera, -stick_y * move_speed * delta_time);
                camera_move_right(state->world_camera, stick_x * move_speed * delta_time);
            }
        } else if (current.id == touch->look_touch_id) {
            INPUT_TOUCH previous;
            if (!input_get_previous_touch(current.id, &previous)) {
                continue;
            }
            // Dragging across the full screen height turns about 170 degrees.
            f32 radians_per_pixel = 3.0f / state->height;
            camera_yaw(state->world_camera, -(current.x - previous.x) * radians_per_pixel);
            camera_pitch(state->world_camera, -(current.y - previous.y) * radians_per_pixel);
        }
    }
}
