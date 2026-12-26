#pragma once

#include "defines.h"
#include "renderer/renderer_types.inl"

struct LINEAR_ALLOCATOR;
struct TEXTURE_MAP;

b8 render_view_ui_on_create(struct RENDER_VIEW* self);
void render_view_ui_on_destroy(struct RENDER_VIEW* self);
void render_view_ui_on_resize(struct RENDER_VIEW* self, u32 width, u32 height);
b8 render_view_ui_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet);
void render_view_ui_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet);
b8 render_view_ui_on_prepare(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);
b8 render_view_ui_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);
// Call it before a texture a UI drew with is destroyed. Waits for the GPU if it was drawn.
void render_view_ui_texture_forget(const struct TEXTURE_MAP* map);
/** @brief The debug lines, for a picture that has no UI. Before and in the pass that draws it. False: there are none. */
b8 render_view_ui_lines_camera_prepare(u8 output_index);
void render_view_ui_lines_camera_draw(u8 output_index);
