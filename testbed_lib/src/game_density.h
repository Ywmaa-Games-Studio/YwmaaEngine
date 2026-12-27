#pragma once
// A window with the same widgets in both densities beside each other: Compact for a mouse, Touch for fingers.

#include <defines.h>
#include <math/math_types.h>

#ifdef YUI_YWMAA
#include <ui/ui_types.h>
#include <ui/ui_widgets.h>

// One for each density.
typedef struct GAME_DENSITY_WIDGETS {
    b8 is_on, is_checked, section_open, tree_open;
    i32 choice, quality, tab;
    u32 selected_row;
    f32 volume, number;
    char name[64];
    UI_TABLE_STATE table;
} GAME_DENSITY_WIDGETS;

typedef struct GAME_DENSITY_STATE {
    b8 open, initialized;
    Vector2 position, size;
    GAME_DENSITY_WIDGETS widgets[UI_DENSITY_COUNT];
} GAME_DENSITY_STATE;

void game_density_build(GAME_DENSITY_STATE* state);
#endif  // YUI_YWMAA
