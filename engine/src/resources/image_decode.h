#pragma once

#include "defines.h"

/**
 * Reads picture files: .png, .jpg, .tga and .bmp. Programs that have only cooked files (`-Druntime-importers=false`) have no
 * decoder, except on the web, where pictures stay as they are because their pixels would be far too much to download.
 */
#if !defined(YASSETS_COOKED_ONLY) || defined(YPLATFORM_WEB)
#define YIMAGE_DECODER 1
#endif

/**
 * @brief The pixels of a picture file as RGBA8. Several threads can call it.
 * @param flip_y Begins with the lowest row.
 * @returns 0 if it isn't a picture. Free it with free().
 */
YAPI u8* image_decode(const u8* bytes, u64 size, b8 flip_y, u32* out_width, u32* out_height);

/** @brief Whether a pixel of a picture is less than fully opaque. False if it can't be read. */
YAPI b8 image_file_has_transparency(const char* path);
