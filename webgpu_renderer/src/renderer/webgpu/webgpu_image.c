#include "webgpu_image.h"

#include "core/ymemory.h"
#include "core/logger.h"
#include "resources/image_mips.h"

// Bytes of the first mip levels of an image, with all sides of a cube.
static u32 image_size_get(const WEBGPU_IMAGE* image, E_TEXTURE_TYPE type, E_TEXTURE_FORMAT format, u8 channel_count, u32 mip_levels) {
    const u64 size = format == TEXTURE_FORMAT_RGBA8 ? image_mip_chain_size(image->width, image->height, channel_count, mip_levels)
                                                    : texture_format_chain_size(format, image->width, image->height, mip_levels);
    return (u32)size * (type == TEXTURE_TYPE_CUBE ? 6 : 1);
}

void webgpu_image_create(
    WEBGPU_CONTEXT* context,
    const char* name,
    E_TEXTURE_TYPE type,
    u32 width,
    u32 height,
    u32 mip_levels,
    u32 layer_count,
    WGPUTextureFormat format,
    //VkImageTiling tiling,
    WGPUTextureUsage usage,
    b32 create_view,
    WGPUTextureAspect view_aspect_flags,
    WEBGPU_IMAGE* out_image) {

    // Copy params
    out_image->width = width;
    out_image->height = height;
    out_image->mip_levels = mip_levels > 0 ? mip_levels : 1;
    out_image->layer_count = type == TEXTURE_TYPE_CUBE ? 6 : (type == TEXTURE_TYPE_2D_ARRAY ? YMIN(YMAX(layer_count, 1u), TEXTURE_MAX_LAYERS) : 1);
    static u32 last_serial = 0;
    out_image->serial = ++last_serial;

    // Creation info.
    WGPUTextureDescriptor texture_desc = {0};
    texture_desc.nextInChain = NULL;
    texture_desc.label = (WGPUStringView){name, name ? string_length(name) : 0};
    texture_desc.size.width = width;
    texture_desc.size.height = height;
    texture_desc.format = format;
    texture_desc.usage = usage;
    texture_desc.dimension = WGPUTextureDimension_2D;  // Also for cubes, there is no cube image type.
    texture_desc.size.depthOrArrayLayers = out_image->layer_count;
    
    texture_desc.mipLevelCount = out_image->mip_levels;
    texture_desc.sampleCount = 1;
    texture_desc.viewFormatCount = 1;
    texture_desc.viewFormats = &format;
    
    out_image->handle = wgpuDeviceCreateTexture(context->device, &texture_desc);

    // Create view
    if (create_view) {
        out_image->view = 0;
        yzero_memory(out_image->layer_views, sizeof(out_image->layer_views));
        webgpu_image_view_create(name, type, format, usage, out_image, view_aspect_flags);
    }
}

void webgpu_image_view_create(
    const char* name,
    E_TEXTURE_TYPE type,
    WGPUTextureFormat format,
    WGPUTextureUsage usage,
    WEBGPU_IMAGE* image,
    WGPUTextureAspect aspect_flags) {

    WGPUTextureViewDescriptor texture_view_desc = {0};
    texture_view_desc.aspect = aspect_flags;
    texture_view_desc.label = (WGPUStringView){name, name ? string_length(name) : 0};
    // TODO: Make configurable
    texture_view_desc.baseArrayLayer = 0;
    texture_view_desc.baseMipLevel = 0;
    texture_view_desc.mipLevelCount = YMAX(image->mip_levels, 1);
    switch (type) {
        default:
        case TEXTURE_TYPE_2D:
            texture_view_desc.arrayLayerCount = 1;
            texture_view_desc.dimension = WGPUTextureViewDimension_2D;
            break;
        case TEXTURE_TYPE_CUBE:
            texture_view_desc.arrayLayerCount = 6;
            texture_view_desc.dimension = WGPUTextureViewDimension_Cube;
            break;
        case TEXTURE_TYPE_2D_ARRAY:
            texture_view_desc.arrayLayerCount = image->layer_count;
            texture_view_desc.dimension = WGPUTextureViewDimension_2DArray;
            break;
    }
    texture_view_desc.format = format;
#ifdef YPLATFORM_WEB
    texture_view_desc.usage = WGPUTextureUsage_None;
#else
    texture_view_desc.usage = usage;
#endif
    image->view = wgpuTextureCreateView(image->handle, &texture_view_desc);

    for (u32 i = 0; type == TEXTURE_TYPE_2D_ARRAY && i < image->layer_count; ++i) {
        texture_view_desc.baseArrayLayer = i;
        texture_view_desc.arrayLayerCount = 1;
        texture_view_desc.dimension = WGPUTextureViewDimension_2D;
        image->layer_views[i] = wgpuTextureCreateView(image->handle, &texture_view_desc);
    }
}

void webgpu_image_copy_from_buffer(
    WEBGPU_CONTEXT* context,
    E_TEXTURE_TYPE type,
    E_TEXTURE_FORMAT format,
    WEBGPU_IMAGE* image,
    const void* data,
    u8 bytes_per_pixel
    ) {
    context->has_queued_uploads = true;
    // Arguments telling how the C side pixel memory is laid out
    WGPUTexelCopyBufferLayout source;
    source.offset = 0;
    source.bytesPerRow = bytes_per_pixel * image->width;
    source.rowsPerImage = image->height;

    WGPUExtent3D size;
    size.width = image->width;
    size.height = image->height;
    size.depthOrArrayLayers = 1;

    // Cube textures only have the full size.
    const u32 mip_levels = type == TEXTURE_TYPE_CUBE ? 1 : YMAX(image->mip_levels, 1);
    const u32 required_buffer_size = image_size_get(image, type, format, bytes_per_pixel, mip_levels);
    
    // Arguments telling which part of the texture we upload to
    // (together with the last argument of writeTexture)
    WGPUTexelCopyTextureInfo destination;
    destination.texture = image->handle;
    destination.mipLevel = 0;
    destination.origin.x = 0; // equivalent of the offset argument of Queue::writeBuffer
    destination.origin.y = 0; // equivalent of the offset argument of Queue::writeBuffer
    destination.origin.z = 0; // equivalent of the offset argument of Queue::writeBuffer
    destination.aspect = WGPUTextureAspect_All; // only relevant for depth/Stencil textures
    switch (type)
    {
        default:
        case TEXTURE_TYPE_2D:
            // The mip levels are one after another in data.
            for (u32 level = 0; level < mip_levels; ++level) {
                size.width = image_mip_dimension(image->width, level);
                size.height = image_mip_dimension(image->height, level);
                source.bytesPerRow = bytes_per_pixel * size.width;
                source.rowsPerImage = size.height;
                if (format != TEXTURE_FORMAT_RGBA8) {
                    // Rows of blocks, which the small levels only fill in part.
                    source.rowsPerImage = (size.height + TEXTURE_BLOCK_DIMENSION - 1) / TEXTURE_BLOCK_DIMENSION;
                    source.bytesPerRow = (size.width + TEXTURE_BLOCK_DIMENSION - 1) / TEXTURE_BLOCK_DIMENSION * TEXTURE_BLOCK_SIZE;
                    size.width = source.bytesPerRow / TEXTURE_BLOCK_SIZE * TEXTURE_BLOCK_DIMENSION;
                    size.height = source.rowsPerImage * TEXTURE_BLOCK_DIMENSION;
                }
                destination.mipLevel = level;
                wgpuQueueWriteTexture(context->queue, &destination, data, required_buffer_size, &source, &size);
                source.offset += (u64)source.bytesPerRow * source.rowsPerImage;
            }
            break;
        case TEXTURE_TYPE_CUBE:
            for (uint32_t layer = 0; layer < 6; ++layer) {
                source.offset = layer * (image->width * image->height * bytes_per_pixel);
                destination.origin.z = layer;
                wgpuQueueWriteTexture(context->queue, &destination, data, required_buffer_size, &source, &size);
            }
            break;
    }
    yallocate_report(required_buffer_size, MEMORY_TAG_GPU_LOCAL);
}

void webgpu_image_copy_to_buffer(
    E_TEXTURE_TYPE type,
    WEBGPU_IMAGE* image,
    u8 bytes_per_pixel,
    WGPUBuffer buffer,
    WGPUCommandEncoder* command_encoder) {
    
    WGPUTexelCopyTextureInfo source = (WGPUTexelCopyTextureInfo){
            .texture = image->handle,
            .mipLevel = 0,
            .origin = {0, 0, 0},
            .aspect = WGPUTextureAspect_All
    };

    WGPUTexelCopyBufferInfo destination = (WGPUTexelCopyBufferInfo){
            .buffer = buffer,
            .layout = {
                .offset = 0,
                .bytesPerRow = image->width * bytes_per_pixel,
                .rowsPerImage = image->height
            }
    };


    WGPUExtent3D size = (WGPUExtent3D){
            .width = image->width,
            .height = image->height,
            .depthOrArrayLayers = 1
    };

    switch (type)
    {
        default:
        case TEXTURE_TYPE_2D:
            wgpuCommandEncoderCopyTextureToBuffer(
                *command_encoder,
                &source,
                &destination,
                &size
            );
            break;
        case TEXTURE_TYPE_CUBE:
            for (uint32_t layer = 0; layer < 6; ++layer) {
                source.origin.z = layer;
                destination.layout.offset = layer * (image->width * image->height * bytes_per_pixel);
                wgpuCommandEncoderCopyTextureToBuffer(
                    *command_encoder,
                    &source,
                    &destination,
                    &size
                );
            }
            break;
    }

}


void webgpu_image_copy_pixel_to_buffer(
    E_TEXTURE_TYPE type,
    WEBGPU_IMAGE* image,
    u8 bytes_per_pixel,
    WGPUBuffer buffer,
    u32 x,
    u32 y,
    WGPUCommandEncoder* command_encoder) {
    
    WGPUTexelCopyTextureInfo source = (WGPUTexelCopyTextureInfo){
            .texture = image->handle,
            .mipLevel = 0,
            .origin = {x, y, 0},
            .aspect = WGPUTextureAspect_All
    };

    WGPUTexelCopyBufferInfo destination = (WGPUTexelCopyBufferInfo){
            .buffer = buffer,
            .layout = {
                .offset = 0,
                .bytesPerRow = 256, // Only one pixel
                .rowsPerImage = 1 // Only one pixel
            }
    };


    WGPUExtent3D size = (WGPUExtent3D){
            .width = 1,
            .height = 1,
            .depthOrArrayLayers = 1
    };

    switch (type)
    {
        default:
        case TEXTURE_TYPE_2D:
            wgpuCommandEncoderCopyTextureToBuffer(
                *command_encoder,
                &source,
                &destination,
                &size
            );
            break;
        case TEXTURE_TYPE_CUBE:
            for (uint32_t layer = 0; layer < 6; ++layer) {
                source.origin.z = layer;
                destination.layout.offset = layer * (256);
                wgpuCommandEncoderCopyTextureToBuffer(
                    *command_encoder,
                    &source,
                    &destination,
                    &size
                );
            }
            break;
    }
}

void webgpu_image_destroy(WEBGPU_CONTEXT* context, WEBGPU_IMAGE* image, E_TEXTURE_FORMAT format, u8 channel_count, E_TEXTURE_TYPE type) {
    if (!image) {
        PRINT_ERROR("webgpu_image_destroy: image is NULL.");
        return;
    }

    if (image->view) {
        wgpuTextureViewRelease(image->view);
        image->view = 0;
    }
    for (u32 i = 0; i < TEXTURE_MAX_LAYERS; ++i) {
        if (image->layer_views[i]) {
            wgpuTextureViewRelease(image->layer_views[i]);
            image->layer_views[i] = 0;
        }
    }
    if (image->handle) {
        const u32 buffer_size = image_size_get(image, type, format, channel_count, YMAX(image->mip_levels, 1));
        yfree_report(buffer_size, MEMORY_TAG_GPU_LOCAL);
#ifndef YPLATFORM_WEB
        // wgpu-native refuses the next submit if a texture with a waiting upload is gone. Browsers allow that.
        if (context->has_queued_uploads) {
            WGPUCommandBuffer nothing = 0;
            wgpuQueueSubmit(context->queue, 0, &nothing);
            context->has_queued_uploads = false;
        }
#endif
        wgpuTextureDestroy(image->handle);
        wgpuTextureRelease(image->handle);
        image->handle = 0;
    }
}
