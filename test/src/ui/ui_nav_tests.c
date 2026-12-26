// Using UIs with a gamepad: from its buttons to navigation actions, and what those do in this UI.
#include "ui_nav_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ymemory.h>
#include <string.h>

#ifndef YUI_STANDALONE  // the engine reads the gamepad, so test/ui_standalone leaves this out
#include <input/input.h>
#include <input/input_action.h>
#include <ui/ui_gamepad.h>

//START From buttons to actions
#define BIT(button) (1u << (button))
static const INPUT_GAMEPAD_INFO pad_info = {.name = "Test pad"};

static void pads_begin(void) {
    INPUT_STATE* old = input_state_get_current();
    if (old) input_state_destroy(old);
    input_state_set_current(input_state_create());
    input_process_gamepad_connected(0, &pad_info);
}

static UI_FRAME_EVENT pad_events[UI_GAMEPAD_MAX_EVENTS];
static Vector2 pad_scroll;

// One frame with these buttons held and these axes, or 0 for sticks at rest.
static u32 pad_frame(UI_GAMEPAD* gamepad, u32 buttons, const f32* axes) {
    static const f32 at_rest[GAMEPAD_AXIS_COUNT] = {0};
    input_process_gamepad(0, buttons, axes ? axes : at_rest);
    u32 count = ui_gamepad_update(gamepad, 0.05f, pad_events, &pad_scroll);
    input_update(0);
    return count;
}

static u8 nav_from_gamepad() {
    pads_begin();
    UI_GAMEPAD gamepad = {0};
    expect_should_be(0, pad_frame(&gamepad, 0, 0));
    expect_should_be(1, pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_SOUTH), 0));
    expect_should_be(UI_NAV_ACTIVATE, pad_events[0].nav);
    for (u32 i = 0; i < 20; ++i) expect_should_be(0, pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_SOUTH), 0));  // doesn't repeat
    expect_should_be(1, pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_EAST), 0));
    expect_should_be(UI_NAV_CANCEL, pad_events[0].nav);

    // The directional pad repeats: after 0.4 seconds, then every 0.1.
    expect_should_be(1, pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_DPAD_DOWN), 0));
    expect_should_be(UI_NAV_DOWN, pad_events[0].nav);
    expect_to_be_false(pad_events[0].repeat);
    u32 repeats = 0;
    for (u32 i = 0; i < 7; ++i) repeats += pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_DPAD_DOWN), 0);
    expect_should_be(0, repeats);
    for (u32 i = 0; i < 10; ++i) repeats += pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_DPAD_DOWN), 0);
    expect_to_be_true(repeats >= 4 && repeats <= 6);
    expect_should_be(0, pad_frame(&gamepad, 0, 0));

    // The stick: up is positive, one way at a time, and it doesn't flicker around the edge.
    f32 axes[GAMEPAD_AXIS_COUNT] = {0.3f, 0.9f};
    expect_should_be(1, pad_frame(&gamepad, 0, axes));
    expect_should_be(UI_NAV_UP, pad_events[0].nav);
    axes[1] = 0.45f;
    expect_should_be(0, pad_frame(&gamepad, 0, axes));
    axes[1] = 0.6f;
    expect_should_be(0, pad_frame(&gamepad, 0, axes));
    axes[1] = 0.0f;
    expect_should_be(0, pad_frame(&gamepad, 0, axes));

    f32 trigger[GAMEPAD_AXIS_COUNT] = {0};
    trigger[GAMEPAD_AXIS_RIGHT_TRIGGER] = 1.0f;
    trigger[GAMEPAD_AXIS_RIGHT_Y] = -1.0f;
    expect_should_be(1, pad_frame(&gamepad, 0, trigger));
    expect_should_be(UI_NAV_INCREASE, pad_events[0].nav);
    expect_float_to_be(-1.0f, pad_scroll.y);
    expect_should_be(1, pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_LEFT_SHOULDER), 0));
    expect_should_be(UI_NAV_TAB_PREV, pad_events[0].nav);
    input_state_destroy(input_state_get_current());
    return true;
}

// The game's actions while a UI has the gamepad.
static u8 nav_keeps_buttons_from_game() {
    pads_begin();
    INPUT_ACTION_MAP map;
    INPUT_ACTION_SNAPSHOT snapshot = {0};
    input_action_map_init(&map);
    INPUT_ACTION jump = input_action_add(&map, "jump", INPUT_ACTION_BUTTON, 0);
    input_action_bind(&map, jump, input_binding_gamepad(GAMEPAD_BUTTON_EAST, 1, 0));
    UI_GAMEPAD gamepad = {0};

    input_gamepads_suspend(true);
    pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_EAST), 0);
    input_action_map_update(&map, &snapshot);
    expect_to_be_false(input_action_down(&snapshot, jump));
    // East closed the UI. It is still held, which isn't a press for the game.
    input_gamepads_suspend(false);
    input_action_map_update(&map, &snapshot);
    expect_to_be_false(input_action_down(&snapshot, jump));
    pad_frame(&gamepad, 0, 0);
    input_action_map_update(&map, &snapshot);
    pad_frame(&gamepad, BIT(GAMEPAD_BUTTON_EAST), 0);
    input_action_map_update(&map, &snapshot);
    expect_to_be_true(input_action_down(&snapshot, jump));
    input_state_destroy(input_state_get_current());
    return true;
}
//END From buttons to actions
#endif  // YUI_STANDALONE

#ifdef YUI_YWMAA
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

//START A screen like the testbed's settings
static UI_CONTEXT g_context;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 10.0f, 20.0f}}};
}

static struct {
    i32 tab, quality, filtered;
    f32 volume;
    f32 number;
    b8 checked, notes_open, modal_open;
    u32 applied, rows_clicked, menu_items, submits;
    char name[32];
} g_screen;

static UI_ID g_tabs, g_apply, g_notes, g_volume, g_quality, g_check, g_text, g_list, g_name, g_rows, g_filtered, g_number, g_side;

static void screen_build(void) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->size[UI_AXIS_X] = UI_FIXED(400);
    const char* tabs[3] = {"One", "Two", "Three"};
    ui_tabs("tabs", &g_screen.tab, tabs, 3);
    g_tabs = ui_last_box()->id;
    if (g_screen.tab == 0) {
        ui_row_begin("row");
        if (ui_button("Apply")) g_screen.applied++;
        g_apply = ui_last_box()->id;
        if (ui_context_menu_begin("apply_menu", 0)) {
            if (ui_menu_item("First")) g_screen.menu_items += 1;
            if (ui_menu_item("Second")) g_screen.menu_items += 10;
            ui_menu_end();
        }
        // Another box each time, in the same place.
        if (ui_button(g_screen.notes_open ? "Hide" : "Show")) g_screen.notes_open = !g_screen.notes_open;
        g_notes = ui_last_box()->id;
        ui_row_end();
        ui_slider("volume", &g_screen.volume, 0.0f, 1.0f);
        g_volume = ui_last_box()->id;
        const char* qualities[3] = {"Low", "Medium", "High"};
        ui_dropdown("quality", &g_screen.quality, qualities, 3);
        g_quality = ui_last_box()->id;
        ui_checkbox("Check", &g_screen.checked);
        g_check = ui_last_box()->id;
        // Nothing in it can have focus.
        ui_scroll_begin("text", 60.0f);
        g_text = ui_box_parent()->id;
        for (u32 i = 0; i < 5; ++i) {
            ui_push_id_u64(i);
            ui_label("Line");
            ui_pop_id();
        }
        ui_scroll_end();
        if (ui_text_input("name", g_screen.name, sizeof(g_screen.name)) & UI_TEXT_INPUT_SUBMITTED) g_screen.submits++;
        g_name = ui_last_box()->id;
    } else if (g_screen.tab == 1) {
        UI_VLIST_RANGE range = ui_vlist_begin("rows", 50, 24.0f, 100.0f);
        g_list = ui_box_parent()->id;
        for (u32 i = range.first; i < range.last; ++i) {
            ui_push_id_u64(i);
            if (ui_button("Row")) g_screen.rows_clicked += i;
            ui_last_box()->size[UI_AXIS_Y] = UI_FIXED(24.0f);
            if (i == 3) g_rows = ui_last_box()->id;
            ui_pop_id();
        }
        ui_vlist_end();
        ui_button("Below");
    } else {
        const char* items[4] = {"Apple", "Banana", "Cherry", "Date"};
        ui_combo("fruit", &g_screen.filtered, items, 4);
        g_filtered = ui_last_box()->id;
        ui_number_input("number", &g_screen.number, 0.0f, 10.0f, 1.0f);
        g_number = ui_last_box()->id;
    }
    ui_panel_end();

    UI_BOX* side = ui_panel_begin("side", 0);
    side->flags |= UI_BOX_FLAG_FLOATING;
    side->layout.float_offset = (Vector2){{{500.0f, 300.0f}}};
    ui_button("Side");
    g_side = ui_last_box()->id;
    ui_panel_end();

    if (ui_modal_begin("Sure?", &g_screen.modal_open)) {
        ui_button("Yes");
        ui_modal_end();
    }
}

static void screen_frame(void) {
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(800.0f, 600.0f);
    screen_build();
    ui_end_frame();
}

static void nav(E_UI_NAV_ACTION action) {
    ui_nav_action(action);
    screen_frame();
    screen_frame();  // what changed is laid out, and lost focus is found
}

static void screen_begin(void) {
    ui_context_create(&(UI_CONFIG){.measure_text = measure}, &g_context);
    ui_context_set_current(&g_context);
    yzero_memory(&g_screen, sizeof(g_screen));
    screen_frame();
    nav(UI_NAV_BEGIN);
}
//END A screen like the testbed's settings

static b8 has_focus(UI_ID id) {
    return id != UI_ID_NONE && ui_focus_get() == id;
}

static u8 nav_moves_focus() {
    screen_begin();
    expect_should_not_be(0, ui_focus_get());  // the first tab
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_apply));
    nav(UI_NAV_LEFT);  // nothing there
    expect_to_be_true(has_focus(g_apply));
    nav(UI_NAV_RIGHT);
    expect_to_be_true(has_focus(g_notes));
    nav(UI_NAV_LEFT);
    expect_to_be_true(has_focus(g_apply));
    nav(UI_NAV_ACTIVATE);
    expect_should_be(1, g_screen.applied);

    // Its label changes with the press, so it becomes another box: focus stays in its place.
    nav(UI_NAV_RIGHT);
    UI_ID before = g_notes;
    nav(UI_NAV_ACTIVATE);
    expect_to_be_true(g_screen.notes_open);
    expect_to_be_true(before != g_notes);
    expect_to_be_true(has_focus(g_notes));
    nav(UI_NAV_ACTIVATE);
    expect_to_be_false(g_screen.notes_open);

    // To another panel and back.
    nav(UI_NAV_RIGHT);
    expect_to_be_true(has_focus(g_side));
    nav(UI_NAV_LEFT);
    expect_to_be_false(has_focus(g_side));

    // Going back ends it, and the next time it begins where it was.
    UI_ID last = ui_focus_get();
    expect_to_be_false(ui_nav_ended());
    nav(UI_NAV_CANCEL);
    expect_to_be_true(ui_nav_ended());
    expect_to_be_false(ui_nav_ended());
    expect_should_be(0, ui_focus_get());
    nav(UI_NAV_BEGIN);
    expect_to_be_true(has_focus(last));
    nav(UI_NAV_END);
    expect_should_be(0, ui_focus_get());
    expect_to_be_false(ui_nav_ended());
    ui_context_destroy(&g_context);
    return true;
}

// A short row to the left of the focus comes before the wide one under it.
static u8 nav_visits_every_row() {
    screen_begin();
    UI_ID ids[3];  // to the right, short, wide
    f32 value = 0.0f;
    for (u32 frame = 0; frame < 4; ++frame) {
        if (frame == 2) ui_focus_set(ids[0]);
        if (frame == 3) ui_nav_action(UI_NAV_DOWN);
        ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
        ui_begin_frame(800.0f, 600.0f);
        UI_BOX* panel = ui_panel_begin("rows", 0);
        panel->size[UI_AXIS_X] = UI_FIXED(400);
        ui_row_begin("top");
        ui_box_make("space", 0)->size[UI_AXIS_X] = UI_FIXED(200);
        ui_button("Right");
        ids[0] = ui_last_box()->id;
        ui_row_end();
        ui_button("Short");
        ids[1] = ui_last_box()->id;
        ui_slider("wide", &value, 0.0f, 1.0f);
        ids[2] = ui_last_box()->id;
        ui_panel_end();
        ui_end_frame();
    }
    expect_to_be_true(has_focus(ids[1]));
    ui_context_destroy(&g_context);
    return true;
}

static u8 nav_changes_values() {
    screen_begin();
    nav(UI_NAV_DOWN);
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_volume));
    nav(UI_NAV_INCREASE);
    nav(UI_NAV_RIGHT);
    expect_float_to_be(0.1f, g_screen.volume);
    nav(UI_NAV_DECREASE);
    expect_float_to_be(0.05f, g_screen.volume);
    expect_to_be_true(has_focus(g_volume));

    // A dropdown: opens at what is selected, goes back without choosing, and gives focus back.
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_quality));
    nav(UI_NAV_ACTIVATE);
    nav(UI_NAV_DOWN);
    nav(UI_NAV_CANCEL);
    expect_should_be(0, g_screen.quality);
    expect_to_be_true(has_focus(g_quality));
    expect_to_be_false(ui_nav_ended());
    nav(UI_NAV_ACTIVATE);
    nav(UI_NAV_DOWN);
    nav(UI_NAV_LEFT);  // doesn't leave the menu
    nav(UI_NAV_ACTIVATE);
    expect_should_be(1, g_screen.quality);
    expect_to_be_true(has_focus(g_quality));

    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_check));
    nav(UI_NAV_ACTIVATE);
    expect_to_be_true(g_screen.checked);

    // Triggers and shoulders change the tab from anywhere, and focus goes with it.
    nav(UI_NAV_INCREASE);
    expect_should_be(1, g_screen.tab);
    nav(UI_NAV_TAB_NEXT);
    expect_should_be(2, g_screen.tab);
    nav(UI_NAV_TAB_NEXT);  // the last one
    expect_should_be(2, g_screen.tab);

    // A dropdown with a filter: opening it doesn't choose at once.
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_filtered));
    nav(UI_NAV_ACTIVATE);
    expect_should_not_be(0, ui_popup_top());
    nav(UI_NAV_DOWN);
    nav(UI_NAV_DOWN);
    nav(UI_NAV_ACTIVATE);
    expect_should_be(2, g_screen.filtered);
    expect_to_be_true(has_focus(g_filtered));
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_number));
    nav(UI_NAV_INCREASE);
    nav(UI_NAV_INCREASE);
    nav(UI_NAV_DECREASE);
    expect_float_to_be(1.0f, g_screen.number);
    nav(UI_NAV_TAB_PREV);
    expect_should_be(1, g_screen.tab);
    ui_context_destroy(&g_context);
    return true;
}

static u8 nav_scrolls() {
    screen_begin();
    for (u32 i = 0; i < 5; ++i) nav(UI_NAV_DOWN);
    // Text that scrolls gets focus itself, scrolls to its end, and then focus moves on.
    expect_to_be_true(has_focus(g_text));
    nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_text));
    expect_to_be_true(ui_box_from_id(g_text)->scroll[UI_AXIS_Y] > 1.0f);
    for (u32 i = 0; i < 6 && has_focus(g_text); ++i) nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_name));

    // All rows of a list are reached, though only a few are built at a time.
    nav(UI_NAV_TAB_NEXT);
    nav(UI_NAV_DOWN);
    for (u32 i = 0; i < 30; ++i) nav(UI_NAV_DOWN);
    nav(UI_NAV_ACTIVATE);
    expect_should_be(30, g_screen.rows_clicked);
    f32 scroll = ui_box_from_id(g_list)->scroll[UI_AXIS_Y];
    expect_to_be_true(scroll > 600.0f);

    // The stick scrolls without moving focus.
    UI_ID focused = ui_focus_get();
    ui_nav_scroll_set((Vector2){{{0.0f, 1.0f}}});
    screen_frame();
    ui_nav_scroll_set((Vector2){0});
    expect_to_be_true(ui_box_from_id(g_list)->scroll[UI_AXIS_Y] < scroll);
    expect_to_be_true(has_focus(focused));
    ui_context_destroy(&g_context);
    return true;
}

static u8 nav_text_menu_modal() {
    screen_begin();
    // Moving over a text field doesn't bring up the on-screen keyboard; activating it does.
    UI_TEXT_INPUT_REQUEST request;
    for (u32 i = 0; i < 20 && !has_focus(g_name); ++i) nav(UI_NAV_DOWN);
    expect_to_be_true(has_focus(g_name));
    expect_to_be_false(ui_text_input_request_get(&request));
    nav(UI_NAV_ACTIVATE);
    expect_to_be_true(ui_text_input_request_get(&request));
    ui_event_char('a');
    ui_event_char('b');
    nav(UI_NAV_LEFT);  // the caret, not the focus
    expect_to_be_true(has_focus(g_name));
    ui_event_char('c');
    screen_frame();
    expect_should_be(0, strcmp(g_screen.name, "acb"));
    nav(UI_NAV_CANCEL);
    expect_to_be_false(ui_text_input_request_get(&request));
    expect_to_be_true(has_focus(g_name));
    nav(UI_NAV_ACTIVATE);
    nav(UI_NAV_ACTIVATE);
    expect_should_be(1, g_screen.submits);
    expect_to_be_false(ui_text_input_request_get(&request));

    // A context menu starts on its first item.
    for (u32 i = 0; i < 20 && !has_focus(g_apply) && !has_focus(g_notes); ++i) nav(UI_NAV_UP);
    if (has_focus(g_notes)) nav(UI_NAV_LEFT);
    expect_to_be_true(has_focus(g_apply));
    nav(UI_NAV_MENU);
    expect_should_not_be(0, ui_popup_top());
    nav(UI_NAV_DOWN);
    nav(UI_NAV_ACTIVATE);
    expect_should_be(10, g_screen.menu_items);
    expect_should_be(0, g_screen.applied);
    expect_should_be(0, ui_popup_top());
    expect_to_be_true(has_focus(g_apply));

    // Focus can't leave a modal, and going back closes it.
    g_screen.modal_open = true;
    screen_frame();
    screen_frame();
    UI_ID modal = ui_popup_top();
    for (u32 i = 0; i < 3; ++i) {
        expect_to_be_true(ui_box_is_inside(ui_focus_get(), modal));
        nav(UI_NAV_DOWN);
    }
    nav(UI_NAV_CANCEL);
    expect_to_be_false(g_screen.modal_open);
    expect_to_be_true(has_focus(g_apply));
    expect_to_be_false(ui_nav_ended());

    // The keyboard's Escape too, wherever the focus was before.
    g_screen.modal_open = true;
    ui_focus_set(g_number);
    screen_frame();
    screen_frame();
    ui_event_key(UI_KEY_ESCAPE, 0);
    screen_frame();
    screen_frame();
    expect_to_be_false(g_screen.modal_open);
    expect_should_be(0, ui_popup_top());
    ui_context_destroy(&g_context);
    return true;
}
#endif  // YUI_YWMAA

void ui_nav_register_tests() {
#ifndef YUI_STANDALONE
    test_manager_register_test(nav_from_gamepad, "UI gamepad: from buttons and sticks to actions");
    test_manager_register_test(nav_keeps_buttons_from_game, "UI gamepad: the game doesn't see what a UI used");
#endif
#ifdef YUI_YWMAA
    test_manager_register_test(nav_moves_focus, "UI gamepad: moving focus, going back");
    test_manager_register_test(nav_visits_every_row, "UI gamepad: down visits every row");
    test_manager_register_test(nav_changes_values, "UI gamepad: slider, dropdowns, tabs, number");
    test_manager_register_test(nav_scrolls, "UI gamepad: scrolling and long lists");
    test_manager_register_test(nav_text_menu_modal, "UI gamepad: text, context menu, modal");
#endif
}
