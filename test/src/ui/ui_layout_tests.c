#ifdef YUI_YWMAA
#include "ui_layout_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <defines.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <ui/ui_color_picker.h>
#include <string.h>
#include <ui/ui_core.h>
#include <ui/ui_draw.h>
#include <ui/ui_dock.h>
#include <ui/ui_graph.h>
#include <ui/ui_widgets.h>

//START Helpers
// Monospace text: 10 units per byte, 20 per line, greedy wrapping at spaces.
#define MOCK_CHAR_WIDTH 10.0f
#define MOCK_LINE_HEIGHT 20.0f

static Vector2 mock_measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    const char* text = desc->text;
    u32 length = desc->length;
    f32 widest = 0.0f;
    f32 line = 0.0f;
    u32 lines = 0;
    u32 i = 0;
    while (i < length) {
        while (i < length && text[i] == ' ') i++;
        u32 start = i;
        while (i < length && text[i] != ' ') i++;
        if (i == start) break;
        f32 word = (f32)(i - start) * MOCK_CHAR_WIDTH;
        if (lines == 0) {
            lines = 1;
            line = word;
        } else if (max_width <= 0.0f || line + MOCK_CHAR_WIDTH + word <= max_width) {
            line += MOCK_CHAR_WIDTH + word;
        } else {
            lines++;
            line = word;
        }
        if (line > widest) widest = line;
    }
    return (Vector2){{{widest, (f32)lines * MOCK_LINE_HEIGHT}}};
}

static UI_CONTEXT g_test_context;

static void test_ui_begin(u32 max_boxes) {
    UI_CONFIG config = {.max_boxes = max_boxes, .measure_text = mock_measure_text};
    ui_context_create(&config, &g_test_context);
    ui_context_set_current(&g_test_context);
}

static void test_ui_end(void) {
    ui_context_destroy(&g_test_context);
}

static UI_BOX* row_begin(const char* label, f32 width, f32 height) {
    UI_BOX* row = ui_box_begin(label, 0);
    row->layout.axis = UI_AXIS_X;
    row->size[UI_AXIS_X] = UI_FIXED(width);
    row->size[UI_AXIS_Y] = UI_FIXED(height);
    return row;
}

static UI_BOX* leaf(const char* label, UI_SIZE width) {
    UI_BOX* box = ui_box_make(label, 0);
    box->size[UI_AXIS_X] = width;
    return box;
}
//END Helpers

u8 ui_layout_fixed_fit_grow() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    UI_BOX* row = row_begin("row", 400, 100);
    row->layout.gap = 10;
    UI_BOX* a = leaf("a", UI_FIXED(50));
    UI_BOX* b = leaf("b", UI_FIT());
    ui_box_text_set(b, "abcd");
    UI_BOX* c = leaf("c", UI_GROW(1));
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(400.0f, row->rect.w);
    expect_float_to_be(100.0f, row->rect.h);
    expect_float_to_be(50.0f, a->rect.w);
    expect_float_to_be(40.0f, b->rect.w);
    expect_float_to_be(20.0f, b->rect.h);
    expect_float_to_be(290.0f, c->rect.w);
    expect_float_to_be(0.0f, a->rect.x);
    expect_float_to_be(60.0f, b->rect.x);
    expect_float_to_be(110.0f, c->rect.x);
    test_ui_end();
    return true;
}

u8 ui_layout_grow_weights() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    row_begin("row", 300, 50);
    UI_BOX* a = leaf("a", UI_GROW(1));
    UI_BOX* b = leaf("b", UI_GROW(2));
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(100.0f, a->rect.w);
    expect_float_to_be(200.0f, b->rect.w);
    expect_float_to_be(100.0f, b->rect.x);
    test_ui_end();
    return true;
}

u8 ui_layout_grow_min_max() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    // Max: a is frozen at 50, the rest is shared by b and c.
    row_begin("max_row", 300, 50);
    UI_BOX* a = leaf("a", UI_GROW(1));
    a->size[UI_AXIS_X].max = 50;
    UI_BOX* b = leaf("b", UI_GROW(1));
    UI_BOX* c = leaf("c", UI_GROW(1));
    ui_box_end();
    // Min: d is frozen at 80, e gets what is left.
    row_begin("min_row", 100, 50);
    UI_BOX* d = leaf("d", UI_GROW(1));
    d->size[UI_AXIS_X].min = 80;
    UI_BOX* e = leaf("e", UI_GROW(1));
    ui_box_end();
    // Min and max on a fixed size: min wins.
    row_begin("clamp_row", 100, 50);
    UI_BOX* f = leaf("f", UI_FIXED(10));
    f->size[UI_AXIS_X].min = 30;
    f->size[UI_AXIS_X].max = 20;
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(50.0f, a->rect.w);
    expect_float_to_be(125.0f, b->rect.w);
    expect_float_to_be(125.0f, c->rect.w);
    expect_float_to_be(80.0f, d->rect.w);
    expect_float_to_be(20.0f, e->rect.w);
    expect_float_to_be(30.0f, f->rect.w);
    test_ui_end();
    return true;
}

u8 ui_layout_nested_wrapping_text() {
    test_ui_begin(0);
    ui_begin_frame(400, 300);
    // A column of fixed width: the text stretches to 90 and wraps to 2 lines.
    UI_BOX* panel = ui_box_begin("panel", 0);
    panel->layout.axis = UI_AXIS_Y;
    panel->layout.padding = UI_EDGES_ALL(5);
    panel->size[UI_AXIS_X] = UI_FIXED(100);
    UI_BOX* text = leaf("text", UI_GROW(1));
    ui_box_text_set(text, "aaa bbb ccc");
    ui_box_end();
    // A row of two grow boxes: each is 100 wide and wraps, the row fits the taller one.
    UI_BOX* row = ui_box_begin("row", 0);
    row->layout.axis = UI_AXIS_X;
    row->size[UI_AXIS_X] = UI_FIXED(200);
    UI_BOX* left = leaf("left", UI_GROW(1));
    ui_box_text_set(left, "aa bb cc dd ee");
    UI_BOX* right = leaf("right", UI_GROW(1));
    ui_box_text_set(right, "aa");
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(90.0f, text->rect.w);
    expect_float_to_be(40.0f, text->rect.h);
    expect_float_to_be(5.0f, text->rect.x);
    expect_float_to_be(5.0f, text->rect.y);
    expect_float_to_be(50.0f, panel->rect.h);
    expect_float_to_be(50.0f, row->rect.y);
    expect_float_to_be(40.0f, row->rect.h);
    expect_float_to_be(100.0f, left->rect.w);
    expect_float_to_be(40.0f, left->rect.h);
    expect_float_to_be(100.0f, right->rect.x);
    expect_float_to_be(20.0f, right->rect.h);
    test_ui_end();
    return true;
}

u8 ui_layout_rtl_row() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    UI_BOX* row = row_begin("row", 300, 100);
    row->layout.direction = UI_DIRECTION_RTL;
    row->layout.gap = 10;
    row->layout.padding.left = 5;
    row->layout.padding.right = 7;
    UI_BOX* a = leaf("a", UI_FIXED(50));
    UI_BOX* b = leaf("b", UI_FIXED(100));
    // A column inherits RTL: its start-aligned children sit on the right.
    UI_BOX* column = ui_box_begin("column", 0);
    column->layout.axis = UI_AXIS_Y;
    column->size[UI_AXIS_X] = UI_FIXED(80);
    UI_BOX* inner = leaf("inner", UI_FIXED(20));
    ui_box_end();
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(243.0f, a->rect.x);
    expect_float_to_be(133.0f, b->rect.x);
    expect_float_to_be(43.0f, column->rect.x);
    expect_float_to_be(103.0f, inner->rect.x);

    // main_align END in RTL packs the children to the left.
    ui_begin_frame(800, 600);
    row = row_begin("row", 300, 100);
    row->layout.direction = UI_DIRECTION_RTL;
    row->layout.main_align = UI_ALIGN_END;
    a = leaf("a", UI_FIXED(50));
    b = leaf("b", UI_FIXED(100));
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(100.0f, a->rect.x);
    expect_float_to_be(0.0f, b->rect.x);
    test_ui_end();
    return true;
}

//START Wrapping rows
static UI_BOX* wrap_row_begin(f32 width) {
    UI_BOX* row = ui_box_begin("row", 0);
    row->layout.axis = UI_AXIS_X;
    row->layout.wrap = true;
    row->size[UI_AXIS_X] = UI_FIXED(width);
    return row;
}

u8 ui_layout_wrap_row() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    // Buttons of 60, 40 and 70: the first two fill 110 exactly.
    UI_BOX* row = wrap_row_begin(110);
    row->layout.gap = 10;
    row->layout.line_gap = 6;
    UI_BOX* a = leaf("a", UI_FIT());
    ui_box_text_set(a, "Cancel");
    UI_BOX* b = leaf("b", UI_FIT());
    ui_box_text_set(b, "Save");
    UI_BOX* c = leaf("c", UI_FIXED(70));
    c->size[UI_AXIS_Y] = UI_FIXED(50);
    UI_BOX* d = leaf("d", UI_FIXED(200));  // wider than the row: alone on its line
    d->size[UI_AXIS_Y] = UI_FIXED(5);
    ui_box_end();
    UI_BOX* after = leaf("after", UI_FIXED(10));
    ui_end_frame();

    expect_float_to_be(0.0f, a->rect.y);
    expect_float_to_be(70.0f, b->rect.x);
    expect_float_to_be(0.0f, b->rect.y);
    expect_float_to_be(0.0f, c->rect.x);
    expect_float_to_be(26.0f, c->rect.y);
    expect_float_to_be(0.0f, d->rect.x);
    expect_float_to_be(82.0f, d->rect.y);
    expect_float_to_be(200.0f, d->rect.w);
    expect_float_to_be(87.0f, row->rect.h);
    expect_float_to_be(87.0f, after->rect.y);

    // A FIT row takes one line if there is room, and wraps where its column ends. line_gap 0 is like gap.
    for (u32 narrow = 0; narrow < 2; ++narrow) {
        ui_begin_frame(800, 600);
        UI_BOX* column = ui_box_begin("column", 0);
        column->layout.axis = UI_AXIS_Y;
        column->size[UI_AXIS_X] = UI_FIXED(narrow ? 109 : 400);
        row = wrap_row_begin(0);
        row->size[UI_AXIS_X] = UI_FIT();
        row->layout.gap = 10;
        leaf("a", UI_FIXED(60))->size[UI_AXIS_Y] = UI_FIXED(20);
        b = leaf("b", UI_FIXED(40));
        b->size[UI_AXIS_Y] = UI_FIXED(20);
        ui_box_end();
        ui_box_end();
        ui_end_frame();
        expect_float_to_be(narrow ? 109.0f : 110.0f, row->rect.w);
        expect_float_to_be(narrow ? 50.0f : 20.0f, row->rect.h);
        expect_float_to_be(narrow ? 30.0f : 0.0f, b->rect.y);
    }
    test_ui_end();
    return true;
}

u8 ui_layout_wrap_grow() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    // Two cards of at least 100 fit in 250. The third gets the whole next line, up to its max.
    UI_BOX* row = wrap_row_begin(250);
    row->layout.gap = 10;
    UI_BOX* cards[3];
    const char* names[3] = {"a", "b", "c"};
    for (u32 i = 0; i < 3; ++i) {
        cards[i] = leaf(names[i], UI_GROW(1));
        cards[i]->size[UI_AXIS_X].min = 100;
        cards[i]->size[UI_AXIS_X].max = 180;
        ui_box_text_set(cards[i], i == 0 ? "aaaaa bbbbb ccccc" : "aaaaa");  // the first wraps into 2 lines
    }
    cards[1]->size[UI_AXIS_Y] = UI_GROW(1);  // as high as its line, not as the row
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(120.0f, cards[0]->rect.w);
    expect_float_to_be(40.0f, cards[0]->rect.h);
    expect_float_to_be(130.0f, cards[1]->rect.x);
    expect_float_to_be(120.0f, cards[1]->rect.w);
    expect_float_to_be(40.0f, cards[1]->rect.h);
    expect_float_to_be(50.0f, cards[2]->rect.y);
    expect_float_to_be(180.0f, cards[2]->rect.w);
    expect_float_to_be(70.0f, row->rect.h);
    test_ui_end();
    return true;
}

u8 ui_layout_wrap_rtl_and_align() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    UI_BOX* row = wrap_row_begin(100);
    row->layout.direction = UI_DIRECTION_RTL;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->size[UI_AXIS_Y] = UI_FIXED(200);  // the lines stay at the top
    UI_BOX* a = leaf("a", UI_FIXED(60));
    a->size[UI_AXIS_Y] = UI_FIXED(40);
    UI_BOX* b = leaf("b", UI_FIXED(30));
    b->size[UI_AXIS_Y] = UI_FIXED(20);
    UI_BOX* c = leaf("c", UI_FIXED(50));
    c->size[UI_AXIS_Y] = UI_FIXED(20);
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(40.0f, a->rect.x);
    expect_float_to_be(10.0f, b->rect.x);
    expect_float_to_be(10.0f, b->rect.y);  // the middle of its line
    expect_float_to_be(50.0f, c->rect.x);
    expect_float_to_be(40.0f, c->rect.y);

    // Lines that don't fit the height can be scrolled.
    ui_begin_frame(800, 600);
    row = wrap_row_begin(100);
    row->flags |= UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP;
    row->size[UI_AXIS_Y] = UI_FIXED(50);
    row->scroll[UI_AXIS_Y] = 1000.0f;
    for (u32 i = 0; i < 3; ++i) {
        ui_push_id_u64(i);
        c = leaf("item", UI_FIXED(60));
        c->size[UI_AXIS_Y] = UI_FIXED(40);
        ui_pop_id();
    }
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(120.0f, row->content_size[UI_AXIS_Y]);
    expect_float_to_be(70.0f, row->scroll[UI_AXIS_Y]);
    expect_float_to_be(10.0f, c->rect.y);
    test_ui_end();
    return true;
}
//END Wrapping rows

//START Grids
static UI_BOX* grid_begin(f32 width, const UI_SIZE* columns, u32 count) {
    UI_BOX* grid = ui_box_begin("grid", 0);
    grid->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_FIT();
    ui_box_columns_set(grid, columns, count);
    return grid;
}

static UI_BOX* cell(const char* label, UI_SIZE width, f32 height) {
    UI_BOX* box = leaf(label, width);
    box->size[UI_AXIS_Y] = UI_FIXED(height);
    return box;
}

u8 ui_layout_grid_form() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    // The labels' column is as wide as the widest, the fields share what is left.
    UI_BOX* grid = grid_begin(300, (UI_SIZE[]){UI_FIT(), UI_GROW(1)}, 2);
    grid->layout.gap = 10;
    grid->layout.line_gap = 4;
    grid->layout.cross_align = UI_ALIGN_CENTER;
    UI_BOX* name = leaf("name", UI_FIT());
    ui_box_text_set(name, "Name");
    UI_BOX* name_field = cell("name_field", UI_GROW(1), 40);
    UI_BOX* address = leaf("address", UI_FIT());
    ui_box_text_set(address, "Address");
    UI_BOX* address_field = cell("address_field", UI_GROW(1), 30);
    UI_BOX* note = leaf("note", UI_GROW(1));
    note->layout.column_span = UI_COLUMN_SPAN_ALL;
    ui_box_text_set(note, "aaaaaaaaaa bbbbbbbbbb cccccccccc");  // two lines
    UI_BOX* last = cell("last", UI_FIXED(5), 5);
    ui_box_end();
    ui_end_frame();

    expect_float_to_be(0.0f, name->rect.x);
    expect_float_to_be(10.0f, name->rect.y);
    expect_float_to_be(40.0f, name->rect.w);
    expect_float_to_be(80.0f, name_field->rect.x);
    expect_float_to_be(220.0f, name_field->rect.w);
    expect_float_to_be(80.0f, address_field->rect.x);
    expect_float_to_be(44.0f, address_field->rect.y);
    expect_float_to_be(0.0f, note->rect.x);
    expect_float_to_be(78.0f, note->rect.y);
    expect_float_to_be(300.0f, note->rect.w);
    expect_float_to_be(40.0f, note->rect.h);
    expect_float_to_be(122.0f, last->rect.y);
    expect_float_to_be(127.0f, grid->rect.h);
    test_ui_end();
    return true;
}

u8 ui_layout_grid_columns() {
    test_ui_begin(0);
    // 50 fixed; weights 1 and 2 share 300, but the first keeps its min of 120.
    ui_begin_frame(800, 600);
    UI_SIZE small = UI_GROW(1);
    small.min = 120;
    grid_begin(350, (UI_SIZE[]){UI_FIXED(50), small, UI_GROW(2)}, 3);
    UI_BOX* a = cell("a", UI_GROW(1), 10);
    UI_BOX* b = cell("b", UI_GROW(1), 10);
    UI_BOX* c = cell("c", UI_GROW(1), 10);
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(50.0f, a->rect.w);
    expect_float_to_be(120.0f, b->rect.w);
    expect_float_to_be(170.0f, c->rect.x);
    expect_float_to_be(180.0f, c->rect.w);

    // A child over two FIT columns widens both by the same. One over too many takes those there are.
    ui_begin_frame(800, 600);
    UI_BOX* grid = grid_begin(0, (UI_SIZE[]){UI_FIT(), UI_FIT()}, 2);
    grid->layout.gap = 10;
    a = cell("a", UI_FIXED(30), 10);
    b = cell("b", UI_FIXED(50), 10);
    c = cell("c", UI_FIXED(130), 10);
    c->layout.column_span = 9;
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(60.0f, b->rect.x);  // 30 and 50 become 50 and 70
    expect_float_to_be(0.0f, c->rect.x);
    expect_float_to_be(20.0f, c->rect.y);
    expect_float_to_be(130.0f, grid->rect.w);
    test_ui_end();
    return true;
}

u8 ui_layout_grid_repeat() {
    test_ui_begin(0);
    const f32 widths[3] = {320, 319, 60};  // three cards of 100 fit, then two, and one always stays
    const u32 columns[3] = {3, 2, 1};
    for (u32 i = 0; i < 3; ++i) {
        ui_begin_frame(800, 600);
        UI_SIZE column = UI_GROW(1);
        column.min = 100;
        UI_BOX* grid = grid_begin(widths[i], &column, 1);
        grid->layout.gap = 10;
        grid->layout.columns_repeat = true;
        UI_BOX* cards[5];
        for (u32 n = 0; n < 5; ++n) {
            ui_push_id_u64(n);
            cards[n] = cell("card", UI_GROW(1), 20);
            ui_pop_id();
        }
        ui_box_end();
        ui_end_frame();
        u32 rows = (5 + columns[i] - 1) / columns[i];
        expect_float_to_be((f32)rows * 30.0f - 10.0f, grid->rect.h);
        expect_float_to_be(30.0f, cards[columns[i]]->rect.y);
        expect_float_to_be(0.0f, cards[columns[i]]->rect.x);
        expect_float_to_be(i == 1 ? 154.5f : 100.0f, cards[0]->rect.w);
    }
    test_ui_end();
    return true;
}

u8 ui_layout_grid_rtl_and_align() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    UI_BOX* grid = grid_begin(200, (UI_SIZE[]){UI_FIXED(80), UI_GROW(1)}, 2);
    grid->layout.direction = UI_DIRECTION_RTL;
    grid->layout.main_align = UI_ALIGN_END;
    UI_BOX* a = cell("a", UI_FIXED(30), 10);
    UI_BOX* floating = ui_box_make("floating", UI_BOX_FLAG_FLOATING);  // takes no cell
    floating->size[UI_AXIS_X] = UI_FIXED(10);
    UI_BOX* b = leaf("b", UI_FIT());
    ui_box_text_set(b, "aaaaaaa bbbbbbb");  // wraps in its 120
    ui_box_end();
    ui_end_frame();
    expect_float_to_be(120.0f, a->rect.x);  // the end is at the left
    expect_float_to_be(0.0f, b->rect.x);
    expect_float_to_be(120.0f, b->rect.w);
    expect_float_to_be(40.0f, b->rect.h);
    expect_float_to_be(40.0f, grid->rect.h);
    test_ui_end();
    return true;
}
//END Grids

//START Sides of floating boxes
static UI_BOX* float_make(const char* label, E_UI_FLOAT_SIDE x, E_UI_FLOAT_SIDE y, f32 offset_x, f32 offset_y) {
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_FLOATING);
    box->size[UI_AXIS_X] = UI_FIXED(20);
    box->size[UI_AXIS_Y] = UI_FIXED(10);
    box->layout.float_x = x;
    box->layout.float_y = y;
    box->layout.float_offset = (Vector2){{{offset_x, offset_y}}};
    return box;
}

u8 ui_layout_float_sides() {
    test_ui_begin(0);
    for (u32 rtl = 0; rtl < 2; ++rtl) {
        ui_begin_frame(800, 600);
        UI_BOX* parent = row_begin("parent", 200, 100);  // from 2 to 198, and 2 to 98 inside its border
        parent->style.border_width = 2.0f;
        parent->layout.padding = UI_EDGES_ALL(8);
        parent->layout.direction = rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
        UI_BOX* badge = float_make("badge", UI_FLOAT_RIGHT, UI_FLOAT_TOP, -6, -5);
        UI_BOX* bottom = float_make("bottom", UI_FLOAT_LEFT, UI_FLOAT_BOTTOM, 3, 4);
        UI_BOX* middle = float_make("middle", UI_FLOAT_CENTER, UI_FLOAT_CENTER, 1, 2);
        UI_BOX* start = float_make("start", UI_FLOAT_START, UI_FLOAT_TOP, 3, 0);
        UI_BOX* end = float_make("end", UI_FLOAT_END, UI_FLOAT_TOP, 3, 0);
        UI_BOX* own = float_make("own", UI_FLOAT_START, UI_FLOAT_TOP, 0, 0);  // by its own direction
        own->layout.direction = rtl ? UI_DIRECTION_LTR : UI_DIRECTION_RTL;
        UI_BOX* wide = float_make("wide", UI_FLOAT_CENTER, UI_FLOAT_TOP, 0, 0);
        wide->size[UI_AXIS_X] = UI_FIXED(300);
        ui_box_end();
        ui_end_frame();
        expect_float_to_be(184.0f, badge->rect.x);
        expect_float_to_be(-3.0f, badge->rect.y);
        expect_float_to_be(5.0f, bottom->rect.x);
        expect_float_to_be(84.0f, bottom->rect.y);
        expect_float_to_be(91.0f, middle->rect.x);
        expect_float_to_be(47.0f, middle->rect.y);
        expect_float_to_be(rtl ? 175.0f : 5.0f, start->rect.x);
        expect_float_to_be(rtl ? 5.0f : 175.0f, end->rect.x);
        expect_float_to_be(rtl ? 2.0f : 178.0f, own->rect.x);
        expect_float_to_be(-50.0f, wide->rect.x);
    }
    test_ui_end();
    return true;
}

// It moves with the content, which goes right when an RTL box is scrolled to its end.
u8 ui_layout_float_scrolls_rtl() {
    test_ui_begin(0);
    UI_BOX* badge = 0;
    for (u32 frame = 0; frame < 2; ++frame) {
        ui_begin_frame(800, 600);
        UI_BOX* list = row_begin("list", 100, 50);
        list->flags |= UI_BOX_FLAG_SCROLL_X;
        list->layout.direction = UI_DIRECTION_RTL;
        leaf("content", UI_FIXED(300));
        badge = float_make("badge", UI_FLOAT_LEFT, UI_FLOAT_TOP, 0, 0);
        ui_box_end();
        list->scroll[UI_AXIS_X] = 30.0f;
        ui_end_frame();
    }
    expect_float_to_be(30.0f, badge->rect.x);
    test_ui_end();
    return true;
}

// From inside a small clipped box: in the window, not clipped, and kept inside it.
u8 ui_layout_float_window_sides() {
    test_ui_begin(0);
    const f32 sizes[2][2] = {{800, 600}, {400, 300}};
    for (u32 i = 0; i < 2; ++i) {
        f32 width = sizes[i][0], height = sizes[i][1];
        ui_begin_frame(width, height);
        UI_BOX* area = row_begin("area", 50, 50);
        area->flags |= UI_BOX_FLAG_CLIP;
        UI_BOX* middle = float_make("middle", UI_FLOAT_CENTER, UI_FLOAT_CENTER, 0, 0);
        UI_BOX* corner = float_make("corner", UI_FLOAT_RIGHT, UI_FLOAT_BOTTOM, 10, 5);
        UI_BOX* outside = float_make("outside", UI_FLOAT_RIGHT, UI_FLOAT_BOTTOM, -10, -5);
        middle->layout.float_anchor = corner->layout.float_anchor = outside->layout.float_anchor = UI_FLOAT_WINDOW;
        ui_box_end();
        // In the root, the space is what the safe area leaves.
        ui_box_root()->layout.padding = (UI_EDGES){0, 40, 0, 0};
        UI_BOX* top_level = float_make("top_level", UI_FLOAT_CENTER, UI_FLOAT_CENTER, 0, 0);
        ui_end_frame();
        expect_float_to_be((width - 20.0f) * 0.5f, middle->rect.x);
        expect_float_to_be((height - 10.0f) * 0.5f, middle->rect.y);
        expect_float_to_be(width - 30.0f, corner->rect.x);
        expect_float_to_be(height - 15.0f, corner->rect.y);
        expect_float_to_be(width - 20.0f, outside->rect.x);
        expect_float_to_be(height - 10.0f, outside->rect.y);
        expect_float_to_be((height - 40.0f - 10.0f) * 0.5f + 40.0f, top_level->rect.y);
        u32 count = 0, found = 0;
        const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
        for (u32 k = 0; k < count; ++k) {
            if (&g_test_context.boxes[items[k].box] != middle) continue;
            found++;
            expect_float_to_be(width, items[k].clip.w);
        }
        expect_should_be(1, found);
    }
    test_ui_end();
    return true;
}

// A window without a position that stays in the middle, and gets no wider than the screen.
u8 ui_window_centered() {
    test_ui_begin(0);
    const f32 widths[2] = {800, 200};
    for (u32 i = 0; i < 2; ++i) {
        Vector2 size = {{{300.0f, 100.0f}}};
        ui_begin_frame(widths[i], 600);
        expect_to_be_true(ui_window_begin_ex("Dialog", &(UI_WINDOW_CONFIG){.size = &size, .is_centered = true}));
        const UI_BOX* window = &g_test_context.boxes[ui_box_parent()->parent];
        ui_window_end();
        ui_end_frame();
        f32 width = i ? 200.0f : 300.0f;
        expect_float_to_be(width, window->rect.w);
        expect_float_to_be((widths[i] - width) * 0.5f, window->rect.x);
        expect_float_to_be(250.0f, window->rect.y);
    }
    test_ui_end();
    return true;
}
//END Sides of floating boxes

static UI_BOX* build_scroll_list(void) {
    ui_begin_frame(800, 600);
    UI_BOX* list = ui_box_begin("list", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    list->layout.axis = UI_AXIS_Y;
    list->size[UI_AXIS_X] = UI_FIXED(100);
    list->size[UI_AXIS_Y] = UI_FIXED(100);
    for (u32 i = 0; i < 5; ++i) {
        UI_BOX* item = ui_box_make(0, 0);
        item->size[UI_AXIS_Y] = UI_FIXED(50);
    }
    ui_box_end();
    ui_end_frame();
    return list;
}

// A list in a tab: gone for some frames, then there again.
u8 ui_layout_scroll_kept() {
    test_ui_begin(0);
    for (u32 keeps = 0; keeps < 2; ++keeps) {
        UI_BOX* list = 0;
        for (u32 i = 0; i < 6; ++i) {
            ui_begin_frame(800, 600);
            if (keeps) ui_scroll_keep_begin();
            if (i < 2 || i > 3) {
                list = ui_box_begin("list", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
                list->size[UI_AXIS_Y] = UI_FIXED(100);
                ui_box_make(0, 0)->size[UI_AXIS_Y] = UI_FIXED(250);
                ui_box_end();
                if (i == 0) ui_scroll_set(list, 0.0f, 40.0f);
                expect_should_be(i == 0 || (keeps && i == 4), list->scroll_set_by_app);
            }
            if (keeps) ui_scroll_keep_end();
            ui_end_frame();
            if (i == 1) expect_float_to_be(40.0f, list->scroll[UI_AXIS_Y]);
        }
        expect_float_to_be(keeps ? 40.0f : 0.0f, list->scroll[UI_AXIS_Y]);
        ui_begin_frame(800, 600);
        ui_end_frame();
    }
    test_ui_end();
    return true;
}

u8 ui_layout_scroll() {
    test_ui_begin(0);
    UI_BOX* list = build_scroll_list();
    expect_float_to_be(250.0f, list->content_size[UI_AXIS_Y]);

    // Scrolling is clamped to content - viewport.
    list->scroll[UI_AXIS_Y] = 1000.0f;
    list = build_scroll_list();
    expect_float_to_be(150.0f, list->scroll[UI_AXIS_Y]);
    UI_BOX* first = &g_test_context.boxes[list->first_child];
    expect_float_to_be(-150.0f, first->rect.y);

    list->scroll[UI_AXIS_Y] = 30.0f;
    list = build_scroll_list();
    UI_BOX* second = &g_test_context.boxes[g_test_context.boxes[list->first_child].next_sibling];
    expect_float_to_be(20.0f, second->rect.y);

    list->scroll[UI_AXIS_Y] = -10.0f;
    list = build_scroll_list();
    expect_float_to_be(0.0f, list->scroll[UI_AXIS_Y]);
    test_ui_end();
    return true;
}

u8 ui_core_duplicate_ids() {
    test_ui_begin(0);
    PRINT_DEBUG("The following error message is intentional.");
    ui_begin_frame(800, 600);
    UI_BOX* first = ui_box_make("item", 0);
    UI_BOX* second = ui_box_make("item", 0);
    UI_BOX* root = ui_box_root();
    ui_end_frame();

    expect_to_be_true(g_test_context.duplicate_id_count == 1);
    expect_to_be_true(first != second);
    expect_to_be_true(first->id != second->id);
    expect_to_be_true(root->child_count == 2);

    // Labels that differ only after ## are different boxes with the same display text.
    ui_begin_frame(800, 600);
    UI_BOX* delete_a = ui_box_make("Delete##a", 0);
    UI_BOX* delete_b = ui_box_make("Delete##b", 0);
    ui_end_frame();
    expect_to_be_true(g_test_context.duplicate_id_count == 0);
    expect_to_be_true(delete_a->id != delete_b->id);
    expect_to_be_true(ui_label_display_length("Delete##a") == 6);
    expect_to_be_true(ui_label_display_length("Delete") == 6);
    test_ui_end();
    return true;
}

static UI_BOX* build_keyed_rows(const u64* keys, u32 count, u64 wanted_key) {
    UI_BOX* wanted = 0;
    ui_begin_frame(800, 600);
    for (u32 i = 0; i < count; ++i) {
        ui_push_id_u64(keys[i]);
        UI_BOX* row = ui_box_make("row", 0);
        row->size[UI_AXIS_Y] = UI_FIXED(10);
        if (keys[i] == wanted_key) wanted = row;
        ui_pop_id();
    }
    ui_end_frame();
    return wanted;
}

u8 ui_core_state_survives_reorder() {
    test_ui_begin(0);
    u64 order_a[] = {10, 20, 30};
    u64 order_b[] = {30, 10, 20};

    UI_BOX* row = build_keyed_rows(order_a, 3, 20);
    expect_float_to_be(10.0f, row->rect.y);
    row->hot_t = 0.5f;
    UI_ID id = row->id;

    row = build_keyed_rows(order_b, 3, 20);
    expect_to_be_true(row->id == id);
    expect_float_to_be(0.5f, row->hot_t);
    expect_float_to_be(20.0f, row->rect.y);
    expect_to_be_true(g_test_context.duplicate_id_count == 0);
    test_ui_end();
    return true;
}

u8 ui_core_prunes_untouched_boxes() {
    test_ui_begin(0);
    ui_begin_frame(800, 600);
    ui_box_make("a", 0);
    UI_BOX* b = ui_box_make("b", 0);
    b->hot_t = 1.0f;
    UI_ID b_id = b->id;
    ui_end_frame();
    expect_to_be_true(g_test_context.live_count == 4);  // HTML root, root, a, b

    ui_begin_frame(800, 600);
    ui_box_make("a", 0);
    ui_end_frame();
    expect_to_be_true(g_test_context.live_count == 3);
    expect_to_be_true(ui_box_from_id(b_id) == 0);

    // Made again, it starts with fresh state.
    ui_begin_frame(800, 600);
    b = ui_box_make("b", 0);
    ui_end_frame();
    expect_to_be_true(b->id == b_id);
    expect_float_to_be(0.0f, b->hot_t);
    test_ui_end();
    return true;
}

u8 ui_core_out_of_boxes() {
    test_ui_begin(4);  // HTML root, root + 2
    PRINT_DEBUG("The following 2 error messages are intentional.");
    ui_begin_frame(800, 600);
    UI_BOX* parent = ui_box_begin("parent", 0);
    ui_box_make("child", 0);
    UI_BOX* overflow = ui_box_begin("overflow", 0);
    ui_box_make("overflow_child", 0);
    ui_box_end();
    ui_box_end();
    ui_end_frame();

    expect_to_be_true(overflow != 0);
    expect_to_be_true(overflow == &g_test_context.boxes[0]);
    expect_to_be_true(parent->child_count == 1);
    expect_to_be_true(g_test_context.live_count == 4);
    test_ui_end();
    return true;
}

//START Interaction
static UI_BOX* build_button_panel(const TEST_POINTER* input, UI_SIGNAL* out_signal) {
    test_pointer_set(input);
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_FLOATING);
    panel->layout.float_offset = (Vector2){{{20.0f, 20.0f}}};
    panel->layout.padding = UI_EDGES_ALL(10);
    panel->style.background = (Color){{{0.1f, 0.1f, 0.1f, 1.0f}}};
    UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE);
    button->size[UI_AXIS_X] = UI_FIXED(100);
    button->size[UI_AXIS_Y] = UI_FIXED(40);
    *out_signal = ui_box_signal(button);
    // A label inside the button must not take the click.
    ui_box_end();
    ui_end_frame();
    return button;
}

u8 ui_core_click() {
    test_ui_begin(0);
    UI_SIGNAL signal;
    TEST_POINTER input = {0};
    input.pointer_present = true;
    input.pointer = (Vector2){{{70.0f, 50.0f}}};  // inside the button (30..130, 30..70)

    UI_BOX* button = build_button_panel(&input, &signal);  // first frame: nothing laid out yet
    expect_float_to_be(30.0f, button->rect.x);
    expect_to_be_false(signal.hovered);

    build_button_panel(&input, &signal);
    expect_to_be_true(signal.hovered);
    expect_to_be_true(ui_wants_pointer());

    input.pointer_down = true;
    build_button_panel(&input, &signal);
    expect_to_be_true(signal.pressed);
    expect_to_be_false(signal.clicked);

    input.pointer_down = false;
    build_button_panel(&input, &signal);
    expect_to_be_true(signal.clicked);

    build_button_panel(&input, &signal);
    expect_to_be_false(signal.clicked);

    // Pressed outside, released inside: not a click.
    input.pointer = (Vector2){{{500.0f, 500.0f}}};
    input.pointer_down = true;
    build_button_panel(&input, &signal);
    expect_to_be_false(ui_wants_pointer());
    input.pointer = (Vector2){{{70.0f, 50.0f}}};
    input.pointer_down = false;
    build_button_panel(&input, &signal);
    expect_to_be_false(signal.clicked);
    test_ui_end();
    return true;
}

u8 ui_core_wheel_scrolls() {
    test_ui_begin(0);
    TEST_POINTER input = {0};
    input.pointer_present = true;
    input.pointer = (Vector2){{{50.0f, 50.0f}}};
    test_pointer_set(&input);
    UI_BOX* list = build_scroll_list();
    list = build_scroll_list();
    input.scroll.y = -1.0f;  // wheel towards the user: content moves up
    test_pointer_set(&input);
    list = build_scroll_list();
    expect_float_to_be(48.0f, list->scroll[UI_AXIS_Y]);
    test_ui_end();
    return true;
}

static void build_focus_panel(UI_ID* out_ids, UI_SIGNAL* out_signals, f32 dt) {
    TEST_POINTER input = {0};
    input.delta_time = dt;
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* row = ui_box_begin("row", 0);
    row->layout.axis = UI_AXIS_X;
    row->layout.gap = 10.0f;
    const char* names[4] = {"a", "b_disabled", "c", "d"};
    for (u32 i = 0; i < 4; ++i) {
        u32 flags = UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | (i == 1 ? UI_BOX_FLAG_DISABLED : 0);
        UI_BOX* box = ui_box_make(names[i], flags);
        box->size[UI_AXIS_X] = UI_FIXED(80);
        box->size[UI_AXIS_Y] = UI_FIXED(40);
        if (out_ids) out_ids[i] = box->id;
        if (out_signals) out_signals[i] = ui_box_signal(box);
    }
    ui_box_end();
    ui_end_frame();
}

u8 ui_core_focus_nav_and_animation() {
    test_ui_begin(0);
    UI_ID ids[4];
    UI_SIGNAL sigs[4];
    build_focus_panel(ids, sigs, 0.0f);
    expect_to_be_true(ui_has_focusable());
    expect_to_be_true(ui_focus_get() == UI_ID_NONE);

    // Tab enters focus on first enabled box ("a").
    ui_event_key(UI_KEY_TAB, 0);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(ui_focus_get() == ids[0]);
    expect_to_be_true(sigs[0].focused);

    // Tab skips disabled "b_disabled" and lands on "c".
    ui_event_key(UI_KEY_TAB, 0);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(ui_focus_get() == ids[2]);

    // Gamepad/directional nav right goes to "d".
    ui_nav_action(UI_NAV_RIGHT);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(ui_focus_get() == ids[3]);

    // Activate triggers clicked and activated on focused box.
    ui_nav_action(UI_NAV_ACTIVATE);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(sigs[3].activated);
    expect_to_be_true(sigs[3].clicked);
    expect_to_be_true(ui_box_from_id(ids[3])->focus_t > 0.0f);

    // Shift+Tab goes back to "c".
    ui_event_key(UI_KEY_TAB, UI_MODIFIER_SHIFT);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(ui_focus_get() == ids[2]);

    // Cancel clears focus.
    ui_nav_action(UI_NAV_CANCEL);
    build_focus_panel(ids, sigs, 0.05f);
    expect_to_be_true(ui_focus_get() == UI_ID_NONE);

    test_ui_end();
    return true;
}

u8 ui_core_capture_modal_edit() {
    test_ui_begin(0);
    UI_ID bg_btn_id = 0, modal_btn_id = 0, modal_id = 0;

    // Frame 1: background button + closed modal
    ui_begin_frame(800, 600);
    UI_BOX* bg_btn = ui_box_make("bg_btn", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    bg_btn->size[UI_AXIS_X] = UI_FIXED(100);
    bg_btn->size[UI_AXIS_Y] = UI_FIXED(40);
    bg_btn_id = bg_btn->id;
    ui_end_frame();

    // Focus bg_btn, then open modal -> focus saved & trapped.
    ui_focus_set(bg_btn_id);
    ui_begin_frame(800, 600);
    ui_box_make("bg_btn", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_BOX* modal = ui_box_begin("confirm", UI_BOX_FLAG_MODAL | UI_BOX_FLAG_FLOATING);
    modal_id = modal->id;
    ui_popup_open_ex(modal_id, true);
    UI_BOX* ok = ui_box_make("ok", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    ok->size[UI_AXIS_X] = UI_FIXED(80);
    ok->size[UI_AXIS_Y] = UI_FIXED(30);
    modal_btn_id = ok->id;
    ui_box_end();
    ui_end_frame();

    expect_to_be_true(ui_modal_is_active());
    ui_event_key(UI_KEY_TAB, 0);
    ui_begin_frame(800, 600);
    ui_box_make("bg_btn", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    ui_box_begin("confirm", UI_BOX_FLAG_MODAL | UI_BOX_FLAG_FLOATING);
    ui_box_make("ok", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    ui_box_end();
    ui_end_frame();
    expect_to_be_true(ui_focus_get() == modal_btn_id);

    // Closing modal restores bg_btn focus.
    ui_popup_close();
    expect_to_be_true(ui_focus_get() == bg_btn_id);

    // Pointer capture & edit lifecycle.
    ui_capture_set(bg_btn_id);
    expect_to_be_true(ui_capture_get() == bg_btn_id);
    expect_to_be_true(ui_wants_pointer());

    ui_begin_frame(800, 600);
    ui_edit_begin(bg_btn_id);
    UI_BOX* b = ui_box_make("bg_btn", UI_BOX_FLAG_CLICKABLE);
    UI_SIGNAL s = ui_box_signal(b);
    expect_to_be_true(s.edit_started);
    expect_to_be_true(ui_edit_is_active(bg_btn_id));
    ui_edit_commit(bg_btn_id);
    s = ui_box_signal(b);
    expect_to_be_true(s.edit_committed);
    expect_to_be_false(ui_edit_is_active(bg_btn_id));
    ui_end_frame();

    test_ui_end();
    return true;
}

u8 ui_core_drag_and_drop() {
    test_ui_begin(0);
    TEST_POINTER input = {0};
    input.pointer_present = true;
    input.pointer = (Vector2){{{40.0f, 20.0f}}};

    // Frame 1: lay out source (0..100, 0..40) and target (0..100, 50..90).
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* src = ui_box_make("src", UI_BOX_FLAG_CLICKABLE);
    src->size[UI_AXIS_X] = UI_FIXED(100); src->size[UI_AXIS_Y] = UI_FIXED(40);
    UI_BOX* dst = ui_box_make("dst", UI_BOX_FLAG_CLICKABLE);
    dst->size[UI_AXIS_X] = UI_FIXED(100); dst->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_end_frame();

    // Press on src.
    input.pointer_down = true;
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    src = ui_box_make("src", UI_BOX_FLAG_CLICKABLE);
    src->size[UI_AXIS_X] = UI_FIXED(100); src->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_drag_source(src, 42, 999, "Layer 999");
    dst = ui_box_make("dst", UI_BOX_FLAG_CLICKABLE);
    dst->size[UI_AXIS_X] = UI_FIXED(100); dst->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_end_frame();
    expect_to_be_true(ui_drag_active() == 0);  // below threshold

    // Move past 4px threshold -> drag starts.
    input.pointer = (Vector2){{{40.0f, 65.0f}}};
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    src = ui_box_make("src", UI_BOX_FLAG_CLICKABLE);
    src->size[UI_AXIS_X] = UI_FIXED(100); src->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_drag_source(src, 42, 999, "Layer 999");
    dst = ui_box_make("dst", UI_BOX_FLAG_CLICKABLE);
    dst->size[UI_AXIS_X] = UI_FIXED(100); dst->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_end_frame();
    expect_to_be_true(ui_drag_active() != 0);
    expect_should_be(999, ui_drag_active()->id);

    // Release over dst -> mismatched type rejected, matching type accepted.
    input.pointer_down = false;
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    src = ui_box_make("src", UI_BOX_FLAG_CLICKABLE);
    src->size[UI_AXIS_X] = UI_FIXED(100); src->size[UI_AXIS_Y] = UI_FIXED(40);
    dst = ui_box_make("dst", UI_BOX_FLAG_CLICKABLE);
    dst->size[UI_AXIS_X] = UI_FIXED(100); dst->size[UI_AXIS_Y] = UI_FIXED(40);
    u64 dropped = 0;
    expect_to_be_false(ui_drop_target(dst, 77, &dropped));
    expect_to_be_true(ui_drop_target(dst, 42, &dropped));
    expect_should_be(999, dropped);
    ui_end_frame();

    test_ui_end();
    return true;
}
u8 ui_dock_split_and_serialize() {
    UI_DOCK_SPACE dock;
    ui_dock_init(&dock);
    u32 left = 0, right = 0;
    ui_dock_split(&dock, dock.root, UI_AXIS_X, 0.3f, &left, &right);
    ui_dock_add_tab(&dock, left, 0);
    ui_dock_add_tab(&dock, left, 1);
    u32 top = 0, bottom = 0;
    ui_dock_split(&dock, right, UI_AXIS_Y, 0.99f, &top, &bottom);  // clamped to 0.9
    ui_dock_add_tab(&dock, top, 2);
    ui_dock_add_tab(&dock, bottom, 3);
    expect_float_to_be(0.9f, dock.nodes[right].ratio);

    char buf[1024];
    u32 len = ui_dock_serialize(&dock, buf, sizeof(buf));
    expect_to_be_true(len > 0);

    UI_DOCK_SPACE copy;
    expect_to_be_true(ui_dock_deserialize(&copy, buf));
    expect_should_be(dock.node_count, copy.node_count);
    expect_should_be(dock.root, copy.root);
    expect_should_be(dock.nodes[left].tab_count, copy.nodes[left].tab_count);
    expect_should_be(dock.nodes[left].tab_ids[1], copy.nodes[left].tab_ids[1]);
    expect_float_to_be(0.3f, copy.nodes[copy.root].ratio);
    expect_float_to_be(0.9f, copy.nodes[right].ratio);
    return true;
}
u8 ui_graph_culling_test() {
    UI_GRAPH_STATE g;
    ui_graph_init(&g);
    UI_RECT vp = {0, 0, 400, 200};
    u32 visible_count = 0;
    for (u32 i = 0; i < 200; ++i) {
        u32 col = i % 20, row = i / 20;
        UI_RECT world = {(f32)col * 160.0f, (f32)row * 80.0f, 120.0f, 52.0f};
        if (ui_graph_node_visible(&g, world, vp)) visible_count++;
    }
    expect_to_be_true(visible_count > 0 && visible_count < 20);
    return true;
}

static UI_BOX* build_draggable_scroll_box(const TEST_POINTER* input) {
    test_pointer_set(input);
    ui_begin_frame(400, 300);
    UI_BOX* sc = ui_scroll_begin("drag_scroll", 100.0f);
    for (u32 i = 0; i < 20; ++i) {
        ui_push_id_u64(i);
        UI_BOX* row = ui_box_make("r", 0);
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->size[UI_AXIS_Y] = UI_FIXED(20.0f);
        ui_pop_id();
    }
    ui_scroll_end();
    ui_end_frame();
    return sc;
}

u8 ui_scrollbar_drag_holds_outside_strip() {
    test_ui_begin(0);
    TEST_POINTER input = {0};
    input.pointer_present = true;
    input.pointer = (Vector2){{{395.0f, 10.0f}}};  // inside right 14px scrollbar strip

    // Frame 1: initial layout (width=400, height=100, content>400)
    UI_BOX* sc = build_draggable_scroll_box(&input);
    expect_float_to_be(0.0f, sc->scroll[UI_AXIS_Y]);

    // Press on scrollbar thumb
    input.pointer_down = true;
    sc = build_draggable_scroll_box(&input);

    // Drag down AND drift horizontally far outside the scrollbar strip (x = 150)
    input.pointer = (Vector2){{{150.0f, 95.0f}}};
    sc = build_draggable_scroll_box(&input);
    expect_to_be_true(sc->scroll[UI_AXIS_Y] > 200.0f);

    // Release
    input.pointer_down = false;
    f32 held_scroll = sc->scroll[UI_AXIS_Y];
    sc = build_draggable_scroll_box(&input);
    expect_float_to_be(held_scroll, sc->scroll[UI_AXIS_Y]);

    test_ui_end();
    return true;
}

// A scroll box full of buttons, for finger input. Returns the box and whether any button was clicked.
static UI_BOX* build_touch_scroll_box(const TEST_POINTER* input, b8* out_clicked) {
    test_pointer_set(input);
    ui_begin_frame(400.0f, 300.0f);
    UI_BOX* sc = ui_scroll_begin("touch_scroll", 100.0f);
    for (u32 i = 0; i < 20; ++i) {
        ui_push_id_u64(i);
        if (ui_button("Row")) *out_clicked = true;
        ui_pop_id();
    }
    ui_scroll_end();
    ui_end_frame();
    return sc;
}

// A window with more rows than a low screen has room for, with a scroll box inside that has nothing to scroll.
static UI_BOX* build_tall_window(const TEST_POINTER* input, u32 rows, UI_BOX** out_window, UI_BOX** out_inner) {
    static Vector2 position = {{{10.0f, 20.0f}}};
    Vector2 size = {{{200.0f, 0.0f}}};
    test_pointer_set(input);
    ui_begin_frame(400.0f, 300.0f);
    UI_BOX* body = 0;
    if (ui_window_begin("Tall", &position, &size, 0)) {
        body = &g_test_context.boxes[g_test_context.parent_stack[g_test_context.parent_depth - 1]];
        *out_window = &g_test_context.boxes[body->parent];
        *out_inner = ui_scroll_begin("inner", 60.0f);
        ui_label("Short");
        ui_scroll_end();
        for (u32 i = 0; i < rows; ++i) {
            ui_push_id_u64(i);
            ui_button("Row");
            ui_pop_id();
        }
        ui_window_end();
    }
    ui_end_frame();
    return body;
}

u8 ui_window_fits_screen() {
    test_ui_begin(0);
    TEST_POINTER input = {0};
    UI_BOX *window = 0, *inner = 0;

    // Room for everything: the window is as high as its content.
    UI_BOX* body = build_tall_window(&input, 2, &window, &inner);
    expect_float_to_be(body->natural[UI_AXIS_Y], body->rect.h);
    f32 low = window->rect.h;

    // Too much: it ends inside the screen, only the body shrinks, and the inner box keeps its height.
    build_tall_window(&input, 30, &window, &inner);
    body = build_tall_window(&input, 30, &window, &inner);
    expect_to_be_true(window->rect.h > low);
    expect_to_be_true(window->rect.y + window->rect.h <= 300.0f);
    expect_to_be_true(body->rect.y + body->rect.h <= window->rect.y + window->rect.h);
    expect_to_be_true(body->content_size[UI_AXIS_Y] > body->rect.h);
    expect_float_to_be(60.0f, inner->rect.h);

    // The wheel over a box with nothing to scroll goes to the one around it, and so does a finger.
    input.pointer_present = true;
    input.pointer = (Vector2){{{inner->rect.x + 20.0f, inner->rect.y + 40.0f}}};
    input.scroll.y = -1.0f;
    body = build_tall_window(&input, 30, &window, &inner);
    f32 scrolled = body->scroll[UI_AXIS_Y];
    expect_to_be_true(scrolled > 0.0f);
    expect_float_to_be(0.0f, inner->scroll[UI_AXIS_Y]);
    input.scroll.y = 0.0f;
    input.pointer.y = body->rect.y + 100.0f;
    input.pointer_is_touch = true;
    input.pointer_down = true;
    build_tall_window(&input, 30, &window, &inner);
    input.pointer.y -= 40.0f;
    body = build_tall_window(&input, 30, &window, &inner);
    expect_float_to_be(scrolled + 40.0f, body->scroll[UI_AXIS_Y]);

    test_ui_end();
    return true;
}

u8 ui_touch_drag_scrolls() {
    test_ui_begin(0);
    b8 clicked = false;
    TEST_POINTER input = {0};
    build_touch_scroll_box(&input, &clicked);
    expect_to_be_true(ui_contains_point((Vector2){{{20.0f, 50.0f}}}));
    expect_to_be_false(ui_contains_point((Vector2){{{20.0f, 250.0f}}}));

    // Land on a button and drag up: the box scrolls with the finger and nothing is clicked.
    input.pointer_present = true;
    input.pointer_is_touch = true;
    input.pointer_down = true;
    input.pointer = (Vector2){{{20.0f, 80.0f}}};
    build_touch_scroll_box(&input, &clicked);
    input.pointer.y = 40.0f;
    UI_BOX* sc = build_touch_scroll_box(&input, &clicked);
    expect_float_to_be(40.0f, sc->scroll[UI_AXIS_Y]);
    // Still scrolling, and still the UI's, after leaving the box.
    input.pointer.y = 250.0f;
    build_touch_scroll_box(&input, &clicked);
    expect_to_be_true(ui_wants_pointer());
    input.pointer_down = false;
    sc = build_touch_scroll_box(&input, &clicked);
    expect_float_to_be(0.0f, sc->scroll[UI_AXIS_Y]);
    expect_to_be_false(clicked);

    // A tap that barely moves is still a click.
    input.pointer_down = true;
    input.pointer = (Vector2){{{20.0f, 15.0f}}};
    build_touch_scroll_box(&input, &clicked);
    input.pointer.y = 18.0f;
    build_touch_scroll_box(&input, &clicked);
    input.pointer_down = false;
    build_touch_scroll_box(&input, &clicked);
    expect_to_be_true(clicked);

    // A mouse drag does not scroll.
    input.pointer_is_touch = false;
    input.pointer_down = true;
    input.pointer.y = 80.0f;
    build_touch_scroll_box(&input, &clicked);
    input.pointer.y = 20.0f;
    sc = build_touch_scroll_box(&input, &clicked);
    expect_float_to_be(0.0f, sc->scroll[UI_AXIS_Y]);

    test_ui_end();
    return true;
}

// A hand in XR drags like a finger, but it shakes more, and it is still there after it let go.
u8 ui_hand_drag_scrolls() {
    test_ui_begin(0);
    b8 clicked = false;
    TEST_POINTER input = {.pointer_is_hand = true, .pointer_present = true, .pointer = {{{20.0f, 80.0f}}}, .delta_time = 1.0f / 72.0f};
    build_touch_scroll_box(&input, &clicked);
    build_touch_scroll_box(&input, &clicked);

    // Shaking within the button is a click, however long it takes to get there.
    input.pointer_down = true;
    for (u32 i = 0; i < 20; ++i) {
        input.pointer.y = i & 1 ? 72.0f : 86.0f;
        expect_float_to_be(0.0f, build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y]);
    }
    input.pointer.y = 80.0f;
    build_touch_scroll_box(&input, &clicked);
    input.pointer_down = false;
    build_touch_scroll_box(&input, &clicked);
    expect_to_be_true(clicked);

    // Moving on scrolls, without a jump when it begins, and nothing is clicked.
    clicked = false;
    input.pointer_down = true;
    build_touch_scroll_box(&input, &clicked);
    f32 before = 0.0f;
    for (u32 i = 0; i < 15; ++i) {
        input.pointer.y -= 4.0f;
        const f32 scroll = build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y];
        expect_to_be_true(scroll >= before && scroll <= before + 4.01f);
        before = scroll;
    }
    expect_float_to_be(40.0f, before);  // the first 24 units don't count, except for the step that got there

    // Let go in the middle of a movement, the content glides on while the hand still points there, then rests.
    input.pointer_down = false;
    build_touch_scroll_box(&input, &clicked);
    f32 scroll = build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y];
    expect_to_be_true(scroll > before);
    for (u32 i = 0; i < 400; ++i) scroll = build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y];
    expect_float_to_be(scroll, build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y]);
    expect_to_be_false(clicked);

    // A hand that is lost while it scrolls: no click and no gliding.
    input.pointer.y = 80.0f;
    build_touch_scroll_box(&input, &clicked);
    input.pointer_down = true;
    build_touch_scroll_box(&input, &clicked);
    for (u32 i = 0; i < 10; ++i) {
        input.pointer.y += 4.0f;
        scroll = build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y];
    }
    input.pointer_present = input.pointer_down = false;
    for (u32 i = 0; i < 5; ++i) expect_float_to_be(scroll, build_touch_scroll_box(&input, &clicked)->scroll[UI_AXIS_Y]);
    expect_to_be_false(clicked);
    test_ui_end();
    return true;
}

u8 ui_multi_context_isolation() {
    UI_CONFIG cfg = {.default_backend = UI_BACKEND_RENDERED};
    UI_CONTEXT ctx_a, ctx_b;
    ui_context_create(&cfg, &ctx_a);
    ui_context_create(&cfg, &ctx_b);

    TEST_POINTER input = {0};
    input.pointer_present = true;
    input.pointer = (Vector2){{{395.0f, 10.0f}}};

    ui_context_set_current(&ctx_a);
    build_draggable_scroll_box(&input);
    input.pointer_down = true;
    build_draggable_scroll_box(&input);
    expect_to_be_true(ctx_a.scrollbar_drag_id != UI_ID_NONE);
    expect_to_be_true(ctx_b.scrollbar_drag_id == UI_ID_NONE);

    // Context B stays completely unaffected.
    ui_context_set_current(&ctx_b);
    input.pointer = (Vector2){{{150.0f, 95.0f}}};
    UI_BOX* sc_b = build_draggable_scroll_box(&input);
    expect_float_to_be(0.0f, sc_b->scroll[UI_AXIS_Y]);
    expect_to_be_true(ctx_b.scrollbar_drag_id == UI_ID_NONE);

    ui_context_destroy(&ctx_a);
    ui_context_destroy(&ctx_b);
    return true;
}

u8 ui_color_rgb_hsv_and_hex() {
    Color src = {{{0.20f, 0.60f, 0.80f, 0.50f}}};
    f32 h = 0.0f, s = 0.0f, v = 0.0f;
    ui_color_rgb_to_hsv(src, &h, &s, &v);
    expect_float_to_be(200.0f, h);
    expect_float_to_be(0.75f, s);
    expect_float_to_be(0.80f, v);

    Color roundtrip = ui_color_hsv_to_rgb(h, s, v, src.a);
    expect_float_to_be(src.r, roundtrip.r);
    expect_float_to_be(src.g, roundtrip.g);
    expect_float_to_be(src.b, roundtrip.b);
    expect_float_to_be(src.a, roundtrip.a);

    // Pure red, green, blue, white, black.
    Color red = ui_color_hsv_to_rgb(0.0f, 1.0f, 1.0f, 1.0f);
    expect_float_to_be(1.0f, red.r);
    expect_float_to_be(0.0f, red.g);
    expect_float_to_be(0.0f, red.b);

    char hex[16];
    ui_color_to_hex((Color){{{1.0f, 0.5f, 0.0f, 1.0f}}}, hex, sizeof(hex), false);
    expect_to_be_true(strings_equal(hex, "#FF8000"));
    ui_color_to_hex((Color){{{1.0f, 0.0f, 0.0f, 0.5f}}}, hex, sizeof(hex), true);
    expect_to_be_true(strings_equal(hex, "#FF000080"));

    Color parsed = {{{0, 0, 0, 0}}};
    expect_to_be_true(ui_color_from_hex("#f80", &parsed));
    expect_float_to_be(1.0f, parsed.r);
    expect_float_to_be(136.0f / 255.0f, parsed.g);
    expect_float_to_be(0.0f, parsed.b);
    expect_float_to_be(1.0f, parsed.a);

    expect_to_be_true(ui_color_from_hex("33669980", &parsed));
    expect_float_to_be(51.0f / 255.0f, parsed.r);
    expect_float_to_be(102.0f / 255.0f, parsed.g);
    expect_float_to_be(153.0f / 255.0f, parsed.b);
    expect_float_to_be(128.0f / 255.0f, parsed.a);

    expect_to_be_false(ui_color_from_hex("#ZZZZZZ", &parsed));
    expect_to_be_false(ui_color_from_hex("#12", &parsed));
    return true;
}

// A graph at 100, 50, and over its right half a window if wanted.
static void graph_frame(UI_GRAPH_STATE* graph, const TEST_POINTER* pointer, b8 is_covered) {
    test_pointer_set(pointer);
    ui_begin_frame(800, 600);
    UI_BOX* box = ui_graph_begin("graph", graph, 400.0f, 300.0f);
    box->flags |= UI_BOX_FLAG_FLOATING;
    box->layout.float_offset = (Vector2){{{100.0f, 50.0f}}};
    ui_graph_end();
    if (is_covered) {
        UI_BOX* cover = ui_box_make("cover", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE);
        cover->layout.float_offset = (Vector2){{{300.0f, 50.0f}}};
        cover->size[UI_AXIS_X] = UI_FIXED(200);
        cover->size[UI_AXIS_Y] = UI_FIXED(300);
        cover->style.background = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    }
    ui_end_frame();
}

u8 ui_graph_zoom_input() {
    test_ui_begin(64);
    UI_GRAPH_STATE graph;
    ui_graph_init(&graph);
    TEST_POINTER pointer = {.pointer_present = true, .pointer = {{{200.0f, 130.0f}}}};
    graph_frame(&graph, &pointer, false);
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.0f, graph.zoom);

    // A pinch zooms by as much as the fingers do, and what is under the pointer (100, 80 in the graph) stays there.
    pointer.zoom = 1.25f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.25f, graph.zoom);
    expect_float_to_be(100.0f, 100.0f * graph.zoom + graph.pan.x);
    expect_float_to_be(80.0f, 80.0f * graph.zoom + graph.pan.y);
    // Only in the frame it moved.
    pointer.zoom = 0.0f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.25f, graph.zoom);
    pointer.zoom = 0.8f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.0f, graph.zoom);
    expect_float_to_be(0.0f, graph.pan.x);

    // Within its limits, also there without moving.
    pointer.zoom = 100.0f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(UI_GRAPH_MAX_ZOOM, graph.zoom);
    const f32 pan = graph.pan.x;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(pan, graph.pan.x);

    // The wheel, by whole steps and by parts of one.
    ui_graph_init(&graph);
    pointer.zoom = 0.0f;
    pointer.scroll.y = 1.0f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.12f, graph.zoom);
    pointer.scroll.y = -1.0f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.0f, graph.zoom);
    pointer.scroll.y = 0.25f;
    graph_frame(&graph, &pointer, false);
    expect_float_to_be(1.03f, graph.zoom);

    // Not beside it, nor under another window.
    ui_graph_init(&graph);
    pointer.zoom = 1.25f;
    pointer.scroll.y = 1.0f;
    pointer.pointer.x = 600.0f;
    graph_frame(&graph, &pointer, true);
    pointer.pointer.x = 400.0f;
    graph_frame(&graph, &pointer, true);
    expect_float_to_be(1.0f, graph.zoom);
    pointer.pointer.x = 200.0f;
    pointer.scroll.y = 0.0f;
    graph_frame(&graph, &pointer, true);
    expect_float_to_be(1.25f, graph.zoom);
    test_ui_end();
    return true;
}

// A graph at 100, 50 with a node at 20, 20 in it, whose input is linked. Fingers with a negative x aren't there.
static b8 graph_fingers_frame(UI_GRAPH_STATE* graph, Vector2* node, Vector2 a, Vector2 b) {
    UI_INPUT input = {.delta_time = 0.016f};
    const Vector2 at[2] = {a, b};
    for (u32 i = 0; i < 2; ++i) {
        if (at[i].x < 0.0f) continue;
        input.pointers[input.pointer_count++] = (UI_POINTER){.id = 5 + i, .type = UI_POINTER_TYPE_TOUCH, .position = at[i], .buttons = UI_POINTER_BUTTON_LEFT};
    }
    ui_input_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* box = ui_graph_begin("graph", graph, 400.0f, 300.0f);
    box->flags |= UI_BOX_FLAG_FLOATING;
    box->layout.float_offset = (Vector2){{{100.0f, 50.0f}}};
    b8 clicked = false;
    if (ui_graph_node_begin(graph, 1, "Node", box->style.background, node, 120.0f, 0, false, &clicked)) {
        ui_graph_socket(graph, 1, 1, false, UI_SOCKET_FLOAT, box->style.background, "In", true, 0);
        ui_graph_node_end();
    }
    ui_graph_end();
    ui_end_frame();
    return clicked;
}

static Vector2 at_point(f32 x, f32 y) {
    return (Vector2){{{x, y}}};
}

u8 ui_graph_two_fingers() {
    test_ui_begin(64);
    UI_GRAPH_STATE graph;
    ui_graph_init(&graph);
    Vector2 node = at_point(20.0f, 20.0f);
    const Vector2 none = at_point(-1.0f, 0.0f);
    graph_fingers_frame(&graph, &node, none, none);
    graph_fingers_frame(&graph, &node, none, none);

    // Landing changes nothing. Then apart and to the right: the middle goes from 200, 50 in the graph to 210, 50.
    graph_fingers_frame(&graph, &node, at_point(250, 100), at_point(350, 100));
    expect_float_to_be(1.0f, graph.zoom);
    graph_fingers_frame(&graph, &node, at_point(250, 100), at_point(370, 100));
    expect_float_to_be(1.2f, graph.zoom);
    expect_float_to_be(210.0f, 200.0f * graph.zoom + graph.pan.x);
    expect_float_to_be(50.0f, 50.0f * graph.zoom + graph.pan.y);
    // Both the same way: it only moves.
    const f32 pan = graph.pan.y;
    graph_fingers_frame(&graph, &node, at_point(250, 130), at_point(370, 130));
    expect_float_to_be(1.2f, graph.zoom);
    expect_float_to_be(pan + 30.0f, graph.pan.y);
    // The finger that stays doesn't drag, until all have lifted.
    const f32 pan_x = graph.pan.x;
    graph_fingers_frame(&graph, &node, none, at_point(370, 130));
    graph_fingers_frame(&graph, &node, none, at_point(420, 180));
    expect_float_to_be(pan_x, graph.pan.x);
    graph_fingers_frame(&graph, &node, none, none);
    graph_fingers_frame(&graph, &node, at_point(420, 250), none);
    graph_fingers_frame(&graph, &node, at_point(430, 250), none);
    expect_float_to_be(pan_x + 10.0f, graph.pan.x);
    graph_fingers_frame(&graph, &node, none, none);

    // The first finger dragged a node: it stays there, and isn't clicked.
    ui_graph_init(&graph);
    graph_fingers_frame(&graph, &node, none, none);
    graph_fingers_frame(&graph, &node, at_point(180, 80), none);
    graph_fingers_frame(&graph, &node, at_point(190, 80), none);
    expect_float_to_be(30.0f, node.x);
    graph_fingers_frame(&graph, &node, at_point(190, 80), at_point(290, 80));
    expect_to_be_false(graph_fingers_frame(&graph, &node, at_point(170, 80), at_point(310, 80)));
    expect_float_to_be(30.0f, node.x);
    expect_float_to_be(1.4f, graph.zoom);
    expect_to_be_false(graph.dragging_node);
    expect_to_be_false(graph_fingers_frame(&graph, &node, none, none));
    expect_to_be_false(graph_fingers_frame(&graph, &node, none, none));

    // The first finger pulled a wire off its input: it isn't cut.
    ui_graph_init(&graph);
    node = at_point(20.0f, 20.0f);
    graph_fingers_frame(&graph, &node, none, none);
    const Vector2 socket = at_point(100 + 20 + 6 + 5, 50 + 20 + 26 + 4 + 11);
    graph_fingers_frame(&graph, &node, socket, none);
    expect_to_be_true(graph.linking);
    graph_fingers_frame(&graph, &node, at_point(socket.x, 200), none);
    graph_fingers_frame(&graph, &node, at_point(socket.x, 200), at_point(300, 200));
    expect_to_be_false(graph.linking);
    for (u32 i = 0; i < 3; ++i) graph_fingers_frame(&graph, &node, none, none);
    UI_GRAPH_LINK link;
    expect_to_be_false(ui_graph_link_poll(&graph, &link));

    // One finger beside it: no zoom.
    graph_fingers_frame(&graph, &node, at_point(300, 200), at_point(600, 200));
    graph_fingers_frame(&graph, &node, at_point(300, 200), at_point(700, 200));
    expect_float_to_be(1.0f, graph.zoom);
    test_ui_end();
    return true;
}

u8 ui_graph_sockets_and_grid() {
    Color c_float = ui_socket_type_color(UI_SOCKET_FLOAT);
    Color c_vec = ui_socket_type_color(UI_SOCKET_VECTOR);
    Color c_col = ui_socket_type_color(UI_SOCKET_COLOR);
    Color c_shd = ui_socket_type_color(UI_SOCKET_SHADER);
    // Distinct type colors.
    expect_to_be_true(c_float.b != c_vec.b);
    expect_to_be_true(c_col.r != c_shd.r);
    expect_to_be_true(c_shd.g > c_shd.r && c_shd.g > c_shd.b);

    UI_GRAPH_STATE g;
    ui_graph_init(&g);
    g.pan = (Vector2){{{40.0f, 20.0f}}};
    g.zoom = 1.5f;
    UI_RECT local = ui_graph_world_to_local(&g, (UI_RECT){10.0f, 20.0f, 100.0f, 50.0f});
    expect_float_to_be(55.0f, local.x);
    expect_float_to_be(50.0f, local.y);
    expect_float_to_be(150.0f, local.w);
    expect_float_to_be(75.0f, local.h);

    test_ui_begin(64);
    ui_begin_frame(800, 600);
    UI_PAINT_LIST* grid = ui_paint_list_begin(256);
    ui_graph_draw_grid(grid, &g, (UI_RECT){0.0f, 0.0f, 600.0f, 300.0f});
    expect_to_be_true(grid->count > 0 && grid->count <= 256);

    // Zoomed far out: skips minor grid lines to keep command count low.
    g.zoom = 0.3f;
    UI_PAINT_LIST* grid_far = ui_paint_list_begin(256);
    ui_graph_draw_grid(grid_far, &g, (UI_RECT){0.0f, 0.0f, 600.0f, 300.0f});
    expect_to_be_true(grid_far->count > 0 && grid_far->count < grid->count);
    ui_end_frame();
    test_ui_end();

    // Extreme pan/zoom clamping keeps content overlapping viewport.
    UI_GRAPH_STATE cg;
    ui_graph_init(&cg);
    cg.viewport_rect = (UI_RECT){0.0f, 0.0f, 600.0f, 300.0f};
    cg.zoom = 10.0f;
    cg.pan = (Vector2){{{99999.0f, -99999.0f}}};
    UI_RECT bounds = {0.0f, 0.0f, 400.0f, 200.0f};
    ui_graph_clamp_pan(&cg, bounds);
    expect_float_to_be(UI_GRAPH_MAX_ZOOM, cg.zoom);
    expect_to_be_true(ui_graph_node_visible(&cg, bounds, cg.viewport_rect));

    // Dock splitter external drag updates ratio cleanly even before ResizeObserver.
    test_ui_begin(64);
    UI_DOCK_SPACE dock;
    ui_dock_init(&dock);
    u32 d_left = 0, d_right = 0;
    ui_dock_split(&dock, dock.root, UI_AXIS_X, 0.5f, &d_left, &d_right);
    ui_dock_add_tab(&dock, d_left, 0);
    ui_dock_add_tab(&dock, d_right, 1);
    const char* titles[2] = {"A", "B"};
    ui_begin_frame(600, 400);
    ui_dock_render(&dock, "test_dock", titles, 0, 0);
    ui_end_frame();
    UI_ID split_bar_id = UI_ID_NONE;
    UI_CONTEXT* cur = ui_context_get_current();
    for (u32 i = 1; i < cur->box_capacity; ++i) {
        if ((cur->boxes[i].flags & UI_BOX_FLAG_DRAGGABLE) != 0) {
            split_bar_id = cur->boxes[i].id;
            break;
        }
    }
    expect_to_be_true(split_bar_id != UI_ID_NONE);
    f32 before_ratio = dock.nodes[dock.root].ratio;
    ui_event_drag(split_bar_id, 60.0f, 0.0f);
    ui_begin_frame(600, 400);
    ui_dock_render(&dock, "test_dock", titles, 0, 0);
    ui_end_frame();
    expect_to_be_true(dock.nodes[dock.root].ratio > before_ratio);
    test_ui_end();
    return true;
}
//END Interaction

// A button with a tooltip, in a panel at an offset with a scrolled, clipping area inside.
static const UI_BOX* build_tooltip_panel(Vector2 pointer, const char* text) {
    TEST_POINTER input = {.pointer = pointer, .pointer_present = true};
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_FLOATING);
    panel->layout.axis = UI_AXIS_Y;
    panel->layout.float_offset = pointer.x > 400.0f ? (Vector2){{{600.0f, 500.0f}}} : (Vector2){{{100.0f, 80.0f}}};
    UI_BOX* area = ui_box_begin("area", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    area->layout.axis = UI_AXIS_Y;
    area->size[UI_AXIS_X] = UI_FIXED(200);
    area->size[UI_AXIS_Y] = UI_FIXED(60);
    area->scroll[UI_AXIS_Y] = 20.0f;
    UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE);
    button->size[UI_AXIS_X] = UI_FIXED(200);
    button->size[UI_AXIS_Y] = UI_FIXED(200);
    ui_tooltip(text);
    expect_to_be_true(ui_last_box() == button);
    ui_box_end();
    ui_box_end();
    // Made after the tooltip, but still drawn below it.
    UI_BOX* later = ui_box_begin("later", UI_BOX_FLAG_FLOATING);
    later->layout.float_offset = (Vector2){{{0.0f, 590.0f}}};
    ui_box_end();
    ui_end_frame();

    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &g_test_context.boxes[items[i].box];
        if (!(box->flags & UI_BOX_FLAG_OVERLAY)) continue;
        expect_should_be(count - 2, i);  // last, with only its text after it
        expect_float_to_be(800.0f, items[i].clip.w);  // not clipped by the scroll area
        return box;
    }
    return 0;
}

u8 ui_tooltip_placement() {
    test_ui_begin(0);
    Vector2 pointer = {{{150.0f, 100.0f}}};
    expect_to_be_true(build_tooltip_panel(pointer, "tip") == 0);  // nothing laid out yet
    const UI_BOX* tip = build_tooltip_panel(pointer, "tip");
    expect_to_be_true(tip != 0);
    expect_float_to_be(162.0f, tip->rect.x);
    expect_float_to_be(116.0f, tip->rect.y);

    // Near the bottom-right corner, with text that wraps: inside the window, clear of the
    // pointer, and still hovered on the next frames.
    pointer = (Vector2){{{780.0f, 550.0f}}};
    const char* text = "a long tooltip text that needs more than one line to fit";
    build_tooltip_panel(pointer, text);
    for (u32 i = 0; i < 3; ++i) {
        tip = build_tooltip_panel(pointer, text);
        expect_to_be_true(tip != 0);
        const UI_BOX* tip_text = &g_test_context.boxes[tip->first_child];
        expect_float_to_be(320.0f, tip->rect.w);
        expect_to_be_true(tip_text->rect.w <= tip->rect.w);
        expect_to_be_true(tip->rect.h > MOCK_LINE_HEIGHT * 2.0f);
        expect_float_to_be(480.0f, tip->rect.x);
        expect_float_to_be(546.0f, (tip->rect.y + tip->rect.h));
    }
    test_ui_end();
    return true;
}

// A label isn't clickable, but its tooltip is shown, instead of that of the button it is in. Items in a menu have theirs, too.
static const char* tooltip_of(Vector2 pointer) {
    TEST_POINTER input = {.pointer = pointer, .pointer_present = true};
    for (u32 frame = 0; frame < 2; ++frame) {
        test_pointer_set(&input);
        ui_begin_frame(800, 600);
        UI_BOX* row = ui_box_begin("row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FLOATING);
        row->layout.padding = UI_EDGES_ALL(20.0f);
        ui_tooltip("row");
        ui_label("a label");
        ui_tooltip("label");
        ui_box_end();
        const UI_ID menu = ui_id_from_label("menu");
        if (!ui_popup_is_open(menu)) ui_popup_open(menu);
        if (ui_menu_begin("menu", (Vector2){{{300.0f, 300.0f}}})) {
            ui_menu_item("item");
            ui_tooltip("item");
            ui_menu_end();
        }
        ui_end_frame();
    }
    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &g_test_context.boxes[items[i].box];
        if (box->flags & UI_BOX_FLAG_OVERLAY) return g_test_context.boxes[box->first_child].text;
    }
    return "";
}

u8 ui_tooltip_of_labels_and_menus() {
    test_ui_begin(0);
    tooltip_of((Vector2){{{700.0f, 500.0f}}});
    expect_to_be_true(strings_equal(tooltip_of((Vector2){{{700.0f, 500.0f}}}), ""));
    expect_to_be_true(strings_equal(tooltip_of((Vector2){{{25.0f, 25.0f}}}), "label"));
    expect_to_be_true(strings_equal(tooltip_of((Vector2){{{5.0f, 5.0f}}}), "row"));
    expect_to_be_true(strings_equal(tooltip_of((Vector2){{{310.0f, 312.0f}}}), "item"));
    test_ui_end();
    return true;
}

// A button that is pressed knows no tooltip until the pointer comes back: a menu may be where it would be.
static b8 tip_is_shown(Vector2 pointer, b8 down) {
    TEST_POINTER input = {.pointer = pointer, .pointer_present = true, .pointer_down = down};
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    ui_button("press");
    ui_tooltip("what it does");
    ui_end_frame();
    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) if (g_test_context.boxes[items[i].box].flags & UI_BOX_FLAG_OVERLAY) return true;
    return false;
}

u8 ui_tooltip_after_press() {
    const Vector2 on = {{{10.0f, 10.0f}}}, off = {{{700.0f, 500.0f}}};
    test_ui_begin(0);
    tip_is_shown(on, false);
    expect_to_be_true(tip_is_shown(on, false));
    expect_to_be_false(tip_is_shown(on, true));
    expect_to_be_false(tip_is_shown(on, false));
    expect_to_be_false(tip_is_shown(on, false));
    tip_is_shown(off, false);
    expect_to_be_true(tip_is_shown(on, false));
    test_ui_end();
    return true;
}

static void two_inputs_frame(char texts[2][16]) {
    ui_begin_frame(800, 600);
    ui_text_input("first", texts[0], sizeof(texts[0]));
    ui_text_input("second", texts[1], sizeof(texts[1]));
    ui_end_frame();
}

// A slow frame gets all of this at once: "10", Tab, "25", Tab back, "3".
u8 ui_text_and_tab_in_one_frame() {
    char texts[2][16] = {0};
    test_ui_begin(0);
    two_inputs_frame(texts);
    ui_event_key(UI_KEY_TAB, 0);
    two_inputs_frame(texts);
    ui_event_char('1');
    ui_event_char('0');
    ui_event_key(UI_KEY_TAB, 0);
    ui_event_paste("25", 2);
    ui_event_key(UI_KEY_TAB, UI_MODIFIER_SHIFT);
    ui_event_char('3');
    two_inputs_frame(texts);
    expect_to_be_true(strcmp("10", texts[0]) == 0);
    expect_to_be_true(strcmp("", texts[1]) == 0);
    expect_float_to_be(0.0f, ui_next_frame_delay());
    two_inputs_frame(texts);
    expect_to_be_true(strcmp("25", texts[1]) == 0);
    two_inputs_frame(texts);
    expect_to_be_true(strlen(texts[0]) == 3);
    expect_to_be_true(strcmp("25", texts[1]) == 0);
    test_ui_end();
    return true;
}

// A dropdown at the bottom of a scroll area, in a panel at the given height.
static i32 g_dropdown_selected;
static UI_ID g_dropdown_id;
static const UI_BOX* build_dropdown_panel(Vector2 pointer, b8 down, f32 panel_y, b8 with_dropdown) {
    static const char* const items[3] = {"one", "two", "three"};
    TEST_POINTER input = {.pointer = pointer, .pointer_present = true, .pointer_down = down, .delta_time = 0.016f};
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_FLOATING);
    panel->layout.axis = UI_AXIS_Y;
    panel->layout.float_offset = (Vector2){{{100.0f, panel_y}}};
    UI_BOX* area = ui_box_begin("area", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    area->layout.axis = UI_AXIS_Y;
    area->size[UI_AXIS_X] = UI_FIXED(200);
    area->size[UI_AXIS_Y] = UI_FIXED(100);
    if (with_dropdown) {
        g_dropdown_id = ui_id_from_label("dropdown");
        ui_dropdown("dropdown", &g_dropdown_selected, items, 3);
    }
    ui_box_end();
    ui_box_end();
    // A window made later still goes below the popup.
    UI_BOX* window = ui_box_begin("window", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE);
    window->layout.float_offset = (Vector2){{{100.0f, panel_y + 60.0f}}};
    window->size[UI_AXIS_X] = UI_FIXED(300);
    window->size[UI_AXIS_Y] = UI_FIXED(60);
    ui_box_end();
    ui_end_frame();

    u32 count = 0;
    const UI_DRAW_ITEM* items_drawn = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &g_test_context.boxes[items_drawn[i].box];
        if (!(box->flags & UI_BOX_FLAG_POPUP)) continue;
        expect_float_to_be(800.0f, items_drawn[i].clip.w);
        expect_float_to_be(600.0f, items_drawn[i].clip.h);
        return box;
    }
    return 0;
}

static const UI_BOX* open_dropdown(f32 panel_y) {
    Vector2 on_trigger = {{{150.0f, panel_y + 10.0f}}};
    build_dropdown_panel(on_trigger, false, panel_y, true);
    build_dropdown_panel(on_trigger, true, panel_y, true);
    return build_dropdown_panel(on_trigger, false, panel_y, true);
}

u8 ui_popup_layer() {
    test_ui_begin(0);
    g_dropdown_selected = 0;

    // Opens below the trigger, past the end of the scroll area.
    const UI_BOX* menu = open_dropdown(50.0f);
    expect_to_be_true(menu != 0);
    expect_to_be_true(ui_wants_keyboard());
    const UI_BOX* owner = &g_test_context.boxes[menu->parent];
    expect_float_to_be((owner->rect.y + owner->rect.h + 2.0f), menu->rect.y);
    expect_to_be_true(menu->rect.y + menu->rect.h > 150.0f);

    // The last item is outside the scroll area and over the window, and takes the click.
    const UI_BOX* last = &g_test_context.boxes[menu->last_child];
    Vector2 on_last = {{{last->rect.x + 5.0f, last->rect.y + last->rect.h * 0.5f}}};
    expect_to_be_true(on_last.y > 110.0f);
    build_dropdown_panel(on_last, true, 50.0f, true);
    build_dropdown_panel(on_last, false, 50.0f, true);
    expect_should_be(2, g_dropdown_selected);
    expect_to_be_false(ui_popup_is_open(g_dropdown_id));

    // Near the bottom of the window it opens upwards.
    menu = open_dropdown(560.0f);
    expect_to_be_true(menu != 0);
    owner = &g_test_context.boxes[menu->parent];
    expect_float_to_be((owner->rect.y - 2.0f), (menu->rect.y + menu->rect.h));

    // Escape closes it, although nothing has focus.
    ui_event_key(UI_KEY_ESCAPE, 0);
    build_dropdown_panel((Vector2){{{0.0f, 0.0f}}}, false, 560.0f, true);
    expect_to_be_false(ui_popup_is_open(g_dropdown_id));
    expect_to_be_false(ui_wants_keyboard());

    // A press elsewhere closes it.
    open_dropdown(50.0f);
    expect_to_be_true(ui_popup_is_open(g_dropdown_id));
    build_dropdown_panel((Vector2){{{700.0f, 500.0f}}}, true, 50.0f, true);
    expect_to_be_false(ui_popup_is_open(g_dropdown_id));
    build_dropdown_panel((Vector2){{{700.0f, 500.0f}}}, false, 50.0f, true);

    // So does no longer building it.
    open_dropdown(50.0f);
    expect_to_be_true(ui_popup_is_open(g_dropdown_id));
    build_dropdown_panel((Vector2){{{0.0f, 0.0f}}}, false, 50.0f, false);
    expect_to_be_false(ui_popup_is_open(g_dropdown_id));
    test_ui_end();
    return true;
}

static const UI_BOX* build_menu_panel(Vector2 anchor, b8 open) {
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_FLOATING);
    panel->layout.float_offset = (Vector2){{{100.0f, 80.0f}}};
    if (open) ui_popup_open(ui_id_from_label("menu"));
    if (ui_menu_begin("menu", anchor)) {
        ui_menu_item("copy");
        ui_menu_item("paste");
        ui_menu_end();
    }
    ui_box_end();
    ui_end_frame();
    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &g_test_context.boxes[items[i].box];
        if (box->flags & UI_BOX_FLAG_POPUP) return box;
    }
    return 0;
}

u8 ui_menu_placement() {
    test_ui_begin(0);
    // In window coordinates, although it is made inside a panel.
    const UI_BOX* menu = build_menu_panel((Vector2){{{300.0f, 200.0f}}}, true);
    expect_to_be_true(menu != 0);
    expect_float_to_be(300.0f, menu->rect.x);
    expect_float_to_be(200.0f, menu->rect.y);
    // Moved to stay inside the window.
    menu = build_menu_panel((Vector2){{{790.0f, 595.0f}}}, false);
    expect_to_be_true(menu != 0);
    expect_float_to_be(800.0f, (menu->rect.x + menu->rect.w));
    expect_float_to_be(600.0f, (menu->rect.y + menu->rect.h));
    test_ui_end();
    return true;
}

// The pointer goes through an overlay to the button under it.
u8 ui_overlay_ignores_pointer() {
    test_ui_begin(0);
    TEST_POINTER input = {.pointer = (Vector2){{{50.0f, 20.0f}}}, .pointer_present = true};
    b8 hovered = false;
    for (u32 i = 0; i < 2; ++i) {
        test_pointer_set(&input);
        ui_begin_frame(800, 600);
        UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE);
        button->size[UI_AXIS_X] = UI_FIXED(100);
        button->size[UI_AXIS_Y] = UI_FIXED(40);
        hovered = ui_box_signal(button).hovered;
        UI_BOX* overlay = ui_overlay_begin("overlay");
        overlay->size[UI_AXIS_X] = UI_FIXED(300);
        overlay->size[UI_AXIS_Y] = UI_FIXED(300);
        overlay->style.background.a = 1.0f;
        ui_overlay_end();
        ui_end_frame();
    }
    expect_to_be_true(hovered);
    expect_to_be_false(ui_contains_point((Vector2){{{200.0f, 200.0f}}}));
    test_ui_end();
    return true;
}

// A popup over a scroll area, and a modal the app stops building.
u8 ui_popup_input() {
    test_ui_begin(0);
    UI_ID area_id = UI_ID_NONE, menu_id = UI_ID_NONE, behind_id = UI_ID_NONE;
    for (u32 frame = 0; frame < 2; ++frame) {
        TEST_POINTER input = {.pointer = (Vector2){{{60.0f, 60.0f}}}, .pointer_present = true, .delta_time = 0.016f};
        if (frame == 1) input.scroll.y = -1.0f;
        test_pointer_set(&input);
        ui_begin_frame(800, 600);
        UI_BOX* area = ui_box_begin("area", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
        area_id = area->id;
        area->layout.axis = UI_AXIS_Y;
        area->size[UI_AXIS_X] = UI_FIXED(300);
        area->size[UI_AXIS_Y] = UI_FIXED(200);
        UI_BOX* tall = ui_box_make("tall", 0);
        tall->size[UI_AXIS_X] = UI_FIXED(100);
        tall->size[UI_AXIS_Y] = UI_FIXED(1000);
        if (frame == 0) ui_popup_open(ui_id_from_label("menu"));
        if (ui_menu_begin("menu", (Vector2){{{50.0f, 50.0f}}})) {
            menu_id = ui_id_from_label("menu");
            ui_menu_item("copy");
            ui_menu_end();
        }
        ui_box_end();
        ui_end_frame();
    }
    // The pointer is over the menu: the wheel leaves the area behind it alone.
    expect_to_be_true(menu_id != UI_ID_NONE);
    expect_float_to_be(0.0f, ui_box_from_id(area_id)->scroll[UI_AXIS_Y]);
    ui_popup_close();

    // The app closes a modal by not building it: the button behind it works again.
    b8 open = true, hovered = false;
    for (u32 frame = 0; frame < 5; ++frame) {
        TEST_POINTER input = {.pointer = (Vector2){{{20.0f, 20.0f}}}, .pointer_present = true, .delta_time = 0.016f};
        test_pointer_set(&input);
        ui_begin_frame(800, 600);
        UI_BOX* button = ui_box_make("behind", UI_BOX_FLAG_CLICKABLE);
        behind_id = button->id;
        button->size[UI_AXIS_X] = UI_FIXED(100);
        button->size[UI_AXIS_Y] = UI_FIXED(40);
        hovered = ui_box_signal(button).hovered;
        if (open && ui_modal_begin("modal", &open)) {
            ui_label("sure?");
            ui_modal_end();
        }
        ui_end_frame();
        if (frame == 2) {
            expect_to_be_false(hovered);
            open = false;
        }
    }
    expect_to_be_true(hovered);
    expect_to_be_true(ui_box_from_id(behind_id) != 0);
    expect_to_be_true(ui_popup_top() == UI_ID_NONE);
    test_ui_end();
    return true;
}

// A frame with a dropdown of 30 items in a 200 px high window. Returns the focused box, or 0.
static i32 g_long_selected;
static const UI_BOX* long_dropdown_frame(E_UI_KEY key) {
    static const char* items[30];
    for (u32 i = 0; i < 30; ++i) items[i] = "item";
    if (key != UI_KEY_NONE) ui_event_key(key, 0);
    TEST_POINTER input = {.delta_time = 0.016f};
    test_pointer_set(&input);
    ui_begin_frame(400, 200);
    ui_dropdown("dropdown", &g_long_selected, items, 30);
    ui_end_frame();
    return ui_box_from_id(ui_focus_get());
}

static b8 shows_inside_parent(const UI_BOX* box) {
    const UI_BOX* parent = &g_test_context.boxes[box->parent];
    return box->rect.y >= parent->rect.y - 0.01f && box->rect.y + box->rect.h <= parent->rect.y + parent->rect.h + 0.01f;
}

u8 ui_popup_arrow_keys() {
    test_ui_begin(0);
    g_long_selected = 20;
    long_dropdown_frame(UI_KEY_NONE);
    const UI_BOX* trigger = long_dropdown_frame(UI_KEY_TAB);
    expect_to_be_true(trigger != 0);
    UI_ID trigger_id = trigger->id;

    // Opens on the selected item, scrolled to it in the same frame.
    const UI_BOX* item = long_dropdown_frame(UI_KEY_ENTER);
    expect_to_be_true(item != 0);
    UI_ID opened_on = item->id;
    expect_to_be_true(opened_on != trigger_id);
    expect_to_be_true(shows_inside_parent(item));
    expect_to_be_true(g_test_context.boxes[item->parent].scroll[UI_AXIS_Y] > 0.0f);

    item = long_dropdown_frame(UI_KEY_DOWN);
    expect_to_be_true(item->id != opened_on);
    item = long_dropdown_frame(UI_KEY_UP);
    expect_to_be_true(item->id == opened_on);
    // End, then Down wraps to the first. Both are scrolled to.
    item = long_dropdown_frame(UI_KEY_END);
    expect_to_be_true(shows_inside_parent(item));
    expect_should_be(UI_INDEX_NONE, item->next_sibling);
    item = long_dropdown_frame(UI_KEY_DOWN);
    expect_to_be_true(shows_inside_parent(item));
    expect_to_be_true(&g_test_context.boxes[g_test_context.boxes[item->parent].first_child] == item);

    // Enter picks it and gives focus back to the button.
    long_dropdown_frame(UI_KEY_DOWN);
    item = long_dropdown_frame(UI_KEY_ENTER);
    expect_should_be(1, g_long_selected);
    expect_to_be_true(ui_popup_top() == UI_ID_NONE);
    expect_to_be_true(ui_focus_get() == trigger_id);
    // So does Escape.
    long_dropdown_frame(UI_KEY_ENTER);
    expect_to_be_true(ui_focus_get() != trigger_id);
    long_dropdown_frame(UI_KEY_ESCAPE);
    expect_to_be_true(ui_popup_top() == UI_ID_NONE);
    expect_to_be_true(ui_focus_get() == trigger_id);

    // Opened with nothing focused, the arrows still go to the popup.
    ui_focus_set(UI_ID_NONE);
    ui_popup_open(ui_box_from_id(trigger_id) ? g_test_context.boxes[ui_box_from_id(trigger_id)->parent].id : UI_ID_NONE);
    long_dropdown_frame(UI_KEY_NONE);
    item = long_dropdown_frame(UI_KEY_DOWN);
    expect_to_be_true(item != 0);
    expect_to_be_true(item->id != trigger_id);
    test_ui_end();
    return true;
}

// Tab to a button far down a scroll area inside another one.
u8 ui_focus_scrolls_into_view() {
    test_ui_begin(0);
    for (u32 frame = 0; frame < 3; ++frame) {
        if (frame == 1) ui_event_key(UI_KEY_TAB, 0);
        ui_begin_frame(400, 300);
        for (u32 depth = 0; depth < 2; ++depth) {
            UI_BOX* area = ui_box_begin(depth ? "inner" : "outer", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
            area->layout.axis = UI_AXIS_Y;
            area->size[UI_AXIS_X] = UI_FIXED(200);
            area->size[UI_AXIS_Y] = UI_FIXED(depth ? 150 : 100);
            if (depth == 0) ui_box_make("space", 0)->size[UI_AXIS_Y] = UI_FIXED(300);
        }
        ui_box_make("tall", 0)->size[UI_AXIS_Y] = UI_FIXED(500);
        UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        button->size[UI_AXIS_X] = UI_FIXED(50);
        button->size[UI_AXIS_Y] = UI_FIXED(20);
        ui_box_end();
        ui_box_end();
        ui_end_frame();
        const UI_BOX* outer = &g_test_context.boxes[g_test_context.boxes[button->parent].parent];
        if (frame == 0) {
            expect_float_to_be(0.0f, outer->scroll[UI_AXIS_Y]);
        } else {
            // Shown in the inner area, and that part of it in the outer one, in the same frame.
            expect_to_be_true(ui_focus_get() == button->id);
            expect_to_be_true(shows_inside_parent(button));
            expect_to_be_true(button->rect.y >= outer->rect.y);
            expect_to_be_true(button->rect.y + button->rect.h <= outer->rect.y + outer->rect.h);
        }
    }
    test_ui_end();
    return true;
}

static f32 delay_frame(Vector2 pointer, f32 delta_time, b8 input_box) {
    static char text[16] = "abc";
    TEST_POINTER input = {.pointer = pointer, .pointer_present = true, .delta_time = delta_time};
    test_pointer_set(&input);
    ui_begin_frame(400, 300);
    if (input_box) {
        ui_text_input("input", text, sizeof(text));
        ui_focus_set(ui_id_from_label("input"));
    } else {
        ui_button("button");
    }
    ui_end_frame();
    return ui_next_frame_delay();
}

u8 ui_frame_delay() {
    test_ui_begin(0);
    Vector2 on = {{{5.0f, 5.0f}}}, off = {{{390.0f, 290.0f}}};
    expect_to_be_true(delay_frame(off, 0.016f, false) >= UI_FRAME_DELAY_NONE);
    // A hover transition runs, also after a long pause, and ends.
    expect_float_to_be(0.0f, delay_frame(on, 10.0f, false));
    u32 frames = 0;
    while (delay_frame(on, 0.016f, false) == 0.0f && frames < 100) frames++;
    expect_to_be_true(frames > 3);
    expect_to_be_true(frames < 60);
    expect_to_be_true(ui_next_frame_delay() >= UI_FRAME_DELAY_NONE);

    // A focused text input needs a frame for each blink of its caret.
    f32 delay = 0.0f;
    for (u32 i = 0; i < 60; ++i) delay = delay_frame(off, 0.016f, true);
    expect_to_be_true(delay > 0.0f);
    expect_to_be_true(delay <= UI_CARET_BLINK_PERIOD * 0.5f);
    test_ui_end();
    return true;
}

// A panel at 0..200 that takes files, with a button at 0..100, 0..40 that takes them itself, a disabled one below it,
// and a floating box in front at 150..200, 0..40 that doesn't.
static u32 g_panel_files, g_button_files, g_disabled_files;
static UI_FILES g_files_got;
static u32 g_files_quads;
static b8 g_files_wanted;

static void files_frame(b8 is_over, b8 is_dropped, f32 x, f32 y, b8 has_popup) {
    static const char* const paths[] = {"/home/me/a b.png", "/home/me/صورة.png"};
    UI_INPUT input = {.delta_time = 0.016f};
    input.files = (UI_FILES){.is_over = is_over, .is_dropped = is_dropped, .position = {{{x, y}}}, .paths = is_dropped ? paths : 0, .count = is_dropped ? 2 : 0};
    ui_input_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", UI_BOX_FLAG_CLIP);  // it shows nothing itself
    panel->layout.axis = UI_AXIS_Y;
    panel->size[UI_AXIS_X] = panel->size[UI_AXIS_Y] = UI_FIXED(200);
    UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE);
    button->size[UI_AXIS_X] = UI_FIXED(100);
    button->size[UI_AXIS_Y] = UI_FIXED(40);
    UI_BOX* disabled = ui_box_make("disabled", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DISABLED);
    disabled->size[UI_AXIS_X] = UI_FIXED(100);
    disabled->size[UI_AXIS_Y] = UI_FIXED(40);
    UI_BOX* front = ui_box_make("front", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | (has_popup ? UI_BOX_FLAG_POPUP : 0));
    front->layout.float_offset = (Vector2){{{150.0f, 0.0f}}};
    front->size[UI_AXIS_X] = UI_FIXED(50);
    front->size[UI_AXIS_Y] = UI_FIXED(40);
    ui_box_end();
    UI_FILES files;
    g_files_got = (UI_FILES){0};
    g_button_files = ui_file_target(button, &files);
    if (g_button_files) g_files_got = files;
    g_disabled_files = ui_file_target(disabled, 0);
    g_panel_files = ui_file_target(panel, &files);
    if (g_panel_files) g_files_got = files;
    g_files_wanted = ui_wants_files();
    ui_end_frame();
    UI_DRAW_LIST list = {0};
    ui_draw_list_create(64, &list);
    const UI_DRAW_CONFIG config = {.viewport_width = 800, .viewport_height = 600, .scale = 1.0f};
    ui_draw_build(&g_test_context, &config, &list);
    g_files_quads = list.quad_count;
    ui_draw_list_destroy(&list);
}

u8 ui_file_targets() {
    test_ui_begin(0);
    files_frame(false, false, 0, 0, false);
    const u32 quads = g_files_quads;
    expect_should_be(0, (g_button_files | g_panel_files));
    expect_to_be_false(g_files_wanted);
    // The innermost one, with one more quad for the highlight.
    files_frame(true, false, 50, 20, false);
    expect_should_be(UI_FILES_OVER, g_button_files);
    expect_should_be(0, g_panel_files);
    expect_should_be((quads + 1), g_files_quads);
    expect_to_be_true(g_files_wanted);
    expect_should_be(0, g_files_got.count);  // nobody knows them yet
    // Where the panel shows nothing, over a disabled target, and over a widget in it that takes none.
    files_frame(true, false, 50, 150, false);
    expect_should_be(UI_FILES_OVER, g_panel_files);
    files_frame(true, false, 50, 60, false);
    expect_should_be(0, g_disabled_files);
    expect_should_be(UI_FILES_OVER, g_panel_files);
    files_frame(true, false, 170, 20, true);
    expect_should_be(UI_FILES_OVER, g_panel_files);
    // Now it was a popup: what is behind it isn't meant.
    files_frame(true, false, 170, 20, true);
    expect_should_be(0, g_panel_files);
    expect_to_be_false(g_files_wanted);
    // Next to it.
    files_frame(true, false, 300, 20, false);
    expect_should_be(0, (g_button_files | g_panel_files));
    expect_should_be(quads, g_files_quads);
    // Dropped: the names, in one frame, and no highlight.
    files_frame(false, true, 50, 20, false);
    expect_should_be(UI_FILES_DROPPED, g_button_files);
    expect_should_be(2, g_files_got.count);
    expect_to_be_true(strcmp(g_files_got.paths[1], "/home/me/صورة.png") == 0);
    expect_to_be_true(g_files_wanted);
    expect_should_be(quads, g_files_quads);
    files_frame(false, false, 50, 20, false);
    expect_should_be(0, g_button_files);
    expect_to_be_false(g_files_wanted);
    test_ui_end();
    return true;
}

u8 ui_drag_preview_follows_pointer() {
    test_ui_begin(0);
    static const f32 xs[4] = {20.0f, 20.0f, 200.0f, 200.0f};
    for (u32 frame = 0; frame < 4; ++frame) {
        TEST_POINTER input = {.pointer = (Vector2){{{xs[frame], 20.0f}}}, .pointer_present = true, .pointer_down = frame == 1 || frame == 2};
        test_pointer_set(&input);
        ui_begin_frame(800, 600);
        UI_BOX* source = ui_box_make("source", UI_BOX_FLAG_CLICKABLE);
        source->size[UI_AXIS_X] = UI_FIXED(100);
        source->size[UI_AXIS_Y] = UI_FIXED(40);
        ui_drag_source(source, 1, 2, "Layer 2");
        ui_drag_preview();
        ui_end_frame();
        u32 count = 0;
        const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
        const UI_BOX* preview = 0;
        for (u32 i = 0; i < count; ++i) {
            if (g_test_context.boxes[items[i].box].flags & UI_BOX_FLAG_OVERLAY) preview = &g_test_context.boxes[items[i].box];
        }
        // Only while dragging: not on the press, nor after the release.
        expect_should_be((frame == 2), (preview != 0));
        if (preview) {
            expect_float_to_be(212.0f, preview->rect.x);
            expect_float_to_be(36.0f, preview->rect.y);
        }
    }
    test_ui_end();
    return true;
}

// Press and drag a button, lose the window's focus, release over it: no click and no drop.
u8 ui_pointer_cancelled() {
    for (u32 cancel = 0; cancel < 2; ++cancel) {
        test_ui_begin(0);
        b8 clicked = false, dropped = false;
        for (u32 frame = 0; frame < 5; ++frame) {
            if (cancel && frame == 3) ui_pointer_cancel();
            TEST_POINTER input = {.pointer = (Vector2){{{frame < 2 ? 20.0f : 40.0f, 20.0f}}}, .pointer_present = true, .pointer_down = frame == 1 || frame == 2};
            test_pointer_set(&input);
            ui_begin_frame(800, 600);
            UI_BOX* box = ui_box_make("box", UI_BOX_FLAG_CLICKABLE);
            box->size[UI_AXIS_X] = UI_FIXED(100);
            box->size[UI_AXIS_Y] = UI_FIXED(40);
            ui_drag_source(box, 1, 2, 0);
            if (frame == 2) expect_to_be_true(ui_drag_active() != 0);
            u64 id = 0;
            dropped |= ui_drop_target(box, 1, &id);
            clicked |= ui_box_signal(box).clicked;
            ui_end_frame();
        }
        expect_should_be(!cancel, clicked);
        expect_should_be(!cancel, dropped);
        expect_to_be_true(ui_drag_active() == 0);
        test_ui_end();
    }
    return true;
}

// A panel with a context menu, holding a button, at (0, 0, 200, 100) and (0, 0, 100, 40).
static UI_SIGNAL g_click_signal;
static b8 g_menu_open;
static UI_RECT g_menu_rect;
static void click_frame(TEST_POINTER input) {
    test_pointer_set(&input);
    ui_begin_frame(800, 600);
    UI_BOX* panel = ui_box_begin("panel", 0);
    panel->layout.axis = UI_AXIS_Y;
    panel->size[UI_AXIS_X] = UI_FIXED(200);
    panel->size[UI_AXIS_Y] = UI_FIXED(100);
    UI_BOX* button = ui_box_make("button", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    button->role = UI_ROLE_BUTTON;
    button->size[UI_AXIS_X] = UI_FIXED(100);
    button->size[UI_AXIS_Y] = UI_FIXED(40);
    g_click_signal = ui_box_signal(button);
    ui_box_end();
    g_menu_open = ui_context_menu_begin("menu", panel);
    if (g_menu_open) {
        ui_menu_item("one");
        ui_menu_item("two");
        ui_menu_end();
    }
    ui_end_frame();
    const UI_BOX* menu = ui_box_from_id(ui_popup_top());
    if (menu) g_menu_rect = menu->rect;
}

static TEST_POINTER pointer_at(f32 x, f32 y) {
    return (TEST_POINTER){.pointer = (Vector2){{{x, y}}}, .pointer_present = true, .delta_time = 0.016f};
}

static void click_at(f32 x, f32 y, f32 pause) {
    TEST_POINTER input = pointer_at(x, y);
    input.delta_time = pause;
    input.pointer_down = true;
    click_frame(input);
    click_frame(pointer_at(x, y));
}

u8 ui_double_right_middle_click() {
    test_ui_begin(0);
    click_frame(pointer_at(20, 20));
    click_at(20, 20, 0.016f);
    expect_to_be_true(g_click_signal.clicked);
    expect_to_be_false(g_click_signal.double_clicked);
    click_at(22, 20, 0.1f);
    expect_to_be_true(g_click_signal.clicked);
    expect_to_be_true(g_click_signal.double_clicked);
    click_at(20, 20, 0.1f);  // a third click isn't another double click
    expect_to_be_false(g_click_signal.double_clicked);
    click_at(20, 20, 1.0f);  // too late
    expect_to_be_false(g_click_signal.double_clicked);
    click_at(60, 20, 0.1f);  // too far
    expect_to_be_true(g_click_signal.clicked);
    expect_to_be_false(g_click_signal.double_clicked);

    TEST_POINTER input = pointer_at(20, 20);
    input.middle_down = true;
    click_frame(input);
    expect_to_be_false(g_click_signal.middle_clicked);
    click_frame(pointer_at(20, 20));
    expect_to_be_true(g_click_signal.middle_clicked);
    expect_to_be_false(g_click_signal.clicked);
    expect_to_be_false(g_menu_open);
    test_ui_end();
    return true;
}

u8 ui_context_menu_opens() {
    test_ui_begin(0);
    click_frame(pointer_at(20, 20));
    // Right click on a button in the panel: its signal, and the panel's menu at the pointer.
    TEST_POINTER right = pointer_at(20, 20);
    right.right_down = true;
    click_frame(right);
    expect_to_be_false(g_menu_open);
    click_frame(pointer_at(20, 20));
    expect_to_be_true(g_click_signal.right_clicked);
    expect_to_be_true(g_menu_open);
    expect_float_to_be(20.0f, g_menu_rect.x);
    expect_float_to_be(20.0f, g_menu_rect.y);
    // It stays where it is when the pointer moves, and opens elsewhere on another right click.
    click_frame(pointer_at(150, 90));
    expect_float_to_be(20.0f, g_menu_rect.x);
    right = pointer_at(190, 10);
    right.right_down = true;
    click_frame(right);
    expect_to_be_false(g_menu_open);
    click_frame(pointer_at(190, 10));
    expect_to_be_true(g_menu_open);
    expect_float_to_be(190.0f, g_menu_rect.x);
    // Outside the panel there is none, and the press closes the open one.
    right = pointer_at(600, 500);
    right.right_down = true;
    click_frame(right);
    click_frame(pointer_at(600, 500));
    expect_to_be_false(g_menu_open);

    // The Menu key, with focus in the panel: below the focused button.
    ui_event_key(UI_KEY_TAB, 0);
    click_frame(pointer_at(600, 500));
    ui_event_key(UI_KEY_MENU, 0);
    click_frame(pointer_at(600, 500));
    expect_to_be_true(g_menu_open);
    expect_float_to_be(0.0f, g_menu_rect.x);
    expect_float_to_be(40.0f, g_menu_rect.y);
    ui_event_key(UI_KEY_DOWN, 0);
    click_frame(pointer_at(600, 500));
    ui_event_key(UI_KEY_ENTER, 0);
    click_frame(pointer_at(600, 500));
    click_frame(pointer_at(600, 500));
    expect_to_be_false(g_menu_open);
    test_ui_end();
    return true;
}

u8 ui_long_press() {
    test_ui_begin(0);
    click_frame(pointer_at(20, 20));
    // A mouse held down doesn't do it.
    TEST_POINTER hold = pointer_at(20, 20);
    hold.pointer_down = true;
    for (u32 i = 0; i < 60; ++i) click_frame(hold);
    expect_to_be_false(g_menu_open);
    click_frame(pointer_at(20, 20));
    expect_to_be_true(g_click_signal.clicked);

    // A hand in XR or a finger does, once, and lifting it is not a click.
    for (u32 finger = 0; finger < 2; ++finger) {
        hold.pointer_is_hand = !finger;
        hold.pointer_is_touch = finger;
        u32 opened_at = 0, presses = 0;
        for (u32 i = 1; i < 60; ++i) {
            click_frame(hold);
            if (i == 5) expect_to_be_true(ui_next_frame_delay() < 0.5f);
            presses += g_click_signal.long_pressed;
            if (g_menu_open && !opened_at) opened_at = i;
        }
        expect_should_be(1, presses);
        expect_to_be_true(opened_at > 25);
        expect_to_be_true(opened_at < 40);
        click_frame(pointer_at(20, 20));
        expect_to_be_false(g_click_signal.clicked);
        expect_to_be_true(g_menu_open);
        ui_popup_close();
        click_frame(pointer_at(20, 20));
    }

    // Not when the finger moves.
    for (u32 i = 0; i < 60; ++i) {
        hold.pointer.x = 20.0f + (f32)i;
        click_frame(hold);
        expect_to_be_false(g_menu_open);
    }
    test_ui_end();
    return true;
}

u8 ui_cursor_shapes() {
    test_ui_begin(0);
    static char text[16] = "abc";
    static const struct { f32 y; E_UI_CURSOR cursor; } cases[] = {
        {10.0f, UI_CURSOR_HAND}, {50.0f, UI_CURSOR_TEXT}, {90.0f, UI_CURSOR_RESIZE_HORIZONTAL}, {130.0f, UI_CURSOR_ARROW}, {500.0f, UI_CURSOR_DEFAULT},
    };
    for (u32 i = 0; i < 5; ++i) {
        for (u32 frame = 0; frame < 2; ++frame) {
            TEST_POINTER input = pointer_at(10.0f, cases[i].y);
            test_pointer_set(&input);
            ui_begin_frame(800, 600);
            for (u32 row = 0; row < 4; ++row) {
                UI_BOX* holder = ui_box_begin(row == 0 ? "a" : row == 1 ? "b" : row == 2 ? "c" : "d", 0);
                holder->style.background.a = 1.0f;
                holder->size[UI_AXIS_X] = UI_FIXED(200);
                holder->size[UI_AXIS_Y] = UI_FIXED(40);
                if (row == 0) ui_button("button");
                if (row == 1) ui_text_input("input", text, sizeof(text));
                if (row == 2) holder->style.cursor = UI_CURSOR_RESIZE_HORIZONTAL;
                ui_box_end();
            }
            ui_end_frame();
        }
        expect_should_be(cases[i].cursor, ui_cursor_get());
    }
    test_ui_end();
    return true;
}

static Vector2 graph_places[3];
static b8 graph_selected[3];

static E_UI_GRAPH_KEY graph_keys_frame(UI_GRAPH_STATE* graph, f32 x, f32 y, b8 is_down, u32* clicked) {
    test_pointer_set(&(TEST_POINTER){.pointer = {{{x, y}}}, .pointer_present = true, .pointer_down = is_down, .delta_time = 0.016f});
    ui_begin_frame(800.0f, 600.0f);
    const UI_GRAPH_NODE nodes[] = {{&graph_places[0], {{{100.0f, 60.0f}}}, &graph_selected[0]}, {&graph_places[1], {{{100.0f, 60.0f}}}, &graph_selected[1]}, {0, {{{100.0f, 60.0f}}}, &graph_selected[2]}};
    UI_BOX* box = ui_graph_begin("graph", graph, 600.0f, 400.0f);
    const E_UI_GRAPH_KEY key = ui_graph_keys(graph, box, nodes, 3);
    for (u32 i = 0; i < 2; ++i) {
        b8 is_clicked;
        if (!ui_graph_node_begin(graph, i, "Node", (Color){{{0.0f, 0.0f, 0.0f, 1.0f}}}, &graph_places[i], 100.0f, 0, graph_selected[i], &is_clicked)) continue;
        if (is_clicked && clicked) *clicked = i + 1;
        ui_graph_node_end();
    }
    ui_graph_end();
    ui_end_frame();
    return key;
}

static b8 color_window_frame(b8* is_open, f32 x, f32 y, b8 is_down) {
    static UI_COLOR_PICKER_STATE picker;
    static Color color = {{{1.0f, 0.5f, 0.2f, 1.0f}}};
    static Vector2 place = {{{100.0f, 50.0f}}};
    test_pointer_set(&(TEST_POINTER){.pointer = {{{x, y}}}, .pointer_present = true, .pointer_down = is_down, .delta_time = 0.016f});
    ui_begin_frame(800.0f, 600.0f);
    ui_color_picker_window("Color", &place, is_open, &color, &picker, true);
    ui_end_frame();
    return *is_open;
}

static u8 ui_color_window_closes(void) {
    UI_CONTEXT context;
    ui_context_create(&(UI_CONFIG){.measure_text = mock_measure_text, .default_backend = UI_BACKEND_RENDERED}, &context);
    ui_context_set_current(&context);
    b8 is_open = true;
    for (u32 i = 0; i < 3; ++i) expect_to_be_true(color_window_frame(&is_open, 700.0f, 500.0f, false));
    // A press in it, also one that is dragged out of it, keeps it.
    expect_to_be_true(color_window_frame(&is_open, 150.0f, 120.0f, false) && color_window_frame(&is_open, 150.0f, 120.0f, true));
    expect_to_be_true(color_window_frame(&is_open, 700.0f, 500.0f, true) && color_window_frame(&is_open, 700.0f, 500.0f, false));
    for (u32 i = 0; i < 2; ++i) color_window_frame(&is_open, 700.0f, 500.0f, true);
    expect_to_be_false(is_open);
    ui_context_destroy(&context);
    return true;
}

static u8 ui_graph_keys_as_in_blender(void) {
    UI_CONTEXT context;
    ui_context_create(&(UI_CONFIG){.measure_text = mock_measure_text, .default_backend = UI_BACKEND_RENDERED}, &context);
    ui_context_set_current(&context);
    UI_GRAPH_STATE graph;
    ui_graph_init(&graph);
    graph_places[0] = (Vector2){{{50.0f, 50.0f}}};
    graph_places[1] = (Vector2){{{300.0f, 200.0f}}};
    graph_selected[0] = graph_selected[1] = graph_selected[2] = false;
    u32 clicked = 0;
    for (u32 i = 0; i < 3; ++i) graph_keys_frame(&graph, 200.0f, 150.0f, false, 0);
    // Nothing is selected: nothing to move or delete.
    ui_event_char('x');
    expect_should_be(UI_GRAPH_KEY_NONE, graph_keys_frame(&graph, 200.0f, 150.0f, false, 0));
    ui_event_char('g');
    graph_keys_frame(&graph, 200.0f, 150.0f, false, 0);
    expect_to_be_false(graph.is_moving);
    // All, and none. The one that doesn't exist stays out of it.
    ui_event_char('a');
    expect_should_be(UI_GRAPH_KEY_SELECTED, graph_keys_frame(&graph, 200.0f, 150.0f, false, 0));
    expect_to_be_true(graph_selected[0] && graph_selected[1] && !graph_selected[2]);
    ui_event_char('a');
    graph_keys_frame(&graph, 200.0f, 150.0f, false, 0);
    expect_to_be_false(graph_selected[0] || graph_selected[1]);

    // Moved, on one axis, and back with Escape.
    graph_selected[0] = true;
    ui_event_char('g');
    graph_keys_frame(&graph, 200.0f, 150.0f, false, 0);
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);
    expect_float_to_be(90.0f, graph_places[0].x);
    expect_float_to_be(80.0f, graph_places[0].y);
    ui_event_char('x');
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);
    expect_float_to_be(90.0f, graph_places[0].x);
    expect_float_to_be(50.0f, graph_places[0].y);
    ui_event_key(UI_KEY_ESCAPE, 0);
    expect_should_be(UI_GRAPH_KEY_NONE, graph_keys_frame(&graph, 240.0f, 180.0f, false, 0));
    expect_float_to_be(50.0f, graph_places[0].x);
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);  // Escape takes the focus away, the pointer gives it back
    // Right-click during G move cancels it like Blender, reverting position without opening context menu.
    ui_event_char('g');
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);
    graph_keys_frame(&graph, 310.0f, 220.0f, false, 0);
    expect_float_to_be(120.0f, graph_places[0].x);
    UI_INPUT rclick = {.delta_time = 0.016f, .pointer_count = 1};
    rclick.pointers[0] = (UI_POINTER){.id = 1, .type = UI_POINTER_TYPE_MOUSE, .position = {{{310.0f, 220.0f}}}, .buttons = UI_POINTER_BUTTON_RIGHT};
    ui_input_set(&rclick);
    ui_begin_frame(800.0f, 600.0f);
    {
        const UI_GRAPH_NODE nodes[] = {{&graph_places[0], {{{100.0f, 60.0f}}}, &graph_selected[0]}, {&graph_places[1], {{{100.0f, 60.0f}}}, &graph_selected[1]}, {0, {{{100.0f, 60.0f}}}, &graph_selected[2]}};
        UI_BOX* box = ui_graph_begin("graph", &graph, 600.0f, 400.0f);
        expect_should_be(UI_GRAPH_KEY_NONE, ui_graph_keys(&graph, box, nodes, 3));
        ui_graph_end();
    }
    ui_end_frame();
    expect_to_be_false(graph.is_moving);
    expect_float_to_be(50.0f, graph_places[0].x);
    expect_float_to_be(50.0f, graph_places[0].y);
    // Releasing right button must not open context menu.
    graph_keys_frame(&graph, 310.0f, 220.0f, false, 0);
    expect_to_be_false(ui_graph_context_menu_poll(&graph, 0, 0));
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);
    // A click keeps it, and isn't for the node that is under it, nor does it move the graph.
    const Vector2 pan = graph.pan;
    ui_event_char('g');
    graph_keys_frame(&graph, 240.0f, 180.0f, false, 0);
    graph_keys_frame(&graph, 340.0f, 210.0f, false, 0);
    expect_should_be(UI_GRAPH_KEY_MOVED, graph_keys_frame(&graph, 340.0f, 210.0f, true, &clicked));
    graph_keys_frame(&graph, 360.0f, 230.0f, true, &clicked);
    graph_keys_frame(&graph, 360.0f, 230.0f, false, &clicked);
    graph_keys_frame(&graph, 360.0f, 230.0f, false, &clicked);
    expect_should_be(0, clicked);
    expect_float_to_be(150.0f, graph_places[0].x);
    expect_float_to_be(80.0f, graph_places[0].y);
    expect_float_to_be(300.0f, graph_places[1].x);
    expect_to_be_true(graph.pan.x == pan.x && graph.pan.y == pan.y && !graph.dragging_node && !graph.is_moving);
    graph_keys_frame(&graph, 340.0f, 210.0f, true, &clicked);
    expect_should_be(2, clicked);  // the next one is for it
    graph_keys_frame(&graph, 340.0f, 210.0f, false, 0);
    // Clicking the node body (below the 26px header, inside the 10px padded empty body: y=226..236) also selects/reports clicked.
    clicked = 0;
    graph_keys_frame(&graph, 340.0f, 231.0f, false, 0);
    graph_keys_frame(&graph, 340.0f, 231.0f, true, &clicked);
    expect_should_be(2, clicked);
    graph_keys_frame(&graph, 340.0f, 231.0f, false, 0);

    // The selected one is in the middle, also from far away, and then all.
    graph.pan = (Vector2){{{-900.0f, 700.0f}}};
    ui_event_char('f');
    graph_keys_frame(&graph, 200.0f, 380.0f, false, 0);
    expect_float_to_be(300.0f, (graph_places[0].x + 50.0f) * graph.zoom + graph.pan.x);
    expect_float_to_be(200.0f, (graph_places[0].y + 30.0f) * graph.zoom + graph.pan.y);
    ui_event_key(UI_KEY_HOME, 0);
    graph_keys_frame(&graph, 200.0f, 380.0f, false, 0);
    expect_float_to_be(300.0f, (150.0f + 400.0f) * 0.5f * graph.zoom + graph.pan.x);

    // For the program, and only while the pointer is there.
    ui_event_char('A');
    expect_should_be(UI_GRAPH_KEY_ADD, graph_keys_frame(&graph, 200.0f, 380.0f, false, 0));
    ui_event_char('D');
    expect_should_be(UI_GRAPH_KEY_DUPLICATE, graph_keys_frame(&graph, 200.0f, 380.0f, false, 0));
    ui_event_key(UI_KEY_DELETE, 0);
    expect_should_be(UI_GRAPH_KEY_DELETE, graph_keys_frame(&graph, 200.0f, 380.0f, false, 0));
    graph_keys_frame(&graph, 700.0f, 500.0f, false, 0);
    ui_event_char('A');
    expect_should_be(UI_GRAPH_KEY_NONE, graph_keys_frame(&graph, 700.0f, 500.0f, false, 0));
    ui_context_destroy(&context);
    return true;
}

static Vector2 reroute_at[4];
static b8 reroute_selected[4];
static u32 reroute_count;

// Two wires from one socket, the first one through what is in reroute_at.
static b8 reroutes_frame(UI_GRAPH_STATE* graph, f32 x, f32 y, u32 buttons, u32 modifiers, UI_GRAPH_REROUTE_PLACE* places, u32* out_count) {
    UI_INPUT input = {.delta_time = 0.016f, .pointer_count = 1, .modifiers = modifiers};
    input.pointers[0] = (UI_POINTER){.id = 1, .type = UI_POINTER_TYPE_MOUSE, .position = {{{x, y}}}, .buttons = buttons};
    ui_input_set(&input);
    ui_begin_frame(800.0f, 600.0f);
    UI_GRAPH_REROUTE reroutes[4];
    for (u32 i = 0; i < reroute_count; ++i) reroutes[i] = (UI_GRAPH_REROUTE){&reroute_at[i], &reroute_selected[i]};
    const UI_GRAPH_WIRE wires[2] = {
        {.from_node = 1, .from_socket = 2, .from = {{{100.0f, 100.0f}}}, .to = {{{500.0f, 100.0f}}}, .thickness = 2.0f, .color = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, .reroutes = reroutes, .reroute_count = reroute_count},
        {.from_node = 1, .from_socket = 2, .from = {{{100.0f, 100.0f}}}, .to = {{{500.0f, 300.0f}}}, .thickness = 2.0f, .color = {{{1.0f, 1.0f, 1.0f, 1.0f}}}},
    };
    UI_BOX* box = ui_graph_begin("graph", graph, 600.0f, 400.0f);
    *out_count = ui_graph_reroutes_poll(graph, box, wires, 2, places, 4);
    const b8 is_chosen = ui_graph_reroutes_build(graph, wires, 2);
    ui_graph_end();
    ui_end_frame();
    return is_chosen;
}

static u8 ui_graph_reroutes(void) {
    UI_CONTEXT context;
    ui_context_create(&(UI_CONFIG){.measure_text = mock_measure_text, .default_backend = UI_BACKEND_RENDERED}, &context);
    ui_context_set_current(&context);
    UI_GRAPH_STATE graph;
    ui_graph_init(&graph);
    ui_graph_preset_set(&graph, UI_GRAPH_PRESET_BLENDER);
    reroute_count = 0;
    UI_GRAPH_REROUTE_PLACE places[4];
    u32 count = 0, total = 0;
    const u32 left = UI_POINTER_BUTTON_LEFT, right = UI_POINTER_BUTTON_RIGHT;
    for (u32 i = 0; i < 3; ++i) reroutes_frame(&graph, 400.0f, 102.0f, 0, 0, places, &count);
    // One click on a wire does nothing, two make a dot there.
    reroutes_frame(&graph, 400.0f, 102.0f, left, 0, places, &count);
    expect_should_be(0, count);
    reroutes_frame(&graph, 400.0f, 102.0f, 0, 0, places, &count);
    reroutes_frame(&graph, 400.0f, 102.0f, left, 0, places, &count);
    expect_should_be(1, count);
    expect_should_be(0, places[0].wire);
    expect_should_be(0, places[0].index);
    expect_to_be_true(places[0].position.x > 395.0f && places[0].position.x < 405.0f && places[0].position.y > 99.0f && places[0].position.y < 101.0f);
    reroutes_frame(&graph, 400.0f, 102.0f, 0, 0, places, &count);

    // It is dragged, and selected by that.
    reroute_at[reroute_count++] = (Vector2){{{300.0f, 50.0f}}};
    for (u32 i = 0; i < 2; ++i) reroutes_frame(&graph, 300.0f, 50.0f, 0, 0, places, &count);
    expect_to_be_true(reroutes_frame(&graph, 300.0f, 50.0f, left, 0, places, &count));
    reroutes_frame(&graph, 320.0f, 40.0f, left, 0, places, &count);
    expect_float_to_be(320.0f, reroute_at[0].x);
    expect_float_to_be(40.0f, reroute_at[0].y);
    expect_to_be_true(reroute_selected[0] && graph.dragging_node && !graph.box_selecting);
    for (u32 i = 0; i < 2; ++i) reroutes_frame(&graph, 320.0f, 40.0f, 0, 0, places, &count);
    expect_to_be_false(graph.dragging_node);
    // The wire now goes there: before and after it are other places.
    UI_GRAPH_REROUTE reroute = {&reroute_at[0], &reroute_selected[0]};
    const UI_GRAPH_WIRE wire = {.from = {{{100.0f, 100.0f}}}, .to = {{{500.0f, 100.0f}}}, .reroutes = &reroute, .reroute_count = 1};
    expect_to_be_true(ui_graph_wire_find(&graph, &wire, 1, (Vector2){{{490.0f, 100.0f}}}, &places[0]) && places[0].index == 1);
    expect_to_be_true(ui_graph_wire_find(&graph, &wire, 1, (Vector2){{{110.0f, 100.0f}}}, &places[0]) && places[0].index == 0);
    expect_to_be_false(ui_graph_wire_find(&graph, &wire, 1, (Vector2){{{300.0f, 100.0f}}}, 0));

    // Shift and the right button, across both wires: they have one dot together, as they come from one socket.
    reroutes_frame(&graph, 440.0f, 20.0f, 0, UI_MODIFIER_SHIFT, places, &count);
    reroutes_frame(&graph, 440.0f, 20.0f, right, UI_MODIFIER_SHIFT, places, &count);
    reroutes_frame(&graph, 440.0f, 200.0f, right, UI_MODIFIER_SHIFT, places, &count);
    reroutes_frame(&graph, 440.0f, 390.0f, right, UI_MODIFIER_SHIFT, places, &count);
    for (u32 i = 0; i < 3 && !total; ++i) {
        reroutes_frame(&graph, 440.0f, 390.0f, 0, UI_MODIFIER_SHIFT, places, &count);
        total += count;
    }
    expect_should_be(2, total);
    expect_to_be_true(places[0].wire == 0 && places[0].index == 1 && places[1].wire == 1 && places[1].index == 0);
    expect_to_be_true(places[0].position.x == places[1].position.x && places[0].position.y == places[1].position.y);
    expect_to_be_false(ui_graph_context_menu_poll(&graph, 0, 0));

    // Shift and a drag from a dot is a new wire of its socket.
    reroutes_frame(&graph, 320.0f, 40.0f, 0, UI_MODIFIER_SHIFT, places, &count);
    reroutes_frame(&graph, 320.0f, 40.0f, left, UI_MODIFIER_SHIFT, places, &count);
    reroutes_frame(&graph, 340.0f, 60.0f, left, UI_MODIFIER_SHIFT, places, &count);
    expect_to_be_true(graph.linking && graph.link_is_through && graph.link_from_node == 1 && graph.link_from_socket == 2);
    expect_float_to_be(320.0f, reroute_at[0].x);
    ui_context_destroy(&context);
    return true;
}

static u8 ui_graph_theme_styles(void) {
    const UI_THEME saved_theme = *ui_theme_get();
    test_ui_begin(128);
    const UI_THEME base = ui_theme_default_dark();
    const E_UI_GRAPH_STYLE styles[3] = {UI_GRAPH_STYLE_BLENDER, UI_GRAPH_STYLE_UNREAL, UI_GRAPH_STYLE_GODOT};
    u32 wire_cmds[3] = {0, 0, 0};
    u32 grid_cmds[3] = {0, 0, 0};

    for (u32 s = 0; s < 3; ++s) {
        UI_THEME theme = base;
        theme.graph_style = styles[s];
        theme.graph_background = (Color){{{0.10f + 0.05f * (f32)s, 0.12f, 0.14f, 1.0f}}};
        theme.graph_node_bg = (Color){{{0.15f + 0.03f * (f32)s, 0.16f, 0.18f, 0.95f}}};
        theme.graph_node_selected = (Color){{{0.95f, 0.50f + 0.10f * (f32)s, 0.20f, 1.0f}}};
        if (s == 1) theme.corner_radius = 4.0f;  // Unreal rounded Blueprint cards
        ui_theme_set(&theme);

        UI_GRAPH_STATE g;
        ui_graph_init(&g);
        Vector2 pos = {{{40.0f, 40.0f}}};
        b8 collapsed = false;
        b8 clicked = false;

        ui_begin_frame(800, 600);
        UI_BOX* box = ui_graph_begin("g_style", &g, 600.0f, 400.0f);
        expect_float_to_be(theme.graph_background.r, box->style.background.r);
        UI_PAINT_LIST* pl = ui_paint_list_begin(256);
        ui_graph_draw_grid(pl, &g, (UI_RECT){0.0f, 0.0f, 600.0f, 400.0f});
        grid_cmds[s] = pl->count;
        const u32 before_wire = pl->count;
        ui_graph_wire(pl, &g, (Vector2){{{40.0f, 80.0f}}}, (Vector2){{{240.0f, 140.0f}}}, 2.5f, ui_socket_type_color(UI_SOCKET_EXEC));
        wire_cmds[s] = pl->count - before_wire;

        expect_to_be_true(ui_graph_node_begin(&g, 1, "Node", (Color){{{0.3f, 0.4f, 0.6f, 1.0f}}}, &pos, 160.0f, &collapsed, true, &clicked));
        UI_BOX* body = ui_box_parent();
        UI_BOX* node = body ? &ui_context_get_current()->boxes[body->parent] : 0;
        UI_BOX* header = node ? &ui_context_get_current()->boxes[node->first_child] : 0;
        expect_to_be_true(node && header);
        expect_float_to_be(theme.graph_node_selected.g, node->style.border_color.g);
        if (styles[s] == UI_GRAPH_STYLE_UNREAL) {
            expect_to_be_true(ui_box_has_gradient(header));
            expect_to_be_true(header->style.gradient == UI_GRADIENT_RIGHT);
        } else {
            expect_to_be_false(ui_box_has_gradient(header));
        }

        ui_graph_socket(&g, 1, 0, false, UI_SOCKET_EXEC, (Color){0}, "Exec", false, 0);
        UI_BOX* exec_row = ui_last_box();  // label of input socket
        (void)exec_row;
        ui_graph_socket(&g, 1, 1, false, UI_SOCKET_FLOAT, (Color){0}, "Val", false, 0);
        ui_graph_node_end();
        ui_graph_end();
        ui_end_frame();

        expect_to_be_true(grid_cmds[s] > 0 && grid_cmds[s] <= 256);
        // Blender and Godot have dots, Unreal lines.
        expect_should_be(styles[s] == UI_GRAPH_STYLE_UNREAL ? UI_PAINT_LINE : UI_PAINT_DOTS, pl->cmds[0].op);
    }

    // Blender draws a dark outline behind wires (2 bezier commands per wire).
    expect_should_be(2, wire_cmds[0]);
    expect_should_be(1, wire_cmds[1]);
    expect_should_be(1, wire_cmds[2]);

    // Check angular (Cyberpunk) + exec pin corner radius vs Blender/Godot.
    UI_THEME angular = base;
    angular.graph_style = UI_GRAPH_STYLE_UNREAL;
    angular.corner_radius = 0.0f;
    ui_theme_set(&angular);
    UI_GRAPH_STATE ga;
    ui_graph_init(&ga);
    Vector2 p = {{{40.0f, 40.0f}}};
    b8 col = false, clk = false;
    ui_begin_frame(800, 600);
    ui_graph_begin("g_ang", &ga, 600.0f, 400.0f);
    expect_to_be_true(ui_graph_node_begin(&ga, 1, "Node", (Color){{{0.5f, 0.2f, 0.4f, 1.0f}}}, &p, 160.0f, &col, false, &clk));
    UI_BOX* body = ui_box_parent();
    UI_BOX* node = &ui_context_get_current()->boxes[body->parent];
    expect_float_to_be(0.0f, node->style.corner_radius);
    ui_graph_socket(&ga, 1, 0, false, UI_SOCKET_EXEC, (Color){0}, "Exec", false, 0);
    ui_graph_node_end();
    ui_graph_end();
    ui_end_frame();

    // Light theme keeps dark text on light graph nodes.
    UI_THEME light = ui_theme_default_light();
    ui_theme_set(&light);
    ui_begin_frame(800, 600);
    UI_BOX* lg = ui_graph_begin("g_light", &ga, 600.0f, 400.0f);
    expect_to_be_true(lg->style.background.r > 0.8f);
    ui_graph_end();
    ui_end_frame();

    ui_theme_set(&saved_theme);
    test_ui_end();
    return true;
}

static void preset_test_frame(UI_GRAPH_STATE* g, Vector2 nodes_pos[2], b8 sel[2], const UI_INPUT* input, UI_PAINT_LIST** out_sel_pl) {
    ui_input_set(input);
    ui_begin_frame(800, 600);
    UI_BOX* box = ui_graph_begin("preset_g", g, 600.0f, 400.0f);
    UI_GRAPH_NODE kn[2] = {
        {&nodes_pos[0], {{{120.0f, 100.0f}}}, &sel[0]},
        {&nodes_pos[1], {{{120.0f, 100.0f}}}, &sel[1]},
    };
    (void)ui_graph_keys(g, box, kn, 2);
    if (out_sel_pl) {
        UI_PAINT_LIST* pl = ui_paint_list_begin(16);
        ui_graph_draw_selection_box(pl, g);
        *out_sel_pl = pl;
    }
    for (u32 i = 0; i < 2; ++i) {
        b8 collapsed = false, clicked = false;
        if (!ui_graph_node_begin(g, i + 1, i ? "Dst" : "Src", (Color){{{0.25f, 0.4f, 0.6f, 1.0f}}}, &nodes_pos[i], 120.0f, &collapsed, sel[i], &clicked)) continue;
        if (i == 0) {
            ui_graph_socket(g, 1, 0, true, UI_SOCKET_FLOAT, (Color){0}, "Out", false, 0);
        } else {
            if (ui_graph_socket_row_begin(g, 2, 0, false, UI_SOCKET_FLOAT, (Color){0}, "In", false, 0)) {
                ui_graph_socket_row_end();
            }
        }
        ui_graph_node_end();
    }
    ui_graph_end();
    ui_end_frame();
}

static u8 ui_graph_interaction_presets(void) {
    const UI_THEME saved_theme = *ui_theme_get();
    test_ui_begin(128);
    UI_THEME compact = ui_theme_default_dark();
    ui_theme_density_set(&compact, UI_DENSITY_COMPACT);
    ui_theme_set(&compact);

    // 1. Blender desktop preset: LMB drag box-selects, MMB pans, RMB requests context menu.
    UI_GRAPH_STATE g;
    ui_graph_init(&g);
    ui_graph_preset_set(&g, UI_GRAPH_PRESET_BLENDER);
    Vector2 pos[2] = {{{60.0f, 60.0f}}, {{360.0f, 200.0f}}};
    b8 sel[2] = {false, false};
    UI_INPUT in = {.delta_time = 0.016f, .pointer_count = 1};
    in.pointers[0] = (UI_POINTER){.id = 1, .type = UI_POINTER_TYPE_MOUSE, .position = {{{20.0f, 20.0f}}}, .buttons = 0};
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);

    // LMB drag from (20,20) to (200,180) selects only node 0.
    UI_PAINT_LIST* sel_pl = 0;
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, &sel_pl);
    in.pointers[0].position = (Vector2){{{200.0f, 180.0f}}};
    preset_test_frame(&g, pos, sel, &in, &sel_pl);
    expect_to_be_true(g.box_selecting && sel_pl && sel_pl->count == 2);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_true(sel[0] && !sel[1]);

    // Shift+LMB drag over node 1 adds it to the selection.
    in.modifiers = UI_MODIFIER_SHIFT;
    in.pointers[0].position = (Vector2){{{320.0f, 180.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].position = (Vector2){{{500.0f, 320.0f}}};
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_true(sel[0] && sel[1]);
    in.modifiers = 0;

    // MMB drag pans over the graph.
    const Vector2 pan0 = g.pan;
    in.pointers[0].position = (Vector2){{{100.0f, 100.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_MIDDLE;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].position = (Vector2){{{140.0f, 130.0f}}};
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_float_to_be(pan0.x + 40.0f, g.pan.x);
    expect_float_to_be(pan0.y + 30.0f, g.pan.y);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);

    // Right-click triggers ui_graph_context_menu_poll.
    in.pointers[0].position = (Vector2){{{250.0f, 120.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_RIGHT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    Vector2 ctx_s = {0}, ctx_w = {0};
    expect_to_be_true(ui_graph_context_menu_poll(&g, &ctx_s, &ctx_w));
    expect_float_to_be(250.0f, ctx_s.x);
    expect_float_to_be(120.0f, ctx_s.y);

    // Shift-clicking empty canvas keeps selection; plain click clears it.
    expect_to_be_true(sel[0] && sel[1]);
    in.modifiers = UI_MODIFIER_SHIFT;
    in.pointers[0].position = (Vector2){{{20.0f, 350.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_true(sel[0] && sel[1]);

    in.modifiers = 0;
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_false(sel[0] || sel[1]);

    // 2. Touch preset: one-finger pan (no box-select), 44px+ hit targets even at zoom 0.6, tap-to-connect.
    ui_graph_init(&g);
    ui_graph_preset_set(&g, UI_GRAPH_PRESET_TOUCH);
    g.zoom = 0.6f;
    pos[0] = (Vector2){{{40.0f, 40.0f}}};
    pos[1] = (Vector2){{{320.0f, 40.0f}}};
    sel[0] = sel[1] = false;
    in = (UI_INPUT){.delta_time = 0.016f, .pointer_count = 1};
    in.pointers[0] = (UI_POINTER){.id = 7, .type = UI_POINTER_TYPE_TOUCH, .position = {{{20.0f, 20.0f}}}, .buttons = 0};
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);

    // Verify every interactive node control (header, collapse toggle, socket row, inline pin wrap) >= 44px.
    const UI_CONTEXT* ctx = ui_context_get_current();
    u32 checked_touch_boxes = 0;
    for (u32 i = 1; i < ctx->box_capacity; ++i) {
        const UI_BOX* b = &ctx->boxes[i];
        if (b->id == UI_ID_NONE || !b->label) continue;
        if (strcmp(b->label, "##gheader") == 0 || strcmp(b->label, "##gcollapse") == 0 ||
            strcmp(b->label, "##gsock_row") == 0 || strcmp(b->label, "##gshit") == 0) {
            expect_to_be_true(b->rect.h >= 44.0f);
            expect_to_be_true(b->rect.w >= 44.0f);
            checked_touch_boxes++;
        }
    }
    expect_to_be_true(checked_touch_boxes >= 6);

    // One-finger drag on empty canvas pans instead of box-selecting.
    const Vector2 tpan0 = g.pan;
    in.pointers[0].position = (Vector2){{{10.0f, 350.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].position = (Vector2){{{60.0f, 350.0f}}};
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_false(g.box_selecting);
    expect_float_to_be(tpan0.x + 50.0f, g.pan.x);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);

    // Reset pan/zoom for deterministic tap-to-connect coordinates.
    g.pan = (Vector2){{{0.0f, 0.0f}}};
    g.zoom = 1.0f;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);

    // Find center of node 0 output socket row and node 1 inline input pin hit wrapper (##gshit).
    Vector2 out_pt = {0}, in_pt = {0};
    b8 found_out = false, found_in = false;
    for (u32 i = 1; i < ctx->box_capacity; ++i) {
        const UI_BOX* b = &ctx->boxes[i];
        if (b->id == UI_ID_NONE || !b->label) continue;
        if (strcmp(b->label, "##gsock_row") == 0 && b->aria_label && strcmp(b->aria_label, "Out") == 0) {
            out_pt = (Vector2){{{b->rect.x + b->rect.w * 0.5f, b->rect.y + b->rect.h * 0.5f}}};
            found_out = true;
        }
        if (strcmp(b->label, "##gshit") == 0 && b->aria_label && strcmp(b->aria_label, "In") == 0) {
            in_pt = (Vector2){{{b->rect.x + b->rect.w * 0.5f, b->rect.y + b->rect.h * 0.5f}}};
            found_in = true;
        }
    }
    expect_to_be_true(found_out && found_in);

    // Tap output socket, lift finger, tap input socket -> emits UI_GRAPH_LINK.
    in.pointers[0].position = out_pt;
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_true(g.linking);

    in.pointers[0].position = in_pt;
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    UI_GRAPH_LINK link;
    expect_to_be_true(ui_graph_link_poll(&g, &link));
    expect_should_be(1, link.from_node);
    expect_should_be(2, link.to_node);
    expect_to_be_false(link.disconnected);

    // Tapping empty canvas in Touch preset deselects selected nodes.
    sel[0] = true;
    in.pointers[0].position = (Vector2){{{10.0f, 350.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    preset_test_frame(&g, pos, sel, &in, 0);
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_false(sel[0]);

    // Long-press on empty canvas triggers context menu.
    in.pointers[0].position = (Vector2){{{10.0f, 350.0f}}};
    in.pointers[0].buttons = UI_POINTER_BUTTON_LEFT;
    in.delta_time = 0.016f;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.delta_time = 0.6f;
    preset_test_frame(&g, pos, sel, &in, 0);
    in.pointers[0].buttons = 0;
    in.delta_time = 0.016f;
    preset_test_frame(&g, pos, sel, &in, 0);
    expect_to_be_true(ui_graph_context_menu_poll(&g, &ctx_s, &ctx_w));

    ui_theme_set(&saved_theme);
    test_ui_end();
    return true;
}

void ui_layout_register_tests() {
    test_manager_register_test(ui_color_window_closes, "UI color window: a press elsewhere closes it");
    test_manager_register_test(ui_graph_keys_as_in_blender, "UI graph: keys as in Blender move, select and show nodes");
    test_manager_register_test(ui_graph_reroutes, "UI graph: reroutes are made on wires, dragged and selected, and begin new wires");
    test_manager_register_test(ui_graph_theme_styles, "UI graph: theme-aware Unreal/Blender/Godot and light/angular styling");
    test_manager_register_test(ui_graph_interaction_presets, "UI graph: Blender box-select/MMB and Touch pan/tap/long-press presets");
    test_manager_register_test(ui_double_right_middle_click, "UI: double, right and middle clicks");
    test_manager_register_test(ui_context_menu_opens, "UI context menu: right click and Menu key");
    test_manager_register_test(ui_long_press, "UI: long press with a finger");
    test_manager_register_test(ui_cursor_shapes, "UI: mouse cursor shapes");
    test_manager_register_test(ui_pointer_cancelled, "UI: a cancelled press is no click and no drop");
    test_manager_register_test(ui_popup_arrow_keys, "UI popup: arrow keys, Home, End, and focus given back");
    test_manager_register_test(ui_focus_scrolls_into_view, "UI focus: scrolled into view through nested scroll areas");
    test_manager_register_test(ui_frame_delay, "UI: frames needed by transitions and the caret");
    test_manager_register_test(ui_file_targets, "UI files: the innermost box that takes them, highlighted, with their names");
    test_manager_register_test(ui_drag_preview_follows_pointer, "UI drag: the preview follows the pointer");
    test_manager_register_test(ui_layout_fixed_fit_grow, "UI layout: fixed, fit and grow");
    test_manager_register_test(ui_layout_grow_weights, "UI layout: grow weights");
    test_manager_register_test(ui_layout_grow_min_max, "UI layout: grow with min/max");
    test_manager_register_test(ui_layout_nested_wrapping_text, "UI layout: nested wrapping text");
    test_manager_register_test(ui_layout_rtl_row, "UI layout: RTL rows");
    test_manager_register_test(ui_layout_wrap_row, "UI layout: wrapping rows");
    test_manager_register_test(ui_layout_wrap_grow, "UI layout: grow, min/max and text in wrapping rows");
    test_manager_register_test(ui_layout_wrap_rtl_and_align, "UI layout: wrapping rows right to left, aligned and scrolled");
    test_manager_register_test(ui_layout_grid_form, "UI layout: grid as a form with labels and fields");
    test_manager_register_test(ui_layout_grid_columns, "UI layout: grid column widths, and children over several");
    test_manager_register_test(ui_layout_grid_repeat, "UI layout: grid repeats columns as often as they fit");
    test_manager_register_test(ui_layout_grid_rtl_and_align, "UI layout: grid right to left, aligned, with a floating child");
    test_manager_register_test(ui_layout_float_sides, "UI layout: floating boxes at the sides and in the middle of their parent");
    test_manager_register_test(ui_layout_float_scrolls_rtl, "UI layout: a floating box scrolls with an RTL parent");
    test_manager_register_test(ui_layout_float_window_sides, "UI layout: floating boxes at the sides and in the middle of the window");
    test_manager_register_test(ui_window_centered, "UI window: stays in the middle");
    test_manager_register_test(ui_layout_scroll, "UI layout: scrolling");
    test_manager_register_test(ui_layout_scroll_kept, "UI layout: a list that comes back is scrolled as before, if that is wanted");
    test_manager_register_test(ui_core_duplicate_ids, "UI core: duplicate IDs");
    test_manager_register_test(ui_core_state_survives_reorder, "UI core: state survives a reorder");
    test_manager_register_test(ui_core_prunes_untouched_boxes, "UI core: prunes untouched boxes");
    test_manager_register_test(ui_core_out_of_boxes, "UI core: out of boxes");
    test_manager_register_test(ui_core_click, "UI core: click");
    test_manager_register_test(ui_core_wheel_scrolls, "UI core: wheel scrolls");
    test_manager_register_test(ui_core_focus_nav_and_animation, "UI core: focus nav and animation");
    test_manager_register_test(ui_core_capture_modal_edit, "UI core: capture, modal focus trap and edit hooks");
    test_manager_register_test(ui_tooltip_placement, "UI tooltip: near the pointer, unclipped, inside the window");
    test_manager_register_test(ui_tooltip_of_labels_and_menus, "UI tooltip: on labels and on items in a menu");
    test_manager_register_test(ui_tooltip_after_press, "UI tooltip hides after a press");
    test_manager_register_test(ui_text_and_tab_in_one_frame, "UI text input: text and Tab in one frame go to the right fields");
    test_manager_register_test(ui_popup_layer, "UI popup: unclipped, above windows, flips, and closes");
    test_manager_register_test(ui_popup_input, "UI popup: wheel stays in it, dropped modals stop blocking");
    test_manager_register_test(ui_menu_placement, "UI menu: window coordinates, inside the window");
    test_manager_register_test(ui_overlay_ignores_pointer, "UI overlay: ignored by the pointer");
    test_manager_register_test(ui_core_drag_and_drop, "UI core: drag and drop with typed payloads");
    test_manager_register_test(ui_dock_split_and_serialize, "UI dock: split, clamp and serialize round-trip");
    test_manager_register_test(ui_graph_culling_test, "UI graph: off-screen node culling");
    test_manager_register_test(ui_window_fits_screen, "UI window: ends inside the screen and scrolls the rest");
    test_manager_register_test(ui_touch_drag_scrolls, "UI touch: dragging scrolls, tapping clicks, mouse is unchanged");
    test_manager_register_test(ui_hand_drag_scrolls, "UI: a hand in XR scrolls by pinching and moving");
    test_manager_register_test(ui_scrollbar_drag_holds_outside_strip, "UI scrollbar: holds drag outside strip");
    test_manager_register_test(ui_multi_context_isolation, "UI core: widget state isolated per context");
    test_manager_register_test(ui_color_rgb_hsv_and_hex, "UI color picker: RGB/HSV and hex round-trip");
    test_manager_register_test(ui_graph_zoom_input, "UI graph: pinches and the wheel zoom around the pointer");
    test_manager_register_test(ui_graph_two_fingers, "UI graph: two fingers zoom and move, and drop what one began");
    test_manager_register_test(ui_graph_sockets_and_grid, "UI graph: socket colors, transforms and grid");
}
#endif  // YUI_YWMAA
