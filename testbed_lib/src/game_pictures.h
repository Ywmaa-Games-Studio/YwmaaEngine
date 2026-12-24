#pragma once

#include <defines.h>

struct APPLICATION;

// Takes the pictures for the picture tests (--pictures=<folder>, see test/pictures/main.zig): every kind of culling
// from every viewpoint, with a camera and lights that don't move. Then come changes that need new shadows, such as the sun
// turning. Quits when it is done.

/** @brief True if the program only runs to take pictures. */
b8 game_pictures_active(void);

/** @brief Call it at the end of the update, so nothing moves the camera afterwards. */
void game_pictures_update(struct APPLICATION* game_instance);
