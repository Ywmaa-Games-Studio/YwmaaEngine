#include "platform/platform.h"

#if defined(YPLATFORM_ANDROID)

#include <core/ymemory.h>
#include <core/logger.h>

#include "renderer/webgpu/webgpu_types.inl"

typedef struct ANDROID_HANDLE_INFO {
    struct ANativeWindow* window;
} ANDROID_HANDLE_INFO;

// Surface creation for WebGPU
b8 platform_create_webgpu_surface(WEBGPU_CONTEXT* context, PLATFORM_WINDOW window, WGPUSurface* out_surface) {
    u64 size = 0;
    if (!platform_window_handle_info_get(window, &size, 0)) return false;
    void* block = yallocate_aligned(size, 8, MEMORY_TAG_RENDERER);
    platform_window_handle_info_get(window, &size, block);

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

    *out_surface = wgpuInstanceCreateSurface(context->instance, &descriptor);

    return *out_surface != NULL;
}

#endif // defined(YPLATFORM_ANDROID)
