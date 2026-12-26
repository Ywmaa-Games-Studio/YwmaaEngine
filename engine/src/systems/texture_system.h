#pragma once

#include "assets/asset_handle.h"
#include "renderer/renderer_types.inl"

/**
 * The textures on the GPU. Those of files are assets (systems/asset_system.h): texture_acquire() takes part in one, and the last
 * one to release it frees it. Others belong to who made them.
 */

typedef struct TEXTURE_SYSTEM_CONFIG {
    u32 max_texture_count;
} TEXTURE_SYSTEM_CONFIG;

#define DEFAULT_TEXTURE_NAME "default"
/** @brief The default texture name. */
#define DEFAULT_DIFFUSE_TEXTURE_NAME "default_DIFF"
/** @brief The name of a texture that is all black. */
#define DEFAULT_BLACK_TEXTURE_NAME "default_BLACK"
/** @brief The default normal texture name. */
#define DEFAULT_NORMAL_TEXTURE_NAME "default_NORM"
/** @brief The default cubemap texture name. */
#define DEFAULT_CUBE_TEXTURE_NAME "default_CUBE"

b8 texture_system_init(u64* memory_requirement, void* state, void* config);
void texture_system_shutdown(void* state);

//START Textures of files
/** @brief @param name "paving" for res://textures/paving.png, a path, or "asset://<ID>". */
YAPI TEXTURE_HANDLE texture_acquire(const char* name);
YAPI void texture_release(TEXTURE_HANDLE handle);
/**
 * @brief The texture to draw with. Its address stays the same as long as somebody uses it, also when its file changes. Until it
 * is loaded, the renderer shows texture_system_get_default_for_use() in its place.
 * @returns That one if the handle isn't of a texture that is there.
 */
YAPI TEXTURE* texture_get(TEXTURE_HANDLE handle, E_TEXTURE_USE use);

/** @brief As texture_acquire(), for code that has only the name. @param auto_release False keeps it until the program ends. */
YAPI TEXTURE* texture_system_acquire(const char* name, b8 auto_release);
YAPI void texture_system_release(const char* name);
//END Textures of files

/**
 * @brief Makes a texture of an image that belongs to somebody else, such as a window.
 *
 * @param name The name of the texture.
 * @param width The texture width in pixels.
 * @param height The texture height in pixels.
 * @param channel_count The number of channels in the texture (typically 4 for RGBA)
 * @param has_transparency Indicates if the texture will have transparency.
 * @param is_writeable Indicates if the texture is writeable.
 * @param internal_data A pointer to the internal data to be set on the texture.
 * @param out_texture Holds the wrapped texture.
 */
YAPI void texture_system_wrap_internal(const char* name, u32 width, u32 height, u8 channel_count, b8 has_transparency, b8 is_writeable, void* internal_data, TEXTURE* out_texture);

/**
 * @brief Sets the internal data of a texture. Useful for replacing internal data from within the
 * renderer for wrapped textures, for example.
 *
 * @param t A pointer to the texture to be updated.
 * @param internal_data A pointer to the internal data to be set.
 * @return True on success; otherwise false.
 */
YAPI b8 texture_system_set_internal(TEXTURE* t, void* internal_data);

/**
 * @brief Resizes the given texture. May only be done on writeable textures.
 * Potentially regenerates internal data, if configured to do so.
 *
 * @param t A pointer to the texture to be resized.
 * @param width The new width in pixels.
 * @param height The new height in pixels.
 * @param regenerate_internal_data Indicates if the internal data should be regenerated.
 * @return True on success; otherwise false.
 */
YAPI b8 texture_system_resize(TEXTURE* t, u32 width, u32 height, b8 regenerate_internal_data);

YAPI TEXTURE* texture_system_get_default_texture(void);
YAPI TEXTURE* texture_system_get_default_diffuse_texture(void);
YAPI TEXTURE* texture_system_get_default_black_texture(void);
YAPI TEXTURE* texture_system_get_default_normal_texture(void);
YAPI TEXTURE* texture_system_get_default_cube_texture(void);

/** @brief What to draw with while a texture is missing or still loading. */
YAPI TEXTURE* texture_system_get_default_for_use(E_TEXTURE_USE use);

/** @brief What the textures that were loaded from images need. */
typedef struct TEXTURE_SYSTEM_STATS {
    u32 count;
    /** @brief How many of them are in a format that the GPU reads compressed, see E_TEXTURE_FORMAT. */
    u32 compressed_count;
    /** @brief Memory for their pixels, with mip levels. */
    u64 bytes;
    /** @brief How long textures were being loaded, together. */
    f32 loading_seconds;
} TEXTURE_SYSTEM_STATS;

YAPI void texture_system_stats_get(TEXTURE_SYSTEM_STATS* out_stats);
