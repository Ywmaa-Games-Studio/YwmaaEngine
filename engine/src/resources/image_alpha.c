#include "image_alpha.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "resources/image_mips.h"

// The code of it is in image_loader.c, and in the tools that need it.
#define STBI_NO_STDIO
#include "vendor/stb_image.h"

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
    u8* pixels = stbi_load_from_memory(bytes, (i32)size, &width, &height, &channel_count, 4);
    yfree(bytes);
    if (!pixels) {
        PRINT_WARNING("The picture '%s' can't be read.", path);
        return false;
    }
    const b8 result = image_has_transparency(pixels, (u32)width, (u32)height);
    stbi_image_free(pixels);
    return result;
}
