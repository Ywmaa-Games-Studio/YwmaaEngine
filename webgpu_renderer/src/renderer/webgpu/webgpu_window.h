/**
 * @file webgpu_window.h
 * @brief Surfaces of the windows besides the main one. They share its device and command encoder: a frame draws into any number
 * of windows, is submitted once, and then presented to each.
 */
#pragma once

#include "webgpu_types.inl"

RENDER_TARGET* webgpu_renderer_window_begin(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window, u32 width, u32 height, RENDERPASS* pass);
void webgpu_renderer_window_destroy(RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window);
void webgpu_windows_destroy(WEBGPU_CONTEXT* context);
/** @brief After the submit. */
void webgpu_windows_present(WEBGPU_CONTEXT* context);
