#include "help_markdown.h"

#include <data_structures/darray.h>

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct LINE {
    const char* text;  // without the spaces in front
    u32 length;
    u32 indent;
} LINE;

typedef struct READER {
    const char* at;
    const char* end;
    HELP_DOC* doc;
    char* joined;  // darray: the lines of the text that is read now
} READER;

//START Lines
static b8 line_peek(const READER* reader, LINE* out_line, const char** out_next) {
    if (reader->at >= reader->end) return false;
    const char* stop = memchr(reader->at, '\n', (size_t)(reader->end - reader->at));
    *out_next = stop ? stop + 1 : reader->end;
    if (!stop) stop = reader->end;
    const char* start = reader->at;
    while (start < stop && *start == ' ') ++start;
    out_line->indent = (u32)(start - reader->at);
    while (stop > start && isspace((u8)stop[-1])) --stop;
    out_line->text = start;
    out_line->length = (u32)(stop - start);
    return true;
}

static b8 line_starts(const LINE* line, const char* with) {
    const size_t length = strlen(with);
    return line->length >= length && memcmp(line->text, with, length) == 0;
}

// How many characters stand before an item's text. 0: it isn't one.
static u32 item_mark(const LINE* line, u32* out_number) {
    *out_number = 0;
    if (line_starts(line, "- ")) return 2;
    u32 digits = 0;
    while (digits < line->length && digits < 4 && isdigit((u8)line->text[digits])) ++digits;
    if (!digits || digits + 1 >= line->length || line->text[digits] != '.' || line->text[digits + 1] != ' ') return 0;
    *out_number = (u32)strtoul(line->text, 0, 10);
    return digits + 2;
}

static u32 heading_level(const LINE* line) {
    u32 level = 0;
    while (level < line->length && level < 6 && line->text[level] == '#') ++level;
    return level && level < line->length && line->text[level] == ' ' ? level : 0;
}

// Whether a line can't be the next one of a paragraph.
static b8 line_is_other(const LINE* line) {
    u32 number;
    return !line->length || heading_level(line) || item_mark(line, &number) || line_starts(line, "```") || line->text[0] == '|' || line_starts(line, "> ");
}
//END Lines

//START Text
static u32 text_add(HELP_DOC* doc, const char* text, u32 length) {
    const u32 place = (u32)darray_length(doc->text);
    for (u32 i = 0; i < length; ++i) darray_push(doc->text, text[i]);
    darray_push(doc->text, (char)0);
    return place;
}

// Where the mark comes again, not inside `code`. 0: nowhere.
static const char* mark_find(const char* at, const char* end, const char* mark) {
    const size_t length = strlen(mark);
    for (; at + length <= end; ++at) {
        if (*at == '\\') ++at;
        else if (memcmp(at, mark, length) == 0) return at;
        else if (*at == '`') {
            const char* stop = memchr(at + 1, '`', (size_t)(end - at - 1));
            if (stop) at = stop;
        }
    }
    return 0;
}

static void spans_add(HELP_DOC* doc, const char* at, const char* end, u32 style, u32 link) {
    char* plain = darray_create(char);
#define FLUSH()                                                                                                                          \
    do {                                                                                                                                 \
        if (darray_length(plain)) darray_push(doc->spans, ((HELP_SPAN){text_add(doc, plain, (u32)darray_length(plain)), link, style})); \
        darray_clear(plain);                                                                                                             \
    } while (0)
    while (at < end) {
        const char* stop = 0;
        if (*at == '\\' && at + 1 < end && ispunct((u8)at[1])) {
            darray_push(plain, at[1]);
            at += 2;
        } else if (*at == '`' && (stop = memchr(at + 1, '`', (size_t)(end - at - 1)))) {
            FLUSH();
            darray_push(doc->spans, ((HELP_SPAN){text_add(doc, at + 1, (u32)(stop - at - 1)), link, style | HELP_STYLE_CODE}));
            at = stop + 1;
        } else if (at + 1 < end && at[0] == '*' && at[1] == '*' && (stop = mark_find(at + 2, end, "**"))) {
            FLUSH();
            spans_add(doc, at + 2, stop, style | HELP_STYLE_BOLD, link);
            at = stop + 2;
        } else if (*at == '*' && at + 1 < end && !isspace((u8)at[1]) && (stop = mark_find(at + 1, end, "*"))) {
            FLUSH();
            spans_add(doc, at + 1, stop, style | HELP_STYLE_ITALIC, link);
            at = stop + 1;
        } else if (*at == '[' && link == HELP_NO_TEXT && (stop = mark_find(at + 1, end, "](")) && memchr(stop, ')', (size_t)(end - stop))) {
            const char* link_end = memchr(stop, ')', (size_t)(end - stop));
            FLUSH();
            const u32 target = text_add(doc, stop + 2, (u32)(link_end - stop - 2));
            spans_add(doc, at + 1, stop, style, target);
            at = link_end + 1;
        } else {
            darray_push(plain, *at);
            ++at;
        }
    }
    FLUSH();
#undef FLUSH
    darray_destroy(plain);
}

static HELP_TEXT_PART part_add(HELP_DOC* doc, const char* text, u32 length) {
    HELP_TEXT_PART part = {.first_span = (u32)darray_length(doc->spans)};
    spans_add(doc, text, text + length, 0, HELP_NO_TEXT);
    part.span_count = (u32)darray_length(doc->spans) - part.first_span;
    return part;
}

// This line's text and the following ones that belong to it.
static HELP_TEXT_PART lines_add(READER* reader, const char* text, u32 length) {
    darray_clear(reader->joined);
    for (u32 i = 0; i < length; ++i) darray_push(reader->joined, text[i]);
    LINE line;
    const char* next;
    while (line_peek(reader, &line, &next) && !line_is_other(&line)) {
        darray_push(reader->joined, ' ');
        for (u32 i = 0; i < line.length; ++i) darray_push(reader->joined, line.text[i]);
        reader->at = next;
    }
    return part_add(reader->doc, reader->joined, (u32)darray_length(reader->joined));
}
//END Text

//START Blocks
static void code_read(READER* reader, const LINE* first, u32 level) {
    HELP_BLOCK block = {.kind = HELP_BLOCK_CODE, .level = level, .info = text_add(reader->doc, first->text + 3, first->length - 3)};
    darray_clear(reader->joined);
    LINE line;
    const char* next;
    while (line_peek(reader, &line, &next)) {
        reader->at = next;
        if (line_starts(&line, "```")) break;
        for (u32 i = first->indent; i < line.indent && line.length; ++i) darray_push(reader->joined, ' ');
        for (u32 i = 0; i < line.length; ++i) darray_push(reader->joined, line.text[i]);
        darray_push(reader->joined, '\n');
    }
    u32 length = (u32)darray_length(reader->joined);
    if (length) --length;  // the last end of a line
    block.text = (HELP_TEXT_PART){(u32)darray_length(reader->doc->spans), 1};
    darray_push(reader->doc->spans, ((HELP_SPAN){text_add(reader->doc, reader->joined, length), HELP_NO_TEXT, HELP_STYLE_CODE}));
    darray_push(reader->doc->blocks, block);
}

static void table_row_read(READER* reader, const LINE* line, HELP_BLOCK* table) {
    const char* at = line->text + 1;
    const char* end = line->text + line->length;
    if (end > at && end[-1] == '|') --end;
    u32 column = 0;
    while (at <= end && (!table->column_count || column < table->column_count)) {
        // As on GitHub, a | ends the cell also in `code`, and \| is one that doesn't.
        const char* stop = at;
        darray_clear(reader->joined);
        for (; stop < end && *stop != '|'; ++stop) {
            if (*stop == '\\' && stop + 1 < end && stop[1] == '|') ++stop;
            darray_push(reader->joined, *stop);
        }
        const char *first = reader->joined, *last = first + darray_length(reader->joined);
        while (first < last && *first == ' ') ++first;
        while (last > first && last[-1] == ' ') --last;
        const HELP_TEXT_PART cell = part_add(reader->doc, first, (u32)(last - first));
        darray_push(reader->doc->cells, cell);
        ++column;
        at = stop + 1;
    }
    if (!table->column_count) table->column_count = column;
    for (; column < table->column_count; ++column) darray_push(reader->doc->cells, ((HELP_TEXT_PART){0}));
    table->cell_count += table->column_count;
}

static void table_read(READER* reader, const LINE* first) {
    HELP_BLOCK table = {.kind = HELP_BLOCK_TABLE, .first_cell = (u32)darray_length(reader->doc->cells)};
    table_row_read(reader, first, &table);
    LINE line;
    const char* next;
    while (line_peek(reader, &line, &next) && line.length && line.text[0] == '|') {
        reader->at = next;
        if (!line_starts(&line, "|--") && !line_starts(&line, "| --")) table_row_read(reader, &line, &table);
    }
    darray_push(reader->doc->blocks, table);
}

void help_doc_parse(const char* markdown, u64 length, HELP_DOC* out) {
    *out = (HELP_DOC){darray_create(char), darray_create(HELP_SPAN), darray_create(HELP_BLOCK), darray_create(HELP_TEXT_PART)};
    READER reader = {.at = markdown, .end = markdown + length, .doc = out, .joined = darray_create(char)};
    // Where the texts of the lists around this place begin.
    u32 indents[8], depth = 0;
    LINE line;
    const char* next;
    while (line_peek(&reader, &line, &next)) {
        reader.at = next;
        if (!line.length) continue;
        u32 number = 0;
        const u32 mark = item_mark(&line, &number);
        while (depth && line.indent < indents[depth - 1]) --depth;
        const u32 level = heading_level(&line);
        HELP_BLOCK block = {.kind = HELP_BLOCK_PARAGRAPH, .level = depth};
        if (level) {
            block.kind = HELP_BLOCK_HEADING;
            block.level = level;
            block.text = part_add(out, line.text + level + 1, line.length - level - 1);
        } else if (mark) {
            if (depth < 8) indents[depth++] = line.indent + mark;
            block.kind = HELP_BLOCK_ITEM;
            block.level = depth;
            block.number = number;
            block.text = lines_add(&reader, line.text + mark, line.length - mark);
        } else if (line_starts(&line, "```")) {
            code_read(&reader, &line, depth);
            continue;
        } else if (line.text[0] == '|') {
            table_read(&reader, &line);
            continue;
        } else if (line_starts(&line, "> ")) {
            block.kind = HELP_BLOCK_QUOTE;
            block.text = lines_add(&reader, line.text + 2, line.length - 2);
        } else {
            block.text = lines_add(&reader, line.text, line.length);
        }
        darray_push(out->blocks, block);
    }
    darray_destroy(reader.joined);
}

void help_doc_free(HELP_DOC* doc) {
    if (doc->text) {
        darray_destroy(doc->text);
        darray_destroy(doc->spans);
        darray_destroy(doc->blocks);
        darray_destroy(doc->cells);
    }
    *doc = (HELP_DOC){0};
}

void help_doc_plain(const HELP_DOC* doc, HELP_TEXT_PART part, char* out, u32 capacity) {
    u32 length = 0;
    for (u32 i = 0; i < part.span_count; ++i) {
        for (const char* c = help_doc_text(doc, doc->spans[part.first_span + i].text); *c && length + 1 < capacity; ++c) out[length++] = *c;
    }
    while (length && ((u8)out[length - 1] & 0xC0) == 0x80 && length + 1 >= capacity) --length;  // not in the middle of a character
    out[length] = 0;
}
//END Blocks

//START Links
void help_anchor(const char* heading, char* out, u32 capacity) {
    u32 length = 0;
    for (; *heading && length + 1 < capacity; ++heading) {
        const u8 c = (u8)*heading;
        if (c == ' ') out[length++] = '-';
        else if (isalnum(c) || c == '_' || c == '-' || c >= 0x80) out[length++] = (char)tolower(c);
    }
    out[length] = 0;
}

i32 help_doc_anchor_find(const HELP_DOC* doc, const char* anchor) {
    for (u32 i = 0; doc->blocks && i < darray_length(doc->blocks); ++i) {
        if (doc->blocks[i].kind != HELP_BLOCK_HEADING) continue;
        char heading[HELP_LINK_MAX], own[HELP_LINK_MAX];
        help_doc_plain(doc, doc->blocks[i].text, heading, sizeof(heading));
        help_anchor(heading, own, sizeof(own));
        if (strcmp(own, anchor) == 0) return (i32)i;
    }
    return -1;
}

b8 help_link_resolve(const char* page, const char* link, char out_page[HELP_LINK_MAX], char out_anchor[HELP_LINK_MAX]) {
    const char* hash = strchr(link, '#');
    const size_t length = hash ? (size_t)(hash - link) : strlen(link);
    out_anchor[0] = 0;
    if (strlen(link) >= HELP_LINK_MAX || strlen(page) >= HELP_LINK_MAX || strstr(link, "://")) return false;
    if (hash) strcpy(out_anchor, hash + 1);
    strcpy(out_page, page);
    if (!length) return true;
    if (length < 4 || memcmp(link + length - 3, ".md", 3) != 0) return false;
    // From the folder of the page.
    char* folder_end = strrchr(out_page, '/');
    size_t kept = folder_end ? (size_t)(folder_end - out_page) + 1 : 0;
    const char* at = link;
    const char* end = link + length - 3;
    while (end - at >= 3 && memcmp(at, "../", 3) == 0) {
        if (!kept) return false;
        --kept;
        while (kept && out_page[kept - 1] != '/') --kept;
        at += 3;
    }
    if (kept + (size_t)(end - at) >= HELP_LINK_MAX) return false;
    memcpy(out_page + kept, at, (size_t)(end - at));
    out_page[kept + (size_t)(end - at)] = 0;
    return true;
}
//END Links
