#pragma once
#include "defines.h"

#include "renderer/material_shader.h"
#include "renderer/renderer_types.inl"

struct MATERIAL_PICTURE_SHADER;

// Passes of authors over the whole picture: materials whose shader has a picture() (renderer/material_shader.h). They come in
// this order, and in each of the two stages in that of their PictureEffect components:
//
//     world -> light -> bloom -> tonemapping and anti-aliasing -> display -> UI
//
// The first one of display is put into tonemapping if it can be, and the last one is drawn straight into the window, together
// with the UI. All others need an image in between, which is made when it is first used. A frame without any effects does
// nothing of this.

/** @brief The window, and each of the frontend's camera outputs. */
#define PICTURE_EFFECTS_OUTPUTS 5
#define PICTURE_EFFECTS_MAX_TARGETS 16  // as many as the frontend's HDR targets

/** @brief One of a picture's effects. */
typedef struct PICTURE_STEP {
    MATERIAL* material;
    /** @brief Among all effects of the picture. Its shader has an instance for each place. */
    u32 place;
} PICTURE_STEP;

/** @brief Who is drawn when. */
typedef struct PICTURE_PLAN {
    PICTURE_STEP light[PICTURE_EFFECTS_MAX];
    u32 light_count;
    /** @brief Together with tonemapping. Its material is 0 if there is none. */
    PICTURE_STEP fused;
    PICTURE_STEP display[PICTURE_EFFECTS_MAX];
    u32 display_count;
    b8 reads_depth;
} PICTURE_PLAN;

/** @param infos Of the shaders of the materials, in the same order. One that is 0 is left out. */
YAPI PICTURE_PLAN picture_plan_create(MATERIAL* const* materials, const MATERIAL_SHADER_INFO* const* infos, u32 count);

/** @brief What a pass draws into, and a later one reads. */
typedef struct PICTURE_IMAGE {
    TEXTURE texture;
    TEXTURE_MAP map;
    RENDER_TARGET target;
    RENDER_TARGET_ATTACHMENT attachment;
} PICTURE_IMAGE;

typedef struct PICTURE_EFFECTS {
    RENDERPASS light_pass;
    b8 has_light_pass, light_pass_failed;
    /** @brief Two for each stage, because a pass can't read what it draws into. */
    PICTURE_IMAGE light[PICTURE_EFFECTS_OUTPUTS][2];
    PICTURE_IMAGE display[PICTURE_EFFECTS_OUTPUTS][2];
    // The world's depth, with an ID of its own.
    TEXTURE depth_textures[PICTURE_EFFECTS_MAX_TARGETS];
    TEXTURE_MAP depth_maps[PICTURE_EFFECTS_MAX_TARGETS];
} PICTURE_EFFECTS;

/** @brief What the passes for light are drawn in. 0 if it can't be made. */
RENDERPASS* picture_effects_light_pass_get(PICTURE_EFFECTS* effects);

/**
 * @brief Makes the images that a stage needs, or makes them anew if the size changed. Outside of any renderpass.
 * @param pass The one that draws into them.
 * @param pass_count Of the stage that are drawn into images. The second image is only made for more than one.
 */
b8 picture_images_prepare(PICTURE_IMAGE images[2], u32 pass_count, b8 is_hdr, RENDERPASS* pass, u32 width, u32 height);

typedef struct PICTURE_SOURCE {
    TEXTURE_MAP* picture;
    /** @brief If ambient occlusion still has to be applied, otherwise 0. */
    TEXTURE_MAP* occlusion;
    const RENDER_EYES* eyes;
    u8 output_index;
} PICTURE_SOURCE;

/** @brief Whether an effect reads the depth buffer. Then picture_depth_read_begin() comes before its renderpass, and _end() after it. */
b8 picture_step_reads_depth(const PICTURE_STEP* step);
b8 picture_depth_read_begin(PICTURE_EFFECTS* effects, u8 output_index);
void picture_depth_read_end(u8 output_index);

/** @brief Draws an effect over the whole target of the renderpass that is open. @param vertex_buffer A triangle over the screen. */
b8 picture_step_draw(PICTURE_EFFECTS* effects, const PICTURE_STEP* step, const PICTURE_SOURCE* source, struct RENDER_BUFFER* vertex_buffer);

/** @brief The instance of a shader for one of the places. INVALID_ID if there is no room. @param maps All of its textures, in order. */
u32 picture_instance_get(struct MATERIAL_PICTURE_SHADER* shader, u32 place, TEXTURE_MAP** maps);

/** @brief Shader instances are released by the shader system, which has to shut down first. */
void picture_effects_destroy(PICTURE_EFFECTS* effects);
