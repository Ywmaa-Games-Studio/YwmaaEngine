#pragma once

#include <defines.h>
#include <application_types.h>
#include <resources/ui_text.h>

/**
 * Touch screen controls for the testbed:
 * - Left half of the screen: virtual stick, drag from where the finger lands to move.
 * - Right half of the screen: drag to look around.
 * - Top right button: load/unload the scene (same as the L/U keys).
 */
typedef struct TOUCH_CONTROLS_STATE {
    // Shown once the first touch is seen (always on Android).
    b8 visible;

    UI_TEXT scene_button;
    UI_TEXT hint_text;
    // Last text set on scene_button, to only update it when it changes.
    const char* scene_button_label;

    // The finger driving each control, INVALID_ID when none.
    u32 move_touch_id;
    u32 look_touch_id;
    // Where the move finger first touched, the stick's center.
    i16 move_origin_x;
    i16 move_origin_y;
} TOUCH_CONTROLS_STATE;

b8 game_touch_controls_create(APPLICATION* game_instance);
void game_touch_controls_destroy(APPLICATION* game_instance);

void game_touch_controls_register_events(APPLICATION* game_instance);
void game_touch_controls_unregister_events(APPLICATION* game_instance);

void game_touch_controls_update(APPLICATION* game_instance, f32 delta_time);
void game_touch_controls_on_resize(APPLICATION* game_instance, u32 width, u32 height);

/**
 * @brief Writes the UI texts to render into out_texts (room for 2 is needed).
 * @return The number of texts written, 0 while the controls are hidden.
 */
u32 game_touch_controls_texts_get(APPLICATION* game_instance, UI_TEXT** out_texts);
