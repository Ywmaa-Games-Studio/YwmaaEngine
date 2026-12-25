#pragma once

/**
 * Vulkan side of OpenXR (XR_KHR_vulkan_enable2): the Vulkan instance and device are created
 * through the OpenXR runtime, and the eyes are rendered into an OpenXR swapchain which stands in
 * for the window swapchain. Its images have a layer for each eye, and both are drawn at once (Vulkan multiview).
 *
 * The session, frame timing and eye poses live in the engine's platform layer (platform_xr).
 */

#include "vulkan_types.inl"

/**
 * @brief Checks if XR should be used and prepares it. Must be called before the instance is created.
 * @return True if rendering in XR; otherwise false (render to the window as usual).
 */
b8 vulkan_xr_initialize(VULKAN_CONTEXT* context);
/** @brief True when rendering in XR. */
b8 vulkan_xr_enabled(void);

/** @brief Clamps the requested Vulkan API version to what the XR runtime supports. */
u32 vulkan_xr_api_version_clamp(u32 requested_version);
b8 vulkan_xr_instance_create(VULKAN_CONTEXT* context, const VkInstanceCreateInfo* create_info, VkInstance* out_instance);
/** @brief The physical device the headset is connected to. */
b8 vulkan_xr_physical_device_get(VULKAN_CONTEXT* context, VkPhysicalDevice* out_physical_device);
b8 vulkan_xr_device_create(VULKAN_CONTEXT* context, const VkDeviceCreateInfo* create_info, VkDevice* out_device);

/**
 * @brief Creates the session and the eyes' swapchain, filling context->swapchain with its
 * images (and depth images) so render targets can be created from them.
 */
b8 vulkan_xr_swapchains_create(VULKAN_CONTEXT* context);
/** @brief Destroys the swapchain and the session. Call before the device is destroyed. */
void vulkan_xr_swapchains_destroy(VULKAN_CONTEXT* context);

/**
 * @brief Waits for the next XR frame and acquires the image for the eyes.
 * @return True if the eyes should be rendered this frame; otherwise false (the frame is already handled).
 */
b8 vulkan_xr_frame_begin(VULKAN_CONTEXT* context);
/** @brief Submits the recorded eyes and hands them to the XR compositor. */
b8 vulkan_xr_frame_end(VULKAN_CONTEXT* context);

/** @brief The number of eyes to render this frame (0 when not rendering in XR). */
u8 vulkan_xr_eye_count(void);
b8 vulkan_xr_eye_size_get(u32* out_width, u32* out_height);

/** @brief True if the eyes can be drawn with less detail at the edge of view. */
b8 vulkan_xr_has_foveation(void);
/** @brief How much less detail, see RENDERER_GRAPHICS_SETTINGS.xr_foveation. Takes effect in the frames that are drawn next. */
void vulkan_xr_foveation_set(u32 strength);
/** @brief The density map for this frame's eyes, or null for full detail everywhere. */
VkImageView vulkan_xr_foveation_view_get(const VULKAN_CONTEXT* context);

// Pictures shown by the compositor, see xr_layer_* in RENDERER_PLUGIN.
b8 vulkan_xr_layer_create(VULKAN_CONTEXT* context, u32 width, u32 height, u32* out_layer);
void vulkan_xr_layer_destroy(VULKAN_CONTEXT* context, u32 layer);
b8 vulkan_xr_layer_copy(VULKAN_CONTEXT* context, u32 layer, TEXTURE* source);
b8 vulkan_xr_layer_show(u32 layer, const RENDERER_XR_LAYER* placement);
