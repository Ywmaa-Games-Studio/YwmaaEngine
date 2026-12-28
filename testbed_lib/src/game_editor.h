#pragma once
// The editor inside the testbed, next to the running game: F7. Only in builds with -Deditor=true.

#include <defines.h>

struct TESTBED_GAME_STATE;

void game_editor_build(struct TESTBED_GAME_STATE* state);
void game_editor_destroy(struct TESTBED_GAME_STATE* state);
void game_editor_scene_detach(struct TESTBED_GAME_STATE* state);
/** @brief Closes it and lets go of the scene, so that something else can edit it. */
void game_editor_close(struct TESTBED_GAME_STATE* state);
void game_editor_code_unload(struct TESTBED_GAME_STATE* state);
void game_editor_code_load(struct TESTBED_GAME_STATE* state);
