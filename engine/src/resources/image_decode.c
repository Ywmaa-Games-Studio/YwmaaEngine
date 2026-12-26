#include "image_decode.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "resources/image_mips.h"

#define STB_IMAGE_IMPLEMENTATION
// Files are read with io/filesystem.h.
#define STBI_NO_STDIO
#include "vendor/stb_image.h"

u8* image_decode(const u8* bytes, u64 size, b8 flip_y, u32* out_width, u32* out_height) {
    i32 width = 0, height = 0, channel_count = 0;
    stbi_set_flip_vertically_on_load_thread(flip_y);
    u8* pixels = size <= 0x7FFFFFFF ? stbi_load_from_memory(bytes, (i32)size, &width, &height, &channel_count, 4) : 0;
    *out_width = (u32)width;
    *out_height = (u32)height;
    return pixels;
}

b8 image_file_has_transparency(const char* path) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;
    i32 width = 0, height = 0, channel_count = 0;
    // Most pictures say already that they have no alpha.
    if (stbi_info_from_memory(bytes, (i32)size, &width, &height, &channel_count) && (channel_count == 1 || channel_count == 3)) {
        yfree(bytes);
        return false;
    }
    u32 pixel_width = 0, pixel_height = 0;
    u8* pixels = image_decode(bytes, size, false, &pixel_width, &pixel_height);
    yfree(bytes);
    if (!pixels) {
        PRINT_WARNING("The picture '%s' can't be read.", path);
        return false;
    }
    const b8 result = image_has_transparency(pixels, pixel_width, pixel_height);
    stbi_image_free(pixels);
    return result;
}
