#pragma once
// A window with the widgets of ywmaa_ui that Settings doesn't show.

#include <defines.h>
#include <math/math_types.h>
#include "game_assets_table.h"

#ifdef YUI_YWMAA
typedef struct GAME_WIDGETS_STATE {
    b8 open, initialized;
    Vector2 position, size;
    i32 tab;
    //START Controls
    i32 quality;
    b8 sounds, notifications;
    b8 section_open, details_open;
    f32 progress, difficulty;
    //END Controls
    //START Windows
    b8 second_open;
    Vector2 second_position, second_size;
    //END Windows
    //START Menus
    b8 show_grid;
    i32 country;
    //END Menus
    //START Lists
    GAME_ASSETS_TABLE_STATE assets;
    f32 message_heights[500];
    //END Lists
    //START Layout
    char player[64], server[64];
    f32 port, volume;
    i32 messages;
    b8 dialog_open;
    //END Layout
    //START Style
    i32 themed_choice[2];
    char themed_text[2][64];
    b8 themed_check[2];
    f32 opacity;
    i32 faded_choice;
    //END Style
} GAME_WIDGETS_STATE;

void game_widgets_build(GAME_WIDGETS_STATE* state);
#endif  // YUI_YWMAA
