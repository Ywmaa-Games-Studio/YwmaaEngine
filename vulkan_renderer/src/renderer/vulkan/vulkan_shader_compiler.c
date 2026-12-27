#include "vulkan_shader_compiler.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/platform.h"
#include "renderer/shader_source.h"
#include "vulkan_utils.h"

// Which naga this is, from the build: the hash of its library.
#ifndef YNAGA_ID
#error "YNAGA_ID is missing. SPIR-V of another naga would be used."
#endif

SpirVBinary compileWGSLToSPIRV_Vulkan(VULKAN_CONTEXT* context, YNAGA_STAGE stage, const char* source, const char* entry_point, const char* fileName, const YNAGA_BINDING* bindings, u32 binding_count) {
    static const u32 spirv_minor_versions[] = {0, 3, 5, 6};  // Newest SPIR-V each Vulkan version accepts.
    const u32 spirv_minor = spirv_minor_versions[YMIN(context->api_version_minor, 3u)];
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    const f64 start_time = platform_get_absolute_time();

    const CONTENT_HASH key = shader_cache_source_key(&(SHADER_CACHE_SOURCE){
        .text = source, .entry_point = entry_point, .stage = (u32)stage, .spirv_minor = spirv_minor, .compiler = YNAGA_ID,
        .bindings = bindings, .bindings_size = binding_count * sizeof(YNAGA_BINDING)});
    char path[SHADER_CACHE_PATH_MAX];
    shader_cache_source_path(key, path);
    u64 size = 0;
    SpirVBinary bin = {.words = shader_cache_read(path, key, &size)};
    if (bin.words) {
        bin.size = (int)size;
        cache->spirv_loaded++;
        cache->spirv_seconds += platform_get_absolute_time() - start_time;
        return bin;
    }

    YNAGA_RESULT result = ynaga_wgsl_to_spirv(source, entry_point, stage, spirv_minor, bindings, binding_count);
    if (result.words) {
        bin.size = (int)(result.word_count * sizeof(u32));
        bin.words = yallocate_aligned(bin.size, 4, MEMORY_TAG_ARRAY);
        ycopy_memory(bin.words, result.words, bin.size);
        PRINT_DEBUG("Shader '%s' (%s) compiled to SPIR-V with %d words.", fileName, entry_point, (i32)result.word_count);
        shader_cache_write(path, key, bin.words, (u64)bin.size);
        cache->spirv_made++;
        cache->has_new_spirv = true;
    } else {
        PRINT_ERROR("WGSL compilation failed for '%s' (%s):", fileName, entry_point);
        shader_source_error_print(fileName, result.error);
    }
    ynaga_result_free(&result);
    cache->spirv_seconds += platform_get_absolute_time() - start_time;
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
    char* text = shader_source_load(file_name, defined_names, 0);
    if (!text) {
        return VK_NULL_HANDLE;
    }
    SpirVBinary spirv = compileWGSLToSPIRV_Vulkan(context, stage, text, entry_point, file_name, bindings, binding_count);
    yfree(text);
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
