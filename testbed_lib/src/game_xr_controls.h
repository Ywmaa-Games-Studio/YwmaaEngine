#pragma once

#include <defines.h>
#include <application_types.h>

/**
 * VR controller controls for the testbed (active while an XR session runs):
 * - Left thumbstick: move, relative to where the head is looking.
 * - Right thumbstick: turn left/right, fly up/down.
 * - A button or right trigger: load/unload the scene (same as the L/U keys).
 */
void game_xr_controls_update(APPLICATION* game_instance, f32 delta_time);
