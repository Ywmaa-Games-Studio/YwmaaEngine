// compiler glsl to spirv
#include "defines.h"
#include "../thirdparty/glslang/glslang/Include/glslang_c_interface.h"
// Required for use of glslang_default_resource
#include "../thirdparty/glslang/glslang/Public/resource_limits_c.h"
#include "../thirdparty/naga/include/ynaga.h"
typedef struct SpirVBinary {
    u32 *words; // SPIR-V words
    int size; // number of words in SPIR-V binary
} SpirVBinary;

/**
 * @brief Compiles GLSL to SPIR-V for the given Vulkan 1.x minor version (SPIR-V 1.0 for 1.0, 1.3 for 1.1, 1.5 for 1.2, 1.6 for 1.3+).
 */
SpirVBinary compileShaderToSPIRV_Vulkan(glslang_stage_t stage, const char* shaderSource, const char* fileName, u32 vulkan_minor_version);
/**
 * @brief Compiles one entry point of a WGSL shader to SPIR-V with naga, for the given Vulkan 1.x minor version.
 * @param source Null terminated WGSL, with #ifdef already resolved (see shader_preprocessor.h).
 * @param bindings Where WGSL resources go in Vulkan descriptor sets. Unlisted ones keep their group and binding.
 */
SpirVBinary compileWGSLToSPIRV_Vulkan(YNAGA_STAGE stage, const char* source, const char* entry_point, const char* fileName, const YNAGA_BINDING* bindings, u32 binding_count, u32 vulkan_minor_version);
void spirv_binary_free(SpirVBinary* bin);
