#include "webgpu_shader_utils.h"

#include "core/ymemory.h"

#include "renderer/shader_source.h"

b8 webgpu_create_shader_module(WEBGPU_CONTEXT* context, WGPUShaderModule* shader_module, const char* name, const char* defined_names) {

    WGPUShaderModuleDescriptor shaderDesc = {0};

    WGPUShaderSourceWGSL shaderCodeDesc = {0};
    // Set the chained struct's header
    shaderCodeDesc.chain.next = NULL;
    shaderCodeDesc.chain.sType = WGPUSType_ShaderSourceWGSL;
    u64 size = 0;
    char* text = shader_source_load(name, defined_names, &size);
    if (!text) {
        return false;
    }

    // Connect the chain
    shaderDesc.nextInChain = &shaderCodeDesc.chain;

    shaderCodeDesc.code = (WGPUStringView){text, size};
    (*shader_module) = wgpuDeviceCreateShaderModule(context->device, &shaderDesc);

    yfree(text);
    return true;
}
