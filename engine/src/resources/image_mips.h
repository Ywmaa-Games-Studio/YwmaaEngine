#pragma once

#include "defines.h"

/**
 * Mipmaps: smaller copies of an image, each half the size of the one before, for surfaces that are far away.
 * They are stored one after another, starting with the full image.
 */

/** @brief How many levels an image of this size has, down to 1x1. */
YAPI u32 image_mip_count(u32 width, u32 height);

/** @brief Size of one side at a level: half of the level before, but at least 1. */
YINLINE u32 image_mip_dimension(u32 size, u32 level) {
    u32 result = size >> level;
    return result > 0 ? result : 1;
}

/** @brief Bytes needed for the first mip_count levels, at 8 bits per channel. */
YAPI u64 image_mip_chain_size(u32 width, u32 height, u32 channel_count, u32 mip_count);

/**
 * @brief Fills in levels 1 to mip_count - 1 of an RGBA8 image.
 * Colors count as much as they are visible, so whatever is stored in transparent pixels doesn't bleed in.
 *
 * @param pixels image_mip_chain_size() bytes, with the full image at the start.
 */
YAPI void image_mips_generate(u8* pixels, u32 width, u32 height, u32 mip_count);

/**
 * @brief Makes room for all levels behind an RGBA8 image, and fills them in.
 * @param pixels From malloc(), and replaced.
 * @returns The new address, or 0 if there isn't enough memory, and `pixels` is free then.
 */
YAPI u8* image_mips_add(u8* pixels, u32 width, u32 height, u32* out_mip_count);

/** @brief Whether a pixel of an RGBA8 image is less than fully opaque. */
YAPI b8 image_has_transparency(const u8* pixels, u32 width, u32 height);
