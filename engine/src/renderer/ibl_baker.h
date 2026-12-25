#pragma once

#include "defines.h"
#include "resources/resource_types.h"

//START Precomputed IBL baking helpers (CPU-portable across Vulkan and WebGPU).
/**
 * @brief Bakes a 2D GGX split-sum BRDF integration LUT into RGBA8 (R = scale, G = bias, B = 0, A = 255).
 *
 * @param size Texture width and height in pixels (e.g. 64).
 * @param sample_count Number of Hammersley GGX samples per texel (e.g. 64).
 * @param out_rgba8 Output buffer of size (size * size * 4) bytes.
 */
YAPI void ibl_bake_brdf_lut(u32 size, u32 sample_count, u8* out_rgba8);

/**
 * @brief Bakes a diffuse irradiance cubemap and a prefiltered specular cubemap from 6 skybox face images.
 * Face order matches texture_system_acquire_cube(): +X(right), -X(left), +Y(up), -Y(down), +Z(front), -Z(back).
 *
 * @param faces_rgba8 Array of 6 pointers to source face pixel buffers.
 * @param src_w Source face width in pixels.
 * @param src_h Source face height in pixels.
 * @param src_channels Channel count per source pixel (3 or 4).
 * @param irr_size Resolution per face of the output irradiance cubemap (e.g. 16).
 * @param pref_size Resolution per face of the output prefiltered specular cubemap (e.g. 32).
 * @param pref_roughness Roughness level baked into the prefiltered cubemap (e.g. 0.45f).
 * @param out_irr_rgba8 Output buffer of size (irr_size * irr_size * 4 * 6) bytes.
 * @param out_pref_rgba8 Output buffer of size (pref_size * pref_size * 4 * 6) bytes.
 * @return True on success; otherwise false.
 */
YAPI b8 ibl_bake_cubemaps_from_faces(
    const u8* const faces_rgba8[6],
    u32 src_w,
    u32 src_h,
    u8 src_channels,
    u32 irr_size,
    u32 pref_size,
    f32 pref_roughness,
    u8* out_irr_rgba8,
    u8* out_pref_rgba8);

#define IBL_BRDF_LUT_SIZE 64
#define IBL_IRRADIANCE_SIZE 16
#define IBL_PREFILTER_SIZE 32

/** @brief The light that comes from a sky, as pixels (RGBA8) of two cubemaps. */
typedef struct IBL_SKY_LIGHT {
    char cubemap_name[TEXTURE_NAME_MAX_LENGTH];
    u8 irradiance[IBL_IRRADIANCE_SIZE * IBL_IRRADIANCE_SIZE * 4 * 6];
    u8 prefilter[IBL_PREFILTER_SIZE * IBL_PREFILTER_SIZE * 4 * 6];
} IBL_SKY_LIGHT;

/** @brief The BRDF integration LUT with IBL_BRDF_LUT_SIZE. Baked the first time and then kept, also when the renderer is rebuilt or swapped. */
YAPI const u8* ibl_brdf_lut_get(void);
/**
 * @brief The light of a sky, from the pictures of its .y_sky file. The last one is kept, also when the renderer is rebuilt or
 * swapped, so changed images are only noticed after a restart, or after another sky. Only for the main thread.
 * @return 0 if the images can't be read. Valid until the next call.
 */
YAPI const IBL_SKY_LIGHT* ibl_sky_light_get(const char* cubemap_name);
//END Precomputed IBL baking helpers (CPU-portable across Vulkan and WebGPU).
