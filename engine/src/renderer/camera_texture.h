#pragma once
// What a camera sees, as a texture: an editor's viewport, a mirror, a security camera, a preview.
//
// Make as many as you need, each with its own camera, scene and size. Each keeps its last picture. One of them is drawn
// again per frame, in turn, and only if what it shows changed, so a still picture costs nothing. How many are drawn per
// frame may grow later without a change for those who use them.
//
// In a frame whose window shows a world itself (render_scene_build_packet with a scene), camera textures keep their
// pictures. Lights belong to all scenes together (systems/light_system.h), unless a texture has a light of its own. Headsets
// don't show camera textures.

#include "defines.h"
#include "math/math_types.h"
#include "ui/ui_plugin.h"

struct Camera;
struct FRAME_DATA;
struct RENDER_PACKET;
struct RENDER_SCENE;

typedef struct CAMERA_TEXTURE CAMERA_TEXTURE;

typedef struct CAMERA_TEXTURE_CONFIG {
    /** @brief In pixels. 0: nothing is drawn until camera_texture_size_set(). */
    u32 width, height;
    /** @brief Both have to stay until the texture is destroyed or gets others. 0: nothing is drawn. */
    struct RENDER_SCENE* scene;
    struct Camera* camera;
    /** @brief Whether renderer/debug_lines.h appears in it. */
    b8 shows_debug_lines;
    /** @brief Only this sun shines in it, and none of the lights of the scenes: for a preview, which looks the same everywhere. */
    b8 has_own_light;
    Vector4 light_color, light_direction;
} CAMERA_TEXTURE_CONFIG;

YAPI CAMERA_TEXTURE* camera_texture_create(const CAMERA_TEXTURE_CONFIG* config);
YAPI void camera_texture_destroy(CAMERA_TEXTURE* texture);
YAPI void camera_texture_view_set(CAMERA_TEXTURE* texture, struct RENDER_SCENE* scene, struct Camera* camera);

/**
 * @brief Call it whenever the place where it is shown changes its size. The camera sees the new shape at once. The picture
 * gets its new number of pixels when the size stays the same for a few frames, so dragging a border stays smooth.
 */
YAPI void camera_texture_size_set(CAMERA_TEXTURE* texture, u32 width, u32 height);

/**
 * @brief For ui_viewport() and ui_image(). Call it in each frame that shows the texture: it isn't drawn again otherwise.
 * @return 0 until there is a first picture, one frame later.
 */
YAPI UI_TEXTURE camera_texture_ui_get(CAMERA_TEXTURE* texture);

/** @brief Draws it again although nothing seems to have changed: for changes that aren't noticed, such as to a material's values. */
YAPI void camera_texture_redraw(CAMERA_TEXTURE* texture);

/** @brief How often it was drawn. For tests and measurements. */
YAPI u64 camera_texture_draw_count_get(const CAMERA_TEXTURE* texture);

//START For the engine
/** @brief Chooses the texture to draw in this frame, if any. For a packet whose window shows no world. */
b8 camera_textures_packet_add(struct RENDER_PACKET* packet, struct FRAME_DATA* frame_data);
/** @brief Around a rebuild of the renderer. They come back with the next frame. */
void camera_textures_gpu_release_all(void);

struct RENDERPASS;
struct RENDER_TARGET;
struct TEXTURE;
/** @brief On the thread that draws: its texture in this size, and the target to draw to it. */
struct TEXTURE* camera_texture_picture_prepare(CAMERA_TEXTURE* texture, u32 width, u32 height, struct RENDERPASS* pass, struct RENDER_TARGET** out_target);
void camera_texture_drawn_set(CAMERA_TEXTURE* texture, b8 is_drawn);

/** @brief What decides whose turn it is. Exported for the tests. */
typedef struct CAMERA_TEXTURE_TURN {
    b8 is_shown;
    u64 content;        // hash of what it would show
    u64 drawn_content;  // of what it was last drawn with, 0: never
    b8 is_exact;        // drawn without objects or shadows that are a little late
} CAMERA_TEXTURE_TURN;
/**
 * @param last The one drawn last, or INVALID_ID.
 * @param out_is_waiting Whether others need a frame, too.
 * @return The one to draw now, or INVALID_ID.
 */
YAPI u32 camera_texture_turn_get(const CAMERA_TEXTURE_TURN* turns, u32 count, u32 last, b8* out_is_waiting);
//END For the engine
