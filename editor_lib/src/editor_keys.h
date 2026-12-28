#pragma once
// Keys that mean the same in every pane, as in Blender: they are for the pane that the pointer is over. Not while something is
// typed, a menu is open or Ctrl is held, and not inside a game, whose letters move its camera.

#include <defines.h>

struct EDITOR;
struct UI_BOX;

typedef enum E_PANE_KEY {
    PANE_KEY_NONE = 0,
    PANE_KEY_FOCUS,        // F, or the numpad's point: shows what is selected
    PANE_KEY_SELECT_ALL,   // A
    PANE_KEY_SELECT_NONE,  // Alt+A
    PANE_KEY_ADD,          // Shift+A: a menu at the pointer
    PANE_KEY_MOVE,         // G
    PANE_KEY_DUPLICATE,    // Shift+D
    PANE_KEY_DELETE,       // X
    PANE_KEY_HIDE,         // H
    PANE_KEY_SHOW_ALL,     // Alt+H
    PANE_KEY_BACK,         // Alt and the arrows, as in browsers
    PANE_KEY_FORWARD,
    PANE_KEY_UP
} E_PANE_KEY;

/** @brief What was pressed in this frame, for whichever pane. */
E_PANE_KEY editor_pane_key_pressed(const struct EDITOR* editor);
/** @brief The same if it is for this pane. Call it every frame that the pane is built. @param place 0 to EDITOR_KEY_PLACES - 1, another one for each pane. */
E_PANE_KEY editor_pane_key_get(struct EDITOR* editor, const struct UI_BOX* pane, u32 place);
/** @brief The pointer is over one of the other panes that take keys, so that they aren't for one that only has the focus. */
b8 editor_pane_key_is_elsewhere(const struct EDITOR* editor);

#define EDITOR_KEY_PLACES 2
