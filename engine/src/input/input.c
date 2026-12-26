#include "input/input.h"
#include "core/event.h"
#include "core/ymemory.h"
#include "core/logger.h"
#include "input/keymap.h"
#include "core/engine.h"
#include "core/frame_data.h"
#include "data_structures/stack.h"
#include "platform/platform.h"
#include "input/input_record.h"
#include "input/input_stream.h"
#include "platform/platform_gamepad.h"
#include "platform/platform_vibration.h"
#include "platform/platform_window.h"

#include <string.h>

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
    INPUT_XR_HAND hands[XR_HAND_COUNT];
} XR_STATE;

typedef struct GAMEPAD_STATE {
    b8 connected;
    u32 buttons;
    f32 axes[GAMEPAD_AXIS_COUNT];
} GAMEPAD_STATE;

struct INPUT_STATE {
    KEYBOARD_STATE keyboard_current;
    KEYBOARD_STATE keyboard_previous;
    MOUSE_STATE mouse_current;
    MOUSE_STATE mouse_previous;
    // E_INPUT_EDGE flags. Comparing current and previous state would miss quick taps.
    u8 key_edges[256];
    u8 button_edges[BUTTON_MAX_BUTTONS];
    TOUCH_STATE touch_current;
    TOUCH_STATE touch_previous;
    INPUT_TOUCH_CHANGE touch_changes[INPUT_MAX_TOUCH_CHANGES];  // this frame
    u32 touch_change_count;
    b8 cancelled;  // input_process_cancelled was called this frame
    XR_STATE xr_current;
    XR_STATE xr_previous;
    GAMEPAD_STATE gamepads_current[INPUT_MAX_GAMEPADS];
    GAMEPAD_STATE gamepads_previous[INPUT_MAX_GAMEPADS];
    u32 gamepad_pressed[INPUT_MAX_GAMEPADS];   // edges since the last input_update, one bit per button
    u32 gamepad_released[INPUT_MAX_GAMEPADS];
    INPUT_GAMEPAD_INFO gamepad_infos[INPUT_MAX_GAMEPADS];
    b8 unfocused;  // the window has no focus: gamepads read as at rest
    b8 actions_held;          // an action was held last tick
    b8 actions_held_pending;  // or is this tick
    STACK keymap_stack;
    // KEYMAP active_keymap;
    b8 keymaps_suspended;
    b8 pointer_suspended;
    b8 gamepads_suspended;
    Vector2 mouse_wheel;        // steps this frame
    Vector2 mouse_wheel_rest;   // scrolled, but not a whole step yet
    i32 mouse_wheel_steps[2];   // whole steps this frame
    Vector2 mouse_motion;  // this frame
    INPUT_TOUCHPAD_PINCH pinch;  // this frame. Its scale is 0 until something moved.
    b8 mouse_locked;
    b8 mouse_lock_wanted;

    // Key repeat, timed here so every platform repeats the same way.
    f32 repeat_delay;
    f32 repeat_interval;  // 0: no repeat
    b8 repeats_run_keymaps;
    E_KEYS repeat_key;       // the last non-modifier key pressed; KEYS_MAX_KEYS when none
    u32 repeat_codepoint;    // the character it typed, 0 if none
    f64 repeat_next_time;

    // UTF-8 text being composed, not typed yet.
    char composition[INPUT_MAX_COMPOSITION + 1];
    u32 composition_length;
    u32 composition_cursor[2];

    // Coalesced pen / stylus samples for painting tools.
    INPUT_PEN_SAMPLE pen_samples[INPUT_MAX_PEN_SAMPLES];
    u32 pen_sample_count;
    b8 pen_sample_this_frame;
    // Samples made from the mouse this frame. A pen also moves the mouse, so they are dropped
    // when real pen samples follow.
    u32 mouse_sample_count;

    u64 tick;
    // Only the engine's own state sends events: listeners such as the UI expect the real devices,
    // and other states may be used from other threads.
    b8 sends_events;
    // A window's: its events go out as EVENT_CODE_WINDOW_INPUT. None for all others.
    PLATFORM_WINDOW window;
    b8 window_closed;  // freed at the next frame
    INPUT_STATE* next_window;
    // Input is being applied without events or bindings: what was held when a recording began.
    b8 silent;

    // Recording. It begins at a tick boundary; tick_end is where the last complete tick ended.
    b8 record_pending;
    b8 recording;
    INPUT_WRITER record;
    u64 record_tick_end;
    u64 record_tick_count;
    u64 record_first_tick;

    // Replay. Input is taken only while feeding, so devices can't disturb it.
    b8 replaying;
    b8 replay_started;
    b8 feeding;
    f64 replay_time;  // the recorded time of the event being fed
    INPUT_READER replay;
};

// The engine's own state, fed by the platform.
static INPUT_STATE* default_state;
// Those of the other windows, linked by next_window. Main thread only.
static INPUT_STATE* window_states;
// The one that the mouse moved in last. Only to compare, it may be gone.
static const INPUT_STATE* mouse_state;
// Set by input_state_set_current, for this thread only. 0: the default state.
static _Thread_local INPUT_STATE* current_state;

static INPUT_STATE* state_get(void) {
    return current_state ? current_state : default_state;
}

// The current state if it takes input now: during a replay, only the replay's.
static INPUT_STATE* state_for_input(void) {
    INPUT_STATE* state = state_get();
    return state && (!state->replaying || state->feeding) ? state : 0;
}

static f64 state_time(const INPUT_STATE* state) {
    return state->feeding ? state->replay_time : platform_get_absolute_time();
}

static void state_event_fire(const INPUT_STATE* state, u16 code, EVENT_CONTEXT context) {
    if (state->silent) return;
    if (state->sends_events) event_fire(code, 0, context);
    else if (state->window.generation) platform_window_input_event(code, context);
}

static b8 check_modifiers(KEYMAP_MODIFIER modifiers);
static void bindings_run(INPUT_STATE* state, E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type);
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

//START Record writers
static void record_key(INPUT_WRITER* writer, E_KEYS key, b8 pressed) {
    u16 code = (u16)key;
    input_stream_write_u8(writer, INPUT_RECORD_KEY);
    input_stream_write(writer, &code, sizeof(code));
    input_stream_write_u8(writer, pressed ? 1 : 0);
}

static void record_button(INPUT_WRITER* writer, E_BUTTONS button, b8 pressed, f64 time) {
    input_stream_write_u8(writer, INPUT_RECORD_BUTTON);
    input_stream_write_u8(writer, (u8)button);
    input_stream_write_u8(writer, pressed ? 1 : 0);
    input_stream_write(writer, &time, sizeof(time));
}

static void record_mouse_move(INPUT_WRITER* writer, i16 x, i16 y, f64 time) {
    const i16 position[2] = {x, y};
    input_stream_write_u8(writer, INPUT_RECORD_MOUSE_MOVE);
    input_stream_write(writer, position, sizeof(position));
    input_stream_write(writer, &time, sizeof(time));
}

static void record_mouse_locked(INPUT_WRITER* writer, b8 locked) {
    input_stream_write_u8(writer, INPUT_RECORD_MOUSE_LOCKED);
    input_stream_write_u8(writer, locked ? 1 : 0);
}

static void record_touch(INPUT_WRITER* writer, E_INPUT_RECORD type, u32 id, i16 x, i16 y) {
    const i16 position[2] = {x, y};
    input_stream_write_u8(writer, (u8)type);
    input_stream_write(writer, &id, sizeof(id));
    input_stream_write(writer, position, sizeof(position));
}

static void record_xr_active(INPUT_WRITER* writer, b8 active) {
    input_stream_write_u8(writer, INPUT_RECORD_XR_ACTIVE);
    input_stream_write_u8(writer, active ? 1 : 0);
}

static void record_xr_head(INPUT_WRITER* writer, b8 tracked, Vector3 p, Quaternion o) {
    const f32 values[7] = {p.x, p.y, p.z, o.x, o.y, o.z, o.w};
    input_stream_write_u8(writer, INPUT_RECORD_XR_HEAD);
    input_stream_write_u8(writer, tracked ? 1 : 0);
    input_stream_write(writer, values, sizeof(values));
}

static void record_xr_controller(INPUT_WRITER* writer, E_XR_HAND hand, const INPUT_XR_CONTROLLER* c) {
    const f32 values[11] = {c->position.x, c->position.y, c->position.z,
                            c->orientation.x, c->orientation.y, c->orientation.z, c->orientation.w,
                            c->thumbstick.x, c->thumbstick.y, c->trigger, c->grip};
    input_stream_write_u8(writer, INPUT_RECORD_XR_CONTROLLER);
    input_stream_write_u8(writer, (u8)hand);
    input_stream_write_u8(writer, (c->active ? 1 : 0) | (c->primary_button ? 2 : 0) | (c->secondary_button ? 4 : 0) |
                                      (c->thumbstick_click ? 8 : 0) | (c->menu_button ? 16 : 0) | (c->aim_active ? 32 : 0));
    input_stream_write(writer, values, sizeof(values));
    if (c->aim_active) {
        const f32 aim[7] = {c->aim_position.x, c->aim_position.y, c->aim_position.z,
                            c->aim_orientation.x, c->aim_orientation.y, c->aim_orientation.z, c->aim_orientation.w};
        input_stream_write(writer, aim, sizeof(aim));
    }
}

// Structs have padding, so what is saved is copied value by value.
#define XR_HAND_RECORD_FLOATS (XR_FINGER_COUNT + 7 + XR_JOINT_COUNT * 8)

static void record_xr_hand(INPUT_WRITER* writer, E_XR_HAND hand, const INPUT_XR_HAND* tracked) {
    u8 flags = (tracked->active ? 1 : 0) | (tracked->aim_active ? 2 : 0);
    f32 values[XR_HAND_RECORD_FLOATS], *v = values;
    for (u32 i = 0; i < XR_FINGER_COUNT; ++i) {
        if (tracked->pinching[i]) flags |= 4 << i;
        *v++ = tracked->pinch[i];
    }
    ycopy_memory(v, tracked->aim_position.elements, sizeof(f32) * 3);
    ycopy_memory(v + 3, tracked->aim_orientation.elements, sizeof(f32) * 4);
    v += 7;
    for (u32 i = 0; i < XR_JOINT_COUNT; ++i, v += 8) {
        ycopy_memory(v, tracked->joints[i].position.elements, sizeof(f32) * 3);
        ycopy_memory(v + 3, tracked->joints[i].orientation.elements, sizeof(f32) * 4);
        v[7] = tracked->joints[i].radius;
    }
    input_stream_write_u8(writer, INPUT_RECORD_XR_HAND);
    input_stream_write_u8(writer, (u8)hand);
    input_stream_write_u8(writer, flags);
    if (tracked->active) input_stream_write(writer, values, sizeof(values));
}

static void replay_xr_hand(INPUT_READER* reader) {
    f32 values[XR_HAND_RECORD_FLOATS];
    INPUT_XR_HAND tracked = {0};
    const u8 hand = input_stream_read_u8(reader), flags = input_stream_read_u8(reader);
    if (flags & 1) {
        input_stream_read(reader, values, sizeof(values));
        const f32* v = values;
        tracked.active = true;
        tracked.aim_active = (flags & 2) != 0;
        for (u32 i = 0; i < XR_FINGER_COUNT; ++i) {
            tracked.pinching[i] = (flags & (4 << i)) != 0;
            tracked.pinch[i] = *v++;
        }
        ycopy_memory(tracked.aim_position.elements, v, sizeof(f32) * 3);
        ycopy_memory(tracked.aim_orientation.elements, v + 3, sizeof(f32) * 4);
        v += 7;
        for (u32 i = 0; i < XR_JOINT_COUNT; ++i, v += 8) {
            ycopy_memory(tracked.joints[i].position.elements, v, sizeof(f32) * 3);
            ycopy_memory(tracked.joints[i].orientation.elements, v + 3, sizeof(f32) * 4);
            tracked.joints[i].radius = v[7];
        }
    }
    if (!reader->failed) input_process_xr_hand((E_XR_HAND)hand, &tracked);
}

static void record_gamepad_connected(INPUT_WRITER* writer, u32 index, const INPUT_GAMEPAD_INFO* info) {
    const u16 ids[2] = {info->vendor, info->product};
    input_stream_write_u8(writer, INPUT_RECORD_GAMEPAD_CONNECTED);
    input_stream_write_u8(writer, (u8)index);
    input_stream_write(writer, ids, sizeof(ids));
}

static void record_gamepad(INPUT_WRITER* writer, u32 index, u32 buttons, const f32* axes) {
    input_stream_write_u8(writer, INPUT_RECORD_GAMEPAD);
    input_stream_write_u8(writer, (u8)index);
    input_stream_write(writer, &buttons, sizeof(buttons));
    input_stream_write(writer, axes, sizeof(f32) * GAMEPAD_AXIS_COUNT);
}
//END Record writers

//START Repeat and characters
void input_key_repeat_set(f32 delay_seconds, f32 rate_per_second) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) return;
    state_ptr->repeat_delay = delay_seconds > 0.0f ? delay_seconds : 0.0f;
    state_ptr->repeat_interval = rate_per_second > 0.0f ? 1.0f / rate_per_second : 0.0f;
    // It is the same keyboard.
    for (INPUT_STATE* window = window_states; window && state_ptr == default_state; window = window->next_window) {
        window->repeat_delay = state_ptr->repeat_delay;
        window->repeat_interval = state_ptr->repeat_interval;
    }
}

void input_key_repeats_enable(b8 enabled) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->repeats_run_keymaps = enabled;
}

void input_keymaps_suspend(b8 suspended) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->keymaps_suspended = suspended;
}

b8 input_keymaps_suspended(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr ? state_ptr->keymaps_suspended : false;
}

void input_pointer_suspend(b8 suspended) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->pointer_suspended = suspended;
}

b8 input_pointer_suspended(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr ? state_ptr->pointer_suspended : false;
}

void input_gamepads_suspend(b8 suspended) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->gamepads_suspended = suspended;
}

b8 input_gamepads_suspended(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr ? state_ptr->gamepads_suspended : false;
}

static void char_fire(u32 codepoint) {
    INPUT_STATE* state_ptr = state_get();
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = codepoint;
    state_event_fire(state_ptr, EVENT_CODE_KEY_CHAR, context);
}

void input_process_char(u32 codepoint) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    // No control characters (C0, DEL, C1); keys like Backspace and Enter arrive as keys.
    if (codepoint < 0x20 || (codepoint >= 0x7F && codepoint <= 0x9F) || codepoint > 0x10FFFF) return;
    if (state_ptr->repeat_key != KEYS_MAX_KEYS) state_ptr->repeat_codepoint = codepoint;
    if (state_ptr->recording) {
        input_stream_write_u8(&state_ptr->record, INPUT_RECORD_CHAR);
        input_stream_write(&state_ptr->record, &codepoint, sizeof(codepoint));
    }
    char_fire(codepoint);
}

//START Composition
b8 input_get_composition(const char** out_text, u32* out_length, u32* out_cursor_start, u32* out_cursor_end) {
    const INPUT_STATE* state_ptr = state_get();
    u32 length = state_ptr ? state_ptr->composition_length : 0;
    if (out_text) *out_text = state_ptr ? state_ptr->composition : "";
    if (out_length) *out_length = length;
    if (out_cursor_start) *out_cursor_start = state_ptr ? state_ptr->composition_cursor[0] : 0;
    if (out_cursor_end) *out_cursor_end = state_ptr ? state_ptr->composition_cursor[1] : 0;
    return length > 0;
}

// The offset, moved back if it is past the end or inside a character.
static u32 utf8_boundary(const char* text, u32 length, u32 offset) {
    if (offset >= length) return length;
    while (offset > 0 && ((u8)text[offset] & 0xC0) == 0x80) --offset;
    return offset;
}

static void record_composition(INPUT_WRITER* writer, const INPUT_STATE* state) {
    input_stream_write_u8(writer, INPUT_RECORD_COMPOSITION);
    input_stream_write(writer, &state->composition_length, sizeof(u32));
    input_stream_write(writer, state->composition_cursor, sizeof(state->composition_cursor));
    input_stream_write(writer, state->composition, state->composition_length);
}

void input_process_composition(const char* text, u32 length, u32 cursor_start, u32 cursor_end) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    if (!text) length = 0;
    if (length > INPUT_MAX_COMPOSITION) length = utf8_boundary(text, length, INPUT_MAX_COMPOSITION);
    cursor_start = utf8_boundary(text, length, cursor_start);
    cursor_end = utf8_boundary(text, length, cursor_end);
    if (cursor_end < cursor_start) cursor_end = cursor_start;
    if (length == state_ptr->composition_length && cursor_start == state_ptr->composition_cursor[0] &&
        cursor_end == state_ptr->composition_cursor[1] && (!length || memcmp(text, state_ptr->composition, length) == 0)) {
        return;
    }
    if (length) ycopy_memory(state_ptr->composition, text, length);
    state_ptr->composition[length] = 0;
    state_ptr->composition_length = length;
    state_ptr->composition_cursor[0] = cursor_start;
    state_ptr->composition_cursor[1] = cursor_end;
    if (state_ptr->recording) record_composition(&state_ptr->record, state_ptr);
    state_event_fire(state_ptr, EVENT_CODE_TEXT_COMPOSITION, (EVENT_CONTEXT){0});
}

void input_process_text(const char* text, u32 length) {
    for (u32 i = 0; i < length;) {
        u8 lead = (u8)text[i];
        u32 size = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
        u32 codepoint = size == 1 ? lead : size ? lead & (0x7Fu >> size) : 0;
        b8 is_valid = size > 0 && i + size <= length;
        for (u32 k = 1; is_valid && k < size; ++k) {
            u8 next = (u8)text[i + k];
            is_valid = (next & 0xC0) == 0x80;
            codepoint = (codepoint << 6) | (next & 0x3F);
        }
        if (!is_valid) {
            ++i;  // skip the broken byte
            continue;
        }
        i += size;
        if (codepoint == '\n') {
            input_process_key(KEY_ENTER, true);
            input_process_key(KEY_ENTER, false);
        } else {
            input_process_char(codepoint);
        }
    }
}
//END Composition

static void repeat_fire(E_KEYS key, u32 codepoint) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr->recording) {
        u16 code = (u16)key;
        input_stream_write_u8(&state_ptr->record, INPUT_RECORD_KEY_REPEAT);
        input_stream_write(&state_ptr->record, &code, sizeof(code));
        input_stream_write(&state_ptr->record, &codepoint, sizeof(codepoint));
    }
    EVENT_CONTEXT context = {0};
    context.data.u16[0] = key;
    state_event_fire(state_ptr, EVENT_CODE_KEY_REPEATED, context);
    if (state_ptr->repeats_run_keymaps) keymaps_run(key, true);
    if (codepoint) char_fire(codepoint);
}

// Fires the repeats that are due. Called every frame.
static void repeat_update(void) {
    INPUT_STATE* state_ptr = state_get();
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
        repeat_fire(key, state_ptr->repeat_codepoint);
    }
    if (now >= state_ptr->repeat_next_time) state_ptr->repeat_next_time = now + state_ptr->repeat_interval;
}
//END Repeat and characters

static void state_init(INPUT_STATE* state) {
    yzero_memory(state, sizeof(INPUT_STATE));
    // Create the keymap stack and an active keymap to apply to.
    stack_create(&state->keymap_stack, sizeof(KEYMAP));
    state->repeat_key = KEYS_MAX_KEYS;
    state->repeat_delay = 0.5f;
    state->repeat_interval = 1.0f / 30.0f;
}

static void state_release(INPUT_STATE* state) {
    stack_destroy(&state->keymap_stack);
    if (state->record.data) yfree(state->record.data);
    state->record = (INPUT_WRITER){0};
}

static void window_states_free(b8 all) {
    INPUT_STATE** link = &window_states;
    while (*link) {
        INPUT_STATE* state = *link;
        if (!all && !state->window_closed) {
            link = &state->next_window;
            continue;
        }
        *link = state->next_window;
        if (current_state == state) current_state = 0;
        state_release(state);
        yfree(state);
    }
}

b8 input_system_init(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = sizeof(INPUT_STATE);
    if (state == 0) {
        return true;
    }
    state_init(state);
    default_state = state;
    default_state->sends_events = true;

    PRINT_INFO("Input subsystem initialized.");

    return true;
}

void input_system_shutdown(void* state) {
    window_states_free(true);
    if (default_state) {
        state_release(default_state);
    }
    default_state = 0;
}

INPUT_STATE* input_state_create(void) {
    INPUT_STATE* state = yallocate_aligned(sizeof(INPUT_STATE), 16, MEMORY_TAG_ENGINE);
    if (state) state_init(state);
    return state;
}

void input_state_destroy(INPUT_STATE* state) {
    if (!state || state == default_state || state->window.generation) return;
    if (current_state == state) current_state = 0;
    state_release(state);
    yfree(state);
}

void input_state_set_current(INPUT_STATE* state) {
    current_state = state == default_state ? 0 : state;
}

INPUT_STATE* input_state_get_current(void) {
    return state_get();
}

INPUT_STATE* input_state_engine_get(void) {
    return default_state;
}

INPUT_STATE* input_state_window_create(PLATFORM_WINDOW window) {
    INPUT_STATE* state = input_state_create();
    if (!state) return 0;
    state->window = window;
    state->unfocused = true;
    if (default_state) {
        state->repeat_delay = default_state->repeat_delay;
        state->repeat_interval = default_state->repeat_interval;
        state->repeats_run_keymaps = default_state->repeats_run_keymaps;
    }
    state->next_window = window_states;
    window_states = state;
    return state;
}

void input_state_window_close(INPUT_STATE* state) {
    // The input system may have shut down first, and freed it.
    for (INPUT_STATE* window = window_states; window; window = window->next_window) {
        if (window == state) window->window_closed = true;
    }
}

PLATFORM_WINDOW input_state_window_get(void) {
    const INPUT_STATE* state = state_get();
    return state ? state->window : PLATFORM_WINDOW_NONE;
}

u64 input_tick_get(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr ? state_ptr->tick : 0;
}

void input_tick_set(u64 tick) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->tick = tick;
}

// Ends a tick: what is current becomes previous.
static void state_commit(INPUT_STATE* state) {
    ycopy_memory(&state->keyboard_previous, &state->keyboard_current, sizeof(KEYBOARD_STATE));
    ycopy_memory(&state->mouse_previous, &state->mouse_current, sizeof(MOUSE_STATE));
    ycopy_memory(&state->touch_previous, &state->touch_current, sizeof(TOUCH_STATE));
    state->touch_change_count = 0;
    state->cancelled = false;
    ycopy_memory(&state->xr_previous, &state->xr_current, sizeof(XR_STATE));
    ycopy_memory(state->gamepads_previous, state->gamepads_current, sizeof(state->gamepads_current));
    yzero_memory(state->gamepad_pressed, sizeof(state->gamepad_pressed));
    yzero_memory(state->gamepad_released, sizeof(state->gamepad_released));
    state->actions_held = state->actions_held_pending;
    state->actions_held_pending = false;
    yzero_memory(state->key_edges, sizeof(state->key_edges));
    yzero_memory(state->button_edges, sizeof(state->button_edges));
    state->mouse_wheel = (Vector2){0};
    yzero_memory(state->mouse_wheel_steps, sizeof(state->mouse_wheel_steps));
    state->mouse_motion = (Vector2){0};
    state->pinch = (INPUT_TOUCHPAD_PINCH){.active = state->pinch.active};
    state->pen_sample_this_frame = false;
    state->mouse_sample_count = 0;
}

static void record_tick(f32 delta_time);

static void state_update(const struct FRAME_DATA* p_frame_data) {
    INPUT_STATE* state_ptr = state_get();

    // Handle hold bindings.
    for (u32 k = 0; k < KEYS_MAX_KEYS && !state_ptr->keymaps_suspended; ++k) {
        E_KEYS key = (E_KEYS)k;
        if (input_is_key_pressed(key) && input_was_key_pressed(key)) bindings_run(state_ptr, key, KEYMAP_BIND_TYPE_HOLD);
    }

    // Copy current states to previous states.
    state_commit(state_ptr);
    ++state_ptr->tick;
    record_tick(p_frame_data ? p_frame_data->delta_time : 0.0f);
}

void input_update(const struct FRAME_DATA* p_frame_data) {
    INPUT_STATE* state = state_get();
    if (!state) return;
    state_update(p_frame_data);
    if (state != default_state) return;
    // A binding can open and close windows: those are added in front, and only marked.
    for (INPUT_STATE* window = window_states; window; window = window->next_window) {
        if (window->window_closed) continue;
        input_state_set_current(window);
        state_update(p_frame_data);
    }
    input_state_set_current(0);
}

// Whether the key has a hold binding that would run. True in out_stop when no keymap below counts. As in stack_bindings_run.
static b8 stack_has_hold(const STACK* stack, b8 shared_only, E_KEYS key, b8* out_stop) {
    const KEYMAP* maps = (const KEYMAP*)stack->memory;
    for (i32 m = (i32)stack->element_count - 1; m >= 0 && !*out_stop; --m) {
        if (shared_only && !maps[m].in_all_windows) continue;
        for (const KEYMAP_BINDING* binding = maps[m].entries[key].bindings; binding; binding = binding->next) {
            if (binding->type == KEYMAP_BIND_TYPE_UNSET) {
                *out_stop = true;
                return false;
            }
            if (binding->type == KEYMAP_BIND_TYPE_HOLD && binding->callback && check_modifiers(binding->modifiers)) return true;
        }
        *out_stop = maps[m].overrides_all;
    }
    return false;
}

static b8 key_has_hold_binding(E_KEYS key) {
    const INPUT_STATE* state_ptr = state_get();
    b8 stop = false;
    if (stack_has_hold(&state_ptr->keymap_stack, false, key, &stop)) return true;
    return !stop && state_ptr->window.generation && default_state && stack_has_hold(&default_state->keymap_stack, true, key, &stop);
}

// Changed since the last frame, or a stick or trigger is held. Worn sticks never rest quite at 0.
static b8 gamepad_in_use(const GAMEPAD_STATE* current, const GAMEPAD_STATE* previous) {
    if (current->connected != previous->connected || current->buttons != previous->buttons) return true;
    for (u32 axis = 0; axis < GAMEPAD_AXIS_COUNT; ++axis) {
        f32 value = current->axes[axis];
        f32 change = value - previous->axes[axis];
        if (value > 0.2f || value < -0.2f || change > 0.05f || change < -0.05f) return true;
    }
    return false;
}

void input_actions_held_set(void) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->actions_held_pending = true;
}

static b8 state_needs_frame(void) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr->xr_current.active || state_ptr->replaying || state_ptr->actions_held || state_ptr->touch_current.count) return true;
    if (state_ptr->mouse_locked && (state_ptr->mouse_motion.x != 0.0f || state_ptr->mouse_motion.y != 0.0f)) return true;
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (gamepad_in_use(&state_ptr->gamepads_current[i], &state_ptr->gamepads_previous[i])) return true;
    }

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

b8 input_needs_frame(void) {
    INPUT_STATE* state = state_get();
    if (!state) return false;
    b8 needs_frame = state_needs_frame();
    if (state != default_state) return needs_frame;
    for (INPUT_STATE* window = window_states; window && !needs_frame; window = window->next_window) {
        if (window->window_closed) continue;
        input_state_set_current(window);
        needs_frame = state_needs_frame();
    }
    input_state_set_current(0);
    return needs_frame;
}

void input_process_cancelled(void) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    if (state_ptr->recording) input_stream_write_u8(&state_ptr->record, INPUT_RECORD_CANCELLED);
    state_ptr->cancelled = true;
    state_event_fire(state_ptr, EVENT_CODE_INPUT_CANCELLED, (EVENT_CONTEXT){0});
}

static void held_release(void) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    input_process_cancelled();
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
    const f32 at_rest[GAMEPAD_AXIS_COUNT] = {0};
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        input_process_gamepad(i, 0, at_rest);
    }
    input_process_touchpad_pinch_ended(true);
}

void input_process_focus_lost(void) {
    held_release();
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->unfocused = true;
}

void input_process_focus_gained(void) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr) state_ptr->unfocused = false;
}

b8 input_has_focus(void) {
    const INPUT_STATE* state_ptr = state_get();
    return state_ptr && !state_ptr->unfocused;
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
    INPUT_STATE* state_ptr = state_for_input();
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
        if (state_ptr->recording) record_key(&state_ptr->record, key, pressed);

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
        state_event_fire(state_ptr, pressed ? EVENT_CODE_KEY_PRESSED : EVENT_CODE_KEY_RELEASED, context);
    }
}

// Runs a key's bindings of one type, top of the stack down. True when no keymap below may run.
static b8 stack_bindings_run(STACK* stack, b8 shared_only, E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type) {
    for (i32 m = (i32)stack->element_count - 1; m >= 0; --m) {
        if ((u32)m >= stack->element_count) continue;  // a callback has popped it
        const KEYMAP* map = (const KEYMAP*)stack->memory + m;
        if (shared_only && !map->in_all_windows) continue;
        // Callbacks can push keymaps, which moves them.
        const b8 overrides_all = map->overrides_all;
        const KEYMAP_BINDING* binding = map->entries[key].bindings;
        while (binding) {
            // If an unset is detected, stop processing.
            if (binding->type == KEYMAP_BIND_TYPE_UNSET) return true;
            if (binding->type == type && binding->callback && check_modifiers(binding->modifiers)) {
                binding->callback(key, binding->type, binding->modifiers, binding->user_data);
            }
            binding = binding->next;
        }
        if (overrides_all) return true;
    }
    return false;
}

static void bindings_run(INPUT_STATE* state, E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type) {
    if (stack_bindings_run(&state->keymap_stack, false, key, type)) return;
    if (state->window.generation && default_state) stack_bindings_run(&default_state->keymap_stack, true, key, type);
}

static void keymaps_run(E_KEYS key, b8 pressed) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr->keymaps_suspended || state_ptr->silent) return;
    bindings_run(state_ptr, key, pressed ? KEYMAP_BIND_TYPE_PRESS : KEYMAP_BIND_TYPE_RELEASE);
}

// The oldest makes room: a stroke's end matters more than its start.
static void pen_sample_push(INPUT_STATE* state, const INPUT_PEN_SAMPLE* sample) {
    if (state->pen_sample_count == INPUT_MAX_PEN_SAMPLES) {
        memmove(state->pen_samples, state->pen_samples + 1, sizeof(INPUT_PEN_SAMPLE) * (INPUT_MAX_PEN_SAMPLES - 1));
        state->pen_sample_count--;
    }
    state->pen_samples[state->pen_sample_count++] = *sample;
}

void input_process_button(E_BUTTONS button, b8 pressed) {
    INPUT_STATE* state_ptr = state_for_input();
    // PRINT_DEBUG("Button %i is pressed", button);
    if (!state_ptr || (u32)button >= BUTTON_MAX_BUTTONS) return;
    // If the state changed, fire an event.
    if (state_ptr->mouse_current.buttons[button] != pressed) {
        state_ptr->mouse_current.buttons[button] = pressed;
        state_ptr->button_edges[button] |= pressed ? INPUT_EDGE_PRESSED : INPUT_EDGE_RELEASED;
        f64 time = state_time(state_ptr);
        if (state_ptr->recording) record_button(&state_ptr->record, button, pressed, time);
        if (button == BUTTON_LEFT && !state_ptr->pen_sample_this_frame) {
            INPUT_PEN_SAMPLE sample = {0};
            sample.position = (Vector2){{{(f32)state_ptr->mouse_current.x, (f32)state_ptr->mouse_current.y}}};
            sample.pressure = pressed ? 1.0f : 0.0f;
            sample.timestamp = time;
            sample.is_down = pressed;
            pen_sample_push(state_ptr, &sample);
            if (state_ptr->mouse_sample_count < INPUT_MAX_PEN_SAMPLES) state_ptr->mouse_sample_count++;
        }
        // Fire the event.
        EVENT_CONTEXT context;
        context.data.u16[0] = button;
        state_event_fire(state_ptr, pressed ? EVENT_CODE_BUTTON_PRESSED : EVENT_CODE_BUTTON_RELEASED, context);
    }
}

void input_process_mouse_move(i16 x, i16 y) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    // Picture tests move the pointer themselves. Someone who uses the computer meanwhile would spoil them.
    if (engine_pictures_get()) return;
    // Only process if actually different. Back from another window, it is, also at the same place.
    if (state_ptr->mouse_current.x != x || state_ptr->mouse_current.y != y || (mouse_state != state_ptr && window_states)) {
        mouse_state = state_ptr;
        // NOTE: Enable this if debugging.
        // PRINT_DEBUG("Mouse pos: %i, %i!", x, y);

        // Update internal state.
        state_ptr->mouse_motion.x += (f32)(x - state_ptr->mouse_current.x);
        state_ptr->mouse_motion.y += (f32)(y - state_ptr->mouse_current.y);
        state_ptr->mouse_current.x = x;
        state_ptr->mouse_current.y = y;
        f64 time = state_time(state_ptr);
        if (state_ptr->recording) record_mouse_move(&state_ptr->record, x, y, time);

        if (state_ptr->mouse_current.buttons[BUTTON_LEFT] && !state_ptr->pen_sample_this_frame) {
            INPUT_PEN_SAMPLE sample = {0};
            sample.position = (Vector2){{{(f32)x, (f32)y}}};
            sample.pressure = 1.0f;
            sample.timestamp = time;
            sample.is_down = true;
            pen_sample_push(state_ptr, &sample);
            if (state_ptr->mouse_sample_count < INPUT_MAX_PEN_SAMPLES) state_ptr->mouse_sample_count++;
        }

        // Fire the event.
        EVENT_CONTEXT context;
        context.data.i16[0] = x;
        context.data.i16[1] = y;
        state_event_fire(state_ptr, EVENT_CODE_MOUSE_MOVED, context);
    }
}

// Damaged recordings can hold any value, and none of these must reach a conversion to an integer.
static f32 amount_clean(f32 amount) {
    const f32 most = 10000.0f;
    if (amount != amount) return 0.0f;  // not a number
    return amount > most ? most : amount < -most ? -most : amount;
}

void input_process_mouse_motion(f32 x, f32 y) {
    INPUT_STATE* state_ptr = state_for_input();
    x = amount_clean(x);
    y = amount_clean(y);
    if (!state_ptr || (x == 0.0f && y == 0.0f)) return;
    if (state_ptr->recording) {
        const f32 motion[2] = {x, y};
        input_stream_write_u8(&state_ptr->record, INPUT_RECORD_MOUSE_MOTION);
        input_stream_write(&state_ptr->record, motion, sizeof(motion));
    }
    state_ptr->mouse_motion.x += x;
    state_ptr->mouse_motion.y += y;
}

void input_process_mouse_locked(b8 locked) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || state_ptr->mouse_locked == locked) return;
    if (state_ptr->recording) record_mouse_locked(&state_ptr->record, locked);
    state_ptr->mouse_locked = locked;
}

void input_mouse_lock_update(void) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr != default_state) return;
    // Not during a replay: the user's mouse isn't what moves then.
    b8 locked = platform_mouse_lock(state_ptr->mouse_lock_wanted && !state_ptr->unfocused && !state_ptr->replaying);
    input_process_mouse_locked(locked);
}

void input_mouse_lock(b8 lock) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr->mouse_lock_wanted == lock) return;
    state_ptr->mouse_lock_wanted = lock;
    input_mouse_lock_update();
}

void input_process_pen_sample(const INPUT_PEN_SAMPLE* sample) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || !sample) return;
    state_ptr->pen_sample_count -= state_ptr->mouse_sample_count;
    if (state_ptr->recording) {
        const f32 values[5] = {sample->position.x, sample->position.y, sample->pressure, sample->tilt.x, sample->tilt.y};
        input_stream_write_u8(&state_ptr->record, INPUT_RECORD_PEN);
        input_stream_write(&state_ptr->record, values, sizeof(values));
        input_stream_write(&state_ptr->record, &sample->timestamp, sizeof(f64));
        input_stream_write_u8(&state_ptr->record, (sample->is_down ? 1 : 0) | (sample->is_pen ? 2 : 0) | (sample->is_eraser ? 4 : 0));
    }
    state_ptr->mouse_sample_count = 0;
    state_ptr->pen_sample_this_frame = true;
    pen_sample_push(state_ptr, sample);
}

u32 input_pen_samples_get(INPUT_PEN_SAMPLE* out_samples, u32 max_count) {
    INPUT_STATE* state_ptr = state_get();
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

// Adds to the scrolling that isn't a whole step yet, and takes the whole steps out.
static i32 wheel_steps_take(f32* rest, f32 amount) {
    if (*rest * amount < 0.0f) *rest = 0.0f;  // turned around
    *rest += amount;
    // Fractions such as 0.1 don't add up to exactly 1.
    i32 steps = (i32)(*rest + (*rest < 0.0f ? -0.001f : 0.001f));
    *rest -= (f32)steps;
    return steps;
}

static void record_mouse_scroll(INPUT_WRITER* writer, f32 x, f32 y) {
    const f32 scroll[2] = {x, y};
    input_stream_write_u8(writer, INPUT_RECORD_MOUSE_SCROLL);
    input_stream_write(writer, scroll, sizeof(scroll));
}

void input_process_mouse_wheel(f32 x, f32 y) {
    INPUT_STATE* state_ptr = state_for_input();
    x = amount_clean(x);
    y = amount_clean(y);
    if (!state_ptr || (x == 0.0f && y == 0.0f)) return;
    if (state_ptr->recording) record_mouse_scroll(&state_ptr->record, x, y);
    state_ptr->mouse_wheel.x += x;
    state_ptr->mouse_wheel.y += y;
    const i32 steps_x = wheel_steps_take(&state_ptr->mouse_wheel_rest.x, x);
    const i32 steps_y = wheel_steps_take(&state_ptr->mouse_wheel_rest.y, y);
    state_ptr->mouse_wheel_steps[0] += steps_x;
    state_ptr->mouse_wheel_steps[1] += steps_y;

    // Fire the event.
    EVENT_CONTEXT context = {0};
    context.data.i8[0] = (i8)(steps_y > 127 ? 127 : steps_y < -127 ? -127 : steps_y);
    context.data.f32[1] = x;
    context.data.f32[2] = y;
    state_event_fire(state_ptr, EVENT_CODE_MOUSE_WHEEL, context);
}

//START Touchpad pinch
static void pinch_send(INPUT_STATE* state, INPUT_PINCH_RECORD type, Vector2 pan, f32 scale, f32 rotation) {
    const f32 values[4] = {pan.x, pan.y, scale, rotation};
    if (state->recording) {
        input_stream_write_u8(&state->record, INPUT_RECORD_TOUCHPAD_PINCH);
        input_stream_write_u8(&state->record, (u8)type);
        input_stream_write(&state->record, values, sizeof(values));
    }
    EVENT_CONTEXT context = {0};
    ycopy_memory(context.data.f32, values, sizeof(values));
    state_event_fire(state, EVENT_CODE_TOUCHPAD_PINCH, context);
}

void input_process_touchpad_pinch_began(void) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || state_ptr->pinch.active) return;
    state_ptr->pinch.active = true;
    state_ptr->pinch.began = true;
    pinch_send(state_ptr, INPUT_PINCH_RECORD_BEGAN, (Vector2){0}, 1.0f, 0.0f);
}

// Also keeps damaged recordings from giving a size of 0 or infinity.
static f32 pinch_scale_clean(f32 scale) {
    if (!(scale > 0.0f)) return 1.0f;
    return YCLAMP(scale, 0.01f, 100.0f);
}

void input_process_touchpad_pinch_moved(f32 pan_x, f32 pan_y, f32 scale, f32 rotation) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || !state_ptr->pinch.active) return;
    const Vector2 pan = {{{amount_clean(pan_x), amount_clean(pan_y)}}};
    scale = pinch_scale_clean(scale);
    rotation = amount_clean(rotation);
    if (pan.x == 0.0f && pan.y == 0.0f && scale == 1.0f && rotation == 0.0f) return;
    INPUT_TOUCHPAD_PINCH* pinch = &state_ptr->pinch;
    pinch->pan.x += pan.x;
    pinch->pan.y += pan.y;
    pinch->scale = pinch_scale_clean((pinch->scale > 0.0f ? pinch->scale : 1.0f) * scale);
    pinch->rotation += rotation;
    pinch_send(state_ptr, INPUT_PINCH_RECORD_MOVED, pan, scale, rotation);
}

void input_process_touchpad_pinch_ended(b8 cancelled) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || !state_ptr->pinch.active) return;
    state_ptr->pinch.active = false;
    state_ptr->pinch.ended = true;
    state_ptr->pinch.cancelled = cancelled;
    pinch_send(state_ptr, cancelled ? INPUT_PINCH_RECORD_CANCELLED : INPUT_PINCH_RECORD_ENDED, (Vector2){0}, 1.0f, 0.0f);
}

b8 input_get_touchpad_pinch(INPUT_TOUCHPAD_PINCH* out_pinch) {
    INPUT_STATE* state_ptr = state_get();
    INPUT_TOUCHPAD_PINCH pinch = state_ptr ? state_ptr->pinch : (INPUT_TOUCHPAD_PINCH){0};
    if (pinch.scale == 0.0f) pinch.scale = 1.0f;
    if (out_pinch) *out_pinch = pinch;
    return pinch.active || pinch.ended;
}
//END Touchpad pinch

static i32 touch_index_get(const TOUCH_STATE* touch_state, u32 id) {
    for (u32 i = 0; i < touch_state->count; ++i) {
        if (touch_state->touches[i].id == id) {
            return (i32)i;
        }
    }
    return -1;
}

static void touch_event_fire(u16 code, u32 id, i16 x, i16 y) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr->recording) {
        E_INPUT_RECORD type = code == EVENT_CODE_TOUCH_PRESSED ? INPUT_RECORD_TOUCH_PRESSED
                              : code == EVENT_CODE_TOUCH_MOVED ? INPUT_RECORD_TOUCH_MOVED
                                                               : INPUT_RECORD_TOUCH_RELEASED;
        record_touch(&state_ptr->record, type, id, x, y);
    }
    if (code != EVENT_CODE_TOUCH_MOVED && state_ptr->touch_change_count < INPUT_MAX_TOUCH_CHANGES) {
        const b8 pressed = code == EVENT_CODE_TOUCH_PRESSED;
        state_ptr->touch_changes[state_ptr->touch_change_count++] = (INPUT_TOUCH_CHANGE){id, x, y, pressed, !pressed && state_ptr->cancelled};
    }
    EVENT_CONTEXT context = {0};
    context.data.i16[0] = x;
    context.data.i16[1] = y;
    context.data.u32[1] = id;
    state_event_fire(state_ptr, code, context);
}

void input_process_touch_pressed(u32 id, i16 x, i16 y) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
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
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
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
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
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
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    // Turning it off clears everything, even when it was off already.
    if (state_ptr->recording && (!active || !state_ptr->xr_current.active)) record_xr_active(&state_ptr->record, active);
    state_ptr->xr_current.active = active;
    if (!active) {
        // Nothing is tracked without a running session.
        yzero_memory(&state_ptr->xr_current, sizeof(XR_STATE));
    }
}

void input_process_xr_head(b8 tracked, Vector3 position, Quaternion orientation) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr) return;
    if (state_ptr->recording) record_xr_head(&state_ptr->record, tracked, position, orientation);
    state_ptr->xr_current.head_tracked = tracked;
    if (tracked) {
        state_ptr->xr_current.head_position = position;
        state_ptr->xr_current.head_orientation = orientation;
    }
}

void input_process_xr_controller(E_XR_HAND hand, const INPUT_XR_CONTROLLER* controller) {
    INPUT_STATE* state_ptr = state_for_input();
    if (state_ptr && hand < XR_HAND_COUNT) {
        if (state_ptr->recording) record_xr_controller(&state_ptr->record, hand, controller);
        state_ptr->xr_current.controllers[hand] = *controller;
    }
}

void input_process_xr_hand(E_XR_HAND hand, const INPUT_XR_HAND* tracked) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || hand >= XR_HAND_COUNT) return;
    INPUT_XR_HAND* current = &state_ptr->xr_current.hands[hand];
    if (!tracked->active && !current->active) return;
    if (tracked->active) *current = *tracked;
    else yzero_memory(current, sizeof(INPUT_XR_HAND));
    if (state_ptr->recording) record_xr_hand(&state_ptr->record, hand, current);
}

//START Gamepads
static void gamepad_event_fire(u16 code, u32 index) {
    INPUT_STATE* state_ptr = state_get();
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = index;
    state_event_fire(state_ptr, code, context);
}

void input_process_gamepad_connected(u32 index, const INPUT_GAMEPAD_INFO* info) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || index >= INPUT_MAX_GAMEPADS || !info) return;
    const INPUT_GAMEPAD_INFO* old = &state_ptr->gamepad_infos[index];
    if (state_ptr->gamepads_current[index].connected) {
        if (old->vendor == info->vendor && old->product == info->product) return;
        input_process_gamepad_disconnected(index);
    }
    state_ptr->gamepad_infos[index] = *info;
    state_ptr->gamepads_current[index].connected = true;
    if (state_ptr->recording) record_gamepad_connected(&state_ptr->record, index, info);
    gamepad_event_fire(EVENT_CODE_GAMEPAD_CONNECTED, index);
}

void input_process_gamepad_disconnected(u32 index) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || index >= INPUT_MAX_GAMEPADS || !state_ptr->gamepads_current[index].connected) return;
    const f32 at_rest[GAMEPAD_AXIS_COUNT] = {0};
    input_process_gamepad(index, 0, at_rest);
    state_ptr->gamepads_current[index].connected = false;
    if (state_ptr->recording) {
        input_stream_write_u8(&state_ptr->record, INPUT_RECORD_GAMEPAD_DISCONNECTED);
        input_stream_write_u8(&state_ptr->record, (u8)index);
    }
    gamepad_event_fire(EVENT_CODE_GAMEPAD_DISCONNECTED, index);
}

void input_process_gamepad(u32 index, u32 buttons, const f32* axes) {
    INPUT_STATE* state_ptr = state_for_input();
    if (!state_ptr || index >= INPUT_MAX_GAMEPADS || !axes) return;
    GAMEPAD_STATE* gamepad = &state_ptr->gamepads_current[index];
    if (!gamepad->connected) return;

    f32 values[GAMEPAD_AXIS_COUNT] = {0};
    // Recorded input went through this already.
    const b8 ignored = state_ptr->unfocused && !state_ptr->feeding;
    buttons = ignored ? 0 : buttons & ((1u << GAMEPAD_BUTTON_COUNT) - 1);
    b8 moved = false;
    for (u32 axis = 0; axis < GAMEPAD_AXIS_COUNT; ++axis) {
        if (!ignored) values[axis] = axes[axis];
        if (values[axis] != gamepad->axes[axis]) moved = true;
    }
    const u32 changed = buttons ^ gamepad->buttons;
    if (!changed && !moved) return;

    if (state_ptr->recording) record_gamepad(&state_ptr->record, index, buttons, values);
    gamepad->buttons = buttons;
    ycopy_memory(gamepad->axes, values, sizeof(values));
    state_ptr->gamepad_pressed[index] |= changed & buttons;
    state_ptr->gamepad_released[index] |= changed & ~buttons;
    for (u32 button = 0; button < GAMEPAD_BUTTON_COUNT; ++button) {
        if (!((changed >> button) & 1)) continue;
        EVENT_CONTEXT context = {0};
        context.data.u16[0] = (u16)button;
        context.data.u16[1] = (u16)index;
        state_event_fire(state_ptr, ((buttons >> button) & 1) ? EVENT_CODE_GAMEPAD_BUTTON_PRESSED : EVENT_CODE_GAMEPAD_BUTTON_RELEASED, context);
    }
}

b8 input_gamepad_connected(u32 index) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && state_ptr->gamepads_current[index].connected;
}

b8 input_gamepad_info(u32 index, INPUT_GAMEPAD_INFO* out_info) {
    if (!out_info || !input_gamepad_connected(index)) return false;
    INPUT_STATE* state_ptr = state_get();
    *out_info = state_ptr->gamepad_infos[index];
    return true;
}

b8 input_is_gamepad_button_pressed(u32 index, E_GAMEPAD_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && button < GAMEPAD_BUTTON_COUNT && ((state_ptr->gamepads_current[index].buttons >> button) & 1);
}

b8 input_is_gamepad_button_just_pressed(u32 index, E_GAMEPAD_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && button < GAMEPAD_BUTTON_COUNT && ((state_ptr->gamepad_pressed[index] >> button) & 1);
}

b8 input_is_gamepad_button_just_released(u32 index, E_GAMEPAD_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && button < GAMEPAD_BUTTON_COUNT && ((state_ptr->gamepad_released[index] >> button) & 1);
}

f32 input_get_gamepad_axis(u32 index, E_GAMEPAD_AXES axis) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && axis < GAMEPAD_AXIS_COUNT ? state_ptr->gamepads_current[index].axes[axis] : 0.0f;
}

f32 input_get_previous_gamepad_axis(u32 index, E_GAMEPAD_AXES axis) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && index < INPUT_MAX_GAMEPADS && axis < GAMEPAD_AXIS_COUNT ? state_ptr->gamepads_previous[index].axes[axis] : 0.0f;
}

static f32 clamp_range(f32 value, f32 max) {
    return value > 0.0f ? (value < max ? value : max) : 0.0f;
}

b8 input_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr != default_state || !input_gamepad_connected(index)) return false;
    return platform_gamepad_rumble(index, clamp_range(low, 1.0f), clamp_range(high, 1.0f), clamp_range(seconds, 5.0f));
}
//END Gamepads

b8 input_haptic(E_INPUT_HAPTIC haptic) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr != default_state || (u32)haptic >= INPUT_HAPTIC_COUNT) return false;
    return platform_haptic(haptic);
}

b8 input_vibrate(f32 strength, f32 seconds) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr != default_state) return false;
    return platform_vibrate(clamp_range(strength, 1.0f), clamp_range(seconds, 5.0f));
}

//START Record and replay
// Ends the recorded tick, or begins a recording that was asked for during it.
static void record_tick(f32 delta_time) {
    INPUT_STATE* state_ptr = state_get();
    INPUT_WRITER* writer = &state_ptr->record;
    if (state_ptr->recording) {
        input_stream_write_u8(writer, INPUT_RECORD_TICK);
        input_stream_write(writer, &delta_time, sizeof(delta_time));
        state_ptr->record_tick_end = writer->size;
        state_ptr->record_tick_count++;
        return;
    }
    if (!state_ptr->record_pending) return;

    // What is held now.
    state_ptr->record_pending = false;
    state_ptr->recording = true;
    state_ptr->record_first_tick = state_ptr->tick;
    f64 time = platform_get_absolute_time();
    record_mouse_move(writer, state_ptr->mouse_current.x, state_ptr->mouse_current.y, time);
    for (u32 key = 0; key < KEYS_MAX_KEYS; ++key) {
        if (state_ptr->keyboard_current.keys[key]) record_key(writer, (E_KEYS)key, true);
    }
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) {
        if (state_ptr->mouse_current.buttons[button]) record_button(writer, (E_BUTTONS)button, true, time);
    }
    for (u32 i = 0; i < state_ptr->touch_current.count; ++i) {
        const INPUT_TOUCH* touch = &state_ptr->touch_current.touches[i];
        record_touch(writer, INPUT_RECORD_TOUCH_PRESSED, touch->id, touch->x, touch->y);
    }
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        const GAMEPAD_STATE* gamepad = &state_ptr->gamepads_current[i];
        if (!gamepad->connected) continue;
        record_gamepad_connected(writer, i, &state_ptr->gamepad_infos[i]);
        record_gamepad(writer, i, gamepad->buttons, gamepad->axes);
    }
    if (state_ptr->mouse_locked) record_mouse_locked(writer, true);
    if (state_ptr->pinch.active) {
        const f32 values[4] = {0.0f, 0.0f, 1.0f, 0.0f};
        input_stream_write_u8(writer, INPUT_RECORD_TOUCHPAD_PINCH);
        input_stream_write_u8(writer, INPUT_PINCH_RECORD_BEGAN);
        input_stream_write(writer, values, sizeof(values));
    }
    if (state_ptr->composition_length) record_composition(writer, state_ptr);
    // Less than a step, so all it does is continue from here.
    record_mouse_scroll(writer, state_ptr->mouse_wheel_rest.x, state_ptr->mouse_wheel_rest.y);
    const XR_STATE* xr = &state_ptr->xr_current;
    if (xr->active) record_xr_active(writer, true);
    // Also without a session: input from code can set these alone.
    record_xr_head(writer, xr->head_tracked, xr->head_position, xr->head_orientation);
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) record_xr_controller(writer, (E_XR_HAND)hand, &xr->controllers[hand]);
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) record_xr_hand(writer, (E_XR_HAND)hand, &xr->hands[hand]);
    f32 none = 0.0f;
    input_stream_write_u8(writer, INPUT_RECORD_TICK);
    input_stream_write(writer, &none, sizeof(none));
    state_ptr->record_tick_end = writer->size;
}

b8 input_record_start(void) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || state_ptr->record_pending || state_ptr->recording || state_ptr->replaying) return false;
    state_ptr->record_pending = true;
    state_ptr->record_tick_end = 0;
    state_ptr->record_tick_count = 0;
    return true;
}

b8 input_record_active(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && (state_ptr->record_pending || state_ptr->recording);
}

b8 input_record_stop(INPUT_RECORDING* out_recording) {
    INPUT_STATE* state_ptr = state_get();
    if (out_recording) yzero_memory(out_recording, sizeof(INPUT_RECORDING));
    if (!input_record_active()) return false;
    if (out_recording && state_ptr->record.data) {
        out_recording->data = state_ptr->record.data;
        out_recording->size = state_ptr->record_tick_end;
        out_recording->tick_count = state_ptr->record_tick_count;
        out_recording->first_tick = state_ptr->record_first_tick;
    } else if (state_ptr->record.data) {
        yfree(state_ptr->record.data);
    }
    state_ptr->record = (INPUT_WRITER){0};
    state_ptr->record_pending = false;
    state_ptr->recording = false;
    return true;
}

// Releases everything held, touches and XR included. Only while input is accepted.
static void release_all(void) {
    INPUT_STATE* state_ptr = state_get();
    held_release();
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) input_process_gamepad_disconnected(i);
    while (state_ptr->touch_current.count) {
        INPUT_TOUCH touch = state_ptr->touch_current.touches[0];
        input_process_touch_released(touch.id, touch.x, touch.y);
    }
    input_process_xr_active(false);
    input_process_mouse_locked(false);
    input_process_composition(0, 0, 0, 0);
    state_ptr->mouse_wheel_rest = (Vector2){0};
}

// Applies recorded input up to the end of a tick. False at the end of the recording.
static b8 replay_feed(f32* out_delta_time) {
    INPUT_STATE* state_ptr = state_get();
    INPUT_READER* reader = &state_ptr->replay;
    while (reader->offset < reader->size && !reader->failed) {
        u8 type = input_stream_read_u8(reader);
        switch (type) {
            case INPUT_RECORD_TICK: {
                input_stream_read(reader, out_delta_time, sizeof(f32));
                return !reader->failed;
            }
            case INPUT_RECORD_KEY: {
                u16 key;
                input_stream_read(reader, &key, sizeof(key));
                b8 pressed = input_stream_read_u8(reader) != 0;
                if (!reader->failed) input_process_key((E_KEYS)key, pressed);
            } break;
            case INPUT_RECORD_KEY_REPEAT: {
                u16 key;
                u32 codepoint;
                input_stream_read(reader, &key, sizeof(key));
                input_stream_read(reader, &codepoint, sizeof(codepoint));
                if (!reader->failed && key < KEYS_MAX_KEYS) repeat_fire((E_KEYS)key, codepoint);
            } break;
            case INPUT_RECORD_CHAR: {
                u32 codepoint;
                input_stream_read(reader, &codepoint, sizeof(codepoint));
                if (!reader->failed) input_process_char(codepoint);
            } break;
            case INPUT_RECORD_BUTTON: {
                u8 button = input_stream_read_u8(reader);
                b8 pressed = input_stream_read_u8(reader) != 0;
                input_stream_read(reader, &state_ptr->replay_time, sizeof(f64));
                if (!reader->failed) input_process_button((E_BUTTONS)button, pressed);
            } break;
            case INPUT_RECORD_MOUSE_MOVE: {
                i16 position[2];
                input_stream_read(reader, position, sizeof(position));
                input_stream_read(reader, &state_ptr->replay_time, sizeof(f64));
                if (!reader->failed) input_process_mouse_move(position[0], position[1]);
            } break;
            case INPUT_RECORD_MOUSE_WHEEL: {
                i8 delta;
                input_stream_read(reader, &delta, sizeof(delta));
                if (!reader->failed) input_process_mouse_wheel(0.0f, (f32)delta);
            } break;
            case INPUT_RECORD_MOUSE_SCROLL: {
                f32 scroll[2];
                input_stream_read(reader, scroll, sizeof(scroll));
                if (!reader->failed) input_process_mouse_wheel(scroll[0], scroll[1]);
            } break;
            case INPUT_RECORD_MOUSE_MOTION: {
                f32 motion[2];
                input_stream_read(reader, motion, sizeof(motion));
                if (!reader->failed) input_process_mouse_motion(motion[0], motion[1]);
            } break;
            case INPUT_RECORD_MOUSE_LOCKED: {
                b8 locked = input_stream_read_u8(reader) != 0;
                if (!reader->failed) input_process_mouse_locked(locked);
            } break;
            case INPUT_RECORD_PEN: {
                f32 values[5];
                INPUT_PEN_SAMPLE sample = {0};
                input_stream_read(reader, values, sizeof(values));
                input_stream_read(reader, &sample.timestamp, sizeof(f64));
                u8 flags = input_stream_read_u8(reader);
                sample.position = (Vector2){{{values[0], values[1]}}};
                sample.pressure = values[2];
                sample.tilt = (Vector2){{{values[3], values[4]}}};
                sample.is_down = (flags & 1) != 0;
                sample.is_pen = (flags & 2) != 0;
                sample.is_eraser = (flags & 4) != 0;
                if (!reader->failed) input_process_pen_sample(&sample);
            } break;
            case INPUT_RECORD_TOUCH_PRESSED:
            case INPUT_RECORD_TOUCH_MOVED:
            case INPUT_RECORD_TOUCH_RELEASED: {
                u32 id;
                i16 position[2];
                input_stream_read(reader, &id, sizeof(id));
                input_stream_read(reader, position, sizeof(position));
                if (reader->failed) break;
                if (type == INPUT_RECORD_TOUCH_PRESSED) input_process_touch_pressed(id, position[0], position[1]);
                else if (type == INPUT_RECORD_TOUCH_MOVED) input_process_touch_moved(id, position[0], position[1]);
                else input_process_touch_released(id, position[0], position[1]);
            } break;
            case INPUT_RECORD_XR_ACTIVE: {
                b8 active = input_stream_read_u8(reader) != 0;
                if (!reader->failed) input_process_xr_active(active);
            } break;
            case INPUT_RECORD_XR_HEAD: {
                f32 v[7];
                b8 tracked = input_stream_read_u8(reader) != 0;
                input_stream_read(reader, v, sizeof(v));
                if (!reader->failed) input_process_xr_head(tracked, (Vector3){{{v[0], v[1], v[2]}}}, (Quaternion){{{v[3], v[4], v[5], v[6]}}});
            } break;
            case INPUT_RECORD_XR_CONTROLLER: {
                f32 v[11];
                u8 hand = input_stream_read_u8(reader);
                u8 flags = input_stream_read_u8(reader);
                input_stream_read(reader, v, sizeof(v));
                INPUT_XR_CONTROLLER controller = {0};
                controller.active = (flags & 1) != 0;
                controller.primary_button = (flags & 2) != 0;
                controller.secondary_button = (flags & 4) != 0;
                controller.thumbstick_click = (flags & 8) != 0;
                controller.menu_button = (flags & 16) != 0;
                controller.position = (Vector3){{{v[0], v[1], v[2]}}};
                controller.orientation = (Quaternion){{{v[3], v[4], v[5], v[6]}}};
                controller.thumbstick = (Vector2){{{v[7], v[8]}}};
                controller.trigger = v[9];
                controller.grip = v[10];
                controller.aim_active = (flags & 32) != 0;
                if (controller.aim_active) {
                    f32 aim[7];
                    input_stream_read(reader, aim, sizeof(aim));
                    controller.aim_position = (Vector3){{{aim[0], aim[1], aim[2]}}};
                    controller.aim_orientation = (Quaternion){{{aim[3], aim[4], aim[5], aim[6]}}};
                }
                if (!reader->failed) input_process_xr_controller((E_XR_HAND)hand, &controller);
            } break;
            case INPUT_RECORD_XR_HAND: replay_xr_hand(reader); break;
            case INPUT_RECORD_GAMEPAD_CONNECTED: {
                INPUT_GAMEPAD_INFO info = {0};
                u16 ids[2];
                u8 index = input_stream_read_u8(reader);
                input_stream_read(reader, ids, sizeof(ids));
                info.vendor = ids[0];
                info.product = ids[1];
                if (!reader->failed) input_process_gamepad_connected(index, &info);
            } break;
            case INPUT_RECORD_GAMEPAD_DISCONNECTED: {
                u8 index = input_stream_read_u8(reader);
                if (!reader->failed) input_process_gamepad_disconnected(index);
            } break;
            case INPUT_RECORD_GAMEPAD: {
                u32 buttons;
                f32 axes[GAMEPAD_AXIS_COUNT];
                u8 index = input_stream_read_u8(reader);
                input_stream_read(reader, &buttons, sizeof(buttons));
                input_stream_read(reader, axes, sizeof(axes));
                if (!reader->failed) input_process_gamepad(index, buttons, axes);
            } break;
            case INPUT_RECORD_COMPOSITION: {
                char text[INPUT_MAX_COMPOSITION];
                u32 length, cursor[2];
                input_stream_read(reader, &length, sizeof(length));
                input_stream_read(reader, cursor, sizeof(cursor));
                if (length > sizeof(text)) reader->failed = true;
                else input_stream_read(reader, text, length);
                if (!reader->failed) input_process_composition(text, length, cursor[0], cursor[1]);
            } break;
            case INPUT_RECORD_TOUCHPAD_PINCH: {
                f32 values[4];
                const u8 pinch = input_stream_read_u8(reader);
                input_stream_read(reader, values, sizeof(values));
                if (reader->failed) break;
                if (pinch == INPUT_PINCH_RECORD_BEGAN) input_process_touchpad_pinch_began();
                else if (pinch == INPUT_PINCH_RECORD_MOVED) input_process_touchpad_pinch_moved(values[0], values[1], values[2], values[3]);
                else input_process_touchpad_pinch_ended(pinch == INPUT_PINCH_RECORD_CANCELLED);
            } break;
            case INPUT_RECORD_CANCELLED:
                input_process_cancelled();
                break;
            default:
                PRINT_ERROR("Input replay: unknown record %u, stopping.", type);
                return false;
        }
    }
    if (reader->failed) PRINT_ERROR("Input replay: the recording is cut off, stopping.");
    return false;
}

b8 input_replay_start(const INPUT_RECORDING* recording) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || !recording || !recording->data || !recording->size) return false;
    if (state_ptr->replaying || input_record_active()) return false;
    release_all();
    state_ptr->replaying = true;
    state_ptr->replay_started = false;
    state_ptr->replay = (INPUT_READER){.data = recording->data, .size = recording->size};
    return true;
}

b8 input_replay_active(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && state_ptr->replaying;
}

void input_replay_stop(void) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || !state_ptr->replaying) return;
    state_ptr->replaying = false;
    state_ptr->feeding = false;
    state_ptr->silent = false;
    state_ptr->replay = (INPUT_READER){0};
    release_all();
}

static void state_frame_begin(FRAME_DATA* p_frame_data) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr->replaying) {
        repeat_update();
        return;
    }

    f32 delta_time = 0.0f;
    b8 more = true;
    state_ptr->feeding = true;
    if (!state_ptr->replay_started) {
        // What was held when the recording began: held here too, but not as new presses.
        state_ptr->replay_started = true;
        state_ptr->silent = true;
        more = replay_feed(&delta_time);
        state_ptr->silent = false;
        state_commit(state_ptr);
        state_ptr->pen_sample_count = 0;
    }
    more = more && replay_feed(&delta_time);
    state_ptr->feeding = false;
    if (!more) {
        input_replay_stop();
        return;
    }
    if (p_frame_data) p_frame_data->delta_time = delta_time;
}

void input_frame_begin(FRAME_DATA* p_frame_data) {
    INPUT_STATE* state = state_get();
    if (!state) return;
    if (state == default_state) {
        window_states_free(false);
        for (INPUT_STATE* window = window_states; window; window = window->next_window) {
            if (window->window_closed) continue;
            input_state_set_current(window);
            state_frame_begin(0);
        }
        input_state_set_current(0);
    }
    state_frame_begin(p_frame_data);
}
//END Record and replay

b8 input_xr_active(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && state_ptr->xr_current.active;
}

b8 input_get_xr_head(Vector3* out_position, Quaternion* out_orientation) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || !state_ptr->xr_current.head_tracked) {
        return false;
    }
    *out_position = state_ptr->xr_current.head_position;
    *out_orientation = state_ptr->xr_current.head_orientation;
    return true;
}

void input_get_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    INPUT_STATE* state_ptr = state_get();
    yzero_memory(out_controller, sizeof(INPUT_XR_CONTROLLER));
    if (state_ptr && hand < XR_HAND_COUNT) {
        *out_controller = state_ptr->xr_current.controllers[hand];
    }
}

void input_get_previous_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    INPUT_STATE* state_ptr = state_get();
    yzero_memory(out_controller, sizeof(INPUT_XR_CONTROLLER));
    if (state_ptr && hand < XR_HAND_COUNT) {
        *out_controller = state_ptr->xr_previous.controllers[hand];
    }
}

b8 input_get_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand) {
    INPUT_STATE* state_ptr = state_get();
    yzero_memory(out_hand, sizeof(INPUT_XR_HAND));
    if (state_ptr && hand < XR_HAND_COUNT) *out_hand = state_ptr->xr_current.hands[hand];
    return out_hand->active;
}

b8 input_get_previous_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand) {
    INPUT_STATE* state_ptr = state_get();
    yzero_memory(out_hand, sizeof(INPUT_XR_HAND));
    if (state_ptr && hand < XR_HAND_COUNT) *out_hand = state_ptr->xr_previous.hands[hand];
    return out_hand->active;
}

u32 input_get_touch_count(void) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return 0;
    }
    return state_ptr->touch_current.count;
}

b8 input_get_touch(u32 index, INPUT_TOUCH* out_touch) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || index >= state_ptr->touch_current.count) {
        return false;
    }
    *out_touch = state_ptr->touch_current.touches[index];
    return true;
}

b8 input_get_previous_touch(u32 id, INPUT_TOUCH* out_touch) {
    INPUT_STATE* state_ptr = state_get();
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

b8 input_get_touch_change(u32 index, INPUT_TOUCH_CHANGE* out_change) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr || !out_change || index >= state_ptr->touch_change_count) return false;
    *out_change = state_ptr->touch_changes[index];
    return true;
}

b8 input_is_key_just_pressed(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return (state_ptr->key_edges[(u8)key] & INPUT_EDGE_PRESSED) != 0;
}

b8 input_is_key_just_released(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return (state_ptr->key_edges[(u8)key] & INPUT_EDGE_RELEASED) != 0;
}

b8 input_is_key_pressed(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return state_ptr->keyboard_current.keys[key] == true;
}

b8 input_is_key_released(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return true;
    }
    return state_ptr->keyboard_current.keys[key] == false;
}

b8 input_was_key_pressed(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return state_ptr->keyboard_previous.keys[key] == true;
}

b8 input_was_key_released(E_KEYS key) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return true;
    }
    return state_ptr->keyboard_previous.keys[key] == false;
}

// mouse input

b8 input_is_button_just_pressed(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return button < BUTTON_MAX_BUTTONS && (state_ptr->button_edges[button] & INPUT_EDGE_PRESSED) != 0;
}

b8 input_is_button_just_released(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return button < BUTTON_MAX_BUTTONS && (state_ptr->button_edges[button] & INPUT_EDGE_RELEASED) != 0;
}

b8 input_is_button_pressed(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return state_ptr->mouse_current.buttons[button] == true;
}

b8 input_is_button_released(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return true;
    }
    return state_ptr->mouse_current.buttons[button] == false;
}

b8 input_was_button_pressed(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return false;
    }
    return state_ptr->mouse_previous.buttons[button] == true;
}

b8 input_was_button_released(E_BUTTONS button) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        return true;
    }
    return state_ptr->mouse_previous.buttons[button] == false;
}

void input_get_mouse_position(i32* x, i32* y) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        *x = 0;
        *y = 0;
        return;
    }
    *x = state_ptr->mouse_current.x;
    *y = state_ptr->mouse_current.y;
}

void input_get_previous_mouse_position(i32* x, i32* y) {
    INPUT_STATE* state_ptr = state_get();
    if (!state_ptr) {
        *x = 0;
        *y = 0;
        return;
    }
    *x = state_ptr->mouse_previous.x;
    *y = state_ptr->mouse_previous.y;
}

void input_get_mouse_motion(f32* x, f32* y) {
    INPUT_STATE* state_ptr = state_get();
    *x = state_ptr ? state_ptr->mouse_motion.x : 0.0f;
    *y = state_ptr ? state_ptr->mouse_motion.y : 0.0f;
}

b8 input_mouse_locked(void) {
    INPUT_STATE* state_ptr = state_get();
    return state_ptr && state_ptr->mouse_locked;
}

void input_get_mouse_wheel(f32* x, f32* y) {
    INPUT_STATE* state_ptr = state_get();
    *x = state_ptr ? state_ptr->mouse_wheel.x : 0.0f;
    *y = state_ptr ? state_ptr->mouse_wheel.y : 0.0f;
}

void input_get_mouse_wheel_steps(i32* x, i32* y) {
    INPUT_STATE* state_ptr = state_get();
    *x = state_ptr ? state_ptr->mouse_wheel_steps[0] : 0;
    *y = state_ptr ? state_ptr->mouse_wheel_steps[1] : 0;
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
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr && map) {
        // Add the KEYMAP to the stack, then apply it.
        if (!stack_push(&state_ptr->keymap_stack, (void*)map)) {
            PRINT_ERROR("Failed to push KEYMAP!");
            return;
        }
    }
}

b8 input_keymap_pop(void) {
    INPUT_STATE* state_ptr = state_get();
    if (state_ptr && state_ptr->keymap_stack.element_count > 0) {
        // Pop the KEYMAP from the stack, then re-apply the stack.
        KEYMAP popped = {0};
        return stack_pop(&state_ptr->keymap_stack, &popped);
    }

    return false;
}
