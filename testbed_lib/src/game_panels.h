#pragma once
// UI panels in the 3D world, one per UI the testbed was built with. A headset shows them from the start.
#include <defines.h>
#include <math/math_types.h>

struct TESTBED_GAME_STATE;
struct UI_WORLD_PANEL;

typedef struct GAME_PANELS_STATE {
    b8 open;
    b8 initialized;
    b8 xr_shown;
    b8 place;  // in front of the camera, at the next build
    struct UI_WORLD_PANEL* ywmaa;
    struct UI_WORLD_PANEL* imgui;
    i32 tab;
    char text[256];
    f32 amount;
    b8 option;
    b8 xr_layer;  // UI_WORLD_PANEL_CONFIG.xr_layer of both
    u32 clicks;
} GAME_PANELS_STATE;

void game_panels_build(struct TESTBED_GAME_STATE* state);
