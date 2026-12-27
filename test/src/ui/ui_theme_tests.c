#ifdef YUI_YWMAA
// Themes and opacity for a part of the UI, without a GPU or fonts.
#include "ui_theme_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <string.h>
#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_draw.h>
#include <ui/ui_html.h>
#include <ui/ui_widgets.h>

//START Helpers
static UI_CONTEXT g_context;
static TEST_POINTER g_pointer;

static void theme_begin(E_UI_BACKEND backend) {
    ui_context_create(&(UI_CONFIG){.default_backend = backend}, &g_context);
    ui_context_set_current(&g_context);
    g_pointer = (TEST_POINTER){.delta_time = 0.016f};
}

static const UI_BOX* box_find(const char* label) {
    for (u32 i = 1; i < g_context.box_capacity; ++i) {
        const UI_BOX* box = &g_context.boxes[i];
        if (box->id != UI_ID_NONE && box->label && strings_equal(box->label, label)) return box;
    }
    return 0;
}

static b8 colors_equal(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

// The commands with this operation, and the text of the last one.
static u32 commands_find(const UI_HTML_STATE* html, u32 size, u32 wanted, u32* out_handle, char* out_text, u32 capacity) {
    const u32* words = (const u32*)html->commands;
    u32 count = 0;
    for (u32 i = 0; i < size / 4;) {
        u32 op = words[i], length = 0, next = 0;
        switch (op) {
            case UI_HTML_OP_CREATE: case UI_HTML_OP_SET_FLAGS: case UI_HTML_OP_SET_CHECKED: next = 3; break;
            case UI_HTML_OP_REMOVE: case UI_HTML_OP_FOCUS: next = 2; break;
            case UI_HTML_OP_INSERT: case UI_HTML_OP_SET_SCROLL: next = 4; break;
            case UI_HTML_OP_SET_RANGE: next = 6; break;
            case UI_HTML_OP_SET_ARIA: next = 7 + (words[i + 6] + 3) / 4; break;
            default: length = words[i + 2]; next = 3 + (length + 3) / 4; break;
        }
        if (op == wanted) {
            count++;
            if (out_handle) *out_handle = words[i + 1];
            if (out_text) {
                u32 n = length < capacity - 1 ? length : capacity - 1;
                memcpy(out_text, &words[i + 3], n);
                out_text[n] = 0;
            }
        }
        i += next;
    }
    return count;
}
//END Helpers

static u8 theme_push_and_pop(void) {
    const UI_THEME light = ui_theme_default_light(), dark = ui_theme_default_dark();
    ui_theme_set(&dark);
    theme_begin(UI_BACKEND_RENDERED);
    ui_begin_frame(800, 600);
    const UI_THEME* program = ui_theme_get();
    ui_theme_push(&light);
    const UI_THEME* pushed = ui_theme_get();
    expect_to_be_true(pushed != program && colors_equal(pushed->text, light.text));
    ui_button("light");
    ui_theme_push(&dark);
    ui_button("dark");
    ui_theme_pop();
    // The same theme again isn't copied again, and pointers stay valid.
    for (u32 i = 0; i < 1000; ++i) {
        ui_theme_push(&light);
        expect_to_be_true(ui_theme_get() == pushed);
        ui_theme_pop();
    }
    // The program's theme changes behind the pushed one.
    ui_theme_set(&light);
    ui_theme_set(&dark);
    expect_to_be_true(ui_theme_get() == pushed && colors_equal(pushed->text, light.text));

    // Another instance doesn't see it.
    UI_CONTEXT other;
    ui_context_create(&(UI_CONFIG){0}, &other);
    ui_context_set_current(&other);
    ui_begin_frame(100, 100);
    expect_to_be_true(ui_theme_get() == program);
    ui_end_frame();
    ui_context_destroy(&other);
    ui_context_set_current(&g_context);

    ui_theme_pop();
    expect_to_be_true(ui_theme_get() == program);
    ui_button("after");
    // More than there is room for still balances.
    for (u32 i = 0; i < UI_MAX_THEMES + 1; ++i) ui_theme_push(&light);
    for (u32 i = 0; i < UI_MAX_THEMES + 1; ++i) ui_theme_pop();
    expect_to_be_true(ui_theme_get() == program);
    ui_theme_push(&light);  // reported, and gone in the next frame
    ui_end_frame();
    expect_to_be_true(ui_theme_get() == program);
    expect_to_be_true(colors_equal(box_find("light")->style.text_color, light.button_text));
    expect_to_be_true(colors_equal(box_find("dark")->style.text_color, dark.button_text));
    expect_to_be_true(colors_equal(box_find("after")->style.text_color, dark.button_text));
    expect_to_be_true(box_find("light")->theme == pushed && !box_find("after")->theme);
    ui_context_destroy(&g_context);
    return true;
}

// Toasts and drag previews are built after the theme was popped, tooltips may be.
static u8 theme_of_popups(void) {
    UI_THEME light = ui_theme_default_light();
    light.transition_rate = 1000.0f;
    theme_begin(UI_BACKEND_RENDERED);
    for (u32 i = 0; i < 6; ++i) {
        test_pointer_set(&g_pointer);
        ui_begin_frame(800, 600);
        ui_theme_push(&light);
        ui_button("source");
        UI_BOX* source = ui_last_box();
        source->size[UI_AXIS_X] = source->size[UI_AXIS_Y] = UI_FIXED(100);
        if (i == 0) ui_toast(UI_TOAST_INFO, "Light", 5.0f);
        ui_drag_source(source, 1, 1, "Preview");
        ui_theme_pop();
        ui_tooltip("Tip");
        ui_button("other");
        ui_toasts_build();
        ui_drag_preview();
        ui_end_frame();
        if (i == 2) {
            expect_to_be_true(colors_equal(box_find("##tooltip")->style.background, light.tooltip_bg));
            expect_float_to_be(1.0f, box_find("source")->hot_t);  // at once: the theme's rate
        }
        g_pointer.pointer_present = true;
        g_pointer.pointer = (Vector2){{{i < 4 ? 50.0f : 80.0f, 50.0f}}};
        g_pointer.pointer_down = i >= 3;
    }
    expect_to_be_true(colors_equal(box_find("##toast")->style.background, light.tooltip_bg));
    expect_to_be_true(colors_equal(box_find("##drag_preview")->style.background, light.tooltip_bg));
    ui_context_destroy(&g_context);
    return true;
}

static u8 theme_html(void) {
    const UI_THEME light = ui_theme_default_light();
    UI_HTML_STATE html;
    theme_begin(UI_BACKEND_HTML);
    ui_html_create(g_context.box_capacity, &html);
    char text[2048];
    // 0-1: a light panel, 2: its shape changes, 3: it is dark again, 4-5: dark.
    for (u32 i = 0; i < 6; ++i) {
        ui_begin_frame(800, 600);
        if (i < 3) ui_theme_push(&light);
        UI_BOX* panel = ui_panel_begin("panel", 0);
        if (i == 2) panel->style.corner_radius = 20.0f;
        ui_button("button");
        ui_panel_end();
        if (i < 3) ui_theme_pop();
        ui_end_frame();
        u32 handle = 0, size = ui_html_diff(&html, &g_context);
        u32 count = commands_find(&html, size, UI_HTML_OP_SET_THEME, &handle, text, sizeof(text));
        if (i == 0) {  // the page's, and the panel's, which the button inherits
            expect_should_be(2, count);
            expect_should_be((u32)(panel - g_context.boxes), handle);
            expect_to_be_true(strstr(text, "--ui-accent:rgba(46,117,230,1);") != 0);
        } else {
            expect_should_be(i == 3 ? 1 : 0, count);
            if (i == 3) expect_should_be(0, (u32)strlen(text));
        }
    }
    ui_html_destroy(&html);
    ui_context_destroy(&g_context);
    return true;
}

//START Density
// Only the sizes change, and UI_DENSITY_NONE brings back those of the default theme.
static u8 density_keeps_look(void) {
    const UI_THEME before = ui_theme_default_light();
    UI_THEME theme = before;
    ui_theme_density_set(&theme, UI_DENSITY_TOUCH);
    expect_float_to_be(44.0f, theme.control_height);
    expect_float_to_be(16.0f, theme.font_size);
    expect_to_be_true(colors_equal(before.accent, theme.accent) && colors_equal(before.window_shadow.color, theme.window_shadow.color));
    expect_float_to_be(before.corner_radius, theme.corner_radius);
    expect_float_to_be(before.border_width, theme.border_width);
    expect_float_to_be(before.transition_rate, theme.transition_rate);
    ui_theme_density_set(&theme, UI_DENSITY_COMPACT);
    expect_float_to_be(24.0f, theme.control_height);
    ui_theme_density_set(&theme, UI_DENSITY_COUNT);  // there is no such density: nothing happens
    expect_float_to_be(24.0f, theme.control_height);
    ui_theme_density_set(&theme, UI_DENSITY_NONE);
    expect_to_be_true(memcmp(&before, &theme, sizeof(theme)) == 0);
    return true;
}

static b8 g_open = true, g_on = true;
static f32 g_volume = 0.0f;
static void density_widgets(void) {
    static const char* const items[] = {"a", "b"};
    static i32 chosen = 0;
    ui_button("button");
    ui_checkbox("checkbox", &g_on);
    ui_switch("switch", &g_on);
    ui_radio("radio", &chosen, 0);
    ui_slider("slider", &g_volume, 0.0f, 1.0f);
    ui_dropdown("dropdown", &chosen, items, 2);
    ui_tabs("tabs", &chosen, items, 2);
    if (ui_collapsible_begin("section", &g_open)) ui_collapsible_end();
    if (ui_tree_item_begin("tree", &g_open, false)) ui_tree_item_end();
}

// Both at once, and a touch changes nothing by itself.
static u8 density_two_at_once(void) {
    UI_THEME compact = ui_theme_default_dark(), touch = compact;
    ui_theme_set(&compact);
    ui_theme_density_set(&compact, UI_DENSITY_COMPACT);
    ui_theme_density_set(&touch, UI_DENSITY_TOUCH);
    theme_begin(UI_BACKEND_RENDERED);
    for (u32 frame = 0; frame < 3; ++frame) {
        g_pointer.pointer_is_touch = true;
        g_pointer.pointer_present = g_pointer.pointer_down = frame == 1;
        test_pointer_set(&g_pointer);
        ui_begin_frame(800, 2000);
        for (u32 i = 0; i < 2; ++i) {
            ui_theme_push(i ? &touch : &compact);
            UI_BOX* column = ui_column_begin(i ? "touch" : "compact");
            column->size[UI_AXIS_X] = UI_FIXED(300);
            density_widgets();
            ui_column_end();
            ui_theme_pop();
        }
        ui_button("own");
        ui_end_frame();
        u32 pressed[2] = {0, 0};
        const UI_BOX* compact_column = box_find("compact");
        const UI_BOX* touch_column = box_find("touch");
        for (u32 i = 1; i < g_context.box_capacity; ++i) {
            const UI_BOX* box = &g_context.boxes[i];
            if (box->id == UI_ID_NONE || !(box->flags & UI_BOX_FLAG_CLICKABLE)) continue;
            const b8 is_touch = ui_box_is_inside(box->id, touch_column->id);
            if (!is_touch && !ui_box_is_inside(box->id, compact_column->id)) continue;
            pressed[is_touch]++;
            expect_float_to_be(is_touch ? 44.0f : 24.0f, box->rect.h);
        }
        expect_should_be(10, pressed[0]);  // two tabs
        expect_should_be(10, pressed[1]);
        expect_float_to_be(18.0f, box_find("own")->style.font_size);
    }
    ui_context_destroy(&g_context);
    return true;
}

// The square of a checkbox comes with its style, and only where there is a density.
static u8 density_html(void) {
    UI_THEME touch = ui_theme_default_dark();
    ui_theme_density_set(&touch, UI_DENSITY_TOUCH);
    UI_HTML_STATE html;
    char text[2048];
    for (u32 i = 0; i < 2; ++i) {
        theme_begin(UI_BACKEND_HTML);
        ui_html_create(g_context.box_capacity, &html);
        ui_begin_frame(800, 600);
        if (i) ui_theme_push(&touch);
        ui_panel_begin("panel", 0);
        ui_checkbox("checkbox", &g_on);
        ui_panel_end();
        if (i) ui_theme_pop();
        ui_end_frame();
        const u32 size = ui_html_diff(&html, &g_context);
        expect_should_be(2, commands_find(&html, size, UI_HTML_OP_SET_STYLE, 0, text, sizeof(text)));
        expect_to_be_true((strstr(text, "--ui-mark:24px;") != 0) == i);
        expect_to_be_true((strstr(text, "min-height:44px;") != 0) == i);
        expect_to_be_true(strstr(text, "gap:8px;") != 0);
        ui_html_destroy(&html);
        ui_context_destroy(&g_context);
    }
    return true;
}
//END Density

static UI_BOX* solid(UI_BOX* box, Color color) {
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(50);
    box->style.background = color;
    return box;
}

static u8 opacity_drawn(void) {
    const Color red = {{{1.0f, 0.0f, 0.0f, 1.0f}}};
    theme_begin(UI_BACKEND_RENDERED);
    UI_DRAW_LIST list;
    ui_draw_list_create(64, &list);
    UI_DRAW_CONFIG config = {.viewport_width = 800, .viewport_height = 600};
    ui_begin_frame(800, 600);
    UI_BOX* outer = solid(ui_box_begin("outer", 0), red);
    ui_box_opacity_set(outer, 0.5f);
    outer->style.shadow = (UI_SHADOW){.color = red, .blur = 4.0f, .spread = 3.0f};
    outer->style.corner_radius = 8.0f;
    UI_BOX* inner = solid(ui_box_begin("inner", 0), red);
    ui_box_opacity_set(inner, 0.5f);
    ui_box_gradient_set(inner, UI_GRADIENT_DOWN, red, red);
    UI_BOX* popup = solid(ui_box_make("popup", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_POPUP), red);
    popup->layout.float_anchor = UI_FLOAT_WINDOW;
    ui_box_end();
    ui_box_end();
    solid(ui_box_make("after", 0), red);
    ui_end_frame();
    ui_draw_build(&g_context, &config, &list);
    expect_should_be(5, list.quad_count);  // shadow, outer, inner, after, popup
    expect_should_be(1, list.batch_count);
    const UI_VERTEX* v = list.vertices;
    expect_float_to_be(0.5f, v[0].color.a);
    expect_float_to_be(3.0f, v[0].border_color.z);  // the shadow still knows its box
    expect_float_to_be(8.0f, v[0].border_color.w);
    expect_float_to_be(0.5f, v[4].color.a);
    expect_float_to_be(1.0f, v[4].color.r);
    expect_float_to_be(0.25f, v[8].color.a);
    expect_float_to_be(0.25f, v[8].color.r);  // alpha is multiplied in
    expect_float_to_be(1.0f, v[12].color.a);
    expect_float_to_be(0.25f, v[16].color.a);
    ui_draw_list_destroy(&list);
    ui_context_destroy(&g_context);
    return true;
}

static u8 opacity_html(void) {
    UI_HTML_STATE html;
    theme_begin(UI_BACKEND_HTML);
    ui_html_create(g_context.box_capacity, &html);
    char text[2048];
    for (u32 i = 0; i < 4; ++i) {
        ui_begin_frame(800, 600);
        UI_BOX* panel = ui_panel_begin("panel", 0);
        ui_box_opacity_set(panel, i < 2 ? 0.5f : 1.0f);
        ui_box_make("child", 0);
        UI_BOX* popup = ui_box_make("popup", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_POPUP);
        popup->layout.float_anchor = UI_FLOAT_BELOW;
        ui_box_opacity_set(popup, 0.5f);
        ui_panel_end();
        ui_end_frame();
        u32 size = ui_html_diff(&html, &g_context);
        u32 count = commands_find(&html, size, UI_HTML_OP_SET_STYLE, 0, text, sizeof(text));
        // The popup is in the top layer, where the page doesn't fade it with the panel.
        const u32 expected[] = {3, 0, 2, 0};
        expect_should_be(expected[i], count);
        if (i == 0) expect_to_be_true(strstr(text, "opacity:0.25;") != 0);
        if (i == 2) expect_to_be_true(strstr(text, "opacity:0.5;") != 0);
    }
    ui_html_destroy(&html);
    ui_context_destroy(&g_context);
    return true;
}

void ui_theme_register_tests(void) {
    test_manager_register_test(theme_push_and_pop, "UI theme: push and pop, per instance");
    test_manager_register_test(theme_of_popups, "UI theme: tooltips, toasts and drag previews");
    test_manager_register_test(theme_html, "UI theme: sent to the page where it starts");
    test_manager_register_test(density_keeps_look, "UI density: changes sizes and keeps the look");
    test_manager_register_test(density_two_at_once, "UI density: Compact and Touch at once, never by itself");
    test_manager_register_test(density_html, "UI density: sent to the page");
    test_manager_register_test(opacity_drawn, "UI opacity: every quad of a box and what is in it");
    test_manager_register_test(opacity_html, "UI opacity: CSS, also for popups");
}
#endif
