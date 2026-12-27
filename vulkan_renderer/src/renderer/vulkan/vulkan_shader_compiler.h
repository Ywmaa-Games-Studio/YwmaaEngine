#pragma once
// Compiles WGSL shaders to SPIR-V with naga.
#include "defines.h"
#include "vulkan_types.inl"
#include "../thirdparty/naga/include/ynaga.h"
typedef struct SpirVBinary {
    u32 *words; // SPIR-V words
    int size; // in bytes
} SpirVBinary;

/**
 * @brief Compiles one entry point of a WGSL shader to SPIR-V with naga, for the context's Vulkan version, or takes what an earlier
 * start has made of the same (renderer/shader_cache.h).
 * @param source Null terminated WGSL, with #ifdef already resolved (see shader_preprocessor.h).
 * @param bindings Where WGSL resources go in Vulkan descriptor sets. Unlisted ones keep their group and binding.
 */
SpirVBinary compileWGSLToSPIRV_Vulkan(VULKAN_CONTEXT* context, YNAGA_STAGE stage, const char* source, const char* entry_point, const char* fileName, const YNAGA_BINDING* bindings, u32 binding_count);
void spirv_binary_free(SpirVBinary* bin);

/**
 * @brief Loads a .wgsl file and creates a Vulkan shader module from one of its entry points.
 * @param defined_names Names for #ifdef, separated by spaces, e.g. "VULKAN MDI".
 * @param bindings See compileWGSLToSPIRV_Vulkan.
 * @return VK_NULL_HANDLE on failure, which is logged.
 */
VkShaderModule vulkan_wgsl_module_create(VULKAN_CONTEXT* context, const char* file_name, YNAGA_STAGE stage, const char* entry_point, const char* defined_names, const YNAGA_BINDING* bindings, u32 binding_count);

