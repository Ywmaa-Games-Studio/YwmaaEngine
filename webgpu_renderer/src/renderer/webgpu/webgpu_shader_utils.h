#pragma once

#include "webgpu_types.inl"

b8 webgpu_create_shader_module(
    WEBGPU_CONTEXT* context,
    WGPUShaderModule* shader_module,
    const char* name,
    const char* defined_names);
