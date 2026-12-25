#ifdef YUI_YWMAA
// The language changes while the UI is used: every widget has to stay the same one.
#include "ui_language_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <core/language.h>
#include <string.h>
#include <ui/ui_color_picker.h>
#include <ui/ui_core.h>
#include <ui/ui_html.h>
#include <ui/ui_widgets.h>

//START Languages
static const LANGUAGE english = {.code = "en", .entry_count = 14, .entries = (const TEXT_ENTRY[]){
    {"t.apply", "Apply"}, {"t.check", "Check"}, {"t.high", "High"}, {"t.leaf", "Leaf"}, {"t.low", "Low"}, {"t.menu", "Menu"}, {"t.name", "Name"},
    {"t.radio", "Radio"}, {"t.section", "Section"}, {"t.switch", "Switch"}, {"t.tree", "Tree"}, {"t.volume", "Volume"}, {"t.window", "Window"}, {"ui.close", "Close"}}};
static const LANGUAGE arabic = {.code = "ar", .is_rtl = true, .entry_count = 14, .entries = (const TEXT_ENTRY[]){
    {"t.apply", "تطبيق"}, {"t.check", "تفعيل"}, {"t.high", "عالية"}, {"t.leaf", "ورقة"}, {"t.low", "منخفضة"}, {"t.menu", "القائمة"}, {"t.name", "الاسم"},
    {"t.radio", "خيار"}, {"t.section", "قسم"}, {"t.switch", "مفتاح"}, {"t.tree", "شجرة"}, {"t.volume", "مستوى الصوت"}, {"t.window", "نافذة"}, {"ui.close", "إغلاق"}}};

static void language_change(const char* code) {
    language_set(code);
    ui_direction_set(language_current()->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);
}
//END Languages

//START Screen
static UI_CONTEXT context;
static UI_HTML_STATE html;
static TEST_POINTER pointer;
static struct {
    b8 check, on, section, tree, window, modal;
    i32 radio, chosen, tab;
    f32 volume;
    u32 clicks, menu_clicks;
    char name[32];
    Vector2 position;
    UI_BOX *apply, *slider, *field, *scroll, *dropdown, *window_box, *menu_item, *tabs;
} s;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 20.0f}}};
}

static void screen_build(void) {
    ui_panel_begin("panel", 0)->size[UI_AXIS_X] = UI_FIXED(400);
    const char* tabs[2] = {text_get("t.low"), text_get("t.high")};
    ui_tabs("tabs", &s.tab, tabs, 2);
    s.tabs = &context.boxes[ui_last_box()->parent];
    if (ui_button_key(TEXT_KEY("t.apply"))) s.clicks++;
    s.apply = ui_last_box();
    if (ui_context_menu_begin("context", 0)) {
        if (ui_menu_item_key(TEXT_KEY("t.menu"), 0)) s.menu_clicks++;
        s.menu_item = ui_last_box();
        if (ui_submenu_begin_key(TEXT_KEY("t.section"))) ui_submenu_end();
        ui_menu_end();
    }
    ui_checkbox_key(TEXT_KEY("t.check"), &s.check);
    ui_radio_key(TEXT_KEY("t.radio"), &s.radio, 1);
    ui_switch_key(TEXT_KEY("t.switch"), &s.on);
    if (ui_collapsible_begin_key(TEXT_KEY("t.section"), &s.section)) ui_collapsible_end();
    if (ui_tree_item_begin_key(TEXT_KEY("t.tree"), &s.tree, false)) {
        ui_tree_item_begin_key(TEXT_KEY("t.leaf"), 0, true);
        ui_tree_item_end();
    }
    ui_label(text_get("t.volume"));
    ui_slider("volume", &s.volume, 0.0f, 1.0f);
    s.slider = ui_last_box();
    ui_label(text_get("t.name"));
    ui_text_input("name", s.name, sizeof(s.name));
    s.field = ui_last_box();
    ui_dropdown("quality", &s.chosen, tabs, 2);
    s.dropdown = ui_last_box();
    s.scroll = ui_scroll_begin("scroll", 60.0f);
    for (u32 i = 0; i < 20; ++i) ui_label(text_get("t.name"));
    ui_scroll_end();
    ui_panel_end();
    if (s.window && ui_window_begin_ex(text_get("t.window"), &(UI_WINDOW_CONFIG){.position = &s.position, .open = &s.window, .key = "window"})) {
        ui_label(text_get("t.name"));
        ui_window_end();
        s.window_box = ui_box_from_id(ui_id_from_label("window"));
    }
    if (ui_modal_begin_key("modal", text_get("t.window"), &s.modal)) ui_modal_end();
}

static void frame(void) {
    test_pointer_set(&pointer);
    ui_begin_frame(1000.0f, 800.0f);
    screen_build();
    ui_toasts_build();
    ui_end_frame();
}

static void frames(u32 count) {
    while (count--) frame();
}

static void press(const UI_BOX* box, f32 across) {
    pointer.pointer_present = pointer.pointer_down = true;
    pointer.pointer = (Vector2){{{box->rect.x + box->rect.w * across, box->rect.y + box->rect.h * 0.5f}}};
    frame();
}

static void release(void) {
    pointer.pointer_down = false;
    frame();
}

static void screen_begin(E_UI_BACKEND backend) {
    memset(&s, 0, sizeof(s));
    s.section = s.tree = s.window = true;
    s.volume = 0.5f;
    s.position = (Vector2){{{500, 100}}};
    pointer = (TEST_POINTER){.delta_time = 0.016f};
    language_remove_all();
    language_add(&english);
    language_add(&arabic);
    language_change("en");
    ui_words_set(text_get_or);
    ui_context_create(&(UI_CONFIG){.measure_text = measure, .default_backend = backend}, &context);
    ui_context_set_current(&context);
    if (backend == UI_BACKEND_HTML) ui_html_create(context.box_capacity, &html);
}

static void screen_end(void) {
    if (html.nodes) ui_html_destroy(&html);
    ui_context_destroy(&context);
    ui_words_set(0);
    ui_direction_set(UI_DIRECTION_LTR);
    language_remove_all();
}

static u32 ids_get(UI_ID* ids, u32 capacity) {
    u32 count = 0;
    for (u32 i = 1; i < context.box_capacity && count < capacity; ++i) {
        if (context.boxes[i].id) ids[count++] = context.boxes[i].id;
    }
    return count;
}
//END Screen

//START Keys
static u8 ui_language_ids(void) {
    screen_begin(UI_BACKEND_RENDERED);
    s.modal = true;
    ui_toast(UI_TOAST_INFO, "Toast", 100.0f);
    frames(3);
    static UI_ID before[512], after[512];
    const u32 count = ids_get(before, 512);
    expect_to_be_true(count > 60 && count < 512);
    language_change("ar");
    frame();
    // The same boxes at the same places in the pool: none was made or removed.
    expect_should_be(count, ids_get(after, 512));
    expect_to_be_true(!memcmp(before, after, count * sizeof(UI_ID)));
    expect_should_be(0, context.duplicate_id_count);
    expect_to_be_true(s.apply->text_length == strlen("تطبيق") && !memcmp(s.apply->text, "تطبيق", s.apply->text_length));
    screen_end();
    return true;
}

static void keys_build(void) {
    ui_push_id_u64(1);
    s.apply = ui_box_make("Delete##row", 0);
    ui_pop_id();
    ui_push_id_u64(1);
    s.menu_clicks = ui_id_from_label("Delete##row") == s.apply->id && ui_id_from_label("Remove##row") != s.apply->id;
    ui_pop_id();
    ui_button_key("save", "Save");
    s.clicks = ui_last_box()->id == ui_id_from_label("save") && ui_last_box()->text_length == 4;
}

// Labels keep the IDs they had, and a key is the ID of a label like it.
static u8 ui_language_labels(void) {
    screen_begin(UI_BACKEND_RENDERED);
    ui_begin_frame(100, 100);
    keys_build();
    ui_end_frame();
    expect_to_be_true(s.menu_clicks && s.clicks);
    screen_end();
    return true;
}
//END Keys

//START State
static u8 ui_language_state(void) {
    screen_begin(UI_BACKEND_RENDERED);
    frames(2);

    // A slider that is dragged goes on, also when the pointer moves afterwards.
    press(s.slider, 0.5f);
    frame();
    language_change("ar");
    frames(2);
    expect_to_be_true(ui_box_signal(s.slider).pressed);
    pointer.pointer.x = s.slider->rect.x + s.slider->rect.w * 0.8f;
    frame();
    expect_to_be_true(s.volume > 0.15f && s.volume < 0.25f);  // in Arabic it grows from the right
    release();
    expect_to_be_false(ui_box_signal(s.slider).pressed);

    // A press on a button whose text changes is a click.
    press(s.apply, 0.5f);
    language_change("en");
    frame();
    pointer.pointer.x = s.apply->rect.x + 5.0f;
    release();
    expect_should_be(1, s.clicks);

    // Typing goes on where the caret was.
    press(s.field, 0.5f);
    release();
    ui_event_char('a');
    ui_event_char('c');
    frame();
    ui_event_key(UI_KEY_LEFT, 0);
    frame();
    const UI_ID field = ui_focus_get();
    expect_to_be_true(field == s.field->id);
    language_change("ar");
    frames(2);
    expect_to_be_true(ui_focus_get() == field);
    ui_event_char('b');
    frame();
    expect_to_be_true(!strcmp(s.name, "abc"));

    // Scrolled content stays where it is.
    ui_scroll_set(s.scroll, 0.0f, 90.0f);
    frame();
    language_change("en");
    frames(2);
    expect_float_to_be(90.0f, s.scroll->scroll[UI_AXIS_Y]);

    // An open list stays open, and a click still chooses.
    press(s.dropdown, 0.5f);
    release();
    expect_to_be_true(context.popup_depth == 1);
    language_change("ar");
    frames(2);
    expect_to_be_true(context.popup_depth == 1);
    const UI_BOX* option = 0;
    for (u32 i = 1; i < context.box_capacity; ++i) {
        const UI_BOX* box = &context.boxes[i];
        if (box->id && box->aria == UI_ARIA_OPTION && !memcmp(box->text, "عالية", box->text_length)) option = box;
    }
    expect_to_be_true(option);
    press(option, 0.5f);
    release();
    expect_should_be(1, s.chosen);
    expect_should_be(0, context.popup_depth);

    // So does a menu.
    press(s.field, 0.5f);
    release();
    pointer.pointer.x = s.apply->rect.x + 5.0f;
    pointer.pointer.y = s.apply->rect.y + 5.0f;
    frame();
    pointer.right_down = true;
    frame();
    pointer.right_down = false;
    frames(2);
    expect_to_be_true(context.popup_depth == 1);
    language_change("en");
    frames(2);
    expect_to_be_true(context.popup_depth == 1);
    press(s.menu_item, 0.5f);
    release();
    expect_should_be(1, s.menu_clicks);
    screen_end();
    return true;
}

static u8 ui_language_direction(void) {
    screen_begin(UI_BACKEND_RENDERED);
    ui_toast(UI_TOAST_INFO, "Toast", 100.0f);
    frames(2);
    expect_to_be_false(ui_box_is_rtl(s.apply));
    const f32 left = s.apply->rect.x;
    language_change("ar");
    frames(2);
    expect_to_be_true(ui_box_is_rtl(s.apply) && ui_box_is_rtl(s.window_box));
    expect_to_be_true(s.apply->rect.x > left);
    expect_float_to_be(500.0f, s.window_box->rect.x);  // a window stays where it was put
    for (u32 i = 1; i < context.box_capacity; ++i) {
        const UI_BOX* box = &context.boxes[i];
        if (box->id && box->aria == UI_ARIA_STATUS) expect_to_be_true(box->rect.x < 100.0f);  // in the other corner
    }
    // The next tab is the one on the left.
    const UI_BOX* tab = &context.boxes[s.tabs->first_child];
    expect_to_be_true(tab->aria == UI_ARIA_TAB && context.boxes[tab->next_sibling].rect.x < tab->rect.x);
    ui_event_box_key(tab->id, UI_KEY_RIGHT);
    frame();
    expect_should_be(0, s.tab);
    ui_event_box_key(tab->id, UI_KEY_LEFT);
    frame();
    expect_should_be(1, s.tab);
    // A panel can still have its own.
    ui_begin_frame(1000, 800);
    UI_BOX* panel = ui_panel_begin("other", 0);
    panel->layout.direction = UI_DIRECTION_LTR;
    const b8 is_rtl = ui_box_is_rtl(panel);
    ui_panel_end();
    ui_end_frame();
    expect_to_be_false(is_rtl);
    screen_end();
    return true;
}
//END State

//START HTML
// No element is made, moved or removed, only texts and styles are sent.
static u8 ui_language_html(void) {
    screen_begin(UI_BACKEND_HTML);
    frame();
    ui_html_diff(&html, &context);
    frame();
    expect_should_be(0, ui_html_diff(&html, &context));
    language_change("ar");
    frame();
    const u32 size = ui_html_diff(&html, &context) / 4;
    expect_to_be_true(size > 0);
    u32 texts = 0, others = 0, rtl = 0;
    const u32* words = (const u32*)html.commands;
    for (u32 i = 0; i < size;) {
        const u32 op = words[i];
        texts += op == UI_HTML_OP_SET_TEXT;
        others += op != UI_HTML_OP_SET_TEXT && op != UI_HTML_OP_SET_STYLE && op != UI_HTML_OP_SET_ARIA;
        if (op == UI_HTML_OP_SET_ARIA) {
            i += 7 + (words[i + 6] + 3) / 4;
            continue;
        }
        if (op != UI_HTML_OP_SET_TEXT && op != UI_HTML_OP_SET_STYLE) break;
        char css[1024] = {0};
        const u32 length = words[i + 2];
        if (op == UI_HTML_OP_SET_STYLE) memcpy(css, &words[i + 3], length < sizeof(css) - 1 ? length : sizeof(css) - 1);
        rtl += strstr(css, "direction:rtl;") != 0;
        i += 3 + (length + 3) / 4;
    }
    expect_should_be(0, others);
    expect_to_be_true(texts > 20);
    expect_should_be(2, rtl);  // the panel and the window. What is in them inherits it
    screen_end();
    return true;
}
//END HTML

//START Words
static u8 ui_language_words(void) {
    expect_to_be_true(!strcmp(ui_word("ui.close", "Close"), "Close"));
    screen_begin(UI_BACKEND_RENDERED);
    language_change("ar");
    expect_to_be_true(!strcmp(ui_word("ui.close", "Close"), "إغلاق"));
    expect_to_be_true(!strcmp(ui_word("ui.hue", "Hue"), "Hue"));  // not translated
    screen_end();
    return true;
}
//END Words

void ui_language_register_tests(void) {
    test_manager_register_test(ui_language_ids, "UI language: every widget keeps its ID when the language changes.");
    test_manager_register_test(ui_language_labels, "UI language: labels have the IDs they had, and keys those of labels.");
    test_manager_register_test(ui_language_state, "UI language: drags, presses, typing, scrolling and open menus go on.");
    test_manager_register_test(ui_language_direction, "UI language: the program's direction is for everything.");
    test_manager_register_test(ui_language_html, "UI language: HTML gets only texts and styles.");
    test_manager_register_test(ui_language_words, "UI language: the UI's own words are asked for.");
}
#endif
