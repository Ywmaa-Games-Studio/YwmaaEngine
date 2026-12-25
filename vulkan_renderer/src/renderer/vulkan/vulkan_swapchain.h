#pragma once

#include "vulkan_types.inl"

void vulkan_swapchain_create(
    VULKAN_CONTEXT* context,
    u32 width,
    u32 height,
    RENDERER_CONFIG_FLAGS flags,
    VULKAN_SWAPCHAIN* out_swapchain);

void vulkan_swapchain_recreate(
    VULKAN_CONTEXT* context,
    u32 width,
    u32 height,
    VULKAN_SWAPCHAIN* swapchain);

void vulkan_swapchain_destroy(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain);

b8 vulkan_swapchain_acquire_next_image_index(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain,
    u64 timeout_ns,
    VkSemaphore image_available_semaphore,
    VkFence fence,
    u32* out_image_index);

/**
 * @brief How to make a swapchain for a surface: size, number of images, usage and so on. The format and the present mode are
 * left to the caller.
 */
VkSwapchainCreateInfoKHR vulkan_swapchain_info_get(
    const VULKAN_CONTEXT* context,
    VkSurfaceKHR surface,
    const VkSurfaceCapabilitiesKHR* capabilities,
    u32 width,
    u32 height);

void vulkan_swapchain_present(
    VULKAN_CONTEXT* context,
    VULKAN_SWAPCHAIN* swapchain,
    VkQueue present_queue,
    VkSemaphore render_complete_semaphore,
    u32 present_image_index);
