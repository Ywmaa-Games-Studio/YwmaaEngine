#include "vulkan_shader_compiler.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "renderer/shader_preprocessor.h"
#include "systems/resource_system.h"
#include "vulkan_utils.h"

SpirVBinary compileWGSLToSPIRV_Vulkan(YNAGA_STAGE stage, const char* source, const char* entry_point, const char* fileName, const YNAGA_BINDING* bindings, u32 binding_count, u32 vulkan_minor_version) {
    static const u32 spirv_minor_versions[] = {0, 3, 5, 6};  // Newest SPIR-V each Vulkan version accepts.
    u32 spirv_minor = spirv_minor_versions[YMIN(vulkan_minor_version, 3u)];

    SpirVBinary bin = {0};
    YNAGA_RESULT result = ynaga_wgsl_to_spirv(source, entry_point, stage, spirv_minor, bindings, binding_count);
    if (result.words) {
        bin.size = (int)(result.word_count * sizeof(u32));
        bin.words = yallocate_aligned(bin.size, 4, MEMORY_TAG_ARRAY);
        ycopy_memory(bin.words, result.words, bin.size);
        PRINT_DEBUG("Shader '%s' (%s) compiled to SPIR-V with %d words.", fileName, entry_point, (i32)result.word_count);
    } else {
        PRINT_ERROR("WGSL compilation failed for '%s' (%s):", fileName, entry_point);
        PRINT_ERROR("%s", result.error);
    }
    ynaga_result_free(&result);
    return bin;
}

void spirv_binary_free(SpirVBinary* bin) {
    if (bin && bin->words) {
        yfree(bin->words);
        bin->words = NULL;
        bin->size = 0;
    }
}

VkShaderModule vulkan_wgsl_module_create(VULKAN_CONTEXT* context, const char* file_name, YNAGA_STAGE stage, const char* entry_point, const char* defined_names, const YNAGA_BINDING* bindings, u32 binding_count) {
    RESOURCE text_resource;
    if (!resource_system_load(file_name, RESOURCE_TYPE_TEXT, 0, &text_resource)) {
        PRINT_ERROR("Unable to read shader: %s.", file_name);
        return VK_NULL_HANDLE;
    }
    SpirVBinary spirv = {0};
    if (shader_preprocess(text_resource.data, text_resource.data_size, defined_names)) {
        spirv = compileWGSLToSPIRV_Vulkan(stage, text_resource.data, entry_point, file_name, bindings, binding_count, context->api_version_minor);
    }
    resource_system_unload(&text_resource);
    if (spirv.size == 0 || !spirv.words) {
        PRINT_ERROR("Failed to compile shader: %s (%s)", file_name, entry_point);
        return VK_NULL_HANDLE;
    }

    VkShaderModuleCreateInfo module_info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module_info.codeSize = (size_t)spirv.size;
    module_info.pCode = spirv.words;
    VkShaderModule module = VK_NULL_HANDLE;
    VkResult result = vkCreateShaderModule(context->device.logical_device, &module_info, context->allocator, &module);
    spirv_binary_free(&spirv);
    if (!vulkan_result_is_success(result)) {
        PRINT_ERROR("Failed to create shader module '%s' (%s): %s", file_name, entry_point, vulkan_result_string(result, true));
        return VK_NULL_HANDLE;
    }
    return module;
}
