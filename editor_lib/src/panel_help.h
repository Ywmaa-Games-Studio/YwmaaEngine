#pragma once
// The Help pane: shows the pages of docs/scripting, which are in the program, and a page for each component of the project's
// library. F1 opens it, and the ? of a component in the Inspector.

#include "help_book.h"

#include <core/uuid.h>
#include <math/math_types.h>

struct EDITOR;

#define HELP_HISTORY_MAX 32
#define HELP_HITS_MAX 100

typedef struct HELP_PLACE {
    char page[HELP_LINK_MAX];
    u32 block;   // the first one that can be seen
    f32 offset;  // how much of it is above
} HELP_PLACE;

typedef struct PANEL_HELP_STATE {
    HELP_BOOK book;  // read when the pane is shown the first time
    b8 is_project_old;
    const void* world_seen;  // whose components the project's pages are about
    u32 component_count_seen;
    // Without a project there are no panes: then it is shown over the start screen.
    b8 is_on_start_screen;

    HELP_PLACE history[HELP_HISTORY_MAX];
    u32 history_count, history_at;

    f32* heights;  // darray, of the page's blocks. 0: not known yet
    f32 width, font_size;
    HELP_PLACE target;  // where to scroll, as soon as the heights are known
    u32 target_frames;

    char search[128];
    char searched[128];
    HELP_HIT hits[HELP_HITS_MAX];
    u32 hit_count;
    u32 hit_selected;
    b8 wants_focus;

    u32 code_font;  // 0: not loaded yet, INVALID_ID: there is none
} PANEL_HELP_STATE;

void panel_help_init(PANEL_HELP_STATE* state);
void panel_help_destroy(PANEL_HELP_STATE* state);
/** @brief The project's component types are others now. */
void panel_help_project_changed(PANEL_HELP_STATE* state);

/** @brief Shows the pane, ready to type what to search for. */
void panel_help_search_begin(struct EDITOR* editor);
/** @brief Shows the pane with a page. @param link "page" or "page#heading". */
void panel_help_open(struct EDITOR* editor, const char* link);
void panel_help_component_open(struct EDITOR* editor, u32 component);
/** @brief Goes to a page without showing the pane. False if there is none, and then nothing changes. */
b8 panel_help_go(struct EDITOR* editor, const char* link);
/** @brief The page that is shown, "" if there is none. */
const char* panel_help_page(const PANEL_HELP_STATE* state);
void panel_help_build(struct EDITOR* editor);
