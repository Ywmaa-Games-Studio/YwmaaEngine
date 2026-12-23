#pragma once
// Small C API around naga (https://github.com/gfx-rs/wgpu/tree/trunk/naga): WGSL to SPIR-V.
// Implementation: ../src/lib.rs, prebuilt libraries: ../bin, how to rebuild them: ../README.md
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum YNAGA_STAGE {
    YNAGA_STAGE_VERTEX = 0,
    YNAGA_STAGE_FRAGMENT = 1,
    YNAGA_STAGE_COMPUTE = 2
} YNAGA_STAGE;

// Moves a WGSL @group/@binding to a Vulkan set/binding. A texture and a sampler may share one
// target, which is how they read a combined image sampler descriptor.
typedef struct YNAGA_BINDING {
    uint32_t group;
    uint32_t binding;
    uint32_t set;
    uint32_t vulkan_binding;
} YNAGA_BINDING;

typedef struct YNAGA_RESULT {
    uint32_t* words;    // SPIR-V, 0 on failure.
    size_t word_count;
    char* error;        // Null terminated message, 0 on success.
} YNAGA_RESULT;

/**
 * @brief Compiles one entry point of a WGSL module. The entry point keeps its name.
 * Resources without a YNAGA_BINDING keep their own group and binding.
 *
 * @param source Null terminated UTF-8 WGSL.
 * @param spirv_minor SPIR-V 1.x version to write.
 */
YNAGA_RESULT ynaga_wgsl_to_spirv(const char* source, const char* entry_point, YNAGA_STAGE stage, uint32_t spirv_minor, const YNAGA_BINDING* bindings, size_t binding_count);
void ynaga_result_free(YNAGA_RESULT* result);

#ifdef __cplusplus
}
#endif
