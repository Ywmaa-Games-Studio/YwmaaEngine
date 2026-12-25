// Compresses an image while an app is built, so that it doesn't have to do that when it is first started.
//   texture_tool <bc7|astc> <image> <output>
// The output stays empty for images that can't be compressed; the engine uses the image itself then.

#include "core/logger.h"
#define YMEMORY_NO_DEBUG_MACROS
#include "core/ymemory.h"
#include "resources/image_mips.h"
#include "resources/texture_file.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#include "vendor/stb_image.h"

//START What the shared files need from the engine.
void log_output(E_LOG_LEVEL level, const char* message, ...) {
    (void)level;
    va_list arguments;
    va_start(arguments, message);
    vfprintf(stderr, message, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}
void* yzero_memory(void* block, u64 size) { return memset(block, 0, size); }
void* ycopy_memory(void* dest, const void* source, u64 size) { return memcpy(dest, source, size); }
void* yset_memory(void* dest, i32 value, u64 size) { return memset(dest, value, size); }
void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    (void)alignment;
    (void)tag;
    return calloc(1, size);
}
void yfree(void* block) { free(block); }
//END

static int fail(const char* what, const char* path) {
    fprintf(stderr, "texture_tool: %s '%s'.\n", what, path);
    return 1;
}

int main(int argument_count, char** arguments) {
    if (argument_count != 4 || (strcmp(arguments[1], "bc7") != 0 && strcmp(arguments[1], "astc") != 0)) {
        fprintf(stderr, "Usage: texture_tool <bc7|astc> <image> <output>\n");
        return 1;
    }
    const E_TEXTURE_FORMAT format = strcmp(arguments[1], "bc7") == 0 ? TEXTURE_FORMAT_BC7 : TEXTURE_FORMAT_ASTC_4X4;

    FILE* file = fopen(arguments[2], "rb");
    if (!file) {
        return fail("can't open", arguments[2]);
    }
    fseek(file, 0, SEEK_END);
    const u64 size = (u64)ftell(file);
    rewind(file);
    u8* bytes = malloc(size);
    const b8 was_read = bytes && fread(bytes, 1, size, file) == size;
    fclose(file);
    if (!was_read) {
        return fail("can't read", arguments[2]);
    }

    int width, height, channel_count;
    stbi_set_flip_vertically_on_load(true);
    u8* pixels = stbi_load_from_memory(bytes, (int)size, &width, &height, &channel_count, 4);
    if (!pixels) {
        return fail("can't decode", arguments[2]);
    }
    if (!texture_can_compress((u32)width, (u32)height)) {
        file = fopen(arguments[3], "wb");
        return file && fclose(file) == 0 ? 0 : fail("can't write", arguments[3]);
    }

    IMAGE_RESOURCE_DATA image = {.channel_count = 4, .width = (u32)width, .height = (u32)height, .format = format};
    image.mip_levels = image_mip_count(image.width, image.height);
    image.has_transparency = image_has_transparency(pixels, image.width, image.height);
    pixels = realloc(pixels, image_mip_chain_size(image.width, image.height, 4, image.mip_levels));
    image.pixels = malloc(texture_format_chain_size(format, image.width, image.height, image.mip_levels));
    if (!pixels || !image.pixels) {
        return fail("not enough memory for", arguments[2]);
    }
    image_mips_generate(pixels, image.width, image.height, image.mip_levels);
    texture_compress(format, pixels, image.width, image.height, image.mip_levels, image.pixels);
    return texture_file_write(arguments[3], &image, texture_file_source(bytes, size)) ? 0 : fail("can't write", arguments[3]);
}
