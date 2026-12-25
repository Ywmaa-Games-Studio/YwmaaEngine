/**
 * @file vulkan_window.h
 * @brief Surfaces and swapchains of the windows besides the main one. They share its device and command buffer: a frame draws
 * into any number of windows, is submitted once, and then presented to each.
 */
#pragma once

#include "vulkan_types.inl"

RENDER_TARGET* vulkan_renderer_window_begin(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window, u32 width, u32 height, RENDERPASS* pass);
void vulkan_renderer_window_destroy(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window);
void vulkan_windows_destroy(RENDERER_PLUGIN* plugin);

/** @brief What the frame's submit has to wait for, and signal, for the windows that were drawn. The arrays need room for all windows. */
u32 vulkan_windows_semaphores_get(const VULKAN_CONTEXT* context, VkSemaphore* out_wait, VkSemaphore* out_signal);
/** @brief After the submit. */
void vulkan_windows_present(VULKAN_CONTEXT* context);
