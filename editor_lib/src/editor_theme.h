#pragma once
// How the editor looks, and how large everything in it is. Both are its own: inside a game, the game keeps its theme.
//
// Panes take every size from ui_theme_get(), through editor_sizes(), and every color from it. None has a number for something
// that is pressed or read (docs/UISystem.md, "Density: Compact and Touch").

#include <defines.h>

#include "editor_settings.h"

/**
 * @brief How much larger the windows of ui/gui.h are, such as Memory: they don't know the sizes of a theme, and a game shows
 * them, too. 1 with another UI, or in a theme without a density.
 */
f32 editor_tool_scale(void);

#ifdef YUI_YWMAA
#include <ui/ui_dock.h>
#include <ui/ui_widgets.h>

#include "panel_inspector.h"

/** @brief In lists with rows below each other. */
typedef enum E_TREE_LINES {
    TREE_LINES_NONE = 0,
    TREE_LINES_LEVELS,   // one for each level
    TREE_LINES_BRANCHES  // to each row, and down to the last one of a level
} E_TREE_LINES;

/** @brief What a theme changes besides colors and the sizes in UI_THEME. */
typedef struct EDITOR_ARRANGEMENT {
    E_UI_DOCK_TABS tabs;
    f32 pane_gap;  // between panes, 0: as always
    E_INSPECTOR_LAYOUT inspector;
    b8 has_axis_letters;  // PANEL_INSPECTOR_CONFIG
    b8 has_quiet_tools;  // buttons with only an icon have no background until they are hovered
    E_TREE_LINES tree_lines;
    Color folder;        // of folders in lists. Alpha 0: the accent
} EDITOR_ARRANGEMENT;
const EDITOR_ARRANGEMENT* editor_theme_arrangement_get(E_EDITOR_THEME look);
/** @brief For the parts below, from now on. 0: as always. Panes in a program of its own don't need it. */
void editor_theme_arrangement_use(const EDITOR_ARRANGEMENT* arrangement);

/** @brief is_light: only for EDITOR_THEME_SYSTEM, what the system wants. */
UI_THEME editor_theme_get(E_EDITOR_THEME look, b8 is_light, E_UI_DENSITY density);
/** @brief Behind the panes, darker than they are. */
Color editor_theme_backdrop(E_EDITOR_THEME look, b8 is_light);
/** @brief What Automatic means here: Touch on phones, tablets and headsets, otherwise Compact. A touch never changes it. */
E_UI_DENSITY editor_density_get(E_EDITOR_DENSITY chosen);

/** @brief The current theme. If it has no density, as in a program of its own, the sizes are those of Compact. */
const UI_THEME* editor_sizes(void);
/** @brief Of a box around several rows, such as a component: between a pane and a button. */
Color editor_card_color(void);

//START Parts of panes
/** @brief A square button with only an icon. tip is also its name for screen readers. */
b8 editor_icon_button(const char* key, const char* icon, const char* tip);
/** @brief The arrow of a row with others below it, or the eye: as high as the row, and without a background. key 0: only its place. */
b8 editor_row_button(const char* key, const char* icon, Color color);
/** @brief An icon at the start of a row. */
UI_BOX* editor_row_icon(const char* icon, Color color);
/** @brief Going through the rows from the last to the first: what editor_tree_lines_build needs. @param below 0 at the start. */
u32 editor_tree_lines_next(u32* below, u32 depth);
/** @brief In a row whose padding is depth * indent, before its arrow. */
void editor_tree_lines_build(u32 depth, u32 lines, b8 has_children);
/** @brief Of a folder's icon. */
Color editor_folder_color(void);
/** @brief Text beside a field, all of them as wide, in one line. */
UI_BOX* editor_name_label(const char* text);
/** @brief Of a row in a list: beside its icon, also if it is written in the other direction. */
UI_BOX* editor_row_name(const char* text, Color color);
/** @brief The last box becomes a button that looks like text until it is hovered. */
void editor_quiet_style(UI_BOX* box);
/** @brief Of the last box, a swatch: puts the window with its color beside the pane, so that it covers little of the scene. */
void editor_color_window_place(Vector2* position);
/** @brief A color that opens the color window. @returns True when it was pressed. */
b8 editor_swatch(const char* key, const char* name, Color color);
/** @brief Rows of a name, a field and editor_default_button(). End it with ui_grid_end. */
void editor_form_begin(const char* key);
/** @brief Not shown, it only keeps the place in the row. @returns True when it was pressed. */
b8 editor_default_button(b8 is_shown, const char* key);
/** @brief A row for the buttons at the end of a question. End it with ui_row_end. */
UI_BOX* editor_choices_begin(void);
/** @brief text_muted. box can be 0. */
UI_BOX* editor_muted(UI_BOX* box);
//END Parts of panes
#endif
