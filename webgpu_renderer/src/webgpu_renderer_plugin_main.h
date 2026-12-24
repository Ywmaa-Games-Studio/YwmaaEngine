#pragma once

#include <renderer/renderer_types.inl>

/**
 * @brief The plugin's entry point (core/plugin_loader.h): fills in the renderer's functions.
 *
 * @param out_interface The RENDERER_PLUGIN to fill.
 * @return True if successful; otherwise false.
 */
YAPI b8 webgpu_renderer_create(void* out_interface);
