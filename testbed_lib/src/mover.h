#pragma once
// "Mover": a platform that goes to and fro, up and down, or around. Whoever stands on it goes along.

#include <core/game_lib.h>

b8 mover_type_register(struct YWORLD* world);
/** @brief Before each step of the physics. @param time Of the end of this step, in seconds since the start. */
void movers_step(const GAME* game, f32 time);
