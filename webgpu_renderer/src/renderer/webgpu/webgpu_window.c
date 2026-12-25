#include "webgpu_window.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/webgpu_platform.h"
#include "systems/texture_system.h"
#include "webgpu_backend.h"

typedef struct WEBGPU_WINDOW {
    PLATFORM_WINDOW handle;
    WGPUSurface surface;
    WGPUPresentMode present_mode;
    u32 width, height;  // configured, 0: not yet
    b8 has_failed;      // not tried again
    WGPUSurfaceTexture current;  // texture: only during a frame that draws it
    WEBGPU_IMAGE image;
    TEXTURE texture;
    RENDER_TARGET_ATTACHMENT attachment;
    RENDER_TARGET target;
} WEBGPU_WINDOW;

//START Life
static void image_release(WEBGPU_WINDOW* window) {
    if (window->image.view) wgpuTextureViewRelease(window->image.view);
    window->image.view = 0;
    if (window->current.texture) wgpuTextureRelease(window->current.texture);
    window->current.texture = 0;
}

// The GPU must be done with it.
static void surface_destroy(WEBGPU_WINDOW* window) {
    image_release(window);
    if (!window->surface) return;
    if (window->width) wgpuSurfaceUnconfigure(window->surface);
    wgpuSurfaceRelease(window->surface);
    window->surface = 0;
    window->width = window->height = 0;
}

static void window_destroy(WEBGPU_CONTEXT* context, u32 index) {
    WEBGPU_WINDOW* window = context->windows[index];
    if (!window) return;
    webgpu_device_poll(context);
    surface_destroy(window);
    yfree(window);
    context->windows[index] = 0;
}

void webgpu_renderer_window_destroy(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW handle) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (handle.index >= PLATFORM_WINDOWS_MAX || !context->windows[handle.index]) return;
    if (platform_window_equal(context->windows[handle.index]->handle, handle)) window_destroy(context, handle.index);
}

void webgpu_windows_destroy(WEBGPU_CONTEXT* context) {
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) window_destroy(context, i);
}

static b8 surface_create(WEBGPU_CONTEXT* context, WEBGPU_WINDOW* window) {
    if (!platform_create_webgpu_surface(context, window->handle, &window->surface) || !window->surface) return false;
    WGPUSurfaceCapabilities capabilities = {0};
    wgpuSurfaceGetCapabilities(window->surface, context->adapter, &capabilities);
    b8 has_format = false;
    for (size_t i = 0; i < capabilities.formatCount; ++i) has_format |= capabilities.formats[i] == context->swapchain_format;
    // One that doesn't make the others wait, if there is one. Without tearing if possible.
    window->present_mode = WGPUPresentMode_Fifo;
    for (size_t i = 0; i < capabilities.presentModeCount; ++i) {
        const WGPUPresentMode mode = capabilities.presentModes[i];
        if (mode == WGPUPresentMode_Mailbox) window->present_mode = mode;
        if (mode == WGPUPresentMode_Immediate && window->present_mode == WGPUPresentMode_Fifo) window->present_mode = mode;
    }
    wgpuSurfaceCapabilitiesFreeMembers(capabilities);
    if (!has_format) PRINT_ERROR("WebGPU: this window has other colour formats than the main one, so nothing can be drawn into it.");
    return has_format;
}

static void surface_configure(WEBGPU_CONTEXT* context, WEBGPU_WINDOW* window, u32 width, u32 height) {
    webgpu_device_poll(context);
    WGPUSurfaceConfiguration config = {0};
    config.device = context->device;
    config.format = context->swapchain_format;
    config.usage = WGPUTextureUsage_RenderAttachment;
    config.width = width;
    config.height = height;
    config.presentMode = window->present_mode;
    config.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(window->surface, &config);
    window->width = width;
    window->height = height;
    PRINT_DEBUG("WebGPU: surface of window %u, %u x %u, present mode %d.", window->handle.index, width, height, (int)window->present_mode);
}
//END Life

//START Frame
RENDER_TARGET* webgpu_renderer_window_begin(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW handle, u32 width, u32 height, RENDERPASS* pass) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (handle.index == 0 || handle.index >= PLATFORM_WINDOWS_MAX || !platform_window_is_open(handle) || !width || !height) return 0;
    WEBGPU_WINDOW* window = context->windows[handle.index];
    if (window && !platform_window_equal(window->handle, handle)) {
        window_destroy(context, handle.index);
        window = 0;
    }
    if (!window) {
        window = yallocate_aligned(sizeof(WEBGPU_WINDOW), 8, MEMORY_TAG_RENDERER);
        yzero_memory(window, sizeof(WEBGPU_WINDOW));
        window->handle = handle;
        context->windows[handle.index] = window;
    }
    if (window->has_failed || window->current.texture) return 0;

    if (!window->surface && !surface_create(context, window)) {
        window->has_failed = true;
        return 0;
    }
    if (window->width != width || window->height != height) surface_configure(context, window, width, height);

    wgpuSurfaceGetCurrentTexture(window->surface, &window->current);
    if (window->current.status > WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal || !window->current.texture) {
        const WGPUSurfaceGetCurrentTextureStatus status = window->current.status;
        image_release(window);
        if (status == WGPUSurfaceGetCurrentTextureStatus_Lost) {
            PRINT_WARNING("WebGPU: the surface of window %u was lost, making a new one.", handle.index);
            webgpu_device_poll(context);
            surface_destroy(window);
        } else if (status == WGPUSurfaceGetCurrentTextureStatus_Outdated) {
            window->width = 0;  // configured again in the next frame
        } else if (status != WGPUSurfaceGetCurrentTextureStatus_Timeout) {
            PRINT_ERROR("WebGPU: no image for a window (status %d).", (int)status);
            window->has_failed = true;
        }
        return 0;
    }

    WGPUTextureViewDescriptor view = {0};
    view.format = context->swapchain_format;
    view.dimension = WGPUTextureViewDimension_2D;
    view.mipLevelCount = 1;
    view.arrayLayerCount = 1;
    view.aspect = WGPUTextureAspect_All;
    view.usage = WGPUTextureUsage_RenderAttachment;
    window->image.view = wgpuTextureCreateView(window->current.texture, &view);
    window->image.width = wgpuTextureGetWidth(window->current.texture);
    window->image.height = wgpuTextureGetHeight(window->current.texture);
    texture_system_wrap_internal("__window_image__", window->image.width, window->image.height, 4, false, true, false, &window->image, &window->texture);

    window->attachment = pass->targets[0].attachments[0];
    window->attachment.texture = &window->texture;
    window->target.attachment_count = 1;
    window->target.attachments = &window->attachment;
    return &window->target;
}

void webgpu_windows_present(WEBGPU_CONTEXT* context) {
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        WEBGPU_WINDOW* window = context->windows[i];
        if (!window || !window->current.texture) continue;
#ifndef YPLATFORM_WEB
        platform_window_present_begin(window->handle);
        if (wgpuSurfacePresent(window->surface) != WGPUStatus_Success) platform_window_present_failed(window->handle);
#endif
        image_release(window);
    }
}
//END Frame
