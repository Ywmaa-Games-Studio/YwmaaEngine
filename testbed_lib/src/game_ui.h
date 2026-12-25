#pragma once

#include <defines.h>

struct TESTBED_GAME_STATE;

// Builds the testbed's UI for this frame: a settings panel and an optional stress test.
void game_ui_build(struct TESTBED_GAME_STATE* state);

/** @brief Points the scene's sun where the state's angles say. */
void game_sun_apply(struct TESTBED_GAME_STATE* state);
// With the common widgets only, so it works in any UI.
void game_graphics_settings_build(struct TESTBED_GAME_STATE* state);

#ifdef YUI_YWMAA
#include <ui/ui_types.h>
// The default dark or light theme, with everything that can be pressed high enough for a finger.
UI_THEME game_ui_theme_get(b8 is_dark);
// The user's choice in the program: it no longer follows the system.
void game_ui_theme_choose(struct TESTBED_GAME_STATE* state, b8 is_dark);
#endif
