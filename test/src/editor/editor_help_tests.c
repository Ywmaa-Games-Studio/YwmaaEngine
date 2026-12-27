#ifdef YUI_YWMAA
#include "editor_help_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <data_structures/darray.h>
#include <core/logger.h>
#include <core/yreflect.h>
#include <core/ystring.h>
#include <editor_internal.h>
#include <help_component.h>
#include <help_files.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#include <string.h>

typedef struct HELP_TEST_WHEEL {
    f32 speed;
} HELP_TEST_WHEEL;
YPROPERTY_STRUCT(HELP_TEST_WHEEL, ((HELP_TEST_WHEEL){.speed = 90.0f}),
    YPROPERTY_F32(HELP_TEST_WHEEL, speed, YPROP_ALL, .tooltip = "Degrees per second", .min = -720.0, .max = 720.0));

static b8 wheel_register(SCENE_TREE* tree) {
    return yworld_component_register(tree->world, &COMPONENT_DESC_OF(HELP_TEST_WHEEL,
        .description = "Turns like a carousel.", .properties = YSTRUCT_OF(HELP_TEST_WHEEL))) != COMPONENT_ID_INVALID;
}

//START Markdown
static b8 plain_is(const HELP_DOC* doc, HELP_TEXT_PART part, const char* text) {
    char plain[256];
    help_doc_plain(doc, part, plain, sizeof(plain));
    return strcmp(plain, text) == 0;
}

static u8 help_markdown_is_read(void) {
    static const char text[] =
        "# Title\n\nOne line\nand **another** with `a*b*` and [a link](input.md#keys).\n\n"
        "- first\n  - inner\n1. counted\n2. again\n\n"
        "```c file=src/a.c\nint a;\n\n# not a heading\n```\n\n"
        "| A | B |\n|---|---|\n| `x \\| y` | 2 |\n\n> said\n";
    HELP_DOC doc;
    help_doc_parse(text, sizeof(text) - 1, &doc);
    static const E_HELP_BLOCK kinds[] = {HELP_BLOCK_HEADING, HELP_BLOCK_PARAGRAPH, HELP_BLOCK_ITEM, HELP_BLOCK_ITEM, HELP_BLOCK_ITEM,
                                         HELP_BLOCK_ITEM, HELP_BLOCK_CODE, HELP_BLOCK_TABLE, HELP_BLOCK_QUOTE};
    expect_should_be(9, darray_length(doc.blocks));
    for (u32 i = 0; i < 9; ++i) expect_should_be(kinds[i], doc.blocks[i].kind);
    expect_should_be(1, doc.blocks[0].level);
    expect_to_be_true(plain_is(&doc, doc.blocks[1].text, "One line and another with a*b* and a link."));
    b8 has_bold = false, has_code = false, has_link = false;
    for (u32 i = 0; i < doc.blocks[1].text.span_count; ++i) {
        const HELP_SPAN* span = &doc.spans[doc.blocks[1].text.first_span + i];
        const char* part = help_doc_text(&doc, span->text);
        has_bold |= (span->style & HELP_STYLE_BOLD) && strcmp(part, "another") == 0;
        has_code |= (span->style & HELP_STYLE_CODE) && strcmp(part, "a*b*") == 0;
        has_link |= strcmp(help_doc_text(&doc, span->link), "input.md#keys") == 0 && strcmp(part, "a link") == 0;
    }
    expect_to_be_true(has_bold && has_code && has_link);
    expect_should_be(1, doc.blocks[2].level);
    expect_should_be(2, doc.blocks[3].level);
    expect_should_be(1, doc.blocks[4].number);
    expect_should_be(2, doc.blocks[5].number);
    expect_to_be_true(strcmp(help_doc_text(&doc, doc.blocks[6].info), "c file=src/a.c") == 0);
    expect_to_be_true(plain_is(&doc, doc.blocks[6].text, "int a;\n\n# not a heading") || strstr(help_doc_text(&doc, doc.spans[doc.blocks[6].text.first_span].text), "# not a heading"));
    expect_should_be(2, doc.blocks[7].column_count);
    expect_should_be(4, doc.blocks[7].cell_count);
    expect_to_be_true(plain_is(&doc, doc.cells[doc.blocks[7].first_cell + 2], "x | y"));
    help_doc_free(&doc);

    // Broken pages are read, too.
    static const char* const broken[] = {"", "```", "**a", "[a](", "| a", "#", "`", "\\"};
    for (u32 i = 0; i < 8; ++i) {
        help_doc_parse(broken[i], strlen(broken[i]), &doc);
        help_doc_free(&doc);
    }
    return true;
}

static u8 help_links_are_found(void) {
    char page[HELP_LINK_MAX], anchor[HELP_LINK_MAX];
    expect_to_be_true(help_link_resolve("first-steps", "input.md#keys", page, anchor) && !strcmp(page, "input") && !strcmp(anchor, "keys"));
    expect_to_be_true(help_link_resolve("first-steps", "#build-it", page, anchor) && !strcmp(page, "first-steps") && !strcmp(anchor, "build-it"));
    expect_to_be_true(help_link_resolve("reference/components/Camera", "../world.md", page, anchor) && !strcmp(page, "reference/world") && !anchor[0]);
    expect_to_be_false(help_link_resolve("first-steps", "https://ziglang.org", page, anchor));
    expect_to_be_false(help_link_resolve("first-steps", "../../Readme.MD", page, anchor));
    help_anchor("4. Build it, now!", anchor, sizeof(anchor));
    expect_to_be_true(!strcmp(anchor, "4-build-it-now"));
    return true;
}
//END Markdown

//START Book
static u8 help_has_all_components(void) {
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = 0});
    HELP_BOOK book = {0};
    help_book_open(&book);
    expect_should_be(help_file_count, darray_length(book.pages));
    u32 count = 0;
    char name[HELP_LINK_MAX];
    for (COMPONENT_ID id = 1; id <= tree->engine_component_count; ++id) {
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, id);
        // Those that the Inspector shows.
        if (!desc || !desc->properties || !desc->description) continue;
        help_component_page(desc->name, true, name);
        const i32 page = help_book_find(&book, name);
        expect_to_be_true(page >= 0);
        expect_to_be_true(strcmp(book.pages[page].title, desc->name) == 0);
        ++count;
    }
    expect_to_be_true(count >= 8);

    // The project's own have pages, too, as long as they are there.
    const u32 without = (u32)darray_length(book.pages);
    expect_to_be_true(wheel_register(tree));
    help_book_project_set(&book, tree->world, tree->engine_component_count, "my_game");
    expect_should_be(without + 1, darray_length(book.pages));
    help_component_page("HELP_TEST_WHEEL", false, name);
    expect_to_be_true(strcmp(name, "project/HELP_TEST_WHEEL") == 0 && help_book_find(&book, name) >= 0);
    HELP_HIT hits[4];
    expect_should_be(1, help_book_search(&book, "carousel", hits, 4));
    expect_to_be_true(help_book_search(&book, "degrees per second help_test", hits, 4) > 0 && (u32)help_book_find(&book, name) == hits[0].page);
    help_book_project_set(&book, 0, 0, "");
    expect_should_be(without, darray_length(book.pages));
    expect_should_be(0, help_book_search(&book, "carousel", hits, 4));
    help_book_close(&book);
    scene_tree_destroy(tree);
    return true;
}

static b8 first_hit_is(const HELP_BOOK* book, const char* text, const char* page, const char* heading) {
    HELP_HIT hits[HELP_HITS_MAX];
    if (!help_book_search(book, text, hits, HELP_HITS_MAX)) return false;
    const HELP_PAGE* found = &book->pages[hits[0].page];
    if (strcmp(found->name, page)) {
        PRINT_ERROR("'%s' found '%s' first.", text, found->name);
        return false;
    }
    return !heading || plain_is(&found->doc, found->doc.blocks[hits[0].block].text, heading);
}

static u8 help_search_finds(void) {
    HELP_BOOK book = {0};
    help_book_open(&book);
    expect_to_be_true(first_hit_is(&book, "camera", "reference/components/Camera", 0));
    expect_to_be_true(first_hit_is(&book, "FIRST steps", "first-steps", 0));
    expect_to_be_true(first_hit_is(&book, "yworld_get", "reference/world", "yworld_get"));
    expect_to_be_true(first_hit_is(&book, "input action rebind", "reference/input-actions", "input_action_rebind"));
    expect_to_be_true(first_hit_is(&book, "crash", "finding-mistakes", "The game crashes"));
    HELP_HIT hits[2];
    expect_should_be(0, help_book_search(&book, "", hits, 2));
    expect_should_be(0, help_book_search(&book, "   ", hits, 2));
    expect_should_be(0, help_book_search(&book, "camera xylophone", hits, 2));
    expect_should_be(2, help_book_search(&book, "the", hits, 2));  // not more than there is space for
    char excerpt[32];
    expect_should_be(1, help_book_search(&book, "crash", hits, 1));
    help_book_excerpt(&book, hits, "crash", excerpt, sizeof(excerpt));
    expect_to_be_true(excerpt[0] && strlen(excerpt) < sizeof(excerpt));
    help_book_close(&book);
    return true;
}
//END Book

//START Pane
static Vector2 text_measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    const f32 width = (f32)desc->length * 8.0f;
    const u32 lines = max_width > 8.0f && width > max_width ? (u32)(width / max_width) + 1 : 1;
    return (Vector2){{{lines > 1 ? max_width : width, (f32)lines * 18.0f}}};
}

static void frames_build(EDITOR* editor, u32 count, f32 width) {
    while (count--) {
        ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
        ui_begin_frame(width, 600.0f);
        UI_BOX* host = ui_column_begin("host");
        host->size[UI_AXIS_X] = host->size[UI_AXIS_Y] = UI_GROW(1);
        panel_help_build(editor);
        ui_column_end();
        ui_end_frame();
    }
}

// Where a text is on the screen, -1: it isn't in the pane.
static f32 text_y(const UI_CONTEXT* ui, const char* text) {
    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &ui->boxes[items[i].box];
        if (box->text && strcmp(box->text, text) == 0 && box->style.font_size > 17.0f) return box->rect.y;
    }
    return -1.0f;
}

static u8 help_pane_shows_pages(void) {
    static EDITOR editor;
    memset(&editor, 0, sizeof(editor));
    panel_help_init(&editor.help);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = 0});
    editor.scene_tree = tree;
    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = text_measure, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);

    frames_build(&editor, 3, 900.0f);
    expect_to_be_true(strcmp(panel_help_page(&editor.help), "README") == 0);
    // To a heading in the middle of a page, also if the page isn't laid out yet.
    expect_to_be_true(panel_help_go(&editor, "finding-mistakes#the-game-crashes"));
    frames_build(&editor, 6, 900.0f);
    const f32 y = text_y(&ui, "The game crashes");
    expect_to_be_true(y >= 0.0f && y < 120.0f);
    // The same place after another width.
    frames_build(&editor, 6, 500.0f);
    const f32 y_narrow = text_y(&ui, "The game crashes");
    expect_to_be_true(y_narrow >= 0.0f && y_narrow < 120.0f);
    expect_to_be_false(panel_help_go(&editor, "not-there"));
    expect_to_be_true(strcmp(panel_help_page(&editor.help), "finding-mistakes") == 0);

    // A library was built: its component has a page, and the page that is shown stays.
    expect_to_be_true(wheel_register(tree));
    panel_help_project_changed(&editor.help);
    frames_build(&editor, 2, 900.0f);
    expect_to_be_true(strcmp(panel_help_page(&editor.help), "finding-mistakes") == 0);
    expect_to_be_true(panel_help_go(&editor, "project/HELP_TEST_WHEEL"));
    frames_build(&editor, 3, 900.0f);
    expect_to_be_true(text_y(&ui, "HELP_TEST_WHEEL") >= 0.0f);

    // Every page can be shown.
    for (u32 i = 0; i < darray_length(editor.help.book.pages); ++i) {
        expect_to_be_true(panel_help_go(&editor, editor.help.book.pages[i].name));
        frames_build(&editor, 2, i % 2 ? 900.0f : 320.0f);
        expect_should_be(0, ui.duplicate_id_count);
    }
    expect_should_be(HELP_HISTORY_MAX, editor.help.history_count);  // the oldest ones are gone

    ui_context_destroy(&ui);
    panel_help_destroy(&editor.help);
    scene_tree_destroy(tree);
    return true;
}
//END Pane

void editor_help_register_tests(void) {
    test_manager_register_test(help_markdown_is_read, "Help: Markdown is read, also if it is broken");
    test_manager_register_test(help_links_are_found, "Help: links lead to pages and headings");
    test_manager_register_test(help_has_all_components, "Help: each component has a page, also the project's own");
    test_manager_register_test(help_search_finds, "Help: search finds the right page first");
    test_manager_register_test(help_pane_shows_pages, "Help: the pane shows pages and keeps its place");
}
#endif  // YUI_YWMAA
