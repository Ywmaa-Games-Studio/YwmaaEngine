#pragma once
// The UI in windows besides the main one (RENDER_PACKET.windows), as a part of the UI view. Each window that changed is
// drawn once the system wants a picture of it; until then it stays marked.

#include "defines.h"
#include "renderer/renderer_types.inl"

void render_view_ui_windows_create(void);
void render_view_ui_windows_destroy(void);
void render_view_ui_windows_texture_forget(const struct TEXTURE_MAP* map);

// Before frame_begin: marks what changed, and makes what is needed to draw it. True if a window can be drawn now.
b8 render_view_ui_windows_prepare(const RENDER_PACKET* packet);
// Between frame_begin and frame_end, outside of a renderpass.
void render_view_ui_windows_draw(const RENDER_PACKET* packet, u64 frame_number);
// Is a window marked that can be drawn now? That needs a frame, also if the program has nothing new.
b8 render_view_ui_windows_waiting(void);
