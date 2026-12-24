#ifdef YUI_YWMAA
// Compares the engine's layout with a browser's. With UI_LAYOUT_PAGE=<file> set, this test writes a page of random
// layouts: elements with the CSS of the HTML backend, each with the rectangle ui_layout.c gave its box. The page
// compares the two and shows what differs. See "Building and checking" in docs/UISystem.md.
#include "ui_browser_page_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <stdio.h>
#include <stdlib.h>
#include <ui/ui_core.h>
#include <ui/ui_html.h>

#define SCENE_COUNT 1200
#define FIRST_GRID_SCENE 400  // the scenes before it have no grids
#define FIRST_FLOAT_SCENE 800  // and those before this one no floating boxes

//START Text: 10 units per character, 20 per line. The page gives its font the same sizes.
static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    f32 widest = 0.0f, line = 0.0f;
    u32 lines = 1;
    for (u32 i = 0; i < desc->length;) {
        u32 start = i;
        while (i < desc->length && desc->text[i] != ' ') i++;
        f32 word = (f32)(i - start) * 10.0f;
        if (line > 0.0f && max_width > 0.0f && line + 10.0f + word > max_width) {
            lines++;
            line = word;
        } else {
            line += (line > 0.0f ? 10.0f : 0.0f) + word;
        }
        if (line > widest) widest = line;
        while (i < desc->length && desc->text[i] == ' ') i++;
    }
    return (Vector2){{{widest, (f32)lines * 20.0f}}};
}
//END Text

//START Random layouts
static u32 g_random;
static u32 random_below(u32 count) {
    g_random = g_random * 1664525u + 1013904223u;
    return (g_random >> 16) % count;
}

static UI_SIZE random_grow(void) {
    UI_SIZE size = UI_GROW(1 + random_below(3));
    if (random_below(2)) size.min = (f32)(20 + random_below(8) * 20);
    if (random_below(4) == 0) size.max = size.min + (f32)(random_below(6) * 20);
    return size;
}

static b8 g_has_grids;

static void random_column_span(UI_BOX* box) {
    if (random_below(4) == 0) box->layout.column_span = random_below(4) == 0 ? UI_COLUMN_SPAN_ALL : 2 + random_below(3);
}

static void random_leaf(b8 can_grow_x, b8 can_grow_y, b8 in_grid) {
    static const char* const texts[] = {"OK", "Cancel", "Save as", "a bb ccc dd e", "Open a folder", "x"};
    UI_BOX* box = ui_box_make(0, 0);
    if (in_grid) random_column_span(box);
    u32 kind = random_below(4);
    if (kind == 0) {
        box->size[UI_AXIS_X] = UI_FIXED(10 + random_below(12) * 10);
        box->size[UI_AXIS_Y] = UI_FIXED(10 + random_below(5) * 10);
    } else {
        ui_box_text_set(box, texts[random_below(6)]);
        if (kind == 1 && can_grow_x) box->size[UI_AXIS_X] = random_grow();
    }
    if (can_grow_y && random_below(4) == 0) box->size[UI_AXIS_Y] = UI_GROW(1);
}

// Any kinds of columns, or a list that is repeated.
static void random_grid(UI_BOX* box) {
    UI_SIZE columns[4];
    u32 count = 1 + random_below(4);
    b8 repeats = random_below(3) == 0;
    if (repeats) count = 1 + random_below(2);
    for (u32 i = 0; i < count; ++i) {
        u32 kind = random_below(repeats ? 2 : 3);
        columns[i] = kind == 0 ? UI_FIXED(20 + random_below(12) * 10) : (kind == 1 ? UI_GROW(1 + random_below(3)) : UI_FIT());
        if (kind == 1 && (repeats || random_below(2))) columns[i].min = (f32)(20 + random_below(8) * 20);
    }
    ui_box_columns_set(box, columns, count);
    box->layout.columns_repeat = repeats;
}

static b8 g_has_floats;

// At any side of its parent, or in its middle.
static void random_float(void) {
    static const char* const texts[] = {"3", "New", "A floating box"};
    UI_BOX* box = ui_box_make(0, UI_BOX_FLAG_FLOATING);
    box->layout.float_x = (E_UI_FLOAT_SIDE)random_below(5);
    box->layout.float_y = (E_UI_FLOAT_SIDE)random_below(3);
    box->layout.float_offset = (Vector2){{{(f32)random_below(8) * 5.0f - 15.0f, (f32)random_below(8) * 5.0f - 15.0f}}};
    if (random_below(4) == 0) box->layout.direction = (E_UI_DIRECTION)(1 + random_below(2));
    if (random_below(2)) box->layout.padding = (UI_EDGES){5, 1, 7, 2};
    u32 kind = random_below(3);
    if (kind == 0) {
        box->size[UI_AXIS_X] = UI_FIXED(20 + random_below(30) * 10);
        box->size[UI_AXIS_Y] = UI_FIXED(10 + random_below(20) * 10);
        return;
    }
    ui_box_text_set(box, texts[random_below(3)]);
    if (kind == 2) box->size[UI_AXIS_X] = random_grow();
    if (random_below(4) == 0) box->size[UI_AXIS_Y] = UI_GROW(1);
}

static void random_container(u32 depth, b8 can_grow_x, u32 wrap, b8 in_grid) {
    UI_BOX* box = ui_box_begin(0, 0);
    b8 is_row = depth == 0 || random_below(3) != 0;
    b8 is_grid = g_has_grids && (depth == 0 || random_below(2));
    if (is_grid) random_grid(box);
    if (in_grid) random_column_span(box);
    box->layout.axis = is_row ? UI_AXIS_X : UI_AXIS_Y;
    box->layout.wrap = wrap;
    box->layout.gap = (f32)(random_below(4) * 5);
    box->layout.line_gap = (f32)(random_below(3) * 4);
    box->layout.cross_align = (E_UI_ALIGN)random_below(3);
    box->layout.main_align = (E_UI_ALIGN)random_below(3);
    box->layout.direction = (E_UI_DIRECTION)random_below(3);
    if (random_below(2)) box->layout.padding = (UI_EDGES){4, 6, 8, 10};
    if (random_below(3) == 0) box->style.border_width = 2.0f;
    // Neither may change the layout.
    box->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.0f, 0.3f}}}, .offset = {{{2.0f, 3.0f}}}, .blur = 9.0f, .spread = 4.0f};
    ui_box_gradient_set(box, UI_GRADIENT_DOWN, (Color){{{0.9f, 0.9f, 1.0f, 1.0f}}}, (Color){{{0.7f, 0.8f, 1.0f, 1.0f}}});
    u32 width = random_below(3);
    if (width == 0 || depth == 0) box->size[UI_AXIS_X] = UI_FIXED(100 + random_below(40) * 10);
    if (width == 1 && depth > 0 && can_grow_x) box->size[UI_AXIS_X] = random_grow();
    if (depth == 0 && random_below(3) == 0) box->size[UI_AXIS_X] = UI_FIT();
    b8 fits_x = box->size[UI_AXIS_X].kind == UI_SIZE_FIT;
    if (is_row && random_below(4) == 0) box->size[UI_AXIS_Y] = UI_FIXED(150);
    u32 count = 1 + random_below(8);
    for (u32 i = 0; i < count; ++i) {
        b8 child_grows = !is_row || !fits_x || is_grid;
        if (depth < 2 && random_below(4) == 0) {
            random_container(depth + 1, child_grows, random_below(3) != 0, is_grid);
        } else {
            random_leaf(child_grows, is_row || is_grid, is_grid);
        }
    }
    if (g_has_floats) {
        for (u32 i = 0; i < 2; ++i) random_float();
    }
    ui_box_end();
}
//END Random layouts

static void box_write(FILE* file, const UI_CONTEXT* context, u32 index, u32 parent, UI_RECT origin) {
    const UI_BOX* box = &context->boxes[index];
    char css[1536];
    ui_html_css_build(box, parent ? &context->boxes[parent] : 0, css, sizeof(css));
    fprintf(file, "<div class=\"ui-box\" style=\"%s\" data-rect=\"%.3f %.3f %.3f %.3f\">", css, box->rect.x - origin.x, box->rect.y - origin.y, box->rect.w, box->rect.h);
    if (box->text_length) fprintf(file, "%.*s", (int)box->text_length, box->text);
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) box_write(file, context, c, index, origin);
    fprintf(file, "</div>");
}

static const char* const PAGE_START =
    "<!DOCTYPE html><meta charset=\"utf-8\"><title>Layout</title><style>\n"
    "body { font: 14px/20px monospace; margin: 0; }\n"
    ".ui-box { all: unset; box-sizing: border-box; position: relative; display: flex; flex-direction: column; font: inherit; color: inherit; }\n"
    ".scene { width: 800px; height: 600px; position: relative; display: flex; flex-direction: column; align-items: flex-start; overflow: hidden; }\n"
    ".scene .ui-box { outline: 1px solid #8888; }\n"
    ".wrong { background: #f008; }\n"
    "</style><pre id=\"result\"></pre>\n";

static const char* const PAGE_END =
    "<script>\n"
    "const probe = document.createElement('span'); probe.textContent = 'M'.repeat(100); document.body.append(probe);\n"
    "document.body.style.letterSpacing = 10 - probe.getBoundingClientRect().width / 100 + 'px'; probe.remove();\n"
    "const wrong = []; let boxes = 0;\n"
    "document.querySelectorAll('.scene').forEach((scene, n) => {\n"
    "    const o = scene.getBoundingClientRect(); let first = true;\n"
    "    for (const el of scene.querySelectorAll('.ui-box')) {\n"
    "        const r = el.getBoundingClientRect(), e = el.dataset.rect.split(' ').map(Number), a = [r.left - o.left, r.top - o.top, r.width, r.height];\n"
    "        boxes++;\n"
    "        if (a.every((v, i) => Math.abs(v - e[i]) < 0.6)) continue;\n"
    "        el.classList.add('wrong');\n"
    "        if (first) wrong.push(`scene ${n}: engine ${e.join(' ')}, browser ${a.map((v) => v.toFixed(1)).join(' ')}: ${el.style.cssText} IN ${el.parentElement.style.cssText}`);\n"
    "        first = false;\n"
    "    }\n"
    "});\n"
    "document.getElementById('result').textContent = `${wrong.length} scenes differ, ${boxes} boxes\\n` + wrong.join('\\n');\n"
    "</script>\n";

u8 ui_browser_page() {
    const char* path = getenv("UI_LAYOUT_PAGE");
    if (!path || !path[0]) return BYPASS;
    FILE* file = fopen(path, "w");
    expect_to_be_true(file != 0);
    fputs(PAGE_START, file);

    static UI_CONTEXT context;
    UI_CONFIG config = {.measure_text = measure_text};
    ui_context_create(&config, &context);
    ui_context_set_current(&context);
    for (u32 scene = 0; scene < SCENE_COUNT; ++scene) {
        g_random = scene * 7919u + 1u;
        ui_begin_frame(800, 600);
        g_has_floats = scene >= FIRST_FLOAT_SCENE;
        g_has_grids = g_has_floats ? scene % 2 : scene >= FIRST_GRID_SCENE;
        random_container(0, true, random_below(4) != 0, false);
        ui_end_frame();
        u32 root = context.boxes[context.root].first_child;
        fprintf(file, "<div class=\"scene\">");
        box_write(file, &context, root, 0, (UI_RECT){0});
        fprintf(file, "</div>\n");
    }
    ui_context_destroy(&context);
    fputs(PAGE_END, file);
    fclose(file);
    return true;
}

void ui_browser_page_register_tests() {
    test_manager_register_test(ui_browser_page, "UI layout: page that compares it with a browser");
}
#endif  // YUI_YWMAA
