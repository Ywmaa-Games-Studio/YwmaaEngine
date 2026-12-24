#include "webgpu_swapchain.h"
#include "core/logger.h"

b8 webgpu_swapchain_create(WEBGPU_CONTEXT* context,
    u32 width,
    u32 height) {
    WGPUSurfaceConfiguration config = {0};
    config.nextInChain = NULL;
    config.width = width;
    config.height = height;
    config.usage = WGPUTextureUsage_RenderAttachment;
    if (context->can_copy_pictures) {
        config.usage |= WGPUTextureUsage_CopySrc;
    }
    config.format = context->swapchain_format;
    // And we do not need any particular view format:
    config.viewFormatCount = 0;
    config.viewFormats = NULL;
    config.device = context->device;
    // Choose present mode based on vsync/power flags and cached surface capabilities.
    WGPUPresentMode present_mode = WGPUPresentMode_Fifo;
    if (context->flags & RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) {
        if ((context->flags & RENDERER_CONFIG_FLAG_POWER_SAVING_BIT) == 0 && context->supports_present_mailbox) {
            present_mode = WGPUPresentMode_Mailbox;
        }
    } else if (context->supports_present_immediate) {
        present_mode = WGPUPresentMode_Immediate;
    } else if (context->supports_present_mailbox) {
        present_mode = WGPUPresentMode_Mailbox;
    }
    config.presentMode = present_mode;
    PRINT_INFO("WebGPU swapchain configured: %ux%u, format=%i, present_mode=%i", width, height, (int)config.format, (int)config.presentMode);
    config.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(context->surface, &config);
    

    return context->surface != NULL;
}

void webgpu_swapchain_destroy(WEBGPU_CONTEXT* context){
    wgpuSurfaceUnconfigure(context->surface);
}

b8 webgpu_recreate_swapchain(WEBGPU_CONTEXT* context, RENDERER_PLUGIN* plugin, u32 width, u32 height) {
    webgpu_swapchain_destroy(context);
    
    // Re-init
    // Swapchain
    if (!webgpu_swapchain_create(context, width, height)){
        PRINT_DEBUG("Failed to recreate swapchain");
        return false;
    }

    return true;
}
