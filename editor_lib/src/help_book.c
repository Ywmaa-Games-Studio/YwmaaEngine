#include "help_book.h"

#include "help_component.h"
#include "help_files.h"

#include <core/ymemory.h>
#include <data_structures/darray.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Pages
static void page_add(HELP_BOOK* book, const char* name, const char* text, u64 length) {
    HELP_PAGE page = {0};
    snprintf(page.name, sizeof(page.name), "%s", name);
    help_doc_parse(text, length, &page.doc);
    if (darray_length(page.doc.blocks)) help_doc_plain(&page.doc, page.doc.blocks[0].text, page.title, sizeof(page.title));
    darray_push(book->pages, page);
}

void help_book_open(HELP_BOOK* book) {
    if (book->pages) return;
    book->pages = darray_create(HELP_PAGE);
    for (u32 i = 0; i < help_file_count; ++i) page_add(book, help_files[i].page, help_files[i].text, help_files[i].length);
    book->project_first = help_file_count;
}

static void pages_cut(HELP_BOOK* book, u32 count) {
    for (u32 i = count; i < darray_length(book->pages); ++i) help_doc_free(&book->pages[i].doc);
    darray_length_set(book->pages, count);
}

void help_book_close(HELP_BOOK* book) {
    if (!book->pages) return;
    pages_cut(book, 0);
    darray_destroy(book->pages);
    *book = (HELP_BOOK){0};
}

void help_book_project_set(HELP_BOOK* book, const YWORLD* world, u32 engine_component_count, const char* library) {
    if (!book->pages) return;
    pages_cut(book, book->project_first);
    if (!world) return;
    char owner[160];
    snprintf(owner, sizeof(owner), "A component of this project%s%s.", library && library[0] ? ", from its library " : "", library ? library : "");
    for (COMPONENT_ID id = engine_component_count + 1; id <= yworld_component_count(world); ++id) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, id);
        if (!help_component_is_shown(desc) || yworld_component_is_detached(world, id)) continue;
        HELP_WRITER writer = {0};
        char name[HELP_LINK_MAX];
        help_component_write(&writer, desc, owner, 0);
        help_component_page(desc->name, false, name);
        page_add(book, name, writer.text, writer.length);
        yfree(writer.text);
    }
}

i32 help_book_find(const HELP_BOOK* book, const char* name) {
    if (!book->pages) return -1;
    for (u32 i = 0; i < darray_length(book->pages); ++i) if (strcmp(book->pages[i].name, name) == 0) return (i32)i;
    return -1;
}

void help_component_page(const char* component, b8 is_engine, char out_name[HELP_LINK_MAX]) {
    snprintf(out_name, HELP_LINK_MAX, is_engine ? "reference/components/%s" : "project/%s", component);
}
//END Pages

//START Searching
#define WORDS_MAX 8

typedef struct WORDS {
    char text[128];  // small letters
    const char* words[WORDS_MAX];
    u32 count;
    char all[128];   // with one space in between
} WORDS;

static char small(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static void words_split(const char* text, WORDS* out) {
    *out = (WORDS){0};
    snprintf(out->text, sizeof(out->text), "%s", text);
    for (char* at = out->text; *at;) {
        while (*at == ' ') *at++ = 0;
        if (!*at || out->count == WORDS_MAX) break;
        out->words[out->count++] = at;
        for (; *at && *at != ' '; ++at) *at = small(*at);
    }
    for (u32 i = 0; i < out->count; ++i) {
        const size_t length = strlen(out->all);
        snprintf(out->all + length, sizeof(out->all) - length, "%s%s", i ? " " : "", out->words[i]);
    }
}

// word has only small letters.
static const char* word_find(const char* text, const char* word) {
    for (; *text; ++text) {
        u32 i = 0;
        while (word[i] && small(text[i]) == word[i]) ++i;
        if (!word[i]) return text;
    }
    return 0;
}

static b8 is_same(const char* text, const char* wanted) {
    const size_t length = strlen(wanted);
    return strlen(text) == length && word_find(text, wanted) == text;
}

// What a word in a heading or title is worth.
static u32 name_score(const char* name, const char* word) {
    const char* found = word_find(name, word);
    if (!found) return 0;
    if (is_same(name, word)) return 100;
    return found == name || !isalnum((u8)found[-1]) ? 40 : 25;
}

static b8 part_has(const HELP_DOC* doc, HELP_TEXT_PART part, const char* word) {
    for (u32 i = 0; i < part.span_count; ++i) if (word_find(help_doc_text(doc, doc->spans[part.first_span + i].text), word)) return true;
    return false;
}

static b8 block_has(const HELP_DOC* doc, const HELP_BLOCK* block, const char* word) {
    if (block->kind != HELP_BLOCK_TABLE) return part_has(doc, block->text, word);
    for (u32 i = 0; i < block->cell_count; ++i) if (part_has(doc, doc->cells[block->first_cell + i], word)) return true;
    return false;
}

static int hits_compare(const void* a, const void* b) {
    const HELP_HIT *one = a, *other = b;
    if (one->score != other->score) return one->score > other->score ? -1 : 1;
    if (one->page != other->page) return one->page < other->page ? -1 : 1;
    return one->block < other->block ? -1 : 1;
}

static void hit_add(HELP_HIT* hits, u32* count, u32 capacity, HELP_HIT hit) {
    if (*count < capacity) {
        hits[(*count)++] = hit;
        return;
    }
    // Full: in place of the worst one.
    u32 worst = 0;
    for (u32 i = 1; i < capacity; ++i) if (hits_compare(&hits[i], &hits[worst]) > 0) worst = i;
    if (capacity && hits_compare(&hit, &hits[worst]) < 0) hits[worst] = hit;
}

static void page_search(const HELP_BOOK* book, u32 page_index, const WORDS* words, HELP_HIT* hits, u32* count, u32 capacity) {
    const HELP_PAGE* page = &book->pages[page_index];
    const HELP_DOC* doc = &page->doc;
    const u32 block_count = (u32)darray_length(doc->blocks);
    const b8 is_guide = strchr(page->name, '/') == 0;
    for (u32 first = 0, next; first < block_count; first = next) {
        next = first + 1;
        while (next < block_count && doc->blocks[next].kind != HELP_BLOCK_HEADING) ++next;
        char heading[256] = "";
        if (doc->blocks[first].kind == HELP_BLOCK_HEADING) help_doc_plain(doc, doc->blocks[first].text, heading, sizeof(heading));
        HELP_HIT hit = {.page = page_index, .block = first, .excerpt = HELP_NO_TEXT, .score = is_guide ? 5 : 0};
        b8 has_all = true, has_own = first == 0;
        for (u32 w = 0; w < words->count && has_all; ++w) {
            const u32 in_heading = name_score(heading, words->words[w]), in_title = name_score(page->title, words->words[w]);
            u32 in_text = HELP_NO_TEXT;
            for (u32 i = first + 1; i < next && in_text == HELP_NO_TEXT; ++i) if (block_has(doc, &doc->blocks[i], words->words[w])) in_text = i;
            has_all = in_heading || in_title || in_text != HELP_NO_TEXT;
            has_own |= in_heading || in_text != HELP_NO_TEXT;
            hit.score += in_heading + in_title / 2 + (in_text != HELP_NO_TEXT ? 4 : 0);
            if (hit.excerpt == HELP_NO_TEXT) hit.excerpt = in_text;
        }
        // Otherwise every part of a page would be found by the page's title.
        if (!has_all || !has_own) continue;
        if (is_same(heading, words->all)) hit.score += first ? 200 : 250;
        for (u32 i = first + 1; i < next && hit.excerpt == HELP_NO_TEXT; ++i) if (doc->blocks[i].kind == HELP_BLOCK_PARAGRAPH) hit.excerpt = i;
        hit_add(hits, count, capacity, hit);
    }
}

u32 help_book_search(const HELP_BOOK* book, const char* text, HELP_HIT* out_hits, u32 capacity) {
    WORDS words;
    words_split(text, &words);
    if (!book->pages || !words.count) return 0;
    u32 count = 0;
    for (u32 i = 0; i < darray_length(book->pages); ++i) page_search(book, i, &words, out_hits, &count, capacity);
    qsort(out_hits, count, sizeof(HELP_HIT), hits_compare);
    return count;
}

void help_book_excerpt(const HELP_BOOK* book, const HELP_HIT* hit, const char* text, char* out_text, u32 capacity) {
    out_text[0] = 0;
    if (hit->excerpt == HELP_NO_TEXT) return;
    const HELP_DOC* doc = &book->pages[hit->page].doc;
    const HELP_BLOCK* block = &doc->blocks[hit->excerpt];
    WORDS words;
    words_split(text, &words);
    HELP_TEXT_PART part = block->text;
    if (block->kind == HELP_BLOCK_TABLE) {
        // The row where it is.
        u32 cell = block->column_count;
        for (u32 w = 0, is_found = 0; w < words.count && !is_found; ++w) {
            for (u32 i = 0; i < block->cell_count && !is_found; ++i) if (part_has(doc, doc->cells[block->first_cell + i], words.words[w])) cell = i, is_found = 1;
        }
        u32 length = 0;
        const u32 row = cell - cell % block->column_count;
        for (u32 i = 0; i < block->column_count && row + i < block->cell_count && length + 4 < capacity; ++i) {
            if (i) length += (u32)snprintf(out_text + length, capacity - length, "  ");
            help_doc_plain(doc, doc->cells[block->first_cell + row + i], out_text + length, capacity - length);
            length += (u32)strlen(out_text + length);
        }
        return;
    }
    // From the line where it is.
    const char* from = part.span_count ? help_doc_text(doc, doc->spans[part.first_span].text) : "";
    if (block->kind != HELP_BLOCK_CODE) {
        help_doc_plain(doc, part, out_text, capacity);
    } else {
        const char* found = 0;
        for (u32 w = 0; w < words.count && !found; ++w) found = word_find(from, words.words[w]);
        while (found && found > from && found[-1] != '\n') --found;
        snprintf(out_text, capacity, "%s", found ? found + strspn(found, " ") : from);
        out_text[strcspn(out_text, "\n")] = 0;
    }
}
//END Searching
