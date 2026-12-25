#pragma once

#include <defines.h>
#include <platform/platform.h>

#include "renderer/vulkan/vulkan_types.inl"

struct PLATFORM_STATE;
struct VULKAN_CONTEXT;

b8 platform_create_vulkan_surface(struct VULKAN_CONTEXT* context, PLATFORM_WINDOW window, VkSurfaceKHR* out_surface);

/**
 * Appends the names of required extensions for this platform to
 * the names_darray, which should be created and passed in.
 */
void platform_get_required_extension_names(const char*** names_darray);
