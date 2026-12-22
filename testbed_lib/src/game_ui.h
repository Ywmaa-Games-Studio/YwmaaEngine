#pragma once

#include <defines.h>

struct TESTBED_GAME_STATE;

// Builds the testbed's UI for this frame: a settings panel and an optional stress test.
void game_ui_build(struct TESTBED_GAME_STATE* state);
