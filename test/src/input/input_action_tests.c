#include "input_action_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <input/input_action.h>
#include <input/input_record.h>

#include <stdio.h>
#include <string.h>

enum { SET_GAME, SET_MENU };

// A state of its own per test, so a failing test can't disturb the others.
typedef struct ACTION_TEST {
    INPUT_ACTION_MAP map;
    INPUT_ACTION_SNAPSHOT snapshot;
    INPUT_ACTION jump, save, step, move, look_by, zoom, confirm;
} ACTION_TEST;

static ACTION_TEST test;

static void actions_begin(void) {
    INPUT_STATE* old = input_state_get_current();
    if (old) input_state_destroy(old);
    input_state_set_current(input_state_create());
    yzero_memory(&test, sizeof(test));
    INPUT_ACTION_MAP* map = &test.map;
    input_action_map_init(map);
    test.jump = input_action_add(map, "jump", INPUT_ACTION_BUTTON, SET_GAME);
    test.save = input_action_add(map, "save", INPUT_ACTION_BUTTON, SET_GAME);
    test.step = input_action_add(map, "step", INPUT_ACTION_BUTTON, SET_GAME);
    test.move = input_action_add(map, "move", INPUT_ACTION_VECTOR2, SET_GAME);
    test.look_by = input_action_add(map, "look_by", INPUT_ACTION_VECTOR2, SET_GAME);
    test.zoom = input_action_add(map, "zoom", INPUT_ACTION_AXIS, SET_GAME);
    test.confirm = input_action_add(map, "confirm", INPUT_ACTION_BUTTON, SET_MENU);

    input_action_bind(map, test.jump, input_binding_key(KEY_SPACE, 0, 1, 0));
    input_action_bind(map, test.jump, input_binding_mouse_button(BUTTON_LEFT, 1, 0));
    input_action_bind(map, test.jump, input_binding_xr(XR_HAND_RIGHT, INPUT_XR_TRIGGER, 1, 0));
    input_action_bind(map, test.save, input_binding_key(KEY_S, KEYMAP_MODIFIER_CONTROL_BIT, 1, 0));
    input_action_bind(map, test.step, input_binding_key(KEY_S, 0, 1, 0));
    input_action_bind(map, test.move, input_binding_key(KEY_W, 0, 0, 1));
    input_action_bind(map, test.move, input_binding_key(KEY_X, 0, 0, -1));
    input_action_bind(map, test.move, input_binding_key(KEY_A, 0, -1, 0));
    input_action_bind(map, test.move, input_binding_key(KEY_D, 0, 1, 0));
    input_action_bind(map, test.move, input_binding_xr(XR_HAND_LEFT, INPUT_XR_THUMBSTICK, 1, 1));
    input_action_bind(map, test.look_by, input_binding_mouse_move(0.5f, -0.5f));
    input_action_bind(map, test.zoom, input_binding_mouse_wheel(2, 0));
    input_action_bind(map, test.confirm, input_binding_key(KEY_SPACE, 0, 1, 0));
}

static void actions_end(void) {
    input_state_destroy(input_state_get_current());
}

// Reads the actions and ends the tick, as a game would.
static void tick(void) {
    input_action_map_update(&test.map, &test.snapshot);
    input_update(0);
}

#define DOWN(action) input_action_down(&test.snapshot, test.action)
#define PRESSED(action) input_action_just_pressed(&test.snapshot, test.action)
#define RELEASED(action) input_action_just_released(&test.snapshot, test.action)

static u8 test_button(void) {
    actions_begin();
    tick();
    input_process_key(KEY_SPACE, true);
    tick();
    expect_to_be_true((DOWN(jump) && PRESSED(jump) && !RELEASED(jump)));
    expect_float_to_be(1.0f, input_action_value(&test.snapshot, test.jump));
    expect_should_be(1, test.snapshot.tick);
    tick();
    expect_to_be_true((DOWN(jump) && !PRESSED(jump)));

    // A second source while the first is held isn't another press, and either keeps it down.
    input_process_button(BUTTON_LEFT, true);
    tick();
    expect_to_be_false(PRESSED(jump));
    input_process_key(KEY_SPACE, false);
    tick();
    expect_to_be_true((DOWN(jump) && !RELEASED(jump)));
    input_process_button(BUTTON_LEFT, false);
    tick();
    expect_to_be_true((!DOWN(jump) && RELEASED(jump)));

    // A tap within the tick, and a release and press within it.
    input_process_key(KEY_SPACE, true);
    input_process_key(KEY_SPACE, false);
    tick();
    expect_to_be_true((!DOWN(jump) && PRESSED(jump) && RELEASED(jump)));
    tick();
    expect_to_be_true((!PRESSED(jump) && !RELEASED(jump)));
    input_process_key(KEY_SPACE, true);
    tick();
    input_process_key(KEY_SPACE, false);
    input_process_key(KEY_SPACE, true);
    tick();
    expect_to_be_true((DOWN(jump) && PRESSED(jump) && RELEASED(jump)));
    actions_end();
    return true;
}

static u8 test_values(void) {
    actions_begin();
    tick();
    input_process_key(KEY_W, true);
    input_process_key(KEY_D, true);
    input_process_mouse_move(10, 20);
    input_process_mouse_wheel(0, 1);
    input_process_mouse_wheel(0, 1);
    tick();
    Vector2 move = input_action_vector2(&test.snapshot, test.move);
    expect_float_to_be(0.7071f, move.x);  // diagonals aren't faster
    expect_float_to_be(0.7071f, move.y);
    Vector2 look = input_action_vector2(&test.snapshot, test.look_by);
    expect_float_to_be(5.0f, look.x);
    expect_float_to_be(-10.0f, look.y);
    expect_float_to_be(4.0f, input_action_value(&test.snapshot, test.zoom));

    input_process_key(KEY_A, true);  // left and right cancel out
    tick();
    move = input_action_vector2(&test.snapshot, test.move);
    expect_float_to_be(0.0f, move.x);
    expect_float_to_be(1.0f, move.y);
    expect_float_to_be(0.0f, input_action_vector2(&test.snapshot, test.look_by).x);
    expect_float_to_be(0.0f, input_action_value(&test.snapshot, test.zoom));
    actions_end();
    return true;
}

static u8 test_analog(void) {
    actions_begin();
    INPUT_XR_CONTROLLER left = {0}, right = {0};
    left.thumbstick.x = 0.1f;  // inside the dead zone
    right.trigger = 0.45f;
    input_process_xr_controller(XR_HAND_LEFT, &left);
    input_process_xr_controller(XR_HAND_RIGHT, &right);
    tick();
    expect_float_to_be(0.0f, input_action_vector2(&test.snapshot, test.move).x);
    expect_to_be_false(DOWN(jump));

    left.thumbstick.x = 1.0f;
    right.trigger = 0.6f;
    input_process_xr_controller(XR_HAND_LEFT, &left);
    input_process_xr_controller(XR_HAND_RIGHT, &right);
    tick();
    expect_float_to_be(1.0f, input_action_vector2(&test.snapshot, test.move).x);
    expect_to_be_true(DOWN(jump));
    expect_to_be_true(PRESSED(jump));

    right.trigger = 0.45f;  // a little less doesn't let go
    input_process_xr_controller(XR_HAND_RIGHT, &right);
    tick();
    expect_to_be_true(DOWN(jump));
    right.trigger = 0.2f;
    input_process_xr_controller(XR_HAND_RIGHT, &right);
    tick();
    expect_to_be_true(RELEASED(jump));
    actions_end();
    return true;
}

static u8 test_modifiers(void) {
    actions_begin();
    tick();
    input_process_key(KEY_LCONTROL, true);
    input_process_key(KEY_S, true);
    tick();
    expect_to_be_true(PRESSED(save));
    expect_to_be_false(DOWN(step));
    input_process_key(KEY_LCONTROL, false);  // letting go of Ctrl first doesn't press S
    tick();
    expect_to_be_true(RELEASED(save));
    expect_to_be_false(DOWN(step));
    input_process_key(KEY_S, false);
    tick();
    input_process_key(KEY_S, true);
    tick();
    expect_to_be_true(PRESSED(step));
    actions_end();
    return true;
}

static u8 test_sets(void) {
    actions_begin();
    input_process_key(KEY_W, true);
    tick();

    // An overlay takes only the keys it uses.
    input_action_set_push(&test.map, SET_MENU, false);
    input_process_key(KEY_SPACE, true);
    tick();
    expect_to_be_true(PRESSED(confirm));
    expect_to_be_false(DOWN(jump));
    expect_to_be_true(DOWN(move));

    // Closing it with the key still held: no jump until the next press.
    input_action_set_pop(&test.map);
    tick();
    expect_to_be_true(RELEASED(confirm));
    expect_to_be_false(DOWN(jump));
    tick();
    expect_to_be_false(DOWN(jump));
    input_process_key(KEY_SPACE, false);
    tick();
    input_process_key(KEY_SPACE, true);
    tick();
    expect_to_be_true(PRESSED(jump));

    // A blocking set turns the game off; held movement carries on afterwards.
    input_action_set_push(&test.map, SET_MENU, true);
    tick();
    expect_to_be_false(DOWN(move));
    expect_to_be_true(RELEASED(jump));
    input_action_set_pop(&test.map);
    tick();
    expect_to_be_true(DOWN(move));
    actions_end();
    return true;
}

static u8 test_wheel(void) {
    actions_begin();
    input_action_bind(&test.map, test.jump, input_binding_mouse_wheel(1, 0));
    input_action_bind(&test.map, test.zoom, input_binding_mouse_wheel_horizontal(1, 0));
    tick();
    // Slow scrolling moves an axis right away, and presses a button once per whole step.
    u32 presses = 0;
    f32 zoom = 0.0f;
    for (u32 i = 0; i < 30; ++i) {
        input_process_mouse_wheel(0, 0.1f);
        tick();
        presses += PRESSED(jump);
        zoom += input_action_value(&test.snapshot, test.zoom);
    }
    expect_should_be(3, presses);
    expect_to_be_true((zoom > 5.99f && zoom < 6.01f));
    // Steps in frames that follow each other are separate presses.
    for (u32 i = 0; i < 3; ++i) {
        input_process_mouse_wheel(0, -1);
        tick();
        expect_to_be_true(PRESSED(jump));
    }
    tick();
    expect_to_be_false(DOWN(jump));
    input_process_mouse_wheel(-0.5f, 0);
    tick();
    expect_float_to_be(-0.5f, input_action_value(&test.snapshot, test.zoom));
    expect_to_be_false(DOWN(jump));

    INPUT_BINDING read, binding = input_binding_mouse_wheel_horizontal(1, 0);
    char text[INPUT_BINDING_TEXT_LENGTH];
    input_binding_to_text(&binding, text);
    expect_to_be_true(input_binding_from_text(text, &read));
    expect_should_be(1, read.code);
    actions_end();
    return true;
}

static u8 test_suspended(void) {
    actions_begin();
    input_keymaps_suspend(true);
    input_pointer_suspend(true);
    input_process_key(KEY_W, true);
    input_process_button(BUTTON_LEFT, true);
    input_process_mouse_wheel(0, 1);
    tick();
    expect_should_be(0, test.snapshot.down);
    input_keymaps_suspend(false);
    input_pointer_suspend(false);
    tick();
    expect_to_be_true(DOWN(move));
    expect_to_be_false(DOWN(jump));  // that click belonged to the UI
    input_process_button(BUTTON_LEFT, false);
    tick();
    input_process_button(BUTTON_LEFT, true);
    tick();
    expect_to_be_true(DOWN(jump));
    input_pointer_suspend(true);  // dragging onto the UI doesn't let go
    tick();
    expect_to_be_true(DOWN(jump));
    input_process_button(BUTTON_LEFT, false);
    tick();
    expect_to_be_true(RELEASED(jump));
    actions_end();
    return true;
}

static u8 test_binding_text(void) {
    char text[INPUT_BINDING_TEXT_LENGTH];
    INPUT_BINDING binding = input_binding_key(KEY_S, KEYMAP_MODIFIER_CONTROL_BIT | KEYMAP_MODIFIER_SHIFT_BIT, 1, 0);
    input_binding_to_text(&binding, text);
    expect_should_be(0, strcmp(text, "key:ctrl+shift+s"));

    // Every key with a name can be saved and read back.
    u32 named = 0;
    for (u32 key = 1; key < KEYS_MAX_KEYS; ++key) {
        if (strcmp(input_keycode_str((E_KEYS)key), "undefined") == 0) continue;
        ++named;
        INPUT_BINDING read;
        binding = input_binding_key((E_KEYS)key, KEYMAP_MODIFIER_ALT_BIT, 1, 0);
        input_binding_to_text(&binding, text);
        expect_to_be_true(input_binding_from_text(text, &read));
        expect_should_be(key, read.code);
        expect_should_be(KEYMAP_MODIFIER_ALT_BIT, read.modifiers);
    }
    expect_to_be_true((named > 90));
    for (u32 control = 0; control < INPUT_GAMEPAD_CONTROL_COUNT; ++control) {
        INPUT_BINDING read;
        binding = input_binding_gamepad(control, 1, 0);
        input_binding_to_text(&binding, text);
        expect_to_be_true(input_binding_from_text(text, &read));
        expect_should_be(control, read.code);
        expect_should_be(INPUT_SOURCE_GAMEPAD, read.source);
    }
    expect_to_be_false(input_binding_from_text("key:undefined", &binding));
    expect_to_be_false(input_binding_from_text("key:", &binding));
    expect_to_be_false(input_binding_from_text("mouse:nose", &binding));
    expect_to_be_false(input_binding_from_text("xr_left:", &binding));
    return true;
}

static u8 test_rebind_and_files(void) {
    actions_begin();
    INPUT_ACTION_MAP* map = &test.map;
    // Capture: a modifier waits for the key that follows.
    INPUT_BINDING captured;
    input_process_key(KEY_LSHIFT, true);
    expect_to_be_false(input_binding_capture(&captured));
    input_update(0);
    input_process_key(KEY_UP, true);
    expect_to_be_true(input_binding_capture(&captured));
    expect_should_be(KEY_UP, captured.code);
    expect_should_be(KEYMAP_MODIFIER_SHIFT_BIT, captured.modifiers);
    input_process_focus_lost();
    input_update(0);

    // Rebinding W keeps "forward".
    captured.modifiers = 0;
    expect_to_be_true(input_action_rebind(map, test.move, 0, captured));
    expect_float_to_be(1.0f, input_action_binding_get(map, test.move, 0)->scale.y);
    input_action_unbind_all(map, test.save);

    const char* path = "input_actions_test.tmp";
    b8 saved = input_action_map_save(map, path);
    INPUT_ACTION_MAP expected = *map;

    // Defaults again, plus an action the file doesn't know.
    actions_begin();
    INPUT_ACTION added = input_action_add(map, "added_later", INPUT_ACTION_BUTTON, SET_GAME);
    input_action_bind(map, added, input_binding_key(KEY_Q, 0, 1, 0));
    b8 loaded = input_action_map_load(map, path);
    remove(path);
    expect_to_be_true(saved);
    expect_to_be_true(loaded);
    for (u32 action = 0; action < expected.action_count; ++action) {
        u32 count = input_action_binding_count(&expected, (INPUT_ACTION)action);
        expect_should_be(count, input_action_binding_count(map, (INPUT_ACTION)action));
        for (u32 i = 0; i < count; ++i) {
            const INPUT_BINDING* a = input_action_binding_get(&expected, (INPUT_ACTION)action, i);
            const INPUT_BINDING* b = input_action_binding_get(map, (INPUT_ACTION)action, i);
            expect_to_be_true((a->source == b->source && a->code == b->code && a->hand == b->hand && a->modifiers == b->modifiers));
            expect_to_be_true((a->scale.x == b->scale.x && a->scale.y == b->scale.y && a->dead_zone == b->dead_zone));
        }
    }
    expect_should_be(0, input_action_binding_count(map, test.save));
    expect_should_be(1, input_action_binding_count(map, added));
    actions_end();
    return true;
}

static u8 test_limits(void) {
    actions_begin();
    INPUT_ACTION_MAP* map = &test.map;
    PRINT_DEBUG("Note: The following errors are intentionally caused by this test.");
    expect_should_be(INPUT_ACTION_INVALID, input_action_add(map, "jump", INPUT_ACTION_BUTTON, 0));
    expect_should_be(INPUT_ACTION_INVALID, input_action_add(map, "two words", INPUT_ACTION_BUTTON, 0));
    expect_should_be(INPUT_ACTION_INVALID, input_action_add(map, "", INPUT_ACTION_BUTTON, 0));
    expect_should_be(INPUT_ACTION_INVALID, input_action_add(map, "a_name_that_is_longer_than_the_limit", INPUT_ACTION_BUTTON, 0));
    expect_to_be_false(input_action_bind(map, INPUT_ACTION_INVALID, input_binding_key(KEY_A, 0, 1, 0)));
    expect_to_be_false(input_action_bind(map, test.jump, input_binding_key(KEYS_MAX_KEYS, 0, 1, 0)));
    while (map->action_count < INPUT_MAX_ACTIONS) {
        char name[16];
        snprintf(name, sizeof(name), "extra_%u", map->action_count);
        input_action_add(map, name, INPUT_ACTION_BUTTON, 0);
    }
    expect_should_be(INPUT_ACTION_INVALID, input_action_add(map, "one_more", INPUT_ACTION_BUTTON, 0));
    INPUT_ACTION last = (INPUT_ACTION)(INPUT_MAX_ACTIONS - 1);
    while (input_action_bind(map, last, input_binding_key(KEY_K, 0, 1, 0))) {
    }
    expect_should_be(INPUT_MAX_ACTION_BINDINGS, map->binding_count);
    input_process_key(KEY_K, true);
    tick();
    expect_to_be_true(input_action_just_pressed(&test.snapshot, last));
    expect_to_be_false(input_action_down(&test.snapshot, INPUT_ACTION_INVALID));
    actions_end();
    return true;
}

// A snapshot filled by hand, as from a network packet or an AI, reads the same.
static u8 test_snapshot_by_hand(void) {
    INPUT_ACTION_SNAPSHOT snapshot = {0};
    Vector2 one = {{{1.0f, 0.0f}}};
    Vector2 zero = {{{0.0f, 0.0f}}};
    input_action_snapshot_begin(&snapshot, 50);
    input_action_set(&snapshot, 3, true, one);
    expect_to_be_true(input_action_just_pressed(&snapshot, 3));
    input_action_snapshot_begin(&snapshot, 51);
    input_action_set(&snapshot, 3, true, one);
    expect_to_be_true((input_action_down(&snapshot, 3) && !input_action_just_pressed(&snapshot, 3) && !input_action_just_released(&snapshot, 3)));
    input_action_snapshot_begin(&snapshot, 52);  // not set: at rest
    expect_to_be_true(input_action_just_released(&snapshot, 3));
    input_action_set(&snapshot, 3, false, zero);
    expect_to_be_true(input_action_just_released(&snapshot, 3));
    expect_should_be(52, snapshot.tick);
    return true;
}

static u8 test_actions_replay(void) {
    actions_begin();
    static u64 pressed[200], down[200];
    static Vector2 moves[200];
    input_record_start();
    tick();
    static const E_KEYS keys[] = {KEY_SPACE, KEY_S, KEY_LCONTROL, KEY_W, KEY_A, KEY_D};
    u32 seed = 3;
    for (u32 i = 0; i < 200; ++i) {
        for (u32 n = 0; n < 3; ++n) {
            seed = seed * 1664525u + 1013904223u;
            input_process_key(keys[(seed >> 8) % 6], ((seed >> 16) & 1) != 0);
        }
        input_process_mouse_wheel(0, (f32)((seed >> 20) % 3) - 1.0f);
        input_action_map_update(&test.map, &test.snapshot);
        pressed[i] = test.snapshot.pressed;
        down[i] = test.snapshot.down;
        moves[i] = input_action_vector2(&test.snapshot, test.move);
        input_update(0);
    }
    INPUT_RECORDING recording;
    input_record_stop(&recording);

    actions_begin();
    tick();
    input_replay_start(&recording);
    for (u32 i = 0; i < 200; ++i) {
        input_frame_begin(0);
        input_action_map_update(&test.map, &test.snapshot);
        expect_to_be_true((pressed[i] == test.snapshot.pressed && down[i] == test.snapshot.down));
        Vector2 move = input_action_vector2(&test.snapshot, test.move);
        expect_to_be_true((moves[i].x == move.x && moves[i].y == move.y));
        input_update(0);
    }
    input_replay_stop();
    input_recording_destroy(&recording);
    actions_end();
    return true;
}

void input_action_register_tests(void) {
    test_manager_register_test(test_button, "Actions: buttons with several sources, and taps");
    test_manager_register_test(test_values, "Actions: directions, mouse movement and the wheel");
    test_manager_register_test(test_wheel, "Actions: slow, fast and sideways scrolling");
    test_manager_register_test(test_analog, "Actions: dead zones and triggers as buttons");
    test_manager_register_test(test_modifiers, "Actions: Ctrl+S doesn't trigger S");
    test_manager_register_test(test_sets, "Actions: sets stack, override and block");
    test_manager_register_test(test_suspended, "Actions: input the UI uses doesn't trigger them");
    test_manager_register_test(test_binding_text, "Actions: bindings as text");
    test_manager_register_test(test_rebind_and_files, "Actions: rebinding, saving and loading");
    test_manager_register_test(test_limits, "Actions: limits and wrong names");
    test_manager_register_test(test_snapshot_by_hand, "Actions: snapshots filled without a map");
    test_manager_register_test(test_actions_replay, "Actions: a replay gives the same actions");
}
