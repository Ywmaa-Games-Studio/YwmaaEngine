#pragma once
// Colors of the Script Code pane, as the program that the theme is like has them in its text editor.

#ifdef YUI_YWMAA
#include <scripting/yscript_analysis.h>
#include <ui/ui_types.h>

#define EDITOR_CODE_KINDS (YSCRIPT_HL_ERROR + 1)

typedef struct EDITOR_CODE_LOOK {
    Color background;
    Color gutter;          // behind the numbers of lines. Alpha 0: as the text has it
    Color text;
    Color number, number_active;  // of lines, and of the one with the caret
    Color line;            // over the one with the caret
    Color found, found_active;    // over what Find found
    Color list, list_active;      // the completions
    Color breakpoint, error, warning;
    Color executing;       // the line that runs next
    Color kinds[EDITOR_CODE_KINDS];  // by E_YSCRIPT_HIGHLIGHT_KIND. Alpha 0: text
} EDITOR_CODE_LOOK;

/** @brief For the theme that is used now. */
EDITOR_CODE_LOOK editor_code_look_get(void);
/** @brief A statement such as `if`, which Godot has in another color than the other keywords. */
Color editor_code_control_color(const EDITOR_CODE_LOOK* look);
/** @brief Of ui_icons.h, for the list of completions. */
const char* editor_code_symbol_icon(E_YSCRIPT_SYMBOL_KIND kind);
Color editor_code_symbol_color(const EDITOR_CODE_LOOK* look, E_YSCRIPT_SYMBOL_KIND kind);

#endif
