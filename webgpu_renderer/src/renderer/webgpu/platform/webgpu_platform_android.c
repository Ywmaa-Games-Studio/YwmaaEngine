#include "platform/platform.h"

#if defined(YPLATFORM_ANDROID)

#include <core/ymemory.h>
#include <core/logger.h>

#include "renderer/webgpu/webgpu_types.inl"

typedef struct ANDROID_HANDLE_INFO {
    struct ANativeWindow* window;
} ANDROID_HANDLE_INFO;

// Surface creation for WebGPU
b8 platform_create_webgpu_surface(WEBGPU_CONTEXT* context) {
    u64 size = 0;
    platform_get_handle_info(&size, 0);
    void* block = yallocate_aligned(size, 8, MEMORY_TAG_RENDERER);
    platform_get_handle_info(&size, block);

    WGPUSurfaceSourceAndroidNativeWindow android_window = {0};
    android_window.chain.sType = WGPUSType_SurfaceSourceAndroidNativeWindow;
    android_window.chain.next = NULL;
    android_window.window = ((ANDROID_HANDLE_INFO*)block)->window;
    yfree(block);

    if (!android_window.window) {
        PRINT_ERROR("No native window available for WebGPU surface creation.");
        return false;
    }

    WGPUSurfaceDescriptor descriptor = {0};
    descriptor.nextInChain = &android_window.chain;
    descriptor.label = (WGPUStringView){"Android Surface", sizeof("Android Surface") - 1};

    context->surface = wgpuInstanceCreateSurface(context->instance, &descriptor);

    return context->surface != NULL;
}

#endif // defined(YPLATFORM_ANDROID)
