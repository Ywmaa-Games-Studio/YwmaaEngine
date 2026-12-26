#pragma once

#include "defines.h"
#include "renderer/renderer_types.inl"

struct Camera;
struct RENDER_SCENE;

struct LINEAR_ALLOCATOR;

b8 render_view_pick_on_create(struct RENDER_VIEW* self);
void render_view_pick_on_destroy(struct RENDER_VIEW* self);
void render_view_pick_on_resize(struct RENDER_VIEW* self, u32 width, u32 height);
b8 render_view_pick_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet);
void render_view_pick_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet);
b8 render_view_pick_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);

/**
 * @brief Where the world is shown inside the window, such as a panel with a picture of it. The pointer then picks what it
 * points at in there, and nothing outside. UI meshes are left out, because they belong to the window.
 *
 * @param rect x, y, width and height in window pixels. Without a size, the world fills the window (the default).
 */
YAPI void render_view_pick_viewport_set(struct RENDER_VIEW* self, Vector4 rect);

/**
 * @brief Finds the pixel of a picture that the pointer is on.
 *
 * @param viewport Where the picture is shown, see render_view_pick_viewport_set.
 * @param width The width of the picture in pixels.
 * @param height The height of the picture in pixels.
 * @return False if the pointer is outside.
 */
YAPI b8 render_view_pick_pixel_get(Vector4 viewport, i32 pointer_x, i32 pointer_y, u32 width, u32 height, u16* out_x, u16* out_y);

/**
 * @brief Asks what is at a point of a picture of the world, whoever shows it: a camera texture or the window. The answer
 * takes a few frames, without waiting for the GPU. A new request replaces one without an answer.
 *
 * @param camera What the picture was drawn with. It is copied.
 * @param viewport x, y, width and height of the picture. x and y are the point, in the same units.
 * @return The number to ask for the answer with, never 0.
 */
YAPI u32 render_view_pick_request(struct RENDER_SCENE* scene, struct Camera* camera, Vector4 viewport, i32 x, i32 y);
/**
 * @brief Call it every frame until it returns true.
 * @param out_id Of the instance, for render_scene_instance_from_pick(), or INVALID_ID if there is nothing.
 */
YAPI b8 render_view_pick_answer_get(u32 request, u32* out_id);
/** @brief The scene that a request is about which still needs a picture, or 0. */
struct RENDER_SCENE* render_view_pick_requested_scene_get(void);

/** @brief Fires any pending EVENT_CODE_OBJECT_HOVER_ID_CHANGED published by the Render Thread. Call on Main Thread. */
YAPI void render_view_pick_flush_events(void);

b8 render_view_pick_attachment_target_regenerate(struct RENDER_VIEW* self, u32 pass_index, struct RENDER_TARGET_ATTACHMENT* attachment);
