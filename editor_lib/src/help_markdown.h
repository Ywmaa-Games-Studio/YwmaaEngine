#pragma once
// The pages of the Help pane (panel_help.h) and of docs/scripting/: the part of Markdown that they use, without any UI, so that
// engine/tools/docs_tool.c can check their links with the same code.
//
// Headings, paragraphs, lists, tables, code blocks and quotes; in the text **bold**, *italic*, `code`, [links](page.md#heading), and
// a backslash before a character that means itself.

#include <defines.h>

typedef enum E_HELP_BLOCK {
    HELP_BLOCK_HEADING,
    HELP_BLOCK_PARAGRAPH,
    HELP_BLOCK_ITEM,   // of a list
    HELP_BLOCK_CODE,   // one part with all lines
    HELP_BLOCK_TABLE,
    HELP_BLOCK_QUOTE,
} E_HELP_BLOCK;

typedef enum E_HELP_STYLE {
    HELP_STYLE_BOLD = 0x1,
    HELP_STYLE_ITALIC = 0x2,
    HELP_STYLE_CODE = 0x4,
} E_HELP_STYLE;

#define HELP_NO_TEXT 0xFFFFFFFFu

/** @brief A part of a text that looks the same. The texts are in HELP_DOC.text, each with its end. */
typedef struct HELP_SPAN {
    u32 text;
    u32 link;   // HELP_NO_TEXT: none. As it is in the page, see help_link_resolve
    u32 style;  // E_HELP_STYLE
} HELP_SPAN;

typedef struct HELP_TEXT_PART {
    u32 first_span, span_count;
} HELP_TEXT_PART;

typedef struct HELP_BLOCK {
    E_HELP_BLOCK kind;
    u32 level;   // of a heading, from 1. Otherwise how many lists it is in: an item of the first one has 1
    u32 number;  // of an item in a list with numbers, otherwise 0
    HELP_TEXT_PART text;
    u32 first_cell, cell_count, column_count;  // of a table, the row with the titles first
    u32 info;    // of code: what is behind the ```, such as "c file=src/my_game.c"
} HELP_BLOCK;

typedef struct HELP_DOC {
    char* text;  // the rest are darrays
    HELP_SPAN* spans;
    HELP_BLOCK* blocks;
    HELP_TEXT_PART* cells;
} HELP_DOC;

void help_doc_parse(const char* markdown, u64 length, HELP_DOC* out_doc);
/** @brief Fine if it is empty. */
void help_doc_free(HELP_DOC* doc);
static inline const char* help_doc_text(const HELP_DOC* doc, u32 text) { return text == HELP_NO_TEXT ? "" : doc->text + text; }
/** @brief Without styles and links. It is cut off if it doesn't fit. */
void help_doc_plain(const HELP_DOC* doc, HELP_TEXT_PART part, char* out_text, u32 capacity);
/** @brief The heading that a link's part behind the # means, as on GitHub. -1: there is none. */
i32 help_doc_anchor_find(const HELP_DOC* doc, const char* anchor);
/** @brief What stands behind the # for a heading. */
void help_anchor(const char* heading, char* out_anchor, u32 capacity);

#define HELP_LINK_MAX 256
/**
 * @brief Where a link goes. Pages are called by their path in docs/scripting without the ending: "reference/world".
 * @param page The page with the link.
 * @param out_anchor "" if the link goes to all of the page.
 * @returns False if it leads out of docs/scripting, such as to a web page.
 */
b8 help_link_resolve(const char* page, const char* link, char out_page[HELP_LINK_MAX], char out_anchor[HELP_LINK_MAX]);
