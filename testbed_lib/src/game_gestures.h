#pragma once
// A window to try touch gestures in: a square that is dragged, pinched and turned with the fingers, on the screen or a touchpad. Also tries vibration.
#include <defines.h>

#ifdef YUI_YWMAA
#include <input/input_gesture.h>
#include <math/math_types.h>

typedef struct GAME_GESTURES_STATE {
    b8 open;
    b8 initialized;
    Vector2 window_position;
    INPUT_GESTURES gestures;
    // The canvas on the screen, in pixels. From the last frame.
    f32 canvas_x, canvas_y, canvas_width, canvas_height;
    // The square's middle inside the canvas, in pixels.
    Vector2 position;
    f32 scale;
    f32 rotation;
    Vector2 glide;  // pixels per second
    char last[96];
} GAME_GESTURES_STATE;

void game_gestures_build(GAME_GESTURES_STATE* state, f32 delta_time);

#endif  // YUI_YWMAA
