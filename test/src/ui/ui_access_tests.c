// What a screen reader on the desktop gets from the engine-drawn UI, and what it can do in it.
#include "ui_access_tests.h"
#ifdef YUI_YWMAA
#include "../test_manager.h"
#include "../expect.h"

#include <core/ymemory.h>
#include <string.h>
#include <ui/ui_access.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#define MAX_NODES 256

static UI_CONTEXT g_context;
static UI_ACCESS_NODE g_nodes[MAX_NODES];
static u32 g_count;

static struct {
    b8 is_open, is_on, menu_open;
    i32 tab, quality;
    f32 volume, number;
    u32 applied, disabled_clicks;
    char name[32];
} g_state;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 10.0f, 20.0f}}};
}

static void access_frame(void) {
    const char* tabs[2] = {"One", "Two"};
    const char* items[2] = {"Low", "High"};
    ui_begin_frame(800, 600);
    ui_panel_begin("panel", 0);
    ui_tabs("tabs", &g_state.tab, tabs, 2);
    if (ui_button("\xEE\x80\x80 Apply##a")) g_state.applied++;  // an icon before the text
    ui_last_box()->tooltip = "Saves everything";
    if (ui_button("Off")) g_state.disabled_clicks++;
    ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
    ui_label("Volume");
    ui_slider("volume", &g_state.volume, 0.0f, 1.0f);
    ui_dropdown("Quality##q", &g_state.quality, items, 2);
    ui_switch("Sounds", &g_state.is_on);
    ui_number_input("Amount", &g_state.number, 0.0f, 10.0f, 1.0f);
    ui_text_input("Name", g_state.name, sizeof(g_state.name));
    ui_label("Changes all the time")->aria = UI_ARIA_HIDDEN;
    if (ui_tree_item_begin("Root", &g_state.is_open, false)) {
        ui_tree_item_begin("Leaf", 0, true);
        ui_tree_item_end();
    }
    ui_panel_end();
    ui_end_frame();
    g_count = ui_access_nodes_build(2.0f, g_nodes, MAX_NODES);
}

static b8 access_begin(void) {
    yzero_memory(&g_state, sizeof(g_state));
    g_state.is_open = true;
    g_state.volume = 0.5f;
    if (!ui_context_create(&(UI_CONFIG){.measure_text = measure}, &g_context)) return false;
    ui_context_set_current(&g_context);
    access_frame();
    access_frame();
    return true;
}

static void access_end(void) {
    ui_context_set_current(0);
    ui_context_destroy(&g_context);
}

static const UI_ACCESS_NODE* node_get(E_UI_ACCESS_ROLE role, const char* name) {
    for (u32 i = 0; i < g_count; ++i) {
        const UI_ACCESS_NODE* node = &g_nodes[i];
        if (node->role == role && node->name_length == strlen(name) && !memcmp(node->name, name, node->name_length)) return node;
    }
    return 0;
}

static u32 focused_count(void) {
    u32 count = 0;
    for (u32 i = 0; i < g_count; ++i) count += (g_nodes[i].state & UI_ACCESS_FOCUSED) != 0;
    return count;
}

static u8 access_nodes() {
    expect_to_be_true(access_begin());
    // Parents come first, and an ID is there once.
    for (u32 i = 0; i < g_count; ++i) {
        expect_to_be_true(g_nodes[i].parent == UI_ACCESS_NO_PARENT || g_nodes[i].parent < i);
        for (u32 j = 0; j < i; ++j) expect_to_be_true(g_nodes[i].id != g_nodes[j].id);
    }
    const UI_ACCESS_NODE* node = node_get(UI_ACCESS_BUTTON, "Apply");
    expect_to_be_true(node != 0);
    expect_to_be_true((node->state & (UI_ACCESS_CAN_PRESS | UI_ACCESS_CAN_FOCUS)) == (UI_ACCESS_CAN_PRESS | UI_ACCESS_CAN_FOCUS));
    expect_to_be_true(node->description_length == 16 && memcmp(node->description, "Saves everything", 16) == 0);
    const UI_BOX* box = ui_box_from_id(node->id);
    expect_float_to_be(box->rect.y * 2.0f, node->rect.y);
    expect_float_to_be(box->rect.w * 2.0f, node->rect.w);
    node = node_get(UI_ACCESS_BUTTON, "Off");
    expect_to_be_true(node && (node->state & UI_ACCESS_DISABLED));

    node = node_get(UI_ACCESS_TAB, "One");
    expect_to_be_true(node && (node->state & UI_ACCESS_SELECTED) && g_nodes[node->parent].role == UI_ACCESS_TAB_LIST);
    node = node_get(UI_ACCESS_SLIDER, "Volume");
    expect_to_be_true(node && node->has_range && (node->state & UI_ACCESS_CAN_PRESS) == 0);
    expect_float_to_be(0.5f, node->number);
    expect_float_to_be(1.0f, node->max);
    node = node_get(UI_ACCESS_COMBO_BOX, "Quality");
    expect_to_be_true(node && node->value_length == 3 && memcmp(node->value, "Low", 3) == 0);
    expect_to_be_true((node->state & (UI_ACCESS_CAN_EXPAND | UI_ACCESS_EXPANDED)) == UI_ACCESS_CAN_EXPAND);
    node = node_get(UI_ACCESS_SWITCH, "Sounds");
    expect_to_be_true(node && (node->state & (UI_ACCESS_CAN_CHECK | UI_ACCESS_CHECKED)) == UI_ACCESS_CAN_CHECK);
    node = node_get(UI_ACCESS_TREE_ITEM, "Root");
    expect_to_be_true(node && (node->state & UI_ACCESS_EXPANDED));
    expect_to_be_true(node_get(UI_ACCESS_TREE_ITEM, "Leaf") != 0);
    expect_to_be_true(node_get(UI_ACCESS_TEXT, "Changes all the time") == 0);
    // The text in a button is its name, not one more thing to read.
    expect_to_be_true(node_get(UI_ACCESS_TEXT, "Off") == 0);
    expect_should_be(0, focused_count());
    // Too little room: as many as fit, still with their parents.
    expect_should_be(5, ui_access_nodes_build(1.0f, g_nodes, 5));
    access_end();
    return true;
}

static u8 access_actions() {
    expect_to_be_true(access_begin());
    const UI_ID apply = node_get(UI_ACCESS_BUTTON, "Apply")->id;
    ui_access_action(UI_ACCESS_ACTION_PRESS, apply, 0.0f);
    access_frame();
    access_frame();
    expect_should_be(1, g_state.applied);
    expect_should_be(1, focused_count());
    expect_to_be_true((node_get(UI_ACCESS_BUTTON, "Apply")->state & UI_ACCESS_FOCUSED) != 0);

    ui_access_action(UI_ACCESS_ACTION_PRESS, node_get(UI_ACCESS_BUTTON, "Off")->id, 0.0f);
    ui_access_action(UI_ACCESS_ACTION_PRESS, 12345, 0.0f);  // another UI's
    ui_access_action(UI_ACCESS_ACTION_PRESS, 0, 0.0f);
    access_frame();
    expect_should_be(0, g_state.disabled_clicks);
    expect_should_be(1, g_state.applied);

    ui_access_action(UI_ACCESS_ACTION_PRESS, node_get(UI_ACCESS_SWITCH, "Sounds")->id, 0.0f);
    access_frame();
    access_frame();
    expect_to_be_true(g_state.is_on);
    expect_to_be_true((node_get(UI_ACCESS_SWITCH, "Sounds")->state & UI_ACCESS_CHECKED) != 0);

    const UI_ID slider = node_get(UI_ACCESS_SLIDER, "Volume")->id;
    ui_access_action(UI_ACCESS_ACTION_SET_VALUE, slider, 0.25f);
    access_frame();
    access_frame();
    expect_float_to_be(0.25f, g_state.volume);
    ui_access_action(UI_ACCESS_ACTION_INCREASE, slider, 0.0f);
    access_frame();
    access_frame();
    expect_to_be_true(g_state.volume > 0.25f);
    ui_access_action(UI_ACCESS_ACTION_SET_VALUE, slider, 7.0f);  // out of its range
    access_frame();
    access_frame();
    expect_to_be_true(g_state.volume <= 1.0f);

    // A dropdown: what is in its list, and where Enter would choose.
    ui_access_action(UI_ACCESS_ACTION_PRESS, node_get(UI_ACCESS_COMBO_BOX, "Quality")->id, 0.0f);
    access_frame();
    access_frame();
    access_frame();
    expect_to_be_true((node_get(UI_ACCESS_COMBO_BOX, "Quality")->state & UI_ACCESS_EXPANDED) != 0);
    const UI_ACCESS_NODE* option = node_get(UI_ACCESS_OPTION, "High");
    expect_to_be_true(option != 0);
    ui_access_action(UI_ACCESS_ACTION_PRESS, option->id, 0.0f);
    access_frame();
    access_frame();
    expect_should_be(1, g_state.quality);
    expect_to_be_true(node_get(UI_ACCESS_OPTION, "High") == 0);
    access_end();
    return true;
}

static u8 access_text_field() {
    expect_to_be_true(access_begin());
    expect_to_be_false(node_get(UI_ACCESS_TEXT_INPUT, "Name")->has_caret);
    ui_access_action(UI_ACCESS_ACTION_FOCUS, node_get(UI_ACCESS_TEXT_INPUT, "Name")->id, 0.0f);
    access_frame();
    ui_event_char('a');
    ui_event_char(0xE9);  // two bytes
    ui_event_char('b');
    access_frame();
    access_frame();
    const UI_ACCESS_NODE* node = node_get(UI_ACCESS_TEXT_INPUT, "Name");
    expect_to_be_true(node->has_caret);
    expect_should_be(4, node->value_length);
    expect_should_be(4, node->caret);
    ui_event_key(UI_KEY_LEFT, 0);
    ui_event_key(UI_KEY_LEFT, UI_MODIFIER_SHIFT);
    access_frame();
    access_frame();
    node = node_get(UI_ACCESS_TEXT_INPUT, "Name");
    expect_should_be(1, node->caret);
    expect_should_be(3, node->anchor);
    access_end();
    return true;
}

void ui_access_register_tests() {
    test_manager_register_test(access_nodes, "UI screen reader: roles, names, states, parents");
    test_manager_register_test(access_actions, "UI screen reader: pressing, focusing, setting values");
    test_manager_register_test(access_text_field, "UI screen reader: text and caret of a field");
}
#endif
