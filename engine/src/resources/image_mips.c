#include "image_mips.h"

#include <stdlib.h>

u32 image_mip_count(u32 width, u32 height) {
    u32 size = width > height ? width : height;
    u32 count = 1;
    while (size > 1) {
        size >>= 1;
        count++;
    }
    return count;
}

u64 image_mip_chain_size(u32 width, u32 height, u32 channel_count, u32 mip_count) {
    u64 size = 0;
    for (u32 level = 0; level < mip_count; ++level) {
        size += (u64)image_mip_dimension(width, level) * image_mip_dimension(height, level) * channel_count;
    }
    return size;
}

void image_mips_generate(u8* pixels, u32 width, u32 height, u32 mip_count) {
    const u8* source = pixels;
    for (u32 level = 1; level < mip_count; ++level) {
        u32 source_width = image_mip_dimension(width, level - 1);
        u32 source_height = image_mip_dimension(height, level - 1);
        u32 dest_width = image_mip_dimension(width, level);
        u32 dest_height = image_mip_dimension(height, level);
        u8* dest = pixels + (source - pixels) + (u64)source_width * source_height * 4;

        u8* out = dest;
        for (u32 y = 0; y < dest_height; ++y) {
            const u8* row0 = source + (u64)(y * 2) * source_width * 4;
            const u8* row1 = y * 2 + 1 < source_height ? row0 + (u64)source_width * 4 : row0;
            for (u32 x = 0; x < dest_width; ++x, out += 4) {
                u32 x0 = x * 2 * 4;
                u32 x1 = x * 2 + 1 < source_width ? x0 + 4 : x0;
                const u8* p[4] = {row0 + x0, row0 + x1, row1 + x0, row1 + x1};
                u32 alpha = (u32)p[0][3] + p[1][3] + p[2][3] + p[3][3];
                if (alpha == 0 || alpha == 4 * 255) {
                    for (u32 c = 0; c < 3; ++c) {
                        out[c] = (u8)(((u32)p[0][c] + p[1][c] + p[2][c] + p[3][c] + 2) / 4);
                    }
                } else {
                    for (u32 c = 0; c < 3; ++c) {
                        u32 sum = (u32)p[0][c] * p[0][3] + (u32)p[1][c] * p[1][3] + (u32)p[2][c] * p[2][3] + (u32)p[3][c] * p[3][3];
                        out[c] = (u8)((sum + alpha / 2) / alpha);
                    }
                }
                out[3] = (u8)((alpha + 2) / 4);
            }
        }
        source = dest;
    }
}

u8* image_mips_add(u8* pixels, u32 width, u32 height, u32* out_mip_count) {
    *out_mip_count = image_mip_count(width, height);
    u8* chain = realloc(pixels, image_mip_chain_size(width, height, 4, *out_mip_count));
    if (chain) {
        image_mips_generate(chain, width, height, *out_mip_count);
    } else {
        free(pixels);
    }
    return chain;
}

b8 image_has_transparency(const u8* pixels, u32 width, u32 height) {
    const u64 size = (u64)width * height * 4;
    for (u64 i = 3; i < size; i += 4) {
        if (pixels[i] < 255) {
            return true;
        }
    }
    return false;
}
