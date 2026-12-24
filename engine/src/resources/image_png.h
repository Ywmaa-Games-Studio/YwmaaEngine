#pragma once

#include "defines.h"

/**
 * @brief Writes a picture as a PNG file. It isn't compressed, which keeps the code small and fast.
 *
 * @param path The file to write. It is overwritten if it exists.
 * @param rgba The pixels, 4 bytes each, from the top row to the bottom row.
 * @param with_alpha False to leave the alpha values out.
 * @return True on success.
 */
YAPI b8 image_png_write(const char* path, u32 width, u32 height, const u8* rgba, b8 with_alpha);
