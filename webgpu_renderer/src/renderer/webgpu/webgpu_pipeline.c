#include "webgpu_pipeline.h"
#include "core/logger.h"
#include "io/filesystem.h"
#include "core/ymemory.h"

#include "systems/shader_system.h"

void stencil_set_default(WGPUStencilFaceState* stencilFaceState) {
    stencilFaceState->compare = WGPUCompareFunction_Always;
    stencilFaceState->failOp = WGPUStencilOperation_Keep;
    stencilFaceState->depthFailOp = WGPUStencilOperation_Keep;
    stencilFaceState->passOp = WGPUStencilOperation_Keep;
}

void depth_set_default(WGPUDepthStencilState* depthStencilState) {
    depthStencilState->format = WGPUTextureFormat_Undefined;
    depthStencilState->depthWriteEnabled = false;
    depthStencilState->depthCompare = WGPUCompareFunction_Always;
    depthStencilState->stencilReadMask = 0xFFFFFFFF;
    depthStencilState->stencilWriteMask = 0xFFFFFFFF;
    depthStencilState->depthBias = 0;
    depthStencilState->depthBiasSlopeScale = 0;
    depthStencilState->depthBiasClamp = 0;
    stencil_set_default(&depthStencilState->stencilFront);
    stencil_set_default(&depthStencilState->stencilBack);
}

b8 webgpu_pipeline_create(
    WEBGPU_CONTEXT* context,
    const WEBGPU_PIPELINE_CONFIG* config,
    WEBGPU_PIPELINE* pipeline
    )
    {
#ifndef YPLATFORM_WEB
    // Push constants
    WGPUPipelineLayoutExtras pipeline_extras = {0};
    WGPUPushConstantRange ranges[32] = {0};
    pipeline_extras.chain.next = NULL;
    pipeline_extras.chain.sType = (WGPUSType)WGPUSType_PipelineLayoutExtras;
    if (config->push_constant_range_count > 0) {
        if (config->push_constant_range_count > 32) {
            PRINT_ERROR("webgpu_graphics_pipeline_create: cannot have more than 32 push constant ranges. Passed count: %i", config->push_constant_range_count);
            return false;
        }

        // NOTE: 32 is the max number of ranges we can ever have, since spec only guarantees 128 bytes with 4-byte alignment.
        yzero_memory(ranges, sizeof(WGPUPushConstantRange) * 32);
        for (u32 i = 0; i < config->push_constant_range_count; ++i) {
            ranges[i].stages = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
            ranges[i].start = config->push_constant_ranges[i].offset;
            ranges[i].end = config->push_constant_ranges[i].offset + config->push_constant_ranges[i].size;
        }
        pipeline_extras.pushConstantRangeCount = config->push_constant_range_count;
        pipeline_extras.pushConstantRanges = ranges;
    } else {
        pipeline_extras.pushConstantRangeCount = 0;
        pipeline_extras.pushConstantRanges = 0;
    }
#endif
    // Create the pipeline layout
    WGPUPipelineLayoutDescriptor layout_desc = {0};
    layout_desc.label = (WGPUStringView){"Object shader pipeline layout", sizeof("Object shader pipeline layout") - 1};
#ifndef YPLATFORM_WEB
    layout_desc.nextInChain = &pipeline_extras.chain;
#else
    layout_desc.nextInChain = NULL;
#endif
    layout_desc.bindGroupLayoutCount = config->bind_group_layout_count;
    layout_desc.bindGroupLayouts = config->bind_group_layouts;
    pipeline->layout = wgpuDeviceCreatePipelineLayout(context->device, &layout_desc);
    // [...] Describe render pipeline
    WGPURenderPipelineDescriptor pipeline_desc = {0};
    pipeline_desc.nextInChain = NULL;
    // [...] Describe vertex pipeline state
    pipeline_desc.label = (WGPUStringView){"shader pipeline", sizeof("shader pipeline") - 1};
    pipeline_desc.vertex = *config->vertex_stage;
    pipeline_desc.fragment = config->fragment_stage;
    // [...] Describe primitive pipeline state
    // Each sequence of 3 vertices is considered as a triangle
    pipeline_desc.primitive.topology = config->is_wireframe ? WGPUPrimitiveTopology_LineList : WGPUPrimitiveTopology_TriangleList;
    
    // We'll see later how to specify the order in which vertices should be
    // connected. When not specified, vertices are considered sequentially.
    pipeline_desc.primitive.stripIndexFormat = WGPUIndexFormat_Undefined;
    
    // The face orientation is defined by assuming that when looking
    // from the front of the face, its corner vertices are enumerated
    // in the counter-clockwise (CCW) order.
    pipeline_desc.primitive.frontFace = WGPUFrontFace_CCW;
    
    // But the face orientation does not matter much because we do not
    // cull (i.e. "hide") the faces pointing away from us (which is often
    // used for optimization).
    switch (config->cull_mode) {
        case FACE_CULL_MODE_NONE:
            pipeline_desc.primitive.cullMode = WGPUCullMode_None;
            break;
        case FACE_CULL_MODE_FRONT:
            pipeline_desc.primitive.cullMode = WGPUCullMode_Front;
            break;
        default:
        case FACE_CULL_MODE_BACK:
            pipeline_desc.primitive.cullMode = WGPUCullMode_Back;
            break;
    }
    WGPUDepthStencilState depthStencilState = {0};
    b8 depth_test = (config->shader_flags & SHADER_FLAG_DEPTH_TEST) != 0;
    if (depth_test || config->pass_has_depth) {
        // [...] Describe stencil/depth pipeline state
        depth_set_default(&depthStencilState);
        depthStencilState.nextInChain = NULL;
        depthStencilState.depthCompare = depth_test ? WGPUCompareFunction_Less : WGPUCompareFunction_Always;
        depthStencilState.depthWriteEnabled = depth_test && (config->shader_flags & SHADER_FLAG_DEPTH_WRITE);
        depthStencilState.format = context->depth_format;
        // Deactivate the stencil alltogether
        depthStencilState.stencilReadMask = 0;
        depthStencilState.stencilWriteMask = 0;

        // Setup depth state
        pipeline_desc.depthStencil = &depthStencilState;
    } else {
        pipeline_desc.depthStencil = NULL;
    }

    // [...] Describe multi-sampling state
    // Samples per pixel
    pipeline_desc.multisample.count = 1;
    // Default value for the mask, meaning "all bits on"
    pipeline_desc.multisample.mask = ~0u;
    // Default value as well (irrelevant for count = 1 anyways)
    pipeline_desc.multisample.alphaToCoverageEnabled = false;

    pipeline_desc.layout = pipeline->layout;
#ifdef YPLATFORM_WEB
    if (config->async_callback) {
        wgpuDeviceCreateRenderPipelineAsync(context->device, &pipeline_desc, *config->async_callback);
        return true;
    }
#endif
    pipeline->handle = wgpuDeviceCreateRenderPipeline(context->device, &pipeline_desc);

    return true;
}

void webgpu_pipeline_destroy(WEBGPU_CONTEXT* context, WEBGPU_PIPELINE* pipeline)
{
    if (pipeline->handle) wgpuRenderPipelineRelease(pipeline->handle);
    if (pipeline->layout) wgpuPipelineLayoutRelease(pipeline->layout);
    yzero_memory(pipeline, sizeof(*pipeline));
}
