#pragma once

#include "assets/asset_handle.h"
#include "math/math_types.h"
#include "renderer/ibl_baker.h"
#include "resources/resource_types.h"

/** @brief What is around the world, and the light that comes from it. An asset (systems/asset_system.h), of a .y_sky file. */
typedef struct Skybox {
    TEXTURE cubemap_texture;
    TEXTURE_MAP cubemap;
    TEXTURE irradiance_texture;
    TEXTURE_MAP irradiance_map;
    TEXTURE prefilter_texture;
    TEXTURE_MAP prefilter_map;
    /** @brief Whether it has the last two, for the light. */
    b8 ibl_baked;
    /** @brief A box to see the sky on. */
    GEOMETRY* g;
    u32 instance_id;
    /** @brief What its six pictures need on the GPU. */
    u64 picture_bytes;
    /** @brief Synced to the renderer's current frame number when the material has been applied that frame. */
    u64 render_frame_number;
} Skybox;

/** @brief Call it once the asset system runs. */
void sky_system_init(void);
/** @brief Memory on the GPU for the pictures of all skies. */
u64 sky_system_picture_bytes(u32* out_count);

/** @brief Takes part in a sky. @param name "clouds" for res://skies/clouds.y_sky, a path, or "asset://<ID>". */
YAPI SKY_HANDLE sky_acquire(const char* name);
YAPI void sky_release(SKY_HANDLE handle);
/** @brief The sky, or 0 as long as it isn't loaded. Ask again each time: it is another one after a file of it changed. */
YAPI Skybox* sky_get(SKY_HANDLE handle);
