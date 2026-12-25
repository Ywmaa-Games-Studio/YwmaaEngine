#include "texture_file.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "io/filesystem.h"
#include "resources/image_mips.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Raise it when the encoder or the mipmaps change, so that files are made again.
#define TEXTURE_FILE_VERSION 1
#define TEXTURE_FILE_MAX_DIMENSION 16384u

typedef struct TEXTURE_FILE_HEADER {
    RESOURCE_HEADER resource;
    u32 format;
    u32 width;
    u32 height;
    u32 mip_levels;
    u32 has_transparency;
    TEXTURE_FILE_SOURCE source;
} TEXTURE_FILE_HEADER;

TEXTURE_FILE_SOURCE texture_file_source(const u8* bytes, u64 size) {
    // FNV-1a over 8 bytes at a time, with a shift so that the upper bits count too.
    const u64 prime = 0x100000001b3ull;
    u64 hash = 0xcbf29ce484222325ull;
    u64 i = 0;
    for (; i + 8 <= size; i += 8) {
        u64 word;
        ycopy_memory(&word, bytes + i, 8);
        hash = (hash ^ word) * prime;
        hash ^= hash >> 32;
    }
    for (; i < size; ++i) {
        hash = (hash ^ bytes[i]) * prime;
    }
    return (TEXTURE_FILE_SOURCE){size, hash};
}

void texture_file_path(char* out_path, u64 path_size, const char* folder, const char* name, E_TEXTURE_FORMAT format) {
    // Textures outside the textures folder have a whole path as their name, "res://models/bark".
    const char* mount_end = strstr(name, "://");
    const i32 mount_length = mount_end ? (i32)(mount_end - name) : 0;
    snprintf(out_path, path_size, "%s/%.*s%s.%s", folder, mount_length, name, mount_end ? mount_end + 2 : name, format == TEXTURE_FORMAT_BC7 ? "bc7" : "astc");
}

b8 texture_file_write(const char* path, const IMAGE_RESOURCE_DATA* image, TEXTURE_FILE_SOURCE source) {
    TEXTURE_FILE_HEADER header = {0};
    header.resource.magic_number = RESOURCE_MAGIC;
    header.resource.resource_type = RESOURCE_TYPE_IMAGE;
    header.resource.version = TEXTURE_FILE_VERSION;
    header.format = image->format;
    header.width = image->width;
    header.height = image->height;
    header.mip_levels = image->mip_levels;
    header.has_transparency = image->has_transparency;
    header.source = source;

    // Under another name first. The address differs between the threads and, almost always, between programs.
    char temp_path[600];
    snprintf(temp_path, sizeof(temp_path), "%s.%llx.tmp", path, (unsigned long long)(u64)image->pixels);
    FILE_HANDLE file;
    if (!filesystem_create_parent_folders(path) || !filesystem_open(temp_path, FILE_MODE_WRITE, true, &file)) {
        return false;
    }
    u64 written = 0;
    b8 result = filesystem_write(&file, sizeof(header), &header, &written) &&
                filesystem_write(&file, texture_format_chain_size(image->format, image->width, image->height, image->mip_levels), image->pixels, &written);
    filesystem_close(&file);
    result = result && filesystem_rename(temp_path, path);
    if (!result) {
        filesystem_remove(temp_path);
    }
    return result;
}

b8 texture_file_read(const char* path, E_TEXTURE_FORMAT format, const TEXTURE_FILE_SOURCE* source, IMAGE_RESOURCE_DATA* out_image) {
    FILE_HANDLE file;
    if (!filesystem_exists(path) || !filesystem_open(path, FILE_MODE_READ, true, &file)) {
        return false;
    }
    TEXTURE_FILE_HEADER header;
    u64 file_size = 0;
    u64 bytes_read = 0;
    b8 result = filesystem_size(&file, &file_size) && filesystem_read(&file, sizeof(header), &header, &bytes_read) &&
                header.resource.magic_number == RESOURCE_MAGIC && header.resource.resource_type == RESOURCE_TYPE_IMAGE &&
                header.resource.version == TEXTURE_FILE_VERSION && header.format == (u32)format &&
                (!source || (header.source.size == source->size && header.source.hash == source->hash)) &&
                header.width > 0 && header.width <= TEXTURE_FILE_MAX_DIMENSION && header.height > 0 && header.height <= TEXTURE_FILE_MAX_DIMENSION &&
                header.mip_levels > 0 && header.mip_levels <= image_mip_count(header.width, header.height);
    u64 size = result ? texture_format_chain_size(format, header.width, header.height, header.mip_levels) : 0;
    result = result && file_size == sizeof(header) + size;
    u8* pixels = result ? malloc(size) : 0;
    result = pixels && filesystem_read(&file, size, pixels, &bytes_read);
    filesystem_close(&file);
    if (!result) {
        free(pixels);
        return false;
    }
    *out_image = (IMAGE_RESOURCE_DATA){0};
    out_image->channel_count = 4;
    out_image->width = header.width;
    out_image->height = header.height;
    out_image->mip_levels = header.mip_levels;
    out_image->format = format;
    out_image->has_transparency = header.has_transparency != 0;
    out_image->pixels = pixels;
    return true;
}
