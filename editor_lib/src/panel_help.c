#include "panel_help.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <platform/platform.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#define HOME "README"
// Times the font size:
#define CONTENTS_WIDTH 16.0f
#define CONTENTS_FROM_WIDTH 43.0f  // of the pane
#define BLOCK_ESTIMATE 40.0f
// How long it takes at most until all heights around a place are known.
#define TARGET_FRAMES 12

//START Lifecycle
void panel_help_init(PANEL_HELP_STATE* state) {
    *state = (PANEL_HELP_STATE){.is_project_old = true};
}

void panel_help_destroy(PANEL_HELP_STATE* state) {
    help_book_close(&state->book);
    if (state->heights) darray_destroy(state->heights);
    panel_help_init(state);
}

void panel_help_project_changed(PANEL_HELP_STATE* state) {
    state->is_project_old = true;
}

static void book_update(EDITOR* editor) {
    PANEL_HELP_STATE* state = &editor->help;
    help_book_open(&state->book);
    const SCENE_TREE* tree = editor->scene_tree;
    const void* world = tree ? tree->world : 0;
    const u32 component_count = tree ? yworld_component_count(tree->world) : 0;
    if (!state->is_project_old && state->world_seen == world && state->component_count_seen == component_count) return;
    state->is_project_old = false;
    state->world_seen = world;
    state->component_count_seen = component_count;
    help_book_project_set(&state->book, tree ? tree->world : 0, tree ? tree->engine_component_count : 0, editor->project.game_lib);
    state->searched[0] = 0;  // its pages have other numbers now
    state->width = 0.0f;
}
//END Lifecycle

//START Going to pages
const char* panel_help_page(const PANEL_HELP_STATE* state) {
    return state->history_count ? state->history[state->history_at].page : "";
}

static void place_show(PANEL_HELP_STATE* state, const HELP_PLACE* place) {
    state->target = *place;
    state->target_frames = TARGET_FRAMES;
    state->width = 0.0f;  // all heights are unknown
    state->search[0] = 0;
    engine_request_redraw();
}

b8 panel_help_go(EDITOR* editor, const char* link) {
    PANEL_HELP_STATE* state = &editor->help;
    book_update(editor);
    HELP_PLACE place = {0};
    snprintf(place.page, sizeof(place.page), "%s", link);
    char* anchor = strchr(place.page, '#');
    if (anchor) *anchor++ = 0;
    const i32 page = help_book_find(&state->book, place.page);
    if (page < 0) return false;
    const i32 block = anchor ? help_doc_anchor_find(&state->book.pages[page].doc, anchor) : 0;
    place.block = block > 0 ? (u32)block : 0;
    // What was gone back from is forgotten.
    if (state->history_count && ++state->history_at == HELP_HISTORY_MAX) {
        memmove(state->history, state->history + 1, sizeof(state->history) - sizeof(state->history[0]));
        --state->history_at;
    }
    state->history[state->history_at] = place;
    state->history_count = state->history_at + 1;
    place_show(state, &place);
    return true;
}

static void history_step(PANEL_HELP_STATE* state, b8 is_back) {
    if (is_back ? state->history_at == 0 : state->history_at + 1 >= state->history_count) return;
    state->history_at += is_back ? (u32)-1 : 1;
    const HELP_PLACE place = state->history[state->history_at];
    place_show(state, &place);
}

static void pane_show(EDITOR* editor) {
    if (editor->has_project || editor->scene_tree) ui_dock_show(&editor->dock, EDITOR_PANE_HELP);
    else editor->help.is_on_start_screen = true;
    engine_request_redraw();
}

void panel_help_search_begin(EDITOR* editor) {
    pane_show(editor);
    editor->help.wants_focus = true;
}

void panel_help_open(EDITOR* editor, const char* link) {
    if (panel_help_go(editor, link)) pane_show(editor);
}

void panel_help_component_open(EDITOR* editor, u32 component) {
    const SCENE_TREE* tree = editor->scene_tree;
    const COMPONENT_DESC* desc = tree ? yworld_component_desc(tree->world, component) : 0;
    if (!desc) return;
    char name[HELP_LINK_MAX];
    help_component_page(desc->name, component <= tree->engine_component_count, name);
    if (panel_help_go(editor, name)) pane_show(editor);
    else ui_toast(UI_TOAST_INFO, "There is no page about this component.", 0.0f);
}

static void link_follow(EDITOR* editor, const char* link) {
    char page[HELP_LINK_MAX], anchor[HELP_LINK_MAX], whole[HELP_LINK_MAX * 2];
    if (!help_link_resolve(panel_help_page(&editor->help), link, page, anchor)) {
        // The engine can't open a browser.
        platform_clipboard_set_text(link, (u32)strlen(link));
        ui_toast(UI_TOAST_INFO, "The address is copied. Paste it into your browser.", 0.0f);
        return;
    }
    snprintf(whole, sizeof(whole), "%s%s%s", page, anchor[0] ? "#" : "", anchor);
    panel_help_go(editor, whole);
}
//END Going to pages

//START Texts
static Color color_between(Color a, Color b, f32 way) {
    Color result;
    for (u32 i = 0; i < 4; ++i) result.elements[i] = a.elements[i] + (b.elements[i] - a.elements[i]) * way;
    return result;
}

// Long texts are a little larger than the rest of the editor.
static f32 text_size(void) { return roundf(editor_sizes()->font_size * 1.15f); }

static u32 code_font_get(PANEL_HELP_STATE* state) {
    if (!state->code_font) state->code_font = ui_system_font_add(&(UI_FONT_CONFIG){.name = "JetBrainsMono", .web_family = "monospace"});
    return state->code_font == INVALID_ID ? 0 : state->code_font;
}

// There is no bold font, so what is bold is brighter than the text around it.
static const char* text_build(EDITOR* editor, const char* label, const HELP_DOC* doc, HELP_TEXT_PART part, f32 size, b8 is_strong) {
    const UI_THEME* theme = ui_theme_get();
    const u32 font = code_font_get(&editor->help);
    const Color normal = is_strong ? theme->text : color_between(theme->text, theme->text_muted, 0.35f);
    UI_TEXT_SPAN* spans = ui_frame_allocate(sizeof(UI_TEXT_SPAN) * (part.span_count + 1));
    if (!spans) return 0;
    for (u32 i = 0; i < part.span_count; ++i) {
        const HELP_SPAN* from = &doc->spans[part.first_span + i];
        const b8 is_code = (from->style & HELP_STYLE_CODE) != 0;
        spans[i] = (UI_TEXT_SPAN){
            .text = help_doc_text(doc, from->text),
            .color = from->link != HELP_NO_TEXT ? theme->accent : is_code || (from->style & HELP_STYLE_BOLD) ? theme->text : normal,
            .font_size = is_code ? size - 1.0f : size,
            .font = is_code ? font : 0,
            .link = from->link != HELP_NO_TEXT ? part.first_span + i + 1 : 0,
        };
    }
    const u32 clicked = ui_rich_text(label, spans, part.span_count);
    return clicked ? help_doc_text(doc, doc->spans[clicked - 1].link) : 0;
}

static void code_text_build(EDITOR* editor, const char* code) {
    UI_BOX* text = ui_text_selectable(ui_paragraph(code));
    text->style.font = code_font_get(&editor->help);
}

static void code_build(EDITOR* editor, const HELP_DOC* doc, const HELP_BLOCK* block) {
    const UI_THEME* theme = ui_theme_get();
    const char* code = help_doc_text(doc, doc->spans[block->text.first_span].text);
    const char* file = strstr(help_doc_text(doc, block->info), "file=");
    const b8 is_short = !file && !strchr(code, '\n');  // beside the button
    UI_BOX* frame = ui_column_begin("code");
    frame->size[UI_AXIS_X] = UI_GROW(1);
    const f32 gap = editor_sizes()->gap_small;
    frame->layout.padding = (UI_EDGES){gap * 2.5f, gap, gap, gap * 2.0f};
    frame->layout.gap = gap * 0.5f;
    frame->style.background = theme->input;
    frame->style.border_color = theme->panel_border;
    frame->style.border_width = 1.0f;
    frame->style.corner_radius = theme->corner_radius;
    UI_BOX* top = ui_row_begin("top");
    top->size[UI_AXIS_X] = UI_GROW(1);
    top->layout.cross_align = UI_ALIGN_CENTER;
    if (is_short) {
        code_text_build(editor, code);
    } else {
        UI_BOX* name = ui_label(file ? file + 5 : " ");
        name->size[UI_AXIS_X] = UI_GROW(1);
        name->style.text_color = theme->text_muted;
    }
    if (ui_button(UI_ICON_COPY " Copy")) {
        platform_clipboard_set_text(code, (u32)strlen(code));
        ui_toast(UI_TOAST_INFO, "Copied.", 0.0f);
    }
    ui_accessible_name(file ? "Copy the file" : "Copy the code");
    ui_row_end();
    if (!is_short) code_text_build(editor, code);
    ui_column_end();
}

static const char* table_build(EDITOR* editor, const HELP_DOC* doc, const HELP_BLOCK* block) {
    const UI_THEME* theme = ui_theme_get();
    const f32 font_size = editor_sizes()->font_size + 1.0f, gap = editor_sizes()->gap_small;
    if (!block->column_count || block->column_count > 8) return 0;
    // As wide as what is in them, but no column takes everything.
    UI_SIZE columns[8];
    for (u32 c = 0; c < block->column_count; ++c) {
        u32 longest = 4, longest_word = 0;
        for (u32 i = c; i < block->cell_count; i += block->column_count) {
            char text[64];
            help_doc_plain(doc, doc->cells[block->first_cell + i], text, sizeof(text));
            const u32 length = (u32)strlen(text);
            if (length > longest) longest = length;
            for (u32 at = 0, start = 0; at <= length; ++at) {
                if (text[at] && text[at] != ' ') continue;
                if (at - start > longest_word) longest_word = at - start;
                start = at + 1;
            }
        }
        columns[c] = UI_GROW((f32)(longest > 45 ? 45 : longest < 8 ? 8 : longest));
        columns[c].min = (f32)(longest_word > 16 ? 16 : longest_word) * font_size * 0.61f;  // so that short words aren't broken
    }
    const char* clicked = 0;
    UI_BOX* table = ui_column_begin("table");
    table->size[UI_AXIS_X] = UI_GROW(1);
    table->layout.gap = 0.0f;
    table->style.border_color = theme->panel_border;
    table->style.border_width = 1.0f;
    for (u32 row = 0; row * block->column_count < block->cell_count; ++row) {
        ui_push_id_u64(row);
        UI_BOX* line = ui_grid_begin("line", columns, block->column_count);
        line->size[UI_AXIS_X] = UI_GROW(1);
        line->layout.padding = (UI_EDGES){gap * 2.0f, gap, gap * 2.0f, gap};
        line->layout.gap = gap * 2.5f;
        if (row % 2 == 0) line->style.background = row ? color_between(theme->panel_background, theme->button, 0.4f) : theme->button;
        for (u32 c = 0; c < block->column_count; ++c) {
            ui_push_id_u64(c);
            const u32 cell = row * block->column_count + c;
            const HELP_TEXT_PART none = {0};
            const char* link = text_build(editor, "cell", doc, cell < block->cell_count ? doc->cells[block->first_cell + cell] : none, font_size, row == 0);
            if (link) clicked = link;
            ui_pop_id();
        }
        ui_grid_end();
        ui_pop_id();
    }
    ui_column_end();
    return clicked;
}

// Returns the link that was clicked, or 0.
static const char* block_build(EDITOR* editor, const HELP_DOC* doc, const HELP_BLOCK* block) {
    const UI_THEME* sizes = editor_sizes();
    const f32 size = text_size(), heading = sizes->font_size_heading;
    const f32 heading_sizes[] = {size, heading * 1.625f, heading * 1.25f, heading};
    const char* clicked = 0;
    switch (block->kind) {
        case HELP_BLOCK_HEADING: return text_build(editor, "heading", doc, block->text, heading_sizes[block->level < 4 ? block->level : 0], true);
        case HELP_BLOCK_CODE: code_build(editor, doc, block); return 0;
        case HELP_BLOCK_TABLE: return table_build(editor, doc, block);
        case HELP_BLOCK_ITEM: {
            UI_BOX* row = ui_row_begin("item");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.padding.left = sizes->indent * ((f32)(block->level ? block->level : 1) - 0.5f);
            row->layout.gap = sizes->gap_small * 2.0f;
            char mark[16];
            snprintf(mark, sizeof(mark), block->number ? "%u." : "\xE2\x80\xA2", block->number);
            // Made like the text beside it, so that both are on one line.
            ui_rich_text("mark", &(UI_TEXT_SPAN){.text = mark, .color = ui_theme_get()->text_muted, .font_size = size}, 1);
            ui_last_box()->size[UI_AXIS_X] = UI_FIXED(size * (block->number ? 1.33f : 0.8f));
            clicked = text_build(editor, "text", doc, block->text, size, false);
            ui_row_end();
            return clicked;
        }
        default: return text_build(editor, "text", doc, block->text, size, false);
    }
}
//END Texts

//START The page
static f32 block_height(const PANEL_HELP_STATE* state, u32 block) {
    return state->heights[block] > 0.0f ? state->heights[block] : BLOCK_ESTIMATE;
}

static void page_scroll(PANEL_HELP_STATE* state, UI_BOX* list) {
    const u32 count = (u32)darray_length(state->heights);
    HELP_PLACE* place = &state->history[state->history_at];
    if (state->target_frames) {
        f32 top = state->target.offset;
        for (u32 i = 0; i < state->target.block && i < count; ++i) top += block_height(state, i);
        ui_scroll_set(list, 0.0f, top);
        --state->target_frames;
        engine_request_redraw();
        return;
    }
    // For the way back.
    f32 left = list->scroll[UI_AXIS_Y];
    u32 block = 0;
    while (block + 1 < count && left >= block_height(state, block)) left -= block_height(state, block++);
    place->block = block;
    place->offset = left;
}

static void page_build(EDITOR* editor) {
    PANEL_HELP_STATE* state = &editor->help;
    const i32 page = help_book_find(&state->book, panel_help_page(state));
    if (page < 0) {
        // Such as a component that the project doesn't have anymore.
        editor_muted(ui_label("This page is gone."));
        return;
    }
    const HELP_DOC* doc = &state->book.pages[page].doc;
    const u32 count = (u32)darray_length(doc->blocks);
    UI_BOX* list = ui_box_from_id(ui_id_from_label("page"));
    const f32 width = list ? list->rect.w : 0.0f;
    if (!state->heights) state->heights = darray_create(f32);
    const f32 font_size = editor_sizes()->font_size, gap = editor_sizes()->gap_small;
    if (width != state->width || font_size != state->font_size || darray_length(state->heights) != count) {
        // Texts wrap elsewhere. What was at the top stays there.
        if (!state->target_frames && state->history_count) {
            state->target = state->history[state->history_at];
            state->target_frames = TARGET_FRAMES;
        }
        state->width = width;
        state->font_size = font_size;
        darray_length_set(state->heights, 0);
        for (u32 i = 0; i < count; ++i) darray_push(state->heights, 0.0f);
        engine_request_redraw();
    }
    if (list) page_scroll(state, list);

    char clicked[HELP_LINK_MAX] = "";
    const UI_VLIST_RANGE range = ui_list_begin("page", state->heights, count, BLOCK_ESTIMATE, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        const HELP_BLOCK* block = &doc->blocks[i];
        UI_BOX* row = ui_list_row_begin(i);
        const b8 is_heading = block->kind == HELP_BLOCK_HEADING, is_item = block->kind == HELP_BLOCK_ITEM;
        const b8 is_last_item = is_item && (i + 1 == count || doc->blocks[i + 1].kind != HELP_BLOCK_ITEM);
        if (row) row->layout.padding = (UI_EDGES){gap * 3.0f, is_heading && i ? gap * 3.5f : gap * 0.5f, gap * 3.0f, is_item && !is_last_item ? gap * 0.5f : gap * 2.0f};
        const char* link = block_build(editor, doc, block);
        if (link) snprintf(clicked, sizeof(clicked), "%s", link);
        ui_list_row_end();
    }
    ui_list_end();
    if (clicked[0]) link_follow(editor, clicked);
}
//END The page

//START Contents

static void contents_page_build(EDITOR* editor, u32 page) {
    const PANEL_HELP_STATE* state = &editor->help;
    const UI_THEME* theme = ui_theme_get();
    const HELP_PAGE* entry = &state->book.pages[page];
    char name[HELP_LINK_MAX];
    snprintf(name, sizeof(name), "%s", entry->name);
    const b8 is_shown = strcmp(name, panel_help_page(state)) == 0;
    const b8 is_clicked = ui_button_key(name, entry->title);
    UI_BOX* button = ui_last_box();
    button->size[UI_AXIS_X] = UI_GROW(1);
    button->layout.padding.left = button->layout.padding.right = editor_sizes()->gap_small * 2.0f;
    button->style.text_align = UI_TEXT_ALIGN_START;
    button->style.text_max_lines = 1;
    editor_quiet_style(button);
    if (is_shown) {
        button->style.background = ui_selected_background();
        button->style.text_color = theme->button_text;
    }
    if (is_clicked) panel_help_go(editor, name);
}

// The pages that a page links to, in its order. The contents are what README.md and reference/README.md say.
static void contents_links_build(EDITOR* editor, const char* from, b8 (*is_wanted)(const char* page)) {
    const HELP_BOOK* book = &editor->help.book;
    const i32 page = help_book_find(book, from);
    if (page < 0) return;
    const HELP_DOC* doc = &book->pages[page].doc;
    u64 seen[4] = {0};
    for (u32 i = 0; i < darray_length(doc->spans); ++i) {
        char target[HELP_LINK_MAX], anchor[HELP_LINK_MAX];
        if (doc->spans[i].link == HELP_NO_TEXT || !help_link_resolve(from, help_doc_text(doc, doc->spans[i].link), target, anchor) || !is_wanted(target)) continue;
        const i32 found = help_book_find(book, target);
        if (found < 0 || found >= 256 || (seen[found / 64] >> (found % 64) & 1)) continue;
        seen[found / 64] |= 1ull << (found % 64);
        contents_page_build(editor, (u32)found);
    }
}

static b8 is_guide(const char* page) { return !strchr(page, '/'); }
static b8 is_component(const char* page) { return strncmp(page, "reference/components/", 21) == 0; }
static b8 is_function_page(const char* page) { return strncmp(page, "reference/", 10) == 0 && !is_component(page); }

static void contents_build(EDITOR* editor) {
    const HELP_BOOK* book = &editor->help.book;
    UI_BOX* column = ui_scroll_begin("contents", 0.0f);
    column->size[UI_AXIS_X] = UI_FIXED(CONTENTS_WIDTH * editor_sizes()->font_size);
    column->layout.gap = 1.0f;
    ui_push_id_str("guide");
    editor_muted(ui_label("Guide"));
    contents_links_build(editor, HOME, is_guide);
    ui_pop_id();
    if (book->project_first < darray_length(book->pages)) {
        ui_push_id_str("project");
        editor_muted(ui_label("This Project"));
        for (u32 i = book->project_first; i < darray_length(book->pages); ++i) contents_page_build(editor, i);
        ui_pop_id();
    }
    ui_push_id_str("components");
    editor_muted(ui_label("Components"));
    contents_links_build(editor, "reference/README", is_component);
    ui_pop_id();
    ui_push_id_str("functions");
    editor_muted(ui_label("Functions and Types"));
    contents_links_build(editor, "reference/README", is_function_page);
    ui_pop_id();
    ui_scroll_end();
}
//END Contents

//START Searching
static void hit_open(EDITOR* editor, const HELP_HIT* hit) {
    PANEL_HELP_STATE* state = &editor->help;
    char name[HELP_LINK_MAX];
    snprintf(name, sizeof(name), "%s", state->book.pages[hit->page].name);
    const u32 block = hit->block;
    if (!panel_help_go(editor, name)) return;
    state->history[state->history_at].block = state->target.block = block;
    ui_focus_set(UI_ID_NONE);
}

static void hits_build(EDITOR* editor) {
    PANEL_HELP_STATE* state = &editor->help;
    const UI_THEME* theme = ui_theme_get();
    if (!state->hit_count) {
        editor_muted(ui_paragraph("Nothing was found. Try fewer or other words."));
        return;
    }
    i32 opened = -1;
    const UI_THEME* sizes = editor_sizes();
    const f32 gap = sizes->gap_small, title_size = text_size();
    const f32 height = ceilf((title_size + sizes->font_size) * 1.4f + gap * 3.75f);  // two lines
    const UI_VLIST_RANGE range = ui_vlist_begin("hits", state->hit_count, height, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        const HELP_HIT* hit = &state->hits[i];
        const HELP_PAGE* page = &state->book.pages[hit->page];
        ui_push_id_u64(i);
        UI_BOX* row = ui_box_begin("##hit", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_CLIP);
        if (row) {
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(height);
            row->layout.axis = UI_AXIS_Y;
            row->layout.gap = gap * 0.5f;
            row->layout.padding = (UI_EDGES){gap * 2.5f, gap * 1.5f, gap * 2.5f, gap};
            row->style.corner_radius = theme->corner_radius;
            const UI_SIGNAL signal = ui_box_signal(row);
            if (signal.clicked) opened = (i32)i;
            if (i == state->hit_selected) row->style.background = theme->button;
            if (signal.hovered) row->style.background = theme->button_hot;
            char title[400] = "", heading[256];
            if (hit->block) {
                help_doc_plain(&page->doc, page->doc.blocks[hit->block].text, heading, sizeof(heading));
                snprintf(title, sizeof(title), "%s", heading);
            }
            ui_rich_text("title", (UI_TEXT_SPAN[]){
                {.text = hit->block ? title : page->title, .color = theme->text, .font_size = title_size},
                {.text = hit->block ? "   " : "", .font_size = sizes->font_size},
                {.text = hit->block ? page->title : "", .color = theme->text_muted, .font_size = sizes->font_size}}, 3);
            ui_last_box()->style.text_max_lines = 1;
            char excerpt[256];
            help_book_excerpt(&state->book, hit, state->searched, excerpt, sizeof(excerpt));
            UI_BOX* text = ui_label(excerpt);
            text->size[UI_AXIS_X] = UI_GROW(1);
            text->style.text_max_lines = 1;
            text->style.text_color = theme->text_muted;
            ui_box_end();
        }
        ui_pop_id();
    }
    ui_vlist_end();
    if (opened >= 0) hit_open(editor, &state->hits[opened]);
}

static void search_build(EDITOR* editor) {
    PANEL_HELP_STATE* state = &editor->help;
    editor_row_icon(UI_ICON_SEARCH, ui_theme_get()->text_muted);
    const u32 result = ui_text_input("##help_search", state->search, sizeof(state->search));
    UI_BOX* input = ui_last_box();
    ui_accessible_name("Search the help");
    if (!input) return;
    input->size[UI_AXIS_X] = UI_GROW(1);
    if (state->wants_focus) {
        ui_focus_set(input->id);
        state->wants_focus = false;
    }
    if (!strings_equal(state->search, state->searched)) {
        snprintf(state->searched, sizeof(state->searched), "%s", state->search);
        state->hit_count = help_book_search(&state->book, state->search, state->hits, HELP_HITS_MAX);
        state->hit_selected = 0;
        UI_BOX* hits = ui_box_from_id(ui_id_from_label("hits"));
        if (hits) ui_scroll_set(hits, 0.0f, 0.0f);
    }
    if (ui_focus_get() == input->id || (result & UI_TEXT_INPUT_SUBMITTED)) {
        u32 count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&count);
        for (u32 i = 0; i < count; ++i) {
            if (events[i].type != UI_KEY_EVENT_KEY) continue;
            if (events[i].key == UI_KEY_DOWN && state->hit_selected + 1 < state->hit_count) ++state->hit_selected;
            else if (events[i].key == UI_KEY_UP && state->hit_selected) --state->hit_selected;
        }
        if ((result & UI_TEXT_INPUT_SUBMITTED) && state->search[0] && state->hit_count) hit_open(editor, &state->hits[state->hit_selected]);
    }
}
//END Searching

void panel_help_build(EDITOR* editor) {
    PANEL_HELP_STATE* state = &editor->help;
    book_update(editor);
    if (!state->history_count) panel_help_go(editor, HOME);

    UI_BOX* column = ui_column_begin("help");
    column->size[UI_AXIS_X] = column->size[UI_AXIS_Y] = UI_GROW(1);
    const f32 width = column->rect.w;

    UI_BOX* tools = ui_row_begin("tools");
    tools->size[UI_AXIS_X] = UI_GROW(1);
    tools->layout.cross_align = UI_ALIGN_CENTER;
    if (state->is_on_start_screen && editor_icon_button("##close", UI_ICON_X, "Back to the start screen")) state->is_on_start_screen = false;
    const UI_THEME* theme = ui_theme_get();
    if (editor_icon_button("##back", UI_ICON_ARROW_LEFT, "Back")) history_step(state, true);
    if (!state->history_at) ui_last_box()->style.text_color = theme->text_muted;
    if (editor_icon_button("##forward", UI_ICON_ARROW_RIGHT, "Forward")) history_step(state, false);
    if (state->history_at + 1 >= state->history_count) ui_last_box()->style.text_color = theme->text_muted;
    if (editor_icon_button("##home", UI_ICON_HOUSE, "The first page")) panel_help_go(editor, HOME);
    search_build(editor);
    ui_row_end();

    UI_BOX* body = ui_row_begin("body");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    if (state->search[0]) {
        UI_BOX* results = ui_column_begin("results");
        results->size[UI_AXIS_X] = results->size[UI_AXIS_Y] = UI_GROW(1);
        hits_build(editor);
        ui_column_end();
    } else {
        // Otherwise the first page is the way to all others.
        if (width >= CONTENTS_FROM_WIDTH * editor_sizes()->font_size) contents_build(editor);
        UI_BOX* page = ui_column_begin("shown");
        page->size[UI_AXIS_X] = page->size[UI_AXIS_Y] = UI_GROW(1);
        page_build(editor);
        ui_column_end();
    }
    ui_row_end();
    ui_column_end();
}
#endif  // YUI_YWMAA
