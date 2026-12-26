// Apart from texture_compress.c, which programs without importers don't have.
#include "texture_compress.h"

#include "resources/image_mips.h"

u64 texture_format_level_size(E_TEXTURE_FORMAT format, u32 width, u32 height) {
    if (format == TEXTURE_FORMAT_RGBA8) {
        return (u64)width * height * 4;
    }
    return (u64)((width + 3) / TEXTURE_BLOCK_DIMENSION) * ((height + 3) / TEXTURE_BLOCK_DIMENSION) * TEXTURE_BLOCK_SIZE;
}

u64 texture_format_chain_size(E_TEXTURE_FORMAT format, u32 width, u32 height, u32 mip_count) {
    u64 size = 0;
    for (u32 level = 0; level < mip_count; ++level) {
        size += texture_format_level_size(format, image_mip_dimension(width, level), image_mip_dimension(height, level));
    }
    return size;
}
