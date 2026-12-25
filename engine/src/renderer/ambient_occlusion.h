#pragma once
#include "defines.h"

#include "renderer/renderer_types.inl"

struct SHADER;

// Darkens corners and gaps, which light from all around reaches less. Works at half size from the world's depth buffer:
// one pass looks for what is in the way of the light (GTAO), another one smooths its noise. Tonemapping multiplies the
// picture by the result. Nothing is created before it is first used.

#define AMBIENT_OCCLUSION_MAX_TARGETS 16  // as many as the frontend's HDR targets

typedef enum E_AMBIENT_OCCLUSION_PASS {
    AMBIENT_OCCLUSION_PASS_CALCULATE = 0,
    AMBIENT_OCCLUSION_PASS_SMOOTH = 1,
    AMBIENT_OCCLUSION_PASS_COUNT = 2
} E_AMBIENT_OCCLUSION_PASS;

/** @brief One of the two passes. Both write how much light arrives (r) and the distance from the viewer (g). */
typedef struct AMBIENT_OCCLUSION_STAGE {
    RENDERPASS renderpass;
    struct SHADER* shader;
    TEXTURE textures[AMBIENT_OCCLUSION_MAX_TARGETS];
    TEXTURE_MAP maps[AMBIENT_OCCLUSION_MAX_TARGETS];
    u32 instance_ids[AMBIENT_OCCLUSION_MAX_TARGETS];
    u16 source_location;
    b8 renderpass_created;
} AMBIENT_OCCLUSION_STAGE;

typedef struct AMBIENT_OCCLUSION {
    AMBIENT_OCCLUSION_STAGE stages[AMBIENT_OCCLUSION_PASS_COUNT];
    // The window's depth textures, with an ID and a generation so that backends notice new ones.
    TEXTURE depth_textures[AMBIENT_OCCLUSION_MAX_TARGETS];
    TEXTURE_MAP depth_maps[AMBIENT_OCCLUSION_MAX_TARGETS];
    u16 depth_params_location;
    u16 eye_params_location;
    u16 settings_location;
    u16 detail_location;
    u16 smooth_settings_location;
    u8 target_count;
    b8 initialized;
    b8 failed;
} AMBIENT_OCCLUSION;

/** @brief What the shader needs to get back from the depth buffer to positions. Exported for the tests. */
typedef struct AMBIENT_OCCLUSION_VIEW {
    /** @brief distance = (x * depth + y) / (z * depth + w). */
    Vector4 depth_params;
    /** @brief For each eye: position.xy = (screen.xy + zw) * xy, times the distance with a perspective projection. Screen: -1..1, y up. */
    Vector4 eye_params[RENDER_MAX_EYES];
    b8 is_perspective;
} AMBIENT_OCCLUSION_VIEW;

YAPI AMBIENT_OCCLUSION_VIEW ambient_occlusion_view_create(const RENDER_EYES* eyes);

/**
 * @brief Creates what is missing, and new textures if the size of the picture changed. Call it before the passes of a frame.
 * @return False if it can't be used.
 */
b8 ambient_occlusion_prepare(AMBIENT_OCCLUSION* occlusion, u8 target_count, u8 attachment_index, u32 picture_width, u32 picture_height);
/**
 * @brief Draws one of the passes, outside of any other renderpass. The world's depth must have been stored.
 * @param vertex_buffer A triangle over the whole screen, as for tonemapping.
 */
b8 ambient_occlusion_pass_draw(AMBIENT_OCCLUSION* occlusion, E_AMBIENT_OCCLUSION_PASS pass, u8 attachment_index, const RENDER_EYES* eyes, b8 is_foveated, struct RENDER_BUFFER* vertex_buffer);
/** @brief Shader instances are released by the shader system, which has to shut down first. */
void ambient_occlusion_destroy(AMBIENT_OCCLUSION* occlusion);
