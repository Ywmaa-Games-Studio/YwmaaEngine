#pragma once

#include <defines.h>
#include <application_types.h>

/**
 * Touch screen controls for the testbed:
 * - Left half of the screen: virtual stick, drag from where the finger lands to move.
 * - Right half of the screen: drag to look around.
 * Fingers that land on the UI don't control the camera.
 */
typedef struct TOUCH_CONTROLS_STATE {
    // True once the first touch is seen (always on Android). Shows the hint in the settings panel.
    b8 visible;

    // The finger driving each control, INVALID_ID when none.
    u32 move_touch_id;
    u32 look_touch_id;
    // Where the move finger first touched, the stick's center.
    i16 move_origin_x;
    i16 move_origin_y;
} TOUCH_CONTROLS_STATE;

void game_touch_controls_create(APPLICATION* game_instance);

void game_touch_controls_register_events(APPLICATION* game_instance);
void game_touch_controls_unregister_events(APPLICATION* game_instance);

void game_touch_controls_update(APPLICATION* game_instance, f32 delta_time);
