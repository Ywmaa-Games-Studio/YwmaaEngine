#pragma once

#include <defines.h>

struct TESTBED_GAME_STATE;

// Builds the testbed's UI for this frame: a settings panel and an optional stress test.
void game_ui_build(struct TESTBED_GAME_STATE* state);

/** @brief Points the scene's sun where the state's angles say. */
void game_sun_apply(struct TESTBED_GAME_STATE* state);
// With the common widgets only, so it works in any UI.
void game_graphics_settings_build(struct TESTBED_GAME_STATE* state);
