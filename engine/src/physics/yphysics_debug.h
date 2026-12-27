#pragma once
// Shows a physics world with debug lines (renderer/debug_lines.h). Like all of those, only for one frame and only from
// the main thread.

#include "physics/yphysics_types.h"

typedef struct YPHYSICS_DEBUG_STYLE {
    f32 width;            // in pixels, 0 for 1.5
    b8 overlay;           // over everything, also what is behind walls
    const Extents3D* box;  // only what is near it, 0 for all. Large meshes have more lines than a frame can show
} YPHYSICS_DEBUG_STYLE;

// Static bodies are grey, kinematic ones blue, dynamic ones orange, or green while they sleep, sensors violet. style can be 0.
YAPI void yphysics_debug_draw(YPHYSICS_WORLD world, const YPHYSICS_DEBUG_STYLE* style);
