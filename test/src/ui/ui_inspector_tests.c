#ifdef YUI_YWMAA
// The inspector without a GPU: picking, its tree, and that it leaves itself out and costs nothing while it is closed.
#include "ui_inspector_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <stdlib.h>
#include <string.h>
#include <ui/ui_html.h>
#include <ui/ui_inspector.h>
#include <ui/ui_widgets.h>

//START Helpers
static UI_CONTEXT g_context, g_panel;
static TEST_POINTER g_pointer;
static UI_INSPECTOR* g_inspector;  // 0: closed
static UI_MEMORY g_memory;         // counts what the inspector and the context take
static u32 g_clicks;
static UI_ID g_button, g_label, g_row, g_box, g_layer, g_item;

// 7 units per byte, 14 high, no wrapping.
static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 7.0f, 14.0f}}};
}

static void* memory_take(void* user_data, u64 size) {
    (void)user_data;
    return malloc(size);
}

static void memory_give(void* user_data, void* memory) {
    (void)user_data;
    free(memory);
}

static void begin(E_UI_BACKEND backend) {
    ui_memory_create(&(UI_MEMORY_CONFIG){.allocate = memory_take, .free = memory_give}, &g_memory);
    ui_context_create(&(UI_CONFIG){.measure_text = measure, .default_backend = backend, .memory = &g_memory}, &g_context);
    ui_context_set_current(&g_context);
    g_pointer = (TEST_POINTER){.delta_time = 0.016f};
    g_inspector = 0;
    g_clicks = 0;
}

static void end(void) {
    ui_inspector_destroy(g_inspector);
    g_inspector = 0;
    ui_context_destroy(&g_context);
}

// A layer over everything that shows nothing, a panel with a row of two buttons, and an open menu if there is one.
static void screen_build(void) {
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_FLOATING);
    panel->layout.axis = UI_AXIS_Y;
    panel->layout.padding = UI_EDGES_ALL(10);
    panel->size[0] = UI_FIXED(200);
    panel->size[1] = UI_FIXED(200);
    panel->style.background = (Color){{{0.5f, 0.5f, 0.5f, 1.0f}}};
    g_box = panel->id;
    UI_BOX* row = ui_row_begin("row");
    row->size[0] = UI_GROW(1);
    row->size[1] = UI_FIXED(40);
    g_row = row->id;
    if (ui_button("Apply")) g_clicks++;
    g_button = ui_last_box()->id;
    ui_push_id_u64(17);
    ui_button("Pushed");
    g_item = ui_last_box()->id;
    ui_pop_id();
    ui_row_end();
    g_label = ui_label("Some text")->id;
    ui_box_end();
    UI_BOX* layer = ui_box_make("layer", UI_BOX_FLAG_FLOATING);
    layer->size[0] = layer->size[1] = UI_GROW(1);
    g_layer = layer->id;
    if (ui_menu_begin("menu", (Vector2){{{20.0f, 300.0f}}})) {
        ui_menu_item("First");
        ui_menu_end();
    }
}

static void frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(1000.0f, 700.0f);
    screen_build();
    if (g_inspector) {
        ui_inspector_update(g_inspector, "Screen");
        if (!ui_inspector_window(g_inspector)) {
            ui_inspector_destroy(g_inspector);
            g_inspector = 0;
        }
    }
    ui_end_frame();
}

static void frames(u32 count) {
    for (u32 i = 0; i < count; ++i) frame();
}

static void open(void) {
    g_inspector = ui_inspector_create(&g_memory);
    frames(3);
}

static void point_at(UI_ID id) {
    const UI_RECT rect = ui_box_from_id(id)->rect;
    g_pointer.pointer_present = true;
    g_pointer.pointer = (Vector2){{{rect.x + rect.w * 0.5f, rect.y + rect.h * 0.5f}}};
}

static void press(void) {
    g_pointer.pointer_down = true;
    frame();
    g_pointer.pointer_down = false;
    frame();
}

static void click(UI_ID id) {
    point_at(id);
    press();
}

static UI_ID shown(void) { return ui_inspector_shown(g_inspector, 0, 0); }

static b8 is_held(void) {
    b8 held;
    ui_inspector_shown(g_inspector, 0, &held);
    return held;
}

// A box in the inspector's window with this text, or with this key.
static const UI_BOX* find_in_window(const char* text, b8 is_key) {
    for (u32 i = 1; i < g_context.box_capacity; ++i) {
        const UI_BOX* box = &g_context.boxes[i];
        if (!box->id || box->last_frame_touched != g_context.frame_index || !ui_box_is_inside(box->id, g_context.tool_id)) continue;
        const char* has = is_key ? box->label : box->text;
        if (has && !strcmp(has, text)) return box;
    }
    return 0;
}

static const UI_BOX* find(const char* text) { return find_in_window(text, false); }

// The clickable part of the tree's row with this name.
static UI_ID row_of(const char* name) {
    const UI_BOX* text = find(name);
    return text ? g_context.boxes[text->parent].id : UI_ID_NONE;
}

static const UI_BOX* outline(const UI_CONTEXT* context) {
    for (u32 b = context->boxes[context->root].first_child; b; b = context->boxes[b].next_sibling) {
        if (context->boxes[b].label && !strcmp(context->boxes[b].label, "##ui_inspector_outline")) return &context->boxes[b];
    }
    return 0;
}
//END Helpers

static u8 ui_inspector_picking(void) {
    begin(UI_BACKEND_RENDERED);
    frames(2);
    open();
    expect_to_be_true(ui_inspector_is_picking(g_inspector));
    // Hovering shows the box under the pointer, and the button isn't hovered itself.
    point_at(g_button);
    frames(2);
    expect_to_be_true(shown() == g_button);
    expect_to_be_true(!is_held());
    expect_to_be_true(g_context.hot_id != g_button);
    const UI_BOX* line = outline(&g_context);
    expect_to_be_true(line != 0);
    expect_float_to_be(ui_box_from_id(g_button)->rect.x, line->rect.x);
    expect_float_to_be(ui_box_from_id(g_button)->rect.w, line->rect.w);
    point_at(g_label);
    frame();
    expect_to_be_true(shown() == g_label);
    // A row shows nothing, but it is in something that does. The layer in front of all isn't.
    const UI_RECT row = ui_box_from_id(g_row)->rect;
    g_pointer.pointer = (Vector2){{{row.x + row.w - 2.0f, row.y + row.h - 2.0f}}};
    frame();
    expect_to_be_true(shown() == g_row);
    g_pointer.pointer = (Vector2){{{100.0f, 190.0f}}};
    frame();
    expect_to_be_true(shown() == g_box);
    g_pointer.pointer = (Vector2){{{300.0f, 500.0f}}};
    frame();
    expect_to_be_true(shown() == g_layer);

    // A press holds the box and doesn't press it. Again at the same place takes what is below, and in the end the first.
    click(g_button);
    expect_to_be_true(shown() == g_button);
    expect_to_be_true(is_held());
    expect_should_be(0, g_clicks);
    press();
    expect_to_be_true(shown() == g_row);
    press();
    expect_to_be_true(shown() == g_box);
    press();
    expect_to_be_true(shown() == g_button);
    point_at(g_label);
    frames(2);
    expect_to_be_true(shown() == g_button);
    press();
    expect_to_be_true(shown() == g_label);

    // Without picking, the UI works as usual, and the box stays.
    ui_inspector_pick(g_inspector, false);
    frame();
    click(g_button);
    expect_should_be(1, g_clicks);
    expect_to_be_true(shown() == g_label);
    ui_inspector_pick(g_inspector, true);
    frame();
    point_at(g_box);
    frame();
    expect_to_be_true(!is_held());
    end();
    return true;
}

static u8 ui_inspector_keeps_popups_and_focus(void) {
    begin(UI_BACKEND_RENDERED);
    frames(2);
    ui_popup_open(ui_id_from_label("menu"));  // outside a frame there is no parent, so ask in one
    ui_popup_close();
    ui_begin_frame(1000.0f, 700.0f);
    const UI_ID menu = ui_id_from_label("menu");
    ui_popup_open(menu);
    screen_build();
    ui_end_frame();
    ui_focus_set(g_button);
    frames(2);
    expect_to_be_true(ui_popup_is_open(menu));
    open();
    click(g_label);
    expect_to_be_true(ui_popup_is_open(menu));
    expect_to_be_true(shown() == g_label);
    expect_to_be_true(ui_focus_get() == g_button);
    const UI_BOX* pick = find("Pick");
    expect_to_be_true(pick != 0);
    click(pick->id);
    expect_to_be_true(!ui_inspector_is_picking(g_inspector));
    expect_to_be_true(ui_popup_is_open(menu));
    expect_to_be_true(ui_focus_get() == g_button);
    expect_to_be_true(ui_inspector_is_used(g_inspector));  // the pointer is on its window
    // Outside, a press closes popups again.
    click(g_label);
    expect_to_be_true(!ui_popup_is_open(menu));
    expect_to_be_true(!ui_inspector_is_used(g_inspector));
    end();
    return true;
}

static u8 ui_inspector_tree(void) {
    begin(UI_BACKEND_RENDERED);
    frames(2);
    open();
    // It shows the instance's boxes, but neither its own window nor the outline.
    expect_to_be_true(row_of("panel") != UI_ID_NONE);
    expect_to_be_true(row_of("layer") != UI_ID_NONE);
    expect_to_be_true(row_of("Apply") == UI_ID_NONE);
    point_at(g_box);
    frames(2);
    expect_to_be_true(row_of("##ui_inspector") == UI_ID_NONE);
    expect_to_be_true(row_of("##ui_inspector_outline") == UI_ID_NONE);
    // On its window nothing is picked.
    const UI_ID before = shown();
    point_at(row_of("layer"));
    frames(2);
    expect_to_be_true(shown() == before);
    expect_to_be_true(ui_inspector_outlined(g_inspector, &g_context) == g_layer);  // pointing at a row outlines its box
    press();
    expect_to_be_true(shown() == g_layer);
    expect_to_be_true(is_held());
    expect_to_be_true(ui_inspector_is_picking(g_inspector));
    // Holding a box opens what it is in, and that can be closed.
    click(g_button);
    frames(2);
    expect_to_be_true(row_of("Pushed") != UI_ID_NONE);
    const u32 row = g_context.boxes[g_context.boxes[find("panel")->parent].parent].first_child;
    click(g_context.boxes[row].id);
    frame();
    expect_to_be_true(row_of("panel") != UI_ID_NONE);
    expect_to_be_true(row_of("Pushed") == UI_ID_NONE);
    // The parent button.
    click(find("Parent")->id);
    expect_to_be_true(shown() == g_row);
    // Closing its window closes it, and nothing stays.
    click(find_in_window("##close", true)->id);
    frame();
    expect_to_be_true(g_inspector == 0);
    expect_to_be_true(g_context.tool_id == UI_ID_NONE);
    expect_to_be_true(!g_context.tool_takes_pointer);
    expect_to_be_true(outline(&g_context) == 0);
    end();
    return true;
}

static u8 ui_inspector_values(void) {
    begin(UI_BACKEND_RENDERED);
    frames(2);
    open();
    click(g_item);
    frame();
    expect_to_be_true(shown() == g_item);
    expect_to_be_true(find("panel / row / Pushed") != 0);
    expect_to_be_true(find("number 17") != 0);
    expect_to_be_true(find("clickable, focusable") != 0);
    click(g_box);
    press();  // the first press took the row that is there
    click(row_of("panel"));
    frame();
    expect_to_be_true(shown() == g_box);
    expect_to_be_true(find("fixed 200") != 0);
    expect_to_be_true(find("200 x 200") != 0);
    expect_to_be_true(find("10") != 0);  // the padding
    expect_to_be_true(find("#808080FF") != 0);
    expect_to_be_true(find("floating") != 0);
    end();
    return true;
}

static u8 ui_inspector_other_instance(void) {
    begin(UI_BACKEND_RENDERED);
    ui_context_create(&(UI_CONFIG){.measure_text = measure, .max_boxes = 64}, &g_panel);
    g_inspector = ui_inspector_create(0);
    UI_ID in_panel = UI_ID_NONE;
    for (u32 i = 0; i < 6; ++i) {
        ui_context_set_current(&g_panel);
        test_pointer_set(&(TEST_POINTER){.delta_time = 0.016f, .pointer_present = true, .pointer = {{{30.0f, 20.0f}}}, .pointer_down = i == 4});
        ui_begin_frame(300.0f, 200.0f);
        if (ui_button("In the world")) g_clicks++;
        in_panel = ui_last_box()->id;
        ui_inspector_update(g_inspector, "Panel");
        ui_end_frame();
        ui_context_set_current(&g_context);
        frame();
    }
    const UI_CONTEXT* where;
    b8 held;
    expect_to_be_true(ui_inspector_shown(g_inspector, &where, &held) == in_panel);
    expect_to_be_true(where == &g_panel);
    expect_to_be_true(held);
    expect_should_be(0, g_clicks);
    // Outlined there, and the window is only on the screen.
    expect_to_be_true(outline(&g_panel) != 0);
    expect_to_be_true(outline(&g_context) == 0);
    expect_to_be_true(g_panel.tool_id == UI_ID_NONE);
    expect_to_be_true(find("In the world") != 0);
    expect_to_be_true(find("Panel") != 0);
    // The panel goes away while its box is shown.
    ui_inspector_context_forget(g_inspector, &g_panel);
    expect_to_be_true(!g_panel.tool_takes_pointer);
    ui_context_destroy(&g_panel);
    memset(&g_panel, 0xAA, sizeof(g_panel));
    ui_context_set_current(&g_context);
    frames(2);
    expect_to_be_true(shown() == UI_ID_NONE);
    expect_to_be_true(find("Panel") == 0);
    end();
    return true;
}

static u8 ui_inspector_closed_costs_nothing(void) {
    begin(UI_BACKEND_RENDERED);
    frames(3);
    const u32 boxes = g_context.live_count, drawn = g_context.draw_order_count;
    const u32 allocations = g_memory.allocation_count;
    const u64 used = g_memory.used, frame_memory = g_context.frame_memory.allocated;
    const f32 delay = ui_next_frame_delay();
    open();
    expect_to_be_true(g_context.live_count > boxes);
    expect_to_be_true(g_memory.used > used);
    expect_to_be_true(g_memory.allocation_count == allocations + 1);
    expect_to_be_true(ui_next_frame_delay() < delay);
    ui_inspector_destroy(g_inspector);
    g_inspector = 0;
    frames(2);
    expect_should_be(boxes, g_context.live_count);
    expect_should_be(drawn, g_context.draw_order_count);
    expect_to_be_true(g_memory.used == used);
    expect_to_be_true(g_context.frame_memory.allocated == frame_memory);
    expect_to_be_true(ui_next_frame_delay() == delay);
    // Without memory it stays closed.
    ui_memory_lock(&g_memory, true);
    expect_to_be_true(ui_inspector_create(&g_memory) == 0);
    ui_memory_lock(&g_memory, false);
    end();
    return true;
}

//START The page
static UI_HTML_STATE g_html;

static u32 html_diff(void) {
    g_html.inspect = !g_inspector ? UI_HTML_INSPECT_CLOSED : ui_inspector_is_picking(g_inspector) ? UI_HTML_INSPECT_PICKING : UI_HTML_INSPECT_OPEN;
    g_html.inspect_id = ui_inspector_outlined(g_inspector, &g_context);
    return ui_html_diff(&g_html, &g_context);
}

// The last command, if it is about the inspector.
static b8 html_inspects(u32 size, u32* out_handle, u32* out_mode) {
    if (size < 12) return false;
    u32 words[3];
    memcpy(words, (const u8*)g_html.commands + size - 12, sizeof(words));
    *out_handle = words[1];
    *out_mode = words[2];
    return words[0] == UI_HTML_OP_INSPECT;
}

static void html_event(UI_ID id, b8 is_pressed) {
    u32 events[UI_HTML_EVENT_HEADER_WORDS + 4] = {4, 4, UI_HTML_EVENT_INSPECT, id ? (u32)(ui_box_from_id(id) - g_context.boxes) : 0, 4, is_pressed};
    ui_html_events_apply(&g_html, events);
}

static void html_screen(void) {
    ui_begin_frame(1000.0f, 700.0f);
    ui_panel_begin("settings", 0);
    if (ui_button("Apply")) g_clicks++;
    g_button = ui_last_box()->id;
    g_label = ui_label("Text")->id;
    ui_panel_end();
    if (g_inspector) {
        ui_inspector_update(g_inspector, "Screen");
        ui_inspector_window(g_inspector);
    }
    ui_end_frame();
}

static u8 ui_inspector_html(void) {
    begin(UI_BACKEND_HTML);
    ui_html_create(g_context.box_capacity, &g_html);
    html_screen();
    html_diff();
    html_screen();
    expect_should_be(0, html_diff());
    u32 handle, mode;
    g_inspector = ui_inspector_create(0);
    html_screen();
    expect_to_be_true(html_inspects(html_diff(), &handle, &mode));
    expect_should_be(0, handle);
    expect_should_be(UI_HTML_INSPECT_PICKING, mode);
    // The page says what is under the pointer, and the outline is the page's.
    ui_pointer_external_set(true);
    html_event(g_button, false);
    html_screen();
    expect_to_be_true(shown() == g_button);
    expect_to_be_true(!is_held());
    expect_to_be_true(outline(&g_context) == 0);
    expect_to_be_true(html_inspects(html_diff(), &handle, &mode));
    expect_to_be_true(g_html.nodes[handle].live && ui_html_handle_id(&g_html, handle) == g_button);
    html_event(g_label, true);
    html_screen();
    html_diff();
    expect_to_be_true(shown() == g_label);
    expect_to_be_true(is_held());
    html_event(g_button, false);
    html_screen();
    html_diff();
    expect_to_be_true(shown() == g_label);
    // On the tree the page says which row it is.
    const UI_ID row = row_of("Apply");
    expect_to_be_true(row != UI_ID_NONE);
    html_event(row, false);
    html_screen();
    html_screen();
    expect_to_be_true(ui_inspector_outlined(g_inspector, &g_context) == g_button);
    expect_to_be_true(shown() == g_label);
    expect_should_be(0, g_clicks);
    html_diff();
    // Closed, the page is told once.
    ui_inspector_destroy(g_inspector);
    g_inspector = 0;
    html_screen();
    expect_to_be_true(html_inspects(html_diff(), &handle, &mode));
    expect_should_be(UI_HTML_INSPECT_CLOSED, mode);
    html_screen();
    expect_should_be(0, html_diff());
    ui_html_destroy(&g_html);
    end();
    return true;
}
//END The page

void ui_inspector_register_tests(void) {
    test_manager_register_test(ui_inspector_picking, "UI inspector: picking, holding, the box below");
    test_manager_register_test(ui_inspector_keeps_popups_and_focus, "UI inspector: popups and the focus stay");
    test_manager_register_test(ui_inspector_tree, "UI inspector: its tree, without itself");
    test_manager_register_test(ui_inspector_values, "UI inspector: path, pushed number, sizes, colors");
    test_manager_register_test(ui_inspector_other_instance, "UI inspector: a panel in the world, also when it goes away");
    test_manager_register_test(ui_inspector_closed_costs_nothing, "UI inspector: closed, it costs nothing");
    test_manager_register_test(ui_inspector_html, "UI inspector: on the page");
}
#endif  // YUI_YWMAA
