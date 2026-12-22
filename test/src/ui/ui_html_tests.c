#include "ui_html_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <string.h>
#include <core/ymemory.h>
#include <ui/ui_html.h>
#include <ui/ui_widgets.h>

//START Helpers
typedef struct COMMAND_COUNTS {
    u32 ops[UI_HTML_OP_SET_FLAGS + 1];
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
        if (op == 0 || op > UI_HTML_OP_SET_FLAGS) {
            counts.valid = false;
            break;
        }
        counts.ops[op]++;
        counts.total++;
        switch (op) {
            case UI_HTML_OP_CREATE: i += 3; break;
            case UI_HTML_OP_REMOVE: i += 2; break;
            case UI_HTML_OP_INSERT:
                counts.last_insert[0] = handle;
                counts.last_insert[1] = words[i + 2];
                counts.last_insert[2] = words[i + 3];
                i += 4;
                break;
            case UI_HTML_OP_SET_FLAGS: i += 3; break;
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

    // A tiny buffer is cut short but still terminated.
    char small[8];
    u32 length = ui_html_css_build(&box, &parent, small, sizeof(small));
    expect_should_be(7, length);
    expect_should_be(0, small[7]);
    return true;
}

void ui_html_register_tests() {
    test_manager_register_test(ui_html_first_frame_then_idle, "UI HTML: first frame builds the panel, idle frames send nothing");
    test_manager_register_test(ui_html_text_change_only, "UI HTML: a text change sends one command");
    test_manager_register_test(ui_html_insert_remove_reorder, "UI HTML: insert, remove and reorder");
    test_manager_register_test(ui_html_click_event, "UI HTML: DOM clicks reach the button");
    test_manager_register_test(ui_html_backend_choice, "UI HTML: backend per top-level panel");
    test_manager_register_test(ui_html_css, "UI HTML: CSS from the layout table");
}
