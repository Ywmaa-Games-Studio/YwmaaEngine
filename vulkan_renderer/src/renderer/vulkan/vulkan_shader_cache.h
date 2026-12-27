#pragma once
// What was made of shaders in earlier starts, see renderer/shader_cache.h.
#include "vulkan_types.inl"

/** @brief After the device was made. Reads what its driver has kept. */
void vulkan_shader_cache_create(VULKAN_CONTEXT* context);
/** @brief Keeps what is new, and frees everything. */
void vulkan_shader_cache_destroy(VULKAN_CONTEXT* context);
/** @brief Once per frame: keeps what is new, some time after the last pipeline, on another thread. */
void vulkan_shader_cache_update(VULKAN_CONTEXT* context);
/** @brief After a pipeline was made with context->shader_cache.pipelines. */
void vulkan_shader_cache_pipeline_made(VULKAN_CONTEXT* context, f64 seconds);
