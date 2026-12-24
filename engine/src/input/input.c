#include "input/input.h"
#include "core/event.h"
#include "core/ymemory.h"
#include "core/logger.h"
#include "input/keymap.h"
#include "core/frame_data.h"
#include "data_structures/stack.h"
#include "platform/platform.h"

typedef struct KEYBOARD_STATE {
    b8 keys[256];
} KEYBOARD_STATE;

// Which way a key or button changed since the last input_update.
typedef enum E_INPUT_EDGE {
    INPUT_EDGE_PRESSED = 0x1,
    INPUT_EDGE_RELEASED = 0x2
} E_INPUT_EDGE;

typedef struct MOUSE_STATE {
    i16 x;
    i16 y;
    b8 buttons[BUTTON_MAX_BUTTONS];
} MOUSE_STATE;

typedef struct TOUCH_STATE {
    u32 count;
    INPUT_TOUCH touches[INPUT_MAX_TOUCHES];
} TOUCH_STATE;

typedef struct XR_STATE {
    b8 active;
    b8 head_tracked;
    Vector3 head_position;
    Quaternion head_orientation;
    INPUT_XR_CONTROLLER controllers[XR_HAND_COUNT];
} XR_STATE;

typedef struct INPUT_STATE {
    KEYBOARD_STATE keyboard_current;
    KEYBOARD_STATE keyboard_previous;
    MOUSE_STATE mouse_current;
    MOUSE_STATE mouse_previous;
    // E_INPUT_EDGE flags. Comparing current and previous state would miss quick taps.
    u8 key_edges[256];
    u8 button_edges[BUTTON_MAX_BUTTONS];
    TOUCH_STATE touch_current;
    TOUCH_STATE touch_previous;
    XR_STATE xr_current;
    XR_STATE xr_previous;
    STACK keymap_stack;
    // KEYMAP active_keymap;
    b8 keymaps_suspended;

    // Key repeat, timed here so every platform repeats the same way.
    f32 repeat_delay;
    f32 repeat_interval;  // 0: no repeat
    b8 repeats_run_keymaps;
    E_KEYS repeat_key;       // the last non-modifier key pressed; KEYS_MAX_KEYS when none
    u32 repeat_codepoint;    // the character it typed, 0 if none
    f64 repeat_next_time;

    // Coalesced pen / stylus samples for painting tools.
    INPUT_PEN_SAMPLE pen_samples[INPUT_MAX_PEN_SAMPLES];
    u32 pen_sample_count;
    b8 pen_sample_this_frame;
    // Samples made from the mouse this frame. A pen also moves the mouse, so they are dropped
    // when real pen samples follow.
    u32 mouse_sample_count;
} INPUT_STATE;

// Internal input state pointer
static INPUT_STATE* state_ptr;

static b8 check_modifiers(KEYMAP_MODIFIER modifiers);
static void keymaps_run(E_KEYS key, b8 pressed);

static b8 key_is_modifier(E_KEYS key) {
    switch (key) {
        case KEY_SHIFT: case KEY_LSHIFT: case KEY_RSHIFT:
        case KEY_CONTROL: case KEY_LCONTROL: case KEY_RCONTROL:
        case KEY_LALT: case KEY_RALT: case KEY_LSUPER: case KEY_RSUPER:
        case KEY_CAPITAL: case KEY_NUMLOCK:
            return true;
        default:
            return false;
    }
}

//START Repeat and characters
void input_key_repeat_set(f32 delay_seconds, f32 rate_per_second) {
    if (!state_ptr) return;
    state_ptr->repeat_delay = delay_seconds > 0.0f ? delay_seconds : 0.0f;
    state_ptr->repeat_interval = rate_per_second > 0.0f ? 1.0f / rate_per_second : 0.0f;
}

void input_key_repeats_enable(b8 enabled) {
    if (state_ptr) state_ptr->repeats_run_keymaps = enabled;
}

void input_keymaps_suspend(b8 suspended) {
    if (state_ptr) state_ptr->keymaps_suspended = suspended;
}

b8 input_keymaps_suspended(void) {
    return state_ptr ? state_ptr->keymaps_suspended : false;
}

static void char_fire(u32 codepoint) {
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = codepoint;
    event_fire(EVENT_CODE_KEY_CHAR, 0, context);
}

void input_process_char(u32 codepoint) {
    if (!state_ptr) return;
    // No control characters (C0, DEL, C1); keys like Backspace and Enter arrive as keys.
    if (codepoint < 0x20 || (codepoint >= 0x7F && codepoint <= 0x9F) || codepoint > 0x10FFFF) return;
    if (state_ptr->repeat_key != KEYS_MAX_KEYS) state_ptr->repeat_codepoint = codepoint;
    char_fire(codepoint);
}

// Fires the repeats that are due. Called every frame.
static void repeat_update(void) {
    E_KEYS key = state_ptr->repeat_key;
    if (key == KEYS_MAX_KEYS || state_ptr->repeat_interval <= 0.0f) return;
    if (!state_ptr->keyboard_current.keys[key]) {
        state_ptr->repeat_key = KEYS_MAX_KEYS;
        return;
    }
    f64 now = platform_get_absolute_time();
    // At most a few per frame, so a long frame doesn't type a burst.
    for (u32 i = 0; i < 4 && now >= state_ptr->repeat_next_time; ++i) {
        state_ptr->repeat_next_time += state_ptr->repeat_interval;
        EVENT_CONTEXT context = {0};
        context.data.u16[0] = key;
        event_fire(EVENT_CODE_KEY_REPEATED, 0, context);
        if (state_ptr->repeats_run_keymaps) keymaps_run(key, true);
        if (state_ptr->repeat_codepoint) char_fire(state_ptr->repeat_codepoint);
    }
    if (now >= state_ptr->repeat_next_time) state_ptr->repeat_next_time = now + state_ptr->repeat_interval;
}
//END Repeat and characters

b8 input_system_init(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = sizeof(INPUT_STATE);
    if (state == 0) {
        return true;
    }
    yzero_memory(state, sizeof(INPUT_STATE));
    state_ptr = state;

    // Create the keymap stack and an active keymap to apply to.
    stack_create(&state_ptr->keymap_stack, sizeof(KEYMAP));
    // state_ptr->active_keymap = keymap_create();
    state_ptr->repeat_key = KEYS_MAX_KEYS;
    input_key_repeat_set(0.5f, 30.0f);

    PRINT_INFO("Input subsystem initialized.");

    return true;
}

void input_system_shutdown(void* state) {
    if (state_ptr) {
        stack_destroy(&state_ptr->keymap_stack);
    }
    state_ptr = 0;
}

void input_update(const struct FRAME_DATA* p_frame_data) {
    if (!state_ptr) {
        return;
    }

    repeat_update();

    // Handle hold bindings.
    for (u32 k = 0; k < KEYS_MAX_KEYS && !state_ptr->keymaps_suspended; ++k) {
        E_KEYS key = (E_KEYS)k;
        if (input_is_key_pressed(key) && input_was_key_pressed(key)) {
            u32 map_count = state_ptr->keymap_stack.element_count;
            KEYMAP* maps = (KEYMAP*)state_ptr->keymap_stack.memory;
            for (i32 m = map_count - 1; m >= 0; --m) {
                KEYMAP* map = &maps[m];
                KEYMAP_BINDING* binding = &map->entries[key].bindings[0];
                b8 unset = false;
                while (binding) {
                    // If an unset is detected, stop processing.
                    if (binding->type == KEYMAP_BIND_TYPE_UNSET) {
                        unset = true;
                        break;
                    } else if (binding->type == KEYMAP_BIND_TYPE_HOLD) {
                        if (binding->callback && check_modifiers(binding->modifiers)) {
                            binding->callback(key, binding->type, binding->modifiers, binding->user_data);
                        }
                    }

                    binding = binding->next;
                }
                // If an unset is detected or the map is marked to override all, stop processing.
                if (unset || map->overrides_all) {
                    break;
                }
            }
        }
    }

    // Copy current states to previous states.
    ycopy_memory(&state_ptr->keyboard_previous, &state_ptr->keyboard_current, sizeof(KEYBOARD_STATE));
    ycopy_memory(&state_ptr->mouse_previous, &state_ptr->mouse_current, sizeof(MOUSE_STATE));
    ycopy_memory(&state_ptr->touch_previous, &state_ptr->touch_current, sizeof(TOUCH_STATE));
    ycopy_memory(&state_ptr->xr_previous, &state_ptr->xr_current, sizeof(XR_STATE));
    yzero_memory(state_ptr->key_edges, sizeof(state_ptr->key_edges));
    yzero_memory(state_ptr->button_edges, sizeof(state_ptr->button_edges));
    state_ptr->pen_sample_this_frame = false;
    state_ptr->mouse_sample_count = 0;
}

// True if holding the key runs a hold binding, following the same rules as input_update.
static b8 key_has_hold_binding(E_KEYS key) {
    KEYMAP* maps = (KEYMAP*)state_ptr->keymap_stack.memory;
    for (i32 m = (i32)state_ptr->keymap_stack.element_count - 1; m >= 0; --m) {
        for (KEYMAP_BINDING* binding = maps[m].entries[key].bindings; binding; binding = binding->next) {
            if (binding->type == KEYMAP_BIND_TYPE_UNSET) return false;
            if (binding->type == KEYMAP_BIND_TYPE_HOLD && binding->callback && check_modifiers(binding->modifiers)) return true;
        }
        if (maps[m].overrides_all) return false;
    }
    return false;
}

b8 input_needs_frame(void) {
    if (!state_ptr) return false;
    if (state_ptr->xr_current.active) return true;

    E_KEYS repeat_key = state_ptr->repeat_key;
    if (repeat_key != KEYS_MAX_KEYS && state_ptr->repeat_interval > 0.0f && state_ptr->keyboard_current.keys[repeat_key] &&
        platform_get_absolute_time() >= state_ptr->repeat_next_time) {
        return true;
    }

    if (state_ptr->keymaps_suspended) return false;
    for (u32 key = 0; key < KEYS_MAX_KEYS; ++key) {
        if (state_ptr->keyboard_current.keys[key] && key_has_hold_binding((E_KEYS)key)) return true;
    }
    return false;
}

void input_process_focus_lost(void) {
    if (!state_ptr) return;
    // Modifiers last, so release bindings such as Ctrl+S still see their modifier.
    for (u32 pass = 0; pass < 2; ++pass) {
        for (u32 key = 0; key < KEYS_MAX_KEYS; ++key) {
            if (state_ptr->keyboard_current.keys[key] && key_is_modifier((E_KEYS)key) == (pass == 1)) {
                input_process_key((E_KEYS)key, false);
            }
        }
    }
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) {
        input_process_button((E_BUTTONS)button, false);
    }
}

static b8 check_modifiers(KEYMAP_MODIFIER modifiers) {
    if (modifiers & KEYMAP_MODIFIER_SHIFT_BIT) {
        if (!input_is_key_pressed(KEY_SHIFT) && !input_is_key_pressed(KEY_LSHIFT) && !input_is_key_pressed(KEY_RSHIFT)) {
            return false;
        }
    }
    if (modifiers & KEYMAP_MODIFIER_CONTROL_BIT) {
        if (!input_is_key_pressed(KEY_CONTROL) && !input_is_key_pressed(KEY_LCONTROL) && !input_is_key_pressed(KEY_RCONTROL)) {
            return false;
        }
    }
    if (modifiers & KEYMAP_MODIFIER_ALT_BIT) {
        if (!input_is_key_pressed(KEY_LALT) && !input_is_key_pressed(KEY_RALT)) {
            return false;
        }
    }

    return true;
}

void input_process_key(E_KEYS key, b8 pressed) {
/*     if (key == KEY_LALT) {
        PRINT_INFO("Left alt %s.", pressed ? "pressed" : "released.");
    } else if (key == KEY_RALT) {
        PRINT_INFO("Right alt %s.", pressed ? "pressed" : "released.");
    }

    if (key == KEY_LCONTROL) {
        PRINT_INFO("Left ctrl %s.", pressed ? "pressed" : "released.");
    } else if (key == KEY_RCONTROL) {
        PRINT_INFO("Right ctrl %s.", pressed ? "pressed" : "released.");
    }

    if (key == KEY_LSHIFT) {
        PRINT_INFO("Left shift %s.", pressed ? "pressed" : "released.");
    } else if (key == KEY_RSHIFT) {
        PRINT_INFO("Right shift %s.", pressed ? "pressed" : "released.");
    } */

    if (!state_ptr) return;
    // No engine code for this key. It still types and repeats, as key 0.
    if ((u32)key >= KEYS_MAX_KEYS) key = (E_KEYS)0;

    // Only handle this if the state actually changed.
    if (state_ptr->keyboard_current.keys[key] != pressed) {
        // Update internal state.
        state_ptr->keyboard_current.keys[key] = pressed;
        state_ptr->key_edges[key] |= pressed ? INPUT_EDGE_PRESSED : INPUT_EDGE_RELEASED;

        if (pressed && !key_is_modifier(key)) {
            state_ptr->repeat_key = key;
            state_ptr->repeat_codepoint = 0;  // input_process_char sets it, if the key types
            state_ptr->repeat_next_time = platform_get_absolute_time() + state_ptr->repeat_delay;
        } else if (!pressed && key == state_ptr->repeat_key) {
            state_ptr->repeat_key = KEYS_MAX_KEYS;
        }

        keymaps_run(key, pressed);

        // Fire off an event for immediate processing.
        EVENT_CONTEXT context;
        context.data.u16[0] = key;
        event_fire(pressed ? EVENT_CODE_KEY_PRESSED : EVENT_CODE_KEY_RELEASED, 0, context);
    }
}

// Press and release bindings, top of the keymap stack down.
static void keymaps_run(E_KEYS key, b8 pressed) {
    if (state_ptr->keymaps_suspended) return;
    {
        // Check for key bindings
        // Iterate keymaps top-down on the stack.
        u32 map_count = state_ptr->keymap_stack.element_count;
        KEYMAP* maps = (KEYMAP*)state_ptr->keymap_stack.memory;
        for (i32 m = map_count - 1; m >= 0; --m) {
            KEYMAP* map = &maps[m];
            KEYMAP_BINDING* binding = &map->entries[key].bindings[0];
            b8 unset = false;
            while (binding) {
                // If an unset is detected, stop processing.
                if (binding->type == KEYMAP_BIND_TYPE_UNSET) {
                    unset = true;
                    break;
                } else if (pressed && binding->type == KEYMAP_BIND_TYPE_PRESS) {
                    if (binding->callback && check_modifiers(binding->modifiers)) {
                        binding->callback(key, binding->type, binding->modifiers, binding->user_data);
                    }
                } else if (!pressed && binding->type == KEYMAP_BIND_TYPE_RELEASE) {
                    if (binding->callback && check_modifiers(binding->modifiers)) {
                        binding->callback(key, binding->type, binding->modifiers, binding->user_data);
                    }
                }

                binding = binding->next;
            }
            // If an unset is detected or the map is marked to override all, stop processing.
            if (unset || map->overrides_all) {
                break;
            }
        }
    }
}

void input_process_button(E_BUTTONS button, b8 pressed) {
    // PRINT_DEBUG("Button %i is pressed", button);
    if (!state_ptr || (u32)button >= BUTTON_MAX_BUTTONS) return;
    // If the state changed, fire an event.
    if (state_ptr->mouse_current.buttons[button] != pressed) {
        state_ptr->mouse_current.buttons[button] = pressed;
        state_ptr->button_edges[button] |= pressed ? INPUT_EDGE_PRESSED : INPUT_EDGE_RELEASED;
        if (button == BUTTON_LEFT && !state_ptr->pen_sample_this_frame) {
            INPUT_PEN_SAMPLE sample = {0};
            sample.position = (Vector2){{{(f32)state_ptr->mouse_current.x, (f32)state_ptr->mouse_current.y}}};
            sample.pressure = pressed ? 1.0f : 0.0f;
            sample.timestamp = platform_get_absolute_time();
            sample.is_down = pressed;
            if (state_ptr->pen_sample_count < INPUT_MAX_PEN_SAMPLES) {
                state_ptr->pen_samples[state_ptr->pen_sample_count++] = sample;
                state_ptr->mouse_sample_count++;
            }
        }
        // Fire the event.
        EVENT_CONTEXT context;
        context.data.u16[0] = button;
        event_fire(pressed ? EVENT_CODE_BUTTON_PRESSED : EVENT_CODE_BUTTON_RELEASED, 0, context);
    }
}

void input_process_mouse_move(i16 x, i16 y) {
    // Only process if actually different
    if (state_ptr->mouse_current.x != x || state_ptr->mouse_current.y != y) {
        // NOTE: Enable this if debugging.
        // PRINT_DEBUG("Mouse pos: %i, %i!", x, y);

        // Update internal state.
        state_ptr->mouse_current.x = x;
        state_ptr->mouse_current.y = y;

        if (state_ptr->mouse_current.buttons[BUTTON_LEFT] && !state_ptr->pen_sample_this_frame) {
            INPUT_PEN_SAMPLE sample = {0};
            sample.position = (Vector2){{{(f32)x, (f32)y}}};
            sample.pressure = 1.0f;
            sample.timestamp = platform_get_absolute_time();
            sample.is_down = true;
            if (state_ptr->pen_sample_count < INPUT_MAX_PEN_SAMPLES) {
                state_ptr->pen_samples[state_ptr->pen_sample_count++] = sample;
                state_ptr->mouse_sample_count++;
            }
        }

        // Fire the event.
        EVENT_CONTEXT context;
        context.data.i16[0] = x;
        context.data.i16[1] = y;
        event_fire(EVENT_CODE_MOUSE_MOVED, 0, context);
    }
}

void input_process_pen_sample(const INPUT_PEN_SAMPLE* sample) {
    if (!state_ptr || !sample) return;
    state_ptr->pen_sample_count -= state_ptr->mouse_sample_count;
    state_ptr->mouse_sample_count = 0;
    state_ptr->pen_sample_this_frame = true;
    if (state_ptr->pen_sample_count < INPUT_MAX_PEN_SAMPLES) {
        state_ptr->pen_samples[state_ptr->pen_sample_count++] = *sample;
    }
}

u32 input_pen_samples_get(INPUT_PEN_SAMPLE* out_samples, u32 max_count) {
    if (!state_ptr) return 0;
    u32 count = state_ptr->pen_sample_count;
    if (out_samples && max_count > 0) {
        if (count > max_count) count = max_count;
        for (u32 i = 0; i < count; ++i) out_samples[i] = state_ptr->pen_samples[i];
    } else {
        count = 0;
    }
    state_ptr->pen_sample_count = 0;
    state_ptr->mouse_sample_count = 0;
    return count;
}

void input_process_mouse_wheel(i8 z_delta) {
    // NOTE: no internal state to update.
    // PRINT_DEBUG(z_delta > 0.0 ? "scroll up" : "scroll down");

    // Fire the event.
    EVENT_CONTEXT context;
    context.data.i8[0] = z_delta;
    event_fire(EVENT_CODE_MOUSE_WHEEL, 0, context);
}

static i32 touch_index_get(const TOUCH_STATE* touch_state, u32 id) {
    for (u32 i = 0; i < touch_state->count; ++i) {
        if (touch_state->touches[i].id == id) {
            return (i32)i;
        }
    }
    return -1;
}

static void touch_event_fire(u16 code, u32 id, i16 x, i16 y) {
    EVENT_CONTEXT context = {0};
    context.data.i16[0] = x;
    context.data.i16[1] = y;
    context.data.u32[1] = id;
    event_fire(code, 0, context);
}

void input_process_touch_pressed(u32 id, i16 x, i16 y) {
    TOUCH_STATE* touch_state = &state_ptr->touch_current;
    if (touch_index_get(touch_state, id) != -1) {
        // Already known, treat it as a move.
        input_process_touch_moved(id, x, y);
        return;
    }
    if (touch_state->count == INPUT_MAX_TOUCHES) {
        return;
    }

    touch_state->touches[touch_state->count++] = (INPUT_TOUCH){id, x, y};
    touch_event_fire(EVENT_CODE_TOUCH_PRESSED, id, x, y);
}

void input_process_touch_moved(u32 id, i16 x, i16 y) {
    i32 index = touch_index_get(&state_ptr->touch_current, id);
    if (index == -1) {
        return;
    }

    INPUT_TOUCH* touch = &state_ptr->touch_current.touches[index];
    // Only process if actually different
    if (touch->x != x || touch->y != y) {
        touch->x = x;
        touch->y = y;
        touch_event_fire(EVENT_CODE_TOUCH_MOVED, id, x, y);
    }
}

void input_process_touch_released(u32 id, i16 x, i16 y) {
    TOUCH_STATE* touch_state = &state_ptr->touch_current;
    i32 index = touch_index_get(touch_state, id);
    if (index == -1) {
        return;
    }

    // Keep the remaining touches in press order.
    for (u32 i = (u32)index; i + 1 < touch_state->count; ++i) {
        touch_state->touches[i] = touch_state->touches[i + 1];
    }
    touch_state->count--;
    touch_event_fire(EVENT_CODE_TOUCH_RELEASED, id, x, y);
}

void input_process_xr_active(b8 active) {
    state_ptr->xr_current.active = active;
    if (!active) {
        // Nothing is tracked without a running session.
        yzero_memory(&state_ptr->xr_current, sizeof(XR_STATE));
    }
}

void input_process_xr_head(b8 tracked, Vector3 position, Quaternion orientation) {
    state_ptr->xr_current.head_tracked = tracked;
    if (tracked) {
        state_ptr->xr_current.head_position = position;
        state_ptr->xr_current.head_orientation = orientation;
    }
}

void input_process_xr_controller(E_XR_HAND hand, const INPUT_XR_CONTROLLER* controller) {
    if (hand < XR_HAND_COUNT) {
        state_ptr->xr_current.controllers[hand] = *controller;
    }
}

b8 input_xr_active(void) {
    return state_ptr && state_ptr->xr_current.active;
}

b8 input_get_xr_head(Vector3* out_position, Quaternion* out_orientation) {
    if (!state_ptr || !state_ptr->xr_current.head_tracked) {
        return false;
    }
    *out_position = state_ptr->xr_current.head_position;
    *out_orientation = state_ptr->xr_current.head_orientation;
    return true;
}

void input_get_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    yzero_memory(out_controller, sizeof(INPUT_XR_CONTROLLER));
    if (state_ptr && hand < XR_HAND_COUNT) {
        *out_controller = state_ptr->xr_current.controllers[hand];
    }
}

void input_get_previous_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    yzero_memory(out_controller, sizeof(INPUT_XR_CONTROLLER));
    if (state_ptr && hand < XR_HAND_COUNT) {
        *out_controller = state_ptr->xr_previous.controllers[hand];
    }
}

u32 input_get_touch_count(void) {
    if (!state_ptr) {
        return 0;
    }
    return state_ptr->touch_current.count;
}

b8 input_get_touch(u32 index, INPUT_TOUCH* out_touch) {
    if (!state_ptr || index >= state_ptr->touch_current.count) {
        return false;
    }
    *out_touch = state_ptr->touch_current.touches[index];
    return true;
}

b8 input_get_previous_touch(u32 id, INPUT_TOUCH* out_touch) {
    if (!state_ptr) {
        return false;
    }
    i32 index = touch_index_get(&state_ptr->touch_previous, id);
    if (index == -1) {
        return false;
    }
    *out_touch = state_ptr->touch_previous.touches[index];
    return true;
}

b8 input_is_key_just_pressed(E_KEYS key) {
    if (!state_ptr) {
        return false;
    }
    return (state_ptr->key_edges[(u8)key] & INPUT_EDGE_PRESSED) != 0;
}

b8 input_is_key_just_released(E_KEYS key) {
    if (!state_ptr) {
        return false;
    }
    return (state_ptr->key_edges[(u8)key] & INPUT_EDGE_RELEASED) != 0;
}

b8 input_is_key_pressed(E_KEYS key) {
    if (!state_ptr) {
        return false;
    }
    return state_ptr->keyboard_current.keys[key] == true;
}

b8 input_is_key_released(E_KEYS key) {
    if (!state_ptr) {
        return true;
    }
    return state_ptr->keyboard_current.keys[key] == false;
}

b8 input_was_key_pressed(E_KEYS key) {
    if (!state_ptr) {
        return false;
    }
    return state_ptr->keyboard_previous.keys[key] == true;
}

b8 input_was_key_released(E_KEYS key) {
    if (!state_ptr) {
        return true;
    }
    return state_ptr->keyboard_previous.keys[key] == false;
}

// mouse input

b8 input_is_button_just_pressed(E_BUTTONS button) {
    if (!state_ptr) {
        return false;
    }
    return button < BUTTON_MAX_BUTTONS && (state_ptr->button_edges[button] & INPUT_EDGE_PRESSED) != 0;
}

b8 input_is_button_just_released(E_BUTTONS button) {
    if (!state_ptr) {
        return false;
    }
    return button < BUTTON_MAX_BUTTONS && (state_ptr->button_edges[button] & INPUT_EDGE_RELEASED) != 0;
}

b8 input_is_button_pressed(E_BUTTONS button) {
    if (!state_ptr) {
        return false;
    }
    return state_ptr->mouse_current.buttons[button] == true;
}

b8 input_is_button_released(E_BUTTONS button) {
    if (!state_ptr) {
        return true;
    }
    return state_ptr->mouse_current.buttons[button] == false;
}

b8 input_was_button_pressed(E_BUTTONS button) {
    if (!state_ptr) {
        return false;
    }
    return state_ptr->mouse_previous.buttons[button] == true;
}

b8 input_was_button_released(E_BUTTONS button) {
    if (!state_ptr) {
        return true;
    }
    return state_ptr->mouse_previous.buttons[button] == false;
}

void input_get_mouse_position(i32* x, i32* y) {
    if (!state_ptr) {
        *x = 0;
        *y = 0;
        return;
    }
    *x = state_ptr->mouse_current.x;
    *y = state_ptr->mouse_current.y;
}

void input_get_previous_mouse_position(i32* x, i32* y) {
    if (!state_ptr) {
        *x = 0;
        *y = 0;
        return;
    }
    *x = state_ptr->mouse_previous.x;
    *y = state_ptr->mouse_previous.y;
}

const char* input_keycode_str(E_KEYS key) {
    switch (key) {
        case KEY_BACKSPACE:
            return "backspace";
        case KEY_ENTER:
            return "enter";
        case KEY_TAB:
            return "tab";
        case KEY_SHIFT:
            return "shift";
        case KEY_CONTROL:
            return "ctrl";
        case KEY_PAUSE:
            return "pause";
        case KEY_CAPITAL:
            return "capslock";
        case KEY_ESCAPE:
            return "esc";

        case KEY_CONVERT:
            return "ime_convert";
        case KEY_NONCONVERT:
            return "ime_noconvert";
        case KEY_ACCEPT:
            return "ime_accept";
        case KEY_MODECHANGE:
            return "ime_modechange";

        case KEY_SPACE:
            return "space";
        case KEY_PAGEUP:
            return "pageup";
        case KEY_PAGEDOWN:
            return "pagedown";
        case KEY_END:
            return "end";
        case KEY_HOME:
            return "home";
        case KEY_LEFT:
            return "left";
        case KEY_UP:
            return "up";
        case KEY_RIGHT:
            return "right";
        case KEY_DOWN:
            return "down";
        case KEY_SELECT:
            return "select";
        case KEY_PRINT:
            return "print";
        case KEY_EXECUTE:
            return "execute";
        case KEY_PRINTSCREEN:
            return "printscreen";
        case KEY_INSERT:
            return "insert";
        case KEY_DELETE:
            return "delete";
        case KEY_HELP:
            return "help";

        case KEY_0:
            return "0";
        case KEY_1:
            return "1";
        case KEY_2:
            return "2";
        case KEY_3:
            return "3";
        case KEY_4:
            return "4";
        case KEY_5:
            return "5";
        case KEY_6:
            return "6";
        case KEY_7:
            return "7";
        case KEY_8:
            return "8";
        case KEY_9:
            return "9";

        case KEY_A:
            return "a";
        case KEY_B:
            return "b";
        case KEY_C:
            return "c";
        case KEY_D:
            return "d";
        case KEY_E:
            return "e";
        case KEY_F:
            return "f";
        case KEY_G:
            return "g";
        case KEY_H:
            return "h";
        case KEY_I:
            return "i";
        case KEY_J:
            return "j";
        case KEY_K:
            return "k";
        case KEY_L:
            return "l";
        case KEY_M:
            return "m";
        case KEY_N:
            return "n";
        case KEY_O:
            return "o";
        case KEY_P:
            return "p";
        case KEY_Q:
            return "q";
        case KEY_R:
            return "r";
        case KEY_S:
            return "s";
        case KEY_T:
            return "t";
        case KEY_U:
            return "u";
        case KEY_V:
            return "v";
        case KEY_W:
            return "w";
        case KEY_X:
            return "x";
        case KEY_Y:
            return "y";
        case KEY_Z:
            return "z";

        case KEY_LSUPER:
            return "l_super";
        case KEY_RSUPER:
            return "r_super";
        case KEY_APPS:
            return "apps";

        case KEY_SLEEP:
            return "sleep";

            // Numberpad keys
        case KEY_NUMPAD0:
            return "numpad_0";
        case KEY_NUMPAD1:
            return "numpad_1";
        case KEY_NUMPAD2:
            return "numpad_2";
        case KEY_NUMPAD3:
            return "numpad_3";
        case KEY_NUMPAD4:
            return "numpad_4";
        case KEY_NUMPAD5:
            return "numpad_5";
        case KEY_NUMPAD6:
            return "numpad_6";
        case KEY_NUMPAD7:
            return "numpad_7";
        case KEY_NUMPAD8:
            return "numpad_8";
        case KEY_NUMPAD9:
            return "numpad_9";
        case KEY_MULTIPLY:
            return "numpad_mult";
        case KEY_ADD:
            return "numpad_add";
        case KEY_SEPARATOR:
            return "numpad_sep";
        case KEY_SUBTRACT:
            return "numpad_sub";
        case KEY_DECIMAL:
            return "numpad_decimal";
        case KEY_DIVIDE:
            return "numpad_div";

        case KEY_F1:
            return "f1";
        case KEY_F2:
            return "f2";
        case KEY_F3:
            return "f3";
        case KEY_F4:
            return "f4";
        case KEY_F5:
            return "f5";
        case KEY_F6:
            return "f6";
        case KEY_F7:
            return "f7";
        case KEY_F8:
            return "f8";
        case KEY_F9:
            return "f9";
        case KEY_F10:
            return "f10";
        case KEY_F11:
            return "f11";
        case KEY_F12:
            return "f12";
        case KEY_F13:
            return "f13";
        case KEY_F14:
            return "f14";
        case KEY_F15:
            return "f15";
        case KEY_F16:
            return "f16";
        case KEY_F17:
            return "f17";
        case KEY_F18:
            return "f18";
        case KEY_F19:
            return "f19";
        case KEY_F20:
            return "f20";
        case KEY_F21:
            return "f21";
        case KEY_F22:
            return "f22";
        case KEY_F23:
            return "f23";
        case KEY_F24:
            return "f24";

        case KEY_NUMLOCK:
            return "num_lock";
        case KEY_SCROLL:
            return "scroll_lock";
        case KEY_NUMPAD_EQUAL:
            return "numpad_equal";

        case KEY_LSHIFT:
            return "l_shift";
        case KEY_RSHIFT:
            return "r_shift";
        case KEY_LCONTROL:
            return "l_ctrl";
        case KEY_RCONTROL:
            return "r_ctrl";
        case KEY_LALT:
            return "l_alt";
        case KEY_RALT:
            return "r_alt";

        case KEY_SEMICOLON:
            return ";";

        case KEY_APOSTROPHE:
            return "'";
        case KEY_EQUAL:
            return "=";
        case KEY_COMMA:
            return ",";
        case KEY_MINUS:
            return "-";
        case KEY_PERIOD:
            return ".";
        case KEY_SLASH:
            return "/";

        case KEY_GRAVE:
            return "`";

        case KEY_LBRACKET:
            return "[";
        case KEY_PIPE:
            return "\\";
        case KEY_RBRACKET:
            return "]";

        default:
            return "undefined";
    }
}

void input_keymap_push(const KEYMAP* map) {
    if (state_ptr && map) {
        // Add the KEYMAP to the stack, then apply it.
        if (!stack_push(&state_ptr->keymap_stack, (void*)map)) {
            PRINT_ERROR("Failed to push KEYMAP!");
            return;
        }
    }
}

b8 input_keymap_pop(void) {
    if (state_ptr) {
        // Pop the KEYMAP from the stack, then re-apply the stack.
        KEYMAP popped = {0};
        return stack_pop(&state_ptr->keymap_stack, &popped);
    }

    return false;
}
