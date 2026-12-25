#ifdef YUI_YWMAA
// Windows, messages, scrolling and the small controls, without a GPU or fonts.
#include "ui_widget_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <string.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <ui/ui_core.h>
#include <ui/ui_dock.h>
#include <ui/ui_html.h>
#include <ui/ui_widgets.h>

//START Helpers
static UI_CONTEXT g_context;
static TEST_POINTER g_pointer;
static UI_HTML_STATE g_html;

// 10 units per byte, 20 high, no wrapping.
static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 10.0f, 20.0f}}};
}

static void widgets_begin(E_UI_BACKEND backend) {
    ui_context_create(&(UI_CONFIG){.measure_text = measure, .default_backend = backend}, &g_context);
    ui_context_set_current(&g_context);
    if (backend == UI_BACKEND_HTML) ui_html_create(g_context.box_capacity, &g_html);
    g_pointer = (TEST_POINTER){.delta_time = 0.016f};
}

static void widgets_end(void) {
    if (g_html.nodes) ui_html_destroy(&g_html);
    ui_context_destroy(&g_context);
}

typedef void (*PFN_build)(void);

static void frame(PFN_build build) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(800.0f, 600.0f);
    build();
    ui_toasts_build();
    ui_end_frame();
}

static void point_at(f32 x, f32 y) {
    g_pointer.pointer_present = true;
    g_pointer.pointer = (Vector2){{{x, y}}};
}

static void press(PFN_build build, f32 x, f32 y) {
    point_at(x, y);
    g_pointer.pointer_down = true;
    frame(build);
}

static void release(PFN_build build) {
    g_pointer.pointer_down = false;
    frame(build);
}

static void click(PFN_build build, const UI_BOX* box) {
    press(build, box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f);
    release(build);
}

// The place of a box in the drawing order, or 0xFFFFFFFF.
static u32 order_of(const UI_BOX* box) {
    u32 count;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        if (&g_context.boxes[items[i].box] == box) return i;
    }
    return 0xFFFFFFFFu;
}
static u32 g_vibrated[3];  // by E_UI_HAPTIC

static void count_haptic(void* user_data, E_UI_HAPTIC haptic) {
    (void)user_data;
    g_vibrated[haptic]++;
}

static void vibrated_reset(void) {
    yzero_memory(g_vibrated, sizeof(g_vibrated));
}

// Since the last call.
static b8 vibrated_all(u32 ticks, u32 presses, u32 long_presses) {
    const b8 is_right = g_vibrated[UI_HAPTIC_TICK] == ticks && g_vibrated[UI_HAPTIC_PRESS] == presses && g_vibrated[UI_HAPTIC_LONG_PRESS] == long_presses;
    if (!is_right) PRINT_ERROR("Vibrated %u, %u, %u times instead of %u, %u, %u.", g_vibrated[0], g_vibrated[1], g_vibrated[2], ticks, presses, long_presses);
    vibrated_reset();
    return is_right;
}

static b8 vibrated(u32 presses, u32 long_presses) {
    return vibrated_all(0, presses, long_presses);
}

static b8 ticked(u32 ticks) {
    return vibrated_all(ticks, 0, 0);
}

//END Helpers

//START Controls
static i32 g_option;
static b8 g_switch, g_section_open, g_section_shown;
static UI_BOX *g_low, *g_high, *g_switch_box, *g_header;

static void build_controls(void) {
    ui_radio("Low", &g_option, 0);
    g_low = ui_last_box();
    ui_radio("High", &g_option, 1);
    g_high = ui_last_box();
    ui_switch("Sounds", &g_switch);
    g_switch_box = ui_last_box();
    g_section_shown = ui_collapsible_begin("Section", &g_section_open);
    if (g_section_shown) {
        ui_label("Content");
        ui_collapsible_end();
    }
}

static u8 ui_small_controls(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_option = 0;
    g_switch = g_section_open = false;
    frame(build_controls);
    click(build_controls, g_high);
    expect_should_be(1, g_option);
    click(build_controls, g_low);
    expect_should_be(0, g_option);
    click(build_controls, g_switch_box);
    expect_to_be_true(g_switch);
    click(build_controls, g_switch_box);
    expect_to_be_false(g_switch);
    expect_to_be_false(g_section_shown);
    press(build_controls, g_switch_box->rect.x + 10.0f, g_switch_box->rect.y + g_switch_box->rect.h + 15.0f);
    release(build_controls);
    expect_to_be_true(g_section_open);
    frame(build_controls);
    expect_to_be_true(g_section_shown);
    // Nothing moves by itself once the transitions are over.
    for (u32 i = 0; i < 60; ++i) frame(build_controls);
    expect_to_be_true(ui_next_frame_delay() == UI_FRAME_DELAY_NONE);
    widgets_end();
    return true;
}

static void build_busy(void) { ui_progress("busy", -1.0f); }

static u8 ui_busy_controls_redraw(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    frame(build_busy);
    expect_to_be_true(ui_next_frame_delay() < 0.2f);
    widgets_end();
    return true;
}

static u8 ui_reduced_motion(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    ui_motion_reduce_set(true);
    g_switch = false;
    frame(build_controls);
    click(build_controls, g_switch_box);
    expect_to_be_true(g_switch);
    frame(build_controls);
    frame(build_controls);
    expect_to_be_true(g_switch_box->value_t == 1.0f && g_switch_box->hot_t == 1.0f && g_switch_box->active_t == 0.0f);
    expect_to_be_true(ui_next_frame_delay() == UI_FRAME_DELAY_NONE);
    // Something busy still shows it, but nothing moves.
    frame(build_busy);
    const UI_RECT before = ui_last_box()->rect;
    expect_to_be_true(ui_next_frame_delay() > 0.0f && ui_next_frame_delay() < 0.2f);
    frame(build_busy);
    expect_to_be_true(ui_last_box()->rect.x == before.x && ui_last_box()->rect.w == before.w);
    ui_motion_reduce_set(false);
    widgets_end();
    return true;
}
//END Controls

//START Windows
static Vector2 g_positions[2], g_sizes[2];
static b8 g_second_shown;
static UI_BOX* g_windows[2];
static b8 g_resizable;

static void build_windows(void) {
    static const char* const titles[2] = {"First", "Second"};
    for (u32 i = 0; i < (g_second_shown ? 2u : 1u); ++i) {
        UI_WINDOW_CONFIG config = {.position = &g_positions[i], .size = &g_sizes[i], .is_resizable = g_resizable, .min_size = {{{100.0f, 90.0f}}}};
        if (!ui_window_begin_ex(titles[i], &config)) continue;
        g_windows[i] = &g_context.boxes[ui_box_parent()->parent];
        ui_label("Text");
        ui_window_end();
    }
}

static void windows_begin(E_UI_BACKEND backend, b8 resizable) {
    widgets_begin(backend);
    g_positions[0] = (Vector2){{{100.0f, 100.0f}}};
    g_positions[1] = (Vector2){{{200.0f, 150.0f}}};
    g_sizes[0] = g_sizes[1] = (Vector2){{{200.0f, 150.0f}}};
    g_second_shown = true;
    g_resizable = resizable;
    frame(build_windows);
    frame(build_windows);
}

static u8 ui_window_order(void) {
    windows_begin(UI_BACKEND_RENDERED, true);
    // The newer one is in front, and gets the pointer where they overlap.
    expect_to_be_true(order_of(g_windows[1]) > order_of(g_windows[0]));
    press(build_windows, 250.0f, 200.0f);
    release(build_windows);
    expect_to_be_true(order_of(g_windows[1]) > order_of(g_windows[0]));
    // A press on the other one, not on anything clickable, brings it to the front with all that is in it.
    press(build_windows, 110.0f, 200.0f);
    release(build_windows);
    expect_to_be_true(order_of(g_windows[0]) > order_of(g_windows[1]));
    u32 count;
    ui_draw_order_get(&count);
    expect_should_be(g_windows[0]->layout.float_rank, 2);
    expect_should_be(g_windows[1]->layout.float_rank, 1);
    // By name.
    ui_begin_frame(800.0f, 600.0f);
    ui_window_raise("Second");
    build_windows();
    ui_end_frame();
    expect_to_be_true(order_of(g_windows[1]) > order_of(g_windows[0]));
    // Closed ones are forgotten, and come back in front.
    ui_window_raise_id(g_windows[0]->id);
    g_second_shown = false;
    frame(build_windows);
    expect_should_be(1, g_context.window_count);
    g_second_shown = true;
    frame(build_windows);
    expect_to_be_true(order_of(g_windows[1]) > order_of(g_windows[0]));
    widgets_end();
    return true;
}

static u8 ui_window_resize_rtl(void) {
    windows_begin(UI_BACKEND_RENDERED, true);
    ui_direction_set(UI_DIRECTION_RTL);
    frame(build_windows);
    frame(build_windows);
    // Every edge is still where it is seen: the right one keeps the left one in place.
    press(build_windows, 401.0f, 250.0f);
    expect_should_be(UI_CURSOR_RESIZE_HORIZONTAL, ui_cursor_get());
    press(build_windows, 441.0f, 250.0f);
    release(build_windows);
    expect_float_to_be(240.0f, g_sizes[1].x);
    expect_float_to_be(200.0f, g_positions[1].x);
    press(build_windows, 200.0f, 299.0f);
    expect_should_be(UI_CURSOR_RESIZE_NESW, ui_cursor_get());
    press(build_windows, 170.0f, 319.0f);
    release(build_windows);
    expect_float_to_be(170.0f, g_positions[1].x);
    expect_float_to_be(270.0f, g_sizes[1].x);
    expect_float_to_be(170.0f, g_sizes[1].y);
    ui_direction_set(UI_DIRECTION_LTR);
    widgets_end();
    return true;
}

static u8 ui_window_resize(void) {
    windows_begin(UI_BACKEND_RENDERED, true);
    // The right edge.
    press(build_windows, 401.0f, 250.0f);
    expect_should_be(UI_CURSOR_RESIZE_HORIZONTAL, ui_cursor_get());
    press(build_windows, 441.0f, 270.0f);
    expect_float_to_be(240.0f, g_sizes[1].x);
    expect_float_to_be(150.0f, g_sizes[1].y);
    // No smaller than its minimum, and still under the pointer after coming back.
    press(build_windows, 210.0f, 270.0f);
    expect_float_to_be(100.0f, g_sizes[1].x);
    press(build_windows, 421.0f, 270.0f);
    release(build_windows);
    expect_float_to_be(220.0f, g_sizes[1].x);
    // The top left corner moves the window, and the opposite corner stays.
    press(build_windows, 200.0f, 150.0f);
    expect_should_be(UI_CURSOR_RESIZE_NWSE, ui_cursor_get());
    press(build_windows, 180.0f, 120.0f);
    release(build_windows);
    expect_float_to_be(180.0f, g_positions[1].x);
    expect_float_to_be(120.0f, g_positions[1].y);
    expect_float_to_be(240.0f, g_sizes[1].x);
    expect_float_to_be(180.0f, g_sizes[1].y);
    // A window that fits its content takes the height it has.
    g_sizes[1].y = 0.0f;
    frame(build_windows);
    frame(build_windows);
    f32 bottom = g_windows[1]->rect.y + g_windows[1]->rect.h, height = g_windows[1]->rect.h;
    press(build_windows, 300.0f, bottom + 1.0f);
    press(build_windows, 300.0f, bottom + 31.0f);
    release(build_windows);
    expect_to_be_true(yabs((height + 30.0f > 90.0f ? height + 30.0f : 90.0f) - g_sizes[1].y) < 0.1f);
    // Not below the end of the screen.
    press(build_windows, 300.0f, g_windows[1]->rect.y + g_windows[1]->rect.h + 1.0f);
    press(build_windows, 300.0f, 2000.0f);
    release(build_windows);
    expect_to_be_true(g_windows[1]->rect.y + g_windows[1]->rect.h <= 600.0f);
    // The title bar still moves it.
    Vector2 before = g_positions[1];
    press(build_windows, before.x + 80.0f, before.y + 15.0f);
    press(build_windows, before.x + 90.0f, before.y + 25.0f);
    release(build_windows);
    expect_float_to_be(before.x + 10.0f, g_positions[1].x);
    expect_float_to_be(before.y + 10.0f, g_positions[1].y);
    widgets_end();
    return true;
}

static UI_BOX* find_handle(UI_BOX* window, E_UI_CURSOR cursor, u32 number) {
    for (u32 i = 1; i < g_context.box_capacity; ++i) {
        UI_BOX* box = &g_context.boxes[i];
        if (box->id != UI_ID_NONE && box->style.cursor == cursor && ui_box_is_inside(box->id, window->id) && number-- == 0) return box;
    }
    return 0;
}

static u8 ui_html_windows(void) {
    windows_begin(UI_BACKEND_HTML, true);
    char css[1024];
    ui_html_css_build(g_windows[0], 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:51;") != 0);
    ui_html_css_build(g_windows[1], 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:52;") != 0);
    // The page reports presses.
    ui_event_press(g_windows[0]->id, (Vector2){0}, false);
    frame(build_windows);
    ui_html_css_build(g_windows[0], 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:52;") != 0);

    // The size comes from the page: a drag starts from there.
    ui_event_rect(g_windows[0]->id, (UI_RECT){100.0f, 100.0f, 200.0f, 150.0f});
    frame(build_windows);
    UI_BOX* corner = find_handle(g_windows[0], UI_CURSOR_RESIZE_NWSE, 1);
    expect_should_not_be(0, corner);
    // The cells around the handles let the pointer through, the handles don't.
    const UI_BOX* cell = &g_context.boxes[corner->parent];
    ui_html_css_build(cell, &g_context.boxes[cell->parent], css, sizeof(css));
    expect_to_be_true(strstr(css, "pointer-events:none;") != 0);
    ui_html_css_build(corner, cell, css, sizeof(css));
    expect_to_be_true(strstr(css, "pointer-events:auto;") != 0);
    expect_to_be_true(strstr(css, "cursor:nwse-resize;") != 0);
    for (u32 drag = 0; drag < 2; ++drag) {
        Vector2 before = g_sizes[0];
        ui_event_rect(g_windows[0]->id, (UI_RECT){100.0f, 100.0f, before.x, before.y});
        ui_event_press(corner->id, (Vector2){0}, false);
        ui_event_drag(corner->id, 10.0f, 5.0f);
        frame(build_windows);
        ui_event_drag(corner->id, 10.0f, 5.0f);
        frame(build_windows);
        expect_float_to_be(before.x + 20.0f, g_sizes[0].x);
        expect_float_to_be(before.y + 10.0f, g_sizes[0].y);
    }
    widgets_end();
    return true;
}
//END Windows

//START Toasts
static void build_nothing(void) {}

static u32 toast_boxes(const UI_BOX** out_last) {
    u32 count = 0;
    for (u32 i = 1; i < g_context.box_capacity; ++i) {
        const UI_BOX* box = &g_context.boxes[i];
        if (box->id == UI_ID_NONE || !box->label || !strings_equal(box->label, "##toast")) continue;
        count++;
        if (out_last) *out_last = box;
    }
    return count;
}

static u8 ui_toasts(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    frame(build_nothing);
    ui_toast(UI_TOAST_INFO, "One", 1.0f);
    ui_toast(UI_TOAST_ERROR, "Two", 5.0f);
    ui_toast(UI_TOAST_ERROR, "Two", 5.0f);  // the same again isn't shown twice
    for (u32 i = 0; i < 20; ++i) frame(build_nothing);
    const UI_BOX* last = 0;
    expect_should_be(2, toast_boxes(&last));
    // In the bottom right corner.
    expect_to_be_true(last->rect.x + last->rect.w > 750.0f && last->rect.x + last->rect.w < 800.0f);
    // The next frame is when the first one starts to fade.
    f32 delay = ui_next_frame_delay();
    expect_to_be_true(delay > 0.3f && delay < 1.0f);
    for (u32 i = 0; i < 60; ++i) frame(build_nothing);
    expect_should_be(1, toast_boxes(&last));
    // The empty part of the corner doesn't take the pointer.
    expect_to_be_false(ui_contains_point((Vector2){{{795.0f, 595.0f}}}));
    click(build_nothing, last);
    frame(build_nothing);
    expect_should_be(0, toast_boxes(0));
    // The oldest go when there are too many.
    char text[16];
    for (u32 i = 0; i < UI_MAX_TOASTS + 3; ++i) {
        string_format(text, "Toast %u", i);
        ui_toast(UI_TOAST_INFO, text, 5.0f);
    }
    expect_should_be(UI_MAX_TOASTS, g_context.toast_count);
    expect_to_be_true(strings_equal(g_context.toasts[0].text, "Toast 3"));
    widgets_end();
    return true;
}
//END Toasts

//START Scrolling
static UI_BOX* g_area;
static b8 g_rtl, g_row_clicked;

static void build_area(void) {
    g_area = ui_scroll_area_begin("area", 300.0f, 200.0f);
    if (g_rtl) g_area->layout.direction = UI_DIRECTION_RTL;
    for (u32 i = 0; i < 40; ++i) {
        ui_push_id_u64(i);
        ui_row_begin("row");
        if (ui_button("Button")) g_row_clicked = true;
        UI_BOX* wide = ui_label("wide");
        wide->size[UI_AXIS_X] = UI_FIXED(900.0f);
        ui_row_end();
        ui_pop_id();
    }
    ui_scroll_end();
}

static u8 ui_scroll_both_ways(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    for (u32 rtl = 0; rtl < 2; ++rtl) {
        g_rtl = rtl != 0;
        frame(build_area);
        frame(build_area);
        expect_to_be_true(g_area->content_size[UI_AXIS_X] > 900.0f);
        UI_SCROLLBAR bar, down;
        expect_to_be_true(ui_scrollbar_get(g_area, UI_AXIS_X, &bar));
        expect_to_be_true(ui_scrollbar_get(g_area, UI_AXIS_Y, &down));
        // They don't cover each other.
        expect_to_be_true(g_rtl ? down.track.x + down.track.w <= bar.track.x : bar.track.x + bar.track.w <= down.track.x);
        expect_to_be_true(down.track.y + down.track.h <= bar.track.y);
        expect_should_be(g_rtl, bar.is_reversed);
        // It starts where the text starts.
        expect_to_be_true(yabs((g_rtl ? bar.track.x + bar.travel : bar.track.x) - bar.thumb.x) < 0.1f);
        f32 y = bar.thumb.y + 4.0f, x = bar.thumb.x + bar.thumb.w * 0.5f, half = bar.travel * 0.5f;
        press(build_area, x, y);
        press(build_area, x + (g_rtl ? -half : half), y + 60.0f);
        expect_to_be_true(yabs(g_area->scroll[UI_AXIS_X] - bar.max_scroll * 0.5f) < 1.0f);
        expect_float_to_be(0.0f, g_area->scroll[UI_AXIS_Y]);
        press(build_area, x + (g_rtl ? -2000.0f : 2000.0f), y);
        expect_to_be_true(yabs(g_area->scroll[UI_AXIS_X] - bar.max_scroll) < 0.1f);
        release(build_area);
        g_area->scroll[UI_AXIS_X] = 0.0f;
    }
    g_rtl = false;
    widgets_end();
    return true;
}

// Moves a finger by steps of (dx, dy) and lifts it.
static void flick(f32 x, f32 y, f32 dx, f32 dy, u32 steps) {
    press(build_area, x, y);
    for (u32 i = 1; i <= steps; ++i) press(build_area, x + dx * (f32)i, y + dy * (f32)i);
    release(build_area);
}

static u8 ui_touch_fling(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_rtl = g_row_clicked = false;
    g_pointer.pointer_is_touch = true;
    frame(build_area);
    frame(build_area);
    // It goes on after the finger is gone, slower and slower, and stops.
    flick(100.0f, 180.0f, 0.0f, -10.0f, 8);
    f32 at_release = g_area->scroll[UI_AXIS_Y];
    expect_to_be_true(at_release >= 80.0f);
    expect_float_to_be(0.0f, g_area->scroll[UI_AXIS_X]);
    expect_float_to_be(0.0f, ui_next_frame_delay());
    g_pointer.pointer_present = false;
    frame(build_area);
    f32 first = g_area->scroll[UI_AXIS_Y] - at_release;
    expect_to_be_true(first > 2.0f);
    for (u32 i = 0; i < 400; ++i) frame(build_area);
    f32 end = g_area->scroll[UI_AXIS_Y];
    expect_to_be_true(end > at_release + 50.0f);
    expect_should_be(UI_ID_NONE, g_context.fling_id);
    frame(build_area);
    expect_float_to_be(end, g_area->scroll[UI_AXIS_Y]);

    // Sideways.
    flick(250.0f, 100.0f, -10.0f, 1.0f, 8);
    for (u32 i = 0; i < 10; ++i) frame(build_area);
    expect_to_be_true(g_area->scroll[UI_AXIS_X] > 85.0f);
    expect_float_to_be(end, g_area->scroll[UI_AXIS_Y]);
    for (u32 i = 0; i < 400; ++i) frame(build_area);

    // A tap while it moves stops it, and clicks nothing.
    g_area->scroll[UI_AXIS_X] = 0.0f;
    flick(40.0f, 180.0f, 0.0f, -10.0f, 8);
    frame(build_area);
    press(build_area, 40.0f, 100.0f);
    f32 caught = g_area->scroll[UI_AXIS_Y];
    release(build_area);
    for (u32 i = 0; i < 5; ++i) frame(build_area);
    expect_float_to_be(caught, g_area->scroll[UI_AXIS_Y]);
    expect_to_be_false(g_row_clicked);

    // A finger that rests before it is lifted leaves it where it is.
    press(build_area, 100.0f, 180.0f);
    for (u32 i = 1; i <= 8; ++i) press(build_area, 100.0f, 180.0f - 10.0f * (f32)i);
    f32 rested = g_area->scroll[UI_AXIS_Y];
    g_pointer.delta_time = 0.5f;
    release(build_area);
    g_pointer.delta_time = 0.016f;
    frame(build_area);
    expect_float_to_be(rested, g_area->scroll[UI_AXIS_Y]);
    widgets_end();
    return true;
}
//END Scrolling

//START Menus
static const char* g_chosen;
static UI_ID g_file_id, g_open_item;
static b8 g_file_shown, g_edit_shown, g_recent_shown;
static UI_BOX *g_file, *g_edit, *g_new, *g_recent, *g_recent_first, *g_copy;

static void build_menus(void) {
    ui_menu_bar_begin("bar");
    g_file_id = ui_id_from_label("File");
    g_file_shown = ui_submenu_begin("File");
    if (g_file_shown) {
        if (ui_menu_item_ex("New", &(UI_MENU_ITEM_CONFIG){.shortcut = "Ctrl+N"})) g_chosen = "New";
        g_new = ui_last_box();
        g_recent_shown = ui_submenu_begin("Recent");
        if (g_recent_shown) {
            if (ui_menu_item("one.scene")) g_chosen = "one.scene";
            g_recent_first = ui_last_box();
            ui_submenu_end();
        }
        g_open_item = ui_id_from_label("Recent");
        if (ui_menu_item_ex("Export", &(UI_MENU_ITEM_CONFIG){.is_disabled = true})) g_chosen = "Export";
        ui_submenu_end();
    } else {
        g_recent_shown = false;
    }
    g_edit_shown = ui_submenu_begin("Edit");
    if (g_edit_shown) {
        if (ui_menu_item("Copy")) g_chosen = "Copy";
        g_copy = ui_last_box();
        ui_submenu_end();
    }
    ui_menu_bar_end();
    UI_BOX* bar = ui_box_root();
    bar = &g_context.boxes[bar->first_child];
    g_file = &g_context.boxes[g_context.boxes[bar->first_child].first_child];
    g_edit = &g_context.boxes[g_context.boxes[g_context.boxes[bar->first_child].next_sibling].first_child];
    const UI_BOX* recent = ui_box_from_id(g_open_item);
    g_recent = recent ? &g_context.boxes[recent->first_child] : 0;
}

static void rest_on(const UI_BOX* box, u32 frames) {
    point_at(box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f);
    for (u32 i = 0; i < frames; ++i) frame(build_menus);
}

static void key(E_UI_KEY code) {
    ui_event_key(code, 0);
    frame(build_menus);
    frame(build_menus);
}

static u8 ui_menus_with_pointer(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_chosen = 0;
    frame(build_menus);
    // Pointing isn't enough until a menu is open.
    rest_on(g_file, 30);
    expect_to_be_false(g_file_shown);
    click(build_menus, g_file);
    frame(build_menus);
    expect_to_be_true(g_file_shown);
    expect_to_be_true(g_new->rect.y >= g_file->rect.y + g_file->rect.h);
    rest_on(g_edit, 2);
    expect_to_be_true(!g_file_shown && g_edit_shown);
    rest_on(g_file, 2);
    expect_to_be_true(g_file_shown && !g_edit_shown);
    // A submenu opens beside its item after a moment, and stays while the pointer is in it.
    rest_on(g_recent, 2);
    expect_to_be_false(g_recent_shown);
    expect_to_be_true(ui_next_frame_delay() < 0.3f);
    rest_on(g_recent, 15);
    expect_to_be_true(g_recent_shown);
    expect_to_be_true(g_recent_first->rect.x >= g_recent->rect.x + g_recent->rect.w - 1.0f);
    rest_on(g_new, 3);  // crossing another item on the way
    expect_to_be_true(g_recent_shown);
    rest_on(g_recent_first, 30);
    expect_to_be_true(g_recent_shown);
    click(build_menus, g_recent_first);
    expect_to_be_true(g_chosen && strings_equal(g_chosen, "one.scene"));
    frame(build_menus);
    expect_to_be_false(g_file_shown);
    expect_should_be(0, g_context.popup_depth);
    // Resting on another item closes the submenu; a press outside closes everything.
    click(build_menus, g_file);
    frame(build_menus);
    rest_on(g_recent, 15);
    expect_to_be_true(g_recent_shown);
    rest_on(g_new, 15);
    expect_to_be_true(!g_recent_shown && g_file_shown);
    rest_on(g_recent, 15);
    press(build_menus, 700.0f, 500.0f);
    release(build_menus);
    expect_should_be(0, g_context.popup_depth);
    // A second click on the bar closes the menu.
    click(build_menus, g_file);
    click(build_menus, g_file);
    frame(build_menus);
    expect_to_be_false(g_file_shown);
    widgets_end();
    return true;
}

static u8 ui_menus_with_keys(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_chosen = 0;
    frame(build_menus);
    key(UI_KEY_TAB);
    expect_should_be(g_file->id, ui_focus_get());
    key(UI_KEY_DOWN);
    expect_to_be_true(g_file_shown);
    expect_should_be(g_new->id, ui_focus_get());
    // Down to the submenu, into it, and back out.
    key(UI_KEY_DOWN);
    expect_should_be(g_recent->id, ui_focus_get());
    key(UI_KEY_RIGHT);
    expect_to_be_true(g_recent_shown);
    expect_should_be(g_recent_first->id, ui_focus_get());
    key(UI_KEY_LEFT);
    expect_to_be_true(!g_recent_shown && g_file_shown);
    expect_should_be(g_recent->id, ui_focus_get());
    // Around the bar.
    key(UI_KEY_UP);
    key(UI_KEY_RIGHT);
    expect_to_be_true(g_edit_shown && !g_file_shown);
    expect_should_be(g_copy->id, ui_focus_get());
    key(UI_KEY_LEFT);
    expect_to_be_true(g_file_shown && !g_edit_shown);
    key(UI_KEY_LEFT);
    expect_to_be_true(g_edit_shown);
    ui_event_key(UI_KEY_ENTER, 0);
    frame(build_menus);
    expect_to_be_true(g_chosen && strings_equal(g_chosen, "Copy"));
    expect_should_be(0, g_context.popup_depth);
    widgets_end();
    return true;
}

static u8 ui_html_menus(void) {
    widgets_begin(UI_BACKEND_RENDERED);  // the events are the same, and here there is a layout
    frame(build_menus);
    ui_event_click(g_file->id);
    frame(build_menus);
    expect_to_be_true(g_file_shown);
    ui_event_hover(g_edit->id);
    frame(build_menus);
    frame(build_menus);
    expect_to_be_true(g_edit_shown && !g_file_shown);
    ui_event_box_key(g_copy->id, UI_KEY_RIGHT);
    frame(build_menus);
    frame(build_menus);
    expect_to_be_true(g_file_shown);
    ui_event_hover(UI_ID_NONE);
    ui_event_box_key(g_recent->id, UI_KEY_RIGHT);
    frame(build_menus);
    frame(build_menus);
    expect_to_be_true(g_recent_shown);
    ui_event_popup_cancel();
    frame(build_menus);
    expect_to_be_true(!g_recent_shown && g_file_shown);
    ui_event_box_key(g_recent->id, UI_KEY_RIGHT);
    frame(build_menus);
    ui_event_outside_click();
    frame(build_menus);
    expect_to_be_false(g_file_shown);
    widgets_end();
    return true;
}
//END Menus

//START Combo
static i32 g_fruit;
static UI_BOX* g_combo;

static void build_combo(void) {
    static const char* const fruits[] = {"Apple", "Banana", "Cherry", "Grape", "Orange", "Pineapple"};
    ui_combo("fruit", &g_fruit, fruits, 6);
    g_combo = ui_last_box();
}

static void type(const char* text) {
    for (; *text; ++text) ui_event_char((u32)*text);
    frame(build_combo);
}

static u8 ui_combo_filter(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_fruit = 1;
    frame(build_combo);
    click(build_combo, g_combo);
    frame(build_combo);
    expect_should_be(1, g_context.popup_depth);
    type("APP");  // Apple, Pineapple
    ui_event_key(UI_KEY_DOWN, 0);
    ui_event_key(UI_KEY_ENTER, 0);
    frame(build_combo);
    frame(build_combo);
    expect_should_be(5, g_fruit);
    expect_should_be(0, g_context.popup_depth);
    // Nothing matches: Enter does nothing. Escape leaves it as it was.
    click(build_combo, g_combo);
    frame(build_combo);
    type("zzz");
    ui_event_key(UI_KEY_ENTER, 0);
    frame(build_combo);
    expect_should_be(5, g_fruit);
    ui_event_key(UI_KEY_ESCAPE, 0);
    frame(build_combo);
    frame(build_combo);
    expect_should_be(0, g_context.popup_depth);
    expect_should_be(5, g_fruit);
    widgets_end();
    return true;
}
//END Combo

//START Table and list
static UI_TABLE_STATE g_table;
static UI_BOX *g_table_box, *g_table_row;
static UI_VLIST_RANGE g_rows;
static i32 g_table_clicked;

static void build_table(void) {
    static const UI_TABLE_COLUMN columns[] = {{"Name", 200.0f, true, 0}, {"Size", 100.0f, true, 0}, {"Note", 300.0f, false, 0}};
    UI_BOX* column = ui_column_begin("column");
    column->size[UI_AXIS_X] = UI_FIXED(400.0f);
    g_rows = ui_table_begin("table", &g_table, columns, 3, 1000, 200.0f);
    for (u32 i = g_rows.first; i < g_rows.last; ++i) {
        if (ui_table_row_begin(i, false).clicked) g_table_clicked = (i32)i;
        if (i == g_rows.first) g_table_row = ui_box_parent();
        ui_table_cell("a");
        ui_table_cell("b");
        ui_table_cell("c");
        ui_table_row_end();
    }
    ui_table_end();
    ui_column_end();
}

// The box with a label, the number-th of them in the order of their place in memory.
static UI_BOX* find_label(const char* label, u32 number) {
    for (u32 i = 1; i < g_context.box_capacity; ++i) {
        UI_BOX* box = &g_context.boxes[i];
        if (box->id != UI_ID_NONE && box->label && strings_equal(box->label, label) && number-- == 0) return box;
    }
    return 0;
}

// The handle or title over a point.
static UI_BOX* find_at(const char* label, f32 x) {
    for (u32 i = 0;; ++i) {
        UI_BOX* box = find_label(label, i);
        if (!box || (x >= box->rect.x && x < box->rect.x + box->rect.w)) return box;
    }
}

static u8 ui_table_sort_and_resize(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_table = (UI_TABLE_STATE){0};
    g_table_clicked = -1;
    frame(build_table);
    frame(build_table);
    expect_should_be(-1, g_table.sort_column);
    expect_to_be_true(g_rows.last - g_rows.first < 20);
    const f32 left = g_table_row->rect.x;
    // A title sorts, the second time the other way round. One that can't sort doesn't.
    click(build_table, find_at("##button", left + 50.0f));
    expect_should_be(0, g_table.sort_column);
    expect_to_be_false(g_table.is_descending);
    click(build_table, find_at("##button", left + 50.0f));
    expect_to_be_true(g_table.is_descending);
    click(build_table, find_at("##button", left + 250.0f));
    expect_should_be(1, g_table.sort_column);
    expect_to_be_false(g_table.is_descending);
    frame(build_table);
    expect_to_be_false(g_table.sort_changed);

    // The line between two titles resizes the first, from either side of the line, and doesn't sort.
    const f32 y = find_at("##button", left + 50.0f)->rect.y + 5.0f;
    for (i32 side = -1; side <= 1; side += 2) {
        f32 width = g_table.widths[0];
        press(build_table, left + width + 2.0f * (f32)side, y);
        press(build_table, left + width + 2.0f * (f32)side + 30.0f, y);
        release(build_table);
        frame(build_table);
        expect_float_to_be(width + 30.0f, g_table.widths[0]);
        expect_float_to_be(100.0f, g_table.widths[1]);
        expect_should_be(1, g_table.sort_column);
    }
    press(build_table, left + g_table.widths[0], y);
    press(build_table, left - 500.0f, y);
    release(build_table);
    expect_to_be_true(g_table.widths[0] >= 20.0f && g_table.widths[0] < 60.0f);
    g_table.widths[0] = 200.0f;

    // The titles follow the rows sideways.
    UI_BOX* rows = find_label("##rows", 0);
    rows->scroll[UI_AXIS_X] = 80.0f;
    frame(build_table);
    frame(build_table);
    expect_float_to_be(left - 80.0f, g_table_row->rect.x);
    expect_float_to_be(g_table_row->rect.x, find_label("##titles", 0)->rect.x);
    // Rows can be clicked, and scrolled to the last one.
    click(build_table, g_table_row);
    expect_should_be(0, g_table_clicked);
    rows->scroll[UI_AXIS_Y] = 1000000.0f;
    frame(build_table);
    frame(build_table);
    frame(build_table);
    expect_should_be(1000, g_rows.last);
    widgets_end();
    return true;
}

static f32 g_heights[1000];
static UI_VLIST_RANGE g_list;
static f32 g_first_top;

static f32 list_height(u32 row) { return 20.0f + (f32)(row % 5) * 17.0f; }

static void build_list(void) {
    g_list = ui_list_begin("list", g_heights, 1000, 30.0f, 200.0f);
    for (u32 i = g_list.first; i < g_list.last; ++i) {
        UI_BOX* row = ui_list_row_begin(i);
        UI_BOX* inside = ui_box_make("inside", 0);
        inside->size[UI_AXIS_X] = UI_GROW(1);
        inside->size[UI_AXIS_Y] = UI_FIXED(list_height(i));
        if (i == g_list.first) g_first_top = row->rect.y;
        ui_list_row_end();
    }
    ui_list_end();
}

static const UI_BOX* list_box(void) { return find_label("list", 0); }

static u8 ui_list_of_different_heights(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    for (u32 i = 0; i < 1000; ++i) g_heights[i] = 0.0f;
    frame(build_list);
    expect_float_to_be(0.0f, ui_next_frame_delay());  // measured in the next frame
    for (u32 i = 0; i < 5; ++i) frame(build_list);
    expect_to_be_false(ui_next_frame_delay() == 0.0f);
    expect_float_to_be(list_height(3), g_heights[3]);
    expect_float_to_be(0.0f, g_heights[900]);
    // Go down in steps: every row that can be seen is built, one below the other.
    for (u32 step = 0; step < 40; ++step) {
        UI_BOX* box = (UI_BOX*)list_box();
        box->scroll[UI_AXIS_Y] += 150.0f;
        frame(build_list);
        frame(build_list);
        frame(build_list);
        f32 top = 0.0f;
        for (u32 i = 0; i < g_list.first; ++i) top += g_heights[i] > 0.0f ? g_heights[i] : 30.0f;
        f32 bottom = top;
        for (u32 i = g_list.first; i < g_list.last; ++i) bottom += g_heights[i];
        expect_to_be_true(top <= box->scroll[UI_AXIS_Y]);
        expect_to_be_true(bottom >= box->scroll[UI_AXIS_Y] + 180.0f);
        expect_to_be_true(g_list.last - g_list.first < 20);
    }
    // To the end, which moves down while its rows are measured.
    for (u32 i = 0; i < 12; ++i) {
        if (i < 6) ((UI_BOX*)list_box())->scroll[UI_AXIS_Y] = 1000000.0f;
        frame(build_list);
    }
    expect_should_be(1000, g_list.last);
    widgets_end();
    return true;
}
//END Table and list

//START Docking
static UI_DOCK_SPACE g_dock;
static u32 g_drawn[8];  // how often each pane was drawn in the last frame
static b8 g_dock_can_close;

static void draw_pane(u32 pane, void* user_data) {
    (void)user_data;
    g_drawn[pane]++;
    UI_BOX* box = ui_box_begin("content", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_GROW(1);
    ui_box_make("tall", 0)->size[UI_AXIS_Y] = UI_FIXED(2000.0f);
    ui_box_end();
}

static void build_dock(void) {
    static const char* const titles[] = {"One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight"};
    for (u32 i = 0; i < 8; ++i) g_drawn[i] = 0;
    b8 is_html = g_context.config.default_backend == UI_BACKEND_HTML && ui_html_scope_begin();
    ui_dock_render_ex(&g_dock, "dock", &(UI_DOCK_CONFIG){.titles = titles, .draw_pane = draw_pane, .can_move = true, .can_close = g_dock_can_close});
    if (is_html) ui_html_scope_end();
}

// 0 and 1 in tabs on the left, 2 on the right.
static void dock_begin(E_UI_BACKEND backend) {
    widgets_begin(backend);
    g_dock_can_close = true;
    u32 left, right;
    ui_dock_init(&g_dock);
    ui_dock_split(&g_dock, g_dock.root, UI_AXIS_X, 0.5f, &left, &right);
    ui_dock_add_tab(&g_dock, left, 0);
    ui_dock_add_tab(&g_dock, left, 1);
    ui_dock_add_tab(&g_dock, right, 2);
    frame(build_dock);
    frame(build_dock);
}

static UI_BOX* dock_box(u64 key, const char* label) {
    ui_push_id_absolute(find_label("dock", 0)->id);
    ui_push_id_u64(key);
    UI_BOX* box = ui_box_from_id(ui_id_from_label(label));
    ui_pop_id();
    ui_pop_id();
    return box;
}

static UI_BOX* tab_box(u32 pane) { return dock_box(0x100000000ull | pane, "##tab"); }
static UI_RECT pane_rect(u32 pane) { return dock_box(ui_dock_find(&g_dock, pane), "##pane")->rect; }

static b8 drag_tab(u32 pane, f32 x, f32 y) {
    UI_RECT tab = tab_box(pane)->rect;
    press(build_dock, tab.x + 8.0f, tab.y + tab.h * 0.5f);
    press(build_dock, tab.x + 30.0f, tab.y + 40.0f);
    press(build_dock, x, y);
    expect_should_not_be(0, find_label("##dock_tab", 0));
    release(build_dock);
    frame(build_dock);
    frame(build_dock);
    return true;
}

static u8 ui_dock_tree(void) {
    UI_DOCK_SPACE dock;
    ui_dock_init(&dock);
    for (u32 i = 0; i < 3; ++i) expect_to_be_true(ui_dock_place(&dock, i, dock.root, UI_DOCK_CENTER, UI_DOCK_MAX_TABS));
    // Next to the others, on each side.
    const u32 middle = dock.root;
    expect_to_be_true(ui_dock_place(&dock, 1, middle, UI_DOCK_LEFT, 0));
    expect_should_be(UI_DOCK_SPLIT_X, dock.nodes[dock.root].type);
    expect_should_be(middle, dock.nodes[dock.root].right);
    expect_to_be_true(ui_dock_place(&dock, 2, middle, UI_DOCK_BOTTOM, 0));
    expect_should_be(middle, ui_dock_find(&dock, 0));
    expect_should_be(1, dock.nodes[middle].tab_count);
    expect_to_be_false(ui_dock_place(&dock, 0, middle, UI_DOCK_TOP, 0));  // next to itself
    // Closing one leaves its place to the other side.
    ui_dock_close(&dock, 1);
    expect_should_be(UI_DOCK_NONE, ui_dock_find(&dock, 1));
    expect_should_be(UI_DOCK_SPLIT_Y, dock.nodes[dock.root].type);
    ui_dock_close(&dock, 0);
    expect_should_be(dock.root, ui_dock_find(&dock, 2));
    ui_dock_close(&dock, 2);
    expect_should_be(0, dock.nodes[dock.root].tab_count);
    expect_to_be_true(ui_dock_show(&dock, 5));
    expect_should_be(dock.root, ui_dock_find(&dock, 5));
    // Nodes are used again: this would run out of 64.
    for (u32 i = 0; i < 300; ++i) {
        expect_to_be_true(ui_dock_place(&dock, 6, ui_dock_find(&dock, 5), (E_UI_DOCK_SIDE)(UI_DOCK_LEFT + i % 4), 0));
        if (i % 3 == 0) expect_to_be_true(ui_dock_float(&dock, 6, (Vector2){{{10.0f, 20.0f}}}, (Vector2){{{300.0f, 200.0f}}}));
        ui_dock_close(&dock, 6);
        expect_should_be(0, dock.float_count);
    }
    expect_to_be_true(dock.node_count < 8);

    // Windows are saved, and a layout without them can still be read. One with a loop can't.
    expect_to_be_true(ui_dock_float(&dock, 7, (Vector2){{{10.0f, 20.0f}}}, (Vector2){{{300.0f, 200.0f}}}));
    char text[1024];
    ui_dock_serialize(&dock, text, sizeof(text));
    UI_DOCK_SPACE copy;
    expect_to_be_true(ui_dock_deserialize(&copy, text));
    expect_should_be(1, copy.float_count);
    expect_float_to_be(300.0f, copy.floats[0].size.x);
    expect_should_be(copy.floats[0].root, ui_dock_find(&copy, 7));
    expect_to_be_true(ui_dock_deserialize(&copy, "3 0\n1 0.5 0 1 2 0\n3 0.5 0 4294967295 4294967295 1 4\n3 0.5 0 4294967295 4294967295 0\n"));
    expect_should_be(0, copy.float_count);
    expect_should_be(1, ui_dock_find(&copy, 4));
    expect_to_be_false(ui_dock_deserialize(&copy, "2 0\n1 0.5 0 1 1 0\n3 0.5 0 0 0 0\n"));
    expect_to_be_false(ui_dock_deserialize(&copy, "2 0\n1 0.5 0 0 1 0\n3 0.5 0 0 0 0\n"));
    return true;
}

static u8 ui_dock_dragging(void) {
    dock_begin(UI_BACKEND_RENDERED);
    expect_should_be(1, g_drawn[0]);
    expect_should_be(0, g_drawn[1]);
    // A click only selects.
    click(build_dock, tab_box(1));
    frame(build_dock);
    expect_should_be(1, g_drawn[1]);
    expect_should_be(1, g_dock.nodes[ui_dock_find(&g_dock, 1)].active_tab);

    // Into the middle of the other pane, which keeps its place in the scrolled content.
    UI_BOX* content = find_label("content", 0);
    content->scroll[UI_AXIS_Y] = 300.0f;
    frame(build_dock);
    UI_RECT to = pane_rect(2);
    expect_to_be_true(drag_tab(0, to.x + to.w * 0.5f, to.y + to.h * 0.5f));
    expect_should_be(ui_dock_find(&g_dock, 2), ui_dock_find(&g_dock, 0));
    expect_should_be(1, g_drawn[0]);
    // To the lower side of the first one.
    to = pane_rect(1);
    expect_to_be_true(drag_tab(0, to.x + to.w * 0.5f, to.y + to.h * 0.95f));
    expect_to_be_true(pane_rect(0).y > pane_rect(1).y + 100.0f);
    expect_float_to_be(pane_rect(1).x, pane_rect(0).x);
    // Before the only tab of another.
    UI_RECT tab = tab_box(2)->rect;
    expect_to_be_true(drag_tab(0, tab.x + 3.0f, tab.y + 5.0f));
    expect_should_be(0, g_dock.nodes[ui_dock_find(&g_dock, 2)].tab_ids[0]);
    // The order of the tabs.
    tab = tab_box(2)->rect;
    expect_to_be_true(drag_tab(0, tab.x + tab.w - 3.0f, tab.y + 5.0f));
    expect_should_be(2, g_dock.nodes[ui_dock_find(&g_dock, 2)].tab_ids[0]);
    expect_should_be(0, g_dock.nodes[ui_dock_find(&g_dock, 2)].tab_ids[1]);

    // Out of the dock: a window. Its pane can be docked again.
    expect_to_be_true(drag_tab(0, 400.0f, 598.0f + 50.0f));
    expect_should_be(1, g_dock.float_count);
    expect_to_be_true(g_dock.floats[0].position.y + g_dock.floats[0].size.y <= 600.0f);
    expect_should_be(1, g_drawn[0]);
    g_dock.floats[0].position = (Vector2){{{200.0f, 100.0f}}};
    frame(build_dock);
    frame(build_dock);
    // What is in front counts: a pane in the window, not the one below it.
    to = pane_rect(0);
    expect_to_be_true(drag_tab(1, to.x + to.w * 0.5f, to.y + to.h * 0.5f));
    expect_should_be(g_dock.floats[0].root, ui_dock_find(&g_dock, 1));
    expect_should_be(g_dock.root, ui_dock_find(&g_dock, 2));
    to = pane_rect(2);
    expect_to_be_true(drag_tab(0, to.x + to.w * 0.98f, to.y + to.h * 0.5f));
    expect_to_be_true(drag_tab(1, to.x + to.w * 0.01f, to.y + to.h * 0.5f));
    expect_should_be(0, g_dock.float_count);
    expect_to_be_true(pane_rect(1).x < pane_rect(2).x && pane_rect(2).x < pane_rect(0).x);

    // Closing.
    UI_BOX* close = 0;
    for (u32 i = 0; (close = find_label("##close", i)) != 0; ++i) {
        if (ui_box_is_inside(close->id, tab_box(2)->id)) break;
    }
    click(build_dock, close);
    expect_should_be(UI_DOCK_NONE, ui_dock_find(&g_dock, 2));
    widgets_end();
    return true;
}

static u8 ui_html_dock(void) {
    dock_begin(UI_BACKEND_HTML);
    // The page reports where things are.
    ui_event_rect(dock_box(ui_dock_find(&g_dock, 0), "##pane")->id, (UI_RECT){0.0f, 0.0f, 400.0f, 600.0f});
    ui_event_rect(dock_box(ui_dock_find(&g_dock, 2), "##pane")->id, (UI_RECT){406.0f, 0.0f, 400.0f, 600.0f});
    ui_event_rect(tab_box(0)->id, (UI_RECT){6.0f, 6.0f, 60.0f, 24.0f});
    ui_event_rect(tab_box(1)->id, (UI_RECT){70.0f, 6.0f, 60.0f, 24.0f});
    ui_event_rect(tab_box(2)->id, (UI_RECT){412.0f, 6.0f, 60.0f, 24.0f});
    const UI_ID handle = g_context.boxes[tab_box(0)->first_child].id;
    g_context.config.haptic = count_haptic;
    vibrated_reset();
    ui_html_diff(&g_html, &g_context);
    for (u32 round = 0; round < 3; ++round) {
        const b8 cancelled = round < 2, is_touch = round > 0;
        // As web/ui_dom.js writes it.
        u32 events[16] = {6, 14, UI_HTML_EVENT_PRESS, tab_box(0)->first_child, 12, 0, 0, is_touch};
        const f32 point[2] = {20.0f, 20.0f};
        ycopy_memory(&events[5], point, sizeof(point));
        ui_html_events_apply(&g_html, events);
        frame(build_dock);
        expect_should_be(0, find_label("##dock_tab", 0));
        ui_event_drag(handle, 500.0f, 200.0f);
        frame(build_dock);
        expect_should_not_be(0, find_label("##dock_tab", 0));
        expect_float_to_be(406.0f, find_label("##dock_target", 0)->layout.float_offset.x);
        ui_event_drag(handle, 60.0f, 100.0f);
        ui_event_release(handle, cancelled);
        frame(build_dock);
        expect_to_be_true((ui_dock_find(&g_dock, 0) == ui_dock_find(&g_dock, 1)) == cancelled);
        frame(build_dock);
        expect_should_be(0, find_label("##dock_tab", 0));
        expect_to_be_true(vibrated(is_touch && !cancelled, is_touch));
    }
    widgets_end();
    return true;
}
//END Docking

//START Vibration
static u32 g_drops;
static char g_word[32];

static UI_BOX* placed_box(const char* label, f32 x, f32 y, u32 flags) {
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FLOATING | flags);
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->size[UI_AXIS_X] = UI_FIXED(100.0f);
    box->size[UI_AXIS_Y] = UI_FIXED(40.0f);
    return box;
}

// At x = 0, 40 high each: with a menu at 0, a button at 50, a source at 100, two targets at 150 (another type) and
// 200, something that zooms, with a menu, at 250. A text field at 400, 0. A list of sources that scrolls at 400, 200.
static void build_haptics(void) {
    UI_BOX* menu_boxes[2] = {placed_box("menu", 0, 0, 0), placed_box("zoom", 0, 250, UI_BOX_FLAG_ZOOM)};
    placed_box("button", 0, 50, 0);
    UI_BOX* source = placed_box("source", 0, 100, 0);
    ui_drag_source(source, 1, 7, 0);
    u64 id;
    g_drops += ui_drop_target(source, 1, &id);
    g_drops += ui_drop_target(placed_box("other", 0, 150, 0), 2, &id);
    g_drops += ui_drop_target(placed_box("target", 0, 200, 0), 1, &id);
    for (u32 i = 0; i < 2; ++i) {
        if (!ui_context_menu_begin(i ? "zoom_menu" : "menu_menu", menu_boxes[i])) continue;
        ui_menu_item("one");
        ui_menu_end();
    }
    UI_BOX* field = ui_box_begin("field", UI_BOX_FLAG_FLOATING);
    field->layout.float_offset = (Vector2){{{400.0f, 0.0f}}};
    field->size[UI_AXIS_X] = UI_FIXED(200.0f);
    ui_text_input("text", g_word, sizeof(g_word));
    ui_box_end();
    UI_BOX* list = ui_box_begin("list", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    list->layout.float_offset = (Vector2){{{400.0f, 200.0f}}};
    list->layout.axis = UI_AXIS_Y;
    list->size[UI_AXIS_X] = UI_FIXED(200.0f);
    list->size[UI_AXIS_Y] = UI_FIXED(100.0f);
    for (u32 i = 0; i < 10; ++i) {
        ui_push_id_u64(i);
        UI_BOX* row = ui_box_make("row", UI_BOX_FLAG_CLICKABLE);
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->size[UI_AXIS_Y] = UI_FIXED(40.0f);
        ui_drag_source(row, 1, i, 0);
        ui_pop_id();
    }
    ui_box_end();
}

static void haptics_begin(b8 is_touch) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_context.config.haptic = count_haptic;
    g_pointer.pointer_is_touch = is_touch;
    g_drops = 0;
    vibrated_reset();
    ycopy_memory(g_word, "hello world", 12);
    frame(build_haptics);
    frame(build_haptics);
}

// Holds the pointer still for a second.
static void hold(f32 x, f32 y) {
    for (u32 i = 0; i < 60; ++i) press(build_haptics, x, y);
}

static void drag_to(f32 x, f32 y) {
    for (u32 i = 0; i < 5; ++i) press(build_haptics, x, y);
}

static u8 ui_haptic_long_press(void) {
    for (u32 touch = 0; touch < 2; ++touch) {
        haptics_begin(touch != 0);
        hold(20, 20);  // opens the menu
        release(build_haptics);
        expect_to_be_true(ui_popup_is_open(ui_popup_top()) == (touch != 0));
        ui_popup_close();
        expect_to_be_true(vibrated(0, touch));

        hold(20, 70);  // does nothing
        release(build_haptics);
        click(build_haptics, find_label("button", 0));
        expect_to_be_true(vibrated(0, 0));

        hold(420, 10);  // selects a word
        expect_should_be(touch ? 5 : 0, yabs((f32)g_context.focus_edit.cursor - (f32)g_context.focus_edit.anchor));
        release(build_haptics);
        expect_to_be_true(vibrated(0, touch));
        g_word[0] = 0;
        hold(420, 10);  // there is none
        release(build_haptics);
        expect_to_be_true(vibrated(0, 0));
        widgets_end();
    }

    // A right click opens it too.
    haptics_begin(false);
    point_at(20, 20);
    g_pointer.right_down = true;
    frame(build_haptics);
    g_pointer.right_down = false;
    frame(build_haptics);
    expect_should_not_be(UI_ID_NONE, ui_popup_top());
    expect_to_be_true(vibrated(0, 0));
    widgets_end();
    return true;
}

static u8 ui_haptic_drag_and_drop(void) {
    for (u32 touch = 0; touch < 2; ++touch) {
        haptics_begin(touch != 0);
        press(build_haptics, 20, 120);
        press(build_haptics, 25, 120);  // a trembling finger
        expect_should_be(!touch, ui_drag_active() != 0);
        drag_to(20, 220);
        expect_to_be_true(ui_drag_active() != 0);
        expect_to_be_true(vibrated(0, touch));
        release(build_haptics);
        frame(build_haptics);
        expect_should_be(1, g_drops);
        expect_to_be_true(vibrated(touch, 0));

        // On a target for something else, on none, and back where it was.
        static const f32 ys[3] = {170.0f, 500.0f, 120.0f};
        for (u32 i = 0; i < 3; ++i) {
            press(build_haptics, 20, 120);
            drag_to(60, 220);
            drag_to(20, ys[i]);
            release(build_haptics);
            expect_to_be_true(vibrated(0, touch));
        }
        expect_should_be(2, g_drops);

        // Cancelled over a target.
        press(build_haptics, 20, 120);
        drag_to(20, 220);
        ui_pointer_cancel();
        press(build_haptics, 20, 220);
        release(build_haptics);
        expect_to_be_true(vibrated(0, touch));
        expect_should_be(2, g_drops);
        widgets_end();
    }

    // In a list, a finger scrolls: it picks up sideways, or after holding still.
    haptics_begin(true);
    const UI_BOX* list = find_label("list", 0);
    press(build_haptics, 420, 280);
    drag_to(420, 240);
    expect_to_be_true(ui_drag_active() == 0);
    expect_float_to_be(40.0f, list->scroll[UI_AXIS_Y]);
    release(build_haptics);
    for (u32 i = 0; i < 100; ++i) frame(build_haptics);
    expect_to_be_true(vibrated(0, 0));
    for (u32 held = 0; held < 2; ++held) {
        const f32 before = list->scroll[UI_AXIS_Y];
        if (held) hold(420, 280);
        else press(build_haptics, 420, 280);
        if (!held) drag_to(440, 280);
        expect_to_be_true(ui_drag_active() != 0);
        expect_to_be_true(vibrated(0, 1));
        drag_to(440, 220);
        expect_float_to_be(before, list->scroll[UI_AXIS_Y]);
        drag_to(20, 220);
        release(build_haptics);
        expect_should_be(held + 1, g_drops);
        expect_to_be_true(vibrated(1, 0));
    }

    // Without the function, and with a UI that has none.
    g_context.config.haptic = 0;
    press(build_haptics, 20, 120);
    drag_to(20, 220);
    release(build_haptics);
    expect_should_be(3, g_drops);
    expect_to_be_true(vibrated(0, 0));
    widgets_end();
    return true;
}

static void two_fingers_frame(u32 count, f32 distance) {
    UI_INPUT input = {.delta_time = 0.016f, .pointer_count = count};
    for (u32 i = 0; i < count; ++i) {
        input.pointers[i] = (UI_POINTER){.id = 5 + i, .type = UI_POINTER_TYPE_TOUCH, .position = (Vector2){{{20.0f + (f32)i * distance, 270.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT};
    }
    ui_input_set(&input);
    ui_begin_frame(800.0f, 600.0f);
    build_haptics();
    ui_end_frame();
}

static u8 ui_haptic_two_fingers(void) {
    haptics_begin(true);
    for (u32 i = 0; i < 20; ++i) two_fingers_frame(1, 0.0f);
    for (u32 i = 0; i < 60; ++i) two_fingers_frame(2, 40.0f + (f32)i * 0.5f);
    for (u32 i = 0; i < 60; ++i) two_fingers_frame(1, 0.0f);  // the one that stays
    two_fingers_frame(0, 0.0f);
    expect_should_be(UI_ID_NONE, ui_popup_top());
    expect_to_be_true(vibrated(0, 0));
    for (u32 i = 0; i < 60; ++i) two_fingers_frame(1, 0.0f);  // one alone still does
    expect_should_not_be(UI_ID_NONE, ui_popup_top());
    expect_to_be_true(vibrated(0, 1));
    widgets_end();
    return true;
}

static u8 ui_haptic_dock(void) {
    for (u32 touch = 0; touch < 2; ++touch) {
        dock_begin(UI_BACKEND_RENDERED);
        g_context.config.haptic = count_haptic;
        g_pointer.pointer_is_touch = touch != 0;
        vibrated_reset();
        drag_tab(0, 600, 300);  // into the other pane
        expect_should_be(ui_dock_find(&g_dock, 2), ui_dock_find(&g_dock, 0));
        expect_to_be_true(vibrated(touch, touch));
        drag_tab(1, 200, 300);  // to where it is
        expect_to_be_true(vibrated(0, touch));
        drag_tab(1, 790, 599);
        vibrated_reset();

        UI_RECT tab = tab_box(0)->rect;
        press(build_dock, tab.x + 8.0f, tab.y + 8.0f);
        press(build_dock, tab.x + 60.0f, tab.y + 80.0f);
        ui_pointer_cancel();
        press(build_dock, tab.x + 60.0f, tab.y + 80.0f);
        release(build_dock);
        expect_to_be_true(vibrated(0, touch));
        widgets_end();
    }
    return true;
}

static f32 g_stepped, g_smooth, g_number;
static i32 g_step_count;
static UI_BOX* g_step_boxes[4];

// A slider in steps, a smooth one, and two numbers.
static void build_steps(void) {
    b8 is_html = g_context.config.default_backend == UI_BACKEND_HTML && ui_html_scope_begin();
    ui_slider_steps("stepped", &g_stepped, 0.0f, 10.0f, 1.0f);
    g_step_boxes[0] = ui_last_box();
    ui_slider("smooth", &g_smooth, 0.0f, 10.0f);
    g_step_boxes[1] = ui_last_box();
    ui_number_input("number", &g_number, 0.0f, 1.0f, 0.1f);
    g_step_boxes[2] = ui_last_box();
    ui_number_input_i32("count", &g_step_count, 0, 0);
    g_step_boxes[3] = ui_last_box();
    if (is_html) ui_html_scope_end();
}

static void steps_begin(E_UI_BACKEND backend, E_UI_POINTER_TYPE type) {
    widgets_begin(backend);
    g_context.config.haptic = count_haptic;
    g_pointer.pointer_is_touch = type == UI_POINTER_TYPE_TOUCH;
    g_stepped = 5.0f;
    g_smooth = 5.0f;
    g_number = 0.5f;
    g_step_count = 0;
    vibrated_reset();
    frame(build_steps);
    frame(build_steps);
}

// Where a slider from 0 to 10 has this value.
static f32 slider_x(const UI_BOX* box, f32 value) {
    const f32 inset = box->style.border_width + box->layout.padding.left + 8.0f;
    return box->rect.x + inset + (box->rect.w - inset * 2.0f) * value / 10.0f;
}

static u8 ui_haptic_steps(void) {
    for (u32 touch = 0; touch < 2; ++touch) {
        steps_begin(UI_BACKEND_RENDERED, touch ? UI_POINTER_TYPE_TOUCH : UI_POINTER_TYPE_MOUSE);
        const UI_BOX* slider = g_step_boxes[0];
        f32 y = slider->rect.y + slider->rect.h * 0.5f;
        press(build_steps, slider_x(slider, 5.0f), y);  // where it is
        press(build_steps, slider_x(slider, 5.4f), y);  // less than a step
        expect_float_to_be(5.0f, g_stepped);
        expect_to_be_true(ticked(0));
        press(build_steps, slider_x(slider, 5.6f), y);
        expect_float_to_be(6.0f, g_stepped);
        expect_to_be_true(ticked(touch));
        for (u32 i = 0; i < 10; ++i) press(build_steps, slider_x(slider, 5.6f), y);  // held still
        expect_to_be_true(ticked(0));
        press(build_steps, slider_x(slider, 9.0f), y);  // three steps in a frame
        expect_float_to_be(9.0f, g_stepped);
        expect_to_be_true(ticked(touch));
        for (u32 i = 0; i < 10; ++i) press(build_steps, slider_x(slider, 10.0f + (f32)i), y);  // to the end and on
        expect_float_to_be(10.0f, g_stepped);
        expect_to_be_true(ticked(touch));
        release(build_steps);
        expect_to_be_true(ticked(0));
        press(build_steps, slider_x(slider, 2.0f), y);  // a tap moves it too
        release(build_steps);
        expect_float_to_be(2.0f, g_stepped);
        expect_to_be_true(ticked(touch));

        y = g_step_boxes[1]->rect.y + g_step_boxes[1]->rect.h * 0.5f;
        for (u32 i = 0; i < 20; ++i) press(build_steps, slider_x(g_step_boxes[1], 1.0f + (f32)i * 0.4f), y);
        release(build_steps);
        expect_to_be_true(g_smooth > 8.0f);
        expect_to_be_true(ticked(0));

        // 4 units a step. 0.1 can't be written exactly, which must not count as a change while held still.
        for (u32 field = 2; field < 4; ++field) {
            const f32 x = g_step_boxes[field]->rect.x + 20.0f;
            y = g_step_boxes[field]->rect.y + g_step_boxes[field]->rect.h * 0.5f;
            press(build_steps, x, y);
            press(build_steps, x + 2.0f, y);
            expect_to_be_true(ticked(0));
            for (u32 i = 0; i < 10; ++i) press(build_steps, x + 8.0f, y);
            expect_to_be_true(ticked(touch));
            press(build_steps, x + 12.0f, y);
            press(build_steps, x + 8.0f, y);
            expect_to_be_true(ticked(touch * 2));
            for (u32 i = 0; i < 10; ++i) press(build_steps, x + 80.0f + (f32)i * 4.0f, y);
            if (field == 2) {
                expect_float_to_be(1.0f, g_number);
            } else {
                expect_should_be(29, g_step_count);
            }
            expect_to_be_true(ticked(field == 2 ? touch : touch * 10));  // the first has an end
            release(build_steps);
            expect_to_be_true(ticked(0));
        }

        // Keys move it a step, also after a finger did.
        ui_focus_set(slider->id);
        ui_event_key(UI_KEY_RIGHT, 0);
        frame(build_steps);
        expect_float_to_be(3.0f, g_stepped);
        expect_to_be_true(ticked(0));

        // Without vibration it moves the same.
        g_context.config.haptic = 0;
        y = slider->rect.y + slider->rect.h * 0.5f;
        press(build_steps, slider_x(slider, 8.0f), y);
        release(build_steps);
        expect_float_to_be(8.0f, g_stepped);
        expect_to_be_true(ticked(0));
        widgets_end();
    }

    // A ray, and a long press that happens in the same frame as a step: only the stronger one.
    steps_begin(UI_BACKEND_RENDERED, UI_POINTER_TYPE_MOUSE);
    const UI_BOX* slider = g_step_boxes[0];
    for (u32 i = 0; i < 2; ++i) {
        UI_INPUT input = {.delta_time = 0.016f, .pointer_count = 1};
        input.pointers[0] = (UI_POINTER){.id = 5 + i, .type = i ? UI_POINTER_TYPE_TOUCH : UI_POINTER_TYPE_RAY, .buttons = UI_POINTER_BUTTON_LEFT};
        input.pointers[0].position = (Vector2){{{slider_x(slider, i ? 3.0f : 8.0f), slider->rect.y + slider->rect.h * 0.5f}}};
        for (u32 j = 0; j < 2; ++j) {
            ui_input_set(&input);
            ui_begin_frame(800.0f, 600.0f);
            build_steps();
            if (i && !j) ui_haptic(UI_HAPTIC_LONG_PRESS);
            ui_end_frame();
        }
        expect_float_to_be(i ? 3.0f : 8.0f, g_stepped);
        expect_to_be_true(vibrated_all(0, 0, i));
        input.pointers[0].buttons = 0;
        ui_input_set(&input);
        ui_begin_frame(800.0f, 600.0f);
        build_steps();
        ui_end_frame();
    }
    widgets_end();
    return true;
}

// As web/ui_dom.js writes it. length: 4 more bytes than values say whether it was a finger.
static void page_change(E_UI_HTML_EVENT type, const UI_BOX* box, f32 value, b8 is_touch) {
    const b8 is_drag = type == UI_HTML_EVENT_DRAG;
    u32 events[16] = {is_drag ? 6 : 5, 14, type, (u32)(box - g_context.boxes), is_drag ? 12 : 8, 0, is_drag ? 0 : is_touch, is_touch};
    ycopy_memory(&events[5], &value, sizeof(value));
    ui_html_events_apply(&g_html, events);
}

static u8 ui_haptic_steps_html(void) {
    steps_begin(UI_BACKEND_HTML, UI_POINTER_TYPE_MOUSE);
    ui_html_diff(&g_html, &g_context);
    for (u32 round = 0; round < 3; ++round) {  // a finger between two mice
        const b8 touch = round == 1;
        g_stepped = 5.0f;
        g_number = 0.5f;
        page_change(UI_HTML_EVENT_VALUE_CHANGED, g_step_boxes[0], 6.0f, touch);
        page_change(UI_HTML_EVENT_VALUE_CHANGED, g_step_boxes[0], 8.0f, touch);
        frame(build_steps);
        expect_float_to_be(8.0f, g_stepped);
        expect_to_be_true(ticked(touch));
        page_change(UI_HTML_EVENT_VALUE_CHANGED, g_step_boxes[0], 8.0f, touch);
        page_change(UI_HTML_EVENT_VALUE_CHANGED, g_step_boxes[1], 2.0f + (f32)round, touch);
        frame(build_steps);
        frame(build_steps);
        expect_float_to_be(2.0f + (f32)round, g_smooth);
        expect_to_be_true(ticked(0));
        page_change(UI_HTML_EVENT_DRAG, g_step_boxes[2], 2.0f, touch);
        frame(build_steps);
        expect_float_to_be(0.7f, g_number);
        expect_to_be_true(ticked(touch));
        page_change(UI_HTML_EVENT_DRAG, g_step_boxes[2], 9.0f, touch);
        frame(build_steps);
        page_change(UI_HTML_EVENT_DRAG, g_step_boxes[2], 9.0f, touch);  // at its end
        frame(build_steps);
        expect_float_to_be(1.0f, g_number);
        expect_to_be_true(ticked(touch));
        ui_event_value(g_step_boxes[0]->id, 2.0f);  // a screen reader, after the finger
        frame(build_steps);
        expect_float_to_be(2.0f, g_stepped);
        expect_to_be_true(ticked(0));
    }
    widgets_end();
    return true;
}

// Values are whole steps from min, and a max between two isn't reached.
static f32 g_odd;
static void build_odd(void) {
    ui_slider_steps("odd", &g_odd, 1.0f, 10.0f, 2.5f);
    g_step_boxes[0] = ui_last_box();
}

// From right to left the largest value is at the left, for the pointer, the keys and a gamepad.
static u8 ui_slider_right_to_left(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    ui_direction_set(UI_DIRECTION_RTL);
    g_odd = 1.0f;
    frame(build_odd);
    const UI_BOX* slider = g_step_boxes[0];
    const f32 y = slider->rect.y + slider->rect.h * 0.5f;
    press(build_odd, slider->rect.x + 1.0f, y);
    expect_float_to_be(8.5f, g_odd);  // the last step
    press(build_odd, slider->rect.x + slider->rect.w - 1.0f, y);
    expect_float_to_be(1.0f, g_odd);
    release(build_odd);
    ui_focus_set(slider->id);
    ui_event_key(UI_KEY_LEFT, 0);
    frame(build_odd);
    expect_float_to_be(3.5f, g_odd);
    ui_event_key(UI_KEY_RIGHT, 0);
    frame(build_odd);
    expect_float_to_be(1.0f, g_odd);
    ui_nav_action(UI_NAV_INCREASE);
    frame(build_odd);
    expect_float_to_be(3.5f, g_odd);
    ui_nav_action(UI_NAV_RIGHT);
    frame(build_odd);
    expect_float_to_be(1.0f, g_odd);
    ui_direction_set(UI_DIRECTION_LTR);
    widgets_end();
    return true;
}

static u8 ui_slider_steps_values(void) {
    widgets_begin(UI_BACKEND_RENDERED);
    g_odd = 4.0f;
    frame(build_odd);
    frame(build_odd);
    expect_float_to_be(4.0f, g_odd);  // left alone until someone moves it
    const UI_BOX* slider = g_step_boxes[0];
    const f32 y = slider->rect.y + slider->rect.h * 0.5f;
    static const f32 values[4] = {1.0f, 3.5f, 6.0f, 8.5f};
    for (u32 i = 0; i < 4; ++i) {
        press(build_odd, slider_x(slider, (values[i] + 0.2f - 1.0f) / 0.9f), y);
        expect_float_to_be(values[i], g_odd);
    }
    press(build_odd, slider->rect.x + slider->rect.w + 50.0f, y);
    release(build_odd);
    expect_float_to_be(8.5f, g_odd);
    ui_focus_set(slider->id);
    for (u32 i = 0; i < 5; ++i) {
        ui_event_key(UI_KEY_LEFT, 0);
        frame(build_odd);
        expect_float_to_be(i < 3 ? values[2 - i] : 1.0f, g_odd);
    }
    widgets_end();
    return true;
}
//END Vibration

//START Order of floating boxes
static u32 g_order_nested;  // 0: in the root's tree, 1: in a floating box, 2: in a popup

static void order_build(void) {
    static b8 value = true;
    UI_BOX* back = ui_box_begin("back", g_order_nested ? UI_BOX_FLAG_FLOATING | (g_order_nested == 2 ? UI_BOX_FLAG_POPUP : 0) : 0);
    ui_box_begin("inner", g_order_nested ? UI_BOX_FLAG_FLOATING : 0);
    ui_switch("switch", &value);
    ui_box_end();
    ui_box_end();
    back->style.background.a = 1.0f;
    UI_BOX* front = ui_box_make("front", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | (g_order_nested == 2 ? UI_BOX_FLAG_POPUP : 0));
    front->size[UI_AXIS_X] = front->size[UI_AXIS_Y] = UI_FIXED(200.0f);
    front->style.background.a = 1.0f;
}

// What floats in a box is covered with it: the knob of a switch behind another box.
static u8 ui_floating_order(void) {
    for (g_order_nested = 0; g_order_nested < 3; ++g_order_nested) {
        widgets_begin(UI_BACKEND_RENDERED);
        frame(order_build);
        frame(order_build);
        const UI_BOX *front = find_label("front", 0), *knob = find_label("##knob", 0);
        expect_should_not_be(0, knob);
        expect_should_not_be(0xFFFFFFFF, order_of(knob));
        expect_to_be_true(order_of(front) > order_of(knob));
        expect_to_be_true(order_of(knob) > order_of(&g_context.boxes[knob->parent]));
        point_at(knob->rect.x + 2.0f, knob->rect.y + 2.0f);
        frame(order_build);
        expect_to_be_true(ui_box_signal(find_label("front", 0)).hovered);
        widgets_end();
    }
    return true;
}
//END Order of floating boxes

//START Small screens
static UI_THEME g_theme_before;
static Vector2 g_window_position;
static Vector2 g_window_size;
static UI_BOX* g_window;
static UI_BOX* g_button;
static UI_BOX* g_scroll;
static f32 g_screen_width;
static u32 g_tab;

static void window_build(void) {
    g_window = 0;
    if (!ui_window_begin("Window", &g_window_position, &g_window_size, 0)) return;
    g_window = &g_context.boxes[ui_box_parent()->parent];
    ui_label("Text");
    ui_window_end();
}

static void screen_frame(PFN_build build) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(g_screen_width, 600.0f);
    build();
    ui_end_frame();
}

// Windows stay on the screen, and go back to their place when it gets bigger.
u8 ui_window_stays_on_screen() {
    widgets_begin(UI_BACKEND_RENDERED);
    g_window_position = (Vector2){{{480.0f, 900.0f}}};
    g_window_size = (Vector2){{{570.0f, 200.0f}}};
    g_screen_width = 360.0f;
    screen_frame(window_build);
    screen_frame(window_build);
    expect_float_to_be(0.0f, g_window->rect.x);
    expect_float_to_be(360.0f, g_window->rect.w);
    expect_to_be_true(g_window->rect.y + g_window->rect.h <= 600.0f);
    expect_float_to_be(480.0f, g_window_position.x);
    expect_float_to_be(570.0f, g_window_size.x);
    g_screen_width = 800.0f;
    screen_frame(window_build);
    expect_float_to_be(230.0f, g_window->rect.x);
    g_screen_width = 1920.0f;
    screen_frame(window_build);
    expect_float_to_be(480.0f, g_window->rect.x);
    expect_float_to_be(570.0f, g_window->rect.w);

    // Dragging starts where it is shown.
    g_screen_width = 700.0f;
    screen_frame(window_build);
    f32 y = g_window->rect.y + 10.0f;
    point_at(200.0f, y);
    screen_frame(window_build);
    g_pointer.pointer_down = true;
    screen_frame(window_build);
    point_at(150.0f, y);
    screen_frame(window_build);
    screen_frame(window_build);
    expect_float_to_be(80.0f, g_window->rect.x);
    expect_float_to_be(80.0f, g_window_position.x);
    widgets_end();
    return true;
}

static void controls_build(void) {
    const char* tabs[4] = {"First tab", "Second tab", "Third tab", "Fourth tab"};
    ui_tabs("tabs", &g_tab, tabs, 4);
    ui_button("Press");
    g_button = ui_last_box();
}

// The theme's control height, and tabs that take another line.
u8 ui_controls_for_fingers() {
    widgets_begin(UI_BACKEND_RENDERED);
    g_theme_before = *ui_theme_get();
    g_screen_width = 1000.0f;
    screen_frame(controls_build);
    f32 low = g_button->rect.h, one_line = g_button->rect.y;
    UI_THEME theme = g_theme_before;
    theme.control_height = 44.0f;
    ui_theme_set(&theme);
    screen_frame(controls_build);
    expect_to_be_true(low < 44.0f);
    expect_float_to_be(44.0f, g_button->rect.h);
    f32 high_line = g_button->rect.y;
    expect_to_be_true(high_line > one_line);
    g_screen_width = 300.0f;
    screen_frame(controls_build);
    expect_to_be_true(g_button->rect.y >= high_line + 44.0f);
    ui_theme_set(&g_theme_before);
    widgets_end();
    return true;
}

static void rtl_scroll_build(void) {
    UI_BOX* page = ui_column_begin("page");
    page->size[UI_AXIS_X] = UI_GROW(1);
    page->layout.direction = UI_DIRECTION_RTL;
    g_scroll = ui_scroll_begin("scroll", 100.0f);
    for (u32 i = 0; i < 20; ++i) ui_label("Line");
    ui_scroll_end();
    ui_column_end();
}

// Right to left, the vertical scrollbar is at the left, and the content leaves room for it there.
u8 ui_scrollbar_right_to_left() {
    widgets_begin(UI_BACKEND_RENDERED);
    g_screen_width = 400.0f;
    screen_frame(rtl_scroll_build);
    screen_frame(rtl_scroll_build);
    UI_SCROLLBAR bar;
    expect_to_be_true(ui_scrollbar_get(g_scroll, UI_AXIS_Y, &bar));
    expect_to_be_true(bar.track.x < 10.0f);
    expect_to_be_true(g_scroll->layout.padding.left >= bar.track.x + bar.track.w);
    expect_to_be_true(g_scroll->layout.padding.right < 10.0f);
    widgets_end();
    return true;
}
//END Small screens

void ui_widget_register_tests() {
    test_manager_register_test(ui_table_sort_and_resize, "UI table: sorting, column widths, scrolling");
    test_manager_register_test(ui_list_of_different_heights, "UI list: rows of different heights");
    test_manager_register_test(ui_dock_tree, "UI docking: moving and closing panes, saving windows");
    test_manager_register_test(ui_floating_order, "UI floating boxes: covered together with what floats in them");
    test_manager_register_test(ui_haptic_long_press, "UI vibration: long presses, only with a finger");
    test_manager_register_test(ui_haptic_drag_and_drop, "UI vibration: picking up, dropping, cancelling");
    test_manager_register_test(ui_haptic_two_fingers, "UI vibration: none while two fingers zoom");
    test_manager_register_test(ui_haptic_steps, "UI vibration: one tick for each step of a slider or number");
    test_manager_register_test(ui_haptic_steps_html, "UI vibration: steps on the page, only with a finger");
    test_manager_register_test(ui_slider_steps_values, "UI: a slider with steps");
    test_manager_register_test(ui_slider_right_to_left, "UI: a slider in a right-to-left layout");
    test_manager_register_test(ui_haptic_dock, "UI vibration: docking tabs");
    test_manager_register_test(ui_dock_dragging, "UI docking: dragging tabs");
    test_manager_register_test(ui_html_dock, "UI docking: dragging tabs on HTML");
    test_manager_register_test(ui_menus_with_pointer, "UI menus: bar and submenus with the pointer");
    test_manager_register_test(ui_menus_with_keys, "UI menus: with the keyboard");
    test_manager_register_test(ui_html_menus, "UI menus: events from the page");
    test_manager_register_test(ui_combo_filter, "UI dropdown with a filter");
    test_manager_register_test(ui_small_controls, "UI widgets: radio, switch, section");
    test_manager_register_test(ui_busy_controls_redraw, "UI widgets: something busy asks for frames");
    test_manager_register_test(ui_reduced_motion, "UI widgets: with reduced motion everything changes at once");
    test_manager_register_test(ui_window_order, "UI windows: the pressed one is in front");
    test_manager_register_test(ui_window_resize, "UI windows: resizing by edges and corners");
    test_manager_register_test(ui_window_resize_rtl, "UI window: resizing in right-to-left");
    test_manager_register_test(ui_html_windows, "UI windows: order and resizing on HTML");
    test_manager_register_test(ui_window_stays_on_screen, "UI windows: stay on a small screen, and go back");
    test_manager_register_test(ui_controls_for_fingers, "UI controls: least height, tabs on several lines");
    test_manager_register_test(ui_scrollbar_right_to_left, "UI scrollbar: at the left when right to left");
    test_manager_register_test(ui_toasts, "UI toasts: shown, faded, clicked");
    test_manager_register_test(ui_scroll_both_ways, "UI scrolling: both ways, also right to left");
    test_manager_register_test(ui_touch_fling, "UI touch: goes on scrolling, and is caught");
}
#endif  // YUI_YWMAA
