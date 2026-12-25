#pragma once
// A copy of what a UI draws. The instances of a plugin share the arrays of their UI_DRAW_DATA, so whatever is drawn after the
// next instance was built needs one: panels in the world, and other windows of the system.

#include "ui_plugin.h"

typedef struct UI_DRAWING {
    UI_DRAW_DATA data;
    void* memory;
    u64 capacity;  // bytes
} UI_DRAWING;

// The same for drawings that look the same, as long as the pixels of their textures are. data may be 0.
YAPI u64 ui_drawing_hash(const UI_DRAW_DATA* data);
// The memory is used again if it is big enough. False if there is none, and then the drawing is empty.
YAPI b8 ui_drawing_copy(const UI_HOST_API* api, UI_DRAWING* drawing, const UI_DRAW_DATA* data);
YAPI void ui_drawing_free(const UI_HOST_API* api, UI_DRAWING* drawing);
