#include <platform/platform.h>

#if defined(YPLATFORM_ANDROID)

#include <data_structures/darray.h>
#include <core/ymemory.h>
#include <core/logger.h>

// For surface creation
#define VK_USE_PLATFORM_ANDROID_KHR
#define VOLK_IMPLEMENTATION
#include "../thirdparty/volk/volk.h"
#include "renderer/vulkan/vulkan_types.inl"
#include "renderer/vulkan/platform/vulkan_platform.h"

typedef struct ANDROID_HANDLE_INFO {
    struct ANativeWindow* window;
} ANDROID_HANDLE_INFO;

void platform_get_required_extension_names(const char*** names_darray) {
    darray_push(*names_darray, &VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
}

b8 platform_create_vulkan_surface(VULKAN_CONTEXT* context, PLATFORM_WINDOW window, VkSurfaceKHR* out_surface) {
    u64 size = 0;
    if (!platform_window_handle_info_get(window, &size, 0)) return false;
    void* block = yallocate_aligned(size, 8, MEMORY_TAG_RENDERER);
    platform_window_handle_info_get(window, &size, block);

    VkAndroidSurfaceCreateInfoKHR create_info = {VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    create_info.window = ((ANDROID_HANDLE_INFO*)block)->window;
    yfree(block);

    if (!create_info.window) {
        PRINT_ERROR("No native window available for Vulkan surface creation.");
        return false;
    }

    VkResult result = vkCreateAndroidSurfaceKHR(
        context->instance,
        &create_info,
        context->allocator,
        out_surface);
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Vulkan Android surface creation failed.");
        return false;
    }

    return true;
}

#endif // defined(YPLATFORM_ANDROID)
