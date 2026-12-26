#include "image_loader.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/renderer_frontend.h"
#include "resources/image_mips.h"
#include "resources/resource_types.h"
#include "resources/texture_file.h"
#include "systems/resource_system.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "loader_utils.h"

// TODO: resource loader.
#define STB_IMAGE_IMPLEMENTATION
// Use our own filesystem.
#define STBI_NO_STDIO
#include "vendor/stb_image.h"

// Compresses an image and keeps it as a file for the next time. Its pixels are replaced.
static void image_compress(IMAGE_RESOURCE_DATA* image, E_TEXTURE_FORMAT format, const char* cache_path, TEXTURE_FILE_SOURCE source) {
    u8* blocks = STBI_MALLOC(texture_format_chain_size(format, image->width, image->height, image->mip_levels));
    if (!blocks) {
        return;
    }
    texture_compress(format, image->pixels, image->width, image->height, image->mip_levels, blocks);
    stbi_image_free(image->pixels);
    image->pixels = blocks;
    image->format = format;
    if (!texture_file_write(cache_path, image, source)) {
        PRINT_WARNING("Unable to save the compressed texture '%s', so it will be compressed again the next time.", cache_path);
    }
}

static void image_resource_data_set(RESOURCE* resource, const IMAGE_RESOURCE_DATA* image) {
    resource->data = yallocate_aligned(sizeof(IMAGE_RESOURCE_DATA), 8, MEMORY_TAG_TEXTURE);
    *(IMAGE_RESOURCE_DATA*)resource->data = *image;
    resource->data_size = sizeof(IMAGE_RESOURCE_DATA);
}

static b8 image_loader_load(RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    IMAGE_RESOURCE_PARAMS* typed_params = (IMAGE_RESOURCE_PARAMS*)params;

    // Compressed while the app was built?
    const b8 compress = typed_params->format != TEXTURE_FORMAT_RGBA8 && typed_params->generate_mips;
    char compressed_path[VFS_PATH_MAX];
    if (compress && typed_params->flip_y) {
        IMAGE_RESOURCE_DATA shipped;
        texture_file_path(compressed_path, sizeof(compressed_path), TEXTURE_SHIPPED_FOLDER, name, typed_params->format);
        if (texture_file_read(compressed_path, typed_params->format, 0, &shipped)) {
            out_resource->full_path = string_duplicate(compressed_path);
            out_resource->name = name;
            image_resource_data_set(out_resource, &shipped);
            return true;
        }
    }

    const i32 required_channel_count = 4;
    stbi_set_flip_vertically_on_load_thread(typed_params->flip_y);
    char full_file_path[VFS_PATH_MAX];

// Try different extensions.
#define IMAGE_EXTENSION_COUNT 4
    b8 found = false;
    char* extensions[IMAGE_EXTENSION_COUNT] = {".tga", ".png", ".jpg", ".bmp"};
    for (u32 i = 0; i < IMAGE_EXTENSION_COUNT; ++i) {
        if (resource_path_find(self, name, extensions[i], full_file_path) && filesystem_exists(full_file_path)) {
            found = true;
            break;
        }
    }

    // Take a copy of the resource full path and name first.
    out_resource->full_path = string_duplicate(full_file_path);
    out_resource->name = name;

    if (!found) {
        PRINT_ERROR("Image resource loader failed find file '%s' or with any supported extension.", full_file_path);
        return false;
    }

    FILE_HANDLE f;
    if (!filesystem_open(full_file_path, FILE_MODE_READ, true, &f)) {
        PRINT_ERROR("Unable to read file: %s.", full_file_path);
        filesystem_close(&f);
        return false;
    }

    u64 file_size = 0;
    if (!filesystem_size(&f, &file_size)) {
        PRINT_ERROR("Unable to get size of file: %s.", full_file_path);
        filesystem_close(&f);
        return false;
    }

    i32 width;
    i32 height;
    i32 channel_count;

    u8* raw_data = yallocate(file_size, MEMORY_TAG_TEXTURE);
    if (!raw_data) {
        PRINT_ERROR("Unable to read file '%s'.", full_file_path);
        filesystem_close(&f);
        return false;
    }

    u64 bytes_read = 0;
    b8 read_result = filesystem_read_all_bytes(&f, raw_data, &bytes_read);
    filesystem_close(&f);

    if (!read_result) {
        PRINT_ERROR("Unable to read file: '%s'", full_file_path);
        return false;
    }

    if (bytes_read != file_size) {
        PRINT_ERROR("File size if %llu does not match expected: %llu", bytes_read, file_size);
        return false;
    }

    // Compressed before?
    char cache_path[VFS_PATH_MAX];
    TEXTURE_FILE_SOURCE source = {0};
    if (compress) {
        source = texture_file_source(raw_data, file_size);
        source.hash += typed_params->flip_y;
        texture_file_path(cache_path, sizeof(cache_path), TEXTURE_CACHE_FOLDER, name, typed_params->format);
        IMAGE_RESOURCE_DATA cached;
        if (texture_file_read(cache_path, typed_params->format, &source, &cached)) {
            yfree(raw_data);
            image_resource_data_set(out_resource, &cached);
            return true;
        }
    }

    u8* data = stbi_load_from_memory(raw_data, file_size, &width, &height, &channel_count, required_channel_count);

    if (!data) {
        PRINT_ERROR("Image resource loader failed to load file '%s'.", full_file_path);
        return false;
    }

    yfree(raw_data);

    u32 mip_levels = 1;
    if (typed_params->generate_mips) {
        u32 count = image_mip_count((u32)width, (u32)height);
        u8* chain = STBI_REALLOC(data, image_mip_chain_size((u32)width, (u32)height, required_channel_count, count));
        if (chain) {
            data = chain;
            mip_levels = count;
            image_mips_generate(data, (u32)width, (u32)height, mip_levels);
        }
    }

    // TODO: Should be using an allocator here.
    IMAGE_RESOURCE_DATA* resource_data = yallocate_aligned(sizeof(IMAGE_RESOURCE_DATA), 8, MEMORY_TAG_TEXTURE);
    resource_data->pixels = data;
    resource_data->width = width;
    resource_data->height = height;
    resource_data->channel_count = required_channel_count;
    resource_data->mip_levels = mip_levels;
    resource_data->format = TEXTURE_FORMAT_RGBA8;
    resource_data->has_transparency = image_has_transparency(data, (u32)width, (u32)height);
    if (compress && texture_can_compress((u32)width, (u32)height)) {
        image_compress(resource_data, typed_params->format, cache_path, source);
    }

    out_resource->data = resource_data;
    out_resource->data_size = sizeof(IMAGE_RESOURCE_DATA);

    return true;
}

static void image_loader_unload(RESOURCE_LOADER* self, RESOURCE* resource) {
    if (resource && resource->data) {
        stbi_image_free(((IMAGE_RESOURCE_DATA*)resource->data)->pixels);
    }
    if (!resource_unload(self, resource, MEMORY_TAG_TEXTURE)) {
        PRINT_WARNING("image_loader_unload called with nullptr for self or resource.");
        return;
    }
}

RESOURCE_LOADER image_resource_loader_create(void) {
    RESOURCE_LOADER loader;
    loader.type = RESOURCE_TYPE_IMAGE;
    loader.custom_type = 0;
    loader.load = image_loader_load;
    loader.unload = image_loader_unload;
    loader.type_path = "textures";

    return loader;
}

b8 image_resource_has_transparency(const char* name) {
    char path[VFS_PATH_MAX];
    const E_TEXTURE_FORMAT format = renderer_texture_format_get();
    IMAGE_RESOURCE_DATA shipped;
    texture_file_path(path, sizeof(path), TEXTURE_SHIPPED_FOLDER, name, format);
    if (format != TEXTURE_FORMAT_RGBA8 && texture_file_read(path, format, 0, &shipped)) {
        const b8 result = shipped.has_transparency;
        stbi_image_free(shipped.pixels);
        return result;
    }
    IMAGE_RESOURCE_PARAMS params = {.format = TEXTURE_FORMAT_RGBA8};
    RESOURCE image;
    if (!resource_system_load(name, RESOURCE_TYPE_IMAGE, &params, &image)) return false;
    const b8 result = ((IMAGE_RESOURCE_DATA*)image.data)->has_transparency;
    resource_system_unload(&image);
    return result;
}
