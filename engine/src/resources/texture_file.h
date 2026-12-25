#pragma once

#include "defines.h"
#include "resources/resource_types.h"

/**
 * Compressed textures as files, so that an image is compressed only once. They are kept in TEXTURE_CACHE_FOLDER, one per image and
 * format, and are made again when the image has changed.
 */

/** @brief Beside the assets folder. It can be deleted at any time. */
#define TEXTURE_CACHE_FOLDER ".ywmaa/cache/textures"

/** @brief In the assets folder, for textures that were compressed while the app was built (engine/tools/texture_tool.c). */
#define TEXTURE_SHIPPED_FOLDER "textures_compressed"

/** @brief What the image looked like that a file was made of. */
typedef struct TEXTURE_FILE_SOURCE {
    u64 size;
    u64 hash;
} TEXTURE_FILE_SOURCE;

/** @brief Describes the bytes of an image file. */
YAPI TEXTURE_FILE_SOURCE texture_file_source(const u8* bytes, u64 size);

/** @brief Path of the file for an image: base/folder/name.bc7 or base/folder/name.astc. */
YAPI void texture_file_path(char* out_path, u64 path_size, const char* base, const char* folder, const char* name, E_TEXTURE_FORMAT format);

/** @brief Saves a compressed texture, and makes the folders for it. Others see either the whole file or none. */
YAPI b8 texture_file_write(const char* path, const IMAGE_RESOURCE_DATA* image, TEXTURE_FILE_SOURCE source);

/**
 * @brief Reads a compressed texture.
 * @param source The image it has to be made of, or 0 to take any.
 * @param out_image Its pixels are allocated with malloc().
 * @return false if there is no such file, or it belongs to another version of the image or of the engine.
 */
YAPI b8 texture_file_read(const char* path, E_TEXTURE_FORMAT format, const TEXTURE_FILE_SOURCE* source, IMAGE_RESOURCE_DATA* out_image);
