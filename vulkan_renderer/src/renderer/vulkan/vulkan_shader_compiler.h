// compiler glsl to spirv
#include "defines.h"
#include "../thirdparty/glslang/glslang/Include/glslang_c_interface.h"
// Required for use of glslang_default_resource
#include "../thirdparty/glslang/glslang/Public/resource_limits_c.h"
typedef struct SpirVBinary {
    u32 *words; // SPIR-V words
    int size; // number of words in SPIR-V binary
} SpirVBinary;

/**
 * @brief Compiles GLSL to SPIR-V for the given Vulkan 1.x minor version (SPIR-V 1.0 for 1.0, 1.3 for 1.1, 1.5 for 1.2, 1.6 for 1.3+).
 */
SpirVBinary compileShaderToSPIRV_Vulkan(glslang_stage_t stage, const char* shaderSource, const char* fileName, u32 vulkan_minor_version);
void spirv_binary_free(SpirVBinary* bin);
