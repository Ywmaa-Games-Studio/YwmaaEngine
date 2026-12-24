#pragma once

#include "defines.h"
#include "renderer/renderer_types.inl"

struct LINEAR_ALLOCATOR;

b8 render_view_world_on_create(struct RENDER_VIEW* self);
void render_view_world_on_destroy(struct RENDER_VIEW* self);
void render_view_world_on_resize(struct RENDER_VIEW* self, u32 width, u32 height);
b8 render_view_world_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet);
/** @brief Picks the objects to draw again, for when the packet's matrices were changed after it was built. */
void render_view_world_packet_cull(struct RENDER_VIEW_PACKET* packet);
void render_view_world_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet);
b8 render_view_world_on_prepare(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);
b8 render_view_world_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);
