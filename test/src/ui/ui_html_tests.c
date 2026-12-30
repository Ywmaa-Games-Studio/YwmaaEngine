#ifdef YUI_YWMAA
#include "ui_html_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <defines.h>
#include <string.h>
#include <core/ymemory.h>
#include <ui/ui_draw.h>
#include <ui/ui_graph.h>
#include <ui/ui_html.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>

//START Helpers
typedef struct COMMAND_COUNTS {
    u32 ops[UI_HTML_OP_SET_ARIA + 1];
    u32 total;
    u32 last_text_handle;
    char last_text[128];
    u32 last_insert[3];  // handle, parent, previous
    b8 valid;
} COMMAND_COUNTS;

// Walks a command buffer the way web/ui_dom.js does.
static COMMAND_COUNTS commands_read(const UI_HTML_STATE* html, u32 size) {
    COMMAND_COUNTS counts = {0};
    counts.valid = true;
    const u32* words = (const u32*)html->commands;
    u32 i = 0, end = size / 4;
    while (i < end) {
        u32 op = words[i], handle = words[i + 1];
        if (op == 0 || op > UI_HTML_OP_SET_ARIA) {
            counts.valid = false;
            break;
        }
        counts.ops[op]++;
        counts.total++;
        switch (op) {
            case UI_HTML_OP_CREATE: i += 3; break;
            case UI_HTML_OP_FOCUS:
            case UI_HTML_OP_REMOVE: i += 2; break;
            case UI_HTML_OP_SET_ARIA: i += 7 + ((words[i + 6] + 3) / 4); break;
            case UI_HTML_OP_INSERT:
                counts.last_insert[0] = handle;
                counts.last_insert[1] = words[i + 2];
                counts.last_insert[2] = words[i + 3];
                i += 4;
                break;
            case UI_HTML_OP_SET_FLAGS: i += 3; break;
            case UI_HTML_OP_SET_CHECKED: i += 3; break;
            case UI_HTML_OP_SET_RANGE: i += 6; break;
            case UI_HTML_OP_SET_SCROLL: i += 4; break;
            case UI_HTML_OP_SET_PAINT: {
                u32 cmd_count = words[i + 2];
                u32 text_bytes = words[i + 3];
                i += 4 + cmd_count * 32 + ((text_bytes + 3) / 4);
                break;
            }
            default: {
                u32 length = words[i + 2];
                if (op == UI_HTML_OP_SET_TEXT) {
                    u32 n = length < sizeof(counts.last_text) - 1 ? length : (u32)sizeof(counts.last_text) - 1;
                    ycopy_memory(counts.last_text, &words[i + 3], n);
                    counts.last_text[n] = 0;
                    counts.last_text_handle = handle;
                }
                i += 3 + ((length + 3) / 4);
                break;
            }
        }
    }
    if (i != end) counts.valid = false;
    return counts;
}

static UI_CONTEXT g_html_context;
static UI_HTML_STATE g_html;

static void html_begin(void) {
    UI_CONFIG config = {.default_backend = UI_BACKEND_HTML};
    ui_context_create(&config, &g_html_context);
    ui_context_set_current(&g_html_context);
    ui_html_create(g_html_context.box_capacity, &g_html);
}

static void html_end(void) {
    ui_html_destroy(&g_html);
    ui_context_destroy(&g_html_context);
}

typedef struct PANEL_OPTIONS {
    const char* status;
    b8 with_extra;   // a label between the title and the button
    b8 swap;         // the two buttons in the other order
} PANEL_OPTIONS;

static b8 g_clicked_ok, g_clicked_cancel;

static COMMAND_COUNTS panel_frame(PANEL_OPTIONS options) {
    ui_begin_frame(800, 600);
    ui_panel_begin("settings", 0);
    ui_label("Settings");
    if (options.with_extra) ui_label("Extra");
    ui_paragraph(options.status ? options.status : "Ready.");
    ui_row_begin("buttons");
    if (options.swap) {
        g_clicked_cancel = ui_button("Cancel");
        g_clicked_ok = ui_button("OK");
    } else {
        g_clicked_ok = ui_button("OK");
        g_clicked_cancel = ui_button("Cancel");
    }
    ui_row_end();
    ui_panel_end();
    ui_end_frame();
    u32 size = ui_html_diff(&g_html, &g_html_context);
    return commands_read(&g_html, size);
}
//END Helpers

u8 ui_html_first_frame_then_idle() {
    html_begin();
    COMMAND_COUNTS first = panel_frame((PANEL_OPTIONS){0});
    expect_to_be_true(first.valid);
    // panel, title, paragraph, row, 2 buttons
    expect_should_be(6, first.ops[UI_HTML_OP_CREATE]);
    expect_should_be(6, first.ops[UI_HTML_OP_INSERT]);
    expect_should_be(6, first.ops[UI_HTML_OP_SET_STYLE]);
    expect_should_be(4, first.ops[UI_HTML_OP_SET_TEXT]);  // the containers have no text
    expect_should_be(0, first.ops[UI_HTML_OP_REMOVE]);

    // Nothing changed: no commands at all.
    COMMAND_COUNTS idle = panel_frame((PANEL_OPTIONS){0});
    expect_should_be(0, idle.total);
    idle = panel_frame((PANEL_OPTIONS){0});
    expect_should_be(0, idle.total);

    // HTML panels are not in engine layout or drawing.
    u32 draw_count = 0;
    ui_draw_order_get(&draw_count);
    expect_should_be(1, draw_count);  // just the root
    html_end();
    return true;
}

u8 ui_html_text_change_only() {
    html_begin();
    panel_frame((PANEL_OPTIONS){0});
    COMMAND_COUNTS changed = panel_frame((PANEL_OPTIONS){.status = "Applied 1 time."});
    expect_to_be_true(changed.valid);
    expect_should_be(1, changed.total);
    expect_should_be(1, changed.ops[UI_HTML_OP_SET_TEXT]);
    expect_to_be_true(changed.last_text[0] == 'A');
    html_end();
    return true;
}

u8 ui_html_insert_remove_reorder() {
    html_begin();
    panel_frame((PANEL_OPTIONS){0});

    // A label appears after the title. Anonymous boxes are keyed by position, so the label takes
    // over the paragraph's box (a text and style change), and the paragraph, one place further
    // on, is the one new element.
    COMMAND_COUNTS added = panel_frame((PANEL_OPTIONS){.with_extra = true});
    expect_to_be_true(added.valid);
    expect_should_be(1, added.ops[UI_HTML_OP_CREATE]);
    expect_should_be(0, added.ops[UI_HTML_OP_REMOVE]);
    expect_should_be(2, added.ops[UI_HTML_OP_SET_TEXT]);

    COMMAND_COUNTS removed = panel_frame((PANEL_OPTIONS){0});
    expect_to_be_true(removed.valid);
    expect_to_be_true(removed.ops[UI_HTML_OP_REMOVE] >= 1);

    // Keyed buttons swap places: moved, not recreated.
    COMMAND_COUNTS swapped = panel_frame((PANEL_OPTIONS){.swap = true});
    expect_to_be_true(swapped.valid);
    expect_should_be(0, swapped.ops[UI_HTML_OP_CREATE]);
    expect_should_be(0, swapped.ops[UI_HTML_OP_REMOVE]);
    expect_to_be_true(swapped.ops[UI_HTML_OP_INSERT] >= 1);

    // Everything goes away when the panel isn't built.
    ui_begin_frame(800, 600);
    ui_end_frame();
    COMMAND_COUNTS gone = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_should_be(6, gone.ops[UI_HTML_OP_REMOVE]);
    expect_should_be(6, gone.total);
    html_end();
    return true;
}

u8 ui_html_click_event() {
    html_begin();
    panel_frame((PANEL_OPTIONS){0});
    UI_ID ok_id = UI_ID_NONE;
    u32 ok_handle = 0;
    for (u32 h = 1; h < g_html.node_capacity; ++h) {
        UI_BOX* box = &g_html_context.boxes[h];
        if (g_html.nodes[h].live && box->role == UI_ROLE_BUTTON && box->text_length == 2) {
            ok_handle = h;
            ok_id = box->id;
        }
    }
    expect_to_be_true(ok_handle != 0);
    expect_to_be_true(ui_html_handle_id(&g_html, ok_handle) == ok_id);
    expect_to_be_true(ui_html_handle_id(&g_html, 0) == UI_ID_NONE);

    // The DOM reported a click: the button says so during the next frame only.
    ui_event_click(ui_html_handle_id(&g_html, ok_handle));
    panel_frame((PANEL_OPTIONS){0});
    expect_to_be_true(g_clicked_ok);
    expect_to_be_false(g_clicked_cancel);
    panel_frame((PANEL_OPTIONS){0});
    expect_to_be_false(g_clicked_ok);
    html_end();
    return true;
}

u8 ui_html_backend_choice() {
    html_begin();
    ui_begin_frame(800, 600);
    // RENDERED on request, also when the default is HTML.
    UI_BOX* rendered = ui_panel_begin("rendered", &(UI_PANEL_CONFIG){.backend = UI_BACKEND_RENDERED});
    // A nested panel stays in its parent's tree.
    UI_BOX* nested = ui_panel_begin("nested", &(UI_PANEL_CONFIG){.backend = UI_BACKEND_HTML});
    ui_panel_end();
    ui_panel_end();
    UI_BOX* html = ui_panel_begin("html", 0);
    ui_panel_end();
    ui_end_frame();
    expect_should_be(g_html_context.root, rendered->parent);
    expect_should_be(rendered - g_html_context.boxes, nested->parent);
    expect_should_be(g_html_context.html_root, html->parent);
    html_end();
    return true;
}

u8 ui_html_css() {
    UI_BOX parent = {0};
    parent.layout.axis = UI_AXIS_X;
    parent.size[UI_AXIS_X] = UI_FIXED(200);
    UI_BOX box = {0};
    box.size[UI_AXIS_X] = UI_GROW(2);
    box.size[UI_AXIS_Y] = UI_FIXED(30);
    box.style.background = (Color){{{1.0f, 0.5f, 0.0f, 0.5f}}};
    char css[512];
    ui_html_css_build(&box, &parent, css, sizeof(css));
    // GROW on a row's main axis, FIXED on its cross axis (section 4's table).
    expect_to_be_true(strstr(css, "flex:2 1 0px;min-width:0;") != 0);
    expect_to_be_true(strstr(css, "height:30px;") != 0);
    expect_to_be_true(strstr(css, "background-color:rgba(255,128,0,0.5);") != 0);

    // In a FIT parent it counts as FIT, as in the engine.
    parent.size[UI_AXIS_X] = UI_FIT();
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "flex:0 0 auto;") != 0);
    parent.size[UI_AXIS_X] = UI_FIXED(200);

    // Only rows wrap.
    UI_BOX wrapping = {.layout = {.axis = UI_AXIS_X, .gap = 8.0f, .wrap = true, .line_gap = 4.0f}};
    ui_html_css_build(&wrapping, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "gap:8px;flex-wrap:wrap;align-content:flex-start;row-gap:4px;") != 0);
    wrapping.layout.axis = UI_AXIS_Y;
    ui_html_css_build(&wrapping, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "wrap") == 0);

    // Grids, and what their children take.
    UI_SIZE columns[3] = {UI_FIT(), UI_FIXED(40), UI_GROW(2)};
    columns[2].min = 50.0f;
    UI_BOX grid = {.columns = columns, .column_count = 3, .layout = {.gap = 8.0f, .line_gap = 4.0f, .main_align = UI_ALIGN_CENTER}};
    grid.size[UI_AXIS_X] = UI_GROW(1);
    ui_html_css_build(&grid, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "display:grid;grid-template-columns:max-content 40px minmax(50px,2fr);") != 0);
    expect_to_be_true(strstr(css, "gap:8px;row-gap:4px;justify-items:center;align-items:flex-start;") != 0);
    grid.layout.columns_repeat = true;  // not with a FIT column
    ui_html_css_build(&grid, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "repeat") == 0);
    UI_BOX field = {.layout = {.column_span = 7}};
    field.size[UI_AXIS_X] = UI_GROW(1);
    ui_html_css_build(&field, &grid, css, sizeof(css));
    expect_to_be_true(strstr(css, "grid-column:span 3;width:100%;") != 0);
    field.layout.column_span = UI_COLUMN_SPAN_ALL;
    ui_html_css_build(&field, &grid, css, sizeof(css));
    expect_to_be_true(strstr(css, "grid-column:1/-1;") != 0);
    grid.columns = &columns[2];
    grid.column_count = 1;
    ui_html_css_build(&grid, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "grid-template-columns:repeat(auto-fill,minmax(50px,2fr));") != 0);

    // A FIT box that scrolls shrinks when its parent has no room, but not inside a parent that scrolls.
    UI_BOX column = {0};
    column.layout.axis = UI_AXIS_Y;
    UI_BOX body = {0};
    body.flags = UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP;
    ui_html_css_build(&body, &column, css, sizeof(css));
    expect_to_be_true(strstr(css, "flex:0 1 auto;") != 0);
    expect_to_be_true(strstr(css, "min-height:0;") != 0);
    column.flags = UI_BOX_FLAG_SCROLL_Y;
    ui_html_css_build(&body, &column, css, sizeof(css));
    expect_to_be_true(strstr(css, "flex:0 0 auto;") != 0);

    // A checkbox's colors are for its tick square, not for the row.
    UI_BOX check = {.role = UI_ROLE_CHECKBOX};
    check.style = (UI_STYLE){.background = box.style.background, .border_color = box.style.background, .border_width = 1.0f, .corner_radius = 4.0f};
    ui_html_css_build(&check, &column, css, sizeof(css));
    expect_to_be_true(strstr(css, "background-color") == 0);
    expect_to_be_true(strstr(css, "border") == 0);

    // A tiny buffer is cut short but still terminated.
    char small[8];
    u32 length = ui_html_css_build(&box, &parent, small, sizeof(small));
    expect_should_be(7, length);
    expect_should_be(0, small[7]);
    return true;
}

//START Text input
static char g_name[16];
static u32 g_name_result;

static COMMAND_COUNTS input_frame(void) {
    ui_begin_frame(800, 600);
    ui_panel_begin("form", 0);
    g_name_result = ui_text_input("name", g_name, sizeof(g_name));
    ui_panel_end();
    ui_end_frame();
    return commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
}

// Appends a record the way web/ui_dom.js writes one.
static void event_write(u32* buffer, u32 type, u32 handle, const char* text) {
    u32 length = text ? (u32)strlen(text) : 0;
    u32* record = buffer + UI_HTML_EVENT_HEADER_WORDS + buffer[0];
    record[0] = type;
    record[1] = handle;
    record[2] = length;
    memset(&record[3], 0, (length + 3) & ~3u);
    if (length) memcpy(&record[3], text, length);
    buffer[0] += 3 + ((length + 3) / 4);
}

u8 ui_html_text_input() {
    html_begin();
    memset(g_name, 0, sizeof(g_name));
    memcpy(g_name, "Sam", 3);
    COMMAND_COUNTS first = input_frame();
    u32 handle = 0;
    for (u32 h = 1; h < g_html.node_capacity; ++h) {
        if (g_html.nodes[h].live && g_html_context.boxes[h].role == UI_ROLE_TEXT_INPUT) handle = h;
    }
    expect_to_be_true(handle != 0);
    // The value goes to the <input> as its text.
    expect_should_be(handle, first.last_text_handle);
    expect_to_be_true(strcmp(first.last_text, "Sam") == 0);

    // The user focuses it, types (Arabic too), then presses Enter.
    u32 events[UI_HTML_EVENT_HEADER_WORDS + 64] = {0, 64};
    event_write(events, UI_HTML_EVENT_FOCUS, handle, 0);
    event_write(events, UI_HTML_EVENT_TEXT_CHANGED, handle, "Sami");
    event_write(events, UI_HTML_EVENT_TEXT_CHANGED, handle, "Sami \xD8\xB3");
    event_write(events, UI_HTML_EVENT_SUBMIT, handle, 0);
    ui_html_events_apply(&g_html, events);
    expect_should_be(0, events[0]);
    expect_to_be_true(ui_wants_keyboard());

    COMMAND_COUNTS typed = input_frame();
    expect_should_be((UI_TEXT_INPUT_CHANGED | UI_TEXT_INPUT_SUBMITTED), g_name_result);
    expect_to_be_true(strcmp(g_name, "Sami \xD8\xB3") == 0);
    // The value goes back (the element ignores an equal one); the focused style changes.
    expect_to_be_true(strcmp(typed.last_text, "Sami \xD8\xB3") == 0);

    // Too long for the buffer: cut at a codepoint, and the <input> is told.
    event_write(events, UI_HTML_EVENT_TEXT_CHANGED, handle, "abcdefghijklmn\xD8\xB3");  // 14 + 2 bytes; room for 15
    ui_html_events_apply(&g_html, events);
    COMMAND_COUNTS cut = input_frame();
    expect_to_be_true(strcmp(g_name, "abcdefghijklmn") == 0);
    expect_to_be_true(strcmp(cut.last_text, "abcdefghijklmn") == 0);

    // Blur: keyboard back to the game.
    event_write(events, UI_HTML_EVENT_BLUR, handle, 0);
    ui_html_events_apply(&g_html, events);
    expect_to_be_false(ui_wants_keyboard());
    input_frame();
    expect_should_be(0, g_name_result);

    // Events for an element that is gone do nothing.
    event_write(events, UI_HTML_EVENT_FOCUS, handle + 100, 0);
    ui_html_events_apply(&g_html, events);
    expect_to_be_false(ui_wants_keyboard());
    html_end();
    return true;
}
//END Text input

//START Controls
static void event_write_floats(u32* buffer, E_UI_HTML_EVENT type, u32 handle, const f32* values, u32 count) {
    u32 bytes = count * 4;
    u32 at = UI_HTML_EVENT_HEADER_WORDS + buffer[0];
    buffer[at] = type;
    buffer[at + 1] = handle;
    buffer[at + 2] = bytes;
    ycopy_memory(&buffer[at + 3], values, bytes);
    buffer[0] += 3 + count;
}

u8 ui_html_checkbox_slider_scroll() {
    html_begin();
    b8 checked = false;
    f32 slider = 0.25f;
    UI_BOX* cb = 0;
    UI_BOX* sl = 0;
    UI_BOX* sc = 0;

    ui_begin_frame(800, 600);
    ui_panel_begin("controls", 0);
    ui_checkbox("Enable", &checked);
    cb = ui_last_box();
    ui_slider("Volume", &slider, 0.0f, 1.0f);
    sl = ui_last_box();
    sc = ui_scroll_begin("Log", 100.0f);
    ui_scroll_end();
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS first = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_to_be_true(first.valid);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_CHECKED]);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_RANGE]);

    // Idle frame emits nothing.
    ui_begin_frame(800, 600);
    ui_panel_begin("controls", 0);
    ui_checkbox("Enable", &checked);
    ui_slider("Volume", &slider, 0.0f, 1.0f);
    ui_scroll_begin("Log", 100.0f);
    ui_scroll_end();
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS idle = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_should_be(0, idle.total);

    // Send DOM events for checkbox, slider, and scroll.
    u32 cb_handle = (u32)(cb - g_html_context.boxes);
    u32 sl_handle = (u32)(sl - g_html_context.boxes);
    u32 sc_handle = (u32)(sc - g_html_context.boxes);
    u32 events[64] = {0, 62};
    f32 one = 1.0f, val = 0.75f, scr[2] = {0.0f, 42.0f};
    event_write_floats(events, UI_HTML_EVENT_VALUE_CHANGED, cb_handle, &one, 1);
    event_write_floats(events, UI_HTML_EVENT_VALUE_CHANGED, sl_handle, &val, 1);
    event_write_floats(events, UI_HTML_EVENT_SCROLL, sc_handle, scr, 2);
    ui_html_events_apply(&g_html, events);

    b8 cb_changed = false, sl_changed = false;
    ui_begin_frame(800, 600);
    ui_panel_begin("controls", 0);
    cb_changed = ui_checkbox("Enable", &checked);
    sl_changed = ui_slider("Volume", &slider, 0.0f, 1.0f);
    sc = ui_scroll_begin("Log", 100.0f);
    ui_scroll_end();
    ui_panel_end();
    ui_end_frame();
    expect_to_be_true(cb_changed);
    expect_to_be_true(checked);
    expect_to_be_true(sl_changed);
    expect_float_to_be(0.75f, slider);
    expect_to_be_true(sc != 0);
    html_end();
    return true;
}
//END Controls

u8 ui_html_dropdown_tabs_tooltip_vlist() {
    html_begin();
    i32 selected = 0;
    i32 active_tab = 0;
    const char* items[3] = {"Low", "Medium", "High"};
    const char* tabs[2] = {"General", "Widgets"};

    ui_begin_frame(800, 600);
    ui_panel_begin("panel", 0);
    ui_tabs("tabs", &active_tab, tabs, 2);
    ui_dropdown("quality", &selected, items, 3);
    ui_tooltip("Pick render quality");
    UI_VLIST_RANGE range = ui_vlist_begin("items", 10000, 20.0f, 120.0f);
    expect_to_be_true(range.first == 0);
    expect_to_be_true(range.last < 30);
    for (u32 i = range.first; i < range.last; ++i) {
        ui_push_id_u64(i);
        ui_label("Row");
        ui_pop_id();
    }
    ui_vlist_end();
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS first = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_to_be_true(first.valid);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_TOOLTIP]);
    // 10,000 items should only create a tiny number of boxes.
    expect_to_be_true(g_html_context.live_count < 60);

    // Click second tab via DOM click.
    ui_push_id_u64(0); // dummy check
    ui_pop_id();
    UI_ID tab_id = 0;
    for (u32 i = 1; i < g_html_context.box_capacity; ++i) {
        UI_BOX* b = &g_html_context.boxes[i];
        if (b->role == UI_ROLE_BUTTON && b->text && strcmp(b->text, "Widgets") == 0) {
            tab_id = b->id;
            break;
        }
    }
    expect_to_be_true(tab_id != 0);
    ui_event_click(tab_id);
    b8 tab_changed = false;
    ui_begin_frame(800, 600);
    ui_panel_begin("panel", 0);
    tab_changed = ui_tabs("tabs", &active_tab, tabs, 2);
    ui_panel_end();
    ui_end_frame();
    expect_to_be_true(tab_changed);
    expect_should_be(1, active_tab);
    html_end();
    return true;
}

u8 ui_html_image_tree_window_nineslice() {
    html_begin();
    b8 expanded = true;
    b8 win_open = true;
    Vector2 win_pos = {{{100.0f, 80.0f}}};
    Vector2 win_size = {{{260.0f, 180.0f}}};

    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_panel_begin("panel", 0);
    panel->style.image_source = "panel_bg.png";
    panel->style.nine_slice = UI_EDGES_ALL(8.0f);
    ui_image("logo", 0, "logo.png", 64.0f, 64.0f);
    if (ui_tree_item_begin("Root", &expanded, false)) {
        ui_tree_item_begin("Leaf", 0, true);
        ui_tree_item_end();
    }
    ui_panel_end();
    if (ui_window_begin("Inspector", &win_pos, &win_size, &win_open)) {
        ui_label("Inside window");
        ui_window_end();
    }
    ui_end_frame();
    COMMAND_COUNTS first = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_to_be_true(first.valid);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_IMAGE]);

    // Verify nine-slice CSS output.
    char css[1024];
    ui_html_css_build(panel, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "border-image-source") != 0);
    html_end();

    // Verify nine-slice RENDERED emits 9 quads in 1 batch.
    UI_CONFIG rconfig = {.default_backend = UI_BACKEND_RENDERED};
    UI_CONTEXT rctx;
    ui_context_create(&rconfig, &rctx);
    ui_context_set_current(&rctx);
    ui_begin_frame(800, 600);
    UI_BOX* box = ui_box_make("nineslice", 0);
    box->size[UI_AXIS_X] = UI_FIXED(120.0f);
    box->size[UI_AXIS_Y] = UI_FIXED(80.0f);
    static i32 dummy_map = 0;
    box->style.texture = (UI_TEXTURE)&dummy_map;
    box->style.nine_slice = UI_EDGES_ALL(8.0f);
    box->style.nine_slice_size = (Vector2){{{64.0f, 64.0f}}};
    ui_end_frame();

    UI_DRAW_LIST draw_list;
    ui_draw_list_create(64, &draw_list);
    UI_DRAW_CONFIG dcfg = {.viewport_width = 800.0f, .viewport_height = 600.0f, .scale = 1.0f};
    ui_draw_build(&rctx, &dcfg, &draw_list);
    expect_should_be(9, draw_list.quad_count);
    expect_should_be(1, draw_list.batch_count);
    ui_draw_list_destroy(&draw_list);
    ui_context_destroy(&rctx);
    return true;
}

u8 ui_paint_and_html_canvas() {
    html_begin();
    Color white = {{{1, 1, 1, 1}}}, red = {{{1, 0, 0, 1}}}, blue = {{{0, 0, 1, 1}}};
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    UI_PAINT_LIST* p1 = ui_paint_list_begin(16);
    ui_paint_rect(p1, 0, 0, 100, 50, 4, red);
    ui_paint_circle(p1, 50, 50, 10, white);
    ui_paint_line(p1, 0, 0, 100, 100, 2, blue);
    ui_paint_bezier(p1, 0, 50, 30, 0, 70, 100, 100, 50, 2, white);
    ui_paint_gradient_rect(p1, 10, 10, 40, 40, red, white, blue, white);
    u64 h1 = p1->hash;
    ui_custom_canvas("curve", "Curve Editor", 200, 120, p1);
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS first = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_to_be_true(first.valid);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_PAINT]);

    // Same commands -> same hash -> zero OP_SET_PAINT commands.
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    UI_PAINT_LIST* p2 = ui_paint_list_begin(16);
    ui_paint_rect(p2, 0, 0, 100, 50, 4, red);
    ui_paint_circle(p2, 50, 50, 10, white);
    ui_paint_line(p2, 0, 0, 100, 100, 2, blue);
    ui_paint_bezier(p2, 0, 50, 30, 0, 70, 100, 100, 50, 2, white);
    ui_paint_gradient_rect(p2, 10, 10, 40, 40, red, white, blue, white);
    expect_to_be_true(p2->hash == h1);
    ui_custom_canvas("curve", "Curve Editor", 200, 120, p2);
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS idle = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_should_be(0, idle.ops[UI_HTML_OP_SET_PAINT]);
    html_end();

    // Verify RENDERED quad emission (1 bg + 1 rect + 1 circle + 1 line + 20 bezier + 1 gradient = 25 quads in 1 batch).
    UI_CONFIG rconfig = {.default_backend = UI_BACKEND_RENDERED};
    UI_CONTEXT rctx;
    ui_context_create(&rconfig, &rctx);
    ui_context_set_current(&rctx);
    ui_begin_frame(800, 600);
    UI_PAINT_LIST* p3 = ui_paint_list_begin(16);
    ui_paint_rect(p3, 0, 0, 100, 50, 4, red);
    ui_paint_circle(p3, 50, 50, 10, white);
    ui_paint_line(p3, 0, 0, 100, 100, 2, blue);
    ui_paint_bezier(p3, 0, 50, 30, 0, 70, 100, 100, 50, 2, white);
    ui_paint_gradient_rect(p3, 10, 10, 40, 40, red, white, blue, white);
    ui_custom_canvas("curve", "Curve Editor", 200, 120, p3);
    ui_end_frame();
    UI_DRAW_LIST draw_list;
    ui_draw_list_create(64, &draw_list);
    UI_DRAW_CONFIG dcfg = {.viewport_width = 800, .viewport_height = 600, .scale = 1};
    ui_draw_build(&rctx, &dcfg, &draw_list);
    expect_should_be(25, draw_list.quad_count);
    expect_should_be(2, draw_list.batch_count);  // 1 bg box + 1 clipped custom paint batch

    // Verify horizontal UI_PAINT_LINE quad has the exact same triangle winding sign as UI_PAINT_RECT
    // (otherwise Vulkan/WebGPU backface-cull lines and bezier curves).
    const UI_VERTEX* rv = &draw_list.vertices[1 * 4];  // quad 1: rect
    const UI_VERTEX* lv = &draw_list.vertices[3 * 4];  // quad 3: line (quad 0=bg, 1=rect, 2=circle, 3=line)
    f32 rect_area = (rv[1].position.x - rv[2].position.x) * (rv[0].position.y - rv[2].position.y) -
                    (rv[1].position.y - rv[2].position.y) * (rv[0].position.x - rv[2].position.x);
    f32 line_area = (lv[1].position.x - lv[2].position.x) * (lv[0].position.y - lv[2].position.y) -
                    (lv[1].position.y - lv[2].position.y) * (lv[0].position.x - lv[2].position.x);
    expect_to_be_true(rect_area < 0.0f && line_area < 0.0f);
    ui_draw_list_destroy(&draw_list);
    ui_context_destroy(&rctx);
    return true;
}

u8 ui_html_viewport_rect_sync() {
    html_begin();
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    ui_viewport("view3d", 0, 320, 200);
    UI_BOX* vp = ui_last_box();
    ui_panel_end();
    ui_end_frame();
    COMMAND_COUNTS first = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    expect_to_be_true(first.valid);

    u32 handle = (u32)(vp - g_html_context.boxes);
    u32 events[32] = {0, 30};
    f32 rect_vals[4] = {10.0f, 20.0f, 320.0f, 200.0f};
    event_write_floats(events, UI_HTML_EVENT_RECT, handle, rect_vals, 4);
    ui_html_events_apply(&g_html, events);

    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    UI_RECT r = ui_viewport("view3d", 0, 320, 200);
    ui_panel_end();
    ui_end_frame();
    expect_float_to_be(10.0f, r.x);
    expect_float_to_be(20.0f, r.y);
    expect_float_to_be(320.0f, r.w);
    expect_float_to_be(200.0f, r.h);
    html_end();
    return true;
}

//START Drag sources and files
static UI_BOX *g_source, *g_target, *g_target_text;
static b8 g_source_dropped;
static u32 g_target_files;
static UI_FILES g_target_got;

static COMMAND_COUNTS source_frame(UI_FILES files) {
    UI_INPUT input = {.delta_time = 0.016f, .files = files};
    ui_input_set(&input);
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    g_source = ui_box_make("source", UI_BOX_FLAG_CLICKABLE);
    ui_drag_source(g_source, 1, 7, "سبعة");
    g_target = ui_box_begin("target", 0);
    g_target_text = ui_label("text in it");
    ui_box_end();
    u64 id = 0;
    g_source_dropped = ui_drop_target(g_target, 1, &id) && id == 7;
    g_target_files = ui_file_target(g_target, &g_target_got);
    ui_panel_end();
    ui_drag_preview();
    ui_end_frame();
    return commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
}

static u32 handle_of(const UI_BOX* box) { return (u32)(box - g_html_context.boxes); }

// As web/ui_dom.js writes it.
static void page_event(u32 type, u32 handle, f32 x, f32 y, u32 last) {
    u32 events[UI_HTML_EVENT_HEADER_WORDS + 6] = {6, 6, type, handle, 12, 0, 0, last};
    const f32 point[2] = {x, y};
    ycopy_memory(&events[5], point, sizeof(point));
    ui_html_events_apply(&g_html, events);
}

static const UI_BOX* preview_box(void) {
    for (u32 i = 1; i < g_html_context.box_capacity; ++i) {
        const UI_BOX* box = &g_html_context.boxes[i];
        if (box->id && box->label && !strcmp(box->label, "##drag_preview") && box->last_frame_touched == g_html_context.frame_index) return box;
    }
    return 0;
}

u8 ui_html_drag_source() {
    const UI_FILES none = {0};
    html_begin();
    source_frame(none);
    expect_to_be_true(g_html.nodes[handle_of(g_source)].flags & UI_HTML_FLAG_SOURCE);
    expect_to_be_false(g_html.nodes[handle_of(g_target)].flags & UI_HTML_FLAG_SOURCE);
    source_frame(none);
    // 0: dropped on a text in the target, 1: next to it, 2: cancelled, 3: a finger that holds still.
    for (u32 round = 0; round < 4; ++round) {
        page_event(UI_HTML_EVENT_PRESS, handle_of(g_source), 20.0f, 20.0f, round == 3);
        source_frame(none);
        expect_to_be_true(ui_drag_active() == 0);
        if (round == 3) page_event(UI_HTML_EVENT_SOURCE, 0, 20.0f, 20.0f, UI_SOURCE_HELD);
        else page_event(UI_HTML_EVENT_SOURCE, 0, 60.0f, 90.0f, UI_SOURCE_MOVED);
        source_frame(none);
        expect_to_be_true(ui_drag_active() != 0);
        const UI_BOX* preview = preview_box();
        expect_to_be_true(preview != 0);
        expect_float_to_be((round == 3 ? 32.0f : 72.0f), preview->layout.float_offset.x);
        expect_float_to_be((round == 3 ? 36.0f : 106.0f), preview->layout.float_offset.y);
        expect_to_be_true(g_html.nodes[handle_of(preview)].live);  // an element of the page
        // Moving it changes only its place.
        page_event(UI_HTML_EVENT_SOURCE, 0, 70.0f, 95.0f, UI_SOURCE_MOVED);
        COMMAND_COUNTS moved = source_frame(none);
        expect_should_be(1, moved.total);
        expect_should_be(1, moved.ops[UI_HTML_OP_SET_STYLE]);
        expect_float_to_be(82.0f, preview_box()->layout.float_offset.x);
        page_event(UI_HTML_EVENT_SOURCE, round == 1 ? handle_of(g_source) : handle_of(g_target_text), 70.0f, 95.0f, round == 2 ? UI_SOURCE_CANCELLED : UI_SOURCE_RELEASED);
        source_frame(none);
        expect_should_be((round == 0 || round == 3), g_source_dropped);
        expect_to_be_true(ui_drag_active() == 0 && preview_box() == 0);
        source_frame(none);
        expect_to_be_false(g_source_dropped);
    }
    // Pressed and let go within one frame, and a move of nothing afterwards: no drag.
    page_event(UI_HTML_EVENT_PRESS, handle_of(g_source), 20.0f, 20.0f, 0);
    page_event(UI_HTML_EVENT_SOURCE, handle_of(g_source), 20.0f, 20.0f, UI_SOURCE_RELEASED);
    source_frame(none);
    page_event(UI_HTML_EVENT_SOURCE, 0, 200.0f, 90.0f, UI_SOURCE_MOVED);
    source_frame(none);
    expect_to_be_true(ui_drag_active() == 0);
    html_end();
    return true;
}

u8 ui_html_files() {
    static const char* const paths[] = {"/dropped/1/a.png"};
    const UI_FILES none = {0}, over = {.is_over = true}, dropped = {.is_dropped = true, .paths = paths, .count = 1};
    html_begin();
    source_frame(none);
    source_frame(none);
    u32 events[UI_HTML_EVENT_HEADER_WORDS + 4] = {4, 4, UI_HTML_EVENT_FILES, handle_of(g_target_text), 4, 1};
    ui_html_events_apply(&g_html, events);
    COMMAND_COUNTS first = source_frame(over);
    expect_should_be(UI_FILES_OVER, g_target_files);
    expect_should_be(1, first.total);
    expect_should_be(1, first.ops[UI_HTML_OP_SET_FLAGS]);
    expect_to_be_true(g_html.nodes[handle_of(g_target)].flags & UI_HTML_FLAG_FILES_OVER);
    expect_should_be(0, source_frame(over).total);
    // The page reads the files first, so there are frames in between.
    source_frame(none);
    expect_should_be(0, g_target_files);
    expect_to_be_false(g_html.nodes[handle_of(g_target)].flags & UI_HTML_FLAG_FILES_OVER);
    source_frame(dropped);
    expect_should_be(UI_FILES_DROPPED, g_target_files);
    expect_to_be_true(strcmp(g_target_got.paths[0], paths[0]) == 0);
    source_frame(none);
    expect_should_be(0, g_target_files);
    // On an element that takes none.
    u32 other[UI_HTML_EVENT_HEADER_WORDS + 4] = {4, 4, UI_HTML_EVENT_FILES, handle_of(g_source), 4, 1};
    ui_html_events_apply(&g_html, other);
    source_frame(over);
    expect_should_be(0, g_target_files);
    html_end();
    return true;
}
//END Drag sources and files

// Two graphs, and what the engine sees of the mouse.
static void html_graphs_build(UI_GRAPH_STATE graphs[2], UI_BOX* boxes[2]);

static void html_graphs_frame(UI_GRAPH_STATE graphs[2], UI_BOX* boxes[2], f32 zoom) {
    TEST_POINTER pointer = {.pointer_present = true, .pointer = {{{110.0f, 70.0f}}}, .zoom = zoom};
    test_pointer_set(&pointer);
    html_graphs_build(graphs, boxes);
}

static void html_graphs_build(UI_GRAPH_STATE graphs[2], UI_BOX* boxes[2]) {
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    boxes[0] = ui_graph_begin("first", &graphs[0], 320, 200);
    ui_graph_end();
    boxes[1] = ui_graph_begin("second", &graphs[1], 320, 200);
    ui_graph_end();
    ui_panel_end();
    ui_end_frame();
}

u8 ui_html_zoom() {
    html_begin();
    UI_GRAPH_STATE graphs[2];
    UI_BOX* boxes[2];
    ui_graph_init(&graphs[0]);
    ui_graph_init(&graphs[1]);
    html_graphs_frame(graphs, boxes, 0.0f);
    commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
    const u32 handles[2] = {(u32)(boxes[0] - g_html_context.boxes), (u32)(boxes[1] - g_html_context.boxes)};
    // The page needs to know which elements zoom and carry context menus.
    expect_to_be_true((g_html.nodes[handles[0]].flags & UI_HTML_FLAG_ZOOM) != 0);
    expect_to_be_true((boxes[0]->flags & UI_BOX_FLAG_CONTEXT_MENU) != 0);
    expect_to_be_false((g_html.nodes[boxes[0]->parent].flags & UI_HTML_FLAG_ZOOM) != 0);

    // Over a panel nothing is reported, so nothing zooms.
    html_graphs_frame(graphs, boxes, 1.25f);
    expect_float_to_be(1.0f, graphs[0].zoom);
    expect_float_to_be(1.0f, graphs[1].zoom);

    // Both are under the pointer; the page knows which one is on top, and where it is now.
    u32 events[32] = {0, 30};
    f32 rect[4] = {10.0f, 20.0f, 320.0f, 200.0f};
    event_write_floats(events, UI_HTML_EVENT_RECT, handles[0], rect, 4);
    event_write_floats(events, UI_HTML_EVENT_RECT, handles[1], rect, 4);
    event_write(events, UI_HTML_EVENT_ZOOM_OVER, handles[1], 0);
    ui_html_events_apply(&g_html, events);
    html_graphs_frame(graphs, boxes, 1.25f);
    expect_float_to_be(1.0f, graphs[0].zoom);
    expect_float_to_be(1.25f, graphs[1].zoom);
    expect_float_to_be(100.0f, 100.0f * graphs[1].zoom + graphs[1].pan.x);
    expect_float_to_be(50.0f, 50.0f * graphs[1].zoom + graphs[1].pan.y);
    // It counts for one frame.
    html_graphs_frame(graphs, boxes, 1.25f);
    expect_float_to_be(1.25f, graphs[1].zoom);

    // Two fingers, which the page passes on for one of them.
    ui_graph_init(&graphs[0]);
    for (u32 step = 0; step < 3; ++step) {
        UI_INPUT input = {.pointer_count = 2};
        for (u32 i = 0; i < 2; ++i) {
            input.pointers[i] = (UI_POINTER){.id = 5 + i, .type = UI_POINTER_TYPE_TOUCH, .buttons = UI_POINTER_BUTTON_LEFT, .position = {{{60.0f + 100.0f * i + 10.0f * i * step, 70.0f}}}};
        }
        ui_input_set(&input);
        event_write_floats(events, UI_HTML_EVENT_RECT, handles[0], rect, 4);
        event_write(events, UI_HTML_EVENT_ZOOM_OVER, handles[0], 0);
        ui_html_events_apply(&g_html, events);
        html_graphs_build(graphs, boxes);
    }
    expect_float_to_be(1.2f, graphs[0].zoom);
    expect_float_to_be(1.25f, graphs[1].zoom);
    expect_float_to_be(110.0f, 100.0f * graphs[0].zoom + graphs[0].pan.x);
    html_end();
    return true;
}

u8 ui_html_popup_and_modal_zindex() {
    UI_BOX popup = {0};
    popup.flags = UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_POPUP;
    UI_BOX modal = {0};
    modal.flags = UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_MODAL;
    UI_BOX win = {0};
    win.flags = UI_BOX_FLAG_FLOATING;

    char css[512];
    ui_html_css_build(&popup, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:200;") != 0);
    ui_html_css_build(&modal, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:300;") != 0);
    ui_html_css_build(&win, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "z-index:50;") != 0);

    // Ensure OP_SET_FLAGS carries UI_BOX_FLAG_POPUP.
    html_begin();
    ui_begin_frame(800, 600);
    ui_panel_begin("p", 0);
    ui_box_make("pop", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_POPUP);
    ui_panel_end();
    ui_end_frame();
    u32 size = ui_html_diff(&g_html, &g_html_context);
    const u32* words = (const u32*)g_html.commands;
    b8 saw_popup_flag = false;
    u32 i = 0, end = size / 4;
    while (i < end) {
        u32 op = words[i];
        switch (op) {
            case UI_HTML_OP_CREATE: i += 3; break;
            case UI_HTML_OP_REMOVE: i += 2; break;
            case UI_HTML_OP_SET_ARIA: i += 7 + ((words[i + 6] + 3) / 4); break;
            case UI_HTML_OP_INSERT: i += 4; break;
            case UI_HTML_OP_SET_FLAGS:
                if (words[i + 2] & UI_BOX_FLAG_POPUP) saw_popup_flag = true;
                i += 3;
                break;
            case UI_HTML_OP_SET_CHECKED: i += 3; break;
            case UI_HTML_OP_SET_RANGE: i += 6; break;
            case UI_HTML_OP_SET_SCROLL: i += 4; break;
            case UI_HTML_OP_SET_PAINT: i += 4 + words[i + 2] * 32 + ((words[i + 3] + 3) / 4); break;
            default: i += 3 + ((words[i + 2] + 3) / 4); break;
        }
    }
    expect_to_be_true(saw_popup_flag);
    html_end();
    return true;
}

// CSS places what floats in its parent; ui_dom.js gets the sides of the rest with the flags.
u8 ui_html_float_sides() {
    UI_BOX box = {0}, parent = {0};
    box.flags = UI_BOX_FLAG_FLOATING;
    box.layout.float_x = UI_FLOAT_RIGHT;
    box.layout.float_y = UI_FLOAT_BOTTOM;
    box.layout.float_offset = (Vector2){{{-6.0f, 4.0f}}};
    parent.layout.padding = UI_EDGES_ALL(8);
    box.size[UI_AXIS_Y] = UI_GROW(1);
    char css[1024];
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "right:-6px;bottom:4px;width:max-content;height:calc(100% - 16px);") != 0);
    box.layout.float_x = UI_FLOAT_END;
    box.layout.float_y = UI_FLOAT_CENTER;
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "inset-inline-end:-6px;top:-9996px;bottom:-10004px;margin-top:auto;margin-bottom:auto;") != 0);
    box.layout.float_anchor = UI_FLOAT_WINDOW;
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "position:fixed;left:-6px;top:4px;") != 0);
    return true;
}

// An open menu: a press seen by the engine leaves it to the page, which reports presses outside.
u8 ui_html_popup_anchor_and_dismiss() {
    UI_BOX menu = {0};
    menu.flags = UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_POPUP;
    char css[512];
    ui_html_css_build(&menu, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "position:absolute;") != 0);
    menu.layout.float_anchor = UI_FLOAT_BELOW;
    ui_html_css_build(&menu, 0, css, sizeof(css));
    expect_to_be_true(strstr(css, "position:fixed;") != 0);

    html_begin();
    u32 anchor = 0;
    b8 open_after_press = false, open_after_outside = true;
    for (u32 frame = 0; frame < 4; ++frame) {
        TEST_POINTER input = {.pointer = (Vector2){{{700.0f, 500.0f}}}, .pointer_present = true, .pointer_down = frame == 1};
        test_pointer_set(&input);
        if (frame == 3) ui_event_outside_click();
        ui_begin_frame(800, 600);
        ui_panel_begin("p", 0);
        if (frame == 0) ui_popup_open(ui_id_from_label("menu"));
        b8 open = ui_menu_begin("menu", (Vector2){{{30.0f, 40.0f}}});
        if (open) {
            ui_menu_item("copy");
            ui_menu_end();
        }
        ui_panel_end();
        ui_end_frame();
        if (frame == 1) open_after_press = open;
        if (frame == 3) open_after_outside = open;
        u32 size = ui_html_diff(&g_html, &g_html_context);
        const u32* words = (const u32*)g_html.commands;
        for (u32 i = 0; frame == 0 && i < size / 4;) {
            u32 op = words[i];
            if (op == UI_HTML_OP_SET_FLAGS) {
                if (words[i + 2] & UI_BOX_FLAG_POPUP) anchor = words[i + 2] >> UI_HTML_FLAGS_ANCHOR_SHIFT;
                i += 3;
            } else if (op == UI_HTML_OP_CREATE || op == UI_HTML_OP_SET_CHECKED) {
                i += 3;
            } else if (op == UI_HTML_OP_SET_ARIA) {
                i += 7 + ((words[i + 6] + 3) / 4);
            } else if (op == UI_HTML_OP_REMOVE) {
                i += 2;
            } else if (op == UI_HTML_OP_INSERT || op == UI_HTML_OP_SET_SCROLL) {
                i += 4;
            } else if (op == UI_HTML_OP_SET_RANGE) {
                i += 6;
            } else {
                i += 3 + ((words[i + 2] + 3) / 4);
            }
        }
    }
    html_end();
    expect_should_be(UI_FLOAT_WINDOW, anchor);
    expect_to_be_true(open_after_press);
    expect_to_be_false(open_after_outside);
    return true;
}

// The page asks for a panel's context menu, and reports the other clicks on a button.
u8 ui_html_context_menu_and_clicks() {
    html_begin();
    UI_SIGNAL signal = {0};
    b8 open = false, saw_flag = false;
    f32 x = 0.0f;
    u32 button_handle = 0, panel_handle = 0;
    u32 events[64] = {0, 62};
    for (u32 frame = 0; frame < 3; ++frame) {
        if (frame == 1) {
            const f32 point[2] = {33.0f, 44.0f};
            event_write_floats(events, UI_HTML_EVENT_CONTEXT_MENU, panel_handle, point, 2);
            for (u32 kind = 0; kind <= UI_EXTRA_CLICK_DOUBLE; ++kind) {
                f32 bits;
                ycopy_memory(&bits, &kind, 4);
                event_write_floats(events, UI_HTML_EVENT_EXTRA_CLICK, button_handle, &bits, 1);
            }
            ui_html_events_apply(&g_html, events);
        }
        ui_begin_frame(800, 600);
        UI_BOX* panel = ui_panel_begin("p", 0);
        ui_button("ok");
        UI_BOX* button = ui_last_box();
        if (frame == 1) signal = ui_box_signal(button);
        open = ui_context_menu_begin("menu", panel);
        if (open) {
            ui_menu_item("copy");
            ui_menu_end();
            x = ui_box_from_id(ui_popup_top())->layout.float_offset.x;
        }
        ui_panel_end();
        ui_end_frame();
        u32 size = ui_html_diff(&g_html, &g_html_context);
        panel_handle = (u32)(panel - g_html_context.boxes);
        button_handle = (u32)(button - g_html_context.boxes);
        const u32* words = (const u32*)g_html.commands;
        for (u32 i = 0; frame == 0 && i + 2 < size / 4; ++i) {
            if (words[i] == UI_HTML_OP_SET_FLAGS && words[i + 1] == panel_handle && (words[i + 2] & UI_BOX_FLAG_CONTEXT_MENU)) saw_flag = true;
        }
        if (frame == 0) expect_to_be_false(open);
    }
    html_end();
    expect_to_be_true(saw_flag);
    expect_to_be_true(open);
    expect_float_to_be(33.0f, x);
    expect_to_be_true(signal.right_clicked);
    expect_to_be_true(signal.middle_clicked);
    expect_to_be_true(signal.double_clicked);
    return true;
}

//START Accessibility
typedef struct ARIA_SENT {
    u32 state, index, count;
    char name[64];
} ARIA_SENT;

// What the last diff said about the n-th box with this E_UI_ARIA (or, for NONE, this name). False if nothing.
static b8 aria_sent(u32 size, E_UI_ARIA aria, u32 n, ARIA_SENT* out) {
    const u32* words = (const u32*)g_html.commands;
    for (u32 i = 0; i < size / 4;) {
        switch (words[i]) {
            case UI_HTML_OP_CREATE:
            case UI_HTML_OP_SET_FLAGS:
            case UI_HTML_OP_SET_CHECKED: i += 3; break;
            case UI_HTML_OP_FOCUS:
            case UI_HTML_OP_REMOVE: i += 2; break;
            case UI_HTML_OP_INSERT:
            case UI_HTML_OP_SET_SCROLL: i += 4; break;
            case UI_HTML_OP_SET_RANGE: i += 6; break;
            case UI_HTML_OP_SET_ARIA:
                if (words[i + 2] == (u32)aria && n-- == 0) {
                    *out = (ARIA_SENT){words[i + 3], words[i + 4], words[i + 5], {0}};
                    ycopy_memory(out->name, &words[i + 7], words[i + 6] < 63 ? words[i + 6] : 63);
                    return true;
                }
                i += 7 + ((words[i + 6] + 3) / 4);
                break;
            default: i += 3 + ((words[i + 2] + 3) / 4); break;
        }
    }
    return false;
}

u8 ui_html_accessibility() {
    html_begin();
    i32 tab = 1, quality = 0;
    f32 volume = 0.5f, number = 3.0f;
    b8 is_open = true, is_on = true;
    const char* tabs[2] = {"One", "Two"};
    const char* items[2] = {"Low", "High"};
    ARIA_SENT sent;
    for (u32 frame = 0; frame < 3; ++frame) {
        if (frame == 2) is_on = false;
        ui_begin_frame(800, 600);
        ui_panel_begin("panel", 0);
        ui_tabs("tabs", &tab, tabs, 2);
        ui_label("Volume: 0.5");
        ui_slider("volume", &volume, 0.0f, 1.0f);  // called like the text before it
        ui_number_input("Amount", &number, 0.0f, 10.0f, 1.0f);  // nothing before it: its label
        ui_button("Next");
        ui_dropdown("Quality##q", &quality, items, 2);
        ui_switch("Sounds", &is_on);
        ui_progress("##bar", 0.25f);
        ui_accessible_name("Loading");
        if (ui_tree_item_begin("Root", &is_open, false)) {
            ui_tree_item_begin("Leaf", 0, true);
            ui_tree_item_end();
        }
        ui_panel_end();
        ui_end_frame();
        u32 size = ui_html_diff(&g_html, &g_html_context);
        if (frame == 1) expect_should_be(0, commands_read(&g_html, size).ops[UI_HTML_OP_SET_ARIA]);
        if (frame == 2) {
            expect_should_be(1, commands_read(&g_html, size).ops[UI_HTML_OP_SET_ARIA]);
            expect_to_be_true(aria_sent(size, UI_ARIA_SWITCH, 0, &sent) && sent.state == UI_ARIA_CAN_CHECK);
        }
        if (frame) continue;
        expect_to_be_true(aria_sent(size, UI_ARIA_TAB_LIST, 0, &sent));
        expect_to_be_true(aria_sent(size, UI_ARIA_TAB, 0, &sent) && sent.state == UI_ARIA_CAN_SELECT);
        expect_to_be_true(aria_sent(size, UI_ARIA_TAB, 1, &sent) && sent.state == (UI_ARIA_CAN_SELECT | UI_ARIA_SELECTED));
        expect_to_be_true(aria_sent(size, UI_ARIA_NONE, 0, &sent) && !strcmp(sent.name, "Volume: 0.5"));
        expect_to_be_true(aria_sent(size, UI_ARIA_NONE, 1, &sent) && !strcmp(sent.name, "Amount"));
        expect_to_be_true(aria_sent(size, UI_ARIA_COMBO_BOX, 0, &sent) && !strcmp(sent.name, "Quality") && sent.state == UI_ARIA_CAN_EXPAND);
        expect_to_be_true(aria_sent(size, UI_ARIA_SWITCH, 0, &sent) && sent.state == (UI_ARIA_CAN_CHECK | UI_ARIA_CHECKED));
        expect_to_be_true(aria_sent(size, UI_ARIA_PROGRESS, 0, &sent) && !strcmp(sent.name, "Loading") && sent.index == 25 && sent.count == 100);
        expect_to_be_true(aria_sent(size, UI_ARIA_TREE, 0, &sent) && !aria_sent(size, UI_ARIA_TREE, 1, &sent));
        expect_to_be_true(aria_sent(size, UI_ARIA_TREE_ITEM, 0, &sent) && !strcmp(sent.name, "Root") && sent.index == 1 && sent.state == (UI_ARIA_CAN_EXPAND | UI_ARIA_EXPANDED));
        expect_to_be_true(aria_sent(size, UI_ARIA_TREE_ITEM, 1, &sent) && !strcmp(sent.name, "Leaf") && sent.index == 2 && sent.state == 0);
    }
    html_end();
    return true;
}
//END Accessibility

// A list that just opened is empty in the page until its rows are in it, and can't be scrolled before that.
u8 ui_html_scroll_after_children() {
    html_begin();
    ui_begin_frame(800, 600);
    ui_panel_begin("panel", 0);
    UI_BOX* list = ui_box_begin("list", UI_BOX_FLAG_SCROLL_Y);
    list->size[UI_AXIS_Y] = UI_FIXED(100);
    UI_BOX* row = ui_box_make("row", 0);
    row->size[UI_AXIS_Y] = UI_FIXED(1000);
    ui_scroll_set(list, 0.0f, 300.0f);
    ui_box_end();
    ui_panel_end();
    ui_end_frame();
    u32 size = ui_html_diff(&g_html, &g_html_context);
    expect_should_be(1, commands_read(&g_html, size).ops[UI_HTML_OP_SET_SCROLL]);
    const u32* words = (const u32*)g_html.commands;
    u32 at = size / 4 - 4;  // the panel itself isn't scrolled, so it is the last command
    expect_should_be(UI_HTML_OP_SET_SCROLL, words[at]);
    f32 y;
    ycopy_memory(&y, &words[at + 3], sizeof(y));
    expect_float_to_be(300.0f, y);
    html_end();
    return true;
}

//START Shadows and gradients
u8 ui_html_shadow_and_gradient() {
    const Color red = {{{1.0f, 0.0f, 0.0f, 1.0f}}}, none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    const UI_SHADOW shadow = {.color = {{{0.0f, 0.0f, 0.0f, 0.5f}}}, .offset = {{{0.0f, -4.0f}}}, .blur = 12.0f, .spread = 2.5f};
    char css[512];
    UI_BOX parent = {0};
    UI_BOX box = {.style = {.shadow = shadow}};
    ui_box_gradient_set(&box, UI_GRADIENT_DOWN_RIGHT, red, none);
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "box-shadow:0px -4px 12px 2.5px rgba(0,0,0,0.5);") != 0);
    expect_to_be_true(strstr(css, "background-origin:border-box;background-image:linear-gradient(to bottom right,rgba(255,0,0,1),rgba(0,0,0,0));") != 0);
    expect_to_be_true(strstr(css, "background-color") == 0);
    box.role = UI_ROLE_SLIDER;  // uses its colors for its parts
    ui_html_css_build(&box, &parent, css, sizeof(css));
    expect_to_be_true(strstr(css, "shadow") == 0 && strstr(css, "gradient") == 0);

    // A change is sent once.
    html_begin();
    for (u32 frame = 0; frame < 5; ++frame) {
        ui_begin_frame(800, 600);
        ui_panel_begin("panel", 0);
        UI_BOX* card = ui_box_make("card", 0);
        if (frame >= 1) card->style.shadow = shadow;
        if (frame >= 3) ui_box_gradient_set(card, UI_GRADIENT_DOWN, red, none);
        ui_panel_end();
        ui_end_frame();
        COMMAND_COUNTS sent = commands_read(&g_html, ui_html_diff(&g_html, &g_html_context));
        if (frame > 0) expect_should_be(frame & 1, sent.ops[UI_HTML_OP_SET_STYLE]);
    }
    html_end();
    return true;
}

u8 ui_draw_shadow_and_gradient() {
    const Color red = {{{1.0f, 0.0f, 0.0f, 1.0f}}}, clear_blue = {{{0.0f, 0.0f, 1.0f, 0.5f}}};
    UI_CONTEXT context;
    ui_context_create(&(UI_CONFIG){.default_backend = UI_BACKEND_RENDERED}, &context);
    ui_context_set_current(&context);
    UI_DRAW_LIST list;
    ui_draw_list_create(64, &list);
    UI_DRAW_CONFIG config = {.viewport_width = 1600, .viewport_height = 1200, .scale = 2};

    UI_RECT rects[2][2];
    for (u32 pass = 0; pass < 2; ++pass) {
        ui_begin_frame(800, 600);
        UI_BOX* boxes[2];
        for (u32 i = 0; i < 2; ++i) {
            boxes[i] = ui_box_make(i ? "b" : "a", UI_BOX_FLAG_CLICKABLE);
            boxes[i]->size[UI_AXIS_X] = UI_FIXED(100);
            boxes[i]->size[UI_AXIS_Y] = UI_FIXED(40);
            boxes[i]->style.background = red;
            boxes[i]->style.corner_radius = 6.0f;
            if (pass) boxes[i]->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.0f, 0.5f}}}, .offset = {{{3.0f, 5.0f}}}, .blur = 8.0f, .spread = 1.0f};
        }
        if (pass) ui_box_gradient_set(boxes[1], UI_GRADIENT_RIGHT, red, clear_blue);
        ui_end_frame();
        for (u32 i = 0; i < 2; ++i) rects[pass][i] = boxes[i]->rect;
        ui_draw_build(&context, &config, &list);
        expect_should_be(pass ? 4 : 2, list.quad_count);
        expect_should_be(1, list.batch_count);  // shadows cost no draw call
    }
    for (u32 i = 0; i < 2; ++i) {
        expect_float_to_be(rects[0][i].x, rects[1][i].x);
        expect_float_to_be(rects[0][i].y, rects[1][i].y);
        expect_float_to_be(rects[0][i].w, rects[1][i].w);
        expect_float_to_be(rects[0][i].h, rects[1][i].h);
    }

    // In pixels: around the box moved by the offset, three standard deviations (half the blur) and a pixel further.
    const UI_VERTEX* v = &list.vertices[0];
    expect_float_to_be((f32)UI_VERTEX_MODE_SHADOW, v[0].params.z);
    expect_float_to_be(8.0f, v[0].params.y);
    expect_float_to_be(rects[1][0].x * 2.0f + 6.0f - 2.0f - 25.0f, v[0].position.x);
    expect_float_to_be((rects[1][0].y + 40.0f) * 2.0f + 10.0f + 2.0f + 25.0f, v[1].position.y);
    expect_float_to_be(102.0f, v[0].rect.z);
    expect_float_to_be(42.0f, v[0].rect.w);
    expect_float_to_be(12.0f, v[0].border_color.w);

    // The second box: its colors at the corners, with alpha multiplied in.
    v = &list.vertices[3 * 4];
    expect_float_to_be(1.0f, v[0].params.w);
    expect_float_to_be(1.0f, v[2].color.r);  // bottom-left
    expect_float_to_be(0.5f, v[1].color.b);  // bottom-right
    expect_float_to_be(0.5f, v[3].color.a);  // top-right

    // The pointer goes through a shadow.
    f32 right = rects[1][1].x + rects[1][1].w, middle = rects[1][1].y + 20.0f;
    expect_to_be_true(!ui_contains_point((Vector2){{{right + 3.0f, middle}}}));
    expect_to_be_true(ui_contains_point((Vector2){{{right - 3.0f, middle}}}));

    // A box out of view still throws its shadow into it, and a parent that clips its children clips their shadows.
    ui_begin_frame(800, 600);
    UI_BOX* view = ui_box_begin("view", UI_BOX_FLAG_CLIP);
    view->size[UI_AXIS_X] = view->size[UI_AXIS_Y] = UI_FIXED(100);
    UI_BOX* below = ui_box_make("below", UI_BOX_FLAG_FLOATING);
    below->size[UI_AXIS_X] = below->size[UI_AXIS_Y] = UI_FIXED(50);
    below->layout.float_offset = (Vector2){{{0.0f, 102.0f}}};
    below->style.background = red;
    below->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.0f, 1.0f}}}, .blur = 10.0f};
    ui_box_end();
    ui_end_frame();
    ui_draw_build(&context, &config, &list);
    expect_should_be(1, list.quad_count);
    expect_float_to_be((f32)UI_VERTEX_MODE_SHADOW, list.vertices[0].params.z);
    expect_float_to_be((view->rect.y + 100.0f) * 2.0f, list.batches[0].scissor.y + list.batches[0].scissor.h);

    // Under a large box a shadow isn't drawn: four quads that touch but don't overlap, around a hole inside the box.
    ui_begin_frame(800, 600);
    UI_BOX* large = ui_box_make("large", 0);
    large->size[UI_AXIS_X] = UI_FIXED(300);
    large->size[UI_AXIS_Y] = UI_FIXED(200);
    large->style.background = red;
    large->style.corner_radius = 10.0f;
    large->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.0f, 1.0f}}}, .offset = {{{0.0f, 4.0f}}}, .blur = 10.0f};
    ui_end_frame();
    ui_draw_build(&context, &config, &list);
    expect_should_be(5, list.quad_count);
    expect_should_be(1, list.batch_count);
    f32 low[2] = {10000.0f, 10000.0f}, high[2] = {-10000.0f, -10000.0f}, area = 0.0f;
    const f32 center_x = (large->rect.x + 150.0f) * 2.0f, center_y = (large->rect.y + 104.0f) * 2.0f;
    for (u32 q = 0; q < 4; ++q) {
        v = &list.vertices[q * 4];
        expect_float_to_be((f32)UI_VERTEX_MODE_SHADOW, v[0].params.z);
        for (u32 k = 0; k < 4; ++k) {  // the shader needs the place in the whole shadow
            expect_float_to_be(v[k].position.x - center_x, v[k].rect.x);
            expect_float_to_be(v[k].position.y - center_y, v[k].rect.y);
            expect_float_to_be(300.0f, v[k].rect.z);
        }
        low[0] = v[0].position.x < low[0] ? v[0].position.x : low[0];
        low[1] = v[0].position.y < low[1] ? v[0].position.y : low[1];
        high[0] = v[1].position.x > high[0] ? v[1].position.x : high[0];
        high[1] = v[1].position.y > high[1] ? v[1].position.y : high[1];
        area += (v[1].position.x - v[0].position.x) * (v[1].position.y - v[0].position.y);
    }
    expect_float_to_be(600.0f + 62.0f, high[0] - low[0]);  // three standard deviations of 10 and a pixel, on both sides
    expect_float_to_be(400.0f + 62.0f, high[1] - low[1]);
    // The hole's corners are inside the box's arc: 8 pixels from both sides, with a radius of 20.
    expect_float_to_be(662.0f * 462.0f - (600.0f - 16.0f) * (400.0f - 16.0f), area);

    ui_draw_list_destroy(&list);
    ui_context_destroy(&context);
    return true;
}
//END Shadows and gradients

void ui_html_register_tests() {
    test_manager_register_test(ui_html_shadow_and_gradient, "UI HTML: shadows and gradients");
    test_manager_register_test(ui_draw_shadow_and_gradient, "UI draw: shadows and gradients");
    test_manager_register_test(ui_html_float_sides, "UI HTML: sides of floating boxes");
    test_manager_register_test(ui_html_scroll_after_children, "UI HTML: a scroll position is sent after the rows");
    test_manager_register_test(ui_html_accessibility, "UI HTML: roles, states and names for screen readers");
    test_manager_register_test(ui_html_context_menu_and_clicks, "UI HTML: context menu, right, middle and double click");
    test_manager_register_test(ui_html_first_frame_then_idle, "UI HTML: first frame builds the panel, idle frames send nothing");
    test_manager_register_test(ui_html_text_change_only, "UI HTML: a text change sends one command");
    test_manager_register_test(ui_html_insert_remove_reorder, "UI HTML: insert, remove and reorder");
    test_manager_register_test(ui_html_click_event, "UI HTML: DOM clicks reach the button");
    test_manager_register_test(ui_html_backend_choice, "UI HTML: backend per top-level panel");
    test_manager_register_test(ui_html_css, "UI HTML: CSS from the layout table");
    test_manager_register_test(ui_html_text_input, "UI HTML: <input> value, focus, typing and Enter");
    test_manager_register_test(ui_html_checkbox_slider_scroll, "UI HTML: checkbox, slider and scroll events");
    test_manager_register_test(ui_html_dropdown_tabs_tooltip_vlist, "UI HTML: dropdown, tabs, tooltip and vlist");
    test_manager_register_test(ui_html_image_tree_window_nineslice, "UI HTML: image, tree, window and nine-slice");
    test_manager_register_test(ui_paint_and_html_canvas, "UI paint: hashing, HTML idle and RENDERED quads");
    test_manager_register_test(ui_html_viewport_rect_sync, "UI HTML: viewport ResizeObserver rect sync");
    test_manager_register_test(ui_html_drag_source, "UI HTML: drags the page reports, with a preview, dropped on an element");
    test_manager_register_test(ui_html_files, "UI HTML: files over an element of the page");
    test_manager_register_test(ui_html_zoom, "UI HTML: pinches zoom the element the page reports");
    test_manager_register_test(ui_html_popup_and_modal_zindex, "UI HTML: popup/modal flags and z-index tiers");
    test_manager_register_test(ui_html_popup_anchor_and_dismiss, "UI HTML: popup anchor, closed by presses the page reports");
}
#endif  // YUI_YWMAA
