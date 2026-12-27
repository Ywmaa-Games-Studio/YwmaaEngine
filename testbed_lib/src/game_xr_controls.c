#include "game_xr_controls.h"
#include "game_state.h"

#include <core/event.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <systems/ui_host_system.h>

// Slower than the WASD keys (50), smooth locomotion that fast is uncomfortable in a headset.
static const f32 move_speed = 15.0f;
// Radians per second at full stick.
static const f32 turn_speed = 1.5f;
static const f32 stick_deadzone = 0.15f;
static const f32 trigger_threshold = 0.7f;

static f32 deadzone_apply(f32 value) {
    return yabs(value) < stick_deadzone ? 0.0f : value;
}

// The yaw of the direction the head looks at, in the XR tracking space.
static f32 head_yaw_get(void) {
    Vector3 position;
    Quaternion q;
    if (!input_get_xr_head(&position, &q)) {
        return 0.0f;
    }
    // Forward is -Z rotated by the head orientation (minus the third column of its rotation matrix).
    f32 forward_x = -2.0f * (q.x * q.z + q.w * q.y);
    f32 forward_z = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    return yatan2(-forward_x, -forward_z);
}

void game_xr_controls_update(APPLICATION* game_instance, f32 delta_time) {
    if (!input_xr_active()) {
        return;
    }

    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    Camera* camera = state->world_camera;

    INPUT_XR_CONTROLLER left, right, previous_right;
    input_get_xr_controller(XR_HAND_LEFT, &left);
    input_get_xr_controller(XR_HAND_RIGHT, &right);
    input_get_previous_xr_controller(XR_HAND_RIGHT, &previous_right);

    // A hand that points at a UI panel uses the panel.
    b8 left_free = !ui_host_xr_hand_on_panel(XR_HAND_LEFT);
    b8 right_free = !ui_host_xr_hand_on_panel(XR_HAND_RIGHT);
    if (!left_free) left.thumbstick = (Vector2){0};
    if (!right_free) right.thumbstick = (Vector2){0};

    // Move where the head looks: turn the camera with the head, move, then turn it back.
    f32 move_x = deadzone_apply(left.thumbstick.x);
    f32 move_y = deadzone_apply(left.thumbstick.y);
    const b8 is_walking = player_is_there(&state->world.player);
    if (is_walking) {
        // Up on the right stick jumps, and down crouches.
        const b8 jump = right.thumbstick.y > 0.7f && previous_right.thumbstick.y <= 0.7f;
        player_input(&state->world.player, (Vector2){{{move_x, move_y}}}, head_yaw_get(), jump, right.thumbstick.y < -0.7f);
    } else if (move_x != 0.0f || move_y != 0.0f) {
        f32 head_yaw = head_yaw_get();
        camera_yaw(camera, head_yaw);
        camera_move_forward(camera, move_y * move_speed * delta_time);
        camera_move_right(camera, move_x * move_speed * delta_time);
        camera_yaw(camera, -head_yaw);
    }

    f32 turn = deadzone_apply(right.thumbstick.x);
    if (turn != 0.0f) {
        camera_yaw(camera, -turn * turn_speed * delta_time);
    }
    f32 fly = deadzone_apply(right.thumbstick.y);
    if (fly != 0.0f && !is_walking) {
        camera_move_up(camera, fly * move_speed * delta_time);
    }

    // Same as the L/U keys.
    b8 trigger_pressed = right.trigger > trigger_threshold && previous_right.trigger <= trigger_threshold;
    b8 a_pressed = right.primary_button && !previous_right.primary_button;
    // Without a controller, the hand's pinch.
    INPUT_XR_HAND hand, previous_hand;
    input_get_xr_hand(XR_HAND_RIGHT, &hand);
    input_get_previous_xr_hand(XR_HAND_RIGHT, &previous_hand);
    b8 pinched = previous_hand.active && hand.aim_active && hand.pinching[XR_FINGER_INDEX] && !previous_hand.pinching[XR_FINGER_INDEX];
    if (right_free && !is_walking && (trigger_pressed || a_pressed || pinched)) {
        if (game_world_is_loaded(&state->world)) {
            event_fire(EVENT_CODE_DEBUG2, game_instance, (EVENT_CONTEXT){0});
        } else {
            event_fire(EVENT_CODE_DEBUG1, game_instance, (EVENT_CONTEXT){0});
        }
    }
}
