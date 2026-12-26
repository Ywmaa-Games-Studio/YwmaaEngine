#pragma once
// Makes the cooked file of a picture. Only for the cooker.

#include "assets/asset_cook_file.h"

typedef struct ASSET_COOK_TEXTURE {
    const char* source_name;  // For the log.
    const u8* bytes;          // The picture file.
    u64 size;
    /** @brief It is for the CPU, such as the sky and the UI: not compressed, not flipped, without mipmaps. */
    b8 is_picture;
    /** @brief As in ASSET_COOK_FILE. */
    COOKED_HEADER header;
    const COOKED_SOURCE* sources;
    const char* source_texts;
} ASSET_COOK_TEXTURE;

/**
 * @brief Several threads can call it.
 * @param out_footprint Can be 0.
 * @returns False, with an error in the log, if the picture can't be read or the file can't be written.
 */
b8 asset_cook_texture_write(const ASSET_COOK_TEXTURE* texture, const char* path, ASSET_MEMORY_FOOTPRINT* out_footprint);
