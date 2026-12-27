#pragma once
// All pages of the Help pane, and searching in them. The pages of docs/scripting are in the program (help_files.h); those of the
// project's own components are made from its library while the editor runs. Without any UI.

#include "help_markdown.h"

#include <scene/yworld.h>

typedef struct HELP_PAGE {
    char name[HELP_LINK_MAX];  // its path without the ending: "first-steps", "reference/components/Camera", "project/SPINNER"
    char title[128];
    HELP_DOC doc;
} HELP_PAGE;

typedef struct HELP_BOOK {
    HELP_PAGE* pages;    // darray
    u32 project_first;   // from here on the project's
} HELP_BOOK;

/** @brief Reads all pages of docs/scripting, if they aren't there yet. */
void help_book_open(HELP_BOOK* book);
/** @brief Fine if it is empty. */
void help_book_close(HELP_BOOK* book);
/**
 * @brief Makes the pages of the project's own components again.
 * @param engine_component_count Types up to here are the engine's.
 * @param library Its name, for the pages. world 0: there are none.
 */
void help_book_project_set(HELP_BOOK* book, const YWORLD* world, u32 engine_component_count, const char* library);
/** @brief -1: there is none. */
i32 help_book_find(const HELP_BOOK* book, const char* name);
/** @brief The name of a component's page. It may not exist. */
void help_component_page(const char* component, b8 is_engine, char out_name[HELP_LINK_MAX]);

typedef struct HELP_HIT {
    u32 page;
    u32 block;    // the heading that it is below, 0: the page's title
    u32 excerpt;  // a block with some text, HELP_NO_TEXT: none
    u32 score;
} HELP_HIT;

/**
 * @brief Finds the parts of pages that have all words of a text, in any order and also inside of other words. The best ones first.
 * @returns How many, up to capacity.
 */
u32 help_book_search(const HELP_BOOK* book, const char* text, HELP_HIT* out_hits, u32 capacity);
/** @brief The text of a hit's excerpt, in one line. */
void help_book_excerpt(const HELP_BOOK* book, const HELP_HIT* hit, const char* text, char* out_text, u32 capacity);
