#include "input_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/frame_data.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <core/ythread.h>
#include <input/input.h>
#include <platform/platform_touch.h>
#include <input/input_record.h>
#include <input/keymap.h>
#include <platform/platform.h>

#include <stdio.h>

static void* input_memory;

static void input_begin(void) {
    u64 size = 0;
    input_system_init(&size, 0, 0);
    input_memory = yallocate_aligned(size, 16, MEMORY_TAG_ENGINE);
    input_system_init(&size, input_memory, 0);
}

static void input_end(void) {
    input_system_shutdown(input_memory);
    yfree(input_memory);
    input_memory = 0;
}

typedef struct BINDING_CALLS {
    u32 count;
    KEYMAP_MODIFIER modifiers;
} BINDING_CALLS;

static void on_binding(E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type, KEYMAP_MODIFIER modifiers, void* user_data) {
    (void)key; (void)type;
    BINDING_CALLS* calls = user_data;
    calls->count++;
    calls->modifiers = modifiers;
}

static void on_other_binding(E_KEYS key, E_KEYMAP_ENTRY_BIND_TYPE type, KEYMAP_MODIFIER modifiers, void* user_data) {
    on_binding(key, type, modifiers, user_data);
}

static u8 test_key_edges(void) {
    input_begin();
    input_process_key(KEY_A, true);
    expect_to_be_true(input_is_key_pressed(KEY_A));
    expect_to_be_true(input_is_key_just_pressed(KEY_A));
    expect_to_be_false(input_is_key_just_released(KEY_A));

    input_update(0);
    expect_to_be_true(input_is_key_pressed(KEY_A));
    expect_to_be_false(input_is_key_just_pressed(KEY_A));

    input_process_key(KEY_A, false);
    expect_to_be_true(input_is_key_just_released(KEY_A));
    input_update(0);
    expect_to_be_false(input_is_key_just_released(KEY_A));
    input_end();
    return true;
}

static u8 test_quick_taps(void) {
    input_begin();
    input_process_key(KEY_A, true);
    input_process_key(KEY_A, false);
    input_process_button(BUTTON_LEFT, true);
    input_process_button(BUTTON_LEFT, false);
    expect_to_be_false(input_is_key_pressed(KEY_A));
    expect_to_be_true(input_is_key_just_pressed(KEY_A));
    expect_to_be_true(input_is_key_just_released(KEY_A));
    expect_to_be_true(input_is_button_just_pressed(BUTTON_LEFT));
    expect_to_be_true(input_is_button_just_released(BUTTON_LEFT));

    input_update(0);
    expect_to_be_false(input_is_key_just_pressed(KEY_A));
    expect_to_be_false(input_is_button_just_pressed(BUTTON_LEFT));
    input_end();
    return true;
}

static u8 test_invalid_codes(void) {
    input_begin();
    BINDING_CALLS calls = {0};
    KEYMAP map = keymap_create();
    keymap_binding_add(&map, KEY_A, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_NONE_BIT, &calls, on_binding);
    input_keymap_push(&map);
    input_process_key(KEYS_MAX_KEYS, true);
    expect_to_be_true(input_is_key_pressed((E_KEYS)0));
    input_process_key(KEYS_MAX_KEYS, false);
    expect_to_be_false(input_is_key_pressed((E_KEYS)0));
    input_process_button(BUTTON_MAX_BUTTONS, true);
    expect_to_be_false(input_is_button_just_pressed(BUTTON_MAX_BUTTONS));
    expect_should_be(0, calls.count);
    input_keymap_pop();
    keymap_clear(&map);
    input_end();
    return true;
}

static u8 test_focus_lost(void) {
    input_begin();
    BINDING_CALLS released = {0};
    KEYMAP map = keymap_create();
    keymap_binding_add(&map, KEY_S, KEYMAP_BIND_TYPE_RELEASE, KEYMAP_MODIFIER_CONTROL_BIT, &released, on_binding);
    input_keymap_push(&map);

    input_process_key(KEY_LCONTROL, true);
    input_process_key(KEY_S, true);
    input_process_button(BUTTON_RIGHT, true);
    input_process_touch_pressed(7, 10, 10);
    input_update(0);

    input_process_focus_lost();
    expect_to_be_false(input_is_key_pressed(KEY_S));
    expect_to_be_false(input_is_key_pressed(KEY_LCONTROL));
    expect_to_be_false(input_is_button_pressed(BUTTON_RIGHT));
    expect_to_be_true(input_is_key_just_released(KEY_S));
    expect_should_be(1, released.count);  // the modifier was still held for it
    expect_should_be(1, input_get_touch_count());

    input_keymap_pop();
    keymap_clear(&map);
    input_end();
    return true;
}

static u8 test_keymap_remove_and_clear(void) {
    input_begin();
    BINDING_CALLS first = {0};
    BINDING_CALLS second = {0};
    KEYMAP map = keymap_create();
    keymap_binding_add(&map, KEY_A, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_NONE_BIT, &first, on_binding);
    keymap_binding_add(&map, KEY_A, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_NONE_BIT, &second, on_other_binding);
    keymap_binding_remove(&map, KEY_A, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_NONE_BIT, on_binding);

    input_keymap_push(&map);
    input_process_key(KEY_A, true);
    expect_should_be(0, first.count);
    expect_should_be(1, second.count);
    input_keymap_pop();

    keymap_binding_add(&map, KEY_A, KEYMAP_BIND_TYPE_HOLD, KEYMAP_MODIFIER_NONE_BIT, &first, on_binding);
    keymap_clear(&map);
    for (u32 i = 0; i < KEYS_MAX_KEYS; ++i) {
        expect_to_be_true((map.entries[i].bindings == 0));
    }
    keymap_clear(&map);  // clearing again is fine
    input_end();
    return true;
}

static u8 test_needs_frame(void) {
    input_begin();
    expect_to_be_false(input_needs_frame());

    // A due repeat needs a frame; one far in the future doesn't.
    input_key_repeat_set(1000.0f, 30.0f);
    input_process_key(KEY_BACKSPACE, true);
    expect_to_be_false(input_needs_frame());
    input_process_key(KEY_BACKSPACE, false);
    input_key_repeat_set(0.0f, 30.0f);
    input_process_key(KEY_BACKSPACE, true);
    expect_to_be_true(input_needs_frame());
    input_process_key(KEY_BACKSPACE, false);
    expect_to_be_false(input_needs_frame());

    // So does a held key with a hold binding, unless a keymap above hides it.
    input_key_repeat_set(0.0f, 0.0f);
    BINDING_CALLS calls = {0};
    KEYMAP map = keymap_create();
    keymap_binding_add(&map, KEY_W, KEYMAP_BIND_TYPE_HOLD, KEYMAP_MODIFIER_NONE_BIT, &calls, on_binding);
    input_keymap_push(&map);
    input_process_key(KEY_W, true);
    expect_to_be_true(input_needs_frame());
    input_keymaps_suspend(true);
    expect_to_be_false(input_needs_frame());
    input_keymaps_suspend(false);
    KEYMAP blocking = keymap_create();
    blocking.overrides_all = true;
    input_keymap_push(&blocking);
    expect_to_be_false(input_needs_frame());
    input_process_key(KEY_W, false);

    input_process_xr_active(true);
    expect_to_be_true(input_needs_frame());
    input_process_xr_active(false);
    expect_to_be_false(input_needs_frame());

    input_keymap_pop();
    input_keymap_pop();
    keymap_clear(&map);
    input_end();
    return true;
}

static u8 test_pen_replaces_mouse(void) {
    input_begin();
    INPUT_PEN_SAMPLE samples[8];

    // Mouse only: the mouse makes the samples.
    input_process_button(BUTTON_LEFT, true);
    input_update(0);
    expect_should_be(1, input_pen_samples_get(samples, 8));
    expect_to_be_false(samples[0].is_pen);

    // A pen also moves the mouse; its own samples replace the ones made from the mouse.
    input_process_mouse_move(5, 5);
    input_process_mouse_move(6, 6);
    INPUT_PEN_SAMPLE pen = {0};
    pen.pressure = 0.25f;
    pen.is_down = true;
    pen.is_pen = true;
    input_process_pen_sample(&pen);
    input_process_pen_sample(&pen);
    input_process_mouse_move(7, 7);
    expect_should_be(2, input_pen_samples_get(samples, 8));
    expect_to_be_true(samples[0].is_pen);
    expect_to_be_true(samples[1].is_pen);
    input_end();
    return true;
}

static u8 test_mouse_motion(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    f32 x, y;
    input_process_mouse_move(10, 20);
    input_process_mouse_move(4, 25);
    input_get_mouse_motion(&x, &y);
    expect_float_to_be(4.0f, x);
    expect_float_to_be(25.0f, y);
    input_update(0);
    input_get_mouse_motion(&x, &y);
    expect_float_to_be(0.0f, x);

    // Locked: movement adds up, the position stays, and an idle app wakes up for it.
    input_process_mouse_locked(true);
    expect_to_be_true(input_mouse_locked());
    expect_to_be_false(input_needs_frame());
    input_process_mouse_motion(0.5f, -3.0f);
    input_process_mouse_motion(0.25f, -3.0f);
    expect_to_be_true(input_needs_frame());
    input_get_mouse_motion(&x, &y);
    expect_float_to_be(0.75f, x);
    expect_float_to_be(-6.0f, y);
    i32 position_x, position_y;
    input_get_mouse_position(&position_x, &position_y);
    expect_should_be(4, position_x);
    expect_should_be(25, position_y);
    input_update(0);
    expect_to_be_false(input_needs_frame());

    // Asking for a lock is only for the engine's own state.
    input_process_mouse_locked(false);
    input_mouse_lock(true);
    expect_to_be_false(input_mouse_locked());
    input_state_destroy(state);
    return true;
}

static u8 test_mouse_wheel(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    f32 x, y;
    i32 steps_x, steps_y;
    // A fine wheel: four parts to a step.
    for (u32 i = 0; i < 3; ++i) input_process_mouse_wheel(0.0f, 0.25f);
    input_get_mouse_wheel(&x, &y);
    input_get_mouse_wheel_steps(&steps_x, &steps_y);
    expect_float_to_be(0.75f, y);
    expect_should_be(0, steps_y);
    input_update(0);
    input_process_mouse_wheel(0.0f, 0.25f);
    input_get_mouse_wheel_steps(&steps_x, &steps_y);
    expect_should_be(1, steps_y);
    input_update(0);
    input_get_mouse_wheel(&x, &y);
    expect_float_to_be(0.0f, y);

    // Turning around starts a new step. Fast scrolling gives several at once.
    input_process_mouse_wheel(0.0f, 0.75f);
    input_process_mouse_wheel(0.0f, -0.75f);
    input_get_mouse_wheel_steps(&steps_x, &steps_y);
    expect_should_be(0, steps_y);
    input_process_mouse_wheel(-3.0f, -0.25f);
    input_get_mouse_wheel_steps(&steps_x, &steps_y);
    expect_should_be(-3, steps_x);
    expect_should_be(-1, steps_y);

    // Values only a damaged recording holds.
    input_update(0);
    const f32 zero = 0.0f;
    const f32 infinity = 1.0f / zero;
    input_process_mouse_wheel(infinity - infinity, infinity);
    input_process_mouse_wheel(0.0f, -1e30f);
    input_process_mouse_motion(infinity - infinity, 1e30f);
    input_get_mouse_wheel_steps(&steps_x, &steps_y);
    expect_should_be(0, steps_x);
    expect_should_be(0, steps_y);
    input_get_mouse_motion(&x, &y);
    expect_float_to_be(0.0f, x);
    expect_to_be_true(y < 1e6f);
    input_state_destroy(state);
    return true;
}

static u8 test_touch_as_mouse(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    i32 x, y;
    platform_touch_pressed(5, 10, 20);
    platform_touch_pressed(6, 100, 200);
    expect_should_be(2, input_get_touch_count());
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_true(input_needs_frame());
    // Only the first finger moves the mouse.
    platform_touch_moved(6, 110, 210);
    platform_touch_moved(5, 12, 22);
    input_get_mouse_position(&x, &y);
    expect_should_be(12, x);
    expect_should_be(22, y);
    platform_touch_released(5);
    expect_should_be(1, input_get_touch_count());
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    // The second doesn't take over, nor does a new one while it is down.
    platform_touch_moved(6, 120, 220);
    platform_touch_pressed(7, 1, 1);
    input_get_mouse_position(&x, &y);
    expect_should_be(12, x);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_released(7);
    platform_touch_cancelled(6);
    platform_touch_released(6);  // unknown by now
    expect_should_be(0, input_get_touch_count());

    platform_touch_pressed(8, 30, 40);
    expect_to_be_true(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_cancelled(8);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    expect_to_be_false(input_needs_frame());

    // Not while the mouse is locked.
    input_process_mouse_locked(true);
    platform_touch_pressed(9, 50, 60);
    expect_to_be_false(input_is_button_pressed(BUTTON_LEFT));
    platform_touch_released(9);
    input_state_destroy(state);
    return true;
}

static u8 test_separate_states(void) {
    input_begin();
    INPUT_STATE* own = input_state_get_current();
    INPUT_STATE* a = input_state_create();
    INPUT_STATE* b = input_state_create();

    input_state_set_current(a);
    input_process_key(KEY_A, true);
    input_update(0);
    input_state_set_current(b);
    input_process_key(KEY_B, true);
    expect_to_be_false(input_is_key_pressed(KEY_A));
    expect_to_be_true(input_is_key_pressed(KEY_B));
    expect_should_be(0, input_tick_get());
    input_tick_set(100);
    input_update(0);
    expect_should_be(101, input_tick_get());

    input_state_set_current(a);
    expect_to_be_true(input_is_key_pressed(KEY_A));
    expect_to_be_false(input_is_key_pressed(KEY_B));
    expect_should_be(1, input_tick_get());

    // Destroying the current state falls back to the engine's.
    input_state_destroy(a);
    expect_to_be_true((input_state_get_current() == own));
    expect_to_be_false(input_is_key_pressed(KEY_A));
    input_state_destroy(own);  // does nothing
    expect_to_be_true((input_state_get_current() == own));
    input_state_destroy(b);
    input_end();
    return true;
}

typedef struct THREAD_CHECK {
    E_KEYS key;
    b8 ok;
    _Atomic u32 done;
} THREAD_CHECK;

static u32 state_thread(void* params) {
    THREAD_CHECK* check = params;
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    check->ok = true;
    for (u32 i = 0; i < 2000; ++i) {
        input_process_key(check->key, true);
        for (u32 key = KEY_A; key <= KEY_Z; ++key) {
            if (input_is_key_just_pressed((E_KEYS)key) != ((E_KEYS)key == check->key)) check->ok = false;
        }
        input_update(0);
        input_process_key(check->key, false);
        input_update(0);
    }
    if (input_tick_get() != 4000) check->ok = false;
    input_state_destroy(state);
    check->done = 1;
    return 0;
}

static u8 test_states_on_threads(void) {
    input_begin();
    YTHREAD threads[4];
    static THREAD_CHECK checks[4];  // outlives this function if a thread hangs
    for (u32 i = 0; i < 4; ++i) {
        checks[i].key = (E_KEYS)(KEY_A + i);
        checks[i].done = 0;
        expect_to_be_true(ythread_create(state_thread, &checks[i], false, &threads[i]));
    }
    for (u32 i = 0; i < 4; ++i) {
        for (u32 ms = 0; ms < 10000 && !checks[i].done; ++ms) platform_sleep(1);
        expect_should_be(1, checks[i].done);
        expect_to_be_true(checks[i].ok);
        ythread_detach(&threads[i]);
    }
    expect_should_be(0, input_tick_get());
    input_end();
    return true;
}

//START Record and replay
#define REPLAY_TICKS 600

static u32 random_next(u32* seed) {
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 8;
}

// Some of everything, taps within a tick included.
static void random_input(u32* seed) {
    u32 count = random_next(seed) % 6;
    for (u32 i = 0; i < count; ++i) {
        u32 value = random_next(seed);
        i16 x = (i16)(random_next(seed) % 2000), y = (i16)(random_next(seed) % 1000);
        switch (random_next(seed) % 17) {
            case 0: case 1: input_process_key((E_KEYS)(KEY_A + value % 4), (value & 64) != 0); break;
            case 2: input_process_key(KEY_LSHIFT, (value & 64) != 0); break;
            case 3: input_process_button((E_BUTTONS)(value % 3), (value & 64) != 0); break;
            case 4: input_process_mouse_move(x, y); break;
            case 5: input_process_touch_pressed(value % 4, x, y); break;
            case 6: input_process_touch_moved(value % 4, x, y); break;
            case 7: input_process_touch_released(value % 4, x, y); break;
            case 10: input_process_focus_lost(); break;
            case 11: input_process_focus_gained(); break;
            case 13: input_process_mouse_motion((f32)x / 16.0f, (f32)y / -16.0f); break;
            case 15: input_process_mouse_wheel((f32)(value % 9) / 10.0f - 0.4f, (f32)(value % 13) / 5.0f - 1.2f); break;
            case 16: input_process_cancelled(); break;
            case 14: input_process_mouse_locked((value & 64) != 0); break;
            case 12: {
                INPUT_GAMEPAD_INFO info = {.vendor = INPUT_VENDOR_SONY};
                f32 axes[GAMEPAD_AXIS_COUNT] = {(f32)(value % 200) / 100.0f - 1.0f};
                if (value % 5) input_process_gamepad_connected(value % 4, &info);
                else input_process_gamepad_disconnected(value % 4);
                input_process_gamepad(value % 4, value >> 4, axes);
            } break;
            case 8: {
                INPUT_PEN_SAMPLE pen = {0};
                pen.position.x = x;
                pen.pressure = 0.5f;
                pen.timestamp = value;
                pen.is_pen = true;
                input_process_pen_sample(&pen);
            } break;
            default: {
                INPUT_XR_CONTROLLER controller = {0};
                controller.active = true;
                controller.trigger = (f32)(value % 100) / 100.0f;
                controller.primary_button = (value & 64) != 0;
                controller.aim_active = (value & 16) != 0;
                if (controller.aim_active) controller.aim_position.y = controller.aim_orientation.w = (f32)(value % 7);
                input_process_xr_active((value & 32) != 0);
                input_process_xr_controller((E_XR_HAND)(value % 2), &controller);
                INPUT_XR_HAND tracked = {.active = value % 3 != 0, .aim_active = value % 5 != 0};
                tracked.aim_orientation.w = (f32)(value % 7);
                for (u32 finger = 0; finger < XR_FINGER_COUNT; ++finger) {
                    tracked.pinch[finger] = (f32)(value % (finger + 3));
                    tracked.pinching[finger] = (value >> finger) & 1;
                }
                for (u32 joint = 0; joint < XR_JOINT_COUNT; ++joint) {
                    tracked.joints[joint].position.y = (f32)(value % 100) * 0.1f + (f32)joint;
                    tracked.joints[joint].orientation.z = (f32)joint;
                    tracked.joints[joint].radius = 0.01f * (f32)joint;
                }
                input_process_xr_hand((E_XR_HAND)(value % 2), &tracked);
            } break;
        }
    }
}

static void hash_bytes(u64* hash, const void* data, u64 size) {
    for (u64 i = 0; i < size; ++i) *hash = (*hash ^ ((const u8*)data)[i]) * 1099511628211ull;
}

// Everything a game can read this tick.
static u64 input_hash(const BINDING_CALLS* calls) {
    u64 hash = 14695981039346656037ull;
    for (u32 key = 0; key < KEYS_MAX_KEYS; ++key) {
        b8 values[4] = {input_is_key_pressed((E_KEYS)key), input_was_key_pressed((E_KEYS)key), input_is_key_just_pressed((E_KEYS)key), input_is_key_just_released((E_KEYS)key)};
        hash_bytes(&hash, values, sizeof(values));
    }
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) {
        b8 values[4] = {input_is_button_pressed((E_BUTTONS)button), input_was_button_pressed((E_BUTTONS)button), input_is_button_just_pressed((E_BUTTONS)button), input_is_button_just_released((E_BUTTONS)button)};
        hash_bytes(&hash, values, sizeof(values));
    }
    i32 mouse[4];
    input_get_mouse_position(&mouse[0], &mouse[1]);
    input_get_previous_mouse_position(&mouse[2], &mouse[3]);
    hash_bytes(&hash, mouse, sizeof(mouse));
    f32 motion[2];
    input_get_mouse_motion(&motion[0], &motion[1]);
    hash_bytes(&hash, motion, sizeof(motion));
    f32 wheel[2];
    i32 steps[2];
    input_get_mouse_wheel(&wheel[0], &wheel[1]);
    input_get_mouse_wheel_steps(&steps[0], &steps[1]);
    hash_bytes(&hash, wheel, sizeof(wheel));
    hash_bytes(&hash, steps, sizeof(steps));
    b8 locked = input_mouse_locked();
    hash_bytes(&hash, &locked, sizeof(locked));
    for (u32 i = 0; i < input_get_touch_count(); ++i) {
        INPUT_TOUCH touch;
        input_get_touch(i, &touch);
        hash_bytes(&hash, &touch, sizeof(touch));
    }
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        INPUT_XR_CONTROLLER controller;
        input_get_xr_controller((E_XR_HAND)hand, &controller);
        hash_bytes(&hash, &controller.trigger, sizeof(f32));
        hash_bytes(&hash, &controller.primary_button, sizeof(b8));
        hash_bytes(&hash, &controller.aim_active, sizeof(b8));
        hash_bytes(&hash, &controller.aim_position, sizeof(Vector3));
        hash_bytes(&hash, &controller.aim_orientation, sizeof(Quaternion));
        INPUT_XR_HAND now, before;
        input_get_xr_hand((E_XR_HAND)hand, &now);
        input_get_previous_xr_hand((E_XR_HAND)hand, &before);
        const b8 values[3] = {now.active, now.aim_active, before.active};
        hash_bytes(&hash, values, sizeof(values));
        hash_bytes(&hash, now.pinching, sizeof(now.pinching));
        hash_bytes(&hash, now.pinch, sizeof(now.pinch));
        hash_bytes(&hash, &now.aim_orientation, sizeof(Quaternion));
        hash_bytes(&hash, now.joints, sizeof(now.joints));
        hash_bytes(&hash, before.joints, sizeof(before.joints));
    }
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        INPUT_GAMEPAD_INFO info = {0};
        b8 connected = input_gamepad_info(i, &info);
        f32 axes[2] = {input_get_gamepad_axis(i, GAMEPAD_AXIS_LEFT_X), input_get_previous_gamepad_axis(i, GAMEPAD_AXIS_LEFT_X)};
        hash_bytes(&hash, &connected, sizeof(connected));
        hash_bytes(&hash, &info.vendor, sizeof(info.vendor));
        hash_bytes(&hash, axes, sizeof(axes));
        for (u32 button = 0; button < GAMEPAD_BUTTON_COUNT; ++button) {
            b8 values[3] = {input_is_gamepad_button_pressed(i, (E_GAMEPAD_BUTTONS)button), input_is_gamepad_button_just_pressed(i, (E_GAMEPAD_BUTTONS)button), input_is_gamepad_button_just_released(i, (E_GAMEPAD_BUTTONS)button)};
            hash_bytes(&hash, values, sizeof(values));
        }
    }
    b8 xr = input_xr_active();
    hash_bytes(&hash, &xr, sizeof(xr));
    INPUT_PEN_SAMPLE samples[INPUT_MAX_PEN_SAMPLES];
    u32 count = input_pen_samples_get(samples, INPUT_MAX_PEN_SAMPLES);
    for (u32 i = 0; i < count; ++i) {
        hash_bytes(&hash, &samples[i].position, sizeof(Vector2));
        hash_bytes(&hash, &samples[i].pressure, sizeof(f32));
        hash_bytes(&hash, &samples[i].timestamp, sizeof(f64));
        hash_bytes(&hash, &samples[i].is_pen, sizeof(b8));
    }
    hash_bytes(&hash, &calls->count, sizeof(calls->count));
    return hash;
}

static u8 test_record_replay(void) {
    input_begin();
    static u64 expected[REPLAY_TICKS];
    BINDING_CALLS calls = {0};
    KEYMAP map = keymap_create();
    keymap_binding_add(&map, KEY_A, KEYMAP_BIND_TYPE_PRESS, KEYMAP_MODIFIER_SHIFT_BIT, &calls, on_binding);
    keymap_binding_add(&map, KEY_B, KEYMAP_BIND_TYPE_HOLD, KEYMAP_MODIFIER_NONE_BIT, &calls, on_binding);
    keymap_binding_add(&map, KEY_C, KEYMAP_BIND_TYPE_RELEASE, KEYMAP_MODIFIER_NONE_BIT, &calls, on_binding);

    // Keys repeat on every tick here, and repeats run bindings, so those are covered as well.
    INPUT_STATE* recorded = input_state_create();
    input_state_set_current(recorded);
    input_keymap_push(&map);
    input_key_repeat_set(0.0f, 1000000.0f);
    input_key_repeats_enable(true);

    // Things are already held when the recording starts.
    u32 seed = 1;
    for (u32 i = 0; i < 20; ++i) random_input(&seed);
    input_process_key(KEY_B, true);
    input_process_touch_pressed(9, 3, 4);
    expect_to_be_true(input_record_start());
    expect_to_be_false(input_record_start());
    input_update(0);
    input_pen_samples_get(0, 0);

    calls.count = 0;
    FRAME_DATA frame = {0};
    for (u32 i = 0; i < REPLAY_TICKS; ++i) {
        random_input(&seed);
        input_frame_begin(&frame);
        expected[i] = input_hash(&calls);
        frame.delta_time = (f32)i;
        input_update(&frame);
    }
    input_process_key(KEY_D, true);  // in an unfinished tick: not recorded
    INPUT_RECORDING recording;
    expect_to_be_true(input_record_stop(&recording));
    expect_should_be(REPLAY_TICKS, recording.tick_count);
    expect_should_be(1, recording.first_tick);

    // Through a file.
    const char* path = "input_recording_test.tmp";
    INPUT_RECORDING loaded;
    expect_to_be_true(input_recording_save(&recording, path));
    b8 load_ok = input_recording_load(path, &loaded);
    remove(path);
    expect_to_be_true(load_ok);
    expect_should_be(recording.size, loaded.size);

    INPUT_STATE* replayed = input_state_create();
    input_state_set_current(replayed);
    input_keymap_push(&map);
    input_key_repeats_enable(true);
    calls.count = 0;
    expect_to_be_true(input_replay_start(&loaded));
    for (u32 i = 0; i < REPLAY_TICKS; ++i) {
        input_process_key(KEY_Z, true);  // devices are ignored meanwhile
        input_frame_begin(&frame);
        expect_to_be_true(input_replay_active());
        expect_to_be_true(input_needs_frame());
        if (input_hash(&calls) != expected[i]) {
            PRINT_ERROR("--> The replay differs at tick %u.", i);
            return false;
        }
        expect_float_to_be((f32)i, frame.delta_time);
        input_update(&frame);
    }
    // The end releases what is held and lets devices back in.
    input_frame_begin(&frame);
    expect_to_be_false(input_replay_active());
    for (u32 key = 0; key < KEYS_MAX_KEYS; ++key) {
        expect_to_be_false(input_is_key_pressed((E_KEYS)key));
    }
    expect_should_be(0, input_get_touch_count());
    input_process_key(KEY_Z, true);
    expect_to_be_true(input_is_key_pressed(KEY_Z));

    input_recording_destroy(&loaded);
    input_recording_destroy(&recording);
    input_state_destroy(recorded);
    input_state_destroy(replayed);
    keymap_clear(&map);
    input_end();
    return true;
}

static u8 test_damaged_recordings(void) {
    input_begin();
    input_record_start();
    input_update(0);
    u32 seed = 7;
    for (u32 i = 0; i < 10; ++i) {
        random_input(&seed);
        input_update(0);
    }
    INPUT_RECORDING recording;
    expect_to_be_true(input_record_stop(&recording));

    PRINT_DEBUG("Note: The following replay errors are intentionally caused by this test.");
    u64 size = recording.size;
    for (u64 cut = 1; cut < size; cut += 37) {
        recording.size = cut;
        expect_to_be_true(input_replay_start(&recording));
        for (u32 i = 0; i < 12; ++i) {
            input_frame_begin(0);
            input_update(0);
        }
        expect_to_be_false(input_replay_active());
    }
    recording.size = size;
    for (u64 i = 0; i < size; ++i) recording.data[i] ^= (u8)(i * 31 + 5);
    expect_to_be_true(input_replay_start(&recording));
    for (u32 i = 0; i < size && input_replay_active(); ++i) {
        input_frame_begin(0);
        input_update(0);
    }
    expect_to_be_false(input_replay_active());
    input_recording_destroy(&recording);
    expect_to_be_false(input_replay_start(&recording));
    input_end();
    return true;
}
//END Record and replay

static u32 event_order[8];
static u32 event_count;

static b8 on_order_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender; (void)listener; (void)context;
    if (event_count < 8) event_order[event_count++] = code;
    return false;
}

static u8 test_cancelled_event(void) {
    input_begin();
    u64 size = 0;
    event_system_init(&size, 0, 0);
    void* events = yallocate_aligned(size, 16, MEMORY_TAG_ENGINE);
    yzero_memory(events, size);
    event_system_init(&size, events, 0);
    event_register(EVENT_CODE_INPUT_CANCELLED, 0, on_order_event);
    event_register(EVENT_CODE_BUTTON_PRESSED, 0, on_order_event);
    event_register(EVENT_CODE_BUTTON_RELEASED, 0, on_order_event);

    // Recorded: a cancelled press.
    event_count = 0;
    input_record_start();
    input_update(0);
    input_process_button(BUTTON_LEFT, true);
    input_process_focus_lost();
    input_update(0);
    INPUT_RECORDING recording;
    input_record_stop(&recording);
    expect_should_be(3, event_count);
    expect_should_be(EVENT_CODE_BUTTON_PRESSED, event_order[0]);
    expect_should_be(EVENT_CODE_INPUT_CANCELLED, event_order[1]);
    expect_should_be(EVENT_CODE_BUTTON_RELEASED, event_order[2]);

    // The replay sends the same events, in the same order.
    input_replay_start(&recording);
    event_count = 0;
    input_frame_begin(0);
    expect_should_be(3, event_count);
    expect_should_be(EVENT_CODE_BUTTON_PRESSED, event_order[0]);
    expect_should_be(EVENT_CODE_INPUT_CANCELLED, event_order[1]);
    expect_should_be(EVENT_CODE_BUTTON_RELEASED, event_order[2]);
    input_replay_stop();

    // Other states send none.
    INPUT_STATE* other = input_state_create();
    input_state_set_current(other);
    event_count = 0;
    input_process_button(BUTTON_LEFT, true);
    input_process_focus_lost();
    expect_should_be(0, event_count);
    input_state_destroy(other);

    input_recording_destroy(&recording);
    event_system_shutdown(events);
    yfree(events);
    input_end();
    return true;
}

static u32 typed[16];
static u32 typed_count;

static b8 on_typed(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    (void)listener;
    u32 value = code == EVENT_CODE_KEY_CHAR ? context.data.u32[0] : code == EVENT_CODE_KEY_PRESSED ? 1 : 2;
    if (typed_count < 16) typed[typed_count++] = value;
    return false;
}

static u8 test_composition(void) {
    input_begin();
    u64 events_size = 0;
    event_system_init(&events_size, 0, 0);
    void* events = yallocate(events_size, MEMORY_TAG_ENGINE);
    event_system_init(&events_size, events, 0);
    event_register(EVENT_CODE_KEY_CHAR, 0, on_typed);
    event_register(EVENT_CODE_KEY_PRESSED, 0, on_typed);
    event_register(EVENT_CODE_TEXT_COMPOSITION, 0, on_typed);
    typed_count = 0;

    const char* text;
    u32 length, start, end;
    expect_to_be_false(input_get_composition(&text, &length, &start, &end));
    expect_should_be(0, length);

    // The cursor is moved out of the middle of a letter. Each of these three has two bytes.
    const char* arabic = "\xD8\xB3\xD9\x84\xD8\xA7";
    input_record_start();
    input_update(0);
    input_process_composition(arabic, 6, 3, 99);
    expect_to_be_true(input_get_composition(&text, &length, &start, &end));
    expect_should_be(6, length);
    expect_should_be(2, start);
    expect_should_be(6, end);
    expect_to_be_true(strings_equal(arabic, text));
    expect_should_be(1, typed_count);
    // The same again is no change.
    input_process_composition(arabic, 6, 3, 99);
    expect_should_be(1, typed_count);
    input_update(0);

    // Accepted: it ends, then is typed. A line break is Enter, and broken bytes are skipped.
    input_process_composition(0, 0, 0, 0);
    input_process_text("\xD8\xB3\n\xFF" "a\xF0\x9F\x98\x80\xE2\x82", 11);
    input_update(0);
    expect_to_be_false(input_get_composition(0, 0, 0, 0));
    const u32 expected[] = {2, 2, 0x633, 1, 'a', 0x1F600};
    expect_should_be(6, typed_count);
    for (u32 i = 0; i < 6; ++i) expect_should_be(expected[i], typed[i]);

    // Too long: cut off between letters.
    char many[INPUT_MAX_COMPOSITION + 3];
    many[0] = 'a';
    for (u32 i = 1; i + 1 < sizeof(many); i += 2) {
        many[i] = (char)0xD8;
        many[i + 1] = (char)0xB3;
    }
    input_process_composition(many, INPUT_MAX_COMPOSITION + 1, 0, 0);
    input_get_composition(0, &length, 0, 0);
    expect_should_be(INPUT_MAX_COMPOSITION - 1, length);
    input_process_composition(0, 0, 0, 0);

    // A replay composes and types the same.
    INPUT_RECORDING recording;
    input_record_stop(&recording);
    typed_count = 0;
    input_replay_start(&recording);
    input_frame_begin(0);
    expect_to_be_true(input_get_composition(&text, &length, &start, &end));
    expect_should_be(6, length);
    expect_should_be(2, start);
    expect_to_be_true(strings_equal(arabic, text));
    input_update(0);
    input_frame_begin(0);
    expect_should_be(6, typed_count);
    for (u32 i = 0; i < 6; ++i) expect_should_be(expected[i], typed[i]);
    input_replay_stop();

    input_recording_destroy(&recording);
    event_system_shutdown(events);
    yfree(events);
    input_end();
    return true;
}

void input_register_tests(void) {
    test_manager_register_test(test_cancelled_event, "Input: cancelled presses are announced, in replays too");
    test_manager_register_test(test_key_edges, "Input: just pressed and just released last one frame");
    test_manager_register_test(test_quick_taps, "Input: taps within one frame are seen");
    test_manager_register_test(test_invalid_codes, "Input: unknown keys and buttons are safe");
    test_manager_register_test(test_focus_lost, "Input: losing focus releases keys and buttons");
    test_manager_register_test(test_keymap_remove_and_clear, "Keymap: removing the first binding and clearing");
    test_manager_register_test(test_needs_frame, "Input: held input keeps idle rendering awake");
    test_manager_register_test(test_pen_replaces_mouse, "Input: pen samples replace mouse samples");
    test_manager_register_test(test_mouse_wheel, "Input: fine and sideways scrolling");
    test_manager_register_test(test_touch_as_mouse, "Input: the first finger also acts as the mouse");
    test_manager_register_test(test_composition, "Input: text being composed, and typed text");
    test_manager_register_test(test_mouse_motion, "Input: mouse movement, also while locked");
    test_manager_register_test(test_separate_states, "Input: separate states don't affect each other");
    test_manager_register_test(test_states_on_threads, "Input: each thread can use its own state");
    test_manager_register_test(test_record_replay, "Input: a recorded session replays exactly");
    test_manager_register_test(test_damaged_recordings, "Input: damaged recordings stop safely");
}
