#include "input_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <input/input.h>
#include <input/keymap.h>
#include <platform/platform.h>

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

void input_register_tests(void) {
    test_manager_register_test(test_key_edges, "Input: just pressed and just released last one frame");
    test_manager_register_test(test_quick_taps, "Input: taps within one frame are seen");
    test_manager_register_test(test_invalid_codes, "Input: unknown keys and buttons are safe");
    test_manager_register_test(test_focus_lost, "Input: losing focus releases keys and buttons");
    test_manager_register_test(test_keymap_remove_and_clear, "Keymap: removing the first binding and clearing");
    test_manager_register_test(test_needs_frame, "Input: held input keeps idle rendering awake");
    test_manager_register_test(test_pen_replaces_mouse, "Input: pen samples replace mouse samples");
}
