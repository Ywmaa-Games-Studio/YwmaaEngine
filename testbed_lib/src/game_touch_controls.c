#include "game_touch_controls.h"
#include "game_state.h"

#include <core/event.h>
#include <core/logger.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <ui/ui_core.h>

// A face name from assets/fonts/NotoSansCJK.fontcfg (same font as the debug console).
#define TOUCH_FONT_NAME "Noto Sans CJK JP"
#define TOUCH_BUTTON_FONT_SIZE 56
#define TOUCH_HINT_FONT_SIZE 32
#define TOUCH_SCREEN_MARGIN 40.0f
// Extra area around the button text that still counts as a hit.
#define TOUCH_BUTTON_PADDING 30.0f

// Units per second at full stick, same as the WASD keys.
static const f32 move_speed = 50.0f;

static TOUCH_CONTROLS_STATE* touch_state_get(APPLICATION* game_instance) {
    return &((TESTBED_GAME_STATE*)game_instance->state)->touch_controls;
}

static f32 text_width_get(const UI_TEXT* text) {
    f32 width = 0.0f;
    for (const char* c = text->text; *c; ++c) {
        for (u32 g = 0; g < text->data->glyph_count; ++g) {
            if (text->data->glyphs[g].codepoint == (i32)*c) {
                width += text->data->glyphs[g].x_advance;
                break;
            }
        }
    }
    return width;
}

static void layout(APPLICATION* game_instance) {
    TESTBED_GAME_STATE* state = (TESTBED_GAME_STATE*)game_instance->state;
    TOUCH_CONTROLS_STATE* touch = &state->touch_controls;

    f32 button_width = text_width_get(&touch->scene_button);
    ui_text_position_set(&touch->scene_button, Vector3_create(state->width - button_width - TOUCH_SCREEN_MARGIN, TOUCH_SCREEN_MARGIN, 0));
    ui_text_position_set(&touch->hint_text, Vector3_create(TOUCH_SCREEN_MARGIN, TOUCH_SCREEN_MARGIN, 0));
}

static b8 scene_button_hit(TOUCH_CONTROLS_STATE* touch, i16 x, i16 y) {
    Vector3 position = touch->scene_button.transform.position;
    f32 width = text_width_get(&touch->scene_button);
    f32 height = (f32)touch->scene_button.data->line_height;
    return x >= position.x - TOUCH_BUTTON_PADDING && x <= position.x + width + TOUCH_BUTTON_PADDING &&
           y >= position.y - TOUCH_BUTTON_PADDING && y <= position.y + height + TOUCH_BUTTON_PADDING;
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
        if (ui_wants_pointer()) {
            return false;
        }

        if (scene_button_hit(touch, x, y)) {
            // Same as the L/U keys.
            if (state->main_scene.state == SIMPLE_SCENE_STATE_LOADED) {
                event_fire(EVENT_CODE_DEBUG2, game_instance, (EVENT_CONTEXT){0});
            } else {
                event_fire(EVENT_CODE_DEBUG1, game_instance, (EVENT_CONTEXT){0});
            }
        } else if (x < state->width / 2 && touch->move_touch_id == INVALID_ID) {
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

b8 game_touch_controls_create(APPLICATION* game_instance) {
    TOUCH_CONTROLS_STATE* touch = touch_state_get(game_instance);
    touch->move_touch_id = INVALID_ID;
    touch->look_touch_id = INVALID_ID;
#if defined(YPLATFORM_ANDROID)
    touch->visible = true;
#endif

    touch->scene_button_label = "[ Load scene ]";
    if (!ui_text_create(UI_TEXT_TYPE_SYSTEM, TOUCH_FONT_NAME, TOUCH_BUTTON_FONT_SIZE, touch->scene_button_label, &touch->scene_button)) {
        PRINT_ERROR("Failed to create the touch scene button text.");
        return false;
    }
    if (!ui_text_create(UI_TEXT_TYPE_SYSTEM, TOUCH_FONT_NAME, TOUCH_HINT_FONT_SIZE, "Left: drag to move   Right: drag to look", &touch->hint_text)) {
        PRINT_ERROR("Failed to create the touch hint text.");
        return false;
    }

    layout(game_instance);
    return true;
}

void game_touch_controls_destroy(APPLICATION* game_instance) {
    TOUCH_CONTROLS_STATE* touch = touch_state_get(game_instance);
    ui_text_destroy(&touch->scene_button);
    ui_text_destroy(&touch->hint_text);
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

    // Keep the button label in sync with the scene.
    const char* label = "[ Load scene ]";
    if (state->main_scene.state == SIMPLE_SCENE_STATE_LOADED) {
        label = "[ Unload scene ]";
    } else if (state->main_scene.state == SIMPLE_SCENE_STATE_LOADING) {
        label = "[ Loading... ]";
    }
    if (label != touch->scene_button_label) {
        touch->scene_button_label = label;
        ui_text_text_set(&touch->scene_button, label);
        layout(game_instance);
    }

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
            camera_move_forward(state->world_camera, -stick_y * move_speed * delta_time);
            camera_move_right(state->world_camera, stick_x * move_speed * delta_time);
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

void game_touch_controls_on_resize(APPLICATION* game_instance, u32 width, u32 height) {
    layout(game_instance);
}

u32 game_touch_controls_texts_get(APPLICATION* game_instance, UI_TEXT** out_texts) {
    TOUCH_CONTROLS_STATE* touch = touch_state_get(game_instance);
    // Nothing to touch in a headset.
    if (!touch->visible || input_xr_active()) {
        return 0;
    }
    out_texts[0] = &touch->scene_button;
    out_texts[1] = &touch->hint_text;
    return 2;
}
