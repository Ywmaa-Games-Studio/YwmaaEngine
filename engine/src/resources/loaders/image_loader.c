#include "image_loader.h"

#include "assets/asset_cooked.h"
#include "assets/asset_cooker.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "loader_utils.h"
#include "resources/image_decode.h"
#include "resources/image_mips.h"
#include "resources/resource_types.h"
#include "resources/text_model.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Takes pixels from malloc(), of the full size and in the right direction. 0 is a mistake too.
static b8 image_finish(IMAGE_RESOURCE_DATA* image, u8* pixels, b8 has_mips) {
    image->channel_count = 4;
    image->format = TEXTURE_FORMAT_RGBA8;
    image->mip_levels = 1;
    if (pixels && has_mips) pixels = image_mips_add(pixels, image->width, image->height, &image->mip_levels);
    image->pixels = pixels;
    return pixels != 0;
}

#ifdef YIMAGE_DECODER
static b8 picture_decode(const u8* bytes, u64 size, const IMAGE_RESOURCE_PARAMS* params, IMAGE_RESOURCE_DATA* out_image) {
    u8* pixels = image_decode(bytes, size, params->flip_y, &out_image->width, &out_image->height);
    out_image->has_transparency = pixels && image_has_transparency(pixels, out_image->width, out_image->height);
    return image_finish(out_image, pixels, params->generate_mips);
}

static b8 picture_load(const char* path, const IMAGE_RESOURCE_PARAMS* params, IMAGE_RESOURCE_DATA* out_image) {
    u64 size = 0;
    u8* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 result = bytes && picture_decode(bytes, size, params, out_image);
    if (bytes) yfree(bytes);
    return result;
}
#endif

// False if there is no such file, or it has something else than what is asked for: only pictures that aren't compressed can be
// turned upside down or get mipmaps.
static b8 cooked_load(const char* path, const IMAGE_RESOURCE_PARAMS* params, IMAGE_RESOURCE_DATA* out_image) {
    COOKED_FILE file;
    if (!asset_cooked_open(path, false, &file)) return false;
    const u8* bytes = 0;
    const COOKED_TEXTURE* texture = asset_cooked_texture(&file, &bytes);
    b8 result = false;
    if (!texture || !texture->size) {
        // Broken, or for a computer without a screen.
    } else if (texture->flags & COOKED_TEXTURE_FILE) {
#ifdef YIMAGE_DECODER
        result = picture_decode(bytes, texture->size, params, out_image);
#endif
    } else {
        const b8 is_turned = params->flip_y != ((texture->flags & COOKED_TEXTURE_FLIPPED) != 0);
        const b8 is_as_asked = !is_turned && (!params->generate_mips || texture->mip_levels == image_mip_count(texture->width, texture->height));
        out_image->width = texture->width;
        out_image->height = texture->height;
        out_image->has_transparency = (texture->flags & COOKED_TEXTURE_TRANSPARENT) != 0;
        if (is_as_asked && (texture->format == TEXTURE_FORMAT_RGBA8 || texture->format == (u32)params->format)) {
            out_image->channel_count = 4;
            out_image->format = texture->format;
            out_image->mip_levels = params->generate_mips ? texture->mip_levels : 1;
            out_image->pixels = (u8*)bytes;
            out_image->file = file.bytes;
            return true;
        }
        const u64 row_size = (u64)texture->width * 4;
        u8* pixels = texture->format == TEXTURE_FORMAT_RGBA8 ? malloc(row_size * texture->height) : 0;
        for (u32 y = 0; pixels && y < texture->height; ++y) memcpy(pixels + row_size * y, bytes + row_size * (is_turned ? texture->height - 1 - y : y), row_size);
        result = image_finish(out_image, pixels, params->generate_mips);
    }
    asset_cooked_close(&file);
    return result;
}

// A picture inside a model, which was cooked together with it. `name` has no extension.
static b8 part_load(const char* name, const IMAGE_RESOURCE_PARAMS* params, IMAGE_RESOURCE_DATA* out_image, char* out_path) {
    snprintf(out_path, VFS_PATH_MAX, "%s.%s" ASSET_COOKED_TEXTURE_EXTENSION, name, asset_target_name(asset_target_current()));
    if (cooked_load(out_path, params, out_image)) return true;
#ifdef YIMAGE_DECODER
    // As it was, for GPUs that can't read the other one.
    static const char* const extensions[] = {".png", ".jpg"};
    for (u32 i = 0; i < 2; ++i) {
        snprintf(out_path, VFS_PATH_MAX, "%s%s", name, extensions[i]);
        if (picture_load(out_path, params, out_image)) return true;
    }
#endif
    return false;
}

static b8 image_loader_load(RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !params || !out_resource) {
        return false;
    }
    static const char* const extensions[] = {".tga", ".png", ".jpg", ".bmp"};
    static const char cooked_mount[] = ASSET_COOKED_MOUNT "://";
    const IMAGE_RESOURCE_PARAMS* typed_params = params;
    out_resource->full_path = 0;
    out_resource->name = name;
    out_resource->data = 0;
    out_resource->data_size = 0;

    char path[VFS_PATH_MAX], cooked_path[VFS_PATH_MAX];
    IMAGE_RESOURCE_DATA image = {0};
    b8 result = false;
    if (text_model_picture_name_is(name)) {
        snprintf(path, sizeof(path), "%s", name);
        image.has_transparency = true;
        u8* pixels = text_model_picture_draw(name, &image.width, &image.height);
        result = image_finish(&image, pixels, typed_params->generate_mips);
    } else if (strncmp(name, cooked_mount, sizeof(cooked_mount) - 1) == 0) {
        result = part_load(name, typed_params, &image, path);
    } else if (!resource_source_find(self, name, extensions, 4, path, cooked_path)) {
        PRINT_ERROR("There is no picture called '%s'.", name);
        return false;
    } else {
#ifndef YASSETS_COOKED_ONLY
        // What isn't for a material needs no other form, so it is quicker to read it as it is.
        ASSET_COOK_RESULT cooked = {0};
        const b8 is_for_gpu = typed_params->format != TEXTURE_FORMAT_RGBA8 && typed_params->generate_mips && typed_params->flip_y;
        if (!cooked_path[0] && is_for_gpu && asset_cook_path(resource_system_cooker(), path, &cooked)) snprintf(cooked_path, sizeof(cooked_path), "%s", cooked.path);
#endif
        result = cooked_path[0] && cooked_load(cooked_path, typed_params, &image);
#ifdef YIMAGE_DECODER
        result = result || picture_load(path, typed_params, &image);
#endif
    }
    if (!result) {
#ifdef YASSETS_COOKED_ONLY
        PRINT_ERROR("The picture '%s' can't be loaded. It isn't cooked, or in another form: one that isn't for a material needs `usage = \"picture\"` in its .import file.", name);
#else
        PRINT_ERROR("The picture '%s' can't be loaded.", name);
#endif
        return false;
    }

    out_resource->full_path = string_duplicate(path);
    out_resource->data = yallocate_aligned(sizeof(IMAGE_RESOURCE_DATA), 8, MEMORY_TAG_TEXTURE);
    *(IMAGE_RESOURCE_DATA*)out_resource->data = image;
    out_resource->data_size = sizeof(IMAGE_RESOURCE_DATA);
    return true;
}

static void image_loader_unload(RESOURCE_LOADER* self, RESOURCE* resource) {
    if (resource && resource->data) {
        IMAGE_RESOURCE_DATA* image = resource->data;
        if (image->file) {
            yfree(image->file);
        } else {
            free(image->pixels);
        }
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
