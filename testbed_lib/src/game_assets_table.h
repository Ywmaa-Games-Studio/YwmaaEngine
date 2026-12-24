#pragma once
// A table with made-up assets, in the editor mock-up and in the Widgets window.

#include <defines.h>

#ifdef YUI_YWMAA
#include <ui/ui_widgets.h>

#define GAME_ASSET_COUNT 2000

typedef struct GAME_ASSETS_TABLE_STATE {
    b8 initialized;
    UI_TABLE_STATE table;
    u32 order[GAME_ASSET_COUNT];
    i32 selected;  // an asset, not a row
} GAME_ASSETS_TABLE_STATE;

// height 0: as high as the parent.
void game_assets_table_build(GAME_ASSETS_TABLE_STATE* state, f32 height);
#endif  // YUI_YWMAA
