#pragma once

#include "defines.h"

/**
 * Compressed textures, which GPUs read directly: 4x4 pixels in 16 bytes, a quarter of RGBA8.
 * PCs read BC7, phones and headsets ASTC. This encoder is only for importing. It uses only the kinds of
 * blocks with one pair of colors, and finds them for both formats in the same way: two colors, and for each pixel how far it lies
 * between them. One channel can have weights of its own (BC7's mode 5, ASTC's dual plane), which is for alpha and packed textures.
 */

/** @brief How the pixels of a texture are stored. */
typedef enum E_TEXTURE_FORMAT {
    TEXTURE_FORMAT_RGBA8 = 0,
    TEXTURE_FORMAT_BC7 = 1,
    TEXTURE_FORMAT_ASTC_4X4 = 2,
    TEXTURE_FORMAT_COUNT
} E_TEXTURE_FORMAT;

#define TEXTURE_BLOCK_DIMENSION 4u
#define TEXTURE_BLOCK_SIZE 16u

/** @brief Whether an image of this size can be compressed: the full size has to be whole blocks, which WebGPU needs. */
YINLINE b8 texture_can_compress(u32 width, u32 height) {
    return width > 0 && height > 0 && width % TEXTURE_BLOCK_DIMENSION == 0 && height % TEXTURE_BLOCK_DIMENSION == 0;
}

/** @brief Bytes of one level of this size. Compressed ones always have whole blocks. */
YAPI u64 texture_format_level_size(E_TEXTURE_FORMAT format, u32 width, u32 height);

/** @brief Bytes of the first mip_count levels, which are stored one after another. */
YAPI u64 texture_format_chain_size(E_TEXTURE_FORMAT format, u32 width, u32 height, u32 mip_count);

/** @brief Compresses 4x4 RGBA8 pixels, row by row. */
YAPI void texture_compress_block(E_TEXTURE_FORMAT format, const u8 pixels[64], u8 out_block[TEXTURE_BLOCK_SIZE]);

/**
 * @brief Compresses an RGBA8 image with its mip levels.
 * @param pixels The levels one after another, see image_mips.h.
 * @param out_blocks texture_format_chain_size() bytes.
 */
YAPI void texture_compress(E_TEXTURE_FORMAT format, const u8* pixels, u32 width, u32 height, u32 mip_count, u8* out_blocks);
