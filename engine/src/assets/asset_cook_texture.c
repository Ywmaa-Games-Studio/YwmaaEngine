#include "asset_cook_texture.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "resources/image_decode.h"
#include "resources/image_mips.h"
#include "resources/texture_compress.h"

#include <stdlib.h>
#include <string.h>

// All materials' textures use the same format, whatever they are for: the encoder treats the channels alike.
static E_TEXTURE_FORMAT format_choose(const ASSET_COOK_TEXTURE* texture, u32 width, u32 height) {
    if (texture->is_picture || !texture_can_compress(width, height)) return TEXTURE_FORMAT_RGBA8;
    switch (texture->header.target) {
        case ASSET_TARGET_PC:
        case ASSET_TARGET_HEADLESS: return TEXTURE_FORMAT_BC7;
        case ASSET_TARGET_ANDROID:
        case ASSET_TARGET_QUEST: return TEXTURE_FORMAT_ASTC_4X4;
        default: return TEXTURE_FORMAT_RGBA8;
    }
}

b8 asset_cook_texture_write(const ASSET_COOK_TEXTURE* texture, const char* path, ASSET_MEMORY_FOOTPRINT* out_footprint) {
    const b8 is_file = texture->header.target == ASSET_TARGET_WEB, has_pixels = !is_file && texture->header.target != ASSET_TARGET_HEADLESS;
    COOKED_TEXTURE cooked = {.mip_levels = 1};
    u8* pixels = image_decode(texture->bytes, texture->size, !texture->is_picture, &cooked.width, &cooked.height);
    if (!pixels) {
        PRINT_ERROR("The picture '%s' can't be read.", texture->source_name);
        return false;
    }
    cooked.format = format_choose(texture, cooked.width, cooked.height);
    if (!texture->is_picture) {
        cooked.flags |= COOKED_TEXTURE_FLIPPED;
        cooked.mip_levels = image_mip_count(cooked.width, cooked.height);
        if (has_pixels) pixels = image_mips_add(pixels, cooked.width, cooked.height, &cooked.mip_levels);
    }
    if (!pixels) {
        PRINT_ERROR("There isn't enough memory for the mipmaps of '%s'.", texture->source_name);
        return false;
    }
    if (image_has_transparency(pixels, cooked.width, cooked.height)) cooked.flags |= COOKED_TEXTURE_TRANSPARENT;

    const u64 chain_size = texture_format_chain_size(cooked.format, cooked.width, cooked.height, cooked.mip_levels);
    if (is_file) cooked.flags = (cooked.flags & ~(u32)COOKED_TEXTURE_FLIPPED) | COOKED_TEXTURE_FILE;
    cooked.size = is_file ? texture->size : has_pixels ? chain_size : 0;
    u8* chunk = yallocate_aligned(sizeof(cooked) + cooked.size, 16, MEMORY_TAG_RESOURCE);
    memcpy(chunk, &cooked, sizeof(cooked));
    if (is_file) {
        memcpy(chunk + sizeof(cooked), texture->bytes, texture->size);
    } else if (has_pixels) {
        texture_compress(cooked.format, pixels, cooked.width, cooked.height, cooked.mip_levels, chunk + sizeof(cooked));
    }
    free(pixels);

    ASSET_COOK_FILE file = {.header = texture->header, .sources = texture->sources, .source_texts = texture->source_texts};
    ASSET_MEMORY_FOOTPRINT* footprint = &file.header.footprint;
    *footprint = (ASSET_MEMORY_FOOTPRINT){.texture_count = 1, .gpu_texture_bytes = chain_size};
    // The web makes the pixels when it loads the file.
    if (is_file) footprint->cpu_load_scratch_bytes = chain_size;
    const COOK_PART part = {.chunk = {.id = texture->header.id, .kind = COOKED_CHUNK_TEXTURE, .footprint = *footprint}, .name = "", .bytes = chunk, .size = sizeof(cooked) + cooked.size};
    char* texts = asset_cook_texts_create();
    file.header.resource.resource_type = RESOURCE_TYPE_IMAGE;
    file.header.chunk_count = 1;
    file.parts = &part;
    file.texts = &texts;
    const b8 result = asset_cook_file_write(&file, path);
    if (out_footprint) *out_footprint = file.header.footprint;
    darray_destroy(texts);
    yfree(chunk);
    return result;
}
