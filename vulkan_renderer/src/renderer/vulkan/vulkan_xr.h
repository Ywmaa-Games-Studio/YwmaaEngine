#pragma once

/**
 * Vulkan side of OpenXR (XR_KHR_vulkan_enable2): the Vulkan instance and device are created
 * through the OpenXR runtime, and the eyes are rendered into OpenXR swapchains which stand in
 * for the window swapchain (each eye image is a "window attachment", indexed
 * eye * images_per_eye + image).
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
 * @brief Creates the session and the eye swapchains, filling context->swapchain with the eye
 * images (and depth images) so render targets can be created from them.
 */
b8 vulkan_xr_swapchains_create(VULKAN_CONTEXT* context);
/** @brief Destroys the swapchains and the session. Call before the device is destroyed. */
void vulkan_xr_swapchains_destroy(VULKAN_CONTEXT* context);

/**
 * @brief Waits for the next XR frame and acquires the eye images.
 * @return True if the eyes should be rendered this frame; otherwise false (the frame is already handled).
 */
b8 vulkan_xr_frame_begin(VULKAN_CONTEXT* context);
/** @brief Submits the recorded eyes and hands them to the XR compositor. */
b8 vulkan_xr_frame_end(VULKAN_CONTEXT* context);

/** @brief The number of eyes to render this frame (0 when not rendering in XR). */
u8 vulkan_xr_eye_count(void);
/**
 * @brief Makes the following rendering target the given eye.
 * @return The window attachment index of the eye's image.
 */
u8 vulkan_xr_eye_begin(VULKAN_CONTEXT* context, u8 eye);
b8 vulkan_xr_eye_size_get(u32* out_width, u32* out_height);

// Pictures shown by the compositor, see xr_layer_* in RENDERER_PLUGIN.
b8 vulkan_xr_layer_create(VULKAN_CONTEXT* context, u32 width, u32 height, u32* out_layer);
void vulkan_xr_layer_destroy(VULKAN_CONTEXT* context, u32 layer);
b8 vulkan_xr_layer_copy(VULKAN_CONTEXT* context, u32 layer, TEXTURE* source);
b8 vulkan_xr_layer_show(u32 layer, const RENDERER_XR_LAYER* placement);
